// 外部フレームワークなしの自動テスト。失敗が1件でもあれば終了コード 1
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <json.hpp>
#include <thread>

#include "infra/crypto_token_generator.hpp"
#include "infra/ffprobe_runner.hpp"
#include "infra/path_guard.hpp"
#include "infra/process_spawner.hpp"
#include "infra/text_normalizer.hpp"
#include "infra/utf8_path.hpp"
#include "network/http_server.hpp"

namespace fs = std::filesystem;
using nlohmann::json;

int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                            \
    do {                                                                    \
        ++g_checks;                                                         \
        if (!(c)) {                                                         \
            ++g_failed;                                                     \
            std::cerr << "FAIL " << __func__ << ":" << __LINE__ << " " #c "\n"; \
        }                                                                   \
    } while (0)

struct Env {
    fs::path dir;
    int64_t offset = 100;  // 作ったばかりのファイルを「書き込み完了」とみなすための進み
    int probes = 0;
    LibraryService::Now now = [this] { return (int64_t)time(nullptr) + offset; };
    std::unique_ptr<Database> db;
    std::unique_ptr<SettingsRepository> settings;
    std::unique_ptr<FolderRepository> folders;
    std::unique_ptr<VideoRepository> videos;
    std::unique_ptr<HistoryRepository> history;
    std::unique_ptr<LibraryService> lib;

    Env() {
#ifdef _WIN32
        dir = fs::temp_directory_path() / ("hakocast_test_" + randomHex(6));
        fs::create_directories(dir);
        dir = fs::canonical(dir);
#else
        char t[] = "/tmp/hakocast_test_XXXXXX";
        dir = fs::canonical(mkdtemp(t));
#endif
        fs::create_directories(dir / "root");
        db = std::make_unique<Database>(pathToUtf8(dir / "test.db"));
        settings = std::make_unique<SettingsRepository>(*db);
        folders = std::make_unique<FolderRepository>(*db);
        videos = std::make_unique<VideoRepository>(*db);
        history = std::make_unique<HistoryRepository>(*db);
        lib = std::make_unique<LibraryService>(*folders, *videos, [this](const std::string& p) -> std::optional<MediaInfo> {
            ++probes;
            if (p.find("broken") != p.npos) return std::nullopt;
            MediaInfo m;
            m.durationSec = 1000;
            m.width = 1920;
            m.height = 1080;
            m.videoCodec = "h264";
            m.audio = {{1, "jpn", "", "aac", 2}};
            m.subtitles = {{2, "jpn", "", "subrip", true}};
            return m;
        }, now);
    }
    ~Env() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
    // 更新日時はサイズごとに固定し、意図しない一致を防ぐ
    void file(const std::string& rel, int size, int64_t mtime = 0) {
        auto p = dir / "root" / utf8ToPath(rel);
        fs::create_directories(p.parent_path());
        {
            std::ofstream(p, std::ios::binary) << std::string((size_t)size, 'x');
        }
        int64_t sec = mtime ? mtime : 1'600'000'000 + size;
#ifdef _WIN32
        HANDLE h = CreateFileW(p.wstring().c_str(), FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            uint64_t t100 = (static_cast<uint64_t>(sec) * 10000000ULL) + 116444736000000000ULL;
            FILETIME ft{static_cast<DWORD>(t100 & 0xFFFFFFFFULL), static_cast<DWORD>(t100 >> 32)};
            SetFileTime(h, nullptr, &ft, &ft);
            CloseHandle(h);
        }
#else
        timeval tv[2] = {{sec, 0}, {sec, 0}};
        utimes(p.c_str(), tv);
#endif
    }
    int64_t add() { return lib->addFolder(pathToUtf8(dir / "root")); }
    int count(const char* sql) {
        auto s = db->prepare(sql);
        s.step();
        return s.i32(0);
    }
};

