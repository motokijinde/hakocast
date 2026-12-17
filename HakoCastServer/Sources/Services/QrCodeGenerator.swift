import AppKit
import CoreImage.CIFilterBuiltins

enum QrCodeGenerator {
    static func pairingURL(serverId: String, host: String, port: Int, token: String) -> String {
        var c = URLComponents()
        c.scheme = "hakocast"
        c.host = "pair"
        c.queryItems = [
            .init(name: "id", value: serverId), .init(name: "host", value: host),
            .init(name: "port", value: String(port)), .init(name: "token", value: token),
        ]
        return c.string ?? ""
    }

    static func image(for text: String) -> NSImage? {
        let filter = CIFilter.qrCodeGenerator()
        filter.message = Data(text.utf8)
        filter.correctionLevel = "M"
        guard let output = filter.outputImage?.transformed(by: CGAffineTransform(scaleX: 8, y: 8)),
              let cg = CIContext().createCGImage(output, from: output.extent) else { return nil }
        return NSImage(cgImage: cg, size: output.extent.size)
    }
}
