import Foundation
import Network

/// 同じ Wi-Fi 内の HakoCast Server（_hakocast._tcp）を探し、IPv4 アドレスとポートを求める
final class BonjourBrowser: @unchecked Sendable {
    typealias Address = (host: String, port: Int)

    static func find(serverId: String, timeout: TimeInterval = 5) async -> Address? {
        let b = BonjourBrowser(serverId: serverId)
        return await withCheckedContinuation { c in b.queue.async { b.start(timeout, c) } }
    }

    // 以下はすべて queue 上で触る
    private let queue = DispatchQueue(label: "hakocast.bonjour")
    private let serverId: String
    private let browser = NWBrowser(for: .bonjourWithTXTRecord(type: "_hakocast._tcp", domain: nil), using: .tcp)
    private var connections: [NWEndpoint: NWConnection] = [:]
    private var continuation: CheckedContinuation<Address?, Never>?

    private init(serverId: String) { self.serverId = serverId }

    private func start(_ timeout: TimeInterval, _ c: CheckedContinuation<Address?, Never>) {
        continuation = c
        browser.browseResultsChangedHandler = { [self] results, _ in
            for r in results {
                if case .bonjour(let txt) = r.metadata, txt["id"] == serverId { resolve(r.endpoint) }
            }
        }
        browser.start(queue: queue)
        queue.asyncAfter(deadline: .now() + timeout) { [self] in finish(nil) }
    }

    // 実際に接続して、相手の IP アドレスを調べる
    private func resolve(_ endpoint: NWEndpoint) {
        guard continuation != nil, connections[endpoint] == nil else { return }
        let parameters = NWParameters.tcp
        (parameters.defaultProtocolStack.internetProtocol as? NWProtocolIP.Options)?.version = .v4
        let connection = NWConnection(to: endpoint, using: parameters)
        connections[endpoint] = connection
        connection.stateUpdateHandler = { [self] state in
            guard case .ready = state, case .hostPort(.ipv4(let ip), let port)? = connection.currentPath?.remoteEndpoint else { return }
            let host = "\(ip)".split(separator: "%")[0]  // 末尾にインターフェース名が付くことがある
            finish((String(host), Int(port.rawValue)))
        }
        connection.start(queue: queue)
    }

    private func finish(_ result: Address?) {
        guard let c = continuation else { return }
        continuation = nil
        browser.browseResultsChangedHandler = nil
        browser.cancel()
        connections.values.forEach {
            $0.stateUpdateHandler = nil
            $0.cancel()
        }
        connections = [:]
        c.resume(returning: result)
    }
}
