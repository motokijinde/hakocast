#include "service/library_service.hpp"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <filesystem>
#include <set>

#include "infra/path_guard.hpp"

namespace fs = std::filesystem;

namespace {
constexpr int64_t kSettleSec = 5;                 // 最終変更からこの秒数が経てば書き込み完了とみなす
constexpr int64_t kKeepMissingSec = 30LL * 86400;

bool isVideoFile(const std::string& name) {
    static const std::set<std::string> exts{".mkv", ".mp4", ".m4v", ".mov", ".avi", ".ts", ".m2ts", ".mts", ".wmv",
                                            ".webm", ".flv", ".mpg", ".mpeg", ".vob", ".ogm", ".asf", ".3gp"};
    auto e = fs::path(name).extension().string();
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return std::tolower(c); });
    return exts.contains(e);
}
}  // namespace

bool LibraryService::isOnline(const RootFolder& f) {
    DIR* d = opendir(f.path.c_str());
    if (!d) return false;
    closedir(d);
    return true;
}

int64_t LibraryService::addFolder(const std::string& path) {
    std::error_code ec;
    auto p = fs::canonical(path, ec);
    if (ec || !fs::is_directory(p, ec)) throw FolderError("フォルダが見つかりません");
    for (auto& f : folders_.all()) {
        if (p == fs::path(f.path)) throw FolderError("すでに登録されています");
        if (isInside(f.path, p)) throw FolderError("登録済みの「" + f.name + "」の中にあるフォルダです");
        if (isInside(p, f.path)) throw FolderError("登録済みの「" + f.name + "」が、このフォルダの中にあります");
    }
    auto name = p.filename().string();
    return folders_.add(p.string(), name.empty() ? p.string() : name, now_());
}

void LibraryService::removeFolder(int64_t id) {
    ++cancel_;
    std::lock_guard l(scanMutex_);
    --cancel_;
    folders_.remove(id);
}

FileStatus LibraryService::checkFile(const VideoDetail& v) {
    auto f = folders_.find(v.summary.rootId);
    if (!f || !isOnline(*f)) return FileStatus::offline;
    auto path = fs::path(f->path) / v.relativePath;
    struct stat st;
    if (stat(path.c_str(), &st) == 0) return isInside(f->path, path) ? FileStatus::ok : FileStatus::missing;
    if (errno != ENOENT && errno != ENOTDIR) return FileStatus::offline;  // 権限や I/O の問題は消失とみなさない
    if (!isOnline(*f)) return FileStatus::offline;  // 確認中に取り外された場合
    videos_.markMissing(v.summary.id, now_());
    return FileStatus::missing;
}

std::string LibraryService::fullPath(const VideoDetail& v) {
    auto f = folders_.find(v.summary.rootId);
    return f ? (fs::path(f->path) / v.relativePath).string() : "";
}

bool LibraryService::walk(const std::string& root, const std::string& rel, Walk& out) {
    DIR* d = opendir((rel.empty() ? root : root + "/" + rel).c_str());
    if (!d) return false;
    std::vector<std::string> dirs;
    bool ok = true;
    for (;;) {
        errno = 0;
        dirent* e = readdir(d);
        if (!e) {
            ok = errno == 0;
            break;
        }
        std::string name = e->d_name;
        if (name.starts_with('.')) continue;  // 隠しファイル、macOS の "._" ファイル
        auto r = rel.empty() ? name : rel + "/" + name;
        struct stat st;
        if (lstat((root + "/" + r).c_str(), &st) != 0) {
            if (errno != ENOENT) out.unreadable.push_back(r);
            continue;
        }
        // シンボリックリンクは循環やフォルダ外参照を避けるため辿らない
        if (S_ISDIR(st.st_mode)) dirs.push_back(r);
        else if (S_ISREG(st.st_mode) && isVideoFile(name))
            out.files[r] = {st.st_size, st.st_mtimespec.tv_sec, std::max(st.st_mtimespec.tv_sec, st.st_ctimespec.tv_sec)};
    }
    closedir(d);
    if (!ok) return false;
    for (auto& r : dirs) {
        if (cancel_) return true;
        if (!walk(root, r, out)) out.unreadable.push_back(r);
    }
    return true;
}

