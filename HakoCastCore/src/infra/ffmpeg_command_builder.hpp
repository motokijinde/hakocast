#pragma once
#include <optional>
#include <string>
#include <vector>

#include "models.hpp"

constexpr int kSegmentSec = 6;

enum class Quality { original, p1080, p720, p480 };
std::optional<Quality> parseQuality(const std::string& s);

struct VideoSize {
    int width, height;
    bool operator==(const VideoSize&) const = default;
};
// 縦横比を保って収める。拡大はせず、結果は偶数にそろえる
VideoSize outputSize(int width, int height, Quality q);

// 1回の再生で使う変換設定。作成後は変わらない
struct TranscodePlan {
    std::string ffmpeg, input;
    bool isHdr = false, isInterlaced = false;
    VideoSize source{}, output{};
    std::optional<int> audioStream, burnSubtitle;  // ffprobe の stream_index
    double durationSec = 0;

    int videoBitrate() const;
    // 0.5秒未満の端数は、中身のない末尾セグメントになるため切り捨てる
    int segmentCount() const;
};

// シークプレビュー用の画像。コマ k は k * intervalSec 秒以前で最も近いキーフレーム
struct SpriteLayout {
    double intervalSec;
    int count, columns, rows, tileWidth, tileHeight;
};
SpriteLayout spriteLayout(const VideoSummary& v);

std::vector<std::string> buildThumbnailCommand(const std::string& ffmpeg, const VideoDetail& v, const std::string& input,
                                               const std::string& output);
std::vector<std::string> buildSpriteCommand(const std::string& ffmpeg, const VideoDetail& v, const std::string& input,
                                            const std::string& output);
// hardware は Windows だけで使う。false なら読み込みも書き出しも CPU で行う
std::vector<std::string> buildTranscodeCommand(const TranscodePlan& p, const std::string& dir, int startSegment, bool hardware = true);
// テキスト字幕すべてを1回の読み込みで {dir}/{stream_index}.vtt に書き出す
std::vector<std::string> buildSubtitleCommand(const std::string& ffmpeg, const std::string& input,
                                              const std::vector<int>& streams, const std::string& dir);
