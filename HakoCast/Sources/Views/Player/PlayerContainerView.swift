import SwiftUI

/// 全画面とミニプレイヤーで同じ映像レイヤーを使い続け、切り替え時に再生を途切れさせない
struct PlayerContainerView: View {
    @EnvironmentObject private var player: PlayerViewModel
    @State private var drag: CGFloat = 0
    @State private var miniOffset = CGSize.zero   // ミニプレイヤーの、右下からのずれ
    @GestureState private var miniDrag = CGSize.zero

    var body: some View {
        GeometryReader { g in
            let mini = player.presentation == .mini
            let width = min(g.size.width * 0.52, 300)
            let offset = clamped(miniOffset + miniDrag, width: width, in: g.size)
            ZStack(alignment: .bottomTrailing) {
                Color.black.opacity(mini ? 0 : 1 - min(drag / 600, 0.5)).ignoresSafeArea().allowsHitTesting(!mini)
                VStack(spacing: 0) {
                    CustomVideoLayerView(player: player.player, usesPictureInPicture: player.backgroundMode == .pictureInPicture) { player.expand() }
                        .frame(height: mini ? width * 9 / 16 : nil)
                        .overlay { if player.isExternal, !mini { AirPlayNotice() } }
                    if mini { MiniPlayerBarView() }
                }
                .frame(width: mini ? width : nil)
                .background(Color.black)
                .clipShape(RoundedRectangle(cornerRadius: mini ? 10 : 0))
                .shadow(radius: mini ? 10 : 0)
                .padding(mini ? EdgeInsets(top: 0, leading: 0, bottom: 62, trailing: 12) : EdgeInsets())
                .ignoresSafeArea(edges: mini ? [] : .all)
                .offset(mini ? offset : CGSize(width: 0, height: drag))
                .onTapGesture { if mini { withAnimation(.easeOut(duration: 0.25)) { player.expand() } } }
                .gesture(DragGesture(minimumDistance: 8, coordinateSpace: .global)
                    .updating($miniDrag) { v, state, _ in state = v.translation }
                    .onEnded { miniOffset = clamped(miniOffset + $0.translation, width: width, in: g.size) }, including: mini ? .all : .subviews)
                if !mini { PlayerOverlayView(drag: $drag) { minimize() }.opacity(drag > 10 ? 0 : 1) }
            }
        }
        .statusBar(hidden: player.presentation == .full)
        .accessibilityAction(.escape) { minimize() }
    }

    /// ミニプレイヤーを画面の中に収める
    private func clamped(_ o: CGSize, width: CGFloat, in size: CGSize) -> CGSize {
        let height = width * 9 / 16 + 46
        return CGSize(width: max(min(o.width, 0), min(width + 24 - size.width, 0)), height: max(min(o.height, 0), min(height + 70 - size.height, 0)))
    }

    private func minimize() {
        ScreenRotation.restore()
        withAnimation(.easeOut(duration: 0.25)) {
            player.minimize()
            drag = 0
        }
    }
}

private func + (a: CGSize, b: CGSize) -> CGSize { CGSize(width: a.width + b.width, height: a.height + b.height) }

private struct AirPlayNotice: View {
    var body: some View {
        VStack(spacing: 8) {
            Image(systemName: "airplayvideo").font(.system(size: 48))
            Text("AirPlay で再生中")
        }
        .foregroundColor(.secondary)
    }
}

struct MiniPlayerBarView: View {
    @EnvironmentObject private var player: PlayerViewModel

    var body: some View {
        VStack(spacing: 0) {
            MiniProgress(clock: player.clock)
            HStack(spacing: 0) {
                Text(player.errorMessage == nil ? player.video?.title ?? "" : "再生できません").font(.caption).lineLimit(1).padding(.leading, 10)
                Spacer(minLength: 4)
                Button { player.togglePlay() } label: { Image(systemName: player.isPlaying ? "pause.fill" : "play.fill").frame(width: 44, height: 44) }
                    .accessibilityLabel(player.isPlaying ? "一時停止" : "再生")
                Button { player.close() } label: { Image(systemName: "xmark").frame(width: 44, height: 44) }.accessibilityLabel("閉じる")
            }
        }
        .foregroundColor(.white)
        .background(Color(.secondarySystemBackground))
    }
}

private struct MiniProgress: View {
    @ObservedObject var clock: PlaybackClock
    var body: some View { ProgressLine(value: clock.duration > 0 ? clock.position / clock.duration : 0).frame(height: 2).clipped() }
}

/// iPhone の画面の向き。画面の向きをロックしていても、ボタンで横向きにできる（iOS 16 以降）
@MainActor
enum ScreenRotation {
    private(set) static var isForced = false
    static var isAvailable: Bool {
        if #available(iOS 16, *) { return UIDevice.current.userInterfaceIdiom == .phone }
        return false
    }
    static func toggle() {
        guard let scene else { return }
        isForced = !scene.interfaceOrientation.isLandscape
        request(isForced ? .landscapeRight : .portrait)
    }
    static func restore() {
        guard isForced else { return }
        isForced = false
        request(.portrait)
    }
    private static var scene: UIWindowScene? { UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }.first }
    private static func request(_ o: UIInterfaceOrientationMask) {
        guard #available(iOS 16, *) else { return }
        scene?.windows.forEach { $0.rootViewController?.setNeedsUpdateOfSupportedInterfaceOrientations() }
        scene?.requestGeometryUpdate(.iOS(interfaceOrientations: o))
    }
}
