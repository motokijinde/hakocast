#include "infra/ffmpeg_command_builder.hpp"

#include <algorithm>
#include <cmath>

std::optional<Quality> parseQuality(const std::string& s) {
    if (s == "original") return Quality::original;
    if (s == "1080p") return Quality::p1080;
    if (s == "720p") return Quality::p720;
    if (s == "480p") return Quality::p480;
    return std::nullopt;
}

VideoSize outputSize(int w, int h, Quality q) {
    VideoSize box{4096, 2304};  // H.264 ハードウェアエンコーダの上限
    if (q == Quality::p1080) box = {1920, 1080};
    if (q == Quality::p720) box = {1280, 720};
    if (q == Quality::p480) box = {854, 480};
    if (h > w) std::swap(box.width, box.height);
    double k = std::min({1.0, (double)box.width / w, (double)box.height / h});
    auto even = [](double v) { return std::max(2, (int)std::lround(v / 2) * 2); };
    return {even(w * k), even(h * k)};
}

int TranscodePlan::videoBitrate() const {
    int px = output.width * output.height;
    if (px > 1920 * 1088) return 20'000'000;
    if (px > 1280 * 720) return 8'000'000;
    if (px > 854 * 480) return 4'000'000;
    return 2'000'000;
}
int TranscodePlan::segmentCount() const { return std::max(1, (int)std::ceil((durationSec - 0.5) / kSegmentSec)); }

std::vector<std::string> buildTranscodeCommand(const TranscodePlan& p, const std::string& dir, int start,
                                               [[maybe_unused]] bool hardware) {
    const auto t = std::to_string(start * kSegmentSec);
    const auto w = std::to_string(p.output.width), h = std::to_string(p.output.height);
    std::vector<std::string> a{p.ffmpeg, "-v", "error", "-nostdin"};
    auto add = [&](std::initializer_list<std::string> l) { a.insert(a.end(), l); };

#ifdef _WIN32
    if (hardware) add({"-hwaccel", "d3d11va"});  // GPU が対応していない形式は、ffmpeg が自動で CPU に切り替える
    add({"-protocol_whitelist", "file"});
#else
    if (p.isHdr) add({"-init_hw_device", "videotoolbox=vt", "-filter_hw_device", "vt"});
    add({"-hwaccel", "videotoolbox", "-protocol_whitelist", "file"});
#endif
    if (start > 0) add({"-ss", t});  // AVI や FLV では、0 秒を指定すると先頭の数秒が欠けることがある
    add({"-i", p.input, "-output_ts_offset", t});

    std::string f;
    auto chain = [&](const std::string& s) { f += (f.empty() ? "" : ",") + s; };
    if (p.isInterlaced) chain("bwdif=mode=send_frame");
    if (p.isHdr) {
#ifdef _WIN32
        if (p.output != p.source) chain("scale=" + w + ":" + h);
        chain("zscale=t=linear:npl=100,format=gbrpf32le,zscale=p=bt709,tonemap=tonemap=hable:desat=0,"
              "zscale=t=bt709:m=bt709:r=tv,format=yuv420p");
#else
        // 回転情報は CPU 側のフレームに適用されるため、その後で GPU へ送る（縦撮り HDR 対応）
        chain("format=p010le,hwupload,scale_vt=w=" + w + ":h=" + h +
              ":color_matrix=bt709:color_primaries=bt709:color_transfer=bt709");
        if (p.burnSubtitle) chain("hwdownload,format=p010le");
#endif
    } else if (p.output != p.source) {
        chain("scale=" + w + ":" + h);
    }
    if (p.burnSubtitle) {
        // 字幕の画面サイズは映像と異なることがあるため、幅を合わせて縦中央に重ねる
        add({"-filter_complex", "[0:V:0]" + (f.empty() ? "null" : f) + "[v];[0:" + std::to_string(*p.burnSubtitle) +
                                    "]scale=" + w + ":-2[s];[v][s]overlay=0:(H-h)/2:eof_action=pass[out]",
             "-map", "[out]"});
    } else {
        add({"-map", "0:V:0"});  // 大文字の V はカバー画像を除いた映像
        if (!f.empty()) add({"-vf", f});
    }
    if (p.audioStream) add({"-map", "0:" + std::to_string(*p.audioStream), "-c:a", "aac", "-ac", "2", "-b:a", "192k",
                             // AAC の先頭に付く準備用データ（時刻が負）を除く。残すと、先頭から変換したときだけ全体が約 0.02 秒遅れる
                             "-bsf:a", "noise=drop=lt(pts\\,0)"});

#ifdef _WIN32
    add({"-c:v", "h264_mf", "-b:v", std::to_string(p.videoBitrate())});
    if (hardware) add({"-hw_encoding", "1", "-pix_fmt", "nv12"});  // GPU のエンコーダは nv12 しか受け付けないことが多い
    else add({"-pix_fmt", "yuv420p"});
#else
    add({"-c:v", "h264_videotoolbox", "-profile:v", "high", "-b:v", std::to_string(p.videoBitrate())});
    if (!p.isHdr || p.burnSubtitle) add({"-pix_fmt", "yuv420p"});
#endif
    const auto seg = std::to_string(kSegmentSec);
    add({"-force_key_frames", "expr:gte(t,n_forced*" + seg + ")", "-sn", "-dn", "-map_metadata", "-1", "-map_chapters", "-1",
         "-f", "hls", "-hls_time", seg, "-hls_playlist_type", "vod", "-start_number", std::to_string(start),
         "-hls_segment_type", "fmp4",
         "-hls_segment_options", "movflags=+frag_discont",  // 開始位置が違っても init.mp4 を同一にする
         "-hls_flags", "temp_file",                         // 書き込み途中のセグメントを見せない
         "-hls_fmp4_init_filename", "init.mp4", "-hls_segment_filename", dir + "/seg_%d.m4s", dir + "/ffmpeg.m3u8"});
    return a;
}