void testDatabase() {
    Env e;
#ifndef _WIN32
    struct stat st;
    CHECK(stat((e.dir / "test.db").c_str(), &st) == 0 && (st.st_mode & 0777) == 0600);
#endif
    auto root = e.add();
    e.file("a.mkv", 10);
    e.lib->scan(root);
    e.history->save(1, 100, 1000, 1);
    CHECK(e.count("SELECT COUNT(*) FROM audio_tracks") == 1);
    e.lib->removeFolder(root);  // 外部キーの連鎖削除が有効か
    CHECK(e.count("SELECT COUNT(*) FROM videos") == 0);
    CHECK(e.count("SELECT COUNT(*) FROM audio_tracks") == 0);
    CHECK(e.count("SELECT COUNT(*) FROM watch_history") == 0);
    try {
        e.db->transaction([&] {
            e.settings->set("k", "v");
            throw std::runtime_error("x");
        });
    } catch (const std::runtime_error&) {
    }
    CHECK(!e.settings->get("k"));
    Database again(pathToUtf8(e.dir / "test.db"));  // 既存 DB を開き直せる
}

void testFolders() {
    Env e;
    fs::create_directories(e.dir / "root/sub");
    fs::create_directories(e.dir / "root2");
    auto fails = [&](const fs::path& p) {
        try {
            e.lib->addFolder(pathToUtf8(p));
            return false;
        } catch (const FolderError&) {
            return true;
        }
    };
    e.add();
    CHECK(fails(e.dir / "root"));
    CHECK(fails(e.dir / "root/sub"));
    CHECK(fails(e.dir));
    CHECK(fails(e.dir / "nothing"));
    CHECK(!fails(e.dir / "root2"));  // 名前が前方一致するだけの別フォルダ
    std::error_code ec;
    fs::create_directory_symlink(e.dir / "root2", e.dir / "link", ec);
    if (!ec) CHECK(fails(e.dir / "link"));
}

void testScanBasics() {
    Env e;
    e.file("アニメ/1期/ep01.mkv", 10);
    e.file("アニメ/1期/ep02.MKV", 11);
    e.file("movie.mp4", 12);
    e.file("memo.txt", 13);
    e.file("._movie.mp4", 14);
    e.file("broken.mkv", 15);
    std::error_code ec;
    fs::create_symlink(e.dir / "root/movie.mp4", e.dir / "root/link.mp4", ec);
    auto root = e.add();
    auto r = e.lib->scan(root);
    CHECK(r.online && r.added == 3 && r.failed == 1);
    int probes = e.probes;
    r = e.lib->scan(root);
    CHECK(r.added == 0 && r.updated == 0 && r.missing == 0);
    CHECK(e.probes == probes);  // 変化のないファイルも壊れたファイルも再解析しない

    e.history->save(1, 100, 1000, 1);
    auto d = e.videos->detail(1);
    e.file(d->relativePath, 99);  // 中身が変わったら再解析し、履歴は残す
    r = e.lib->scan(root);
    CHECK(r.updated == 1 && e.videos->detail(1)->summary.positionSec == 100);
    CHECK(e.videos->detail(1)->audio.size() == 1);
}

void testWritingFileIsPending() {
    Env e;
    e.offset = 0;
    e.file("copying.mkv", 10);  // 更新日時が古くても、直前に変更されていれば見送る
    auto root = e.add();
    auto r = e.lib->scan(root);
    CHECK(r.added == 0 && r.pending == 1 && e.probes == 0);
    e.offset = 10;
    CHECK(e.lib->scan(root).added == 1);
}

void testOfflineKeepsEverything() {
    Env e;
    e.file("a.mkv", 10);
    auto root = e.add();
    e.lib->scan(root);
    e.history->save(1, 500, 1000, 1);
    fs::rename(e.dir / "root", e.dir / "unplugged");
    e.offset += 100LL * 86400;  // 100日間つながなくても消えない
    auto r = e.lib->scan(root);
    CHECK(!r.online && r.missing == 0 && r.purged == 0);
    CHECK(e.lib->checkFile(*e.videos->detail(1)) == FileStatus::offline);
    fs::rename(e.dir / "unplugged", e.dir / "root");
    e.lib->scan(root);
    CHECK(e.videos->continueWatching(10).size() == 1);
    CHECK(e.lib->checkFile(*e.videos->detail(1)) == FileStatus::ok);
}

