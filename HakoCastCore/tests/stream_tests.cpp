// 本物の ffmpeg を使った配信のテスト。テスト動画では、5秒ごとに白フラッシュとビープ音が同時に始まる
#ifndef _WIN32
#include <unistd.h>
#endif

#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <json.hpp>
#include <sstream>

#include "infra/crypto_token_generator.hpp"
#include "infra/ffprobe_runner.hpp"
#include "infra/process_spawner.hpp"
#include "infra/utf8_path.hpp"
#include "network/http_server.hpp"

#ifdef near
#undef near
#endif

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

fs::path g_dir;

std::string run(std::vector<std::string> args) { return runAndCapture(args, 120s).value_or("<失敗>"); }
void ffmpeg(std::vector<std::string> args) {
    args.insert(args.begin(), {"ffmpeg", "-v", "error", "-y"});
    if (!runAndCapture(args, 300s)) throw std::runtime_error("テスト動画を作れません: " + args.back());
}
void write(const fs::path& p, const std::string& s) { std::ofstream(p, std::ios::binary) << s; }

// 画面下部に白い矩形を 1〜3 秒、5〜7 秒 … と出す PGS 字幕
std::string makePgs(int seconds) {
    std::string out;
    auto be = [](uint32_t v, int bytes) {
        std::string s;
        for (int i = bytes - 1; i >= 0; --i) s += (char)(v >> (8 * i));
        return s;
    };
    auto seg = [&](int t, int type, const std::string& b) { out += "PG" + be((uint32_t)t * 90000, 4) + be(0, 4) + be(type, 1) + be((uint32_t)b.size(), 2) + b; };
    const int w = 400, h = 100;
    std::string rle;
    for (int i = 0; i < h; ++i) rle += be(0, 1) + be(0xC0 | (w >> 8), 1) + be(w & 255, 1) + be(1, 1) + be(0, 2);
    int n = 0;
    for (int t = 1; t < seconds; t += 4)
        for (bool show : {true, false}) {
            int at = show ? t : t + 2;
            seg(at, 0x16, be(1920, 2) + be(1080, 2) + be(0x10, 1) + be(n++, 2) + be(show ? 0x80 : 0, 1) + be(0, 2) + be(show, 1) +
                              (show ? be(0, 4) + be(760, 2) + be(900, 2) : ""));
            seg(at, 0x17, be(1, 1) + be(0, 1) + be(760, 2) + be(900, 2) + be(w, 2) + be(h, 2));
            if (show) {
                seg(at, 0x14, be(0, 2) + be(1, 1) + be(235, 1) + be(128, 1) + be(128, 1) + be(255, 1));
                seg(at, 0x15, be(0, 2) + be(0, 1) + be(0xC0, 1) + be((uint32_t)rle.size() + 4, 3) + be(w, 2) + be(h, 2) + rle);
            }
            seg(at, 0x80, "");
        }
    return out;
}

