#pragma once
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>

#include "repository/video_repository.hpp"
#include "service/library_service.hpp"

// 最近使ったことを記録する（LRU の判定には更新日時を使う）
void touchCache(const std::filesystem::path& p);
// dirs 直下の項目を古い順に削除し、合計を maxBytes 以下にする
void trimCache(const std::vector<std::filesystem::path>& dirs, uint64_t maxBytes);

enum class AssetKind { thumbnail, sprite };
enum class AssetState { ready, pending, failed };

// サムネイルとスプライトを、低い優先度で1つずつ生成する
class MediaAssetGenerator {
public:
    MediaAssetGenerator(VideoRepository& videos, LibraryService& library, std::filesystem::path cacheDir, std::string ffmpeg,
                        uint64_t maxCacheBytes = 2ULL << 30);
    ~MediaAssetGenerator();

    struct Asset {
        AssetState state;
        std::filesystem::path file;  // ready のときだけ
    };
    Asset request(const VideoDetail& v, AssetKind kind);  // 未生成なら優先的に生成する
    void enqueueThumbnails();                             // サムネイルがない動画をすべて予約する

private:
    using Job = std::pair<int64_t, AssetKind>;
    std::filesystem::path target(const VideoDetail& v, AssetKind kind) const;
    void push(Job job, bool front);
    void loop();
    void generate(Job job);

    VideoRepository& videos_;
    LibraryService& library_;
    const std::filesystem::path cacheDir_;
    const std::string ffmpeg_;
    const uint64_t maxCacheBytes_;
    std::atomic<bool> stopping_{false};
    std::mutex m_;
    std::condition_variable cv_;
    std::deque<Job> queue_;
    std::set<Job> queued_;
    std::thread thread_;
};
