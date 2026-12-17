import AVFoundation
import Combine
import MediaPlayer
import UIKit

/// 再生位置。頻繁に変わるため、メニューなど他の画面を巻き込まないよう分けている
@MainActor
final class PlaybackClock: ObservableObject {
    @Published var position = 0.0
    @Published var duration = 0.0
}

@MainActor
final class PlayerViewModel: NSObject, ObservableObject {
    enum Presentation { case hidden, full, mini }

    @Published private(set) var video: VideoItem?
    @Published private(set) var presentation = Presentation.hidden
    @Published private(set) var isPlaying = false  // ユーザーが再生を望んでいるか。読み込み待ちの間も true
    @Published private(set) var isBuffering = false
    @Published private(set) var hasEnded = false
    @Published private(set) var errorMessage: String?
    @Published private(set) var tracks: VideoTracks?
    @Published private(set) var sprite: SpriteSheet?
    @Published private(set) var isExternal = false
    @Published private(set) var quality = StreamQuality(rawValue: UserDefaults.standard.string(forKey: "quality") ?? "") ?? .original
    @Published private(set) var audio: Int?
    @Published private(set) var subtitle = SubtitleChoice.off
    @Published private(set) var rate: Float = 1
    @Published private(set) var isBoosting = false
    @Published private(set) var nextVideo: VideoItem? {  // 同じフォルダの次の動画
        didSet { MPRemoteCommandCenter.shared().nextTrackCommand.isEnabled = nextVideo != nil }
    }
    @Published var repeatsOne = false
    @Published var autoplaysNext = UserDefaults.standard.object(forKey: "autoplaysNext") as? Bool ?? true {
        didSet { UserDefaults.standard.set(autoplaysNext, forKey: "autoplaysNext") }
    }
    /// 視聴位置が保存されるたびに変わる（再生中の定期的な保存を除く）。一覧の更新に使う
    @Published private(set) var historyVersion = 0

    @Published var backgroundMode = BackgroundMode(rawValue: UserDefaults.standard.string(forKey: "backgroundMode") ?? "") ?? .pictureInPicture {
        didSet { UserDefaults.standard.set(backgroundMode.rawValue, forKey: "backgroundMode") }
    }

    let player = AVPlayer()
    let clock = PlaybackClock()
    private let api: MediaApiClient
    private var session: StreamSession?
    private var previousTracks: VideoTracks?  // 次の動画へ進んだとき、音声と字幕の選択を引き継ぐために使う
    private var loading: Task<Void, Never>?
    private var extras: Task<Void, Never>?
    private var nextSearch: Task<Void, Never>?
    private var isNextKnown = false      // 次の動画の有無を確認できた
    private var isRepeating = false      // リピートの2周目以降
    private var pausedBySystemAt = Date.distantPast
    private var resumesAfterInterruption = false
    private var artwork: MPMediaItemArtwork?  // ロック画面や AirPlay のメニューに出す画像
    private var isReady = false          // 開始位置への移動まで終わり、再生位置を信用できる状態
    private var seekTarget: Double?      // 移動中の目的地
    private var seekCount = 0
    private var recoveries = 0
    private var recoveredAt = 0.0
    private var waitingSince: Date?
    private var isSessionLost = false    // サーバーが 404 を返した。先読み分を再生し終えたら作り直す
    private var lastSaved = Date.distantPast
    private var lastProbed = Date.distantPast
    private var itemObservers: Set<AnyCancellable> = []
    private var observers: Set<AnyCancellable> = []

    init(api: MediaApiClient) {
        self.api = api
        super.init()
        player.allowsExternalPlayback = true
        player.usesExternalPlaybackWhileExternalScreenIsActive = true
        player.appliesMediaSelectionCriteriaAutomatically = false  // 字幕はアプリ側で選ぶ
        player.audiovisualBackgroundPlaybackPolicy = .continuesIfPossible
        player.addPeriodicTimeObserver(forInterval: CMTime(value: 1, timescale: 4), queue: .main) { [weak self] _ in
            MainActor.assumeIsolated { self?.tick() }
        }
        player.publisher(for: \.timeControlStatus).receive(on: DispatchQueue.main).sink { [weak self] _ in self?.statusChanged() }.store(in: &observers)
        player.publisher(for: \.isExternalPlaybackActive).receive(on: DispatchQueue.main).sink { [weak self] in self?.isExternal = $0 }.store(in: &observers)
        Timer.publish(every: 1, on: .main, in: .common).autoconnect().sink { [weak self] _ in self?.watch() }.store(in: &observers)
        NotificationCenter.default.publisher(for: UIApplication.didEnterBackgroundNotification)
            .sink { [weak self] _ in
                guard let self else { return }
                if backgroundMode == .stop, isPlaying, !isExternal { pause() }  // テレビで再生中なら止めない
                saveInBackground()
            }.store(in: &observers)
        NotificationCenter.default.publisher(for: AVAudioSession.interruptionNotification).receive(on: DispatchQueue.main)
            .sink { [weak self] in self?.interrupted($0) }.store(in: &observers)
        registerRemoteCommands()
    }