void makeSamples(const fs::path& d) {
    auto picture = [](const std::string& size, int sec) {
        return "testsrc2=s=" + size + ":r=24:d=" + std::to_string(sec) +
               ",drawbox=w=iw/2:h=ih:color=black:t=fill,drawbox=w=iw/2:h=ih:color=white:t=fill:enable='lt(mod(t,5),0.5)'";
    };
    auto beep = [](int sec) { return "aevalsrc='if(lt(mod(t,5),0.5),0.5*sin(2*PI*440*t),0)':s=48000:d=" + std::to_string(sec); };
    auto make = [&](std::vector<std::string> a, std::vector<std::string> b) {
        a.insert(a.end(), b.begin(), b.end());
        ffmpeg(a);
    };
    write(d / "s.srt", "1\n00:00:01,000 --> 00:00:03,000\nこんにちは\n\n2\n00:00:20,000 --> 00:00:22,000\nT=20\n");
    write(d / "s.sup", makePgs(40));
    auto src = d.parent_path();
    fs::rename(d / "s.srt", src / "s.srt");
    fs::rename(d / "s.sup", src / "s.sup");
    auto input = [&](const std::string& size, int sec) {
        return std::vector<std::string>{"-f", "lavfi", "-i", picture(size, sec), "-f", "lavfi", "-i", beep(sec)};
    };
#ifdef _WIN32
    const char* h264 = "h264_mf";
#else
    const char* h264 = "h264_videotoolbox";
#endif
    // 音声2本（2本目は無音）、テキスト字幕2本、画像字幕1本。入力の先頭は0秒にそろえられるため、画像字幕は1秒ずらす
    make(input("1280x720", 40),
         {"-f", "lavfi", "-i", "anullsrc=d=40", "-i", pathToUtf8(src / "s.srt"), "-itsoffset", "1", "-i", pathToUtf8(src / "s.sup"),
          "-map", "0", "-map", "1", "-map", "2", "-map", "3", "-map", "3", "-map", "4", "-c:v", h264, "-b:v", "1M", "-c:a", "aac",
          "-c:s:0", "srt", "-c:s:1", "ass", "-c:s:2", "copy", "-metadata:s:a:0", "language=jpn", "-metadata:s:s:0", "language=jpn",
          "-metadata:s:s:1", "language=jpn", pathToUtf8(d / "multi.mkv")});
    make(input("640x360", 240), {"-c:v", h264, "-b:v", "500k", "-c:a", "aac", pathToUtf8(d / "long.mkv")});
    make(input("1280x720", 12), {"-c:v", h264, "-b:v", "1M", "-pix_fmt", "yuv420p", "-c:a", "aac", pathToUtf8(d / "direct.mp4")});
    make(input("640x360", 12), {"-an", "-c:v", h264, "-b:v", "500k", pathToUtf8(d / "silent.mkv")});
    make(input("640x360", 12), {"-c:v", h264, "-bf", "2", "-g", "120", "-b:v", "500k", "-c:a", "aac", pathToUtf8(d / "bframes.avi")});
    make(input("640x360", 12), {"-c:v", "flv", "-g", "120", "-b:v", "500k", "-ar", "44100", "-c:a", "aac", pathToUtf8(d / "old.flv")});
#ifdef _WIN32
    make(input("720x480", 12), {"-vf", "setfield=tff", "-flags", "+ilme+ildct", "-c:v", "mpeg2video",
                                "-b:v", "6M", "-c:a", "aac", pathToUtf8(d / "interlaced.ts")});
#else
    make(input("720x480", 12), {"-vf", "tinterlace=interleave_top,fieldorder=tff", "-flags", "+ilme+ildct", "-c:v", "mpeg2video",
                                "-b:v", "6M", "-c:a", "aac", pathToUtf8(d / "interlaced.ts")});
#endif
#ifdef _WIN32
    make(input("1280x720", 12), {"-vf", "format=yuv420p10le,setparams=color_primaries=bt2020:color_trc=arib-std-b67:colorspace=bt2020nc",
                                 "-c:v", "libvpx-vp9", "-profile:v", "2", "-b:v", "2M", "-c:a", "aac", pathToUtf8(src / "hdr.mp4")});
#else
    make(input("1280x720", 12), {"-vf", "format=p010le,setparams=color_primaries=bt2020:color_trc=arib-std-b67:colorspace=bt2020nc",
                                 "-c:v", "hevc_videotoolbox", "-profile:v", "main10", "-b:v", "4M", "-tag:v", "hvc1", "-c:a", "aac",
                                 pathToUtf8(src / "hdr.mp4")});
#endif
    ffmpeg({"-display_rotation", "90", "-i", pathToUtf8(src / "hdr.mp4"), "-c", "copy", pathToUtf8(d / "portrait_hdr.mp4")});
    // 先頭だけ残った動画。長さの情報は元のまま
    fs::copy(d / "multi.mkv", d / "truncated.mkv");
    fs::resize_file(d / "truncated.mkv", 20000);
}

struct Server {
    Database db{pathToUtf8(g_dir / "test.db")};
    SettingsRepository settings{db};
    FolderRepository folders{db};
    VideoRepository videos{db};
    HistoryRepository history{db};
    LibraryService::Now now = [] { return (int64_t)time(nullptr) + 100; };
    LibraryService lib{folders, videos, [](auto& p) { return runFfprobe("ffprobe", p); }, now};
    AuthMiddleware auth{settings};
    StreamSessionManager sessions;
    MediaAssetGenerator assets{videos, lib, g_dir / "cache", "ffmpeg"};
    ApiController api{folders, videos, history, lib, sessions, assets, now};
    HlsController hls{sessions};
    HttpServer http{auth, api, hls};
    std::unique_ptr<httplib::Client> client, anonymous;

