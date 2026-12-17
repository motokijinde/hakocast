import Foundation
import Security

struct ServerConfig: Codable, Equatable {
    let id: String
    var host: String
    var port: Int
    let token: String

    var baseURL: URL { URL(string: "http://\(host):\(port)")! }

    init?(id: String, host: String, port: Int, token: String) {
        guard UUID(uuidString: id) != nil, Self.isLocalAddress(host), (1...65535).contains(port),
              token.count >= 32, token.allSatisfy({ $0.isASCII && ($0.isLetter || $0.isNumber) }) else { return nil }
        (self.id, self.host, self.port, self.token) = (id, host, port, token)
    }

    /// `hakocast://pair?id=…&host=…&port=…&token=…`。他のアプリや Web ページからも開かれるため、内容を検証する
    init?(pairingURL url: URL) {
        guard url.scheme?.lowercased() == "hakocast", url.host == "pair",
              let items = URLComponents(url: url, resolvingAgainstBaseURL: false)?.queryItems else { return nil }
        func value(_ name: String) -> String? {
            let found = items.filter { $0.name == name }
            return found.count == 1 ? found[0].value : nil
        }
        guard let id = value("id"), let host = value("host"), let port = value("port").flatMap({ Int($0) }), let token = value("token") else { return nil }
        self.init(id: id, host: host, port: port, token: token)
    }

    /// 家庭内ネットワークの IPv4 アドレスだけを許可し、インターネット上のサーバーへは接続しない
    static func isLocalAddress(_ host: String) -> Bool {
        var a = in_addr()
        guard inet_pton(AF_INET, host, &a) == 1 else { return false }
        let ip = UInt32(bigEndian: a.s_addr)
        #if targetEnvironment(simulator)
        if ip >> 24 == 127 { return true }
        #endif
        return ip >> 24 == 10 || ip >> 20 == 0xAC1 || ip >> 16 == 0xC0A8
    }
}

/// ペアリングしたサーバーの情報。トークンを含むため Keychain に保存する
@MainActor
final class ServerConfigStore: ObservableObject {
    @Published private(set) var config: ServerConfig?
    private var search: Task<ServerConfig?, Never>?
    private var lastSearch = Date.distantPast

    private static let query: [String: Any] = [
        kSecClass as String: kSecClassGenericPassword,
        kSecAttrService as String: "hakocast.server",
        kSecAttrAccount as String: "default",
    ]

    init() {
        var q = Self.query
        q[kSecReturnData as String] = true
        var out: CFTypeRef?
        if SecItemCopyMatching(q as CFDictionary, &out) == errSecSuccess, let data = out as? Data {
            config = try? JSONDecoder().decode(ServerConfig.self, from: data)
        }
    }

    func save(_ c: ServerConfig) {
        config = c
        SecItemDelete(Self.query as CFDictionary)
        var q = Self.query
        q[kSecValueData as String] = try? JSONEncoder().encode(c)
        // 画面ロック中も視聴位置を保存できるようにする
        q[kSecAttrAccessible as String] = kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly
        SecItemAdd(q as CFDictionary, nil)
    }

    func clear() {
        config = nil
        SecItemDelete(Self.query as CFDictionary)
    }

    /// サーバーの IP アドレスが変わったとき、同じ ID のサーバーを探し直す。見つからないか、変わっていなければ nil
    func rediscover() async -> ServerConfig? {
        if let search { return await search.value }
        guard let current = config, Date().timeIntervalSince(lastSearch) > 10 else { return nil }
        let task = Task { () -> ServerConfig? in
            guard let found = await BonjourBrowser.find(serverId: current.id),
                  let new = ServerConfig(id: current.id, host: found.host, port: found.port, token: current.token),
                  new != current, config == current else { return nil }
            save(new)
            return new
        }
        search = task
        let result = await task.value
        search = nil
        lastSearch = Date()
        return result
    }
}
