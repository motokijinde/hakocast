import SwiftUI

struct PlayerOverlayView: View {
    @EnvironmentObject private var player: PlayerViewModel
    @Binding var drag: CGFloat
    let minimize: () -> Void
    @State private var visible = true
    @State private var isScrubbing = false
    @State private var interactions = 0       // 操作のたびに増やし、自動で隠すまでの時間を延ばす
    @State private var skipped: SkipMark?

    private struct SkipMark: Equatable { let isRight: Bool; let total: Int; let id: Int }
    private struct HideKey: Hashable { let playing: Bool; let buffering: Bool; let scrubbing: Bool; let visible: Bool; let interactions: Int }

    private var showsControls: Bool { visible || player.errorMessage != nil }

    var body: some View {
        ZStack {
            PlayerGestureView(actions: .init(
                tap: { withAnimation(.easeOut(duration: 0.2)) { visible.toggle() } },
                doubleTap: skip,
                boost: { player.setBoosting($0) },
                drag: { drag = $0 },
                dragEnded: { distance, velocity in
                    if distance > 120 || (distance > 30 && velocity > 800) { minimize() } else { withAnimation(.easeOut(duration: 0.2)) { drag = 0 } }
                }))
                .ignoresSafeArea()
                .accessibilityHidden(true)
            if let s = skipped { skipLabel(s) }
            if player.isBoosting {
                Label("2倍速", systemImage: "forward.fill").font(.subheadline.bold()).padding(10)
                    .background(.black.opacity(0.6), in: Capsule()).frame(maxHeight: .infinity, alignment: .top).padding(.top, 20)
            }
            if player.isBuffering, player.errorMessage == nil, !showsControls { ProgressView().scaleEffect(1.6).allowsHitTesting(false) }
            controls
                .opacity(showsControls ? 1 : 0)
                .allowsHitTesting(showsControls)
                .accessibilityHidden(!showsControls && !UIAccessibility.isVoiceOverRunning)
        }
        .foregroundColor(.white)
        .task(id: HideKey(playing: player.isPlaying, buffering: player.isBuffering, scrubbing: isScrubbing, visible: visible, interactions: interactions)) {
            guard visible, player.isPlaying, !player.isBuffering, !isScrubbing, !UIAccessibility.isVoiceOverRunning else { return }
            try? await Task.sleep(nanoseconds: 3_500_000_000)
            if !Task.isCancelled { withAnimation(.easeOut(duration: 0.3)) { visible = false } }
        }
    }

