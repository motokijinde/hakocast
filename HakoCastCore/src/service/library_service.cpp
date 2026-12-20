#include "service/library_service.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

#include <algorithm>
#include <filesystem>
#include <set>

#include "infra/path_guard.hpp"
#include "infra/utf8_path.hpp"

namespace fs = std::filesystem;

namespace {
constexpr int64_t kSettleSec = 5;                 // 最終変更からこの秒数が経てば書き込み完了とみなす
constexpr int64_t kKeepMissingSec = 30LL * 86400;

bool isVideoFile(const std::string& name) {
    static const std::set<std::string> exts{".mkv", ".mp4", ".m4v", ".mov", ".avi", ".ts", ".m2ts", ".mts", ".wmv",
                                            ".webm", ".flv", ".mpg", ".mpeg", ".vob", ".ogm", ".asf", ".3gp"};
    auto e = pathToUtf8(utf8ToPath(name).extension());
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return exts.contains(e);
}
#ifdef _WIN32
int64_t fileTimeToUnix(FILETIME ft) {
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    constexpr uint64_t kEpochDiff = 116444736000000000ULL;
    return u.QuadPart > kEpochDiff ? static_cast<int64_t>((u.QuadPart - kEpochDiff) / 10000000ULL) : 0;
}
#endif
}  // namespace