    explicit Server(std::chrono::milliseconds idle = 60s, const std::string& ffmpegPath = "ffmpeg")
        : sessions({g_dir / "cache", ffmpegPath, 2, idle, 24h}) {
        if (folders.all().empty()) lib.addFolder(pathToUtf8(g_dir / "videos"));
        for (auto& f : folders.all()) lib.scan(f.id);
        int port = http.start("127.0.0.1", 0);
        for (auto* c : {&client, &anonymous}) {
            *c = std::make_unique<httplib::Client>("127.0.0.1", port);
            (*c)->set_read_timeout(30);
        }
        client->set_default_headers({{"Authorization", "Bearer " + auth.token()}});
    }
    ~Server() { sessions.shutdown(); }

    int64_t id(const std::string& name) {
        auto s = db.prepare("SELECT id FROM videos WHERE file_name = ?");
        s.bind(name);
        if (!s.step()) throw std::runtime_error("未登録: " + name);
        return s.i64(0);
    }
    httplib::Result create(const std::string& name, const json& body = json::object()) {
        return client->Post("/api/videos/" + std::to_string(id(name)) + "/sessions", body.dump(), "application/json");
    }
    // 配信 URL の先頭部分（/stream/{id}/）
    std::string open(const std::string& name, const json& body = json::object()) {
        auto r = create(name, body);
        if (r->status != 200) throw std::runtime_error(name + " " + r->body);
        auto u = json::parse(r->body)["stream_url"].get<std::string>();
        return u.substr(0, u.rfind('/') + 1);
    }
    std::string sid(const std::string& base) { return base.substr(8, 32); }
    bool close(const std::string& base) { return client->Delete("/api/sessions/" + sid(base))->status == 200; }
    std::string get(const std::string& path) {
        auto r = anonymous->Get(path);
        return r && r->status == 200 ? r->body : "";
    }
    int status(const std::string& path) {
        auto r = anonymous->Get(path);
        return r ? r->status : -1;
    }
    fs::path dir(const std::string& base) { return g_dir / "cache/sessions" / sid(base); }
    int starts(const std::string& base) { return sessions.find(sid(base))->hls->starts(); }
};

struct Marks {
    std::vector<double> flash, beep;
};
std::vector<double> values(const std::string& text, const std::string& key) {
    std::vector<double> r;
    for (size_t p = 0; (p = text.find(key, p)) != text.npos;) r.push_back(atof(text.c_str() + (p += key.size())));
    return r;
}
// 白フラッシュとビープ音の開始時刻
Marks marks(const std::string& mp4, const std::string& crop = "iw/2:ih:0:0") {
    auto f = g_dir / "check.mp4";
    write(f, mp4);
    auto fs = pathToUtf8(f);
    Marks m;
    m.flash = values(run({"ffmpeg", "-v", "error", "-copyts", "-i", fs, "-vf", "crop=" + crop + ",negate,blackdetect=d=0.2:pix_th=0.2,metadata=print:file=-", "-an", "-f", "null", "-"}), "lavfi.black_start=");
    m.beep = values(run({"ffmpeg", "-v", "error", "-copyts", "-i", fs, "-af", "silencedetect=n=-30dB:d=0.5,ametadata=print:file=-", "-vn", "-f", "null", "-"}), "lavfi.silence_end=");
    return m;
}
bool near(const std::vector<double>& v, double t, double tolerance = 0.06) {
    return std::any_of(v.begin(), v.end(), [&](double x) { return std::abs(x - t) <= tolerance; });
}
std::string probe(const std::string& mp4, const std::string& entries) {
    auto f = g_dir / "check.mp4";
    write(f, mp4);
    auto r = run({"ffprobe", "-v", "error", "-select_streams", "v", "-show_entries", "stream=" + entries, "-of", "csv=p=0", pathToUtf8(f)});
    std::erase(r, '\r');
    return r;
}
template <class F>
bool eventually(F f, std::chrono::milliseconds limit = 8s) {
    for (auto end = Clock::now() + limit; Clock::now() < end; std::this_thread::sleep_for(50ms))
        if (f()) return true;
    return false;
}

