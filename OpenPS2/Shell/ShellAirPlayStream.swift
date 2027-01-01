// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import AVFoundation
import AVKit
import SwiftUI
import UIKit

@MainActor
@Observable
final class ShellAirPlayStream {
    static let shared = ShellAirPlayStream()

    enum Phase { case off, preparing, ready, streaming }
    enum Mode: String { case stream, mirror }

    private(set) var phase: Phase = .off
    private(set) var tvName = ""
    private(set) var thermalReduced = false
    private(set) var activeHeight = 0
    var sheetVisible = false { didSet { if sheetVisible { lastWanted = CACurrentMediaTime() }; evaluate() } }

    static let modeKey = "nw.airplay.mode", heightKey = "nw.airplay.height", bitrateKey = "nw.airplay.bitrate", lowLatencyKey = "nw.airplay.lowlatency"
    static let latencyKey = "nw.airplay.latency"
    static var mode: Mode { Mode(rawValue: UserDefaults.standard.string(forKey: modeKey) ?? "") ?? .stream }
    static var preferredHeight: Int { [540, 720, 1080].contains(UserDefaults.standard.integer(forKey: heightKey)) ? UserDefaults.standard.integer(forKey: heightKey) : 720 }
    static var preferredBitrate: Int { [4, 6, 8].contains(UserDefaults.standard.integer(forKey: bitrateKey)) ? UserDefaults.standard.integer(forKey: bitrateKey) : 6 }
    enum Latency: Int { case standard = 0, reduced = 1, minimum = 2 }
    static var latency: Latency {
        if let value = UserDefaults.standard.object(forKey: latencyKey) as? Int { return Latency(rawValue: value) ?? .standard }
        return UserDefaults.standard.bool(forKey: lowLatencyKey) ? .reduced : .standard
    }
    @ObservationIgnored var segmentOverride: Double?
    @ObservationIgnored var windowOverride: Int?
    @ObservationIgnored var startOffsetOverride: Double??
    @ObservationIgnored var partOverride: Double?
    @ObservationIgnored var latencyOverride: Latency?
    struct Plan { var latency: Latency; var segment: Double; var window: Int; var startOffset: Double?; var part: Double? }
    var plan: Plan {
        let latency = latencyOverride ?? Self.latency
        var plan = switch latency {
        case .standard: Plan(latency: latency, segment: 1, window: 4, startOffset: nil, part: nil)
        case .reduced: Plan(latency: latency, segment: 0.5, window: 6, startOffset: 1.5, part: nil)
        case .minimum: Plan(latency: latency, segment: 1, window: 4, startOffset: nil, part: 0.35)
        }
        if let segmentOverride { plan.segment = segmentOverride }
        if let windowOverride { plan.window = windowOverride }
        if let startOffsetOverride { plan.startOffset = startOffsetOverride }
        if let partOverride { plan.part = partOverride }
        return plan
    }
    var startOffset: Double? { activePlan.startOffset }
    @ObservationIgnored private(set) var activePlan = Plan(latency: .standard, segment: 1, window: 4, startOffset: nil, part: nil)

    @ObservationIgnored private var store: ShellHLSStore?
    @ObservationIgnored private var server: ShellHLSServer?
    @ObservationIgnored private var packager: (any ShellStreamPackager)?
    @ObservationIgnored private var capture: NWAirPlayCapture?
    @ObservationIgnored private var player: AVPlayer?
    @ObservationIgnored private var playerView: UIView?
    @ObservationIgnored private var externalObservation: NSKeyValueObservation?
    @ObservationIgnored private var routeObserver: Any?
    @ObservationIgnored private var timer: Timer?
    @ObservationIgnored private var imageLink: CADisplayLink?
    @ObservationIgnored private weak var imageSource: UIImageView?
    @ObservationIgnored private var epoch = 0
    @ObservationIgnored private(set) var activeSegment = 1.0
    @ObservationIgnored private var armedAt = 0.0
    @ObservationIgnored private var lastWanted = 0.0
    @ObservationIgnored private var nudged = false
    @ObservationIgnored private var freshenedAt = 0.0
    @ObservationIgnored private(set) var baseURL: URL?
    @ObservationIgnored var loopback = false { didSet { evaluate() } }
    @ObservationIgnored var simulatedTV: String?
    @ObservationIgnored var frameObserver: (@Sendable (UInt32, Double, Double) -> Void)?

