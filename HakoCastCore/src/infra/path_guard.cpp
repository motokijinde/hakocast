#include "infra/path_guard.hpp"

#include <algorithm>

bool isInside(const std::filesystem::path& base, const std::filesystem::path& path) {
    std::error_code e1, e2;
    auto b = std::filesystem::weakly_canonical(base, e1), p = std::filesystem::weakly_canonical(path, e2);
    if (e1 || e2) return false;
    // 文字列の前方一致では /a/b が /a/bc に一致してしまうため、要素ごとに比べる
    return std::mismatch(b.begin(), b.end(), p.begin(), p.end()).first == b.end();
}
