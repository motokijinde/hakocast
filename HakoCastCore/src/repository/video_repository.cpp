#include "repository/video_repository.hpp"

#include <filesystem>
#include <set>

#include "infra/text_normalizer.hpp"
#include "infra/utf8_path.hpp"
#include "repository/history_repository.hpp"

namespace {
namespace fs = std::filesystem;

#define SUMMARY_SELECT                                                                                             \
    "SELECT v.id, v.root_folder_id, v.parent_dir, v.file_name, v.display_title, v.duration_sec, v.width, v.height," \
    " v.is_hdr, v.added_at, COALESCE(h.position_sec, 0), COALESCE(h.is_completed, 0), v.relative_path,"              \
    " v.container, v.video_codec, v.pix_fmt, v.is_interlaced, v.file_size, v.modified_at,"                         \
    " v.thumb_status, v.sprite_status"                                                                             \
    " FROM videos v LEFT JOIN watch_history h ON h.video_id = v.id "

VideoSummary readSummary(const Statement& s) {
    return {s.i64(0), s.i64(1), s.text(2), s.text(3), s.text(4), s.real(5),
            s.i32(6), s.i32(7), s.i32(8) != 0, s.i64(9), s.real(10), s.i32(11) != 0, s.i64(17), s.i64(18)};
}
std::vector<VideoSummary> readAll(Statement& s) {
    std::vector<VideoSummary> r;
    while (s.step()) r.push_back(readSummary(s));
    return r;
}
std::string parentOf(const std::string& rel) {
    auto u8 = utf8ToPath(rel).parent_path().generic_u8string();
    return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
}
std::string nameOf(const std::string& rel) { return pathToUtf8(utf8ToPath(rel).filename()); }
std::string stemOf(const std::string& name) { return pathToUtf8(utf8ToPath(name).stem()); }
std::string searchText(const std::string& title, const std::string& name) { return normalizeForSearch(title + "\n" + name); }
}  // namespace

namespace {
std::vector<VideoFileState> readStates(Statement s, int64_t rootId) {
    std::vector<VideoFileState> r;
    s.bind(rootId);
    while (s.step()) r.push_back({s.i64(0), s.i64(1), s.text(2), s.i64(3), s.i64(4), !s.isNull(5)});
    return r;
}
}  // namespace
#define STATE_SELECT "SELECT id, root_folder_id, relative_path, file_size, modified_at, missing_since FROM videos "
std::vector<VideoFileState> VideoRepository::states(int64_t rootId) {
    return readStates(db_.prepare(STATE_SELECT "WHERE root_folder_id = ?"), rootId);
}
std::vector<VideoFileState> VideoRepository::statesOutside(int64_t rootId) {
    return readStates(db_.prepare(STATE_SELECT "WHERE root_folder_id <> ?"), rootId);
}
int VideoRepository::count(int64_t rootId) {
    auto s = db_.prepare("SELECT COUNT(*) FROM videos WHERE root_folder_id = ? AND missing_since IS NULL");
    s.bind(rootId);
    s.step();
    return s.i32(0);
}
std::vector<int64_t> VideoRepository::withoutThumbnail() {
    std::vector<int64_t> r;
    auto s = db_.prepare("SELECT id FROM videos WHERE thumb_status = 0 AND missing_since IS NULL ORDER BY added_at DESC, id DESC");
    while (s.step()) r.push_back(s.i64(0));
    return r;
}
void VideoRepository::setThumbStatus(int64_t id, AssetStatus v) {
    db_.prepare("UPDATE videos SET thumb_status = ? WHERE id = ?").bind((int)v, id).run();
}
void VideoRepository::setSpriteStatus(int64_t id, AssetStatus v) {
    db_.prepare("UPDATE videos SET sprite_status = ? WHERE id = ?").bind((int)v, id).run();
}

