#include "service/media_asset_generator.hpp"

#include <algorithm>
#include <cstdio>

#include "infra/ffmpeg_command_builder.hpp"
#include "infra/process_spawner.hpp"
#include "infra/utf8_path.hpp"

namespace fs = std::filesystem;

void touchCache(const fs::path& p) {
    std::error_code ec;
    fs::last_write_time(p, fs::file_time_type::clock::now(), ec);
}

void trimCache(const std::vector<fs::path>& dirs, uint64_t maxBytes) {
    struct Entry {
        fs::file_time_type used;
        uint64_t size;
        fs::path path;
    };
    std::vector<Entry> entries;
    uint64_t total = 0;
    std::error_code ec;
    for (auto& dir : dirs)
        for (auto& e : fs::directory_iterator(dir, ec)) {
            if (e.path().extension() == ".tmp") continue;  // 生成中
            uint64_t size = 0;
            if (e.is_directory(ec)) {
                for (auto& f : fs::directory_iterator(e.path(), ec)) size += f.file_size(ec);
            } else {
                size = e.file_size(ec);
            }
            entries.push_back({e.last_write_time(ec), size, e.path()});
            total += size;
        }
    if (total <= maxBytes) return;
    std::sort(entries.begin(), entries.end(), [](auto& a, auto& b) { return a.used < b.used; });
    for (auto& e : entries) {
        if (total <= maxBytes) break;
        fs::remove_all(e.path, ec);
        total -= e.size;
    }
}

MediaAssetGenerator::MediaAssetGenerator(VideoRepository& v, LibraryService& l, fs::path cacheDir, std::string ffmpeg, uint64_t max)
    : videos_(v), library_(l), cacheDir_(std::move(cacheDir)), ffmpeg_(std::move(ffmpeg)), maxCacheBytes_(max) {
    fs::create_directories(cacheDir_ / "images");
    std::error_code ec;
    for (auto& e : fs::directory_iterator(cacheDir_ / "images", ec))
        if (e.path().extension() == ".tmp") fs::remove(e.path(), ec);  // 前回途中で終わったもの
    thread_ = std::thread([this] { loop(); });
}
MediaAssetGenerator::~MediaAssetGenerator() {
    {
        std::lock_guard l(m_);
        stopping_ = true;
    }
    cv_.notify_all();
    thread_.join();
}

fs::path MediaAssetGenerator::target(const VideoDetail& v, AssetKind kind) const {
    return cacheDir_ / "images" / (v.summary.cacheKey() + (kind == AssetKind::sprite ? "_sprite.jpg" : "_thumb.jpg"));
}

MediaAssetGenerator::Asset MediaAssetGenerator::request(const VideoDetail& v, AssetKind kind) {
    auto file = target(v, kind);
    if (fs::exists(file)) {
        touchCache(file);
        return {AssetState::ready, file};
    }
    auto status = kind == AssetKind::sprite ? v.spriteStatus : v.thumbStatus;
    if (status == AssetStatus::failed) return {AssetState::failed, {}};
    push({v.summary.id, kind}, true);  // LRU で消えていた場合もここで作り直す
    return {AssetState::pending, {}};
}
void MediaAssetGenerator::enqueueThumbnails() {
    for (auto id : videos_.withoutThumbnail()) push({id, AssetKind::thumbnail}, false);
}

void MediaAssetGenerator::push(Job job, bool front) {
    {
        std::lock_guard l(m_);
        if (!queued_.insert(job).second) {
            if (!front) return;
            auto it = std::find(queue_.begin(), queue_.end(), job);
            if (it == queue_.end()) return;  // 生成中
            queue_.erase(it);
        }
        if (front) queue_.push_front(job);
        else queue_.push_back(job);
    }
    cv_.notify_all();
}

void MediaAssetGenerator::loop() {
    std::unique_lock l(m_);
    for (;;) {
        cv_.wait(l, [this] { return stopping_ || !queue_.empty(); });
        if (stopping_) return;
        auto job = queue_.front();
        queue_.pop_front();
        l.unlock();
        try {
            generate(job);
        } catch (const std::exception& e) {
            fprintf(stderr, "画像の生成: %s\n", e.what());
        }
        l.lock();
        queued_.erase(job);
    }
}

void MediaAssetGenerator::generate(Job job) {
    auto [id, kind] = job;
    auto v = videos_.detail(id);
    if (!v || library_.checkFile(*v) != FileStatus::ok) return;
    auto file = target(*v, kind);
    auto tmp = file;
    tmp += ".tmp";
    if (fs::exists(file)) return;
    auto input = library_.fullPath(*v);
    auto tmpUtf8 = pathToUtf8(tmp);
    auto args = kind == AssetKind::sprite ? buildSpriteCommand(ffmpeg_, *v, input, tmpUtf8)
                                          : buildThumbnailCommand(ffmpeg_, *v, input, tmpUtf8);
    bool ok = runAndCapture(args, std::chrono::minutes(kind == AssetKind::sprite ? 30 : 2), [this] { return stopping_.load(); }, true).has_value();
    std::error_code ec;
    ok = ok && fs::file_size(tmp, ec) > 0 && !ec;
    if (ok) fs::rename(tmp, file, ec);
    else fs::remove(tmp, ec);
    // 終了処理や取り外しによる失敗は記録せず、次の機会に作り直す
    if (!ok && (stopping_ || library_.checkFile(*v) != FileStatus::ok)) return;
    auto status = ok ? AssetStatus::ready : AssetStatus::failed;
    if (kind == AssetKind::sprite) videos_.setSpriteStatus(id, status);
    else videos_.setThumbStatus(id, status);
    if (ok) trimCache({cacheDir_ / "images", cacheDir_ / "subtitles"}, maxCacheBytes_);
}