std::optional<MediaInfo> LibraryService::probe(const std::string& path, const Found& f) {
    auto key = std::make_pair(f.size, f.modifiedAt);
    if (auto it = failed_.find(path); it != failed_.end() && it->second == key) return std::nullopt;
    auto m = probe_(path);
    if (m) failed_.erase(path);
    else if (!isCancelled()) failed_[path] = key;
    return m;
}

ScanResult LibraryService::scan(int64_t rootId) {
    std::lock_guard l(scanMutex_);
    ScanResult r;
    auto folder = folders_.find(rootId);
    Walk w;
    if (!folder || !walk(folder->path, "", w) || !isOnline(*folder)) {
        r.online = false;
        return r;
    }
    auto cancelled = [&] { return r.cancelled = cancel_ > 0; };
    if (cancelled()) return r;

    const auto now = now_();
    auto settled = [&](const Found& f) { return now - f.changedAt >= kSettleSec; };
    auto unreadable = [&](const std::string& rel) {
        return std::any_of(w.unreadable.begin(), w.unreadable.end(),
                           [&](auto& d) { return rel == d || rel.starts_with(d + "/"); });
    };

    // 1. 登録済みファイル
    std::vector<VideoFileState> gone;
    auto fresh = w.files;
    for (auto& v : videos_.states(rootId)) {
        auto it = w.files.find(v.relativePath);
        if (it == w.files.end()) {
            if (!unreadable(v.relativePath)) gone.push_back(v);
            continue;
        }
        fresh.erase(v.relativePath);
        auto& f = it->second;
        if (v.missing) {
            videos_.clearMissing(v.id);
            ++r.restored;
        }
        if (f.size == v.fileSize && f.modifiedAt == v.modifiedAt) continue;
        if (cancelled()) return r;
        if (!settled(f)) ++r.pending;
        else if (auto m = probe(folder->path + "/" + v.relativePath, f)) {
            videos_.updateMedia(v.id, v.relativePath, f.size, f.modifiedAt, *m);
            ++r.updated;
        } else if (cancelled()) return r;
        else ++r.failed;
    }

    // 2. 移動・リネーム：サイズと更新日時の組が、消失側・新規側とも1件だけの場合に同じ動画とみなす
    using Key = std::pair<int64_t, int64_t>;
    std::map<Key, std::vector<VideoFileState>> lost;
    std::map<Key, int> freshCount;
    for (auto& v : gone) lost[{v.fileSize, v.modifiedAt}].push_back(v);
    for (auto& [rel, f] : fresh) ++freshCount[{f.size, f.modifiedAt}];
    if (!fresh.empty())
        for (auto& v : videos_.statesOutside(rootId)) {
            Key key{v.fileSize, v.modifiedAt};
            if (!freshCount.contains(key)) continue;
            // 移動元のフォルダがまだ再スキャンされていないこともあるため、実ファイルの有無を確かめる
            bool missing = v.missing;
            if (auto d = missing ? std::nullopt : videos_.detail(v.id)) missing = checkFile(*d) == FileStatus::missing;
            if (missing) lost[key].push_back(v);
        }
    std::set<int64_t> movedIds;

    // 3. 新規ファイル
    for (auto& [rel, f] : fresh) {
        if (cancelled()) return r;
        Key key{f.size, f.modifiedAt};
        if (auto it = lost.find(key); it != lost.end() && it->second.size() == 1 && freshCount[key] == 1) {
            videos_.relocate(it->second[0].id, rootId, rel);
            movedIds.insert(it->second[0].id);
            ++r.moved;
        } else if (!settled(f)) ++r.pending;
        else if (auto m = probe(folder->path + "/" + rel, f)) {
            videos_.insert(rootId, rel, f.size, f.modifiedAt, *m, now);
            ++r.added;
        } else if (cancelled()) return r;
        else ++r.failed;
    }

    // 4. 消失の記録と、30日経過したレコードの削除。解析中に取り外された場合は何もしない
    if (!isOnline(*folder)) return r;
    for (auto& v : gone)
        if (!v.missing && !movedIds.contains(v.id)) {
            videos_.markMissing(v.id, now);
            ++r.missing;
        }
    if (w.unreadable.empty()) r.purged = videos_.purgeMissing(rootId, now - kKeepMissingSec);
    return r;
}
