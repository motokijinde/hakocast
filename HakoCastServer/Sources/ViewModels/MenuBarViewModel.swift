import AppKit
import Combine

@MainActor
final class MenuBarViewModel: ObservableObject {
    @Published private(set) var status: CoreStatus?
    @Published private(set) var startupError: String?
    @Published private(set) var servingError: String?  // 起動時に配信を始められなかった理由
    @Published private(set) var isBusy = false
    @Published private(set) var launchAtLogin = LaunchAtLoginManager.isEnabled
    @Published private(set) var launchNeedsApproval = LaunchAtLoginManager.needsApproval
    @Published var preventsSleep = UserDefaults.standard.object(forKey: Key.preventsSleep) as? Bool ?? true {
        didSet {
            UserDefaults.standard.set(preventsSleep, forKey: Key.preventsSleep)
            updateSleepPrevention()
        }
    }

    private enum Key {
        static let preventsSleep = "preventsSleep"
        static let serving = "serving"  // 前回終了時に配信していたか。初回は OFF から始める
        static let port = "port"
    }
    private let core = CoreEngineBridge()
    private let sleepPreventer = SleepPreventer()

    var isServing: Bool { status?.serving ?? false }

    private var menuObserver: AnyCancellable?

    init() {
        // メニューを開くたびに、視聴中の台数などを最新にする
        menuObserver = NotificationCenter.default.publisher(for: NSMenu.didBeginTrackingNotification).sink { [weak self] _ in
            Task { @MainActor in
                self?.updateLaunchAtLogin()
                await self?.refresh()
            }
        }
        Task { await open() }
    }

    private func open() async {
        guard let ffmpeg = FFmpegLocator.find("ffmpeg"), let ffprobe = FFmpegLocator.find("ffprobe") else {
            startupError = "ffmpeg が見つかりません"
            return
        }
        let name = "HakoCast Server"
        var data = URL.applicationSupportDirectory.appending(path: name)
        var cache = URL.cachesDirectory.appending(path: name)
        #if DEBUG
        // 起動引数 `-testDirectory <パス>` で、普段のデータに触れずに動作確認できる
        if let dir = UserDefaults.standard.string(forKey: "testDirectory") {
            data = URL(filePath: dir).appending(path: "data")
            cache = URL(filePath: dir).appending(path: "cache")
        }
        #endif
        do {
            try await core.open(dataDirectory: data, cacheDirectory: cache, ffmpeg: ffmpeg, ffprobe: ffprobe)
        } catch {
            if NSRunningApplication.runningApplications(withBundleIdentifier: Bundle.main.bundleIdentifier ?? "").count > 1 {
                quitAsDuplicate()
                return
            }
            startupError = error.localizedDescription
            return
        }
        if UserDefaults.standard.bool(forKey: Key.serving) {
            do { try await startServing() } catch { servingError = error.localizedDescription }
        }
        await refresh()
    }

    /// メニューバーに同じアイコンが2つ並ばないよう、後から起動したほうを終了する
    private func quitAsDuplicate() {
        let alert = NSAlert()
        alert.messageText = "HakoCast Server はすでに起動しています"
        alert.informativeText = "メニューバーの箱のアイコンから操作できます。"
        NSApp.activate(ignoringOtherApps: true)
        alert.runModal()
        exit(0)  // 片付けるものはない。ここで terminate を呼ぶと、shutdown() を待ったまま止まる
    }

    /// 終了前に呼ぶ
    func shutdown() async {
        await core.close()
        sleepPreventer.set(false)
    }

    func refresh() async {
        if let s = try? await core.status(), s != status { status = s }
        updateSleepPrevention()
    }

    /// 画面が表示されている間だけ状態を更新し続ける
    func keepRefreshing() async {
        updateLaunchAtLogin()
        while !Task.isCancelled {
            await refresh()
            try? await Task.sleep(for: .seconds(1))
        }
    }

