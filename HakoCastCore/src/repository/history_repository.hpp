#pragma once
#include "repository/database.hpp"

// これより前の位置は「ほとんど見ていない」とみなし、続きから再生に出さない
constexpr double kMinWatchedSec = 5;

class HistoryRepository {
public:
    explicit HistoryRepository(Database& db) : db_(db) {}
    // 戻り値: 視聴済みか。見終わった動画を少し開いただけなら、視聴済みのままにする。動画が存在しない場合は例外
    bool save(int64_t videoId, double positionSec, double durationSec, int64_t now);

private:
    Database& db_;
};
