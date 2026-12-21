import SwiftUI

/// カメラのない TV 向けのペアリング。表示した6桁の番号を TV で入力してもらう
struct TvPairingView: View {
    @EnvironmentObject private var model: MenuBarViewModel
    @State private var code: String?
    @State private var expires = Date.distantPast

    private var pairing: String { model.status?.pairing ?? "closed" }

    var body: some View {
        VStack(spacing: 16) {
            if !model.isServing {
                Image(systemName: "tv").font(.system(size: 48)).foregroundStyle(.secondary)
                Text("配信を ON にすると、番号が表示されます").font(.headline)
                Button("配信を ON にする") { model.setServing(true) }.disabled(model.isBusy || model.status == nil)
            } else if pairing == "paired" {
                Image(systemName: "checkmark.circle.fill").font(.system(size: 48)).foregroundStyle(.green)
                Text("TV とペアリングしました").font(.headline)
                Button("別の TV とペアリングする") { Task { await open() } }
            } else if let code, pairing == "waiting" {
                Text("TV の HakoCast で「\(Host.current().localizedName ?? "この Mac")」を選び、この番号を入力してください")
                    .font(.headline)
                Text(code.prefix(3) + " " + code.suffix(3))
                    .font(.system(size: 56, weight: .semibold, design: .monospaced))
                    .textSelection(.enabled)
                    .accessibilityLabel(code.map(String.init).joined(separator: " "))
                TimelineView(.periodic(from: .now, by: 1)) { context in
                    let left = max(0, Int(expires.timeIntervalSince(context.date)))
                    Text("あと \(left / 60)分\(String(format: "%02d", left % 60))秒有効です").foregroundStyle(.secondary)
                }
                Text("Mac と TV を同じ Wi-Fi に接続してください。この番号を入力した人は、登録したフォルダの動画をすべて視聴できます。")
                    .font(.callout).foregroundStyle(.secondary)
            } else {
                Image(systemName: "clock.badge.exclamationmark").font(.system(size: 48)).foregroundStyle(.secondary)
                Text(pairing == "locked" ? "番号を何度も間違えたため、使えなくなりました" : "番号の有効期限が切れました").font(.headline)
                Button("新しい番号を表示") { Task { await open() } }
            }
        }
        .multilineTextAlignment(.center)
        .fixedSize(horizontal: false, vertical: true)
        .padding(24)
        .frame(width: 400)
        .task { await model.keepRefreshing() }
        .task(id: model.isServing) { if model.isServing { await open() } }
        .onDisappear { Task { await model.closeTvPairing() } }  // 画面を閉じたら、番号は使えなくする
    }

    private func open() async {
        code = await model.openTvPairing()
        expires = .now + 5 * 60
    }
}