    private init() {
        routeObserver = NotificationCenter.default.addObserver(forName: AVAudioSession.routeChangeNotification, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { ShellAirPlayStream.shared.refreshRoute(); ShellAirPlayStream.shared.evaluate() }
        }
    }

    var streaming: Bool { phase == .streaming }
    var displayName: String { tvName.isEmpty ? L("la TV") : tvName }
    var statusText: String {
        switch phase {
        case .off: L("Streaming spento")
        case .preparing: L("Preparo lo streaming…")
        case .ready: L("Pronto: scegli la TV con l'icona AirPlay")
        case .streaming: L("In streaming su %@", displayName)
        }
    }
    var masterURL: URL? { baseURL?.appendingPathComponent("master.m3u8") }

    private func refreshRoute() {
        let port = AVAudioSession.sharedInstance().currentRoute.outputs.first { $0.portType == .airPlay }
        tvName = simulatedTV ?? port?.portName ?? ""
    }
    private var routeIsAirPlay: Bool {
        AVAudioSession.sharedInstance().currentRoute.outputs.contains { $0.portType == .airPlay }
    }
    private var externalActive: Bool { simulatedTV != nil || (player?.isExternalPlaybackActive ?? false) }

    func evaluate() {
        let now = CACurrentMediaTime()
        let gameRunning = ShellSessionCenter.shared.current != nil
        let critical = ShellThermal.shared.mode == .critical
        let wanted = gameRunning && !critical && (loopback || externalActive || (sheetVisible && Self.mode == .stream))
        if wanted { lastWanted = now }
        if critical, phase != .off {
            stop()
            ShellState.shared.message = L("Telefono troppo caldo: lo streaming AirPlay si è fermato. Lascialo raffreddare e riprova.")
            return
        }
        if wanted, phase == .off { start(); return }
        if !wanted, phase != .off, now - lastWanted > (phase == .streaming ? 3 : 20) || !gameRunning { stop() }
    }

    private func start() {
        NWAirPlayCapture.installHooks()
        phase = .preparing
        armedAt = CACurrentMediaTime()
        nudged = false
        refreshRoute()
        activePlan = plan
        activeSegment = activePlan.segment
        let store = ShellHLSStore(segmentDuration: activeSegment, window: activePlan.window, startOffset: activePlan.startOffset,
                                  partTarget: activePlan.part)
        let server = ShellHLSServer(store: store)
        self.store = store; self.server = server
        server.start { port in
            MainActor.assumeIsolated {
                let stream = ShellAirPlayStream.shared
                guard stream.server === server else { return }
                guard let port, let host = ShellHLSServer.lanAddress() else {
                    stream.stop()
                    ShellState.shared.message = L("Streaming AirPlay non disponibile: collega l'iPhone a una rete Wi-Fi.")
                    return
                }
                stream.baseURL = URL(string: "http://\(host):\(port)/\(store.token)/")
#if NW_TOOLS_DEV_IMPORT
                if let folder = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first, let url = stream.masterURL {
                    try? Data(url.absoluteString.utf8).write(to: folder.appendingPathComponent("AirPlayStream.url"))
                }
#endif
            }
        }
        NWStreamAudioReset()
        applyAudio()
        startPipeline()
        timer = Timer.scheduledTimer(withTimeInterval: 0.5, repeats: true) { _ in
            MainActor.assumeIsolated { ShellAirPlayStream.shared.tick() }
        }
    }

    func stop() {
        timer?.invalidate(); timer = nil
        stopPipeline()
        server?.stop(); server = nil; store = nil; baseURL = nil
        externalObservation = nil
        player?.pause(); player?.replaceCurrentItem(with: nil); player = nil
        playerView?.removeFromSuperview(); playerView = nil
        NWStreamAudioSetActive(false, false)
        NWAirPlayCapture.refreshEngineTaps()
        ShellExternalScreen.shared.setStreamOwnsTV(false)
        phase = .off
        activeHeight = 0
        thermalReduced = false
    }

