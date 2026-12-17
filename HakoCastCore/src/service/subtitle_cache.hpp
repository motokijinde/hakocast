#pragma once
#include <atomic>
#include <filesystem>
#include <functional>
#include <future>
#include <map>
#include <mutex>
#include <optional>
#include <string>

#include "models.hpp"

// テキスト字幕の WebVTT を抽出して保存する。動画ごとに1回だけ抽出し、ファイルが変わればやり直す
class SubtitleCache {
public:
    SubtitleCache(std::filesystem::path dir, std::string ffmpeg) : dir_(std::move(dir)), ffmpeg_(std::move(ffmpeg)) {}
    ~SubtitleCache() { cancel_ = true; }  // 抽出中の future の破棄が終了を待つ

    void prepare(const VideoDetail& v, const std::string& path);  // 裏で抽出を始める
    // 抽出が終わるまで待つ。giveUp が true を返すか失敗した場合は nullopt
    std::optional<std::string> get(const VideoDetail& v, int streamIndex, const std::function<bool()>& giveUp);
    void cancel() { cancel_ = true; }

private:
    std::filesystem::path target(const VideoDetail& v) const { return dir_ / v.summary.cacheKey(); }
    std::filesystem::path dir_;
    std::string ffmpeg_;
    std::atomic<bool> cancel_{false};
    std::mutex m_;
    std::map<std::string, std::shared_future<bool>> jobs_;
};