namespace {
// 横長ピクセルの動画（1440x1080 の録画など）も正しい縦横比になるよう、表示上の比率 dar で枠に収める
std::string fitBox(int w, int h) {
    auto W = std::to_string(w), H = std::to_string(h);
    return "scale=w='2*round(min(" + W + "," + H + "*dar)/2)':h='2*round(min(" + H + "," + W + "/dar)/2)',setsar=1";
}
std::vector<std::string> stillCommand(const std::string& ffmpeg, const VideoDetail& v, std::vector<std::string> inputOptions,
                                      const std::string& input, const std::string& filter, const std::string& output) {
    std::vector<std::string> a{ffmpeg, "-v", "error", "-nostdin", "-y", "-threads", "2"};
    auto add = [&](const std::vector<std::string>& l) { a.insert(a.end(), l.begin(), l.end()); };
    std::string pre;
    if (v.summary.isHdr) {
#ifdef _WIN32
        pre = "zscale=t=linear:npl=100,format=gbrpf32le,zscale=p=bt709,tonemap=tonemap=hable:desat=0,"
              "zscale=t=bt709:m=bt709:r=tv,";
#else
        add({"-init_hw_device", "videotoolbox=vt", "-filter_hw_device", "vt"});
        auto s = outputSize(v.summary.width, v.summary.height, Quality::p480);
        pre = "format=p010le,hwupload,scale_vt=w=" + std::to_string(s.width) + ":h=" + std::to_string(s.height) +
              ":color_matrix=bt709:color_primaries=bt709:color_transfer=bt709,hwdownload,format=p010le,";
#endif
    }
    add({"-protocol_whitelist", "file"});
    add(inputOptions);
    add({"-i", input, "-map", "0:V:0", "-vf", pre + filter + ",format=yuvj420p", "-frames:v", "1", "-q:v", "4", "-f", "image2",
         "-update", "1", output});
    return a;
}
}  // namespace

SpriteLayout spriteLayout(const VideoSummary& v) {
    SpriteLayout s;
    s.intervalSec = std::max(10.0, std::ceil(v.durationSec / 400 * 1000) / 1000);  // 最大400コマ
    s.count = std::clamp((int)std::ceil(v.durationSec / s.intervalSec), 1, 400);
    s.columns = std::min(s.count, 10);
    s.rows = (s.count + s.columns - 1) / s.columns;
    bool portrait = v.height > v.width;
    s.tileWidth = portrait ? 90 : 160;
    s.tileHeight = portrait ? 160 : 90;
    return s;
}

std::vector<std::string> buildThumbnailCommand(const std::string& ffmpeg, const VideoDetail& v, const std::string& input,
                                               const std::string& output) {
    auto at = std::to_string(std::min(15.0, v.summary.durationSec * 0.1));
    return stillCommand(ffmpeg, v, {"-ss", at}, input, (v.isInterlaced ? "bwdif=mode=send_frame," : "") + fitBox(640, 640), output);
}

std::vector<std::string> buildSpriteCommand(const std::string& ffmpeg, const VideoDetail& v, const std::string& input,
                                            const std::string& output) {
    auto s = spriteLayout(v.summary);
    auto W = std::to_string(s.tileWidth), H = std::to_string(s.tileHeight);
    // 末尾のコマが足りなければ最後の絵で埋める
    return stillCommand(ffmpeg, v, {"-skip_frame", "nokey"}, input,
                        "fps=fps=1000/" + std::to_string((int)std::lround(s.intervalSec * 1000)) + ":start_time=0:round=up," + fitBox(s.tileWidth, s.tileHeight) +
                            ",pad=" + W + ":" + H + ":(ow-iw)/2:(oh-ih)/2,tpad=stop=-1:stop_mode=clone,tile=" +
                            std::to_string(s.columns) + "x" + std::to_string(s.rows),
                        output);
}

std::vector<std::string> buildSubtitleCommand(const std::string& ffmpeg, const std::string& input,
                                              const std::vector<int>& streams, const std::string& dir) {
    std::vector<std::string> a{ffmpeg, "-v", "error", "-nostdin", "-y", "-protocol_whitelist", "file", "-i", input};
    for (int i : streams)
        a.insert(a.end(), {"-map", "0:" + std::to_string(i), "-f", "webvtt", dir + "/" + std::to_string(i) + ".vtt"});
    return a;
}