void testMissingRestoreAndPurge() {
    Env e;
    e.file("a.mkv", 10);
    e.file("b.mkv", 11);
    auto root = e.add();
    e.lib->scan(root);
    e.history->save(1, 500, 1000, 1);
    fs::remove(e.dir / "root/a.mkv");
    CHECK(e.lib->checkFile(*e.videos->detail(1)) == FileStatus::missing);
    CHECK(e.videos->browse(root, "").size() == 1);
    CHECK(e.videos->continueWatching(10).empty());
    e.file("a.mkv", 10);
    auto r = e.lib->scan(root);
    CHECK(r.restored == 1 && r.added == 0 && e.videos->detail(1)->summary.positionSec == 500);

    fs::remove(e.dir / "root/a.mkv");
    CHECK(e.lib->scan(root).missing == 1);
    e.offset += 29LL * 86400;
    CHECK(e.lib->scan(root).purged == 0);
    e.offset += 2LL * 86400;
    CHECK(e.lib->scan(root).purged == 1);
    CHECK(!e.videos->detail(1) && e.videos->detail(2));
}

void testMoveKeepsHistory() {
    Env e;
    e.file("old.mkv", 10);
    auto root = e.add();
    e.lib->scan(root);
    e.history->save(1, 500, 1000, 1);
    fs::create_directories(e.dir / "root/sub");
    fs::rename(e.dir / "root/old.mkv", e.dir / "root/sub/new.mkv");
    auto r = e.lib->scan(root);
    CHECK(r.moved == 1 && r.added == 0 && r.missing == 0);
    auto d = e.videos->detail(1);
    CHECK(d->relativePath == "sub/new.mkv" && d->summary.title == "new" && d->summary.positionSec == 500);
    CHECK(e.videos->search("new").size() == 1 && e.videos->search("old").empty());

    // 別の登録フォルダへの移動。移動先を先にスキャンしても引き継ぐ
    fs::create_directories(e.dir / "root2");
    auto root2 = e.lib->addFolder(pathToUtf8(e.dir / "root2"));
    fs::rename(e.dir / "root/sub/new.mkv", e.dir / "root2/new.mkv");
    CHECK(e.lib->scan(root2).moved == 1);
    CHECK(e.videos->detail(1)->summary.rootId == root2);
    CHECK(e.lib->scan(root).missing == 0);

    // 元のファイルが残っていれば、移動ではなくコピー
    e.file("copy.mkv", 10);
    r = e.lib->scan(root);
    CHECK(r.moved == 0 && r.added == 1 && e.videos->detail(1)->summary.rootId == root2);
}

void testAmbiguousMoveIsNotGuessed() {
    Env e;
    e.file("a.mkv", 10);
    auto root = e.add();
    e.lib->scan(root);
    fs::remove(e.dir / "root/a.mkv");
    e.file("b.mkv", 10);  // サイズも更新日時も同じ候補が2つ
    e.file("c.mkv", 10);
    auto r = e.lib->scan(root);
    CHECK(r.moved == 0 && r.added == 2 && r.missing == 1);
}

void testUnreadableSubfolder() {
#ifdef _WIN32
    return;  // Windows には POSIX chmod 000 相当がないためスキップ
#else
    Env e;
    e.file("sub/a.mkv", 10);
    auto root = e.add();
    e.lib->scan(root);
    chmod((e.dir / "root/sub").c_str(), 0);
    auto r = e.lib->scan(root);
    CHECK(r.missing == 0);
    CHECK(e.lib->checkFile(*e.videos->detail(1)) == FileStatus::offline);
    chmod((e.dir / "root/sub").c_str(), 0755);
    CHECK(e.videos->browse(root, "sub").size() == 1);
#endif
}

void testBrowseAndSearch() {
    Env e;
    e.file("アニメ/1期/ep01.mkv", 10);
    e.file("アニメ/2期/ep01.mkv", 11);
    e.file("アニメ/OVA.mkv", 12);
    e.file("アニメ2/x.mkv", 13);
    e.file("100%_a.mkv", 14);
    e.file("パンダ.mkv", 15);  // 濁点が分解された「パンダ」
    auto root = e.add();
    e.lib->scan(root);
    // 並び順はバイト順
    CHECK((e.videos->subdirectories(root, "") == std::vector<std::string>{"アニメ", "アニメ2"}));
    CHECK((e.videos->subdirectories(root, "アニメ") == std::vector<std::string>{"1期", "2期"}));
    CHECK(e.videos->browse(root, "アニメ").size() == 1);
    CHECK(e.videos->searchUnder(root, "アニメ", "EP01").size() == 2);
    CHECK(e.videos->searchUnder(root, "アニメ", "x").empty());  // 「アニメ2」を含めない
    CHECK(e.videos->search("パンダ").size() == 1);  // 合成済みの「パンダ」
    CHECK(e.videos->search("%").size() == 1);
    CHECK(e.videos->search("' OR 1=1 --").empty());
}

