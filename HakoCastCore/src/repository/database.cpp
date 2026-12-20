#include "repository/database.hpp"

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <stdexcept>

Statement::Statement(sqlite3* db, std::recursive_mutex& m, const char* sql) : lock_(m), db_(db) {
    check(sqlite3_prepare_v2(db, sql, -1, &st_, nullptr));
}
void Statement::check(int rc) const {
    if (rc != SQLITE_OK) throw std::runtime_error(std::string("SQLite: ") + sqlite3_errmsg(db_));
}
bool Statement::step() {
    int rc = sqlite3_step(st_);
    if (rc == SQLITE_ROW) return true;
    if (rc != SQLITE_DONE) throw std::runtime_error(std::string("SQLite: ") + sqlite3_errmsg(db_));
    return false;
}
std::string Statement::text(int c) const {
    auto p = reinterpret_cast<const char*>(sqlite3_column_text(st_, c));
    return p ? std::string(p, sqlite3_column_bytes(st_, c)) : "";
}

Database::Database(const std::string& path) {
#ifndef _WIN32
    // トークンを含むため、本人だけが読める状態で作る（-wal / -shm も同じ権限になる）
    int fd = open(path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0) throw std::runtime_error("データベースを開けませんでした: " + path);
    fchmod(fd, 0600);
    close(fd);
#endif
    if (sqlite3_open(path.c_str(), &db_) != SQLITE_OK) {
        std::string e = sqlite3_errmsg(db_);
        sqlite3_close(db_);
        throw std::runtime_error("SQLite: " + e);
    }
    try {
        sqlite3_busy_timeout(db_, 3000);
        exec("PRAGMA foreign_keys = ON");
        exec("PRAGMA journal_mode = WAL");
        migrate();
    } catch (...) {
        sqlite3_close(db_);
        throw;
    }
}

void Database::exec(const char* sql) {
    std::lock_guard l(m_);
    if (sqlite3_exec(db_, sql, nullptr, nullptr, nullptr) != SQLITE_OK)
        throw std::runtime_error(std::string("SQLite: ") + sqlite3_errmsg(db_));
}

void Database::migrate() {
    int version;
    {
        auto s = prepare("PRAGMA user_version");
        s.step();
        version = s.i32(0);
    }
    if (version > 1) throw std::runtime_error("新しいバージョンで作成されたデータのため、開けません。HakoCast Server を更新してください。");
    if (version == 1) return;
    transaction([&] {
        exec(R"sql(
CREATE TABLE app_settings (
    key   TEXT PRIMARY KEY,
    value TEXT NOT NULL
);
CREATE TABLE root_folders (
    id         INTEGER PRIMARY KEY AUTOINCREMENT,
    path       TEXT NOT NULL UNIQUE,
    name       TEXT NOT NULL,
    created_at INTEGER NOT NULL
);
CREATE TABLE videos (
    id              INTEGER PRIMARY KEY AUTOINCREMENT,
    root_folder_id  INTEGER NOT NULL REFERENCES root_folders(id) ON DELETE CASCADE,
    relative_path   TEXT NOT NULL,
    parent_dir      TEXT NOT NULL,
    file_name       TEXT NOT NULL,
    display_title   TEXT NOT NULL,
    search_text     TEXT NOT NULL,
    container       TEXT NOT NULL,
    duration_sec    REAL NOT NULL,
    width           INTEGER NOT NULL,
    height          INTEGER NOT NULL,
    video_codec     TEXT NOT NULL,
    pix_fmt         TEXT NOT NULL,
    is_interlaced   INTEGER NOT NULL DEFAULT 0,
    is_hdr          INTEGER NOT NULL DEFAULT 0,
    file_size       INTEGER NOT NULL,
    modified_at     INTEGER NOT NULL,
    added_at        INTEGER NOT NULL,
    missing_since   INTEGER,
    thumb_status    INTEGER NOT NULL DEFAULT 0,
    sprite_status   INTEGER NOT NULL DEFAULT 0,
    UNIQUE(root_folder_id, relative_path)
);
CREATE INDEX idx_videos_folder_dir ON videos(root_folder_id, parent_dir);
CREATE INDEX idx_videos_added ON videos(added_at);
CREATE TABLE audio_tracks (
    id           INTEGER PRIMARY KEY AUTOINCREMENT,
    video_id     INTEGER NOT NULL REFERENCES videos(id) ON DELETE CASCADE,
    stream_index INTEGER NOT NULL,
    language     TEXT,
    title        TEXT,
    codec        TEXT NOT NULL,
    channels     INTEGER NOT NULL
);
CREATE INDEX idx_audio_video ON audio_tracks(video_id);
CREATE TABLE subtitle_tracks (
    id           INTEGER PRIMARY KEY AUTOINCREMENT,
    video_id     INTEGER NOT NULL REFERENCES videos(id) ON DELETE CASCADE,
    stream_index INTEGER NOT NULL,
    language     TEXT,
    title        TEXT,
    codec        TEXT NOT NULL,
    is_text      INTEGER NOT NULL
);
CREATE INDEX idx_subtitle_video ON subtitle_tracks(video_id);
CREATE TABLE watch_history (
    video_id      INTEGER PRIMARY KEY REFERENCES videos(id) ON DELETE CASCADE,
    position_sec  REAL NOT NULL DEFAULT 0,
    is_completed  INTEGER NOT NULL DEFAULT 0,
    updated_at    INTEGER NOT NULL
);
PRAGMA user_version = 1;
)sql");
    });
}
