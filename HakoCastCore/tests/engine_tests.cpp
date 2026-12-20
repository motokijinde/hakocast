// CoreEngine・C API・画像生成のテスト。本物の ffmpeg / ffprobe とフォルダ監視を使う
#ifdef _WIN32
#include <windows.h>
#else
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <atomic>
#include <cmath>
#include <fstream>
#include <iostream>
#include <json.hpp>

#include "core_api.h"
#include "engine/core_engine.hpp"
#include "infra/crypto_token_generator.hpp"
#include "infra/fsevents_watcher.hpp"
#include "infra/process_spawner.hpp"
#include "infra/utf8_path.hpp"

extern "C" hc_engine* open_engine(const char* data, const char* cache, char** error);

namespace fs = std::filesystem;
using nlohmann::json;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                            \
    do {                                                                    \
        ++g_checks;                                                         \
        if (!(c)) {                                                         \
            ++g_failed;                                                     \
            std::cerr << "FAIL " << __func__ << ":" << __LINE__ << " " #c "\n"; \
        }                                                                   \
    } while (0)

fs::path g_samples;

struct TempDir {
    fs::path path;
    TempDir() {
#ifdef _WIN32
        path = fs::temp_directory_path() / ("hakocast_engine_" + randomHex(6));
        fs::create_directories(path);
        path = fs::canonical(path);
#else
        char t[] = "/tmp/hakocast_engine_XXXXXX";
        path = fs::canonical(mkdtemp(t));
#endif
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

template <class F>
bool eventually(F f, std::chrono::milliseconds limit = 25s) {
    for (auto end = Clock::now() + limit; Clock::now() < end; std::this_thread::sleep_for(50ms))
        if (f()) return true;
    return false;
}
void ffmpeg(std::vector<std::string> a) {
    a.insert(a.begin(), {"ffmpeg", "-v", "error", "-y"});
    if (!runAndCapture(a, 120s)) throw std::runtime_error("テスト動画を作れません: " + a.back());
}

void makeSamples() {
#ifdef _WIN32
    const char* h264 = "h264_mf";
#else
    const char* h264 = "h264_videotoolbox";
#endif
    // 明るさが時刻に比例する動画。1秒ごとにキーフレームがある
    ffmpeg({"-f", "lavfi", "-i", "color=black:s=320x180:r=24:d=65,format=yuv420p,geq=lum='16+3*T':cb=128:cr=128", "-f", "lavfi", "-i", "anullsrc=d=65",
            "-c:v", h264, "-b:v", "1M", "-g", "24", "-c:a", "aac", pathToUtf8(g_samples / "ramp.mkv")});
    ffmpeg({"-f", "lavfi", "-i", "testsrc2=s=1440x1080:r=24:d=3,setsar=4/3", "-c:v", h264, "-b:v", "2M", pathToUtf8(g_samples / "wide.mkv")});
#ifdef _WIN32
    ffmpeg({"-f", "lavfi", "-i", "testsrc2=s=1280x720:r=24:d=3,format=yuv420p10le,setparams=color_primaries=bt2020:color_trc=smpte2084:colorspace=bt2020nc",
            "-c:v", "libvpx-vp9", "-profile:v", "2", "-b:v", "2M", pathToUtf8(g_samples / "hdr.mp4")});
#else
    ffmpeg({"-f", "lavfi", "-i", "testsrc2=s=1280x720:r=24:d=3,format=p010le,setparams=color_primaries=bt2020:color_trc=smpte2084:colorspace=bt2020nc",
            "-c:v", "hevc_videotoolbox", "-profile:v", "main10", "-b:v", "4M", "-tag:v", "hvc1", pathToUtf8(g_samples / "hdr.mp4")});
#endif
    ffmpeg({"-display_rotation", "90", "-i", pathToUtf8(g_samples / "hdr.mp4"), "-c", "copy", pathToUtf8(g_samples / "portrait.mp4")});
}

struct Engine {
    CoreEngine core;
    httplib::Client client;
    static EngineConfig config(const fs::path& dir) {
        EngineConfig c;
        c.dataDir = pathToUtf8(dir / "data");
        c.cacheDir = pathToUtf8(dir / "cache");
        c.host = "127.0.0.1";
        c.bonjour = false;
        c.scan = {300ms, 1s, 500ms};
        return c;
    }
    explicit Engine(const fs::path& dir) : core(config(dir)), client("127.0.0.1", core.start(0)) {
        client.set_read_timeout(30);
        client.set_default_headers({{"Authorization", "Bearer " + core.status().token}});
    }
    json get(const std::string& p) {
        auto r = client.Get(p);
        return r && r->status == 200 ? json::parse(r->body) : json();
    }
    // 名前が一致する動画。なければ null
    json find(const std::string& file) {
        auto r = get("/api/search?q=" + file);
        for (auto& v : r["videos"])
            if (v["file_name"] == file) return v;
        return nullptr;
    }
    std::string image(const std::string& path) {
        std::string body;
        eventually([&] {
            auto r = client.Get(path);
            if (r->status == 200) body = r->body;
            return r->status != 202;
        });
        return body;
    }
};

std::string imageSize(const fs::path& f) {
    return runAndCapture({"ffprobe", "-v", "error", "-show_entries", "stream=width,height,sample_aspect_ratio", "-of", "csv=p=0", pathToUtf8(f)}, 10s).value_or("");
}

void testAutomaticScan() {
    TempDir t;
    fs::create_directories(t.path / "a/sub");
    fs::create_directories(t.path / "b");
    fs::copy(g_samples / "ramp.mkv", t.path / "a/one.mkv");
    Engine e(t.path);
    e.core.addFolder(pathToUtf8(t.path / "a"));
    auto b = e.core.addFolder(pathToUtf8(t.path / "b"));
    CHECK(eventually([&] { return !e.find("one.mkv").is_null(); }));  // 書き込み直後でも、待ってから自動で登録される

    fs::copy(g_samples / "wide.mkv", t.path / "a/sub/two.mkv");
    CHECK(eventually([&] { return !e.find("two.mkv").is_null(); }));

    // 別の登録フォルダへ移動しても、同じ動画として履歴を引き継ぐ
    auto id = e.find("one.mkv")["id"].get<int>();
    e.client.Post("/api/videos/" + std::to_string(id) + "/progress", R"({"position_sec":30})", "application/json");
    fs::rename(t.path / "a/one.mkv", t.path / "b/moved.mkv");
    CHECK(eventually([&] { return !e.find("moved.mkv").is_null(); }));
    auto v = e.find("moved.mkv");
    CHECK(v["id"] == id && v["root_id"] == b && v["position_sec"] == 30);
    CHECK(eventually([&] { return e.find("one.mkv").is_null(); }));

    fs::remove(t.path / "a/sub/two.mkv");
    CHECK(eventually([&] { return e.find("two.mkv").is_null(); }));

    // 取り外し中に中身が変わっても、再接続時に自動で反映される
    fs::rename(t.path / "b", t.path / "unplugged");
    CHECK(eventually([&] { return !e.core.status().folders[1].online; }));
    std::this_thread::sleep_for(2s);
    CHECK(e.core.status().folders[1].videoCount == 1);
    fs::copy(g_samples / "wide.mkv", t.path / "unplugged/three.mkv");
    fs::rename(t.path / "unplugged", t.path / "b");
    CHECK(eventually([&] { return !e.find("three.mkv").is_null(); }));
    CHECK(e.find("moved.mkv")["position_sec"] == 30);

    e.core.removeFolder(b);
    CHECK(e.core.status().folders.size() == 1 && e.find("moved.mkv").is_null());
}

void testImages() {
    TempDir t;
    fs::create_directories(t.path / "v");
    for (auto f : {"ramp.mkv", "wide.mkv", "hdr.mp4", "portrait.mp4"}) fs::copy(g_samples / f, t.path / "v" / f);
    Engine e(t.path);
    e.core.addFolder(pathToUtf8(t.path / "v"));
    CHECK(eventually([&] { return !e.find("ramp.mkv").is_null() && !e.find("portrait.mp4").is_null(); }));
    auto url = [&](const char* f) { return "/api/videos/" + std::to_string(e.find(f)["id"].get<int>()); };
    auto file = t.path / "x.jpg";
    auto thumb = [&](const char* f) {
        std::ofstream(file, std::ios::binary) << e.image(url(f) + "/thumbnail");
        return imageSize(file);
    };
    CHECK(thumb("ramp.mkv").starts_with("640,360"));
    CHECK(thumb("wide.mkv").starts_with("640,360"));  // 横長ピクセルを補正
    CHECK(thumb("hdr.mp4").starts_with("640,360"));
    CHECK(thumb("portrait.mp4").starts_with("360,640"));
    // 開かれなくても、スキャン後にすべて生成される
    auto images = [&] { return std::distance(fs::directory_iterator(t.path / "cache/images"), fs::directory_iterator()); };
    CHECK(eventually([&] { return images() == 4; }));

    CHECK(e.client.Get(url("ramp.mkv") + "/sprite.json")->status == 202);
    auto sprite = e.image(url("ramp.mkv") + "/sprite.jpg");
    std::ofstream(file, std::ios::binary) << sprite;
    auto j = e.get(url("ramp.mkv") + "/sprite.json");
    CHECK(j["interval_sec"] == 10 && j["count"] == 7 && j["columns"] == 7 && j["tile_width"] == 160 && j["tile_height"] == 90);
    CHECK(imageSize(file).starts_with("1120,90"));
    for (int k = 0; k < 7; ++k) {
        auto p = runAndCapture({"ffmpeg", "-v", "error", "-i", pathToUtf8(file), "-vf",
                                "crop=100:50:" + std::to_string(k * 160 + 30) + ":20,scale=1:1,format=gray", "-f", "rawvideo", "-"},
                               10s)
                     .value_or("");
        double expected = 30.0 * k * 255 / 219;  // k*10 秒の明るさ
        CHECK(p.size() == 1 && std::abs((unsigned char)p[0] - expected) < 3);
    }
    std::ofstream(file, std::ios::binary) << e.image(url("portrait.mp4") + "/sprite.jpg");
    CHECK(imageSize(file).starts_with("90,160"));

    // キャッシュが消えても作り直す
    fs::remove_all(t.path / "cache/images");
    fs::create_directories(t.path / "cache/images");
    CHECK(e.client.Get(url("ramp.mkv") + "/thumbnail")->status == 202);
    CHECK(!e.image(url("ramp.mkv") + "/thumbnail").empty());
    CHECK(e.client.Get("/api/videos/999/thumbnail")->status == 404);

    // 同じ名前で別の動画に差し替えると、cache_key が変わり、画像も作り直される
    auto before = e.find("ramp.mkv");
    fs::copy_file(g_samples / "portrait.mp4", t.path / "v/ramp.mkv", fs::copy_options::overwrite_existing);
    CHECK(eventually([&] { return e.find("ramp.mkv")["cache_key"] != before["cache_key"]; }));
    CHECK(e.find("ramp.mkv")["id"] == before["id"]);
    CHECK(thumb("ramp.mkv").starts_with("360,640"));
}

void testTrimCache() {
    TempDir t;
    fs::create_directories(t.path / "i");
    fs::create_directories(t.path / "s/old");
    auto file = [&](const fs::path& p, int age) {
        std::ofstream(p) << std::string(1000, 'x');
        fs::last_write_time(p, fs::file_time_type::clock::now() - std::chrono::hours(age));
    };
    file(t.path / "i/a.jpg", 3);
    file(t.path / "i/b.jpg", 1);
    file(t.path / "i/c.jpg.tmp", 9);
    file(t.path / "s/old/2.vtt", 5);
    fs::last_write_time(t.path / "s/old", fs::file_time_type::clock::now() - std::chrono::hours(5));
    trimCache({t.path / "i", t.path / "s"}, 3000);
    CHECK(fs::exists(t.path / "s/old"));
    touchCache(t.path / "i/a.jpg");
    trimCache({t.path / "i", t.path / "s", t.path / "nothing"}, 1500);
    CHECK(!fs::exists(t.path / "s/old") && !fs::exists(t.path / "i/b.jpg"));
    CHECK(fs::exists(t.path / "i/a.jpg") && fs::exists(t.path / "i/c.jpg.tmp"));
}

void testSessionsAndToken() {
    TempDir t;
    fs::create_directories(t.path / "v");
    fs::copy(g_samples / "ramp.mkv", t.path / "v/ramp.mkv");
    Engine e(t.path);
    e.core.addFolder(pathToUtf8(t.path / "v"));
    CHECK(eventually([&] { return !e.find("ramp.mkv").is_null(); }));
    auto open = [&] { return json::parse(e.client.Post("/api/videos/1/sessions")->body)["stream_url"].get<std::string>(); };
    auto url = open();
    CHECK(e.client.Get(url)->status == 200 && e.core.status().sessions == 1);
    e.core.rotateToken();
    CHECK(e.client.Get(url)->status == 404 && e.client.Get("/api/home")->status == 401);
    CHECK(e.core.status().sessions == 0);

    e.client.set_default_headers({{"Authorization", "Bearer " + e.core.status().token}});
    url = open();
    auto port = e.core.status().port;
    std::thread waiting([&] { httplib::Client("127.0.0.1", port).Get(url.substr(0, url.rfind('/')) + "/seg_9.m4s"); });
    std::this_thread::sleep_for(50ms);
    auto begin = Clock::now();
    e.core.stop();
    waiting.join();
    CHECK(Clock::now() - begin < 8s);
    CHECK(!e.core.status().serving && !e.client.Get("/api/home"));
    CHECK(fs::is_empty(t.path / "cache/sessions"));
    CHECK(e.core.start(port) == port && e.client.Get("/api/home")->status == 200);  // 同じポートで再開できる
}

void testLeftovers() {
    TempDir t;
    fs::create_directories(t.path / "cache/sessions/x");
    fs::create_directories(t.path / "other");
#ifdef _WIN32
    // Windows は Job Object で子プロセスを管理するため、残留セッションディレクトリの掃除のみ確認する
    { Engine e(t.path); }
    CHECK(!fs::exists(t.path / "cache/sessions/x"));
#else
    auto spawn = [&](const fs::path& out) {
        auto proc = spawnProcess({"ffmpeg", "-v", "error", "-re", "-f", "lavfi", "-i", "anullsrc", "-t", "100", pathToUtf8(out)});
        std::this_thread::sleep_for(500ms);
        proc.suspend();  // 先読みの制限で一時停止したまま残った状態
        return proc;
    };
    auto ours = spawn(t.path / "cache/sessions/x/a.wav"), others = spawn(t.path / "other/a.wav");
    { Engine e(t.path); }
    CHECK(ours.tryReap());
    CHECK(!others.tryReap());  // 関係のない ffmpeg には触れない
    others.terminate();
    CHECK(!fs::exists(t.path / "cache/sessions/x"));
#endif
}

void testCApi() {
    TempDir t;
    auto videoDir = t.path / utf8ToPath("動画");
    fs::create_directories(videoDir);
    auto data = pathToUtf8(t.path / "data"), cache = pathToUtf8(t.path / "cache");
    auto videoDirUtf8 = pathToUtf8(videoDir);
    char* error = nullptr;
    auto e = open_engine(data.c_str(), cache.c_str(), &error);
    CHECK(e && !error);
    CHECK(!open_engine(data.c_str(), cache.c_str(), &error) && error && std::string(error).find("すでに起動") != std::string::npos);
    hc_free_string(error);
    auto status = [&] {
        char* s = hc_status_json(e);
        auto j = json::parse(s);
        hc_free_string(s);
        return j;
    };
    CHECK(status()["serving"] == false && status()["token"].get<std::string>().size() == 64);
    auto id = hc_add_folder(e, videoDirUtf8.c_str(), &error);
    CHECK(id > 0 && !error && status()["folders"][0]["name"] == "動画");
    CHECK(hc_add_folder(e, videoDirUtf8.c_str(), &error) == -1 && std::string(error) == "すでに登録されています");
    hc_free_string(error);
    CHECK(hc_add_folder(e, "/nonexistent", nullptr) == -1);
    auto token = status()["token"];
    CHECK(hc_rotate_token(e) == 0 && status()["token"] != token);
    hc_rescan(e, 0);
    hc_remove_folder(e, id);
    CHECK(status()["folders"].empty());
    hc_destroy(e);
    e = open_engine(data.c_str(), cache.c_str(), nullptr);  // 終了後はまた開ける
    CHECK(e && status()["token"] != token);
    hc_destroy(e);
}

void testPortFallback() {
    TempDir t;
    httplib::Server other;
    int used = other.bind_to_any_port("127.0.0.1");
    std::thread th([&] { other.listen_after_bind(); });
    other.wait_until_ready();
    {
        CoreEngine e(Engine::config(t.path));
        int p = e.start(used);
        CHECK(p > 0 && p != used && e.start(used) == p);
    }
    other.stop();
    th.join();
}

// 解析が固まっていても、フォルダの解除と終了をすぐに終えられる
void testHungProbe() {
    TempDir t;
    fs::create_directories(t.path / "videos");
    std::ofstream(t.path / "videos/a.mp4") << "x";
    auto c = Engine::config(t.path);
#ifdef _WIN32
    auto script = t.path / "ffprobe.cmd";
    std::ofstream(script) << "@echo off\r\ntype nul > \"" << pathToUtf8(t.path / "started") << "\"\r\nping -n 26 127.0.0.1 > nul\r\n";
    c.ffprobe = pathToUtf8(script);
#else
    std::ofstream(t.path / "ffprobe") << "#!/bin/sh\ntouch '" + (t.path / "started").string() + "'\nexec sleep 25\n";
    fs::permissions(t.path / "ffprobe", fs::perms::owner_all);
    c.ffprobe = pathToUtf8(t.path / "ffprobe");
#endif
    auto started = [&] { return eventually([&] { return fs::exists(t.path / "started"); }); };
    auto begin = Clock::now();
    {
        CoreEngine e(c);
        auto id = e.addFolder(pathToUtf8(t.path / "videos"));
        CHECK(started());
        begin = Clock::now();
        e.removeFolder(id);
        CHECK(Clock::now() - begin < 3s);
        fs::remove(t.path / "started");
        e.addFolder(pathToUtf8(t.path / "videos"));  // 中断したファイルは「解析できない」とみなさず、もう一度解析する
        CHECK(started());
        begin = Clock::now();
    }
    CHECK(Clock::now() - begin < 3s);
}

// 監視中のフォルダが消えても空回りせず、戻れば監視を再開する（外付けドライブの抜き差しに相当）
void testWatcherReconnect() {
    TempDir t;
    auto dir = t.path / "drive", late = t.path / "late";
    fs::create_directories(dir);
    std::atomic<int> n{0};
    FsEventsWatcher w([&](const std::string&) { ++n; });
    w.watch({pathToUtf8(dir), pathToUtf8(late)});  // late は最初は存在しない
    std::this_thread::sleep_for(1s);
    fs::remove_all(dir);
    CHECK(eventually([&] { return n > 0; }));
#ifdef _WIN32
    auto cpu = [] {
        FILETIME c, e, k, u;
        GetProcessTimes(GetCurrentProcess(), &c, &e, &k, &u);
        return ((uint64_t(k.dwHighDateTime) << 32 | k.dwLowDateTime) + (uint64_t(u.dwHighDateTime) << 32 | u.dwLowDateTime)) / 10000;
    };
    auto before = cpu();
    std::this_thread::sleep_for(2s);
    CHECK(cpu() - before < 500);  // ミリ秒
#endif
    fs::create_directories(dir);
    fs::create_directories(late);
    std::this_thread::sleep_for(18s);  // 開き直す間隔（15秒）より長く待つ
    for (auto& d : {dir, late}) {
        int prev = n;
        std::ofstream(d / "new.txt") << "x";
        CHECK(eventually([&] { return n > prev; }));
        std::this_thread::sleep_for(2s);  // 遅れて届く通知を次の確認に混ぜない
    }
}

int main() {
    TempDir samples;
    g_samples = samples.path;
    try {
        makeSamples();
        for (auto f : {testAutomaticScan, testWatcherReconnect, testImages, testTrimCache, testSessionsAndToken, testLeftovers, testCApi, testPortFallback, testHungProbe}) {
            try {
                f();
            } catch (const std::exception& x) {
                ++g_failed;
                std::cerr << "例外 " << x.what() << "\n";
            }
        }
    } catch (const std::exception& x) {
        ++g_failed;
        std::cerr << x.what() << "\n";
    }
    std::cout << g_checks << "件中 " << g_failed << "件失敗\n";
    return g_failed ? 1 : 0;
}
