import Foundation

@MainActor
final class HomeViewModel: ObservableObject {
    @Published private(set) var data: HomeData?
    @Published private(set) var error: ApiError?
    private let api: MediaApiClient

    init(api: MediaApiClient) { self.api = api }

    func load() async {
        do {
            data = try await api.home()
            error = nil
        } catch let e as ApiError { error = e } catch {}
    }
    func reset() { (data, error) = (nil, nil) }
}