void testSeekKeepsTimeline() {
    Server s;
    auto a = s.open("multi.mkv");
    auto init = s.get(a + "init.mp4");
    auto m = marks(init + s.get(a + "seg_0.m4s") + s.get(a + "seg_1.m4s"));
    CHECK(near(m.flash, 5, 0.01) && near(m.beep, 5, 0.01) && near(m.flash, 10, 0.01) && near(m.beep, 10, 0.01));
    CHECK(s.starts(a) == 1);  // 続けて読むだけなら再起動しない

    auto b = s.open("multi.mkv", {{"start_sec", 19}});
    CHECK(s.get(b + "init.mp4") == init);  // 開始位置が違っても同じ
    auto late = s.get(b + "seg_3.m4s");
    m = marks(init + late);
    CHECK(near(m.flash, 20) && near(m.beep, 20));
    CHECK(s.starts(b) == 1);
    auto early = s.get(b + "seg_1.m4s");  // 戻るシーク
    CHECK(s.starts(b) == 2);
    m = marks(init + early + s.get(b + "seg_2.m4s") + late);  // 起動が違うセグメントをつなぐ
    CHECK(near(m.flash, 10) && near(m.beep, 10) && near(m.flash, 20) && near(m.beep, 20));

    auto list = s.get(a + "video.m3u8");
    CHECK(list.find("seg_6.m4s") != list.npos && list.find("seg_7.m4s") == list.npos && list.ends_with("#EXT-X-ENDLIST\n"));
    CHECK(!s.get(a + "seg_6.m4s").empty() && s.status(a + "seg_7.m4s") == 404);
}

void testLimitAndIdle() {
#ifdef _WIN32
    Server s(5s);
#else
    Server s(1500ms);
#endif
    auto a = s.open("long.mkv"), b = s.open("long.mkv");
    CHECK(a != b);
    auto r = s.create("long.mkv");
    CHECK(r->status == 503 && json::parse(r->body)["error"]["code"] == "TRANSCODE_LIMIT");
    CHECK(s.create("direct.mp4")->status == 200);  // 直接再生は上限に含めない
    auto init = s.get(a + "init.mp4");
    CHECK(s.close(b) && !s.close(b));
    auto c = s.open("long.mkv");
    // 無通信になると枠が空き、あとから続きを要求すれば再開できる
    CHECK(eventually([&] { return s.create("long.mkv")->status == 200; }));
#ifdef _WIN32
    std::this_thread::sleep_for(5500ms);
#else
    std::this_thread::sleep_for(2500ms);
#endif
    CHECK(!s.get(a + "seg_20.m4s").empty() && s.get(a + "init.mp4") == init);
    CHECK(!s.get(c + "seg_35.m4s").empty());  // 先読みが届かない位置なので、必ず変換が要る
    // 枠が埋まっている間は、止まっていたセッションも再開できない
    auto d = s.create("long.mkv");
    CHECK(d->status == 503);
}

void testThrottleAndCleanup() {
    Server s;
    auto a = s.open("long.mkv");
    auto has = [&](int n) { return fs::exists(s.dir(a) / ("seg_" + std::to_string(n) + ".m4s")); };
    CHECK(eventually([&] { return has(10); }, 20s));
    std::this_thread::sleep_for(2s);
    CHECK(!has(25));  // 先読みは途中で止まる
    for (int i = 0; i <= 24; ++i) CHECK(!s.get(a + "seg_" + std::to_string(i) + ".m4s").empty());
    CHECK(s.starts(a) == 1);  // 一時停止と再開だけで進む
    CHECK(eventually([&] { return !has(0) && !has(3); }) && has(10));
    CHECK(!s.get(a + "seg_0.m4s").empty());  // 削除済みでも作り直せる

    auto dir = s.dir(a);
    CHECK(s.close(a) && !fs::exists(dir));
    CHECK(s.status(a + "master.m3u8") == 404 && s.status(a + "seg_0.m4s") == 404);
#ifdef _WIN32
    auto ps = "Get-CimInstance Win32_Process -Filter \"Name='ffmpeg.exe'\" | Where-Object { $_.CommandLine -like '*" + s.sid(a) +
              "*' } | Select-Object -ExpandProperty ProcessId";
    CHECK(run({"powershell.exe", "-NoProfile", "-Command", ps}).empty());  // ffmpeg が残っていない
#else
    CHECK(run({"/bin/sh", "-c", "pgrep -f " + s.sid(a) + " || true"}).empty());  // ffmpeg が残っていない
#endif
}

