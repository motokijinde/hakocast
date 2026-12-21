import Foundation

struct CoreStatus: Decodable, Equatable {
    struct Folder: Decodable, Identifiable, Equatable {
        let id: Int64
        let name: String
        let path: String
        let online: Bool
        let scanning: Bool
        let videoCount: Int
    }
    let serving: Bool
    let port: Int
    let serverId: String
    let token: String
    let pairing: String  // TV 向けの番号："closed"・"waiting"・"paired"・"locked"・"expired"
    let activeSessions: Int
    let folders: [Folder]
}

struct CoreError: LocalizedError {
    let errorDescription: String?
}

/// core_api.h のラッパー。完了まで待つ関数があるため、すべて専用のキューで順番に実行する
final class CoreEngineBridge: @unchecked Sendable {
    private let queue = DispatchQueue(label: "hakocast.core", qos: .userInitiated)
    private var engine: OpaquePointer?  // queue 上でのみ触る

    func open(dataDirectory: URL, cacheDirectory: URL, ffmpeg: String, ffprobe: String) async throws {
        try await run {
            var error: UnsafeMutablePointer<CChar>?
            self.engine = dataDirectory.path.withCString { data in
                cacheDirectory.path.withCString { cache in
                    ffmpeg.withCString { ffmpeg in
                        ffprobe.withCString { ffprobe in
                            var config = hc_config(data_dir: data, cache_dir: cache, ffmpeg_path: ffmpeg, ffprobe_path: ffprobe)
                            return hc_create(&config, &error)
                        }
                    }
                }
            }
            if self.engine == nil { throw CoreError(errorDescription: Self.take(error) ?? "サーバーを準備できませんでした") }
        }
    }

    /// 変換中の ffmpeg も含めて終了させる
    func close() async {
        try? await run {
            if let e = self.engine { hc_destroy(e) }
            self.engine = nil
        }
    }

    /// 戻り値は実際に使われたポート
    func start(port: Int) async throws -> Int {
        try await withEngine {
            let p = hc_start($0, Int32(port))
            if p < 0 { throw CoreError(errorDescription: "配信を開始できませんでした") }
            return Int(p)
        }
    }
    func stop() async throws { try await withEngine { hc_stop($0) } }

    func addFolder(_ path: String) async throws {
        try await withEngine {
            var error: UnsafeMutablePointer<CChar>?
            if hc_add_folder($0, path, &error) < 0 {
                throw CoreError(errorDescription: Self.take(error) ?? "フォルダを追加できませんでした")
            }
        }
    }
    func removeFolder(_ id: Int64) async throws { try await withEngine { hc_remove_folder($0, id) } }
    func rescanAll() async throws { try await withEngine { hc_rescan($0, 0) } }
    func rotateToken() async throws {
        try await withEngine {
            if hc_rotate_token($0) != 0 { throw CoreError(errorDescription: "ペアリングを解除できませんでした") }
        }
    }

    /// TV 向けの6桁の番号を作る。前の番号は使えなくなる
    func openPairing() async throws -> String {
        try await withEngine {
            guard let code = Self.take(hc_open_pairing($0)) else { throw CoreError(errorDescription: "番号を作れませんでした") }
            return code
        }
    }
    func closePairing() async throws { try await withEngine { hc_close_pairing($0) } }

    func status() async throws -> CoreStatus {
        try await withEngine {
            guard let json = Self.take(hc_status_json($0)) else { throw CoreError(errorDescription: "状態を取得できませんでした") }
            let decoder = JSONDecoder()
            decoder.keyDecodingStrategy = .convertFromSnakeCase
            return try decoder.decode(CoreStatus.self, from: Data(json.utf8))
        }
    }

    private static func take(_ s: UnsafeMutablePointer<CChar>?) -> String? {
        guard let s else { return nil }
        defer { hc_free_string(s) }
        return String(cString: s)
    }
    private func withEngine<T>(_ body: @escaping (OpaquePointer) throws -> T) async throws -> T {
        try await run {
            guard let e = self.engine else { throw CoreError(errorDescription: "サーバーの準備ができていません") }
            return try body(e)
        }
    }
    private func run<T>(_ body: @escaping () throws -> T) async throws -> T {
        try await withCheckedThrowingContinuation { c in
            queue.async { c.resume(with: Result(catching: body)) }
        }
    }
}