void testCompletion() {
    Env e;
    e.file("a.mkv", 10);
    e.lib->scan(e.add());
    auto inList = [&] { return e.videos->continueWatching(10).size() == 1; };
    auto done = [&](double pos, double dur) { return e.history->save(1, pos, dur, 1); };
    CHECK(!done(0, 50));  // 短い動画を再生した直後
    CHECK(done(46, 50));
    CHECK(!done(6480, 7200));  // 2時間の映画の残り12分
    CHECK(done(7030, 7200));
    CHECK(!done(10, 7200));  // 見直すと未完了に戻る
    CHECK(inList());
    CHECK(!done(4, 7200) && !inList());  // 少し開いただけの動画は、続きから再生に出さない
    CHECK(done(7030, 7200));
    CHECK(done(4, 7200) && !inList());  // 見終わった動画を少し開いただけなら、視聴済みのまま
}

void testInfra() {
#ifdef _WIN32
    auto base = fs::temp_directory_path() / "hakocast_guard_test";
    CHECK(isInside(base, base / "sub") && isInside(base, base));
    CHECK(!isInside(base / "su", base / "sub") && !isInside(base / "sub", base / "sub/../bin"));
    CHECK(normalizeForSearch("ABCガ") == "abcガ");
    CHECK(runAndCapture({"cmd.exe", "/c", "echo", "hello"}, std::chrono::seconds(5))->find("hello") != std::string::npos);
    CHECK(!runAndCapture({"cmd.exe", "/c", "exit", "1"}, std::chrono::seconds(5)));
    CHECK(!runAndCapture({"C:\\nonexistent_hakocast_bin.exe"}, std::chrono::seconds(5)));
    auto t = std::chrono::steady_clock::now();
    CHECK(!runAndCapture({"ping", "-n", "10", "127.0.0.1"}, std::chrono::milliseconds(200)));
    CHECK(std::chrono::steady_clock::now() - t < std::chrono::seconds(2));
#else
    CHECK(isInside("/usr", "/usr/lib") && isInside("/usr", "/usr"));
    CHECK(!isInside("/usr/li", "/usr/lib") && !isInside("/usr/lib", "/usr/lib/../bin"));
    CHECK(normalizeForSearch("ABCガ") == "abcガ");
    CHECK(runAndCapture({"/bin/echo", "$(id); `id`"}, std::chrono::seconds(5)) == "$(id); `id`\n");
    CHECK(!runAndCapture({"/usr/bin/false"}, std::chrono::seconds(5)));
    CHECK(!runAndCapture({"/nonexistent"}, std::chrono::seconds(5)));
    auto t = std::chrono::steady_clock::now();
    CHECK(!runAndCapture({"/bin/sleep", "10"}, std::chrono::milliseconds(200)));
    CHECK(std::chrono::steady_clock::now() - t < std::chrono::seconds(2));
#endif

    CHECK(!parseFfprobeJson("") && !parseFfprobeJson("[]") && !parseFfprobeJson("{}"));
    auto m = parseFfprobeJson(R"({"streams":[
        {"index":0,"codec_type":"video","codec_name":"mjpeg","width":10,"height":10,"disposition":{"attached_pic":1}},
        {"index":1,"codec_type":"video","codec_name":"hevc","pix_fmt":"yuv420p10le","width":3840,"height":2160,
         "color_transfer":"smpte2084","field_order":"progressive"},
        {"index":2,"codec_type":"audio","codec_name":"dts","channels":6,"tags":{"LANGUAGE":"jpn"}},
        {"index":3,"codec_type":"subtitle","codec_name":"ass"},
        {"index":4,"codec_type":"subtitle","codec_name":"hdmv_pgs_subtitle"}],
        "format":{"format_name":"matroska,webm","duration":"12.5","tags":{"TITLE":"題名"}}})");
    CHECK(m && m->videoCodec == "hevc" && m->isHdr && !m->isInterlaced && m->title == "題名" && m->durationSec == 12.5);
    CHECK(m && m->audio.size() == 1 && m->audio[0].language == "jpn" && m->audio[0].streamIndex == 2);
    CHECK(m && m->subtitles.size() == 2 && m->subtitles[0].isText && !m->subtitles[1].isText);
}