    private func startPipeline() {
        let reduced = ShellThermal.shared.mode == .saving
        let height = reduced ? 540 : Self.preferredHeight
        let width = height * 16 / 9
        let megabits = reduced ? min(4, Self.preferredBitrate) : Self.preferredBitrate
        epoch += 1
        let configuration = ShellHLSConfiguration(width: width, height: height, fps: 60, bitrate: megabits * 1_000_000,
                                                  segment: activeSegment, epoch: epoch)
        guard let store else { return }
        let packager: any ShellStreamPackager = activePlan.part.map { ShellLLPackager(configuration: configuration, store: store, partTarget: $0) }
            ?? ShellHLSPackager(configuration: configuration, store: store)
        guard packager.start() else {
            ShellState.shared.message = L("Streaming AirPlay non disponibile: %@", packager.failure ?? "")
            stop()
            return
        }
        let capture = NWAirPlayCapture(width: Int32(width), height: Int32(height), fps: 60)
        capture.stamp = loopback
        let observer = frameObserver
        capture.onFrame = { @Sendable buffer, time, counter, gpu in
            packager.encode(buffer, time: time)
            observer?(counter, time, gpu)
        }
        self.packager = packager
        self.capture = capture
        activeHeight = height
        thermalReduced = reduced
        updateSource()
    }

    private func stopPipeline() {
        capture?.stop(); capture = nil
        packager?.stop(); packager = nil
        imageLink?.invalidate(); imageLink = nil
    }

