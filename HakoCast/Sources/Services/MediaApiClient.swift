import UIKit

enum ApiError: LocalizedError, Equatable {
    case notPaired, unauthorized, unreachable, serverOutdated, appOutdated
    case server(String)

    var errorDescription: String? {
        switch self {
        case .notPaired, .unauthorized: return "ペアリングが解除されています。PC に表示した QR コードを読み取ってください。"
        case .unreachable: return "PC に接続できません。HakoCast Server の配信が ON で、同じ Wi-Fi に接続しているか確認してください。"
        case .serverOutdated: return "HakoCast Server のバージョンが古いため、接続できません。HakoCast Server を更新してください。"
        case .appOutdated: return "アプリのバージョンが古いため、接続できません。HakoCast を更新してください。"
        case .server(let message): return message
        }
    }
}

@MainActor
final class MediaApiClient: ObservableObject {
    /// 通信の内容を変えたら上げる。サーバー側の kApiVersion（http_server.cpp）と共通の番号
    private static let apiVersion = 1
    /// これより古いサーバーでは動かなくなる変更をしたときだけ上げる。追加した項目は、なくても動くようにする
    private static let minServerVersion = 1
    let store: ServerConfigStore
    private let session: URLSession
    private let images = NSCache<NSString, UIImage>()

    init(store: ServerConfigStore) {
        self.store = store
        let c = URLSessionConfiguration.default
        c.timeoutIntervalForRequest = 8
        c.waitsForConnectivity = false
        session = URLSession(configuration: c)
    }

    func home() async throws -> HomeData {
        var data: HomeData = try await get("/api/home")
        data.folders.sort { $0.name.localizedStandardCompare($1.name) == .orderedAscending }
        return data
    }
    func browse(root: Int64, dir: String, query: String) async throws -> BrowsePage {
        var page: BrowsePage = try await get("/api/browse", ["root_id": String(root), "dir": dir, "q": query])
        // 「第2話」が「第10話」より先に来るよう、数字の大きさも考慮して並べる
        page.directories.sort { $0.localizedStandardCompare($1) == .orderedAscending }
        page.videos = sorted(page.videos)
        return page
    }
    func search(_ q: String) async throws -> [VideoItem] { sorted((try await get("/api/search", ["q": q]) as SearchResult).videos) }
    private func sorted(_ videos: [VideoItem]) -> [VideoItem] {
        videos.sorted { $0.fileName.localizedStandardCompare($1.fileName) == .orderedAscending }
    }
    func tracks(_ id: Int64) async throws -> VideoTracks { try await get("/api/videos/\(id)") }

    func createSession(_ id: Int64, quality: StreamQuality, audio: Int?, burnSubtitle: Int?, start: Double) async throws -> StreamSession {
        var body: [String: Any] = ["quality": quality.rawValue, "start_sec": start]
        body["audio"] = audio
        body["burn_sub"] = burnSubtitle
        return try decode(try await send("/api/videos/\(id)/sessions", method: "POST", body: body).data)
    }
    func deleteSession(_ id: String) async { _ = try? await send("/api/sessions/\(id)", method: "DELETE", rediscovers: false) }
    func saveProgress(_ id: Int64, _ position: Double) async {
        _ = try? await send("/api/videos/\(id)/progress", method: "POST", body: ["position_sec": position], rediscovers: false)
    }

    // 差し替え前の画像が URLSession のキャッシュから返らないよう、URL に cacheKey を付ける
    func thumbnail(_ v: VideoItem) async -> UIImage? {
        let key = v.cacheKey as NSString
        if let i = images.object(forKey: key) { return i }
        guard let data = await generated("/api/videos/\(v.id)/thumbnail", ["v": v.cacheKey]), let image = UIImage(data: data) else { return nil }
        images.setObject(image, forKey: key)
        return image
    }
    func sprite(_ v: VideoItem) async -> SpriteSheet? {
        let query = ["v": v.cacheKey]
        guard let info = await generated("/api/videos/\(v.id)/sprite.json", query), let image = await generated("/api/videos/\(v.id)/sprite.jpg", query),
              let parsed: SpriteInfo = try? decode(info), let cg = UIImage(data: image)?.cgImage else { return nil }
        return SpriteSheet(info: parsed, image: cg)
    }
    func forgetImages() {
        images.removeAllObjects()
        session.configuration.urlCache?.removeAllCachedResponses()
    }

