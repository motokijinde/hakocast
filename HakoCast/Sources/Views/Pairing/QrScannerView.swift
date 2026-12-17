import AVFoundation
import SwiftUI

struct QrScannerView: UIViewControllerRepresentable {
    enum Problem { case denied, unavailable }
    let onFound: (URL) -> Void
    let onProblem: (Problem) -> Void

    func makeUIViewController(context: Context) -> ScannerController { ScannerController(onFound: onFound, onProblem: onProblem) }
    func updateUIViewController(_ c: ScannerController, context: Context) {}
}

final class ScannerController: UIViewController, AVCaptureMetadataOutputObjectsDelegate {
    private let session = AVCaptureSession()
    private let queue = DispatchQueue(label: "hakocast.camera")
    private lazy var preview = AVCaptureVideoPreviewLayer(session: session)
    private let onFound: (URL) -> Void
    private let onProblem: (QrScannerView.Problem) -> Void
    private var found = false

    init(onFound: @escaping (URL) -> Void, onProblem: @escaping (QrScannerView.Problem) -> Void) {
        (self.onFound, self.onProblem) = (onFound, onProblem)
        super.init(nibName: nil, bundle: nil)
    }
    required init?(coder: NSCoder) { fatalError() }

    override func viewDidLoad() {
        super.viewDidLoad()
        preview.videoGravity = .resizeAspectFill
        view.layer.addSublayer(preview)
        AVCaptureDevice.requestAccess(for: .video) { [weak self] granted in
            DispatchQueue.main.async {
                guard let self else { return }
                granted ? self.configure() : self.onProblem(.denied)
            }
        }
    }

    private func configure() {
        let output = AVCaptureMetadataOutput()
        guard let camera = AVCaptureDevice.default(for: .video), let input = try? AVCaptureDeviceInput(device: camera),
              session.canAddInput(input), session.canAddOutput(output) else { return onProblem(.unavailable) }
        session.addInput(input)
        session.addOutput(output)
        output.setMetadataObjectsDelegate(self, queue: .main)
        output.metadataObjectTypes = [.qr]
        view.setNeedsLayout()
        queue.async { [session] in session.startRunning() }
    }

    override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        preview.frame = view.bounds
        guard let c = preview.connection, c.isVideoOrientationSupported, let o = view.window?.windowScene?.interfaceOrientation else { return }
        c.videoOrientation = AVCaptureVideoOrientation(rawValue: o.rawValue) ?? .portrait
    }
    override func viewDidDisappear(_ animated: Bool) {
        super.viewDidDisappear(animated)
        queue.async { [session] in session.stopRunning() }
    }

    func metadataOutput(_ output: AVCaptureMetadataOutput, didOutput objects: [AVMetadataObject], from connection: AVCaptureConnection) {
        guard !found, let text = (objects.first as? AVMetadataMachineReadableCodeObject)?.stringValue, let url = URL(string: text),
              url.scheme?.lowercased() == "hakocast" else { return }
        found = true
        UINotificationFeedbackGenerator().notificationOccurred(.success)
        onFound(url)
    }
}