    private func updateSource() {
        guard let capture else { return }
        var (layer, image) = Self.findGameSource()
        let composed = ShellSessionCenter.shared.current?.streamImage != nil
        if composed { layer = nil; image = nil } else if layer != nil { image = nil }
        if capture.metalSource !== layer { capture.metalSource = layer }
        var crop = CGRect(x: 0, y: 0, width: 1, height: 1)
        if let layer, let (view, rect) = ShellSessionCenter.shared.current?.streamPicture, layer.bounds.width > 0, layer.bounds.height > 0 {
            let r = layer.convert(rect, from: view.layer), b = layer.bounds
            crop = CGRect(x: r.minX / b.width, y: r.minY / b.height, width: r.width / b.width, height: r.height / b.height)
        }
        if capture.sourceRect != crop { capture.sourceRect = crop }
        imageSource = image
        if composed || image != nil, imageLink == nil {
            let link = CADisplayLink(target: ShellAirPlayImageTick.shared, selector: #selector(ShellAirPlayImageTick.tick))
            link.preferredFrameRateRange = CAFrameRateRange(minimum: 30, maximum: 60, preferred: 60)
            link.add(to: .main, forMode: .common)
            imageLink = link
        } else if !composed, image == nil {
            imageLink?.invalidate(); imageLink = nil
        }
    }

    fileprivate func imageTick() {
        guard let capture, let image = (ShellSessionCenter.shared.current?.streamImage ?? imageSource?.image)?.cgImage else { return }
        capture.submitImage(image, time: CACurrentMediaTime())
    }

    private func tick() {
        evaluate()
        guard phase != .off else { return }
        refreshRoute()
        updateSource()
        let reduce = ShellThermal.shared.mode == .saving
        let wantedHeight = reduce ? 540 : Self.preferredHeight
        if packager != nil, wantedHeight != activeHeight || (packager?.configuration.bitrate ?? 0) != (reduce ? min(4, Self.preferredBitrate) : Self.preferredBitrate) * 1_000_000 {
            stopPipeline(); startPipeline()
        }
        if player == nil, !loopback, simulatedTV == nil, let url = masterURL, streamReady { makePlayer(url) }
        if phase == .preparing, streamReady { phase = externalActive ? .streaming : .ready }
        if externalActive, phase != .streaming { externalChanged() }
        if phase == .ready, let player, sheetVisible, routeIsAirPlay, !nudged, CACurrentMediaTime() - armedAt > 3 {
            nudged = true
            player.volume = 0
            player.play()
        }
    }

    func debugPlaylist() -> String { store?.playlist() ?? "" }

    var streamReady: Bool {
        guard let store else { return false }
        return store.partTarget == nil ? store.segmentCount >= 2 : store.segmentCount >= 1 && store.partCount >= 1
    }

    private func makePlayer(_ url: URL) {
        let item = AVPlayerItem(url: url)
        let player = AVPlayer(playerItem: item)
        player.allowsExternalPlayback = true
        player.usesExternalPlaybackWhileExternalScreenIsActive = true
        player.preventsDisplaySleepDuringVideoPlayback = false
        self.player = player
        externalObservation = player.observe(\.isExternalPlaybackActive, options: [.new]) { _, _ in
            Task { @MainActor in ShellAirPlayStream.shared.externalChanged() }
        }
        if let window = UIApplication.shared.shellKeyWindow {
            let view = ShellPlayerLayerView(frame: CGRect(x: 0, y: 0, width: 2, height: 2))
            view.playerLayer.player = player
            view.alpha = 0.01
            view.isUserInteractionEnabled = false
            view.accessibilityElementsHidden = true
            window.addSubview(view)
            playerView = view
        }
    }

    fileprivate func externalChanged() {
        let active = externalActive
        if !active, CACurrentMediaTime() - freshenedAt < 5 { return }
        if active {
            let starting = phase != .streaming
            phase = .streaming
            refreshRoute()
            player?.volume = 1
            if starting, let player, let url = masterURL {
                freshenedAt = CACurrentMediaTime()
                player.replaceCurrentItem(with: AVPlayerItem(url: url))
            }
            player?.play()
        } else if phase == .streaming {
            phase = .ready
            player?.pause()
            lastWanted = CACurrentMediaTime()
        }
        applyAudio()
        ShellExternalScreen.shared.setStreamOwnsTV(active)
        evaluate()
    }

    private func applyAudio() {
        NWStreamAudioSetActive(true, externalActive || loopback)
        NWAirPlayCapture.refreshEngineTaps()
    }

    struct Statistics {
        var captured: UInt64 = 0, captureDropped: UInt64 = 0
        var encoded = 0, encodeDropped = 0, encodeMilliseconds = 0.0
        var segments = 0, segmentReadyDelay = 0.0, segmentBytes = 0.0, segmentDuration = 0.0
        var requests = 0, bytesSent = 0
        var audioGameFrames: Int64 = 0, audioSilenceFrames: Int64 = 0, audioPushed: UInt64 = 0
        var source = ""
        var diagnostics = ""
        var blockedRequests = 0, parts = 0, firstRequestDelay = -1.0
    }
    func statistics() -> Statistics {
        var s = Statistics()
        s.captured = capture?.capturedFrames ?? 0; s.captureDropped = capture?.droppedFrames ?? 0
        if let packager {
            let p = packager.statistics()
            s.encoded = p.encoded; s.encodeDropped = p.dropped; s.encodeMilliseconds = p.encodeMilliseconds
            s.audioGameFrames = p.audioGameFrames; s.audioSilenceFrames = p.audioSilenceFrames; s.diagnostics = p.diagnostics
        }
        if let store { let t = store.statistics(); s.segments = t.count; s.segmentReadyDelay = t.readyDelay; s.segmentBytes = t.bytes; s.segmentDuration = t.duration }
        if let server {
            s.requests = server.requests; s.bytesSent = server.bytesSent; s.blockedRequests = server.blockedRequests
            s.firstRequestDelay = server.firstRequest.map { $0 - armedAt } ?? -1
        }
        s.parts = store?.partCount ?? 0
        s.audioPushed = NWStreamAudioPushedFrames()
        s.source = capture?.metalSource != nil ? "metal" : imageSource != nil ? "image" : "none"
        return s
    }

    static func findGameSource() -> (CAMetalLayer?, UIImageView?) {
        var bestLayer: (CAMetalLayer, CGFloat)?
        var bestImage: (UIImageView, CGFloat)?
        let scenes = UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }.filter { $0.session.role == .windowApplication }
        for window in scenes.flatMap(\.windows) where !window.isHidden && !(window is ShellAirPlayOwnWindow) {
            func visit(_ layer: CALayer, hidden: Bool) {
                let hidden = hidden || layer.isHidden || layer.opacity < 0.05
                if !hidden, let metal = layer as? CAMetalLayer, metal.drawableSize.width > 0 {
                    let frame = layer.convert(layer.bounds, to: window.layer)
                    let area = frame.intersection(window.bounds).width * frame.intersection(window.bounds).height
                    if area > 10_000, area > (bestLayer?.1 ?? 0) { bestLayer = (metal, area) }
                }
                if !hidden, let view = layer.delegate as? UIImageView, view.image != nil, !(view.superview is ShellExternalContainer) {
                    let frame = view.convert(view.bounds, to: window)
                    let area = frame.intersection(window.bounds).width * frame.intersection(window.bounds).height
                    if area > 20_000, area > (bestImage?.1 ?? 0) { bestImage = (view, area) }
                }
                for sublayer in layer.sublayers ?? [] { visit(sublayer, hidden: hidden) }
            }
            visit(window.layer, hidden: false)
        }
        return (bestLayer?.0, bestImage?.0)
    }
}

