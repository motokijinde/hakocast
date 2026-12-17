import Foundation
import Network

/// PC の配信が止まったかどうかを調べる
enum ServingProbe {
    /// 接続を断られたら true。配信をオフにしたときや、HakoCast Server を終了したときに起きる。
    /// Wi-Fi が途切れたときや PC のスリープ中は返事がなく、断られたことにはならない
    static func isRefused(_ c: ServerConfig) async -> Bool {
        guard let port = NWEndpoint.Port(rawValue: UInt16(c.port)) else { return false }
        let queue = DispatchQueue(label: "hakocast.probe")
        let connection = NWConnection(host: NWEndpoint.Host(c.host), port: port, using: .tcp)
        return await withCheckedContinuation { continuation in
            // 以下はすべて queue 上で動く
            @Sendable func finish(_ refused: Bool) {
                guard connection.stateUpdateHandler != nil else { return }
                connection.stateUpdateHandler = nil
                connection.cancel()
                continuation.resume(returning: refused)
            }
            connection.stateUpdateHandler = { state in
                switch state {
                case .ready: finish(false)
                case .waiting(let error), .failed(let error): finish(error == .posix(.ECONNREFUSED))
                default: break
                }
            }
            connection.start(queue: queue)
            queue.asyncAfter(deadline: .now() + 2) { finish(false) }
        }
    }
}
