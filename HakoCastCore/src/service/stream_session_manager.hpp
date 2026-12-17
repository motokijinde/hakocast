#pragma once
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "models.hpp"
#include "service/hls_transcode_session.hpp"
#include "service/subtitle_cache.hpp"

struct StreamConfig {
    std::filesystem::path cacheDir;
    std::string ffmpeg = "ffmpeg";
    int maxTranscodes = 2;
    std::chrono::milliseconds idle = std::chrono::seconds(60);     // 無通信で ffmpeg を止めるまで
    std::chrono::milliseconds expire = std::chrono::hours(24);     // 無通信でセッションを捨てるまで
};

struct StreamOptions {
    Quality quality = Quality::original;
    std::optional<int> audio, burnSubtitle;  // stream_index。audio 省略時は先頭の音声
    double startSec = 0;
};

struct StreamSession {
    std::string id;
    VideoDetail video;
    std::string path;
    std::unique_ptr<HlsTranscodeSession> hls;  // 直接再生なら空
    std::atomic<std::chrono::steady_clock::time_point> touched{std::chrono::steady_clock::now()};
    std::atomic<bool> closed{false};
};

bool canPlayDirectly(const VideoDetail& v, const StreamOptions& o);

class StreamSessionManager {
public:
    explicit StreamSessionManager(StreamConfig config);
    ~StreamSessionManager() { shutdown(); }

    struct Created {
        std::shared_ptr<StreamSession> session;  // 失敗時は空
        bool busy = false;  // 同時変換数の上限
    };
    Created create(const VideoDetail& v, const std::string& path, const StreamOptions& o);
    std::shared_ptr<StreamSession> find(const std::string& id);
    bool close(const std::string& id);
    void closeAll();
    int activeCount();  // 直近に通信のあったセッション数
    void shutdown();  // HTTP サーバーを止める前に呼ぶと、待機中の要求がすぐ終わる
    SubtitleCache& subtitles() { return subtitles_; }

private:
    void loop();
    StreamConfig config_;
    TranscodeSlots slots_;
    SubtitleCache subtitles_;
    std::mutex m_;
    std::condition_variable cv_;
    bool stopping_ = false;
    std::map<std::string, std::shared_ptr<StreamSession>> sessions_;
    std::thread thread_;
};