    private func skip(_ isRight: Bool) {
        player.skip(isRight ? 10 : -10)
        interactions += 1
        // 続けてダブルタップした分は合計して表示する
        let total = skipped.map { $0.isRight == isRight ? $0.total + 10 : 10 } ?? 10
        let mark = SkipMark(isRight: isRight, total: total, id: interactions)
        skipped = mark
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.8) { if skipped == mark { withAnimation { skipped = nil } } }
    }
    private func skipLabel(_ s: SkipMark) -> some View {
        VStack(spacing: 6) {
            Image(systemName: s.isRight ? "forward.fill" : "backward.fill").font(.title)
            Text("\(s.total)秒").font(.subheadline.bold())
        }
        .padding(24).background(.black.opacity(0.5), in: Circle())
        .frame(maxWidth: .infinity, alignment: s.isRight ? .trailing : .leading).padding(.horizontal, 40)
        .allowsHitTesting(false)
    }

    private var controls: some View {
        ZStack {
            LinearGradient(colors: [.black.opacity(0.7), .black.opacity(0.2), .black.opacity(0.8)], startPoint: .top, endPoint: .bottom)
                .ignoresSafeArea().allowsHitTesting(false)
            if let message = player.errorMessage {
                VStack(spacing: 16) {
                    Text(message).multilineTextAlignment(.center)
                    Button("もう一度試す") { player.retry() }.buttonStyle(.borderedProminent)
                }
                .padding(32).frame(maxWidth: 420)
            } else {
                centerButtons
            }
            VStack(spacing: 4) {
                topBar
                Spacer()
                if !isScrubbing { endButtons }
                if player.errorMessage == nil { SeekBarView(clock: player.clock, isScrubbing: $isScrubbing) }
            }
            .padding(.horizontal, 12).padding(.vertical, 6)
        }
    }

    private var topBar: some View {
        HStack(spacing: 2) {
            icon("chevron.down", "小さくする", action: minimize)
            Text(player.video?.title ?? "").font(.headline).lineLimit(1).frame(maxWidth: .infinity, alignment: .leading)
            AirPlayRoutePickerView().frame(width: 44, height: 44)
            PlayerSettingsMenu().simultaneousGesture(TapGesture().onEnded { interactions += 1 })
            if ScreenRotation.isAvailable { icon("rectangle.landscape.rotate", "画面を回転", fallback: "arrow.up.left.and.arrow.down.right") { ScreenRotation.toggle() } }
            icon("xmark", "閉じる") {
                ScreenRotation.restore()
                player.close()
            }
        }
    }

    private var endButtons: some View {
        HStack(spacing: 8) {
            Spacer()
            if player.repeatsOne {
                icon("repeat.1", "リピートをオフにする") {
                    player.repeatsOne = false
                    interactions += 1
                }
                .foregroundColor(.red)
            }
            icon("forward.end.fill", "次の動画") {
                player.playNext()
                interactions += 1
            }
            .disabled(player.nextVideo == nil)
            .opacity(player.nextVideo == nil ? 0.35 : 1)
        }
    }

    private var centerButtons: some View {
        HStack(spacing: 44) {
            Button { skipByButton(-10) } label: { Image(systemName: "gobackward.10").font(.system(size: 32)).frame(width: 56, height: 56) }
                .accessibilityLabel("10秒戻る")
            ZStack {
                if player.isBuffering {
                    ProgressView().scaleEffect(1.8)
                } else {
                    Button {
                        player.togglePlay()
                        interactions += 1
                    } label: {
                        Image(systemName: player.hasEnded ? "arrow.counterclockwise" : player.isPlaying ? "pause.fill" : "play.fill")
                            .font(.system(size: 46)).frame(width: 72, height: 72)
                    }
                    .accessibilityLabel(player.hasEnded ? "最初から再生" : player.isPlaying ? "一時停止" : "再生")
                }
            }
            .frame(width: 72, height: 72)
            Button { skipByButton(10) } label: { Image(systemName: "goforward.10").font(.system(size: 32)).frame(width: 56, height: 56) }
                .accessibilityLabel("10秒進む")
        }
    }
    private func skipByButton(_ s: Double) {
        player.skip(s)
        interactions += 1
    }

    private func icon(_ name: String, _ label: String, fallback: String? = nil, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: UIImage(systemName: name) == nil ? fallback ?? name : name).font(.system(size: 19, weight: .semibold)).frame(width: 44, height: 44)
        }
        .accessibilityLabel(label)
    }
}

private struct PlayerSettingsMenu: View {
    @EnvironmentObject private var player: PlayerViewModel
    private static let rates: [Float] = [0.5, 0.75, 1, 1.25, 1.5, 2]

