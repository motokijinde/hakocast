#include "repository/history_repository.hpp"

#include <algorithm>

bool HistoryRepository::save(int64_t videoId, double positionSec, double durationSec, int64_t now) {
    positionSec = std::clamp(positionSec, 0.0, durationSec);
    bool completed = durationSec - positionSec <= std::min(durationSec * 0.1, 180.0);
    auto s = db_.prepare("INSERT INTO watch_history(video_id, position_sec, is_completed, updated_at) VALUES(?, ?, ?, ?) "
                         "ON CONFLICT(video_id) DO UPDATE SET position_sec = excluded.position_sec,"
                         " is_completed = CASE WHEN excluded.position_sec < ? THEN MAX(is_completed, excluded.is_completed)"
                         " ELSE excluded.is_completed END, updated_at = excluded.updated_at RETURNING is_completed");
    s.bind(videoId, positionSec, completed, now, kMinWatchedSec).step();
    completed = s.i32(0) != 0;
    s.run();
    return completed;
}