    // MARK: - 開始と終了

    func open(_ v: VideoItem) {
        if video?.id == v.id, errorMessage == nil {
            presentation = .full
            return
        }
        presentation = .full
        (audio, subtitle, rate) = (nil, .off, 1)
        start(v, inheriting: nil)
    }

    /// 全画面・ミニプレイヤーの状態と再生速度はそのままで、次の動画へ進む
    func playNext() {
        if let v = nextVideo { start(v, inheriting: tracks) }
    }

    private func start(_ v: VideoItem, inheriting old: VideoTracks?) {
        saveProgress()
        extras?.cancel()
        nextSearch?.cancel()
        (isNextKnown, isRepeating, resumesAfterInterruption) = (false, false, false)
        video = v
        previousTracks = old
        (tracks, sprite, nextVideo, artwork, recoveries) = (nil, nil, nil, nil, 0)
        clock.position = 0
        clock.duration = v.durationSec
        isPlaying = true
        try? AVAudioSession.sharedInstance().setCategory(.playback, mode: .moviePlayback)
        try? AVAudioSession.sharedInstance().setActive(true)
        load(at: nil)
        nextSearch = Task { await findNext(after: v) }
        extras = Task {
            let image = await api.thumbnail(v)
            if Task.isCancelled { return }
            if let image {
                artwork = MPMediaItemArtwork(boundsSize: image.size) { @Sendable _ in image }
                updateNowPlaying()
            }
            let s = await api.sprite(v)
            if !Task.isCancelled { sprite = s }
        }
    }

    private func findNext(after v: VideoItem) async {
        for attempt in 0..<3 {
            if attempt > 0 { try? await Task.sleep(nanoseconds: 2_000_000_000) }
            let page = try? await api.browse(root: v.rootId, dir: v.dir, query: "")
            if Task.isCancelled { return }
            guard let videos = page?.videos else { continue }
            if let i = videos.firstIndex(where: { $0.id == v.id }), i + 1 < videos.count { nextVideo = videos[i + 1] }
            isNextKnown = true
            return
        }
    }

    /// 再生が終わったとき。次の動画をまだ確認できていなければ、確認できるまで待つ
    private func advance() {
        if isNextKnown { return playNext() }
        guard let v = video else { return }
        let search = nextSearch
        let task = Task {
            await search?.value
            if !isNextKnown, video?.id == v.id { await findNext(after: v) }
            if hasEnded, autoplaysNext, video?.id == v.id { playNext() }
        }
        keepAlive { await task.value }
    }

    func close() {
        saveProgress()
        loading?.cancel()
        extras?.cancel()
        nextSearch?.cancel()
        resumesAfterInterruption = false
        unload()
        let old = session
        session = nil
        video = nil
        presentation = .hidden
        isPlaying = false
        MPNowPlayingInfoCenter.default().nowPlayingInfo = nil
        try? AVAudioSession.sharedInstance().setActive(false, options: .notifyOthersOnDeactivation)
        if let old { Task { await api.deleteSession(old.sessionId) } }
    }

    func minimize() {
        presentation = .mini
        saveProgress()
    }
    func expand() { presentation = .full }

    func retry() {
        recoveries = 0
        isPlaying = true
        load(at: tracks == nil ? nil : clock.position)
    }

    /// keepsItem なら、次の映像に差し替えるまで今の映像を残す。空にするとピクチャ・イン・ピクチャが閉じてしまう
    private func unload(keepsItem: Bool = false) {
        itemObservers = []
        seekCount += 1  // 途中のシークが終わっても、再生を始めさせない
        if keepsItem { player.pause() } else { player.replaceCurrentItem(with: nil) }
        (isReady, hasEnded, seekTarget, waitingSince, errorMessage, isSessionLost) = (false, false, nil, nil, nil, false)
    }