int64_t VideoRepository::insert(int64_t rootId, const std::string& rel, int64_t size, int64_t mtime, const MediaInfo& m,
                                int64_t now) {
    int64_t id = 0;
    db_.transaction([&] {
        auto name = nameOf(rel);
        auto title = m.title.empty() ? stemOf(name) : m.title;
        db_.prepare("INSERT INTO videos(root_folder_id, relative_path, parent_dir, file_name, display_title, search_text,"
                    " container, duration_sec, width, height, video_codec, pix_fmt, is_interlaced, is_hdr, file_size,"
                    " modified_at, added_at) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)")
            .bind(rootId, rel, parentOf(rel), name, title, searchText(title, name), m.container, m.durationSec, m.width,
                  m.height, m.videoCodec, m.pixFmt, m.isInterlaced, m.isHdr, size, mtime, now)
            .run();
        id = db_.lastInsertId();
        replaceTracks(id, m);
    });
    return id;
}
void VideoRepository::updateMedia(int64_t id, const std::string& rel, int64_t size, int64_t mtime, const MediaInfo& m) {
    db_.transaction([&] {
        auto name = nameOf(rel);
        auto title = m.title.empty() ? stemOf(name) : m.title;
        db_.prepare("UPDATE videos SET display_title=?, search_text=?, container=?, duration_sec=?, width=?, height=?,"
                    " video_codec=?, pix_fmt=?, is_interlaced=?, is_hdr=?, file_size=?, modified_at=?, missing_since=NULL,"
                    " thumb_status=0, sprite_status=0 WHERE id=?")
            .bind(title, searchText(title, name), m.container, m.durationSec, m.width, m.height, m.videoCodec, m.pixFmt,
                  m.isInterlaced, m.isHdr, size, mtime, id)
            .run();
        replaceTracks(id, m);
    });
}
void VideoRepository::replaceTracks(int64_t id, const MediaInfo& m) {
    db_.prepare("DELETE FROM audio_tracks WHERE video_id = ?").bind(id).run();
    db_.prepare("DELETE FROM subtitle_tracks WHERE video_id = ?").bind(id).run();
    for (auto& t : m.audio)
        db_.prepare("INSERT INTO audio_tracks(video_id, stream_index, language, title, codec, channels) VALUES(?,?,?,?,?,?)")
            .bind(id, t.streamIndex, t.language, t.title, t.codec, t.channels)
            .run();
    for (auto& t : m.subtitles)
        db_.prepare("INSERT INTO subtitle_tracks(video_id, stream_index, language, title, codec, is_text) VALUES(?,?,?,?,?,?)")
            .bind(id, t.streamIndex, t.language, t.title, t.codec, t.isText)
            .run();
}
void VideoRepository::relocate(int64_t id, int64_t rootId, const std::string& rel) {
    db_.transaction([&] {
        std::string title, oldName;
        {
            auto s = db_.prepare("SELECT display_title, file_name FROM videos WHERE id = ?");
            s.bind(id);
            if (!s.step()) return;
            title = s.text(0);
            oldName = s.text(1);
        }
        auto name = nameOf(rel);
        if (title == stemOf(oldName)) title = stemOf(name);  // ファイル名由来のタイトルは追従させる
        db_.prepare("UPDATE videos SET root_folder_id=?, relative_path=?, parent_dir=?, file_name=?, display_title=?,"
                    " search_text=?, missing_since=NULL WHERE id=?")
            .bind(rootId, rel, parentOf(rel), name, title, searchText(title, name), id)
            .run();
    });
}
void VideoRepository::markMissing(int64_t id, int64_t now) {
    db_.prepare("UPDATE videos SET missing_since = ? WHERE id = ? AND missing_since IS NULL").bind(now, id).run();
}
void VideoRepository::clearMissing(int64_t id) {
    db_.prepare("UPDATE videos SET missing_since = NULL WHERE id = ?").bind(id).run();
}
int VideoRepository::purgeMissing(int64_t rootId, int64_t before) {
    int n = 0;
    auto s = db_.prepare("DELETE FROM videos WHERE root_folder_id = ? AND missing_since < ? RETURNING id");
    s.bind(rootId, before);
    while (s.step()) ++n;
    return n;
}

