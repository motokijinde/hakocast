import ServiceManagement

enum LaunchAtLoginManager {
    static var isEnabled: Bool { SMAppService.mainApp.status == .enabled }
    /// ユーザーがシステム設定で許可する必要がある状態
    static var needsApproval: Bool { SMAppService.mainApp.status == .requiresApproval }

    static func set(_ enabled: Bool) throws {
        if enabled { try SMAppService.mainApp.register() } else { try SMAppService.mainApp.unregister() }
    }
    static func openSettings() { SMAppService.openSystemSettingsLoginItems() }
}
