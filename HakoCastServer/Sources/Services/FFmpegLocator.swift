import Foundation

enum FFmpegLocator {
    /// アプリに同梱されたものを優先し、なければ Homebrew のものを使う（開発用。配布版には必ず同梱する）
    static func find(_ name: String) -> String? {
        var candidates = ["/opt/homebrew/bin/\(name)", "/usr/local/bin/\(name)"]
        if let bundled = Bundle.main.url(forAuxiliaryExecutable: name) { candidates.insert(bundled.path, at: 0) }
        return candidates.first { FileManager.default.isExecutableFile(atPath: $0) }
    }
}