    /// 新しい再生セッションを作って読み込む。position が nil なら、サーバーに保存された位置から
    private func load(at position: Double?) {
        guard let v = video else { return }
        let previous = loading
        previous?.cancel()
        unload(keepsItem: true)
        isBuffering = true
        if let position { clock.position = position }
        loading = Task {
            await previous?.value  // 前の読み込みが作ったセッションを、確実に片付けてから始める
            // 同時変換数の上限にかからないよう、先に古いセッションを終える
            if let old = session {
                session = nil
                await api.deleteSession(old.sessionId)
            }
            if Task.isCancelled { return }
            do {
                var start = position ?? 0
                if tracks == nil {
                    let t = try await api.tracks(v.id)
                    if Task.isCancelled { return }
                    tracks = t
                    inheritSelection(in: t)
                    if position == nil { start = t.resumePosition }
                }
                clock.position = start
                let s = try await api.createSession(v.id, quality: quality, audio: audio, burnSubtitle: subtitle.burnIndex, start: start)
                if Task.isCancelled { return await api.deleteSession(s.sessionId) }
                session = s
                guard let url = api.url(s.streamUrl) else { throw ApiError.notPaired }
                let item = AVPlayerItem(url: url)
                observe(item)
                player.replaceCurrentItem(with: item)
                waitingSince = Date()
                if start > 0 { _ = await player.seek(to: time(start), toleranceBefore: .zero, toleranceAfter: .zero) }
                if Task.isCancelled { return }
                isReady = true
                if isPlaying { player.rate = effectiveRate }
                await selectTextSubtitle(in: item)
                updateNowPlaying()
            } catch {
                if !Task.isCancelled { fail(error.localizedDescription) }
            }
        }
        // バックグラウンドでは音が途切れるとアプリが止められるため、次の再生が始まるまで猶予をもらう
        keepAlive { [loading] in
            await loading?.value
            try? await Task.sleep(nanoseconds: 5_000_000_000)
        }
    }

    /// 前の動画と同じ構成のトラックがあれば選択を引き継ぎ、なければ初期状態に戻す
    private func inheritSelection(in new: VideoTracks) {
        guard let old = previousTracks else { return }
        previousTracks = nil
        func isSame(_ index: Int, _ a: [TrackInfo], _ b: [TrackInfo]) -> Bool {
            guard let x = a.first(where: { $0.streamIndex == index }), let y = b.first(where: { $0.streamIndex == index }) else { return false }
            return x.language == y.language && x.isText == y.isText
        }
        if let a = audio, !isSame(a, old.audioTracks, new.audioTracks) { audio = nil }
        switch subtitle {
        case .off: break
        case .text(let i), .burn(let i): if !isSame(i, old.subtitleTracks, new.subtitleTracks) { subtitle = .off }
        }
    }

    private func observe(_ item: AVPlayerItem) {
        item.publisher(for: \.status).receive(on: DispatchQueue.main).sink { [weak self] in
            if $0 == .failed { self?.recover() }
        }.store(in: &itemObservers)
        let center = NotificationCenter.default
        center.publisher(for: .AVPlayerItemFailedToPlayToEndTime, object: item).receive(on: DispatchQueue.main)
            .sink { [weak self] _ in self?.recover() }.store(in: &itemObservers)
        center.publisher(for: .AVPlayerItemNewErrorLogEntry, object: item).receive(on: DispatchQueue.main).sink { [weak self, weak item] _ in
            // -12938 は HTTP 404
            if item?.errorLog()?.events.last?.errorStatusCode == -12938 { self?.isSessionLost = true }
        }.store(in: &itemObservers)
        center.publisher(for: .AVPlayerItemDidPlayToEndTime, object: item).receive(on: DispatchQueue.main).sink { [weak self] _ in
            guard let self else { return }
            hasEnded = true
            clock.position = clock.duration
            if repeatsOne {
                saveProgress()  // 視聴済みとして記録する
                isRepeating = true
                isPlaying = true
                return seek(to: 0)
            }
            isPlaying = false
            saveProgress()
            updateNowPlaying()
            if autoplaysNext { advance() }
        }.store(in: &itemObservers)
    }

    /// セッションが失われた場合（サーバーの再起動など）に、現在位置から作り直す
    private func recover() {
        guard video != nil, errorMessage == nil else { return }
        guard recoveries < 2 else { return fail("再生を続けられませんでした。") }
        recoveries += 1
        recoveredAt = position
        load(at: position)
    }

    private func fail(_ message: String) {
        unload()
        isBuffering = false
        isPlaying = false
        errorMessage = message
    }

    // MARK: - 操作

    func togglePlay() { isPlaying ? pause() : play() }

