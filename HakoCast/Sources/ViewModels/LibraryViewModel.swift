import Foundation

struct FolderLocation: Hashable {
    let rootId: Int64
    let rootName: String
    var dir = ""

    var name: String { dir.split(separator: "/").last.map(String.init) ?? rootName }
    func child(_ name: String) -> FolderLocation { .init(rootId: rootId, rootName: rootName, dir: dir.isEmpty ? name : dir + "/" + name) }
    /// 最上位からこの場所までの各階層
    var path: [FolderLocation] {
        dir.split(separator: "/").reduce(into: [FolderLocation(rootId: rootId, rootName: rootName)]) { $0.append($0.last!.child(String($1))) }
    }
}

/// ライブラリで開いている場所
@MainActor
final class LibraryViewModel: ObservableObject {
    /// nil なら登録フォルダの一覧
    @Published var location: FolderLocation?
    var path: [FolderLocation] { location?.path ?? [] }
}

/// 1つのフォルダ（location が nil なら全体）の中身と絞り込み検索
@MainActor
final class FolderViewModel: ObservableObject {
    struct Content {
        var query = ""  // この内容を取得したときの検索語
        var directories: [String] = []
        var videos: [VideoItem] = []
        var online = true
    }
    @Published var query = ""
    @Published private(set) var content: Content?
    @Published private(set) var error: ApiError?

    var searchText: String { query.trimmingCharacters(in: .whitespacesAndNewlines) }

    /// 検索語が変わるたびに呼ばれる。古い呼び出しは取り消される
    func load(_ location: FolderLocation?, api: MediaApiClient) async {
        let q = searchText
        if q != content?.query ?? "" { try? await Task.sleep(nanoseconds: 300_000_000) }  // 入力が落ち着くまで待つ
        if Task.isCancelled { return }
        do {
            var new = Content(query: q)
            if let l = location {
                let page = try await api.browse(root: l.rootId, dir: l.dir, query: q)
                (new.directories, new.videos, new.online) = (page.directories, page.videos, page.online)
            } else if !q.isEmpty {
                new.videos = try await api.search(q)
            }
            if Task.isCancelled { return }
            (content, error) = (new, nil)
        } catch let e as ApiError { if !Task.isCancelled { error = e } } catch {}
    }
}
