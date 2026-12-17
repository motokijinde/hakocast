// 動作確認用。Mac アプリの普段のデータに触れずに、コアだけを動かす。
// 使い方: hakocast_dev --data フォルダ [--port N] [--idle 秒] [--lan] 動画フォルダ...
#include <csignal>
#include <cstdio>

#include "engine/core_engine.hpp"

int main(int argc, char** argv) {
    EngineConfig config;
    config.host = "127.0.0.1";
    config.bonjour = false;
    int port = 8777;
    std::vector<std::string> paths;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--data" && i + 1 < argc) config.dataDir = argv[++i];
        else if (a == "--port" && i + 1 < argc) port = atoi(argv[++i]);
        else if (a == "--idle" && i + 1 < argc) config.sessionIdle = std::chrono::seconds(atoi(argv[++i]));
        else if (a == "--lan") {
            config.host = "0.0.0.0";
            config.bonjour = true;
        } else paths.push_back(a);
    }
    if (config.dataDir.empty()) {
        fprintf(stderr, "使い方: hakocast_dev --data フォルダ [--port N] [--idle 秒] [--lan] 動画フォルダ...\n");
        return 2;
    }
    config.cacheDir = config.dataDir + "/cache";
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set, SIGINT);
    sigaddset(&set, SIGTERM);
    pthread_sigmask(SIG_BLOCK, &set, nullptr);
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
        fflush(stdout);
        int sig;
        sigwait(&set, &sig);
    } catch (const std::exception& e) {
        fprintf(stderr, "%s\n", e.what());
        return 1;
    }
}
