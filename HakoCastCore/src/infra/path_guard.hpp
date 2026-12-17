#pragma once
#include <filesystem>

// path が base 自身またはその配下にあるか（シンボリックリンクと .. を解決して判定）
bool isInside(const std::filesystem::path& base, const std::filesystem::path& path);
