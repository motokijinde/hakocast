import SwiftUI

struct QrPairingSheetView: View {
    @EnvironmentObject private var model: MenuBarViewModel
    @State private var confirmsRotation = false
    @State private var address = LocalNetwork.address()

    var body: some View {
        VStack(spacing: 16) {
            if let address, let url = model.pairingURL(host: address), let image = QrCodeGenerator.image(for: url) {
                Image(nsImage: image)
                    .interpolation(.none).resizable().scaledToFit()
                    .frame(width: 240, height: 240)
                    .padding(12).background(.white).clipShape(RoundedRectangle(cornerRadius: 12))
                    .accessibilityLabel("ペアリング用の QR コード")
                Text("iPhone・iPad の HakoCast アプリで読み取ってください").font(.headline)
                Text("Mac と同じ Wi-Fi に接続してください。この QR コードを読み取った人は、登録したフォルダの動画をすべて視聴できます。")
                    .font(.callout).foregroundStyle(.secondary)
            } else {
                Image(systemName: "wifi.exclamationmark").font(.system(size: 48)).foregroundStyle(.secondary)
                Text(model.isServing ? "Mac をネットワークに接続してください" : "配信を ON にすると、QR コードが表示されます").font(.headline)
                if !model.isServing { Button("配信を ON にする") { model.setServing(true) }.disabled(model.isBusy || model.status == nil) }
            }
            Divider()
            Button("すべての端末のペアリングを解除…", role: .destructive) { confirmsRotation = true }.disabled(model.status == nil)
        }
        .multilineTextAlignment(.center)
        .fixedSize(horizontal: false, vertical: true)
        .padding(24)
        .frame(width: 380)
        .task { await model.keepRefreshing() }
        .task {
            // 表示中に Mac の IP アドレスが変わったら、QR コードも作り直す
            while !Task.isCancelled {
                address = LocalNetwork.address()
                try? await Task.sleep(for: .seconds(1))
            }
        }
        .confirmationDialog("すべての端末のペアリングを解除しますか？", isPresented: $confirmsRotation) {
            Button("解除する", role: .destructive) { model.rotateToken() }
        } message: {
            Text("視聴中の動画は停止します。もう一度視聴するには、新しい QR コードの読み取りが必要です。")
        }
    }
}
