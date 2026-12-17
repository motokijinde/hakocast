#pragma once
#include <atomic>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "models.hpp"
#include "repository/folder_repository.hpp"
#include "repository/video_repository.hpp"

struct ScanResult {
    bool online = true;     // false ならレコードには一切触れていない
    bool cancelled = false;
    int added = 0, updated = 0, moved = 0, restored = 0, missing = 0, purged = 0;
    int failed = 0;         // 解析できないファイル
    int pending = 0;        // 書き込み中とみなして見送ったファイル。少し後に再スキャンが必要
};

struct FolderError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

enum class FileStatus { ok, offline, missing };

class LibraryService {
public:
    using Probe = std::function<std::optional<MediaInfo>(const std::string& path)>;
    using Now = std::function<int64_t()>;  // UNIX 秒

    LibraryService(FolderRepository& folders, VideoRepository& videos, Probe probe, Now now)
        : folders_(folders), videos_(videos), probe_(std::move(probe)), now_(std::move(now)) {}

    int64_t addFolder(const std::string& path);  // 登録できない場合は FolderError
    void removeFolder(int64_t id);               // 実行中のスキャンは中断する
    ScanResult scan(int64_t rootId);
    void cancelScan() { ++cancel_; }             // 終了時用。以後のスキャンもすべて中断される
    bool isCancelled() const { return cancel_ > 0; }  // 解析中の ffprobe を止めるために使う

    static bool isOnline(const RootFolder& f);
    // 実ファイルの有無を確認し、ファイルだけがなければ missing_since を記録する
    FileStatus checkFile(const VideoDetail& v);
    std::string fullPath(const VideoDetail& v);  // checkFile が ok のときだけ使う

private:
    struct Found {
        int64_t size, modifiedAt, changedAt;
    };
    struct Walk {
        std::map<std::string, Found> files;
        std::vector<std::string> unreadable;  // 読めなかったサブフォルダ（配下を消失扱いにしない）
    };
    bool walk(const std::string& root, const std::string& rel, Walk& out);
    std::optional<MediaInfo> probe(const std::string& path, const Found& f);

    FolderRepository& folders_;
    VideoRepository& videos_;
    Probe probe_;
    Now now_;
    std::mutex scanMutex_;
    std::atomic<int> cancel_{0};
    std::map<std::string, std::pair<int64_t, int64_t>> failed_;  // 解析失敗を覚え、変更されるまで再試行しない
};
