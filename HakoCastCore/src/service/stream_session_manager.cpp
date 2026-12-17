#include "service/stream_session_manager.hpp"

#include <algorithm>

#include "infra/crypto_token_generator.hpp"

namespace fs = std::filesystem;

namespace {
void closeSession(StreamSession& s) {
    s.closed = true;
    if (s.hls) s.hls->close();
}
}  // namespace

bool canPlayDirectly(const VideoDetail& v, const StreamOptions& o) {
    auto& s = v.summary;
    if (v.container.find("mp4") == std::string::npos || v.videoCodec != "h264" || v.pixFmt != "yuv420p" || s.isHdr || v.isInterlaced)
        return false;
    if (!v.subtitles.empty() || o.burnSubtitle) return false;
    if (!v.audio.empty() && (v.audio[0].codec != "aac" || (o.audio && *o.audio != v.audio[0].streamIndex))) return false;
    // 指定画質が元の解像度以上なら変換する意味がない
    auto same = outputSize(s.width, s.height, Quality::original);
    return o.quality == Quality::original || outputSize(s.width, s.height, o.quality) == same;
}

StreamSessionManager::StreamSessionManager(StreamConfig c)
    : config_(std::move(c)), slots_(config_.maxTranscodes), subtitles_(config_.cacheDir / "subtitles", config_.ffmpeg) {
    std::error_code ec;
    fs::remove_all(config_.cacheDir / "sessions", ec);  // 前回異常終了したときの残り
    fs::create_directories(config_.cacheDir / "sessions");
    thread_ = std::thread([this] { loop(); });
}

StreamSessionManager::Created StreamSessionManager::create(const VideoDetail& v, const std::string& path, const StreamOptions& o) {
    auto s = std::make_shared<StreamSession>();
    s->id = randomHex(16);
    s->video = v;
    s->path = path;
    if (!canPlayDirectly(v, o)) {
        TranscodePlan p;
        p.ffmpeg = config_.ffmpeg;
        p.input = path;
        p.isHdr = v.summary.isHdr;
        p.isInterlaced = v.isInterlaced;
        p.source = {v.summary.width, v.summary.height};
        p.output = outputSize(p.source.width, p.source.height, o.quality);
        p.audioStream = o.audio;
        if (!p.audioStream && !v.audio.empty()) p.audioStream = v.audio[0].streamIndex;
        p.burnSubtitle = o.burnSubtitle;
        p.durationSec = v.summary.durationSec;
        s->hls = std::make_unique<HlsTranscodeSession>(p, config_.cacheDir / "sessions" / s->id, slots_, config_.idle);
        if (auto st = s->hls->begin(o.startSec); st != SegmentStatus::ok) return {nullptr, st == SegmentStatus::busy};
        subtitles_.prepare(v, path);
    }
    std::lock_guard l(m_);
    if (stopping_) return {nullptr, true};
    sessions_[s->id] = s;
    return {s, false};
}

std::shared_ptr<StreamSession> StreamSessionManager::find(const std::string& id) {
    std::lock_guard l(m_);
    auto it = sessions_.find(id);
    if (it == sessions_.end()) return nullptr;
    it->second->touched = std::chrono::steady_clock::now();
    return it->second;
}

bool StreamSessionManager::close(const std::string& id) {
    std::shared_ptr<StreamSession> s;
    {
        std::lock_guard l(m_);
        auto it = sessions_.find(id);
        if (it == sessions_.end()) return false;
        s = it->second;
        sessions_.erase(it);
    }
    closeSession(*s);
    return true;
}
int StreamSessionManager::activeCount() {
    std::lock_guard l(m_);
    auto now = std::chrono::steady_clock::now();
    return (int)std::count_if(sessions_.begin(), sessions_.end(), [&](auto& s) { return now - s.second->touched.load() <= config_.idle; });
}
void StreamSessionManager::closeAll() {
    decltype(sessions_) all;
    {
        std::lock_guard l(m_);
        all.swap(sessions_);
    }
    for (auto& [id, s] : all) closeSession(*s);
}
void StreamSessionManager::shutdown() {
    {
        std::lock_guard l(m_);
        stopping_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
    subtitles_.cancel();
    closeAll();
}

void StreamSessionManager::loop() {
    std::unique_lock l(m_);
    while (!cv_.wait_for(l, std::chrono::milliseconds(250), [this] { return stopping_; })) {
        auto now = std::chrono::steady_clock::now();
        std::vector<std::shared_ptr<StreamSession>> active, expired;
        for (auto it = sessions_.begin(); it != sessions_.end();) {
            bool old = now - it->second->touched.load() > config_.expire;
            (old ? expired : active).push_back(it->second);
            it = old ? sessions_.erase(it) : std::next(it);
        }
        l.unlock();
        for (auto& s : expired) closeSession(*s);
        for (auto& s : active)
            if (s->hls) s->hls->tick();
        expired.clear();
        active.clear();
        l.lock();
    }
}