void testOptions() {
    Server s;
    auto first = [&](const std::string& base) { return s.get(base + "init.mp4") + s.get(base + "seg_0.m4s"); };
    auto a = s.open("multi.mkv", {{"quality", "480p"}, {"audio", 2}});  // 2本目の音声は無音
    auto data = first(a);
    CHECK(probe(data, "width,height,pix_fmt") == "854,480,yuv420p\n");
    auto m = marks(data);
    CHECK(near(m.flash, 5) && m.beep.size() <= 1 && !near(m.beep, 5));
    s.close(a);

    auto b = s.open("multi.mkv", {{"burn_sub", 5}, {"quality", "1080p"}});  // 拡大はしない
    data = first(b);
    CHECK(probe(data, "width,height") == "1280,720\n");
    m = marks(data, "100:40:660:610");  // 字幕が出る位置（右半分のため、フラッシュの影響を受けない）
    CHECK(near(m.flash, 1) && near(m.flash, 5) && m.flash.size() == 2);
    s.close(b);

    for (json bad : {json{{"quality", "4k"}}, json{{"quality", 1}}, json{{"audio", 0}}, json{{"audio", "1"}}, json{{"audio", 4294967297}},
                     json{{"burn_sub", 3}}, json{{"start_sec", -1}}, json{{"start_sec", "0"}}, json::array()})
        CHECK(s.create("multi.mkv", bad)->status == 400);
    CHECK(s.create("multi.mkv", {{"start_sec", 1e300}, {"audio", nullptr}})->status == 200);
    CHECK(s.client->Post("/api/videos/999/sessions")->status == 404);
    CHECK(s.anonymous->Post("/api/videos/1/sessions")->status == 401);
}

void testFormats() {
    Server s;
    auto check = [&](const char* name, const json& o, const std::string& entries, const std::string& expected) {
        auto b = s.open(name, o);
        auto data = s.get(b + "init.mp4") + s.get(b + "seg_0.m4s");
        auto got = probe(data, entries);
        if (got != expected) std::cerr << name << ": " << got;
        CHECK(got == expected);
        CHECK(near(marks(data).flash, 5, 0.1) || std::string(name) == "portrait_hdr.mp4");
        s.close(b);
    };
    check("portrait_hdr.mp4", json::object(), "width,height,color_transfer", "720,1280,bt709\n");
    check("portrait_hdr.mp4", {{"quality", "480p"}}, "width,height,color_transfer", "480,854,bt709\n");
    check("interlaced.ts", json::object(), "width,height,field_order", "720,480,progressive\n");
    check("silent.mkv", json::object(), "width,height", "640,360\n");
    for (auto name : {"bframes.avi", "old.flv"}) {  // 先頭が欠けない
        auto b = s.open(name);
        auto m = marks(s.get(b + "init.mp4") + s.get(b + "seg_0.m4s"));
        CHECK(near(m.flash, 0, 0.1) && near(m.flash, 5, 0.1));
        s.close(b);
    }
    auto b = s.open("silent.mkv");
    CHECK(s.get(b + "master.m3u8").find("mp4a") == std::string::npos);
}

void testSubtitles() {
    Server s;
    auto a = s.open("multi.mkv");
    auto master = s.get(a + "master.m3u8");
    CHECK(master.find("NAME=\"ja\",LANGUAGE=\"ja\"") != master.npos && master.find("NAME=\"ja (4)\"") != master.npos);
    CHECK(master.find("sub_5") == master.npos);  // 画像字幕は選択肢に出さない
    CHECK(s.get(a + "sub_3.m3u8").find("sub_3.vtt") != std::string::npos);
    for (auto f : {"sub_3.vtt", "sub_4.vtt"}) {
        auto v = s.get(a + f);
        CHECK(v.starts_with("WEBVTT\nX-TIMESTAMP-MAP=MPEGTS:0,LOCAL:00:00:00.000\n"));
        CHECK(v.find("00:20.000 --> 00:22.000\nT=20") != v.npos && v.find("こんにちは") != v.npos);
    }
    CHECK(s.status(a + "sub_5.vtt") == 404 && s.status(a + "sub_1.m3u8") == 404);
}

