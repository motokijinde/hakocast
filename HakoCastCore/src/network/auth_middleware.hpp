#pragma once
#include <mutex>
#include <string>

#include "repository/settings_repository.hpp"

class AuthMiddleware {
public:
    explicit AuthMiddleware(SettingsRepository& settings);  // 初回はトークンと SERVER_ID を生成
    bool authorize(const std::string& authorizationHeader) const;
    std::string token() const;
    std::string rotate();  // 以前のトークンは即座に無効になる
    const std::string& serverId() const { return serverId_; }

private:
    SettingsRepository& settings_;
    mutable std::mutex m_;
    std::string token_, serverId_;
};
