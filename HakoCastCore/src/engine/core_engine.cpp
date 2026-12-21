#include "engine/core_engine.hpp"

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#include <ctime>
#include <stdexcept>

#include "infra/ffprobe_runner.hpp"
#include "infra/process_spawner.hpp"
#include "infra/utf8_path.hpp"

namespace fs = std::filesystem;

namespace {
EngineConfig prepare(EngineConfig c) {
    fs::create_directories(utf8ToPath(c.dataDir));
    fs::create_directories(utf8ToPath(c.cacheDir));
    c.cacheDir = pathToUtf8(fs::canonical(utf8ToPath(c.cacheDir)));
    return c;
}
// ロックを取った後でなければ、動作中の別エンジンの ffmpeg を止めてしまう
StreamConfig streamConfig(const EngineConfig& c) {
    killLeftovers(pathToUtf8(utf8ToPath(c.ffmpeg).filename()), c.cacheDir + "/");
    StreamConfig s;
    s.cacheDir = utf8ToPath(c.cacheDir);
    s.ffmpeg = c.ffmpeg;
    s.idle = c.sessionIdle;
    return s;
}
}  // namespace

#ifdef _WIN32
CoreEngine::InstanceLock::InstanceLock(const std::string& path) {
    auto wpath = utf8ToPath(path).wstring();
    HANDLE h = CreateFileW(wpath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) throw std::runtime_error("HakoCast Server はすでに起動しています");
    handle = h;
}
CoreEngine::InstanceLock::~InstanceLock() {
    if (handle) CloseHandle(static_cast<HANDLE>(handle));
}
#else
CoreEngine::InstanceLock::InstanceLock(const std::string& path) : fd(open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600)) {
    if (fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) == 0) return;
    if (fd >= 0) close(fd);
    throw std::runtime_error("HakoCast Server はすでに起動しています");
}
CoreEngine::InstanceLock::~InstanceLock() { close(fd); }
#endif

int64_t CoreEngine::now() { return time(nullptr); }

CoreEngine::CoreEngine(EngineConfig c)
    : config_(prepare(std::move(c))),
      lock_(config_.dataDir + "/lock"),
      db_(config_.dataDir + "/hakocast.db"),
      library_(folders_, videos_,
               [this](const std::string& p) { return runFfprobe(config_.ffprobe, p, [this] { return library_.isCancelled(); }); }, now),
      sessions_(streamConfig(config_)),
      assets_(videos_, library_, utf8ToPath(config_.cacheDir), config_.ffmpeg),
      api_(folders_, videos_, history_, library_, sessions_, assets_, now),
      scheduler_(library_, folders_, [this] { assets_.enqueueThumbnails(); }, config_.scan) {
    scheduler_.foldersChanged();
    scheduler_.scanAll();
}
CoreEngine::~CoreEngine() { stop(); }

int CoreEngine::start(int port) {
    std::lock_guard l(m_);
    if (http_) return port_;
    for (int p : {port, 0}) {
        auto server = std::make_unique<HttpServer>(auth_, api_, hls_);
        port_ = server->start(config_.host, p);
        if (port_ < 0) continue;
        http_ = std::move(server);
        if (config_.bonjour) bonjour_.start(port_, auth_.serverId());
        return port_;
    }
    return -1;
}
void CoreEngine::stop() {
    std::lock_guard l(m_);
    if (!http_) return;
    bonjour_.stop();
    http_->stopAccepting();
    sessions_.closeAll();  // セグメントの完成を待っている要求を終わらせる
    http_.reset();
    sessions_.closeAll();  // 停止と入れ違いに作られたもの
    port_ = 0;
}

int64_t CoreEngine::addFolder(const std::string& path) {
    auto id = library_.addFolder(path);
    scheduler_.foldersChanged();
    scheduler_.scanSoon(id);
    return id;
}
void CoreEngine::removeFolder(int64_t id) {
    library_.removeFolder(id);
    scheduler_.foldersChanged();
}
void CoreEngine::rescan(int64_t id) {
    if (id == 0) scheduler_.scanAll();
    else scheduler_.scanSoon(id);
}
std::string CoreEngine::rotateToken() {
    auto t = auth_.rotate();
    sessions_.closeAll();  // 以前のトークンで始めた再生も終わらせる
    return t;
}

EngineStatus CoreEngine::status() {
    EngineStatus s;
    {
        std::lock_guard l(m_);
        s.serving = http_ != nullptr;
        s.port = http_ ? port_ : 0;
    }
    s.serverId = auth_.serverId();
    s.token = auth_.token();
    s.pairing = auth_.pairing();
    s.sessions = sessions_.activeCount();
    auto scanning = scheduler_.scanning();
    for (auto& f : folders_.all())
        s.folders.push_back({f, LibraryService::isOnline(f), scanning == f.id, videos_.count(f.id)});
    return s;
}
