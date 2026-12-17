import SwiftUI

@main
struct HakoCastApp: App {
    @UIApplicationDelegateAdaptor private var delegate: AppDelegate
    @StateObject private var app = AppModel()

    var body: some Scene {
        WindowGroup {
            RootView()
                .environmentObject(app)
                .environmentObject(app.store)
                .environmentObject(app.api)
                .environmentObject(app.home)
                .environmentObject(app.library)
                .environmentObject(app.player)
                .preferredColorScheme(.dark)
                .onOpenURL { app.receive($0) }
        }
    }
}

final class AppDelegate: NSObject, UIApplicationDelegate {
    // 回転ボタンで横向きにしている間は、ホーム画面から戻ったときも横向きを保つ
    func application(_ application: UIApplication, supportedInterfaceOrientationsFor window: UIWindow?) -> UIInterfaceOrientationMask {
        if ScreenRotation.isForced { return .landscape }
        return UIDevice.current.userInterfaceIdiom == .pad ? .all : .allButUpsideDown
    }
}

/// アプリ全体で共有するものと、ペアリングの流れ
@MainActor
final class AppModel: ObservableObject {
    enum Tab { case home, library, settings }
    enum PairingState: Equatable { case idle, confirming(ServerConfig), connecting, failed(String) }

    @Published var tab = Tab.home
    @Published var pairing = PairingState.idle
    private var connecting: Task<Void, Never>?
    let store: ServerConfigStore
    let api: MediaApiClient
    let home: HomeViewModel
    let library: LibraryViewModel
    let player: PlayerViewModel

    init() {
        store = ServerConfigStore()
        api = MediaApiClient(store: store)
        home = HomeViewModel(api: api)
        library = LibraryViewModel()
        player = PlayerViewModel(api: api)
    }

    /// QR コードを読み取ったとき、または hakocast:// の URL が開かれたとき。必ず確認を取ってから登録する
    func receive(_ url: URL) {
        guard pairing != .connecting else { return }
        pairing = ServerConfig(pairingURL: url).map { .confirming($0) } ?? .failed("HakoCast Server の QR コードではありません。")
    }

    func pair(_ c: ServerConfig) {
        pairing = .connecting
        connecting = Task {
            do {
                try await api.verify(c)
                if Task.isCancelled { return }
                unpair()
                store.save(c)
                pairing = .idle
                await home.load()  // ホームを表示したままだと、自動では読み込まれない
            } catch ApiError.unauthorized {
                if !Task.isCancelled { pairing = .failed("この QR コードは使えません。PC に表示されている最新の QR コードを読み取ってください。") }
            } catch { if !Task.isCancelled { pairing = .failed(error.localizedDescription) } }
        }
    }
    func cancelPairing() {
        connecting?.cancel()
        pairing = .idle
    }

    func unpair() {
        player.close()
        store.clear()
        api.forgetImages()
        home.reset()
        library.location = nil
        tab = .home
    }

    func showFolder(_ f: RootFolder) {
        library.location = FolderLocation(rootId: f.id, rootName: f.name)
        tab = .library
    }
}