void testHttpApi() {
    Env e;
    e.file("dir/a b.mkv", 10);
    auto root = e.add();
    e.lib->scan(root);
    AuthMiddleware auth(*e.settings);
    StreamConfig config;
    config.cacheDir = e.dir / "cache";
    StreamSessionManager sessions(config);
    MediaAssetGenerator assets(*e.videos, *e.lib, e.dir / "cache", "ffmpeg");
    ApiController api(*e.folders, *e.videos, *e.history, *e.lib, sessions, assets, e.now);
    HlsController hls(sessions);
    HttpServer server(auth, api, hls);
    int port = server.start("127.0.0.1", 0);
    CHECK(port > 0);
    httplib::Client c("127.0.0.1", port);

    CHECK(c.Get("/api/home")->status == 401);
    CHECK(c.Get("/unknown")->status == 401);
    auto denied = c.Get("/api/home");  // 認証できなくても、アプリが版の違いを判断できる
    CHECK(denied->get_header_value("X-HakoCast-Api") == "2" && denied->get_header_value("X-HakoCast-Min-App") == "1");
    CHECK(c.Get("/api/home?token=" + auth.token())->status == 401);  // URL のトークンは受け付けない
    c.set_default_headers({{"Authorization", "Bearer " + auth.token()}});
    CHECK(c.Get("/unknown")->status == 404);

    auto get = [&](const std::string& p) { return json::parse(c.Get(p)->body); };
    auto home = get("/api/home");
    CHECK(home["recently_added"].size() == 1 && home["continue_watching"].empty() && home["folders"][0]["online"] == true);
    CHECK(!home["folders"][0].contains("path"));  // Mac 内の絶対パスは渡さない
    auto b = get("/api/browse?root_id=1");
    CHECK(b["directories"] == json::array({"dir"}) && b["videos"].empty());
    CHECK(get("/api/browse?root_id=1&dir=dir")["videos"][0]["title"] == "a b");
    CHECK(get("/api/browse?root_id=1&q=A%20B")["videos"].size() == 1);
    CHECK(get("/api/search?q=a")["videos"].size() == 1);
    CHECK(c.Get("/api/search")->status == 400);
    CHECK(c.Get("/api/browse?root_id=x")->status == 400);
    CHECK(c.Get("/api/browse?root_id=99")->status == 404);
    CHECK(get("/api/videos/1")["subtitle_tracks"][0]["is_text"] == true);
    CHECK(c.Get("/api/videos/99")->status == 404);
    CHECK(c.Get("/api/videos/99999999999999999999999")->status == 404);

    auto post = [&](const std::string& body) { return c.Post("/api/videos/1/progress", body, "application/json"); };
    CHECK(json::parse(post(R"({"position_sec":120.5})")->body)["is_completed"] == false);
    CHECK(get("/api/home")["continue_watching"][0]["position_sec"] == 120.5);
    for (auto bad : {"", "{", "[]", "{}", R"({"position_sec":"1"})", R"({"position_sec":-1})", R"({"position_sec":1e999})"})
        CHECK(post(bad)->status == 400);
    CHECK(get("/api/home")["continue_watching"][0]["position_sec"] == 120.5);

    fs::rename(e.dir / "root/dir/a b.mkv", e.dir / "away.mkv");
    CHECK(c.Get("/api/videos/1")->status == 410);
    CHECK(get("/api/home")["recently_added"].empty());
    fs::rename(e.dir / "root", e.dir / "unplugged");
    CHECK(c.Get("/api/videos/1")->status == 503);
    CHECK(get("/api/home")["folders"][0]["online"] == false);

    auto old = auth.token();
    auth.rotate();
    CHECK(c.Get("/api/home")->status == 401);
    CHECK(AuthMiddleware(*e.settings).token() == auth.token() && auth.token() != old);
}