    func url(_ path: String) -> URL? { store.config.flatMap { URL(string: path, relativeTo: $0.baseURL)?.absoluteURL } }

    /// ペアリング前に、実際に接続できるか確かめる
    func verify(_ c: ServerConfig) async throws {
        // 初回はローカルネットワークの許可待ちで失敗するため、しばらく繰り返す
        for attempt in 1... {
            do {
                _ = try await perform(c, "/api/home", [:], "GET", nil)
                return
            } catch ApiError.unreachable where attempt < 6 { try await Task.sleep(nanoseconds: 2_000_000_000) }
        }
    }

    // 生成が終わるまで（202 の間）待つ
    private func generated(_ path: String, _ query: [String: String]) async -> Data? {
        for _ in 0..<60 {
            guard let r = try? await send(path, query, rediscovers: false) else { return nil }
            if r.status == 200 { return r.data }
            do { try await Task.sleep(nanoseconds: 2_000_000_000) } catch { return nil }
        }
        return nil
    }

    private func get<T: Decodable>(_ path: String, _ query: [String: String] = [:]) async throws -> T {
        try decode(try await send(path, query).data)
    }
    private func decode<T: Decodable>(_ data: Data) throws -> T {
        let d = JSONDecoder()
        d.keyDecodingStrategy = .convertFromSnakeCase
        do { return try d.decode(T.self, from: data) } catch { throw ApiError.server("PC からの応答を読み取れませんでした。") }
    }

    private func send(_ path: String, _ query: [String: String] = [:], method: String = "GET", body: [String: Any]? = nil,
                      rediscovers: Bool = true) async throws -> (data: Data, status: Int) {
        guard let c = store.config else { throw ApiError.notPaired }
        let data = try body.map { try JSONSerialization.data(withJSONObject: $0) }
        do {
            return try await perform(c, path, query, method, data)
        } catch ApiError.unreachable where rediscovers {
            guard let moved = await store.rediscover() else { throw ApiError.unreachable }
            return try await perform(moved, path, query, method, data)
        }
    }

    private func perform(_ c: ServerConfig, _ path: String, _ query: [String: String], _ method: String, _ body: Data?) async throws -> (data: Data, status: Int) {
        var parts = URLComponents(url: c.baseURL, resolvingAgainstBaseURL: false)!
        parts.path = path
        if !query.isEmpty {
            parts.queryItems = query.map { URLQueryItem(name: $0.key, value: $0.value) }
            // サーバーは "+" を空白として読むため、URLComponents が残す "+" も変換する
            parts.percentEncodedQuery = parts.percentEncodedQuery?.replacingOccurrences(of: "+", with: "%2B")
        }
        var r = URLRequest(url: parts.url!)
        r.httpMethod = method
        r.httpBody = body
        if body != nil { r.setValue("application/json", forHTTPHeaderField: "Content-Type") }
        r.setValue("Bearer \(c.token)", forHTTPHeaderField: "Authorization")
        let data: Data, response: URLResponse
        do { (data, response) = try await session.data(for: r) }
        catch let e as URLError where e.code == .cancelled { throw CancellationError() }
        catch is URLError { throw ApiError.unreachable }
        let http = response as? HTTPURLResponse, status = http?.statusCode ?? 0
        func version(_ name: String) -> Int? { http?.value(forHTTPHeaderField: name).flatMap(Int.init) }
        if let server = version("X-HakoCast-Api"), server < Self.minServerVersion { throw ApiError.serverOutdated }
        if let minApp = version("X-HakoCast-Min-App"), Self.apiVersion < minApp { throw ApiError.appOutdated }
        if (200..<300).contains(status) { return (data, status) }
        if status == 401 { throw ApiError.unauthorized }
        struct Body: Decodable { struct E: Decodable { let message: String }; let error: E }
        throw ApiError.server((try? JSONDecoder().decode(Body.self, from: data))?.error.message ?? "エラーが発生しました（\(status)）")
    }
}
