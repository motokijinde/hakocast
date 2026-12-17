#pragma once
#include <optional>
#include <string>

#include "repository/database.hpp"

class SettingsRepository {
public:
    explicit SettingsRepository(Database& db) : db_(db) {}
    std::optional<std::string> get(const std::string& key);
    void set(const std::string& key, const std::string& value);

private:
    Database& db_;
};