void testDirect() {
    Server s;
    auto r = s.create("direct.mp4");
    auto j = json::parse(r->body);
    CHECK(j["mode"] == "direct");
    auto url = j["stream_url"].get<std::string>();
    std::ifstream f(g_dir / "videos/direct.mp4", std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    auto all = ss.str();
    CHECK(s.get(url) == all);
    auto part = s.anonymous->Get(url, httplib::Headers{{"Range", "bytes=100-199"}});
    CHECK(part->status == 206 && part->body == all.substr(100, 100) && part->get_header_value("Content-Type") == "video/mp4");
    CHECK(part->get_header_value("Content-Range") == "bytes 100-199/" + std::to_string(all.size()));
    CHECK(s.anonymous->Get(url, httplib::Headers{{"Range", "bytes=-50"}})->body == all.substr(all.size() - 50));
    CHECK(s.anonymous->Get(url, httplib::Headers{{"Range", "bytes=999999999-"}})->status == 416);
    CHECK(s.status(url.substr(0, url.rfind('/')) + "/master.m3u8") == 404);
    CHECK(json::parse(s.create("direct.mp4", {{"quality", "360p"}})->body).contains("error"));
    CHECK(json::parse(s.create("direct.mp4", {{"quality", "720p"}})->body)["mode"] == "direct");
    CHECK(json::parse(s.create("direct.mp4", {{"quality", "480p"}})->body)["mode"] == "hls");
    CHECK(json::parse(s.create("multi.mkv")->body)["mode"] == "hls");
}

void testStreamPaths() {
    Server s;
    auto a = s.open("multi.mkv");
    for (auto p : {"../../test.db", "..%2f..%2f..%2ftest.db", "ffmpeg.m3u8", "media.mp4", "seg_-1.m4s", "seg_1x.m4s", "seg_99999999999.m4s", ""})
        CHECK(s.status(a + p) == 404);
    CHECK(s.status("/stream/" + std::string(32, '0') + "/master.m3u8") == 404);
    CHECK(s.status("/stream/../api/home") != 200);
}

void testFailures() {
    {
        Server s;
        auto a = s.open("truncated.mkv");  // 登録後に中身が壊れた場合
        auto t = Clock::now();
        CHECK(s.status(a + "seg_2.m4s") == 404);
        CHECK(Clock::now() - t < 5s);
    }
    {
        Server s(60s, "/nonexistent/ffmpeg");
        auto r = s.create("long.mkv");
        CHECK(r->status == 500 && json::parse(r->body)["error"]["code"] == "TRANSCODE_FAILED");
        CHECK(s.create("long.mkv")->status == 500 && s.create("long.mkv")->status == 500);  // 枠を失わない
    }
    {
        Server s;
        auto a = s.open("long.mkv");
        std::thread t([&] { s.status(a + "seg_30.m4s"); });
        std::this_thread::sleep_for(100ms);
        auto b = Clock::now();
        s.sessions.shutdown();  // 待機中の要求があっても、すぐ終了できる
        t.join();
        CHECK(Clock::now() - b < 3s);
    }
}

int main() {
#ifdef _WIN32
    g_dir = fs::temp_directory_path() / ("hakocast_stream_" + randomHex(6));
    fs::create_directories(g_dir);
    g_dir = fs::canonical(g_dir);
#else
    char t[] = "/tmp/hakocast_stream_XXXXXX";
    g_dir = fs::canonical(mkdtemp(t));
#endif
    fs::create_directories(g_dir / "videos");
    try {
        makeSamples(g_dir / "videos");
        for (auto f : {testSeekKeepsTimeline, testLimitAndIdle, testThrottleAndCleanup, testOptions, testFormats, testSubtitles,
                       testDirect, testStreamPaths, testFailures}) {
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
    fs::remove_all(g_dir);
    std::cout << g_checks << "件中 " << g_failed << "件失敗\n";
    return g_failed ? 1 : 0;
}
