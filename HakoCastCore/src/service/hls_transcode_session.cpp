#include "service/hls_transcode_session.hpp"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <thread>

#include "infra/utf8_path.hpp"

namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {
constexpr int kWaitAhead = 5;     // この範囲の先の要求は、再起動せず完成を待つ
constexpr int kPauseAhead = 10;   // 60秒先まで作ったら一時停止
constexpr int kResumeAhead = 5;   // 30秒を切ったら再開
constexpr int kKeepBehind = 20;   // 2分より前のセグメントは削除
constexpr auto kPoll = 20ms;
constexpr auto kWaitLimit = 15s;

std::string readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
}  // namespace

HlsTranscodeSession::HlsTranscodeSession(TranscodePlan plan, fs::path dir, TranscodeSlots& slots, Clock::duration idle)
    : plan_(std::move(plan)), dir_(std::move(dir)), slots_(slots), idle_(idle) {
    fs::create_directories(dir_);
}
HlsTranscodeSession::~HlsTranscodeSession() { close(); }

SegmentStatus HlsTranscodeSession::begin(double startSec) {
    std::lock_guard l(m_);
    lastSegment_ = (int)std::clamp(startSec / kSegmentSec, 0.0, plan_.segmentCount() - 1.0);
    if (!(hasSlot_ = slots_.acquire())) return SegmentStatus::busy;
    return start(lastSegment_) ? SegmentStatus::ok : SegmentStatus::notFound;
}

void HlsTranscodeSession::close() {
    std::lock_guard l(m_);
    closed_ = true;
    stop();
    releaseSlot();
    std::error_code ec;
    fs::remove_all(dir_, ec);
}

void HlsTranscodeSession::releaseSlot() {
    if (hasSlot_) slots_.release();
    hasSlot_ = false;
}
void HlsTranscodeSession::stop() {
    proc_.terminate();
    paused_ = false;
}
void HlsTranscodeSession::reap() {
    if (!proc_.tryReap()) return;
    paused_ = false;
    if (hardware_ && head() < startSegment_) {  // 1つも作れずに終わった
        hardware_ = false;
        --starts_;  // やり直しは起動回数に数えない
        start(startSegment_);
    }
}
bool HlsTranscodeSession::start(int n) {
    if (closed_) return false;
    if (!hasSlot_ && !(hasSlot_ = slots_.acquire())) return false;
    stop();
    std::error_code ec;
    for (int i = n; i < plan_.segmentCount(); ++i) fs::remove(segmentPath(i), ec);
    startSegment_ = n;
    head_ = n - 1;
    ++starts_;
    proc_ = spawnProcess(buildTranscodeCommand(plan_, pathToUtf8(dir_), n, hardware_));
    if (!proc_) releaseSlot();
    return static_cast<bool>(proc_);
}
int HlsTranscodeSession::head() {
    // 古いセグメントは tick() が削除するため、先頭から数え直さず前回の続きから調べる
    while (fs::exists(segmentPath(head_ + 1))) ++head_;
    return head_;
}

SegmentResult HlsTranscodeSession::segment(int n) {
    if (n < 0 || n >= plan_.segmentCount()) return {};
    std::unique_lock l(m_);
    if (closed_) return {};
    touched_ = Clock::now();
    lastSegment_ = n;
    reap();
    const auto path = segmentPath(n);
    // 待てば作られる位置か。通り過ぎた位置（削除済み）は待っても作られない。
    // 判定の直後に完成することがあるため、必ずファイルの有無より先に調べる
    auto upcoming = [&] { return static_cast<bool>(proc_) && n > head() && n <= head_ + 1 + kWaitAhead; };
    bool wait = upcoming();
    if (!fs::exists(path)) {
        if (!wait) {
            if (!hasSlot_ && !(hasSlot_ = slots_.acquire())) return {SegmentStatus::busy, ""};
            if (!start(n)) return {};
        } else if (paused_) {
            proc_.resume();
            paused_ = false;
        }
    }
    for (auto limit = Clock::now() + kWaitLimit; Clock::now() < limit;) {
        reap();
        wait = upcoming();
        if (fs::exists(path)) {
            captureInit();
            // Windows では、完成直後のファイルを他のプログラムが開いていて読めないことがある。空なら読み直す
            if (auto data = readFile(path); !data.empty()) return {SegmentStatus::ok, std::move(data)};
        } else if (closed_ || !wait) {  // 終了された、変換が終わった、または別の位置へシークされた
            return {};
        }
        l.unlock();
        std::this_thread::sleep_for(kPoll);
        l.lock();
    }
    return {};
}

// 先頭セグメントが完成していれば init.mp4 も書き終わっている。再起動後も同じ内容なので最初の1回だけ読む
bool HlsTranscodeSession::captureInit() {
    if (init_.empty() && fs::exists(segmentPath(startSegment_))) init_ = readFile(dir_ / "init.mp4");
    return !init_.empty();
}
SegmentResult HlsTranscodeSession::init() {
    std::unique_lock l(m_);
    touched_ = Clock::now();
    for (auto limit = Clock::now() + kWaitLimit; Clock::now() < limit;) {
        if (closed_) return {};
        reap();
        if (captureInit()) return {SegmentStatus::ok, init_};
        if (!proc_) return {};
        l.unlock();
        std::this_thread::sleep_for(kPoll);
        l.lock();
    }
    return {};
}

std::string HlsTranscodeSession::playlist() const {
    std::ostringstream o;
    o << "#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-TARGETDURATION:" << kSegmentSec + 1
      << "\n#EXT-X-PLAYLIST-TYPE:VOD\n#EXT-X-INDEPENDENT-SEGMENTS\n#EXT-X-MAP:URI=\"init.mp4\"\n";
    for (int i = 0; i < plan_.segmentCount(); ++i)
        o << "#EXTINF:" << std::min<double>(kSegmentSec, plan_.durationSec - i * kSegmentSec) << ",\nseg_" << i << ".m4s\n";
    o << "#EXT-X-ENDLIST\n";
    return o.str();
}

void HlsTranscodeSession::tick() {
    std::lock_guard l(m_);
    if (closed_) return;
    reap();
    captureInit();
    if (Clock::now() - touched_ > idle_) {
        stop();
        releaseSlot();
        return;
    }
    std::error_code ec;
    for (int i = lastSegment_ - kKeepBehind - 1; i >= 0 && fs::remove(segmentPath(i), ec); --i) {}
    if (!proc_) return;
    int ahead = head() - std::max(lastSegment_, startSegment_);
    if (!paused_ && ahead >= kPauseAhead) paused_ = proc_.suspend();
    else if (paused_ && ahead < kResumeAhead) paused_ = !proc_.resume();
}
