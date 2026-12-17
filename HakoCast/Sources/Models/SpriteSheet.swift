import UIKit

/// シークプレビュー用に、多数のコマを1枚に並べた画像
struct SpriteSheet {
    let info: SpriteInfo
    let image: CGImage

    func tile(at seconds: Double) -> UIImage? {
        guard info.count > 0, info.intervalSec > 0 else { return nil }
        let k = min(max(Int(seconds / info.intervalSec), 0), info.count - 1)
        let rect = CGRect(x: k % info.columns * info.tileWidth, y: k / info.columns * info.tileHeight, width: info.tileWidth, height: info.tileHeight)
        return image.cropping(to: rect).map { UIImage(cgImage: $0) }
    }
}
