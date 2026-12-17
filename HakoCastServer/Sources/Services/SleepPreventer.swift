import Foundation

/// アイドル状態でのスリープを防ぐ。ノート型の蓋を閉じた場合のスリープは防げない
final class SleepPreventer {
    private var activity: NSObjectProtocol?

    func set(_ enabled: Bool) {
        if enabled, activity == nil {
            activity = ProcessInfo.processInfo.beginActivity(options: .idleSystemSleepDisabled, reason: "動画を配信中")
        } else if !enabled, let a = activity {
            ProcessInfo.processInfo.endActivity(a)
            activity = nil
        }
    }
}