    func setServing(_ on: Bool) {
        guard on || confirmsStop("配信をオフにしますか？", button: "オフにする") else { return }
        servingError = nil
        perform {
            if on { try await self.startServing() } else { try await self.core.stop() }
            UserDefaults.standard.set(on, forKey: Key.serving)
        }
    }
    private func startServing() async throws {
        let saved = UserDefaults.standard.integer(forKey: Key.port)
        // ペアリング済みの端末がつながりやすいよう、毎回同じポートを使う
        UserDefaults.standard.set(try await core.start(port: saved > 0 ? saved : 8777), forKey: Key.port)
    }

    func chooseFolders() {
        let panel = NSOpenPanel()
        panel.canChooseDirectories = true
        panel.canChooseFiles = false
        panel.allowsMultipleSelection = true
        panel.prompt = "追加"
        panel.message = "動画が入っているフォルダを選んでください"
        NSApp.activate(ignoringOtherApps: true)
        guard panel.runModal() == .OK else { return }
        addFolders(panel.urls)
    }
    func addFolders(_ urls: [URL]) {
        perform {
            var errors: [String] = []
            for url in urls {
                do { try await self.core.addFolder(url.path) } catch { errors.append("「\(url.lastPathComponent)」：\(error.localizedDescription)") }
            }
            if !errors.isEmpty { throw CoreError(errorDescription: errors.joined(separator: "\n")) }
        }
    }
    func removeFolder(_ id: Int64) { perform { try await self.core.removeFolder(id) } }
    func rescan() { perform { try await self.core.rescanAll() } }
    func rotateToken() { perform { try await self.core.rotateToken() } }

    func setLaunchAtLogin(_ on: Bool) {
        do { try LaunchAtLoginManager.set(on) } catch { showError("自動起動を変更できませんでした。\n\(error.localizedDescription)") }
        updateLaunchAtLogin()
    }

    /// TV 向けの番号を表示し直す。失敗したら nil
    func openTvPairing() async -> String? {
        let code = try? await core.openPairing()
        await refresh()
        return code
    }
    func closeTvPairing() async {
        try? await core.closePairing()
        await refresh()
    }

    /// ペアリング用の URL。配信中だけ作れる
    func pairingURL(host: String) -> String? {
        guard let s = status, s.serving else { return nil }
        return QrCodeGenerator.pairingURL(serverId: s.serverId, host: host, port: s.port, token: s.token)
    }

    private func updateLaunchAtLogin() {
        launchAtLogin = LaunchAtLoginManager.isEnabled
        launchNeedsApproval = LaunchAtLoginManager.needsApproval
    }
    private func updateSleepPrevention() { sleepPreventer.set(preventsSleep && isServing) }

    private func perform(_ action: @escaping () async throws -> Void) {
        Task {
            isBusy = true
            var failure: Error?
            do { try await action() } catch { failure = error }
            await refresh()
            isBusy = false
            if let failure { showError(failure.localizedDescription) }
        }
    }

    /// 視聴中の端末があるときだけ、配信を止めてよいか確認する
    func confirmsStop(_ question: String, button: String) -> Bool {
        guard let n = status?.activeSessions, n > 0 else { return true }
        let alert = NSAlert()
        alert.messageText = "\(n)台で視聴中です。\(question)"
        alert.informativeText = "再生中の動画も止まります。"
        alert.addButton(withTitle: button)
        alert.addButton(withTitle: "キャンセル")
        NSApp.activate(ignoringOtherApps: true)
        return alert.runModal() == .alertFirstButtonReturn
    }

    // メニューは操作すると閉じるため、ダイアログで知らせる
    private func showError(_ message: String) {
        let alert = NSAlert()
        alert.alertStyle = .warning
        alert.messageText = "操作を完了できませんでした"
        alert.informativeText = message
        NSApp.activate(ignoringOtherApps: true)
        alert.runModal()
    }
}
