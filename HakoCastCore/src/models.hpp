#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

struct AudioTrack {
    int streamIndex = 0;
    std::string language, title, codec;
    int channels = 0;
};

struct SubtitleTrack {
    int streamIndex = 0;
    std::string language, title, codec;
    bool isText = false;
};

// ffprobe で得られる情報
struct MediaInfo {
    std::string title, container, videoCodec, pixFmt;
    double durationSec = 0;
    int width = 0, height = 0;  // 回転情報を反映した表示上の向き
    bool isHdr = false, isInterlaced = false;
    std::vector<AudioTrack> audio;
    std::vector<SubtitleTrack> subtitles;
};

struct RootFolder {
    int64_t id = 0;
    std::string path, name;
};

// 一覧表示用（視聴位置つき）
struct VideoSummary {
    int64_t id = 0, rootId = 0;
    std::string parentDir, fileName, title;
    double durationSec = 0;
    int width = 0, height = 0;
    bool isHdr = false;
    int64_t addedAt = 0;
    double positionSec = 0;
    bool isCompleted = false;
    int64_t fileSize = 0, modifiedAt = 0;
    // 画像や字幕のキャッシュを区別するために使う。ファイルが変われば別の値になる
    std::string cacheKey() const {
        return std::to_string(id) + "_" + std::to_string(fileSize) + "_" + std::to_string(modifiedAt);
    }
};

enum class AssetStatus { none = 0, ready = 1, failed = 2 };

struct VideoDetail {
    VideoSummary summary;
    std::string relativePath, container, videoCodec, pixFmt;
    bool isInterlaced = false;
    AssetStatus thumbStatus = AssetStatus::none, spriteStatus = AssetStatus::none;
    std::vector<AudioTrack> audio;
    std::vector<SubtitleTrack> subtitles;
};

// スキャン時の照合用
struct VideoFileState {
    int64_t id = 0, rootId = 0;
    std::string relativePath;
    int64_t fileSize = 0, modifiedAt = 0;
    bool missing = false;
};
