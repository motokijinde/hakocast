import AVKit
import Combine
import SwiftUI

struct CustomVideoLayerView: UIViewRepresentable {
    final class LayerView: UIView {
        override class var layerClass: AnyClass { AVPlayerLayer.self }
        var playerLayer: AVPlayerLayer { layer as! AVPlayerLayer }
    }
    let player: AVPlayer
    let usesPictureInPicture: Bool
    let onRestore: () -> Void  // 小窓の「アプリに戻る」ボタンが押されたとき

    func makeCoordinator() -> Coordinator { Coordinator() }
    final class Coordinator { var pip: PictureInPicture? }
    func makeUIView(context: Context) -> LayerView {
        let v = LayerView()
        v.backgroundColor = .black
        v.isUserInteractionEnabled = false
        v.playerLayer.videoGravity = .resizeAspect
        v.playerLayer.player = player
        context.coordinator.pip = PictureInPicture(v.playerLayer, onRestore: onRestore)
        return v
    }
    func updateUIView(_ v: LayerView, context: Context) { context.coordinator.pip?.isEnabled = usesPictureInPicture }
}

/// 再生中にホーム画面へ戻ると、映像を小窓（ピクチャ・イン・ピクチャ）で表示し続ける
final class PictureInPicture: NSObject, AVPictureInPictureControllerDelegate {
    private let layer: AVPlayerLayer
    private var controller: AVPictureInPictureController?
    private var observer: AnyCancellable?
    private let onRestore: () -> Void
    private var isStopping = false
    private var isStoppedByApp = false
    /// 全画面の映像では自動開始を無効にしても小窓になるため、使わないときは controller ごとなくす
    var isEnabled = false {
        didSet {
            guard isEnabled != oldValue else { return }
            controller = isEnabled && AVPictureInPictureController.isPictureInPictureSupported() ? AVPictureInPictureController(playerLayer: layer) : nil
            controller?.canStartPictureInPictureAutomaticallyFromInline = true
            controller?.delegate = self
        }
    }

    init(_ layer: AVPlayerLayer, onRestore: @escaping () -> Void) {
        self.onRestore = onRestore
        self.layer = layer
        super.init()
        // アイコンなどからアプリに戻ったら、映像もアプリの中に戻す。小窓のボタンで戻った場合はシステムが1秒ほどで戻すため、割り込まないよう待つ
        observer = NotificationCenter.default.publisher(for: UIApplication.didBecomeActiveNotification).delay(for: 1.5, scheduler: DispatchQueue.main).sink { [weak self] _ in
            guard let self, let controller, controller.isPictureInPictureActive, !isStopping, UIApplication.shared.applicationState == .active else { return }
            isStoppedByApp = true
            controller.stopPictureInPicture()
        }
    }
    func pictureInPictureControllerWillStopPictureInPicture(_ c: AVPictureInPictureController) { isStopping = true }
    func pictureInPictureControllerDidStopPictureInPicture(_ c: AVPictureInPictureController) { (isStopping, isStoppedByApp) = (false, false) }
    func pictureInPictureController(_ c: AVPictureInPictureController, restoreUserInterfaceForPictureInPictureStopWithCompletionHandler done: @escaping (Bool) -> Void) {
        isStopping = true
        if !isStoppedByApp { onRestore() }
        DispatchQueue.main.async { done(true) }  // 全画面の配置が決まってから戻す
    }
}

struct AirPlayRoutePickerView: UIViewRepresentable {
    func makeUIView(context: Context) -> AVRoutePickerView {
        let v = AVRoutePickerView()
        v.prioritizesVideoDevices = true
        v.tintColor = .white
        v.activeTintColor = .systemBlue
        v.accessibilityLabel = "AirPlay"
        return v
    }
    func updateUIView(_ v: AVRoutePickerView, context: Context) {}
}

/// 映像の上の操作。SwiftUI では iOS 15 でタップ位置を取得できないため、UIKit を使う
struct PlayerGestureView: UIViewRepresentable {
    struct Actions {
        let tap: () -> Void
        let doubleTap: (_ isRight: Bool) -> Void
        let boost: (Bool) -> Void
        let drag: (CGFloat) -> Void
        let dragEnded: (_ distance: CGFloat, _ velocity: CGFloat) -> Void
    }
    let actions: Actions

    func makeCoordinator() -> Coordinator { Coordinator(actions) }
    func updateUIView(_ v: UIView, context: Context) { context.coordinator.actions = actions }
    func makeUIView(context: Context) -> UIView {
        let v = UIView(), c = context.coordinator
        let single = UITapGestureRecognizer(target: c, action: #selector(Coordinator.tap))
        let double = UITapGestureRecognizer(target: c, action: #selector(Coordinator.doubleTap))
        double.numberOfTapsRequired = 2
        single.require(toFail: double)
        let long = UILongPressGestureRecognizer(target: c, action: #selector(Coordinator.long))
        let pan = UIPanGestureRecognizer(target: c, action: #selector(Coordinator.pan))
        pan.maximumNumberOfTouches = 1
        pan.delegate = c
        [single, double, long, pan].forEach(v.addGestureRecognizer)
        return v
    }

    final class Coordinator: NSObject, UIGestureRecognizerDelegate {
        var actions: Actions
        init(_ a: Actions) { actions = a }

        @objc func tap() { actions.tap() }
        @objc func doubleTap(_ g: UITapGestureRecognizer) { actions.doubleTap(g.location(in: g.view).x > (g.view?.bounds.midX ?? 0)) }
        @objc func long(_ g: UILongPressGestureRecognizer) {
            if g.state == .began { actions.boost(true) }
            if g.state == .ended || g.state == .cancelled { actions.boost(false) }
        }
        @objc func pan(_ g: UIPanGestureRecognizer) {
            let y = max(g.translation(in: g.view?.window).y, 0)
            switch g.state {
            case .changed: actions.drag(y)
            case .ended: actions.dragEnded(y, g.velocity(in: g.view?.window).y)
            case .cancelled, .failed: actions.dragEnded(0, 0)
            default: break
            }
        }
        // 下方向のスワイプだけを受け付ける
        func gestureRecognizerShouldBegin(_ g: UIGestureRecognizer) -> Bool {
            guard let v = (g as? UIPanGestureRecognizer)?.velocity(in: g.view) else { return true }
            return v.y > abs(v.x)
        }
    }
}
