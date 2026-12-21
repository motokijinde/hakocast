import SwiftUI

/// メニューバーのアイコンを押すと開くメニュー
struct MenuBarContentView: View {
    @EnvironmentObject private var model: MenuBarViewModel
    @Environment(\.openWindow) private var openWindow

    var body: some View {
        Text("HakoCast Server v\(AboutView.version)")
        Divider()
        if let error = model.startupError {
            Text(error)
        } else if let status = model.status {
            Toggle("配信", isOn: Binding(get: { status.serving }, set: { model.setServing($0) })).disabled(model.isBusy)
            if let error = model.servingError {
                Text(error)
            } else if status.activeSessions > 0 {
                Text("\(status.activeSessions)台で視聴中")
            }
            Button("QR コードでペアリング…") { show(WindowID.pairing) }
            Button("TV とペアリング…") { show(WindowID.tvPairing) }
            Divider()
            Button("フォルダを追加…") { model.chooseFolders() }
            Button("フォルダを管理…") { show(WindowID.folders) }
            Button("動画一覧を更新") { model.rescan() }
                .help("動画の追加や削除は自動で反映されます。ネットワークドライブなどで反映されないときに使います。")
            Divider()
            Toggle("配信中は Mac をスリープさせない", isOn: $model.preventsSleep)
                .help("ノート型の Mac は、蓋を閉じるとスリープして配信が止まります。")
            Toggle("ログイン時に自動で起動", isOn: Binding(get: { model.launchAtLogin }, set: { model.setLaunchAtLogin($0) }))
            if model.launchNeedsApproval {
                Button("システム設定で自動起動を許可…") { LaunchAtLoginManager.openSettings() }
            }
        } else {
            Text("準備中…")
        }
        Divider()
        Button("HakoCast Server について") { show(WindowID.about) }
        Button("終了") { NSApp.terminate(nil) }.keyboardShortcut("q")
    }

    private func show(_ id: String) {
        NSApp.activate(ignoringOtherApps: true)
        openWindow(id: id)
    }
}
