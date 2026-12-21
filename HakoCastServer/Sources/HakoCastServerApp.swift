import SwiftUI

@main
struct HakoCastServerApp: App {
    @NSApplicationDelegateAdaptor(AppDelegate.self) private var delegate
    @ObservedObject private var model = AppDelegate.model

    var body: some Scene {
        MenuBarExtra {
            MenuBarContentView().environmentObject(model)
        } label: {
            Image(systemName: model.isServing ? "shippingbox.fill" : "shippingbox")
                .accessibilityLabel(model.isServing ? "HakoCast Server（配信中）" : "HakoCast Server（停止中）")
        }
        .menuBarExtraStyle(.menu)

        Window("iPhone・iPad とペアリング", id: WindowID.pairing) {
            QrPairingSheetView().environmentObject(model)
        }
        .windowResizability(.contentSize)

        Window("TV とペアリング", id: WindowID.tvPairing) {
            TvPairingView().environmentObject(model)
        }
        .windowResizability(.contentSize)

        Window("動画フォルダ", id: WindowID.folders) {
            FolderSettingsView().environmentObject(model)
        }
        .windowResizability(.contentMinSize)

        Window("HakoCast Server について", id: WindowID.about) { AboutView() }
            .windowStyle(.hiddenTitleBar)
            .windowResizability(.contentSize)
    }
}

enum WindowID {
    static let pairing = "pairing"
    static let tvPairing = "tvPairing"
    static let folders = "folders"
    static let about = "about"
}

final class AppDelegate: NSObject, NSApplicationDelegate {
    @MainActor static let model = MenuBarViewModel()

    // ffmpeg を残さないよう、サーバーの停止を待ってから終了する
    func applicationShouldTerminate(_ sender: NSApplication) -> NSApplication.TerminateReply {
        // Mac の終了やログアウトでは Apple Event が届く。止めてしまわないよう、確認を出さない
        if NSAppleEventManager.shared().currentAppleEvent == nil,
           !Self.model.confirmsStop("HakoCast Server を終了しますか？", button: "終了する") { return .terminateCancel }
        Task { @MainActor in
            await Self.model.shutdown()
            sender.reply(toApplicationShouldTerminate: true)
        }
        return .terminateLater
    }
    func applicationShouldTerminateAfterLastWindowClosed(_ sender: NSApplication) -> Bool { false }
}
