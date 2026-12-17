#include "infra/ffprobe_runner.hpp"

#include <cmath>
#include <cstdlib>
#include <json.hpp>
#include <set>
#include <utility>

#include "infra/process_spawner.hpp"

using nlohmann::json;

namespace {
// ffprobe は数値を文字列で返す項目があるため、文字列として受ける
std::string str(const json& j, const char* key) {
    auto it = j.find(key);
    return it != j.end() && it->is_string() ? it->get<std::string>() : "";
}
int num(const json& j, const char* key) {
    auto it = j.find(key);
    return it != j.end() && it->is_number_integer() ? it->get<int>() : 0;
}
// タグ名の大文字・小文字はコンテナによって異なる（TITLE / title）
std::string tag(const json& j, const std::string& key) {
    auto t = j.find("tags");
    if (t == j.end() || !t->is_object()) return "";
    for (auto& [k, v] : t->items()) {
        std::string lower = k;
        for (auto& c : lower) c = (char)std::tolower((unsigned char)c);
        if (lower == key && v.is_string()) return v.get<std::string>();
    }
    return "";
}
}  // namespace

std::optional<MediaInfo> parseFfprobeJson(const std::string& text) {
    auto j = json::parse(text, nullptr, false);
    if (!j.is_object() || !j.contains("streams") || !j["streams"].is_array() || !j.contains("format")) return std::nullopt;
    MediaInfo m;
    m.title = tag(j["format"], "title");
    m.container = str(j["format"], "format_name");
    m.durationSec = std::atof(str(j["format"], "duration").c_str());
    bool video = false;
    for (auto& s : j["streams"]) {
        auto type = str(s, "codec_type"), codec = str(s, "codec_name");
        int index = num(s, "index");
        if (type == "video") {
            bool cover = s.contains("disposition") && num(s["disposition"], "attached_pic") == 1;
            if (video || cover) continue;
            video = true;
            m.videoCodec = codec;
            m.pixFmt = str(s, "pix_fmt");
            m.width = num(s, "width");
            m.height = num(s, "height");
            // スマホの縦撮り動画は、横向きの映像 + 回転情報として記録されている
            if (auto side = s.find("side_data_list"); side != s.end() && side->is_array())
                for (auto& d : *side)
                    if (std::abs(num(d, "rotation")) % 180 == 90) std::swap(m.width, m.height);
            auto trc = str(s, "color_transfer"), field = str(s, "field_order");
            m.isHdr = trc == "smpte2084" || trc == "arib-std-b67";
            m.isInterlaced = !field.empty() && field != "progressive" && field != "unknown";
        } else if (type == "audio") {
            m.audio.push_back({index, tag(s, "language"), tag(s, "title"), codec, num(s, "channels")});
        } else if (type == "subtitle") {
            static const std::set<std::string> textCodecs{"subrip", "ass", "ssa", "mov_text", "webvtt", "text"};
            m.subtitles.push_back({index, tag(s, "language"), tag(s, "title"), codec, textCodecs.contains(codec)});
        }
    }
    if (!video || m.width <= 0 || m.height <= 0 || !std::isfinite(m.durationSec) || m.durationSec <= 0) return std::nullopt;
    return m;
}

std::optional<MediaInfo> runFfprobe(const std::string& ffprobePath, const std::string& file, const std::function<bool()>& cancel) {
    // 動画を装ったプレイリストから外部 URL へ接続させないよう、file だけを許可する
    auto out = runAndCapture({ffprobePath, "-v", "error", "-protocol_whitelist", "file", "-show_format", "-show_streams",
                              "-of", "json", file},
                             std::chrono::seconds(30), cancel);
    return out ? parseFfprobeJson(*out) : std::nullopt;
}
