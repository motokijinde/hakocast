import SwiftUI

struct FolderSettingsView: View {
    @EnvironmentObject private var model: MenuBarViewModel
    @State private var selection: CoreStatus.Folder.ID?
    @State private var removing: CoreStatus.Folder?
    @State private var isDropTarget = false

    private var folders: [CoreStatus.Folder] { model.status?.folders ?? [] }

    var body: some View {
        VStack(spacing: 0) {
            Table(folders, selection: $selection) {
                TableColumn("名前") { folder in
                    Label {
                        Text(folder.name).lineLimit(1).truncationMode(.middle)
                    } icon: {
                        Image(systemName: folder.online ? "folder.fill" : "externaldrive.badge.xmark")
                            .foregroundStyle(folder.online ? Color.accentColor : .orange)
                    }
                }
                .width(min: 120, ideal: 180)
                TableColumn("動画") { folder in
                    Text(folder.scanning ? "確認中…" : "\(folder.videoCount)本").monospacedDigit()
                }
                .width(70)
                TableColumn("場所") { folder in
                    Text(folder.online ? (folder.path as NSString).abbreviatingWithTildeInPath : "見つかりません")
                        .foregroundStyle(.secondary).lineLimit(1).truncationMode(.middle).help(folder.path)
                }
            }
            .contextMenu(forSelectionType: CoreStatus.Folder.ID.self) { ids in
                if let folder = folder(ids.first) {
                    Button("Finder に表示") { reveal(folder) }.disabled(!folder.online)
                    Button("登録を解除…") { removing = folder }
                }
            } primaryAction: { ids in
                if let folder = folder(ids.first), folder.online { reveal(folder) }
            }
            .onDeleteCommand { removing = folder(selection) }
            .overlay {
                if folders.isEmpty { Text(model.startupError ?? "ここにフォルダをドラッグするか、＋ で追加してください").foregroundStyle(.secondary) }
            }
            .dropDestination(for: URL.self) { urls, _ in
                let dropped = urls.filter { (try? $0.resourceValues(forKeys: [.isDirectoryKey]))?.isDirectory == true }
                guard model.status != nil, !dropped.isEmpty else { return false }
                model.addFolders(dropped)
                return true
            } isTargeted: { isDropTarget = $0 }
            .overlay {
                if isDropTarget { Rectangle().strokeBorder(Color.accentColor, lineWidth: 3).allowsHitTesting(false) }
            }
            Divider()
            HStack(spacing: 4) {
                Button { model.chooseFolders() } label: { Image(systemName: "plus").frame(width: 20, height: 20).contentShape(Rectangle()) }
                    .help("フォルダを追加").accessibilityLabel("フォルダを追加")
                    .disabled(model.status == nil)
                Button { removing = folder(selection) } label: { Image(systemName: "minus").frame(width: 20, height: 20).contentShape(Rectangle()) }
                    .help("登録を解除").accessibilityLabel("登録を解除")
                    .disabled(folder(selection) == nil)
                Spacer()
                if folders.contains(where: { !$0.online }) {
                    Text("未接続か、アクセスが許可されていないフォルダがあります").font(.caption).foregroundStyle(.secondary)
                    Button("アクセス許可を確認…") {
                        NSWorkspace.shared.open(URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_FilesAndFolders")!)
                    }
                    .buttonStyle(.link).font(.caption)
                }
            }
            .buttonStyle(.borderless)
            .padding(.horizontal, 8).padding(.vertical, 4)
        }
        .frame(minWidth: 560, minHeight: 280)
        .task { await model.keepRefreshing() }
        .confirmationDialog("「\(removing?.name ?? "")」の登録を解除しますか？", isPresented: Binding(get: { removing != nil }, set: { if !$0 { removing = nil } }), presenting: removing) { f in
            Button("解除する", role: .destructive) { model.removeFolder(f.id) }
        } message: { _ in
            Text("このフォルダの視聴履歴も削除されます。動画ファイルは削除されません。")
        }
    }

    private func folder(_ id: CoreStatus.Folder.ID?) -> CoreStatus.Folder? { folders.first { $0.id == id } }
    private func reveal(_ folder: CoreStatus.Folder) { NSWorkspace.shared.activateFileViewerSelecting([URL(filePath: folder.path)]) }
}
