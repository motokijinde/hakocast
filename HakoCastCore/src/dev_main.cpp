// 動作確認用。Mac アプリの普段のデータに触れずに、コアだけを動かす。
// 使い方: hakocast_dev --data フォルダ [--port N] [--idle 秒] [--lan] [--pair] 動画フォルダ...
// --pair：TV 向けのペアリングの番号を表示する
#ifdef _WIN32
#include <windows.h>
#else
#include <csignal>
#endif
#include <cstdio>

#include "engine/core_engine.hpp"

#ifdef _WIN32
namespace {
HANDLE g_stopEvent = nullptr;
BOOL WINAPI onConsoleCtrl(DWORD) {
    if (g_stopEvent) SetEvent(g_stopEvent);
    return TRUE;
}
}  // namespace
#endif

int main(int argc, char** argv) {
    EngineConfig config;
    config.host = "127.0.0.1";
    config.bonjour = false;
    int port = 8777;
    bool pair = false;
    std::vector<std::string> paths;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--data" && i + 1 < argc) config.dataDir = argv[++i];
        else if (a == "--port" && i + 1 < argc) port = atoi(argv[++i]);
        else if (a == "--idle" && i + 1 < argc) config.sessionIdle = std::chrono::seconds(atoi(argv[++i]));
        else if (a == "--lan") {
            config.host = "0.0.0.0";
            config.bonjour = true;
        } else if (a == "--pair") pair = true;
        else paths.push_back(a);
    }
    if (config.dataDir.empty()) {
        fprintf(stderr, "使い方: hakocast_dev --data フォルダ [--port N] [--idle 秒] [--lan] [--pair] 動画フォルダ...\n");
        return 2;
    }
    config.cacheDir = config.dataDir + "/cache";
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    g_stopEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    SetConsoleCtrlHandler(onConsoleCtrl, TRUE);
#else
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &set, nullptr);
#endif
    try {
        CoreEngine engine(config);
        for (auto& p : paths) {
            try {
                engine.addFolder(p);
            } catch (const FolderError& e) {
                printf("%s: %s\n", p.c_str(), e.what());
            }
        }
        if ((port = engine.start(port)) < 0) throw std::runtime_error("ポートを使用できません");
        printf("待受 %s:%d\nトークン %s\n", config.host.c_str(), port, engine.status().token.c_str());
        if (pair) printf("ペアリングの番号 %s（5分間有効）\n", engine.openPairing().c_str());
        fflush(stdout);
#ifdef _WIN32
        WaitForSingleObject(g_stopEvent, INFINITE);
        CloseHandle(g_stopEvent);
#else
        int sig;
        sigwait(&set, &sig);
#endif
    } catch (const std::exception& e) {
        fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