bool LibraryService::isOnline(const RootFolder& f) {
#ifdef _WIN32
    auto wpath = utf8ToPath(f.path).wstring();
    HANDLE h = CreateFileW(wpath.c_str(), FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
#else
    DIR* d = opendir(f.path.c_str());
    if (!d) return false;
    closedir(d);
    return true;
#endif
}

int64_t LibraryService::addFolder(const std::string& path) {
    std::error_code ec;
    auto p = fs::canonical(utf8ToPath(path), ec);
    if (ec || !fs::is_directory(p, ec)) throw FolderError("フォルダが見つかりません");
    for (auto& f : folders_.all()) {
        auto fp = utf8ToPath(f.path);
        if (p == fp) throw FolderError("すでに登録されています");
        if (isInside(fp, p)) throw FolderError("登録済みの「" + f.name + "」の中にあるフォルダです");
        if (isInside(p, fp)) throw FolderError("登録済みの「" + f.name + "」が、このフォルダの中にあります");
    }
    auto full = pathToUtf8(p);
    auto name = pathToUtf8(p.filename());
    return folders_.add(full, name.empty() ? full : name, now_());
}

void LibraryService::removeFolder(int64_t id) {
    ++cancel_;
    std::lock_guard l(scanMutex_);
    --cancel_;
    folders_.remove(id);
}

FileStatus LibraryService::checkFile(const VideoDetail& v) {
    auto f = folders_.find(v.summary.rootId);
    if (!f || !isOnline(*f)) return FileStatus::offline;
    auto rootPath = utf8ToPath(f->path);
    auto path = rootPath / utf8ToPath(v.relativePath);
#ifdef _WIN32
    DWORD attrs = GetFileAttributesW(path.wstring().c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES) return isInside(rootPath, path) ? FileStatus::ok : FileStatus::missing;
    DWORD err = GetLastError();
    if (err != ERROR_FILE_NOT_FOUND && err != ERROR_PATH_NOT_FOUND) return FileStatus::offline;
#else
    struct stat st;
    if (stat(path.c_str(), &st) == 0) return isInside(rootPath, path) ? FileStatus::ok : FileStatus::missing;
    if (errno != ENOENT && errno != ENOTDIR) return FileStatus::offline;  // 権限や I/O の問題は消失とみなさない
#endif
    if (!isOnline(*f)) return FileStatus::offline;  // 確認中に取り外された場合
    videos_.markMissing(v.summary.id, now_());
    return FileStatus::missing;
}

std::string LibraryService::fullPath(const VideoDetail& v) {
    auto f = folders_.find(v.summary.rootId);
    return f ? pathToUtf8(utf8ToPath(f->path) / utf8ToPath(v.relativePath)) : "";
}

bool LibraryService::walk(const std::string& root, const std::string& rel, Walk& out) {
#ifdef _WIN32
    auto dirPath = rel.empty() ? utf8ToPath(root) : utf8ToPath(root) / utf8ToPath(rel);
    auto pattern = (dirPath / L"*").wstring();
    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return false;
    std::vector<std::string> dirs;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        // 隠しファイル・シンボリックリンク／ジャンクションは辿らない
        if (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        auto name = pathToUtf8(fs::path(fd.cFileName));
        if (name.starts_with('.')) continue;
        auto r = rel.empty() ? name : rel + "/" + name;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            dirs.push_back(r);
        } else if (isVideoFile(name)) {
            int64_t size = (static_cast<int64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
            int64_t mtime = fileTimeToUnix(fd.ftLastWriteTime);
            int64_t ctime = fileTimeToUnix(fd.ftCreationTime);
            out.files[r] = {size, mtime, std::max(mtime, ctime)};
        }
    } while (FindNextFileW(h, &fd));
    DWORD err = GetLastError();
    FindClose(h);
    if (err != ERROR_NO_MORE_FILES) return false;
    for (auto& r : dirs) {
        if (cancel_) return true;
        if (!walk(root, r, out)) out.unreadable.push_back(r);
    }
    return true;
#else
    DIR* d = opendir((rel.empty() ? root : root + "/" + rel).c_str());
    if (!d) return false;
    std::vector<std::string> dirs;
    bool ok = true;
    for (;;) {
        errno = 0;
        dirent* e = readdir(d);
        if (!e) {
            ok = errno == 0;
            break;
        }
        std::string name = e->d_name;
        if (name.starts_with('.')) continue;  // 隠しファイル、macOS の "._" ファイル
        auto r = rel.empty() ? name : rel + "/" + name;
        struct stat st;
        if (lstat((root + "/" + r).c_str(), &st) != 0) {
            if (errno != ENOENT) out.unreadable.push_back(r);
            continue;
        }
        // シンボリックリンクは循環やフォルダ外参照を避けるため辿らない
        if (S_ISDIR(st.st_mode)) dirs.push_back(r);
        else if (S_ISREG(st.st_mode) && isVideoFile(name))
            out.files[r] = {st.st_size, st.st_mtimespec.tv_sec, std::max(st.st_mtimespec.tv_sec, st.st_ctimespec.tv_sec)};
    }
    closedir(d);
    if (!ok) return false;
    for (auto& r : dirs) {
        if (cancel_) return true;
        if (!walk(root, r, out)) out.unreadable.push_back(r);
    }
    return true;
#endif
}

std::optional<MediaInfo> LibraryService::probe(const std::string& path, const Found& f) {
    auto key = std::make_pair(f.size, f.modifiedAt);
    if (auto it = failed_.find(path); it != failed_.end() && it->second == key) return std::nullopt;
    auto m = probe_(path);
    if (m) failed_.erase(path);
    else if (!isCancelled()) failed_[path] = key;
    return m;
}

ScanResult LibraryService::scan(int64_t rootId) {
    std::lock_guard l(scanMutex_);
    ScanResult r;
    auto folder = folders_.find(rootId);
    Walk w;
    if (!folder || !walk(folder->path, "", w) || !isOnline(*folder)) {
        r.online = false;
        return r;
    }
    auto cancelled = [&] { return r.cancelled = cancel_ > 0; };
    if (cancelled()) return r;

    const auto now = now_();
    auto settled = [&](const Found& f) { return now - f.changedAt >= kSettleSec; };
    auto unreadable = [&](const std::string& rel) {
        return std::any_of(w.unreadable.begin(), w.unreadable.end(),
                           [&](auto& d) { return rel == d || rel.starts_with(d + "/"); });
    };

    // 1. 登録済みファイル
    std::vector<VideoFileState> gone;
    auto fresh = w.files;
    for (auto& v : videos_.states(rootId)) {
        auto it = w.files.find(v.relativePath);
        if (it == w.files.end()) {
            if (!unreadable(v.relativePath)) gone.push_back(v);
            continue;
        }
        fresh.erase(v.relativePath);
        auto& f = it->second;
        if (v.missing) {
            videos_.clearMissing(v.id);
            ++r.restored;
        }
        if (f.size == v.fileSize && f.modifiedAt == v.modifiedAt) continue;
        if (cancelled()) return r;
        if (!settled(f)) ++r.pending;
        else if (auto m = probe(folder->path + "/" + v.relativePath, f)) {
            videos_.updateMedia(v.id, v.relativePath, f.size, f.modifiedAt, *m);
            ++r.updated;
        } else if (cancelled()) return r;
        else ++r.failed;
    }

    // 2. 移動・リネーム：サイズと更新日時の組が、消失側・新規側とも1件だけの場合に同じ動画とみなす
    using Key = std::pair<int64_t, int64_t>;
    std::map<Key, std::vector<VideoFileState>> lost;
    std::map<Key, int> freshCount;
    for (auto& v : gone) lost[{v.fileSize, v.modifiedAt}].push_back(v);
    for (auto& [rel, f] : fresh) ++freshCount[{f.size, f.modifiedAt}];
    if (!fresh.empty())
        for (auto& v : videos_.statesOutside(rootId)) {
            Key key{v.fileSize, v.modifiedAt};
            if (!freshCount.contains(key)) continue;
            // 移動元のフォルダがまだ再スキャンされていないこともあるため、実ファイルの有無を確かめる
            bool missing = v.missing;
            if (auto d = missing ? std::nullopt : videos_.detail(v.id)) missing = checkFile(*d) == FileStatus::missing;
            if (missing) lost[key].push_back(v);
        }
    std::set<int64_t> movedIds;

    // 3. 新規ファイル
    for (auto& [rel, f] : fresh) {
        if (cancelled()) return r;
        Key key{f.size, f.modifiedAt};
        if (auto it = lost.find(key); it != lost.end() && it->second.size() == 1 && freshCount[key] == 1) {
            videos_.relocate(it->second[0].id, rootId, rel);
            movedIds.insert(it->second[0].id);
            ++r.moved;
        } else if (!settled(f)) ++r.pending;
        else if (auto m = probe(folder->path + "/" + rel, f)) {
            videos_.insert(rootId, rel, f.size, f.modifiedAt, *m, now);
            ++r.added;
        } else if (cancelled()) return r;
        else ++r.failed;
    }

    // 4. 消失の記録と、30日経過したレコードの削除。解析中に取り外された場合は何もしない
    if (!isOnline(*folder)) return r;
    for (auto& v : gone)
        if (!v.missing && !movedIds.contains(v.id)) {
            videos_.markMissing(v.id, now);
            ++r.missing;
        }
    if (w.unreadable.empty()) r.purged = videos_.purgeMissing(rootId, now - kKeepMissingSec);
    return r;
}
