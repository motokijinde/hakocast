import Foundation

struct VideoItem: Decodable, Identifiable, Hashable {
    let id: Int64
    let rootId: Int64
    let dir: String
    let fileName: String
    let title: String
    let durationSec: Double
    let width: Int
    let height: Int
    let isHdr: Bool
    let positionSec: Double
    let isCompleted: Bool
    let cacheKey: String  // 動画ファイルが差し替えられると変わる

    var progress: Double { durationSec > 0 ? min(positionSec / durationSec, 1) : 0 }
    var resolutionLabel: String {
        // 横長の映画は高さが小さいため、幅からも判定する
        let p = max(min(width, height), max(width, height) * 9 / 16)
        return p >= 2000 ? "4K" : p >= 700 ? "HD" : "SD"
    }
}

struct TrackInfo: Decodable, Hashable {
    let streamIndex: Int
    let language: String?
    let title: String?
    let codec: String?
    let channels: Int?
    let isText: Bool?

    func label(number: Int) -> String {
        let lang = language.flatMap { $0 == "und" || $0.isEmpty ? nil : Locale.current.localizedString(forLanguageCode: $0) }
        let parts = [lang, title.flatMap { $0.isEmpty ? nil : $0 }].compactMap { $0 }
        return parts.isEmpty ? "トラック \(number)" : parts.joined(separator: "・")
    }
}

struct VideoTracks: Decodable {
    let positionSec: Double
    let isCompleted: Bool
    let audioTracks: [TrackInfo]
    let subtitleTracks: [TrackInfo]

    /// 続きから再生する位置。見終わった動画と、ほとんど見ていない動画は最初から
    var resumePosition: Double { isCompleted || positionSec < 5 ? 0 : positionSec }
}

struct RootFolder: Decodable, Identifiable, Hashable {
    let id: Int64
    let name: String
    let online: Bool
}

struct HomeData: Decodable {
    let continueWatching: [VideoItem]
    let recentlyAdded: [VideoItem]
    var folders: [RootFolder]
}

struct BrowsePage: Decodable {
    let online: Bool
    var directories: [String]
    var videos: [VideoItem]
}

struct SearchResult: Decodable { let videos: [VideoItem] }

struct StreamSession: Decodable {
    let sessionId: String
    let streamUrl: String
}

struct SpriteInfo: Decodable {
    let intervalSec: Double
    let count: Int
    let columns: Int
    let tileWidth: Int
    let tileHeight: Int
}

enum StreamQuality: String, CaseIterable, Identifiable {
    case original, p1080 = "1080p", p720 = "720p", p480 = "480p"
    var id: String { rawValue }
    var label: String { self == .original ? "オリジナル" : rawValue }
    /// 元の動画より小さくなるものだけ選べる
    func isUseful(for v: VideoItem) -> Bool {
        switch self {
        case .original: return true
        case .p1080: return min(v.width, v.height) > 1080
        case .p720: return min(v.width, v.height) > 720
        case .p480: return min(v.width, v.height) > 480
        }
    }
}

/// 再生中にホーム画面へ戻ったときや、画面をロックしたときの動作
enum BackgroundMode: String, CaseIterable, Identifiable {
    case pictureInPicture, audio, stop
    var id: String { rawValue }
    var label: String {
        switch self {
        case .pictureInPicture: return "ピクチャインピクチャ"
        case .audio: return "音声のみ"
        case .stop: return "一時停止"
        }
    }
}

enum SubtitleChoice: Hashable {
    case off
    case text(Int)   // stream_index
    case burn(Int)   // 画像字幕。映像に焼き込む

    var burnIndex: Int? { if case .burn(let i) = self { return i } else { return nil } }
}

func timeLabel(_ seconds: Double) -> String {
    let s = Int(max(0, seconds.isFinite ? seconds : 0))
    return s >= 3600 ? String(format: "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60) : String(format: "%d:%02d", s / 60, s % 60)
}
