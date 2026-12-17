#include "repository/settings_repository.hpp"

std::optional<std::string> SettingsRepository::get(const std::string& key) {
    auto s = db_.prepare("SELECT value FROM app_settings WHERE key = ?");
    s.bind(key);
    if (!s.step()) return std::nullopt;
    return s.text(0);
}
void SettingsRepository::set(const std::string& key, const std::string& value) {
    db_.prepare("INSERT INTO app_settings(key, value) VALUES(?, ?) "
                "ON CONFLICT(key) DO UPDATE SET value = excluded.value").bind(key, value).run();
}
