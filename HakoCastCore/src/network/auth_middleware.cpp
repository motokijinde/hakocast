#include "network/auth_middleware.hpp"

#include "infra/crypto_token_generator.hpp"

AuthMiddleware::AuthMiddleware(SettingsRepository& settings) : settings_(settings) {
    auto load = [&](const char* key, auto make) {
        if (auto v = settings_.get(key)) return *v;
        std::string v = make();
        settings_.set(key, v);
        return v;
    };
    token_ = load("token", [] { return randomHex(32); });
    serverId_ = load("server_id", [] { return randomUuid(); });
}
std::string AuthMiddleware::token() const {
    std::lock_guard l(m_);
    return token_;
}
std::string AuthMiddleware::rotate() {
    auto t = randomHex(32);
    std::lock_guard l(m_);
    settings_.set("token", t);
    return token_ = t;
}
bool AuthMiddleware::authorize(const std::string& header) const {
    auto expected = "Bearer " + token();
    if (header.size() != expected.size()) return false;
    unsigned char diff = 0;  // 一致した文字数が応答時間に表れないよう、最後まで比べる
    for (size_t i = 0; i < expected.size(); ++i) diff |= (unsigned char)(header[i] ^ expected[i]);
    return diff == 0;
}
