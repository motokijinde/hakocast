#include "network/api_controller.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <json.hpp>

using nlohmann::json;

namespace {
void send(httplib::Response& res, const json& j) {
    // ファイル名に不正な UTF-8 が含まれていても応答全体を失敗させない
    res.set_content(j.dump(-1, ' ', false, json::error_handler_t::replace), "application/json");
}
std::optional<int64_t> parseId(const std::string& s) {
    int64_t v = 0;
    auto [p, e] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (e != std::errc() || p != s.data() + s.size()) return std::nullopt;
    return v;
}
json toJson(const VideoSummary& v) {
    return {{"id", v.id}, {"root_id", v.rootId}, {"dir", v.parentDir}, {"file_name", v.fileName}, {"title", v.title},
            {"duration_sec", v.durationSec}, {"width", v.width}, {"height", v.height}, {"is_hdr", v.isHdr},
            {"added_at", v.addedAt}, {"position_sec", v.positionSec}, {"is_completed", v.isCompleted},
            {"cache_key", v.cacheKey()}};
}
json toJson(const std::vector<VideoSummary>& list) {
    auto a = json::array();
    for (auto& v : list) a.push_back(toJson(v));
    return a;
}
}  // namespace

void sendError(httplib::Response& res, int status, const char* code, const char* message) {
    res.status = status;
    send(res, {{"error", {{"code", code}, {"message", message}}}});
}

// 動画と実ファイルの両方がそろっていれば返す。なければエラー応答を設定する
std::optional<VideoDetail> ApiController::findPlayable(const httplib::Request& req, httplib::Response& res) {
    auto id = parseId(req.matches[1]);
    auto v = id ? videos_.detail(*id) : std::nullopt;
    if (!v) {
        sendError(res, 404, "NOT_FOUND", "動画が見つかりません");
        return std::nullopt;
    }
    switch (library_.checkFile(*v)) {
        case FileStatus::offline: sendError(res, 503, "FOLDER_OFFLINE", "保存先のフォルダに接続できません"); return std::nullopt;
        case FileStatus::missing: sendError(res, 410, "FILE_MISSING", "動画ファイルが見つかりません"); return std::nullopt;
        case FileStatus::ok: break;
    }
    return v;
}

// 未生成なら 202 を返し、生成を予約する
void ApiController::sendImage(const httplib::Request& req, httplib::Response& res, AssetKind kind) {
    auto id = parseId(req.matches[1]);
    auto v = id ? videos_.detail(*id) : std::nullopt;
    if (!v) return sendError(res, 404, "NOT_FOUND", "動画が見つかりません");
    auto a = assets_.request(*v, kind);
    if (a.state == AssetState::failed) return sendError(res, 404, "NOT_AVAILABLE", "画像を作成できませんでした");
    std::ifstream f(a.file, std::ios::binary);
    if (a.state == AssetState::pending || !f) {
        res.status = 202;
        res.set_header("Retry-After", "2");
        return send(res, {{"status", "pending"}});
    }
    if (req.path.ends_with(".json")) {
        auto s = spriteLayout(v->summary);
        return send(res, {{"interval_sec", s.intervalSec}, {"count", s.count}, {"columns", s.columns},
                          {"tile_width", s.tileWidth}, {"tile_height", s.tileHeight}});
    }
    res.set_header("Cache-Control", "private, max-age=3600");
    res.set_content(std::string(std::istreambuf_iterator<char>(f), {}), "image/jpeg");
}

void ApiController::createSession(const httplib::Request& req, httplib::Response& res) {
    auto v = findPlayable(req, res);
    if (!v) return;
    auto bad = [&](const char* m) { sendError(res, 400, "BAD_REQUEST", m); };
    auto body = req.body.empty() ? json::object() : json::parse(req.body, nullptr, false);
    if (!body.is_object()) return bad("JSON が不正です");
    auto given = [&](const char* k) { return body.contains(k) && !body[k].is_null(); };

    StreamOptions o;
    if (given("quality")) {
        auto q = body["quality"].is_string() ? parseQuality(body["quality"].get<std::string>()) : std::nullopt;
        if (!q) return bad("quality が不正です");
        o.quality = *q;
    }
    if (given("audio")) {
        if (!body["audio"].is_number_integer()) return bad("audio が不正です");
        auto n = body["audio"].get<int64_t>();
        if (std::none_of(v->audio.begin(), v->audio.end(), [&](auto& t) { return t.streamIndex == n; })) return bad("audio が不正です");
        o.audio = (int)n;
    }
    if (given("burn_sub")) {
        if (!body["burn_sub"].is_number_integer()) return bad("burn_sub が不正です");
        auto n = body["burn_sub"].get<int64_t>();
        if (std::none_of(v->subtitles.begin(), v->subtitles.end(), [&](auto& t) { return !t.isText && t.streamIndex == n; }))
            return bad("burn_sub には画像字幕を指定してください");
        o.burnSubtitle = (int)n;
    }
    if (given("start_sec")) {
        if (!body["start_sec"].is_number()) return bad("start_sec が不正です");
        o.startSec = body["start_sec"].get<double>();
        if (!std::isfinite(o.startSec) || o.startSec < 0) return bad("start_sec が不正です");
    }
    auto r = sessions_.create(*v, library_.fullPath(*v), o);
    if (r.busy) return sendError(res, 503, "TRANSCODE_LIMIT", "同時に再生できる台数の上限に達しています。しばらくしてから、もう一度お試しください。");
    if (!r.session) return sendError(res, 500, "TRANSCODE_FAILED", "変換を開始できませんでした");
    bool direct = !r.session->hls;
    send(res, {{"session_id", r.session->id}, {"mode", direct ? "direct" : "hls"},
               {"stream_url", "/stream/" + r.session->id + (direct ? "/media.mp4" : "/master.m3u8")}});
}