void testPairing() {
    Env e;
    AuthMiddleware auth(*e.settings);
    using P = AuthMiddleware::Pairing;
    CHECK(auth.pairing() == P::closed && !auth.redeem(""));

    // 番号は6桁の数字で、開き直すと変わる
    auto code = auth.openPairing();
    CHECK(code.size() == 6 && std::all_of(code.begin(), code.end(), [](char c) { return c >= '0' && c <= '9'; }));
    CHECK(auth.pairing() == P::waiting);
    auto wrong = std::string(code == "000000" ? "000001" : "000000");
    CHECK(!auth.redeem(wrong) && !auth.redeem(code + "0") && !auth.redeem(code.substr(0, 5)) && auth.pairing() == P::waiting);
    CHECK(auth.redeem(code) == auth.token() && auth.pairing() == P::paired);
    CHECK(!auth.redeem(code));  // 1回だけ

    // 5回間違えると、正しい番号でも使えない
    code = auth.openPairing();
    wrong = code == "000000" ? "000001" : "000000";
    for (int i = 0; i < AuthMiddleware::kPairingAttempts; ++i) CHECK(!auth.redeem(wrong));
    CHECK(auth.pairing() == P::locked && !auth.redeem(code));

    // 期限切れと、画面を閉じたとき
    code = auth.openPairing(std::chrono::milliseconds(50));
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    CHECK(auth.pairing() == P::expired && !auth.redeem(code));
    code = auth.openPairing();
    auth.closePairing();
    CHECK(auth.pairing() == P::closed && !auth.redeem(code));

    // HTTP：トークンなしで呼べる
    StreamConfig config;
    config.cacheDir = e.dir / "cache";
    StreamSessionManager sessions(config);
    MediaAssetGenerator assets(*e.videos, *e.lib, e.dir / "cache", "ffmpeg");
    ApiController api(*e.folders, *e.videos, *e.history, *e.lib, sessions, assets, e.now);
    HlsController hls(sessions);
    HttpServer server(auth, api, hls);
    int port = server.start("127.0.0.1", 0);
    httplib::Client c("127.0.0.1", port);
    auto pair = [&](const std::string& body) { return c.Post("/api/pair", body, "application/json"); };
    auto errorCode = [](const httplib::Result& r) { return json::parse(r->body)["error"]["code"]; };
    auto r = pair(R"({"code":"123456"})");
    CHECK(r->status == 403 && errorCode(r) == "PAIRING_CLOSED");
    code = auth.openPairing();
    wrong = code == "000000" ? "000001" : "000000";
    for (auto bad : {std::string(""), std::string("{"), std::string(R"({"code":123456})"), R"({"code":")" + wrong + R"("})"}) {
        r = pair(bad);
        CHECK(r->status == 403 && errorCode(r) == "PAIRING_FAILED");
    }
    r = pair(R"({"code":")" + code + R"("})");
    CHECK(r->status == 200);
    auto j = json::parse(r->body);
    CHECK(j["token"] == auth.token() && j["server_id"] == auth.serverId());
    r = pair(R"({"code":")" + code + R"("})");
    CHECK(r->status == 403 && errorCode(r) == "PAIRING_CLOSED");
    CHECK(c.Get("/api/pair")->status == 401);  // POST 以外は通常どおり認証が必要
}

int main() {
    for (auto t : {testDatabase, testFolders, testScanBasics, testWritingFileIsPending, testOfflineKeepsEverything,
                   testMissingRestoreAndPurge, testMoveKeepsHistory, testAmbiguousMoveIsNotGuessed,
                   testUnreadableSubfolder, testBrowseAndSearch, testCompletion, testInfra, testHttpApi, testPairing}) {
        try {
            t();
        } catch (const std::exception& x) {
            ++g_failed;
            std::cerr << "例外 " << x.what() << "\n";
        }
    }
    std::cout << g_checks << "件中 " << g_failed << "件失敗\n";
    return g_failed ? 1 : 0;
}
