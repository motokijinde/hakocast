#include "service/subtitle_cache.hpp"

#include <fstream>
#include <sstream>

#include "infra/ffmpeg_command_builder.hpp"
#include "infra/process_spawner.hpp"
#include "infra/utf8_path.hpp"
#include "service/media_asset_generator.hpp"

namespace fs = std::filesystem;

void SubtitleCache::prepare(const VideoDetail& v, const std::string& path) {
    std::vector<int> streams;
    for (auto& t : v.subtitles)
        if (t.isText) streams.push_back(t.streamIndex);
    auto out = target(v);
    auto key = pathToUtf8(out);
    std::lock_guard l(m_);
    if (streams.empty() || fs::exists(out)) return;
    auto it = jobs_.find(key);
    // 実行中なら任せる。失敗して終わっていれば、もう一度試す
    if (it != jobs_.end() && it->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
    jobs_[key] = std::async(std::launch::async, [this, out, path, streams] {
        std::error_code ec;
        auto tmp = out;
        tmp += ".tmp";
        fs::remove_all(tmp, ec);
        fs::create_directories(tmp, ec);
        bool ok = runAndCapture(buildSubtitleCommand(ffmpeg_, path, streams, pathToUtf8(tmp)), std::chrono::minutes(30),
                                [this] { return cancel_.load(); })
                      .has_value();
        if (ok) fs::rename(tmp, out, ec);
        else fs::remove_all(tmp, ec);
        return ok && !ec;
    });
}

std::optional<std::string> SubtitleCache::get(const VideoDetail& v, int index, const std::function<bool()>& giveUp) {
    auto out = target(v);
    auto key = pathToUtf8(out);
    std::shared_future<bool> job;
    {
        std::lock_guard l(m_);
        if (auto it = jobs_.find(key); it != jobs_.end()) job = it->second;
    }
    while (job.valid() && job.wait_for(std::chrono::milliseconds(100)) != std::future_status::ready)
        if (giveUp() || cancel_) return std::nullopt;
    std::ifstream f(out / (std::to_string(index) + ".vtt"), std::ios::binary);
    if (!f) return std::nullopt;
    touchCache(out);
    std::stringstream ss;
    ss << f.rdbuf();
    auto body = ss.str();
    // 映像は 0 秒始まりの fMP4 なので、時刻の対応も 0 = 0
    if (body.starts_with("WEBVTT")) body.insert(6, "\nX-TIMESTAMP-MAP=MPEGTS:0,LOCAL:00:00:00.000");
    return body;
}
