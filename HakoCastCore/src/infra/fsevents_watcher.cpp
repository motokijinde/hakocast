#include "infra/fsevents_watcher.hpp"

FsEventsWatcher::FsEventsWatcher(Callback cb)
    : callback_(std::move(cb)), queue_(dispatch_queue_create("hakocast.fsevents", DISPATCH_QUEUE_SERIAL)) {}
FsEventsWatcher::~FsEventsWatcher() {
    stop();
    dispatch_release(queue_);
}

void FsEventsWatcher::stop() {
    if (!stream_) return;
    FSEventStreamStop(stream_);
    FSEventStreamInvalidate(stream_);
    FSEventStreamRelease(stream_);
    stream_ = nullptr;
    dispatch_sync_f(queue_, nullptr, [](void*) {});  // 実行中のコールバックが終わるまで待つ
}

void FsEventsWatcher::watch(const std::vector<std::string>& paths) {
    stop();
    if (paths.empty()) return;
    auto list = CFArrayCreateMutable(nullptr, 0, &kCFTypeArrayCallBacks);
    for (auto& p : paths)
        if (auto s = CFStringCreateWithFileSystemRepresentation(nullptr, p.c_str())) {
            CFArrayAppendValue(list, s);
            CFRelease(s);
        }
    FSEventStreamContext ctx{0, this, nullptr, nullptr, nullptr};
    auto cb = [](ConstFSEventStreamRef, void* self, size_t n, void* raw, const FSEventStreamEventFlags*, const FSEventStreamEventId*) {
        auto changed = static_cast<char**>(raw);
        for (size_t i = 0; i < n; ++i) static_cast<FsEventsWatcher*>(self)->callback_(changed[i]);
    };
    stream_ = FSEventStreamCreate(nullptr, cb, &ctx, list, kFSEventStreamEventIdSinceNow, 1.0, kFSEventStreamCreateFlagWatchRoot);
    CFRelease(list);
    if (!stream_) return;
    FSEventStreamSetDispatchQueue(stream_, queue_);
    FSEventStreamStart(stream_);
}