    var body: some View {
        Menu {
            if let v = player.video {
                let qualities = StreamQuality.allCases.filter { $0.isUseful(for: v) }
                Menu {
                    Picker("画質", selection: Binding(get: { qualities.contains(player.quality) ? player.quality : .original }, set: { player.setQuality($0) })) {
                        ForEach(qualities) { Text($0.label).tag($0) }
                    }
                } label: { Label("画質", systemImage: "sparkles.tv") }
            }
            if let t = player.tracks {
                if t.audioTracks.count > 1 {
                    Menu {
                        Picker("音声", selection: Binding(get: { player.audio ?? t.audioTracks[0].streamIndex }, set: { player.setAudio($0) })) {
                            ForEach(Array(t.audioTracks.enumerated()), id: \.element.streamIndex) { i, a in Text(a.label(number: i + 1)).tag(a.streamIndex) }
                        }
                    } label: { Label("音声", systemImage: "speaker.wave.2") }
                }
                if !t.subtitleTracks.isEmpty {
                    Menu {
                        Picker("字幕", selection: Binding(get: { player.subtitle }, set: { player.setSubtitle($0) })) {
                            Text("オフ").tag(SubtitleChoice.off)
                            ForEach(Array(t.subtitleTracks.enumerated()), id: \.element.streamIndex) { i, s in
                                Text(s.label(number: i + 1)).tag(s.isText == true ? SubtitleChoice.text(s.streamIndex) : .burn(s.streamIndex))
                            }
                        }
                    } label: { Label("字幕", systemImage: "captions.bubble") }
                }
            }
            Menu {
                Picker("再生速度", selection: Binding(get: { player.rate }, set: { player.setRate($0) })) {
                    ForEach(Self.rates, id: \.self) { Text($0 == 1 ? "標準" : "\(String(format: "%g", $0))倍").tag($0) }
                }
            } label: { Label("再生速度", systemImage: "speedometer") }
            Toggle(isOn: $player.repeatsOne) { Label("リピート再生", systemImage: "repeat.1") }
            Toggle(isOn: $player.autoplaysNext) { Label("次の動画を自動再生", systemImage: "forward.end") }
        } label: {
            Image(systemName: "gearshape.fill").font(.system(size: 19, weight: .semibold)).frame(width: 44, height: 44)
        }
        .accessibilityLabel("再生の設定")
    }
}

private struct SeekBarView: View {
    @EnvironmentObject private var player: PlayerViewModel
    @ObservedObject var clock: PlaybackClock
    @Binding var isScrubbing: Bool
    @State private var target = 0.0

    var body: some View {
        HStack(spacing: 10) {
            Text(timeLabel(shown))
            GeometryReader { g in
                let x = clock.duration > 0 ? g.size.width * min(shown / clock.duration, 1) : 0
                ZStack(alignment: .leading) {
                    Capsule().fill(.white.opacity(0.35)).frame(height: 4)
                    Capsule().fill(.red).frame(width: x, height: 4)
                    Circle().fill(.red).frame(width: 16, height: 16).scaleEffect(isScrubbing ? 1.4 : 1).offset(x: x - 8)
                }
                .frame(maxHeight: .infinity)
                .overlay(alignment: .topLeading) { if isScrubbing { preview.offset(x: min(max(x - 80, -50), g.size.width - 110), y: -118) } }
                .contentShape(Rectangle())
                .gesture(DragGesture(minimumDistance: 0).onChanged { v in
                    isScrubbing = true
                    target = clock.duration * min(max(v.location.x / g.size.width, 0), 1)
                }.onEnded { _ in
                    player.seek(to: target)
                    isScrubbing = false
                })
            }
            .frame(height: 44)
            Text(timeLabel(clock.duration))
        }
        .font(.caption.monospacedDigit())
        .accessibilityElement(children: .ignore)
        .accessibilityLabel("再生位置")
        .accessibilityValue("\(timeLabel(shown))、全体 \(timeLabel(clock.duration))")
        .accessibilityAdjustableAction { player.skip($0 == .increment ? 10 : -10) }
    }
    private var shown: Double { isScrubbing ? target : clock.position }

    private var preview: some View {
        VStack(spacing: 4) {
            if let tile = player.sprite?.tile(at: target) {
                Image(uiImage: tile).resizable().scaledToFit().frame(width: 160, height: 90).background(.black).clipShape(RoundedRectangle(cornerRadius: 6))
            }
            Text(timeLabel(target)).font(.subheadline.bold().monospacedDigit())
        }
        .frame(width: 160, height: 118, alignment: .bottom)
    }
}
