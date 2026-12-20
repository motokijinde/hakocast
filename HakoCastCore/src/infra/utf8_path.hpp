#pragma once
#include <filesystem>
#include <string>
#include <string_view>

// 内部の UTF-8 文字列と OS のパス表現を変換する（Windows のローカルコードページ依存を避ける）
inline std::filesystem::path utf8ToPath(std::string_view utf8) {
    return std::filesystem::path(std::u8string_view(reinterpret_cast<const char8_t*>(utf8.data()), utf8.size()));
}

inline std::string pathToUtf8(const std::filesystem::path& p) {
    auto u8 = p.u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}
