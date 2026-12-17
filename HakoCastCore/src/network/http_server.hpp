#pragma once
#include <httplib.h>

#include <string>
#include <thread>

#include "network/api_controller.hpp"
#include "network/auth_middleware.hpp"
#include "network/hls_controller.hpp"

class HttpServer {
public:
    HttpServer(AuthMiddleware& auth, ApiController& api, HlsController& hls);
    ~HttpServer() { stop(); }
    // port 0 なら空きポートを使う。戻り値は実際のポート、失敗時は -1
    int start(const std::string& host, int port);
    void stopAccepting();  // 新しい接続を断る。処理中の要求は待たない
    void stop();

private:
    httplib::Server server_;
    std::thread thread_;
};
