#include "core_api.h"

#include <cstdio>
#include <cstring>
#include <json.hpp>

#include "engine/core_engine.hpp"

struct hc_engine {
    CoreEngine core;
};

namespace {
// C の呼び出し側に例外を渡さない
template <class F, class R>
R guarded(F f, R fallback, char** error = nullptr) {
    if (error) *error = nullptr;
    try {
        return f();
    } catch (const std::exception& e) {
        if (error) *error = strdup(e.what());
        else fprintf(stderr, "HakoCastCore: %s\n", e.what());
    } catch (...) {
        if (error) *error = strdup("不明なエラー");
    }
    return fallback;
}
}  // namespace

hc_engine* hc_create(const hc_config* c, char** error) {
    return guarded([&] {
        EngineConfig e;
        e.dataDir = c->data_dir;
        e.cacheDir = c->cache_dir;
        e.ffmpeg = c->ffmpeg_path;
        e.ffprobe = c->ffprobe_path;
        return new hc_engine{CoreEngine(e)};
    }, (hc_engine*)nullptr, error);
}
void hc_destroy(hc_engine* e) { delete e; }
int hc_start(hc_engine* e, int port) {
    return guarded([&] { return e->core.start(port); }, -1);
}
void hc_stop(hc_engine* e) {
    guarded([&] { e->core.stop(); return 0; }, 0);
}
int64_t hc_add_folder(hc_engine* e, const char* path, char** error) {
    return guarded([&] { return e->core.addFolder(path); }, (int64_t)-1, error);
}
void hc_remove_folder(hc_engine* e, int64_t id) {
    guarded([&] { e->core.removeFolder(id); return 0; }, 0);
}
void hc_rescan(hc_engine* e, int64_t id) {
    guarded([&] { e->core.rescan(id); return 0; }, 0);
}
char* hc_open_pairing(hc_engine* e) {
    return guarded([&] { return strdup(e->core.openPairing().c_str()); }, (char*)nullptr);
}
void hc_close_pairing(hc_engine* e) {
    guarded([&] { e->core.closePairing(); return 0; }, 0);
}
int hc_rotate_token(hc_engine* e) {
    return guarded([&] { e->core.rotateToken(); return 0; }, -1);
}
char* hc_status_json(hc_engine* e) {
    return guarded([&] {
        using nlohmann::json;
        auto s = e->core.status();
        static const char* pairing[] = {"closed", "waiting", "paired", "locked", "expired"};
        json j{{"serving", s.serving}, {"port", s.port}, {"server_id", s.serverId}, {"token", s.token},
               {"pairing", pairing[static_cast<int>(s.pairing)]}, {"active_sessions", s.sessions}, {"folders", json::array()}};
        for (auto& f : s.folders)
            j["folders"].push_back({{"id", f.folder.id}, {"name", f.folder.name}, {"path", f.folder.path}, {"online", f.online},
                                    {"scanning", f.scanning}, {"video_count", f.videoCount}});
        return strdup(j.dump(-1, ' ', false, json::error_handler_t::replace).c_str());
    }, (char*)nullptr);
}
void hc_free_string(char* s) { free(s); }
