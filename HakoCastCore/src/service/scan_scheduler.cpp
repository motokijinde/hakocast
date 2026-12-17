#include "service/scan_scheduler.hpp"

#include <algorithm>
#include <cstdio>

#include "infra/path_guard.hpp"

ScanScheduler::ScanScheduler(LibraryService& l, FolderRepository& f, std::function<void()> onScanned, Timing t)
    : library_(l), folders_(f), onScanned_(std::move(onScanned)), timing_(t), watcher_([this](const std::string& path) {
          for (auto& r : folders_.all())
              // WatchRoot により、ルート自体の移動や取り外しも通知される
              if (isInside(r.path, path) || isInside(path, r.path)) schedule(r.id, timing_.settle);
      }) {
    thread_ = std::thread([this] { loop(); });
}
ScanScheduler::~ScanScheduler() {
    {
        std::lock_guard l(m_);
        stopping_ = true;
    }
    cv_.notify_all();
    library_.cancelScan();
    thread_.join();
}

void ScanScheduler::foldersChanged() {
    std::lock_guard l(watchMutex_);
    std::vector<std::string> paths;
    for (auto& f : folders_.all()) paths.push_back(f.path);
    watcher_.watch(paths);
}
void ScanScheduler::scanSoon(int64_t id) { schedule(id, Clock::duration::zero()); }
void ScanScheduler::scanAll() {
    for (auto& f : folders_.all()) scanSoon(f.id);
}
std::optional<int64_t> ScanScheduler::scanning() {
    std::lock_guard l(m_);
    return scanning_;
}

void ScanScheduler::schedule(int64_t id, Clock::duration delay) {
    {
        std::lock_guard l(m_);
        auto at = Clock::now() + delay;
        auto [it, inserted] = due_.emplace(id, at);
        if (!inserted) it->second = std::min(it->second, at);
    }
    cv_.notify_all();
}

void ScanScheduler::loop() {
    std::unique_lock l(m_);
    while (!stopping_) {
        if (due_.empty()) {
            cv_.wait(l);
            continue;
        }
        auto next = std::min_element(due_.begin(), due_.end(), [](auto& a, auto& b) { return a.second < b.second; });
        if (auto at = next->second; at > Clock::now()) {
            cv_.wait_until(l, at);
            continue;
        }
        auto id = next->first;
        due_.erase(next);
        scanning_ = id;
        l.unlock();
        ScanResult r;
        bool exists = true;
        try {
            exists = folders_.find(id).has_value();
            if (exists) r = library_.scan(id);
            if (exists && r.online && !r.cancelled) onScanned_();
        } catch (const std::exception& e) {
            fprintf(stderr, "スキャン: %s\n", e.what());
        }
        l.lock();
        scanning_.reset();
        l.unlock();
        if (exists && !r.online) schedule(id, timing_.offlineCheck);
        else if (exists && (r.pending > 0 || r.cancelled)) schedule(id, timing_.pendingRetry);
        l.lock();
    }
}
