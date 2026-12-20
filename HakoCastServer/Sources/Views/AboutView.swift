import SwiftUI

/// 「HakoCast Server について」の画面
struct AboutView: View {
    static let version = info("CFBundleShortVersionString")
    @State private var showsLicenses = false

    var body: some View {
        VStack(spacing: 6) {
            Image(nsImage: NSApp.applicationIconImage).resizable().frame(width: 112, height: 112).accessibilityHidden(true)
            Text("HakoCast Server").font(.title2.bold())
            Text("バージョン \(Self.version)").foregroundStyle(.secondary)
            Text(Self.info("NSHumanReadableCopyright")).font(.caption).foregroundStyle(.secondary).padding(.top, 10)
            HStack(spacing: 16) {
                Link("サポートページ", destination: URL(string: "https://motokijinde.github.io/hakocast/")!)
                Button("ライセンス") { showsLicenses = true }
            }
            .buttonStyle(.link).font(.caption)
        }
        .padding(.horizontal, 32).padding(.top, 8).padding(.bottom, 24)
        .frame(width: 300)
        .sheet(isPresented: $showsLicenses) { LicensesView() }
    }

    private static func info(_ key: String) -> String { Bundle.main.infoDictionary?[key] as? String ?? "" }
}

/// 使用しているソフトウェアのライセンス
private struct LicensesView: View {
    @Environment(\.dismiss) private var dismiss
    private static let licenses: [(name: String, text: String)] = [("FFmpeg", "ffmpeg"), ("dav1d", "dav1d"), ("cpp-httplib", "httplib"), ("JSON for Modern C++", "json")].map { name, file in
        (name: name, text: Bundle.main.url(forResource: "LICENSE", withExtension: file).flatMap { try? String(contentsOf: $0, encoding: .utf8) } ?? "")
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            Text("使用しているソフトウェア").font(.headline)
            ScrollView {
                VStack(alignment: .leading, spacing: 20) {
                    ForEach(Self.licenses, id: \.name) { item in
                        VStack(alignment: .leading, spacing: 6) {
                            Text(item.name).bold()
                            Text(item.text).font(.caption).foregroundStyle(.secondary).textSelection(.enabled)
                        }
                    }
                }
                .frame(maxWidth: .infinity, alignment: .leading)
            }
            Button("閉じる") { dismiss() }
                .keyboardShortcut(.defaultAction)
                .frame(maxWidth: .infinity, alignment: .trailing)
        }
        .padding()
        .frame(width: 480, height: 360)
    }
}
