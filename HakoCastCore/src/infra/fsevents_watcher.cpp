#include "infra/fsevents_watcher.hpp"

#ifdef __APPLE__
#include <CoreServices/CoreServices.h>

struct FsEventsWatcher::Impl {
    Callback callback;
    dispatch_queue_t queue;
    FSEventStreamRef stream = nullptr;

    explicit Impl(Callback cb)
        : callback(std::move(cb)), queue(dispatch_queue_create("hakocast.fsevents", DISPATCH_QUEUE_SERIAL)) {}
    ~Impl() {
        stop();
        dispatch_release(queue);
    }

    void stop() {
        if (!stream) return;
        FSEventStreamStop(stream);
        FSEventStreamInvalidate(stream);
        FSEventStreamRelease(stream);
        stream = nullptr;
        dispatch_sync_f(queue, nullptr, [](void*) {});  // 実行中のコールバックが終わるまで待つ
    }

    void watch(const std::vector<std::string>& paths) {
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
            for (size_t i = 0; i < n; ++i) static_cast<Impl*>(self)->callback(changed[i]);
        };
        stream = FSEventStreamCreate(nullptr, cb, &ctx, list, kFSEventStreamEventIdSinceNow, 1.0, kFSEventStreamCreateFlagWatchRoot);
        CFRelease(list);
        if (!stream) return;
        FSEventStreamSetDispatchQueue(stream, queue);
        FSEventStreamStart(stream);
    }
};

FsEventsWatcher::FsEventsWatcher(Callback cb) : impl_(std::make_unique<Impl>(std::move(cb))) {}
FsEventsWatcher::~FsEventsWatcher() = default;
void FsEventsWatcher::watch(const std::vector<std::string>& paths) { impl_->watch(paths); }
#elif defined(_WIN32)
#include <windows.h>
#include <dbt.h>

#include <algorithm>
#include <chrono>
#include <set>
#include <thread>

#include "infra/utf8_path.hpp"

struct FsEventsWatcher::Impl {
    using Clock = std::chrono::steady_clock;

    struct Entry {
        std::string root;
        HANDLE dir = INVALID_HANDLE_VALUE;
        HANDLE event = nullptr;
        HDEVNOTIFY devNotify = nullptr;
        OVERLAPPED ov{};
        std::vector<char> buf = std::vector<char>(65536);
        bool pending = false;
    };

    Callback callback;
    HANDLE stopEvent = nullptr;
    std::thread thread;
    std::vector<std::unique_ptr<Entry>>* activeEntries = nullptr;
    Clock::time_point* activeRetryAt = nullptr;

    explicit Impl(Callback cb) : callback(std::move(cb)) {}
    ~Impl() { stop(); }

    void stop() {
        if (stopEvent) SetEvent(stopEvent);
        if (thread.joinable()) thread.join();
        if (stopEvent) {
            CloseHandle(stopEvent);
            stopEvent = nullptr;
        }
    }

    static bool issueRead(Entry& e) {
        ResetEvent(e.event);
        e.ov = {};
        e.ov.hEvent = e.event;
        constexpr DWORD kFilter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_SIZE |
                                  FILE_NOTIFY_CHANGE_LAST_WRITE;
        e.pending = ReadDirectoryChangesW(e.dir, e.buf.data(), static_cast<DWORD>(e.buf.size()), TRUE, kFilter, nullptr,
                                          &e.ov, nullptr) != 0;
        return e.pending;
    }

    static bool open(Entry& e, HWND notifyWnd) {
        e.dir = CreateFileW(utf8ToPath(e.root).wstring().c_str(), FILE_LIST_DIRECTORY,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                            FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (e.dir == INVALID_HANDLE_VALUE) return false;
        if (notifyWnd) {
            DEV_BROADCAST_HANDLE filter{};
            filter.dbch_size = sizeof filter;
            filter.dbch_devicetype = DBT_DEVTYP_HANDLE;
            filter.dbch_handle = e.dir;
            e.devNotify = RegisterDeviceNotificationW(notifyWnd, &filter, DEVICE_NOTIFY_WINDOW_HANDLE);
        }
        if (issueRead(e)) return true;
        close(e);
        return false;
    }

    static void close(Entry& e) {
        if (e.devNotify) {
            UnregisterDeviceNotification(e.devNotify);
            e.devNotify = nullptr;
        }
        if (e.dir == INVALID_HANDLE_VALUE) return;
        if (e.pending) {
            CancelIoEx(e.dir, &e.ov);
            DWORD unused = 0;
            GetOverlappedResult(e.dir, &e.ov, &unused, TRUE);
            e.pending = false;
        }
        CloseHandle(e.dir);
        e.dir = INVALID_HANDLE_VALUE;
        ResetEvent(e.event);  // シグナルを残すと、待機がすぐ戻り続ける
    }

    // 「ハードウェアの安全な取り外し」を受け取ったら監視ハンドルを即座に閉じる
    static LRESULT CALLBACK deviceWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
        if (msg == WM_DEVICECHANGE) {
            auto* self = reinterpret_cast<Impl*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
            if (self && self->activeEntries && self->activeRetryAt) {
                if (wp == DBT_DEVICEQUERYREMOVE && lp) {
                    auto* hdr = reinterpret_cast<DEV_BROADCAST_HDR*>(lp);
                    if (hdr->dbch_devicetype == DBT_DEVTYP_HANDLE) {
                        auto* h = reinterpret_cast<DEV_BROADCAST_HANDLE*>(lp);
                        for (auto& e : *self->activeEntries) {
                            if (e->dir == h->dbch_handle) {
                                close(*e);
                                *self->activeRetryAt = std::min(*self->activeRetryAt, Clock::now() + std::chrono::seconds(15));
                            }
                        }
                    }
                    return TRUE;
                }
                if (wp == DBT_DEVICEARRIVAL || wp == DBT_DEVICEQUERYREMOVEFAILED) {
                    *self->activeRetryAt = Clock::now();
                }
            }
        }
        return DefWindowProcW(hwnd, msg, wp, lp);
    }

