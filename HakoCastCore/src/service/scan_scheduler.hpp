#pragma once
#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

#include "infra/fsevents_watcher.hpp"
#include "service/library_service.hpp"

// 登録フォルダの変更や再接続を検知し、裏で1つずつスキャンする
class ScanScheduler {
public:
    struct Timing {
        std::chrono::milliseconds settle = std::chrono::seconds(2);         // 変更が続く間はまとめる
        std::chrono::milliseconds pendingRetry = std::chrono::seconds(6);   // 書き込み中のファイルがあった場合
        std::chrono::milliseconds offlineCheck = std::chrono::seconds(15);  // オフラインのフォルダの再接続確認
    };
    ScanScheduler(LibraryService& library, FolderRepository& folders, std::function<void()> onScanned, Timing timing);
    ~ScanScheduler();

    void foldersChanged();       // フォルダの追加・削除後に呼ぶ。監視対象を更新する
    void scanSoon(int64_t id);
    void scanAll();
    std::optional<int64_t> scanning();

private:
    using Clock = std::chrono::steady_clock;
    void schedule(int64_t id, Clock::duration delay);
    void loop();

    LibraryService& library_;
    FolderRepository& folders_;
    std::function<void()> onScanned_;
    const Timing timing_;
    std::mutex m_;
    std::condition_variable cv_;
    bool stopping_ = false;
    std::map<int64_t, Clock::time_point> due_;
    std::optional<int64_t> scanning_;
    std::thread thread_;
    std::mutex watchMutex_;
    FsEventsWatcher watcher_;
};
