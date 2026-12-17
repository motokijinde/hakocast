#pragma once
#include <string>

// NFC 正規化 + 小文字化。濁点が分解されたファイル名（NFD）と検索語を一致させる
std::string normalizeForSearch(const std::string& utf8);
