#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

// フォルダ配下の変更を通知する。コールバックは専用のスレッドから呼ばれる
class FsEventsWatcher {
public:
    using Callback = std::function<void(const std::string& changedPath)>;
    explicit FsEventsWatcher(Callback cb);
    ~FsEventsWatcher();
    void watch(const std::vector<std::string>& paths);  // 監視対象を置き換える

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
