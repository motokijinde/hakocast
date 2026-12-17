import SwiftUI

struct LibraryView: View {
    @EnvironmentObject private var library: LibraryViewModel
    @Environment(\.horizontalSizeClass) private var sizeClass

    var body: some View {
        if sizeClass == .regular {
            NavigationView {
                FolderTreeView()
                FolderPage(location: library.location, depth: nil).id(library.location)
            }
            .navigationViewStyle(.columns)
        } else {
            NavigationView { FolderPage(location: nil, depth: 0) }.navigationViewStyle(.stack)
        }
    }
}

/// iPad の左側に表示するフォルダツリー
private struct FolderTreeView: View {
    @EnvironmentObject private var library: LibraryViewModel
    @EnvironmentObject private var home: HomeViewModel

    var body: some View {
        List {
            Button { library.location = nil } label: { Label("すべてのフォルダ", systemImage: "square.grid.2x2") }
            ForEach(home.data?.folders ?? []) { FolderTreeRow(location: FolderLocation(rootId: $0.id, rootName: $0.name)) }
        }
        .listStyle(.sidebar)
        .navigationTitle("フォルダ")
    }
}

private struct FolderTreeRow: View {
    @EnvironmentObject private var api: MediaApiClient
    @EnvironmentObject private var library: LibraryViewModel
    let location: FolderLocation
    @State private var expanded = false
    @State private var children: [String]?

    var body: some View {
        Group {
            if children?.isEmpty == true {
                label
            } else {
                DisclosureGroup(isExpanded: $expanded) {
                    ForEach(children ?? [], id: \.self) { FolderTreeRow(location: location.child($0)) }
                } label: { label }
            }
        }
        .task { children = try? await api.browse(root: location.rootId, dir: location.dir, query: "").directories }
    }

    private var label: some View {
        Button { library.location = location } label: {
            Label(location.name, systemImage: "folder").lineLimit(1).frame(maxWidth: .infinity, alignment: .leading)
                .foregroundColor(library.location == location ? .accentColor : .primary)
        }
        .accessibilityAddTraits(library.location == location ? .isSelected : [])
    }
}

/// フォルダの中身。location が nil なら登録フォルダの一覧と、全体の検索
private struct FolderPage: View {
    @EnvironmentObject private var api: MediaApiClient
    @EnvironmentObject private var library: LibraryViewModel
    @EnvironmentObject private var home: HomeViewModel
    @EnvironmentObject private var player: PlayerViewModel
    @Environment(\.scenePhase) private var scenePhase
    @StateObject private var folder = FolderViewModel()
    @State private var lastChild: FolderLocation?  // 戻るアニメーションの間も、閉じる画面の内容を保つ
    let location: FolderLocation?
    let depth: Int?  // iPhone での階層の深さ。iPad の2ペイン表示では nil

    private struct Reload: Hashable { let query: String; let version: Int; let active: Bool }

    var body: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 16) {
                if let location { breadcrumbs(location) }
                content
            }
            .padding()
            .padding(.bottom, player.presentation == .mini ? 130 : 0)
        }
        .background { if let depth { nextPage(depth) } }
        .navigationTitle(location?.name ?? "ライブラリ")
        .navigationBarTitleDisplayMode(location == nil ? .automatic : .inline)
        .searchable(text: $folder.query, placement: .navigationBarDrawer(displayMode: .always),
                    prompt: location == nil ? "すべてのフォルダから検索" : "このフォルダの中を検索")
        .disableAutocorrection(true)
        .task(id: Reload(query: folder.searchText, version: player.presentation == .full ? -1 : player.historyVersion, active: scenePhase == .active)) {
            if scenePhase == .active, player.presentation != .full || folder.content == nil { await load() }
        }
        .refreshable { await load() }
    }

    private func load() async {
        if location == nil, home.data == nil || home.error != nil { await home.load() }
        await folder.load(location, api: api)
    }

    private func nextPage(_ depth: Int) -> some View {
        let child = library.path.indices.contains(depth) ? library.path[depth] : nil
        return NavigationLink(isActive: Binding(get: { child != nil }, set: { if !$0, library.path.count > depth { library.location = location } })) {
            if let next = child ?? lastChild { FolderPage(location: next, depth: depth + 1) }
        } label: { EmptyView() }
            .isDetailLink(false)
            .accessibilityHidden(true)
            .onChange(of: child) { if let c = $0 { lastChild = c } }
    }

    @ViewBuilder private var content: some View {
        let error = folder.error ?? (location == nil ? home.error : nil)
        if let c = folder.content, location != nil || home.data != nil {
            if let error { Label(error.localizedDescription, systemImage: "wifi.exclamationmark").font(.footnote) }
            if !c.online { Label("保存先が PC に接続されていないため、再生できません。", systemImage: "externaldrive.badge.xmark").font(.footnote).foregroundColor(.orange) }
            if location == nil, folder.searchText.isEmpty {
                ForEach(home.data?.folders ?? []) { f in
                    folderRow(f.name, icon: f.online ? "folder.fill" : "externaldrive.badge.xmark", FolderLocation(rootId: f.id, rootName: f.name))
                }
            }
            if let location {
                ForEach(c.directories, id: \.self) { folderRow($0, icon: "folder.fill", location.child($0)) }
            }
            LazyVGrid(columns: [GridItem(.adaptive(minimum: 160, maximum: 300), spacing: 14, alignment: .top)], alignment: .leading, spacing: 18) {
                ForEach(c.videos) { VideoCard(video: $0) }
            }
            if c.videos.isEmpty, c.directories.isEmpty {
                // 入力中や接続できないときは、まだ結果が分からないため「ありません」と表示しない
                if c.query != folder.searchText {
                    if error == nil { ProgressView().frame(maxWidth: .infinity).padding(.top, 40) }
                } else if !c.query.isEmpty {
                    message("「\(c.query)」に一致する動画はありません")
                } else if location != nil {
                    message("動画がありません")
                }
            }
        } else if let error {
            ErrorView(error: error) { await load() }
        } else {
            ProgressView().frame(maxWidth: .infinity).padding(.top, 60)
        }
    }
    private func message(_ text: String) -> some View { Text(text).foregroundColor(.secondary).frame(maxWidth: .infinity).padding(.top, 40) }

    private func folderRow(_ name: String, icon: String, _ target: FolderLocation) -> some View {
        Button { library.location = target } label: {
            HStack {
                Image(systemName: icon).foregroundColor(.accentColor).frame(width: 28)
                Text(name).lineLimit(2).multilineTextAlignment(.leading)
                Spacer()
                Image(systemName: "chevron.right").font(.footnote).foregroundColor(.secondary)
            }
            .padding().background(Color(.secondarySystemBackground), in: RoundedRectangle(cornerRadius: 10))
        }
        .buttonStyle(.plain)
    }

    private func breadcrumbs(_ l: FolderLocation) -> some View {
        ScrollViewReader { proxy in
            ScrollView(.horizontal, showsIndicators: false) {
                HStack(spacing: 6) {
                    ForEach(l.path, id: \.self) { p in
                        if !p.dir.isEmpty { Image(systemName: "chevron.right").font(.caption2).foregroundColor(.secondary) }
                        Button(p.name) { library.location = p }.disabled(p == l).id(p)
                    }
                }
                .font(.subheadline)
            }
            .onAppear { proxy.scrollTo(l) }
        }
    }
}