final class ShellAirPlayImageTick: NSObject {
    @MainActor static let shared = ShellAirPlayImageTick()
    @MainActor @objc func tick() { ShellAirPlayStream.shared.imageTick() }
}

final class ShellPlayerLayerView: UIView {
    override class var layerClass: AnyClass { AVPlayerLayer.self }
    var playerLayer: AVPlayerLayer { layer as! AVPlayerLayer }
}

final class ShellAirPlayOwnWindow: UIWindow {}

extension UIApplication {
    @MainActor var shellKeyWindow: UIWindow? {
        let scene = connectedScenes.first { $0.session.role == .windowApplication } as? UIWindowScene
        return scene?.keyWindow ?? scene?.windows.first
    }
}

struct ShellAirPlayStreamSettings: View {
    @AppStorage(ShellAirPlayStream.heightKey) private var height = 720
    @AppStorage(ShellAirPlayStream.bitrateKey) private var bitrate = 6
    @AppStorage(ShellAirPlayStream.latencyKey) private var latency = ShellAirPlayStream.latency.rawValue
    @State private var stream = ShellAirPlayStream.shared
    var body: some View {
        Section {
            ShellPicker("Risoluzione", selection: $height) {
                Text(verbatim: "540p").tag(540)
                Text(verbatim: "720p").tag(720)
                Text(verbatim: "1080p").tag(1080)
            }
            .accessibilityIdentifier("nw.airplay.resolution")
            ShellPicker("Qualità video", selection: $bitrate) {
                Text("4 Mbps (Wi-Fi debole)").tag(4)
                Text("6 Mbps (consigliata)").tag(6)
                Text("8 Mbps (massima)").tag(8)
            }
            .accessibilityIdentifier("nw.airplay.bitrate")
            ShellPicker("Latenza", selection: $latency) {
                Text("Standard (più compatibile)").tag(ShellAirPlayStream.Latency.standard.rawValue)
                Text("Ridotta (sperimentale)").tag(ShellAirPlayStream.Latency.reduced.rawValue)
                Text("Minima (LL-HLS, sperimentale)").tag(ShellAirPlayStream.Latency.minimum.rawValue)
            }
            .accessibilityIdentifier("nw.airplay.latency")
            if stream.thermalReduced {
                ShellNote(.caution, "Telefono caldo: streaming a 540p finché non si raffredda.")
            }
        } header: {
            Text("Qualità dello streaming")
        } footer: {
            switch ShellAirPlayStream.Latency(rawValue: latency) ?? .standard {
            case .standard: ShellFootnote("Latenza: la TV mostra il gioco circa 4-5 secondi dopo l'iPhone. Adatto a filmati, scene e a chi guarda; per giocare guardando la TV usa la duplicazione schermo o un adattatore HDMI.")
            case .reduced: ShellFootnote("Latenza: la TV mostra il gioco alcuni secondi dopo l'iPhone (sulle smart TV anche 4-5 secondi). Se la TV si blocca o non parte, disattiva la latenza ridotta. Vale dal prossimo streaming.")
            case .minimum: ShellFootnote("Latenza minima: HLS a bassa latenza. Ne approfittano solo le TV che lo supportano; le altre lo riproducono con il ritardo normale e alcune potrebbero non avviarlo: in quel caso scegli Standard. Vale dal prossimo streaming.")
            }
        }
    }
}

#if NW_TOOLS_DEV_IMPORT
@MainActor
final class ShellAirPlayLoopback: NSObject {
    static let shared = ShellAirPlayLoopback()
    private var window: UIWindow?
    private var player: AVPlayer?
    private var output: AVPlayerItemVideoOutput?
    private var link: CADisplayLink?
    private var label: UILabel?
    private var latencies: [Double] = []
    private var created = 0.0, firstFrame = 0.0
    private var decoded = 0, unreadable = 0
    private var gpuTotal = 0.0, gpuCount = 0
    private let stamps = ShellStampLog()
    private var reportTimer: Timer?
    private var liveOffset: Double?
    private var arguments: [String] { ProcessInfo.processInfo.arguments }
    private func value(_ flag: String) -> String? {
        guard let index = arguments.firstIndex(of: flag), index + 1 < arguments.count else { return nil }
        return arguments[index + 1]
    }

