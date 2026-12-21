#include "network/auth_middleware.hpp"

#include "infra/crypto_token_generator.hpp"

#include <cstdint>
#include <cstdio>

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

std::string AuthMiddleware::openPairing(std::chrono::milliseconds valid) {
    // 000000〜999999 を偏りなく選ぶ
    uint32_t n;
    do n = static_cast<uint32_t>(std::stoul(randomHex(4), nullptr, 16));
    while (n >= 4'294'000'000u);
    char code[7];
    std::snprintf(code, sizeof code, "%06u", n % 1'000'000u);
    std::lock_guard l(m_);
    pairing_ = Pairing::waiting;
    code_ = code;
    expires_ = std::chrono::steady_clock::now() + valid;
    failures_ = 0;
    return code_;
}
void AuthMiddleware::closePairing() {
    std::lock_guard l(m_);
    pairing_ = Pairing::closed;
    code_.clear();
}
std::optional<std::string> AuthMiddleware::redeem(const std::string& code) {
    std::lock_guard l(m_);
    if (pairingLocked() != Pairing::waiting) return std::nullopt;
    unsigned char diff = code.size() != code_.size();  // 一致した桁数が応答時間に表れないよう、最後まで比べる
    for (size_t i = 0; i < code_.size(); ++i) diff |= (unsigned char)(i < code.size() ? code[i] ^ code_[i] : 1);
    if (diff) {
        if (++failures_ >= kPairingAttempts) pairing_ = Pairing::locked;
        return std::nullopt;
    }
    pairing_ = Pairing::paired;  // 同じ番号は二度と使えない
    code_.clear();
    return token_;
}
AuthMiddleware::Pairing AuthMiddleware::pairing() const {
    std::lock_guard l(m_);
    return pairingLocked();
}
AuthMiddleware::Pairing AuthMiddleware::pairingLocked() const {
    if (pairing_ == Pairing::waiting && std::chrono::steady_clock::now() >= expires_) return Pairing::expired;
    return pairing_;
}
