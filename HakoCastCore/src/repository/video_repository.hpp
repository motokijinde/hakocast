#pragma once
#include <optional>
#include <string>
#include <vector>

#include "models.hpp"
#include "repository/database.hpp"

class VideoRepository {
public:
    explicit VideoRepository(Database& db) : db_(db) {}

    // スキャン用
    std::vector<VideoFileState> states(int64_t rootId);
    std::vector<VideoFileState> statesOutside(int64_t rootId);  // 他の登録フォルダの分
    int64_t insert(int64_t rootId, const std::string& rel, int64_t size, int64_t mtime, const MediaInfo& m, int64_t now);
    void updateMedia(int64_t id, const std::string& rel, int64_t size, int64_t mtime, const MediaInfo& m);
    void relocate(int64_t id, int64_t rootId, const std::string& rel);
    void markMissing(int64_t id, int64_t now);
    void clearMissing(int64_t id);
    int purgeMissing(int64_t rootId, int64_t before);
    int count(int64_t rootId);

    // サムネイル・スプライト用
    std::vector<int64_t> withoutThumbnail();
    void setThumbStatus(int64_t id, AssetStatus s);
    void setSpriteStatus(int64_t id, AssetStatus s);

    // 閲覧用（消失中の動画は含まない）
    std::vector<VideoSummary> browse(int64_t rootId, const std::string& dir);
    std::vector<std::string> subdirectories(int64_t rootId, const std::string& dir);
    std::vector<VideoSummary> search(const std::string& query);
    std::vector<VideoSummary> searchUnder(int64_t rootId, const std::string& dir, const std::string& query);
    std::vector<VideoSummary> recentlyAdded(int limit);
    std::vector<VideoSummary> continueWatching(int limit);
    std::optional<VideoDetail> detail(int64_t id);  // 消失中でも返す

private:
    void replaceTracks(int64_t id, const MediaInfo& m);
    Database& db_;
};