    static let openSheet = Notification.Name("WayfinderAirPlayOpenSheet")

    func scheduleIfRequested() {
        let stream = ShellAirPlayStream.shared
        if let name = value("--nw-airplay-simulate-tv") { stream.simulatedTV = name }
        if let segment = value("--nw-airplay-segment").flatMap(Double.init) { stream.segmentOverride = segment }
        if let height = value("--nw-airplay-height").flatMap(Int.init) { UserDefaults.standard.set(height, forKey: ShellAirPlayStream.heightKey) }
        if let bitrate = value("--nw-airplay-bitrate").flatMap(Int.init) { UserDefaults.standard.set(bitrate, forKey: ShellAirPlayStream.bitrateKey) }
        if let offset = value("--nw-airplay-start-offset") { stream.startOffsetOverride = .some(Double(offset)) }
        if let latency = value("--nw-airplay-latency").flatMap(Int.init) { stream.latencyOverride = ShellAirPlayStream.Latency(rawValue: latency) }
        if let window = value("--nw-airplay-window").flatMap(Int.init) { stream.windowOverride = window }
        if let part = value("--nw-airplay-part").flatMap(Double.init) { stream.partOverride = part }
        if let delay = value("--nw-airplay-sheet").flatMap(Double.init) {
            DispatchQueue.main.asyncAfter(deadline: .now() + delay) {
                ShellSessionCenter.shared.current?.pauseMenuVisible = true
                DispatchQueue.main.asyncAfter(deadline: .now() + 1) { NotificationCenter.default.post(name: Self.openSheet, object: nil) }
            }
        }
        if stream.simulatedTV != nil {
            DispatchQueue.main.asyncAfter(deadline: .now() + (value("--nw-airplay-simulate-delay").flatMap(Double.init) ?? 4)) { stream.evaluate() }
        }
        guard let delay = value("--nw-airplay-loopback").flatMap(Double.init) else { return }
        liveOffset = value("--nw-airplay-live-offset").flatMap(Double.init)
        let stamps = self.stamps
        stream.frameObserver = { @Sendable counter, time, gpu in stamps.record(counter, time: time, gpu: gpu) }
        DispatchQueue.main.asyncAfter(deadline: .now() + delay) { self.begin() }
        if let duration = value("--nw-airplay-duration").flatMap(Double.init) {
            DispatchQueue.main.asyncAfter(deadline: .now() + delay + duration) { self.finish() }
        }
    }

    private func begin() {
        let stream = ShellAirPlayStream.shared
        stream.loopback = true
        created = CACurrentMediaTime()
        reportTimer = Timer.scheduledTimer(withTimeInterval: 2, repeats: true) { _ in
            MainActor.assumeIsolated { ShellAirPlayLoopback.shared.poll() }
        }
    }

    private func poll() {
        let stream = ShellAirPlayStream.shared
        if player == nil, let url = stream.masterURL, stream.phase != .preparing, stream.phase != .off { show(url) }

        writeReport(final: false)
    }