    static HWND createNotifyWindow(Impl* self) {
        static const wchar_t* kClass = L"HakoCastDeviceNotifyWindow";
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = deviceWndProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = kClass;
        RegisterClassExW(&wc);
        HWND hwnd = CreateWindowExW(0, kClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
        if (hwnd) SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        return hwnd;
    }

    void watch(const std::vector<std::string>& paths) {
        stop();
        if (paths.empty()) return;
        stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!stopEvent) return;
        thread = std::thread([this, paths] { run(paths); });
    }

    void run(const std::vector<std::string>& paths) {
        constexpr auto kNever = Clock::time_point::max();
        constexpr auto kCoalesce = std::chrono::milliseconds(500);
        constexpr auto kRetry = std::chrono::seconds(15);  // 開けないフォルダ（未接続のドライブなど）を開き直す間隔

        std::set<std::string> dirty;
        auto flushAt = kNever, retryAt = kNever;
        auto markDirty = [&](const std::string& path) {
            dirty.insert(path);
            if (flushAt == kNever) flushAt = Clock::now() + kCoalesce;
        };

        std::vector<std::unique_ptr<Entry>> entries;
        activeEntries = &entries;
        activeRetryAt = &retryAt;
        HWND notifyWnd = createNotifyWindow(this);

        std::vector<HANDLE> handles{stopEvent};
        for (auto& p : paths) {
            auto e = std::make_unique<Entry>();
            e->root = p;
            e->event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            if (!e->event) continue;
            if (!open(*e, notifyWnd)) retryAt = Clock::now() + kRetry;
            handles.push_back(e->event);
            entries.push_back(std::move(e));
        }

        for (;;) {
            auto now = Clock::now();
            if (now >= flushAt) {
                for (auto& p : dirty) callback(p);
                dirty.clear();
                flushAt = kNever;
                continue;
            }
            if (now >= retryAt) {
                retryAt = kNever;
                for (auto& e : entries) {
                    if (e->dir != INVALID_HANDLE_VALUE) continue;
                    if (WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0) break;
                    if (open(*e, notifyWnd)) markDirty(e->root);  // 監視できなかった間の変更を拾う
                    else retryAt = Clock::now() + kRetry;
                }
                continue;
            }
            auto next = std::min(flushAt, retryAt);
            DWORD waitMs = next == kNever
                               ? INFINITE
                               : static_cast<DWORD>(std::chrono::ceil<std::chrono::milliseconds>(next - now).count());
            DWORD count = static_cast<DWORD>(handles.size());
            DWORD r = MsgWaitForMultipleObjects(count, handles.data(), FALSE, waitMs, QS_ALLINPUT);
            if (r == WAIT_OBJECT_0 || r == WAIT_FAILED) break;
            if (r == WAIT_TIMEOUT) continue;
            if (r == WAIT_OBJECT_0 + count) {
                MSG msg;
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
                continue;
            }
            size_t idx = static_cast<size_t>(r - WAIT_OBJECT_0 - 1);
            if (idx >= entries.size()) continue;
            auto& e = *entries[idx];
            DWORD bytes = 0;
            bool ok = GetOverlappedResult(e.dir, &e.ov, &bytes, FALSE) != 0;
            e.pending = false;
            if (ok && bytes > 0) {
                const char* ptr = e.buf.data();
                for (;;) {
                    auto* info = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(ptr);
                    std::wstring rel(info->FileName, info->FileNameLength / sizeof(wchar_t));
                    markDirty(pathToUtf8(utf8ToPath(e.root) / rel));
                    if (info->NextEntryOffset == 0) break;
                    ptr += info->NextEntryOffset;
                }
            } else {
                markDirty(e.root);
            }
            // ドライブの取り外しやフォルダの削除で監視が切れたら、いったん閉じて後で開き直す
            if (!ok || !issueRead(e)) {
                close(e);
                retryAt = std::min(retryAt, Clock::now() + kRetry);
            }
        }

        for (auto& e : entries) {
            close(*e);
            CloseHandle(e->event);
        }
        if (notifyWnd) DestroyWindow(notifyWnd);
        activeEntries = nullptr;
        activeRetryAt = nullptr;
    }
};

FsEventsWatcher::FsEventsWatcher(Callback cb) : impl_(std::make_unique<Impl>(std::move(cb))) {}
FsEventsWatcher::~FsEventsWatcher() = default;
void FsEventsWatcher::watch(const std::vector<std::string>& paths) { impl_->watch(paths); }
#endif