    func play() {
        guard video != nil else { return }
        if errorMessage != nil { return retry() }
        isPlaying = true
        if hasEnded { seek(to: 0) }
        if isReady { player.rate = effectiveRate }
        updateNowPlaying()
    }

    func pause() {
        isPlaying = false
        resumesAfterInterruption = false
        player.pause()
        saveProgress()
        updateNowPlaying()
    }

    func seek(to seconds: Double) {
        guard isReady, let item = player.currentItem else { return }
        let target = min(max(seconds, 0), max(clock.duration - 1, 0))
        seekCount += 1
        let n = seekCount
        seekTarget = target
        hasEnded = false
        waitingSince = Date()
        clock.position = target
        Task {
            _ = await player.seek(to: time(target), toleranceBefore: .zero, toleranceAfter: .zero)
            guard n == seekCount, item === player.currentItem else { return }  // 続けて移動した場合は、最後の1回だけ処理する
            seekTarget = nil
            if isPlaying, player.rate == 0 { player.rate = effectiveRate }
            saveProgress()
            updateNowPlaying()
        }
    }
    func skip(_ seconds: Double) { seek(to: position + seconds) }

    func setRate(_ r: Float) {
        rate = r
        applyRate()
    }
    func setBoosting(_ on: Bool) {
        isBoosting = on && isPlaying
        applyRate()
    }
    private var effectiveRate: Float { isBoosting ? 2 : rate }
    private func applyRate() {
        if isPlaying, isReady { player.rate = effectiveRate }
        updateNowPlaying()
    }

    func setQuality(_ q: StreamQuality) {
        guard q != quality else { return }
        quality = q
        UserDefaults.standard.set(q.rawValue, forKey: "quality")
        reload()
    }
    func setAudio(_ index: Int) {
        guard index != audio ?? tracks?.audioTracks.first?.streamIndex else { return }
        audio = index
        reload()
    }
    func setSubtitle(_ s: SubtitleChoice) {
        guard s != subtitle else { return }
        let needsSession = s.burnIndex != subtitle.burnIndex
        subtitle = s
        if needsSession { reload() } else if let item = player.currentItem { Task { await selectTextSubtitle(in: item) } }
    }
    private func reload() {
        recoveries = 0
        load(at: position)
    }

    private func selectTextSubtitle(in item: AVPlayerItem) async {
        guard let group = try? await item.asset.loadMediaSelectionGroup(for: .legible) else { return }
        var option: AVMediaSelectionOption?
        if case .text(let index) = subtitle, let n = tracks?.subtitleTracks.filter({ $0.isText == true }).firstIndex(where: { $0.streamIndex == index }) {
            // プレイリストには、トラック一覧と同じ順でテキスト字幕が並ぶ
            let options = group.options
            if options.indices.contains(n) { option = options[n] }
        }
        item.select(option, in: group)
    }

    // MARK: - 状態の監視

    private var position: Double { seekTarget ?? clock.position }
    private func time(_ s: Double) -> CMTime { CMTime(seconds: s, preferredTimescale: 600) }

    private func tick() {
        guard isReady, seekTarget == nil, !hasEnded else { return }
        let t = player.currentTime().seconds
        if t.isFinite { clock.position = min(t, clock.duration) }
    }

    private func statusChanged() {
        guard isReady else { return }
        let s = player.timeControlStatus  // 通知は遅れて届くため、現在の値を見る
        isBuffering = s == .waitingToPlayAtSpecifiedRate
        waitingSince = s == .waitingToPlayAtSpecifiedRate ? (waitingSince ?? Date()) : nil
        // 電話の着信やイヤホンの取り外しなど、システムが一時停止した場合。シーク中の停止は含めない
        if s == .paused, isPlaying, seekTarget == nil, !hasEnded {
            isPlaying = false
            pausedBySystemAt = Date()
            saveProgress()
            updateNowPlaying()
        }
        // ピクチャ・イン・ピクチャの再生ボタンは、AVPlayer を直接動かす
        if s != .paused, !isPlaying {
            isPlaying = true
            hasEnded = false
            player.rate = effectiveRate
            updateNowPlaying()
        }
    }