    private func show(_ url: URL) {
        guard let scene = UIApplication.shared.connectedScenes.first(where: { $0.session.role == .windowApplication }) as? UIWindowScene else { return }
        let bounds: CGRect
        if #available(iOS 26.0, *) { bounds = scene.effectiveGeometry.coordinateSpace.bounds } else { bounds = scene.coordinateSpace.bounds }
        let size = CGSize(width: 240, height: 135)
        let window = ShellAirPlayOwnWindow(windowScene: scene)
        window.frame = CGRect(x: (bounds.width - size.width) / 2, y: bounds.height * 0.5, width: size.width, height: size.height + 18)
        window.windowLevel = .alert + 1
        window.isUserInteractionEnabled = false
        window.backgroundColor = .black
        window.layer.borderColor = UIColor(ShellTheme.gold).cgColor
        window.layer.borderWidth = 2
        let controller = UIViewController()
        let view = ShellPlayerLayerView(frame: CGRect(origin: .zero, size: size))
        controller.view.addSubview(view)
        let label = UILabel(frame: CGRect(x: 4, y: size.height, width: size.width - 8, height: 18))
        label.font = .monospacedDigitSystemFont(ofSize: 10, weight: .semibold)
        label.textColor = UIColor(ShellTheme.gold)
        label.text = "HLS loopback"
        controller.view.addSubview(label)
        window.rootViewController = controller
        window.isHidden = false
        let item = AVPlayerItem(url: url)
        let output = AVPlayerItemVideoOutput(pixelBufferAttributes: [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA])
        item.add(output)
        if let liveOffset {
            item.automaticallyPreservesTimeOffsetFromLive = true
            item.configuredTimeOffsetFromLive = CMTime(seconds: liveOffset, preferredTimescale: 1000)
        }
        let player = AVPlayer(playerItem: item)
        player.isMuted = true
        player.allowsExternalPlayback = false
        view.playerLayer.player = player
        if let pause = value("--nw-airplay-loopback-pause").flatMap(Double.init) {
            DispatchQueue.main.asyncAfter(deadline: .now() + pause) { [weak player] in
                guard let player else { return }
                switch self.value("--nw-airplay-start-mode") ?? "fresh" {
                case "stale": player.play()
                default:
                    let fresh = AVPlayerItem(url: url)
                    let output = AVPlayerItemVideoOutput(pixelBufferAttributes: [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA])
                    fresh.add(output)
                    self.output = output
                    player.replaceCurrentItem(with: fresh)
                    player.play()
                }
            }
        } else {
            player.play()
        }
        let link = CADisplayLink(target: self, selector: #selector(frame(_:)))
        link.add(to: .main, forMode: .common)
        self.window = window; self.player = player; self.output = output; self.link = link; self.label = label
    }

    @objc private func frame(_ link: CADisplayLink) {
        guard let output else { return }
        let itemTime = output.itemTime(forHostTime: link.targetTimestamp)
        guard output.hasNewPixelBuffer(forItemTime: itemTime),
              let buffer = output.copyPixelBuffer(forItemTime: itemTime, itemTimeForDisplay: nil) else { return }
        if firstFrame == 0 { firstFrame = link.targetTimestamp }
        guard let counter = Self.readStamp(buffer) else { unreadable += 1; return }
        decoded += 1
        guard let captured = stamps.time(for: counter) else { return }
        let latency = link.targetTimestamp - captured
        latencies.append(latency)
        if latencies.count > 20_000 { latencies.removeFirst(5_000) }
        label?.text = String(format: "HLS loopback  %.2f s", latency)
    }

    nonisolated static func readStamp(_ buffer: CVPixelBuffer) -> UInt32? {
        CVPixelBufferLockBaseAddress(buffer, .readOnly)
        defer { CVPixelBufferUnlockBaseAddress(buffer, .readOnly) }
        guard let base = CVPixelBufferGetBaseAddress(buffer) else { return nil }
        let width = CVPixelBufferGetWidth(buffer), height = CVPixelBufferGetHeight(buffer), row = CVPixelBufferGetBytesPerRow(buffer)
        let cell = max(8, height / 40)
        guard cell * 34 <= width else { return nil }
        let y = height - cell / 2
        func luma(_ index: Int) -> Int {
            let x = index * cell + cell / 2
            let pixel = base.advanced(by: y * row + x * 4).assumingMemoryBound(to: UInt8.self)
            return (Int(pixel[0]) + 2 * Int(pixel[1]) + Int(pixel[2])) / 4
        }
        guard luma(0) > 170, luma(33) < 85 else { return nil }
        var value: UInt32 = 0
        for bit in 1...32 { value = (value << 1) | (luma(bit) > 128 ? 1 : 0) }
        return value
    }

    private func finish() {
        writeReport(final: true)
        link?.invalidate(); link = nil
        player?.pause(); player = nil
        window?.isHidden = true; window = nil
        reportTimer?.invalidate(); reportTimer = nil
        ShellAirPlayStream.shared.loopback = false
        ShellAirPlayStream.shared.stop()
    }

    private func writeReport(final: Bool) {
        let stream = ShellAirPlayStream.shared
        let s = stream.statistics()
        let sorted = latencies.sorted()
        func percentile(_ p: Double) -> Double { sorted.isEmpty ? 0 : sorted[min(sorted.count - 1, Int(Double(sorted.count - 1) * p))] }
        let gpu = stamps.gpuAverage()
        var item: [String: Any] = [:]
        if let current = player?.currentItem {
            item["status"] = current.status.rawValue
            item["error"] = current.error?.localizedDescription ?? ""
            if let event = current.accessLog()?.events.last {
                item["indicatedBitrate"] = event.indicatedBitrate
                item["observedBitrate"] = event.observedBitrate
                item["stalls"] = event.numberOfStalls
                item["startupTime"] = event.startupTime
                item["droppedVideoFrames"] = event.numberOfDroppedVideoFrames
            }
            if let error = current.errorLog()?.events.last { item["lastError"] = "\(error.errorStatusCode) \(error.errorComment ?? "")" }
            item["errors"] = (current.errorLog()?.events ?? []).suffix(12).map { "\($0.errorStatusCode) \($0.errorDomain) \($0.errorComment ?? "") \($0.uri ?? "")" }
            if let event = current.accessLog()?.events.last { item["accessURI"] = event.uri ?? "" }
        }
        let report: [String: Any] = [
            "final": final,
            "config": ["height": stream.activeHeight, "width": stream.activeHeight * 16 / 9, "bitrateMbps": ShellAirPlayStream.preferredBitrate,
                       "segment": stream.activeSegment, "startOffset": stream.startOffset ?? -1, "liveOffset": liveOffset ?? -1,
                       "latencyMode": stream.activePlan.latency.rawValue, "window": stream.activePlan.window, "part": stream.activePlan.part ?? -1,
                       "url": stream.masterURL?.absoluteString ?? ""],
            "latency": ["samples": latencies.count, "min": sorted.first ?? 0, "p50": percentile(0.5), "p90": percentile(0.9), "p95": percentile(0.95),
                        "max": sorted.last ?? 0, "mean": latencies.isEmpty ? 0 : latencies.reduce(0, +) / Double(latencies.count),
                        "last": latencies.last ?? 0],
            "player": item.merging(["firstFrameAfterStart": firstFrame > 0 ? firstFrame - created : -1, "decodedStamps": decoded, "unreadable": unreadable]) { $1 },
            "capture": ["frames": s.captured, "dropped": s.captureDropped, "gpuMsMean": gpu, "source": s.source],
            "encoder": ["frames": s.encoded, "dropped": s.encodeDropped, "encodeMsMean": s.encodeMilliseconds, "diagnostics": s.diagnostics],
            "segments": ["count": s.segments, "readyDelayMean": s.segmentReadyDelay, "bytesMean": s.segmentBytes, "durationMean": s.segmentDuration],
            "audio": ["gameFrames": s.audioGameFrames, "silenceFrames": s.audioSilenceFrames, "pushedFrames": s.audioPushed],
            "http": ["requests": s.requests, "bytesSent": s.bytesSent, "blocked": s.blockedRequests, "firstRequestAfterArm": s.firstRequestDelay],
            "parts": s.parts,
            "playlist": stream.debugPlaylist(),
            "phase": "\(stream.phase)", "thermal": ProcessInfo.processInfo.thermalState.rawValue,
        ]
        guard let folder = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first,
              let data = try? ShellJSON.data(report, options: [.prettyPrinted, .sortedKeys]) else { return }
        try? data.write(to: folder.appendingPathComponent("AirPlayLoopback.json"))
    }
}

final class ShellStampLog: @unchecked Sendable {
    private let lock = NSLock()
    private var times = [Double](repeating: 0, count: 8192)
    private var counters = [UInt32](repeating: 0, count: 8192)
    private var gpuTotal = 0.0, gpuCount = 0
    func record(_ counter: UInt32, time: Double, gpu: Double) {
        lock.lock(); defer { lock.unlock() }
        times[Int(counter % 8192)] = time; counters[Int(counter % 8192)] = counter
        gpuTotal += gpu; gpuCount += 1
    }
    func time(for counter: UInt32) -> Double? {
        lock.lock(); defer { lock.unlock() }
        return counters[Int(counter % 8192)] == counter ? times[Int(counter % 8192)] : nil
    }
    func gpuAverage() -> Double { lock.lock(); defer { lock.unlock() }; return gpuCount > 0 ? gpuTotal / Double(gpuCount) : 0 }
}
#endif