void ApiController::registerRoutes(httplib::Server& s) {
    s.Get("/api/home", [this](const httplib::Request&, httplib::Response& res) {
        auto folders = json::array();
        for (auto& f : folders_.all())
            folders.push_back({{"id", f.id}, {"name", f.name}, {"online", LibraryService::isOnline(f)}});
        send(res, {{"continue_watching", toJson(videos_.continueWatching(20))},
                   {"recently_added", toJson(videos_.recentlyAdded(20))},
                   {"folders", folders}});
    });

    s.Get("/api/browse", [this](const httplib::Request& req, httplib::Response& res) {
        auto id = parseId(req.get_param_value("root_id"));
        if (!id) return sendError(res, 400, "BAD_REQUEST", "root_id が必要です");
        auto f = folders_.find(*id);
        if (!f) return sendError(res, 404, "NOT_FOUND", "フォルダが見つかりません");
        auto dir = req.get_param_value("dir"), q = req.get_param_value("q");
        json out{{"root_id", f->id}, {"root_name", f->name}, {"online", LibraryService::isOnline(*f)}, {"dir", dir}};
        out["directories"] = q.empty() ? json(videos_.subdirectories(*id, dir)) : json::array();
        out["videos"] = toJson(q.empty() ? videos_.browse(*id, dir) : videos_.searchUnder(*id, dir, q));
        send(res, out);
    });

    s.Get("/api/search", [this](const httplib::Request& req, httplib::Response& res) {
        auto q = req.get_param_value("q");
        if (q.empty()) return sendError(res, 400, "BAD_REQUEST", "q が必要です");
        send(res, {{"videos", toJson(videos_.search(q))}});
    });

    s.Get(R"(/api/videos/(\d+))", [this](const httplib::Request& req, httplib::Response& res) {
        auto v = findPlayable(req, res);
        if (!v) return;
        auto j = toJson(v->summary);
        j["audio_tracks"] = json::array();
        for (auto& t : v->audio)
            j["audio_tracks"].push_back({{"stream_index", t.streamIndex}, {"language", t.language}, {"title", t.title},
                                         {"codec", t.codec}, {"channels", t.channels}});
        j["subtitle_tracks"] = json::array();
        for (auto& t : v->subtitles)
            j["subtitle_tracks"].push_back({{"stream_index", t.streamIndex}, {"language", t.language}, {"title", t.title},
                                            {"codec", t.codec}, {"is_text", t.isText}});
        send(res, j);
    });

    s.Post(R"(/api/videos/(\d+)/progress)", [this](const httplib::Request& req, httplib::Response& res) {
        auto id = parseId(req.matches[1]);
        auto v = id ? videos_.detail(*id) : std::nullopt;
        if (!v) return sendError(res, 404, "NOT_FOUND", "動画が見つかりません");
        auto body = json::parse(req.body, nullptr, false);
        if (!body.is_object() || !body.contains("position_sec") || !body["position_sec"].is_number())
            return sendError(res, 400, "BAD_REQUEST", "position_sec が必要です");
        auto pos = body["position_sec"].get<double>();
        if (!std::isfinite(pos) || pos < 0) return sendError(res, 400, "BAD_REQUEST", "position_sec が不正です");
        send(res, {{"is_completed", history_.save(*id, pos, v->summary.durationSec, now_())}});
    });

    s.Get(R"(/api/videos/(\d+)/thumbnail)", [this](const httplib::Request& q, httplib::Response& r) { sendImage(q, r, AssetKind::thumbnail); });
    s.Get(R"(/api/videos/(\d+)/sprite\.(?:json|jpg))", [this](const httplib::Request& q, httplib::Response& r) { sendImage(q, r, AssetKind::sprite); });

    s.Post(R"(/api/videos/(\d+)/sessions)", [this](const httplib::Request& req, httplib::Response& res) { createSession(req, res); });
    s.Delete(R"(/api/sessions/([0-9a-f]{32}))", [this](const httplib::Request& req, httplib::Response& res) {
        if (!sessions_.close(req.matches[1])) return sendError(res, 404, "NOT_FOUND", "セッションが見つかりません");
        send(res, json::object());
    });
}
