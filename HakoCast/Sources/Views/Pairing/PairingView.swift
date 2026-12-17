import SwiftUI

struct PairingView: View {
    @State private var scans = false

    var body: some View {
        VStack(spacing: 20) {
            Spacer()
            Image("Logo").clipShape(RoundedRectangle(cornerRadius: 22, style: .continuous)).accessibilityHidden(true)
            Text("HakoCast").font(.largeTitle.bold())
            Text("PC にある動画を、この端末で再生できます。").multilineTextAlignment(.center)
            VStack(alignment: .leading, spacing: 12) {
                step(1, "PC で HakoCast Server を起動します")
                step(2, "動画フォルダを追加し、配信を ON にします")
                step(3, "「QR コードでペアリング…」を選び、表示された QR コードを読み取ります")
            }
            .padding().background(Color(.secondarySystemBackground), in: RoundedRectangle(cornerRadius: 12))
            Spacer()
            Button { scans = true } label: { Label("QR コードを読み取る", systemImage: "qrcode.viewfinder").frame(maxWidth: .infinity) }
                .buttonStyle(.borderedProminent).controlSize(.large)
            Link("HakoCast Server のダウンロードと使いかた", destination: URL(string: "https://motokijinde.github.io/hakocast/start.html")!).font(.footnote)
        }
        .padding(24).frame(maxWidth: 480)
        .qrScanner(isPresented: $scans)
    }

    private func step(_ n: Int, _ text: String) -> some View {
        HStack(alignment: .firstTextBaseline) {
            Text("\(n)").bold().foregroundColor(.accentColor)
            Text(text).fixedSize(horizontal: false, vertical: true)
        }
    }
}

extension View {
    func qrScanner(isPresented: Binding<Bool>) -> some View { modifier(QrScanner(isPresented: isPresented)) }
}

private struct QrScanner: ViewModifier {
    @EnvironmentObject private var app: AppModel
    @Binding var isPresented: Bool
    @State private var found: URL?

    func body(content: Content) -> some View {
        // 読み取り画面が閉じ終わるまで、確認のダイアログは表示できない
        content.fullScreenCover(isPresented: $isPresented, onDismiss: {
            if let url = found { app.receive(url) }
            found = nil
        }) { ScannerSheet { found = $0 } }
    }
}

private struct ScannerSheet: View {
    let onFound: (URL) -> Void
    @Environment(\.dismiss) private var dismiss
    @State private var problem: QrScannerView.Problem?

    var body: some View {
        NavigationView {
            ZStack {
                Color.black.ignoresSafeArea()
                if let problem {
                    VStack(spacing: 16) {
                        Text(problem == .denied ? "カメラの使用が許可されていません。設定で許可するか、標準の「カメラ」アプリで QR コードを読み取ってください。" : "この端末ではカメラを使用できません。")
                            .multilineTextAlignment(.center)
                        if problem == .denied {
                            Button("設定を開く") { UIApplication.shared.open(URL(string: UIApplication.openSettingsURLString)!) }.buttonStyle(.borderedProminent)
                        }
                    }
                    .padding(32)
                } else {
                    QrScannerView(onFound: { url in
                        onFound(url)
                        dismiss()
                    }, onProblem: { problem = $0 })
                    .ignoresSafeArea()
                    RoundedRectangle(cornerRadius: 24).stroke(.white.opacity(0.8), lineWidth: 3).frame(width: 240, height: 240)
                    Text("PC に表示した QR コードを枠に合わせてください").font(.callout).padding(10)
                        .background(.ultraThinMaterial, in: Capsule()).offset(y: 170)
                }
            }
            .navigationTitle("ペアリング").navigationBarTitleDisplayMode(.inline)
            .toolbar { ToolbarItem(placement: .cancellationAction) { Button("キャンセル") { dismiss() } } }
        }
        .navigationViewStyle(.stack)
    }
}
