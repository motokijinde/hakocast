#include "network/hls_controller.hpp"

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#include <fstream>
#include <mutex>

#include "infra/utf8_path.hpp"
#endif

#include <cmath>
#include <set>
#include <sstream>

namespace {
const char* kPlaylistType = "application/vnd.apple.mpegurl";

std::string languageTag(const std::string& iso639) {
    static const std::map<std::string, std::string> m{{"jpn", "ja"}, {"eng", "en"}, {"chi", "zh"}, {"zho", "zh"},
                                                      {"kor", "ko"}, {"fre", "fr"}, {"fra", "fr"}, {"ger", "de"},
                                                      {"deu", "de"}, {"spa", "es"}, {"ita", "it"}, {"por", "pt"}, {"rus", "ru"}};
    auto it = m.find(iso639);
    if (it != m.end()) return it->second;
    bool valid = iso639.size() >= 2 && iso639.size() <= 3 && std::all_of(iso639.begin(), iso639.end(), [](char c) { return c >= 'a' && c <= 'z'; });
    return valid ? iso639 : "und";
}
// プレイリストの引用符付き文字列に入れられない文字を除く
std::string attribute(std::string s) {
    for (auto& c : s)
        if (c == '"') c = '\'';
        else if ((unsigned char)c < 0x20) c = ' ';
    return s;
}

// ファイルを開いたまま少しずつ送る。mmap は外付けドライブを抜かれるとプロセスごと落ちるため使わない
void sendFile(const std::string& path, httplib::Response& res) {
#ifndef _WIN32
    int raw = open(path.c_str(), O_RDONLY | O_CLOEXEC);
    struct stat st;
    if (raw < 0 || fstat(raw, &st) != 0 || st.st_size <= 0) {
        if (raw >= 0) close(raw);
        res.status = 404;
        return;
    }
    std::shared_ptr<int> fd(new int(raw), [](int* p) {
        close(*p);
        delete p;
    });
    res.set_content_provider((size_t)st.st_size, "video/mp4", [fd](size_t offset, size_t length, httplib::DataSink& sink) {
        char buf[65536];
        ssize_t n = pread(*fd, buf, std::min(length, sizeof buf), (off_t)offset);
        return n > 0 && sink.write(buf, (size_t)n);
    });
#else
    struct FileState {
        std::ifstream stream;
        std::mutex m;
    };
    auto state = std::make_shared<FileState>();
    auto fsPath = utf8ToPath(path);
    std::error_code ec;
    auto size = std::filesystem::file_size(fsPath, ec);
    state->stream.open(fsPath, std::ios::binary);
    if (ec || size == 0 || !state->stream.is_open()) {
        res.status = 404;
        return;
    }
    res.set_content_provider((size_t)size, "video/mp4", [state](size_t offset, size_t length, httplib::DataSink& sink) {
        std::lock_guard l(state->m);
        char buf[65536];
        state->stream.clear();
        state->stream.seekg((std::streamoff)offset, std::ios::beg);
        state->stream.read(buf, (std::streamsize)std::min(length, sizeof buf));
        auto n = state->stream.gcount();
        return n > 0 && sink.write(buf, (size_t)n);
    });
#endif
}

void reply(httplib::Response& res, SegmentResult r) {
    if (r.status == SegmentStatus::ok) return res.set_content(std::move(r.data), "video/mp4");
    res.status = r.status == SegmentStatus::busy ? 503 : 404;
}
}  // namespace

std::string masterPlaylist(const StreamSession& s) {
    auto& p = s.hls->plan();
    std::ostringstream o;
    o << "#EXTM3U\n#EXT-X-VERSION:7\n";
    bool subs = false;
    std::set<std::string> names;
    for (auto& t : s.video.subtitles) {
        if (!t.isText) continue;
        subs = true;
        auto lang = languageTag(t.language);
        auto name = attribute(!t.title.empty() ? t.title : lang != "und" ? lang : "字幕");
        if (!names.insert(name).second) names.insert(name += " (" + std::to_string(t.streamIndex) + ")");  // NAME は重複不可
        o << "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"sub\",NAME=\"" << name << "\",LANGUAGE=\"" << lang
          << "\",DEFAULT=NO,AUTOSELECT=YES,URI=\"sub_" << t.streamIndex << ".m3u8\"\n";
    }
    bool large = p.output.width * p.output.height > 1920 * 1088;
    o << "#EXT-X-STREAM-INF:BANDWIDTH=" << (p.videoBitrate() + 192'000) * 3 / 2 << ",CODECS=\"avc1." << (large ? "640033" : "64002a")
      << (p.audioStream ? ",mp4a.40.2" : "") << "\",RESOLUTION=" << p.output.width << "x" << p.output.height
      << (subs ? ",SUBTITLES=\"sub\"" : "") << "\nvideo.m3u8\n";
    return o.str();
}

void HlsController::registerRoutes(httplib::Server& server) {
    server.Get(R"(/stream/([0-9a-f]{32})/([a-z0-9_]+\.(?:m3u8|mp4|m4s|vtt)))", [this](const httplib::Request& req, httplib::Response& res) {
        res.set_header("Cache-Control", "no-store");
        auto s = sessions_.find(req.matches[1]);
        std::string file = req.matches[2];
        res.status = 404;
        if (!s) return;
        if (!s->hls) {
            if (file == "media.mp4") {
                res.status = -1;  // Range の有無に応じて httplib が 200 / 206 を決める
                sendFile(s->path, res);
            }
            return;
        }
        int n = -1, used = 0;
        auto match = [&](const char* format) { return sscanf(file.c_str(), format, &n, &used) == 1 && used == (int)file.size(); };
        auto isTextSubtitle = [&] {
            return std::any_of(s->video.subtitles.begin(), s->video.subtitles.end(), [&](auto& t) { return t.isText && t.streamIndex == n; });
        };
        auto ok = [&](std::string body, const char* type) {
            res.status = 200;
            res.set_content(std::move(body), type);
        };
        if (file == "master.m3u8") ok(masterPlaylist(*s), kPlaylistType);
        else if (file == "video.m3u8") ok(s->hls->playlist(), kPlaylistType);
        else if (file == "init.mp4") {
            res.status = 200;
            reply(res, s->hls->init());
        } else if (match("seg_%9d.m4s%n")) {
            res.status = 200;
            reply(res, s->hls->segment(n));
        } else if (match("sub_%9d.m3u8%n") && isTextSubtitle()) {
            auto d = std::to_string((int)std::ceil(s->video.summary.durationSec));
            ok("#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-TARGETDURATION:" + d + "\n#EXT-X-PLAYLIST-TYPE:VOD\n#EXTINF:" + d + ",\nsub_" +
                   std::to_string(n) + ".vtt\n#EXT-X-ENDLIST\n", kPlaylistType);
        } else if (match("sub_%9d.vtt%n") && isTextSubtitle()) {
            if (auto body = sessions_.subtitles().get(s->video, n, [&] { return s->closed.load(); })) ok(std::move(*body), "text/vtt");
        }
    });
}
