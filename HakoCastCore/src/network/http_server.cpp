#include "network/http_server.hpp"

#include <cstdio>
#include <json.hpp>

namespace {
// アプリとサーバーは別々に更新されるため、片方だけ新しくても、通信できる間はそのまま使えるようにする。
// kApiVersion：通信の内容を変えたら上げる。アプリ側の MediaApiClient.apiVersion と共通の番号
// kMinAppVersion：これより古いアプリでは動かなくなる変更をしたときだけ上げる
constexpr const char* kApiVersion = "2";  // 2：TV 向けの番号でのペアリング（/api/pair）
constexpr const char* kMinAppVersion = "1";
}  // namespace

HttpServer::HttpServer(AuthMiddleware& auth, ApiController& api, HlsController& hls) {
    server_.new_task_queue = [] { return new httplib::ThreadPool(32); };
    server_.set_payload_max_length(64 * 1024);  // 受け取るのは小さな JSON だけ
    server_.set_tcp_nodelay(true);
    server_.set_default_headers({{"X-HakoCast-Api", kApiVersion}, {"X-HakoCast-Min-App", kMinAppVersion}});
    // 既定の SO_REUSEPORT（Windows では SO_REUSEADDR）では、他のアプリが使用中のポートにも重ねて待ち受けできてしまう
    server_.set_socket_options([](socket_t sock) {
        int on = 1;
#ifdef _WIN32
        setsockopt(sock, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, reinterpret_cast<const char*>(&on), sizeof on);
#else
        setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&on), sizeof on);
#endif
    });
    server_.set_read_timeout(10);
    server_.set_write_timeout(10);
    // /stream/ と /api/pair 以外はすべてトークンを要求する（未定義のパスも含む）
    server_.set_pre_routing_handler([&auth](const httplib::Request& req, httplib::Response& res) {
        if (req.path.starts_with("/stream/") || (req.method == "POST" && req.path == "/api/pair") || auth.authorize(req.get_header_value("Authorization")))
            return httplib::Server::HandlerResponse::Unhandled;
        sendError(res, 401, "UNAUTHORIZED", "認証が必要です");
        return httplib::Server::HandlerResponse::Handled;
    });
    server_.set_exception_handler([](const httplib::Request& req, httplib::Response& res, std::exception_ptr e) {
        try {
            std::rethrow_exception(e);
        } catch (const std::exception& x) {
            fprintf(stderr, "%s: %s\n", req.path.c_str(), x.what());
        } catch (...) {
        }
        sendError(res, 500, "INTERNAL", "サーバー内部でエラーが発生しました");
    });
    // {"code":"123456"} を受け取り、合っていれば {"server_id":…,"token":…} を返す
    server_.Post("/api/pair", [&auth](const httplib::Request& req, httplib::Response& res) {
        using nlohmann::json;
        if (auth.pairing() != AuthMiddleware::Pairing::waiting)
            return sendError(res, 403, "PAIRING_CLOSED", "PC で「TV とペアリング」を開いて、表示された番号を入力してください。");
        auto body = json::parse(req.body, nullptr, false);
        auto code = body.is_object() && body.contains("code") && body["code"].is_string() ? body["code"].get<std::string>() : "";
        auto token = auth.redeem(code);
        if (!token) {
            if (auth.pairing() == AuthMiddleware::Pairing::locked)
                return sendError(res, 403, "PAIRING_CLOSED", "番号を何度も間違えたため、この番号は使えなくなりました。PC で新しい番号を表示してください。");
            return sendError(res, 403, "PAIRING_FAILED", "番号が違います。PC に表示した番号を確かめてください。");
        }
        res.set_content(json{{"server_id", auth.serverId()}, {"token", *token}}.dump(), "application/json");
    });
    api.registerRoutes(server_);
    hls.registerRoutes(server_);
}

int HttpServer::start(const std::string& host, int port) {
    if (port == 0) port = server_.bind_to_any_port(host);
    else if (!server_.bind_to_port(host, port)) port = -1;
    if (port < 0) return -1;
    thread_ = std::thread([this] { server_.listen_after_bind(); });
    server_.wait_until_ready();
    return port;
}
void HttpServer::stopAccepting() { server_.stop(); }
void HttpServer::stop() {
    stopAccepting();
    if (thread_.joinable()) thread_.join();
}
