import Foundation
import SystemConfiguration

enum LocalNetwork {
    /// iPhone から接続できる、この Mac の IPv4 アドレス
    static func address() -> String? {
        var list: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&list) == 0 else { return nil }
        defer { freeifaddrs(list) }
        var found: [(interface: String, address: String)] = []
        for p in sequence(first: list, next: { $0?.pointee.ifa_next }) {
            guard let i = p?.pointee, let addr = i.ifa_addr, addr.pointee.sa_family == UInt8(AF_INET),
                  i.ifa_flags & UInt32(IFF_UP | IFF_RUNNING) == UInt32(IFF_UP | IFF_RUNNING) else { continue }
            var host = [CChar](repeating: 0, count: Int(NI_MAXHOST))
            guard getnameinfo(addr, socklen_t(addr.pointee.sa_len), &host, socklen_t(host.count), nil, 0, NI_NUMERICHOST) == 0 else { continue }
            let name = String(cString: i.ifa_name), address = String(cString: host)
            // en* が Wi-Fi と有線 LAN。VPN や仮想ネットワークは iPhone から届かない
            if name.hasPrefix("en"), !address.hasPrefix("169.254.") { found.append((name, address)) }
        }
        let primary = (SCDynamicStoreCopyValue(nil, "State:/Network/Global/IPv4" as CFString) as? [String: Any])?["PrimaryInterface"] as? String
        return (found.first { $0.interface == primary } ?? found.min { $0.interface < $1.interface })?.address
    }
}