    /// 電話の着信などで中断されたら、終わったあとに再生を再開する
    private func interrupted(_ n: Notification) {
        guard let type = (n.userInfo?[AVAudioSessionInterruptionTypeKey] as? UInt).flatMap(AVAudioSession.InterruptionType.init) else { return }
        if type == .began {
            // システムによる一時停止が、この通知より先に届いていることもある
            resumesAfterInterruption = isPlaying || Date().timeIntervalSince(pausedBySystemAt) < 1
        } else if resumesAfterInterruption {
            resumesAfterInterruption = false
            let options = AVAudioSession.InterruptionOptions(rawValue: n.userInfo?[AVAudioSessionInterruptionOptionKey] as? UInt ?? 0)
            guard options.contains(.shouldResume), !isPlaying else { return }
            try? AVAudioSession.sharedInstance().setActive(true)
            play()
        }
    }

    private func watch() {
        guard video != nil, isPlaying else { return }
        if let w = waitingSince, player.timeControlStatus != .playing, Date().timeIntervalSince(w) > (isSessionLost ? 1 : 25) { return recover() }
        if recoveries > 0, position > recoveredAt + 20 { recoveries = 0 }
        if player.timeControlStatus == .playing, Date().timeIntervalSince(lastSaved) >= 8 { saveProgress(updatesLists: false) }
        if isReady, Date().timeIntervalSince(lastProbed) >= 3 { stopIfServingStopped() }
    }

    /// PC の配信が止まったら、先読み分が残っていても再生を止める
    private func stopIfServingStopped() {
        guard let config = api.store.config, let item = player.currentItem else { return }
        lastProbed = Date()
        Task {
            guard await ServingProbe.isRefused(config), item === player.currentItem, isReady, isPlaying else { return }
            fail("PC からの配信が停止しました。HakoCast Server の配信をオンにすると、続きから再生できます。")
        }
    }

    // MARK: - 視聴位置の保存

    private var progressToSave: (id: Int64, position: Double)? {
        guard let v = video, isReady else { return nil }
        if isRepeating, repeatsOne { return nil }  // 視聴済みの記録を、繰り返しの途中の位置で上書きしない
        return (v.id, position)
    }
    private var saving: Task<Void, Never>?

    @discardableResult
    private func saveProgress(updatesLists: Bool = true) -> Task<Void, Never>? {
        guard let p = progressToSave else { return nil }
        lastSaved = Date()
        let previous = saving
        let task = Task {
            await previous?.value  // 古い位置が後から届いて上書きしないよう、順番に送る
            await api.saveProgress(p.id, p.position)
            if updatesLists { historyVersion += 1 }
        }
        saving = task
        return task
    }
    private func saveInBackground() {
        guard let task = saveProgress() else { return }
        keepAlive { await task.value }
    }
    private func keepAlive(_ work: @escaping @MainActor () async -> Void) {
        let app = UIApplication.shared
        var id = UIBackgroundTaskIdentifier.invalid
        let end = {
            if id != .invalid { app.endBackgroundTask(id) }
            id = .invalid
        }
        id = app.beginBackgroundTask { end() }
        Task {
            await work()
            end()
        }
    }

    // MARK: - ロック画面・コントロールセンター

    private func registerRemoteCommands() {
        let c = MPRemoteCommandCenter.shared()
        func add(_ command: MPRemoteCommand, _ action: @escaping @MainActor (PlayerViewModel, MPRemoteCommandEvent) -> Void) {
            command.addTarget { [weak self] event in
                guard let self else { return .commandFailed }
                Task { @MainActor in action(self, event) }
                return .success
            }
        }
        c.skipForwardCommand.preferredIntervals = [10]
        c.skipBackwardCommand.preferredIntervals = [10]
        add(c.playCommand) { p, _ in p.play() }
        add(c.pauseCommand) { p, _ in p.pause() }
        add(c.togglePlayPauseCommand) { p, _ in p.togglePlay() }
        add(c.skipForwardCommand) { p, _ in p.skip(10) }
        add(c.skipBackwardCommand) { p, _ in p.skip(-10) }
        add(c.nextTrackCommand) { p, _ in p.playNext() }
        c.nextTrackCommand.isEnabled = false
        add(c.changePlaybackPositionCommand) { p, e in
            if let e = e as? MPChangePlaybackPositionCommandEvent { p.seek(to: e.positionTime) }
        }
    }

    private func updateNowPlaying() {
        guard let v = video else { return }
        var info: [String: Any] = [
            MPMediaItemPropertyTitle: v.title,
            MPMediaItemPropertyPlaybackDuration: clock.duration,
            MPNowPlayingInfoPropertyElapsedPlaybackTime: position,
            MPNowPlayingInfoPropertyPlaybackRate: isPlaying ? effectiveRate : 0,
        ]
        info[MPMediaItemPropertyArtwork] = artwork
        MPNowPlayingInfoCenter.default().nowPlayingInfo = info
    }
}
