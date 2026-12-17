#pragma once
#include <sqlite3.h>

#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

// 1行ずつ読むプリペアドステートメント。生存中は DB のロックを保持する。
class Statement {
public:
    Statement(sqlite3* db, std::recursive_mutex& m, const char* sql);
    ~Statement() { sqlite3_finalize(st_); }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;

    template <class... A>
    Statement& bind(const A&... args) {
        int i = 0;
        (bindOne(++i, args), ...);
        return *this;
    }
    bool step();  // 行があれば true
    void run() { while (step()) {} }

    int64_t i64(int c) const { return sqlite3_column_int64(st_, c); }
    int i32(int c) const { return sqlite3_column_int(st_, c); }
    double real(int c) const { return sqlite3_column_double(st_, c); }
    bool isNull(int c) const { return sqlite3_column_type(st_, c) == SQLITE_NULL; }
    std::string text(int c) const;

private:
    void bindOne(int i, int64_t v) { check(sqlite3_bind_int64(st_, i, v)); }
    void bindOne(int i, int v) { check(sqlite3_bind_int64(st_, i, v)); }
    void bindOne(int i, bool v) { check(sqlite3_bind_int64(st_, i, v)); }
    void bindOne(int i, double v) { check(sqlite3_bind_double(st_, i, v)); }
    void bindOne(int i, std::string_view v) {
        check(sqlite3_bind_text(st_, i, v.data() ? v.data() : "", (int)v.size(), SQLITE_TRANSIENT));
    }
    void check(int rc) const;

    std::unique_lock<std::recursive_mutex> lock_;
    sqlite3* db_;
    sqlite3_stmt* st_ = nullptr;
};

// 接続は1本を全スレッドで共有し、ロックで直列化する
class Database {
public:
    explicit Database(const std::string& path);
    ~Database() { sqlite3_close(db_); }
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    Statement prepare(const char* sql) { return Statement(db_, m_, sql); }
    void exec(const char* sql);
    int64_t lastInsertId() const { return sqlite3_last_insert_rowid(db_); }

    template <class F>
    void transaction(F&& f) {
        std::lock_guard l(m_);
        exec("BEGIN IMMEDIATE");
        try {
            f();
            exec("COMMIT");
        } catch (...) {
            sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
            throw;
        }
    }

private:
    void migrate();
    std::recursive_mutex m_;
    sqlite3* db_ = nullptr;
};
