import SwiftUI

struct HomeView: View {
    @EnvironmentObject private var app: AppModel
    @EnvironmentObject private var home: HomeViewModel
    @EnvironmentObject private var player: PlayerViewModel
    @Environment(\.horizontalSizeClass) private var sizeClass
    @Environment(\.scenePhase) private var scenePhase

    private struct Trigger: Hashable { let version: Int; let active: Bool }

    var body: some View {
        NavigationView {
            Group {
                if let data = home.data {
                    if data.folders.isEmpty {
                        message("フォルダがありません", "PC の HakoCast Server で、動画フォルダを追加してください。")
                    } else if data.recentlyAdded.isEmpty {
                        message("動画がありません", "フォルダに動画を追加すると、自動で表示されます。")
                    } else {
                        content(data)
                    }
                } else if let error = home.error {
                    ErrorView(error: error) { await home.load() }
                } else {
                    ProgressView()
                }
            }
            .navigationTitle("ホーム")
            .toolbar {
                Button { Task { await home.load() } } label: { Image(systemName: "arrow.clockwise") }.accessibilityLabel("再読み込み")
            }
        }
        .navigationViewStyle(.stack)
        .task(id: Trigger(version: player.presentation == .full ? -1 : player.historyVersion, active: scenePhase == .active)) {
            if scenePhase == .active, player.presentation != .full { await home.load() }
        }
    }

    private func content(_ data: HomeData) -> some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 28) {
                if let error = home.error {
                    Label(error.localizedDescription, systemImage: "wifi.exclamationmark").font(.footnote).padding(.horizontal)
                }
                if let hero = data.continueWatching.first ?? data.recentlyAdded.first { HeroBanner(video: hero, continues: !data.continueWatching.isEmpty) }
                carousel("続きから再生", data.continueWatching)
                carousel("最近追加した動画", data.recentlyAdded)
                VStack(alignment: .leading, spacing: 10) {
                    Text("フォルダ").font(.title3.bold()).padding(.horizontal)
                    ScrollView(.horizontal, showsIndicators: false) {
                        HStack(spacing: 12) {
                            ForEach(data.folders) { f in
                                Button { app.showFolder(f) } label: {
                                    Label(f.name, systemImage: f.online ? "folder.fill" : "externaldrive.badge.xmark").lineLimit(1)
                                        .padding(.horizontal, 18).padding(.vertical, 16)
                                        .background(Color(.secondarySystemBackground), in: RoundedRectangle(cornerRadius: 10))
                                }
                                .accessibilityLabel(f.online ? f.name : "\(f.name)、接続されていません")
                            }
                        }
                        .padding(.horizontal)
                    }
                }
            }
            .padding(.bottom, player.presentation == .mini ? 150 : 24)
        }
        .refreshable { await home.load() }
    }

    @ViewBuilder private func carousel(_ title: String, _ videos: [VideoItem]) -> some View {
        if !videos.isEmpty {
            VStack(alignment: .leading, spacing: 10) {
                Text(title).font(.title3.bold()).padding(.horizontal)
                ScrollView(.horizontal, showsIndicators: false) {
                    // LazyHStack は先頭の動画の高さに合わせるため、「視聴済み」の行がある動画の画像が縮んでしまう
                    HStack(alignment: .top, spacing: 12) {
                        ForEach(videos) { VideoCard(video: $0).frame(width: sizeClass == .regular ? 260 : 200) }
                    }
                    .padding(.horizontal)
                }
            }
        }
    }

    private func message(_ title: String, _ detail: String) -> some View {
        VStack(spacing: 12) {
            Image(systemName: "folder.badge.plus").font(.system(size: 44)).foregroundColor(.secondary)
            Text(title).font(.headline)
            Text(detail).foregroundColor(.secondary).multilineTextAlignment(.center)
        }
        .padding(32)
    }
}

private struct HeroBanner: View {
    @EnvironmentObject private var player: PlayerViewModel
    let video: VideoItem
    let continues: Bool

    var body: some View {
        Button { player.open(video) } label: {
            ThumbnailView(video: video)
                .frame(maxWidth: .infinity)
                .frame(height: UIDevice.current.userInterfaceIdiom == .pad ? 380 : 230)
                .overlay { LinearGradient(colors: [.clear, .black.opacity(0.85)], startPoint: .center, endPoint: .bottom) }
                .overlay(alignment: .bottomLeading) {
                    VStack(alignment: .leading, spacing: 8) {
                        Text(video.title).font(.title2.bold()).lineLimit(2).multilineTextAlignment(.leading)
                        Label(continues ? "続きから再生" : "再生", systemImage: "play.fill").font(.headline)
                            .padding(.horizontal, 16).padding(.vertical, 8)
                            .background(.white, in: RoundedRectangle(cornerRadius: 6)).foregroundColor(.black)
                        if continues { ProgressLine(value: video.progress).frame(maxWidth: 260).clipShape(Capsule()) }
                    }
                    .padding()
                }
        }
        .buttonStyle(.plain)
        .accessibilityElement(children: .ignore)
        .accessibilityAddTraits(.isButton)
        .accessibilityLabel("\(video.title)を\(continues ? "続きから" : "")再生")
    }
}
