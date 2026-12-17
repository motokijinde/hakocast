import SwiftUI

/// サムネイル。未生成なら、できあがるまで待って表示する
struct ThumbnailView: View {
    @EnvironmentObject private var api: MediaApiClient
    let video: VideoItem
    @State private var image: UIImage?

    var body: some View {
        Color(.secondarySystemBackground)
            .overlay {
                if let image { Image(uiImage: image).resizable().scaledToFill() } else { Image(systemName: "film").font(.title).foregroundColor(.secondary) }
            }
            .clipped()
            .contentShape(Rectangle())
            .task(id: video.cacheKey) {
                image = nil
                image = await api.thumbnail(video)
            }
            .accessibilityHidden(true)
    }
}

struct ProgressLine: View {
    let value: Double
    var body: some View {
        GeometryReader { g in
            ZStack(alignment: .leading) {
                Color.white.opacity(0.35)
                Color.red.frame(width: g.size.width * value)
            }
        }
        .frame(height: 4)
    }
}

struct Badge: View {
    let text: String
    var body: some View {
        Text(text).font(.caption2.bold()).padding(.horizontal, 5).padding(.vertical, 2)
            .background(.black.opacity(0.75), in: RoundedRectangle(cornerRadius: 4)).foregroundColor(.white)
    }
}

struct VideoCard: View {
    @EnvironmentObject private var player: PlayerViewModel
    let video: VideoItem

    var body: some View {
        Button { player.open(video) } label: {
            VStack(alignment: .leading, spacing: 6) {
                ThumbnailView(video: video)
                    .aspectRatio(16 / 9, contentMode: .fit)
                    .overlay(alignment: .topTrailing) {
                        HStack(spacing: 4) {
                            if video.isHdr { Badge(text: "HDR") }
                            Badge(text: video.resolutionLabel)
                        }
                        .padding(6)
                    }
                    .overlay(alignment: .bottomTrailing) { Badge(text: timeLabel(video.durationSec)).padding(6).padding(.bottom, 2) }
                    .overlay(alignment: .bottom) { if video.progress > 0, !video.isCompleted { ProgressLine(value: video.progress) } }
                    .clipShape(RoundedRectangle(cornerRadius: 8))
                Text(video.title).font(.subheadline).lineLimit(2).multilineTextAlignment(.leading)
                if video.isCompleted { Label("視聴済み", systemImage: "checkmark.circle.fill").font(.caption).foregroundColor(.secondary) }
            }
        }
        .buttonStyle(.plain)
        .accessibilityElement(children: .ignore)
        .accessibilityAddTraits(.isButton)
        .accessibilityLabel("\(video.title)、\(timeLabel(video.durationSec))\(video.isCompleted ? "、視聴済み" : "")")
    }
}
