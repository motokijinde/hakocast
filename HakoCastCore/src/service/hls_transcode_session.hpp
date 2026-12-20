#pragma once
#include <atomic>
#include <chrono>
#include <filesystem>
#include <mutex>
#include <string>

#include "infra/ffmpeg_command_builder.hpp"
#include "infra/process_spawner.hpp"

// 同時に変換できる数の枠
class TranscodeSlots {
public:
    explicit TranscodeSlots(int max) : free_(max) {}
    bool acquire() {
        int n = free_;
        while (n > 0)
            if (free_.compare_exchange_weak(n, n - 1)) return true;
        return false;
    }
    void release() { ++free_; }

private:
    std::atomic<int> free_;
};

enum class SegmentStatus { ok, notFound, busy };
struct SegmentResult {
    SegmentStatus status = SegmentStatus::notFound;
    std::string data;
};

// 1回の再生ぶんの ffmpeg と一時ファイルを管理する
class HlsTranscodeSession {
public:
    using Clock = std::chrono::steady_clock;
    HlsTranscodeSession(TranscodePlan plan, std::filesystem::path dir, TranscodeSlots& slots, Clock::duration idle);
    ~HlsTranscodeSession();

    SegmentStatus begin(double startSec);  // busy:枠が空いていない、notFound:ffmpeg を起動できない
    SegmentResult segment(int n);
    SegmentResult init();
    std::string playlist() const;
    const TranscodePlan& plan() const { return plan_; }
    void tick();   // 先読みの制限、古いセグメントの削除、無通信時の停止
    void close();  // 待機中の要求も含めて終わらせる
    int starts() const { return starts_; }  // ffmpeg の起動回数（テスト用）

private:
    std::filesystem::path segmentPath(int n) const { return dir_ / ("seg_" + std::to_string(n) + ".m4s"); }
    // 以下は m_ をロックした状態で呼ぶ
    bool start(int n);
    void stop();
    void reap();
    int head();  // 今回の起動で生成済みの末尾
    bool captureInit();
    void releaseSlot();

    const TranscodePlan plan_;
    const std::filesystem::path dir_;
    TranscodeSlots& slots_;
    const Clock::duration idle_;
    std::mutex m_;
    ProcessHandle proc_;
    bool paused_ = false, closed_ = false, hasSlot_ = false;
#ifdef _WIN32
    bool hardware_ = true;  // GPU で変換できなければ false にして、CPU でやり直す
#else
    bool hardware_ = false;
#endif
    int startSegment_ = 0, lastSegment_ = 0, head_ = -1;
    std::atomic<int> starts_{0};
    std::string init_;
    Clock::time_point touched_ = Clock::now();
};
