#pragma once
#include <chrono>
#include <mutex>
#include <optional>
#include <string>

#include "repository/settings_repository.hpp"

class AuthMiddleware {
public:
    explicit AuthMiddleware(SettingsRepository& settings);  // 初回はトークンと SERVER_ID を生成
    bool authorize(const std::string& authorizationHeader) const;
    std::string token() const;
    std::string rotate();  // 以前のトークンは即座に無効になる
    const std::string& serverId() const { return serverId_; }

    // カメラのない TV 向けのペアリング。PC に表示した6桁の番号を TV で入力すると、トークンを渡す。
    // 番号は画面を開いている間だけ、決めた時間だけ、1回だけ使える。決めた回数を間違えると使えなくなる
    enum class Pairing { closed, waiting, paired, locked, expired };
    static constexpr int kPairingAttempts = 5;
    std::string openPairing(std::chrono::milliseconds valid = std::chrono::minutes(5));  // 新しい番号を返す
    void closePairing();
    std::optional<std::string> redeem(const std::string& code);  // 番号が合えばトークン
    Pairing pairing() const;

private:
    Pairing pairingLocked() const;

    SettingsRepository& settings_;
    mutable std::mutex m_;
    std::string token_, serverId_;
    // 以下も m_ で保護
    Pairing pairing_ = Pairing::closed;
    std::string code_;
    std::chrono::steady_clock::time_point expires_;
    int failures_ = 0;
};
