#pragma once
#include <memory>
#include <mutex>
#include <string>

#include "network/bonjour_advertiser.hpp"
#include "network/http_server.hpp"
#include "service/media_asset_generator.hpp"
#include "service/scan_scheduler.hpp"

struct EngineConfig {
    std::string dataDir, cacheDir;
    std::string ffmpeg = "ffmpeg", ffprobe = "ffprobe";
    std::string host = "0.0.0.0";
    bool bonjour = true;
    std::chrono::milliseconds sessionIdle = std::chrono::seconds(60);
    ScanScheduler::Timing scan;
};

struct EngineStatus {
    struct Folder {
        RootFolder folder;
        bool online, scanning;
        int videoCount;
    };
    bool serving;
    int port;
    std::string serverId, token;
    AuthMiddleware::Pairing pairing;
    int sessions;  // 直近に通信のあった再生
    std::vector<Folder> folders;
};

// 全コンポーネントを組み立て、開始・停止を管理する。公開メソッドはどのスレッドから呼んでもよい
class CoreEngine {
public:
    explicit CoreEngine(EngineConfig config);  // 二重起動や DB の問題は例外
    ~CoreEngine();

    int start(int port);  // 戻り値は実際のポート。port が使用中なら空きポートに切り替える。失敗時は -1
    void stop();          // 再生中のセッションも終了する
    int64_t addFolder(const std::string& path);  // FolderError
    void removeFolder(int64_t id);
    void rescan(int64_t id);  // 0 ならすべて
    std::string rotateToken();
    std::string openPairing() { return auth_.openPairing(); }  // TV 向けの6桁の番号
    void closePairing() { auth_.closePairing(); }
    EngineStatus status();

private:
    void stopLocked();

    // 同じデータを使うエンジンが同時に2つ動かないようにするロック
    struct InstanceLock {
        explicit InstanceLock(const std::string& path);
        ~InstanceLock();
#ifdef _WIN32
        void* handle = nullptr;
#else
        int fd = -1;
#endif
    };
    static int64_t now();

    const EngineConfig config_;
    InstanceLock lock_;
    Database db_;
    SettingsRepository settings_{db_};
    FolderRepository folders_{db_};
    VideoRepository videos_{db_};
    HistoryRepository history_{db_};
    LibraryService library_;
    AuthMiddleware auth_{settings_};
    StreamSessionManager sessions_;
    MediaAssetGenerator assets_;
    ApiController api_;
    HlsController hls_{sessions_};
    ScanScheduler scheduler_;
    std::mutex m_;  // 以下を保護
    std::unique_ptr<HttpServer> http_;
    BonjourAdvertiser bonjour_;
    int port_ = 0;
};
