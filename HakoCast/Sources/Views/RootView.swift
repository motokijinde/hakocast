import SwiftUI

struct RootView: View {
    @EnvironmentObject private var app: AppModel
    @EnvironmentObject private var store: ServerConfigStore
    @EnvironmentObject private var player: PlayerViewModel

    var body: some View {
        ZStack {
            if store.config == nil {
                PairingView()
            } else {
                TabView(selection: $app.tab) {
                    HomeView().tabItem { Label("ホーム", systemImage: "house.fill") }.tag(AppModel.Tab.home)
                    LibraryView().tabItem { Label("ライブラリ", systemImage: "folder.fill") }.tag(AppModel.Tab.library)
                    SettingsView().tabItem { Label("設定", systemImage: "gearshape.fill") }.tag(AppModel.Tab.settings)
                }
                .accessibilityHidden(player.presentation == .full)
            }
            if player.presentation != .hidden { PlayerContainerView() }
            if app.pairing == .connecting { ConnectingView() }
        }
        .alert(title, isPresented: Binding(get: { isAsking }, set: { if !$0, isAsking { app.pairing = .idle } }), presenting: app.pairing) { state in
            if case .confirming(let c) = state {
                Button("接続する") { app.pair(c) }
                Button("キャンセル", role: .cancel) {}
            } else {
                Button("OK", role: .cancel) {}
            }
        } message: { state in
            switch state {
            case .confirming(let c): Text("接続先：\(c.host)\n自分の PC に表示した QR コードを読み取った場合だけ、接続してください。")
            case .failed(let message): Text(message)
            default: EmptyView()
            }
        }
    }

    private var isAsking: Bool {
        switch app.pairing {
        case .confirming, .failed: return true
        case .idle, .connecting: return false
        }
    }
    private var title: String {
        if case .failed = app.pairing { return "ペアリングできませんでした" }
        return "この PC に接続しますか？"
    }
}

private struct ConnectingView: View {
    @EnvironmentObject private var app: AppModel

    var body: some View {
        ZStack {
            Color.black.opacity(0.6).ignoresSafeArea()
            VStack(spacing: 12) {
                ProgressView()
                Text("接続しています…").font(.headline)
                Text("ローカルネットワークの使用を求められたら、許可してください。").font(.footnote).foregroundColor(.secondary).multilineTextAlignment(.center)
                Button("キャンセル") { app.cancelPairing() }.buttonStyle(.bordered)
            }
            .padding(24).frame(maxWidth: 300)
            .background(.regularMaterial, in: RoundedRectangle(cornerRadius: 16))
        }
    }
}

struct SettingsView: View {
    @EnvironmentObject private var app: AppModel
    @EnvironmentObject private var store: ServerConfigStore
    @EnvironmentObject private var player: PlayerViewModel
    @State private var scans = false
    @State private var confirms = false

    var body: some View {
        NavigationView {
            List {
                Section("接続中の PC") {
                    if let c = store.config {
                        HStack { Text("アドレス"); Spacer(); Text(verbatim: "\(c.host):\(c.port)").foregroundColor(.secondary) }
                    }
                    Button("QR コードを読み取り直す") { scans = true }
                    Button("ペアリングを解除", role: .destructive) { confirms = true }
                        .confirmationDialog("この PC とのペアリングを解除しますか？", isPresented: $confirms, titleVisibility: .visible) {
                            Button("解除する", role: .destructive) { app.unpair() }
                        }
                }
                Section {
                    Picker("動作", selection: $player.backgroundMode) { ForEach(BackgroundMode.allCases) { Text($0.label).tag($0) } }
                        .pickerStyle(.inline).labelsHidden()
                } header: {
                    Text("バックグラウンド再生")
                } footer: {
                    Text("ホーム画面やほかのアプリを使っている間の再生方法です。画面ロック中は、「ピクチャインピクチャ」でも音声のみになります。")
                }
                Section {
                    HStack {
                        Text("バージョン"); Spacer()
                        Text(Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String ?? "").foregroundColor(.secondary)
                    }
                }
            }
            .navigationTitle("設定")
        }
        .navigationViewStyle(.stack)
        .qrScanner(isPresented: $scans)
    }
}

/// 読み込みに失敗したときの表示
struct ErrorView: View {
    @EnvironmentObject private var app: AppModel
    let error: ApiError
    let retry: () async -> Void
    @State private var scans = false

    var body: some View {
        VStack(spacing: 16) {
            Image(systemName: "wifi.exclamationmark").font(.system(size: 44)).foregroundColor(.secondary)
            Text(error.localizedDescription).multilineTextAlignment(.center)
            if error == .unauthorized {
                Button("QR コードを読み取る") { scans = true }.buttonStyle(.borderedProminent)
            } else {
                Button("再読み込み") { Task { await retry() } }.buttonStyle(.borderedProminent)
            }
        }
        .padding(32).frame(maxWidth: 420).frame(maxWidth: .infinity, maxHeight: .infinity)
        .qrScanner(isPresented: $scans)
    }
}