std::vector<VideoSummary> VideoRepository::browse(int64_t rootId, const std::string& dir) {
    auto s = db_.prepare(SUMMARY_SELECT "WHERE v.root_folder_id = ? AND v.parent_dir = ? AND v.missing_since IS NULL "
                                        "ORDER BY v.file_name");
    s.bind(rootId, dir);
    return readAll(s);
}
std::vector<std::string> VideoRepository::subdirectories(int64_t rootId, const std::string& dir) {
    std::set<std::string> names;
    auto prefix = dir.empty() ? "" : dir + "/";
    auto s = db_.prepare("SELECT DISTINCT parent_dir FROM videos WHERE root_folder_id = ? AND missing_since IS NULL");
    s.bind(rootId);
    while (s.step()) {
        auto p = s.text(0);
        if (p.size() > prefix.size() && p.starts_with(prefix)) {
            auto rest = p.substr(prefix.size());
            names.insert(rest.substr(0, rest.find('/')));
        }
    }
    return {names.begin(), names.end()};
}
std::vector<VideoSummary> VideoRepository::search(const std::string& query) {
    auto s = db_.prepare(SUMMARY_SELECT "WHERE instr(v.search_text, ?) > 0 AND v.missing_since IS NULL "
                                        "ORDER BY v.display_title, v.id LIMIT 200");
    s.bind(normalizeForSearch(query));
    return readAll(s);
}
std::vector<VideoSummary> VideoRepository::searchUnder(int64_t rootId, const std::string& dir, const std::string& query) {
    auto s = db_.prepare(SUMMARY_SELECT
                         "WHERE v.root_folder_id = ?1 AND instr(v.search_text, ?3) > 0 AND v.missing_since IS NULL"
                         " AND (?2 = '' OR v.parent_dir = ?2 OR substr(v.parent_dir, 1, length(?2) + 1) = ?2 || '/') "
                         "ORDER BY v.relative_path LIMIT 200");
    s.bind(rootId, dir, normalizeForSearch(query));
    return readAll(s);
}
std::vector<VideoSummary> VideoRepository::recentlyAdded(int limit) {
    auto s = db_.prepare(SUMMARY_SELECT "WHERE v.missing_since IS NULL ORDER BY v.added_at DESC, v.id DESC LIMIT ?");
    s.bind(limit);
    return readAll(s);
}
std::vector<VideoSummary> VideoRepository::continueWatching(int limit) {
    auto s = db_.prepare(SUMMARY_SELECT "WHERE h.is_completed = 0 AND h.position_sec >= ? AND v.missing_since IS NULL "
                                        "ORDER BY h.updated_at DESC, v.id DESC LIMIT ?");
    s.bind(kMinWatchedSec, limit);
    return readAll(s);
}
std::optional<VideoDetail> VideoRepository::detail(int64_t id) {
    VideoDetail d;
    {
        auto s = db_.prepare(SUMMARY_SELECT "WHERE v.id = ?");
        s.bind(id);
        if (!s.step()) return std::nullopt;
        d.summary = readSummary(s);
        d.relativePath = s.text(12);
        d.container = s.text(13);
        d.videoCodec = s.text(14);
        d.pixFmt = s.text(15);
        d.isInterlaced = s.i32(16) != 0;
        d.thumbStatus = (AssetStatus)s.i32(19);
        d.spriteStatus = (AssetStatus)s.i32(20);
    }
    auto a = db_.prepare("SELECT stream_index, language, title, codec, channels FROM audio_tracks WHERE video_id = ? ORDER BY stream_index");
    a.bind(id);
    while (a.step()) d.audio.push_back({a.i32(0), a.text(1), a.text(2), a.text(3), a.i32(4)});
    auto t = db_.prepare("SELECT stream_index, language, title, codec, is_text FROM subtitle_tracks WHERE video_id = ? ORDER BY stream_index");
    t.bind(id);
    while (t.step()) d.subtitles.push_back({t.i32(0), t.text(1), t.text(2), t.text(3), t.i32(4) != 0});
    return d;
}
