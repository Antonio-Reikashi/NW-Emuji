// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import GameController
import QuartzCore
import SwiftUI
import UIKit

enum ShellPSPButtons {
    static let table: [ARMSX2PadButton: UInt32] = [
        .up: 0x10, .right: 0x20, .down: 0x40, .left: 0x80, .select: 0x1, .start: 0x8, .L1: 0x100, .R1: 0x200, .L2: 0x100, .R2: 0x200,
        .triangle: 0x1000, .circle: 0x2000, .cross: 0x4000, .square: 0x8000]
    static func mask(_ raw: Set<Int>) -> UInt32 {
        raw.reduce(0) { value, key in value | (ARMSX2PadButton(rawValue: key).flatMap { table[$0] } ?? 0) }
    }
    static func named(_ name: String) -> UInt32? {
        ["select": 0x1, "start": 0x8, "up": 0x10, "right": 0x20, "down": 0x40, "left": 0x80, "l": 0x100, "r": 0x200,
         "triangle": 0x1000, "circle": 0x2000, "cross": 0x4000, "square": 0x8000][name.lowercased()]
    }
}

final class ShellPSPStageView: UIView {
    private let shape = CAShapeLayer()
    var hole = CGRect.zero { didSet { if hole != oldValue { setNeedsLayout() } } }
    override init(frame: CGRect) {
        super.init(frame: frame)
        isUserInteractionEnabled = false
        backgroundColor = .clear
        shape.fillRule = .evenOdd
        shape.fillColor = UIColor(ShellTheme.stage).cgColor
        layer.addSublayer(shape)
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
    override func layoutSubviews() {
        super.layoutSubviews()
        CATransaction.begin(); CATransaction.setDisableActions(true)
        shape.frame = bounds
        let path = UIBezierPath(rect: bounds)
        if !hole.isEmpty { path.append(UIBezierPath(roundedRect: hole, cornerRadius: 14)) }
        shape.path = path.cgPath
        CATransaction.commit()
    }
}

private final class ShellPSPHostView: UIView {
    override func hitTest(_ point: CGPoint, with event: UIEvent?) -> UIView? {
        let hit = super.hitTest(point, with: event)
        return hit === self ? nil : hit
    }
}

@MainActor
final class ShellPSPHostController: ShellGameScreenController {
    fileprivate weak var session: ShellPSPSession?
    let pad = ShellPadView()
    private let stage = ShellPSPStageView()
    private let cover = ShellPictureCover()
    private(set) var chrome: ShellSessionChromeController?
    private var observers: [NSObjectProtocol] = []
    fileprivate private(set) var physical = false
    private var lastFrames = ShellChromeFrames()

    init(session: ShellPSPSession) {
        self.session = session
        super.init(nibName: nil, bundle: nil)
        chrome = ShellSessionChromeController(session: session)
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    override func loadView() { view = ShellPSPHostView() }

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = .clear
        stage.frame = view.bounds
        view.addSubview(stage)
        cover.layer.cornerRadius = 14
        cover.layer.cornerCurve = .continuous
        view.addSubview(cover)
        pad.console = .psp
        pad.input = { [weak self] raw, left, _ in
            guard let self else { return }
            self.session?.padInput(ShellPSPButtons.mask(raw), stick: left)
        }
        view.addSubview(pad)
        if let chrome {
            addChild(chrome)
            chrome.view.frame = view.bounds
            view.addSubview(chrome.view)
            chrome.didMove(toParent: self)
        }
        connectControllers()
        for name in ShellPhysicalPads.notifications + [ShellTurboOptions.changed] {
            observers.append(NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.connectControllers() }
            })
        }
    }

    fileprivate func watchFirstFrame() {
        cover.watch(ready: {
            guard let fps = NWPSPReadSpeed()?["fps"]?.doubleValue else { return false }
            return fps.isFinite && fps > 0
        }, holding: { [weak self] in
            guard let session = self?.session else { return true }
            return session.pauseMenuVisible || session.editingPad || session.graphicsPreparation() != nil
        })
    }

    fileprivate func detach() {
        for observer in observers { NotificationCenter.default.removeObserver(observer) }
        observers.removeAll()
        turbo.forEach { $0.end(playing: false) }
        turbo = []
        pad.releaseAll()
        if let chrome {
            chrome.willMove(toParent: nil)
            chrome.view.removeFromSuperview()
            chrome.removeFromParent()
        }
        chrome = nil
    }

    fileprivate func connectControllers() {
        let now = ShellPhysicalPads.inUse
        if now != physical { physical = now; session?.releaseInput() }
        connectTurbo()
        layoutNow()
    }

    private var turbo: [ShellTurboController] = []
    private func connectTurbo() {
        turbo.forEach { $0.end() }
        turbo = []
        guard chrome != nil, ShellTurboOptions.enabled else { return }
        let chosen = UserDefaults.standard.dictionary(forKey: "nw.psp.controller.mapping") ?? [:]
        let keys: Set<String> = ["cross", "circle", "square", "triangle", "l", "r"]
        turbo = GCController.controllers().filter(ShellPhysicalPads.isReal).compactMap(\.extendedGamepad).map { pad in
            let inputs: [(name: String, standard: String, button: GCControllerButtonInput?)] = [
                ("a", "cross", pad.buttonA), ("b", "circle", pad.buttonB), ("x", "square", pad.buttonX), ("y", "triangle", pad.buttonY),
                ("l1", "l", pad.leftShoulder), ("r1", "r", pad.rightShoulder), ("l2", "none", pad.leftTrigger), ("r2", "none", pad.rightTrigger),
                ("l3", "none", pad.leftThumbstickButton), ("r3", "none", pad.rightThumbstickButton), ("options", "select", pad.buttonOptions),
                ("menu", "start", pad.buttonMenu)]
            return ShellTurboController(inputs.compactMap { keys.contains(chosen[$0.name] as? String ?? $0.standard) ? $0.button : nil })
        }
    }

    override func viewDidLayoutSubviews() { super.viewDidLayoutSubviews(); layoutNow() }
    override func viewSafeAreaInsetsDidChange() { super.viewSafeAreaInsetsDidChange(); view.setNeedsLayout() }
    override func viewWillTransition(to size: CGSize, with coordinator: any UIViewControllerTransitionCoordinator) {
        super.viewWillTransition(to: size, with: coordinator)
        pad.releaseAll()
        coordinator.animate(alongsideTransition: { [weak self] _ in self?.fillContainer() }, completion: { [weak self] _ in self?.fillContainer() })
    }
    private func fillContainer() {
        guard let container = view.superview else { return }
        if view.frame != container.bounds { view.frame = container.bounds } else { layoutNow() }
    }

    private struct Placement: Equatable {
        var bounds: CGRect, safe: UIEdgeInsets, physical: Bool, editing: Bool, padVisible: Bool, external: Bool
    }
    private var placed: (placement: Placement, time: CFTimeInterval)?

    func layoutIfNeeded() {
        guard isViewLoaded, let session else { return }
        let now = CACurrentMediaTime()
        let placement = Placement(bounds: view.bounds, safe: view.window?.safeAreaInsets ?? view.safeAreaInsets, physical: physical,
                                  editing: session.editingPad, padVisible: session.padVisible, external: session.externalActive)
        updatePicture()
        if let placed, placed.placement == placement, now - placed.time < 1 { return }
        placed = (placement, now)
        layoutNow()
    }

    private func updatePicture() {
        guard let session else { return }
        let still = ShellPictureState.shown(session) && !session.pauseMenuVisible && !session.editingPad && !session.externalActive && !pad.isMoving
        if view.layer.shouldRasterize != still {
            view.layer.rasterizationScale = max(1, traitCollection.displayScale)
            view.layer.shouldRasterize = still
        }
    }

    func layoutNow() {
        guard isViewLoaded, let session, let chrome else { return }
        let size = view.bounds.size
        guard size.width > 0, size.height > 0 else { return }
        let safe = view.window?.safeAreaInsets ?? view.safeAreaInsets
        let editing = session.editingPad
        let landscape = size.width > size.height
        let hidden = !editing && !physical && !session.padVisible
        let frames = ShellSessionLayout.frames(size: size, safe: safe, aspect: ShellPSPSession.aspect, physical: landscape || (physical && !editing),
                                               padHidden: hidden, controller: physical && !editing)
        var clear = landscape && !hidden ? frames.picture.insetBy(dx: min(frames.picture.width * 0.24, 160), dy: 0) : frames.padExclusion
        if landscape, !frames.liveBand.isEmpty { clear = clear.union(frames.liveBand) }
        CATransaction.begin(); CATransaction.setDisableActions(true)
        stage.frame = view.bounds
        stage.hole = frames.picture
        cover.frame = frames.picture
        pad.frame = view.bounds
        pad.safe = safe
        pad.pictureOverride = clear
        pad.isHidden = !editing && physical
        pad.reserved = [landscape ? clear : frames.picture, frames.chromeLeft, frames.chromeRight, frames.fastForward].filter { !$0.isEmpty }
        chrome.view.frame = view.bounds
        CATransaction.commit()
        chrome.layout(frames)
        view.bringSubviewToFront(chrome.view)
        let placeholder = session.externalActive
        if chrome.model.externalPlaceholder != placeholder { chrome.model.externalPlaceholder = placeholder }
        if frames != lastFrames { lastFrames = frames; pad.releaseAll() }
        NWPSPSetHostViewport(frames.picture)
    }
}

@MainActor
@Observable
final class ShellPSPSession: ShellEmulatorSession {
    private static var running: ShellPSPSession?
    static var isRunning: Bool { running != nil }
    static let aspect: CGFloat = 480 / 272
    static let quickSlot = 0

    static func start(path: String, from host: UIViewController) {
        if let previous = running {
            if previous.onScreen { return }
            previous.finish()
        }
        let session = ShellPSPSession(path: path)
        running = session
        NWPSPSetHostChrome(session.host) { [weak session] _, _, _ in
            MainActor.assumeIsolated { session?.host.layoutIfNeeded() }
        }
        ShellSessionCenter.shared.begin(session)
        NWPSPStartWithIntro(host, path) { [weak session] boot in
            MainActor.assumeIsolated {
                guard let session, !session.closing, Self.running === session else { return }
                let start = { [weak session] in session?.host.watchFirstFrame(); boot() }
                if let chrome = session.host.chrome { chrome.playBootIntro(under: session.host.pad, then: start) }
                else { start() }
            }
        }
#if NW_TOOLS_DEV_IMPORT
        ShellPSPDev.sessionStarted(session)
#endif
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.5) { [weak session, weak host] in
            if let session, host?.presentedViewController == nil, !session.onScreen { session.finish() }
        }
    }

    private var onScreen: Bool { !closing && host.viewIfLoaded?.window != nil }

    let console = ShellConsole.psp
    let title: String
    static let supported: ShellSessionCapabilities = [.quickSave, .quickLoad, .saveSlots, .fastForward, .snapshot, .study, .restart,
                                                      .arrangePad, .controllerSettings, .consoleSettings, .padToggle]
    var capabilities: ShellSessionCapabilities { NWPSPCanSwapUMD() ? Self.supported.union(.discChange) : Self.supported }
    var pauseMenuVisible = false {
        didSet { if pauseMenuVisible != oldValue { releaseInput(); applyPause() } }
    }
    var editingPad = false {
        didSet {
            guard editingPad != oldValue else { return }
            releaseInput()
            host.pad.editing = editingPad
            if editingPad { pauseMenuVisible = false }
            applyPause()
            host.layoutNow()
        }
    }
    var controllerConnected: Bool { host.physical }
    var padVisible: Bool {
        get { ShellConsoleOptions(console: console).flag("visible", true) }
        set { ShellConsoleOptions(console: console).setPadVisible(newValue); host.layoutNow() }
    }

    @ObservationIgnored fileprivate var host: ShellPSPHostController!
    @ObservationIgnored private var observer: Any?
    @ObservationIgnored private var resignObserver: Any?
    @ObservationIgnored private var external: (container: ShellExternalContainer, view: ShellMetalLayerView, output: Int32)?
    @ObservationIgnored fileprivate var studying = false
    @ObservationIgnored private var studyWatch: Timer?
    @ObservationIgnored private var studySeen = false
    @ObservationIgnored private var closing = false
    fileprivate var externalActive: Bool { external != nil }

    private let path: String

    private init(path: String) {
        self.path = path
        let file = (path as NSString).lastPathComponent
        let folder = ((path as NSString).deletingLastPathComponent as NSString).lastPathComponent
        title = file.uppercased() == "EBOOT.PBP" && !folder.isEmpty ? folder : (file as NSString).deletingPathExtension
        host = ShellPSPHostController(session: self)
        observer = NotificationCenter.default.addObserver(forName: Notification.Name("NWPSPVisibilityChanged"), object: nil, queue: .main) { [weak self] note in
            guard (note.object as? NSNumber)?.boolValue == false else { return }
            MainActor.assumeIsolated { self?.finish() }
        }
        resignObserver = NotificationCenter.default.addObserver(forName: UIApplication.willResignActiveNotification, object: nil, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated {
                if let self, ShellSessionCenter.shared.hosted === self, !self.editingPad, !self.studying { self.pauseMenuVisible = true }
            }
        }
    }

    private func finish() {
        guard !closing else { return }
        for item in [observer, resignObserver].compactMap({ $0 }) { NotificationCenter.default.removeObserver(item) }
        observer = nil; resignObserver = nil
        studyWatch?.invalidate(); studyWatch = nil
        pulseTimer?.invalidate(); pulseTimer = nil
        closing = true
        host.detach()
        attachExternal(nil)
        ShellSessionCenter.shared.end(self)
        ShellSessionExit.shared.finish(self)
        NWPSPSetHostChrome(nil, nil)
        NWPSPShutdown()
#if NW_TOOLS_DEV_IMPORT
        ShellPSPDev.sessionEnded()
#endif
        if Self.running === self { Self.running = nil }
    }

    @ObservationIgnored private var padBits: UInt32 = 0
    @ObservationIgnored private var padStick = CGPoint.zero
    @ObservationIgnored private var pulse: (bits: UInt32, until: CFTimeInterval) = (0, 0)
    @ObservationIgnored private var pulseTimer: Timer?

    fileprivate func padInput(_ bits: UInt32, stick: CGPoint) {
        padBits = bits; padStick = stick
        pushInput()
    }
    private func pushInput() {
        var bits = padBits
        if CACurrentMediaTime() < pulse.until { bits |= pulse.bits }
        NWPSPSetButtons(bits)
        NWPSPSetAnalog(Float(padStick.x), Float(-padStick.y))
    }
    fileprivate func releaseInput() {
        padBits = 0; padStick = .zero; pulse = (0, 0)
        host?.pad.releaseAll()
        NWPSPSetButtons(0); NWPSPSetAnalog(0, 0)
    }
    fileprivate func press(_ bits: UInt32, seconds: Double) {
        pulse = (bits, CACurrentMediaTime() + seconds)
        pushInput()
        pulseTimer?.invalidate()
        pulseTimer = Timer.scheduledTimer(withTimeInterval: seconds, repeats: false) { [weak self] _ in
            MainActor.assumeIsolated { self?.pulse = (0, 0); self?.pushInput() }
        }
    }

    private func applyPause() { NWPSPSetPaused(pauseMenuVisible || editingPad || studying) }

#if NW_TOOLS_DEV_IMPORT
    var devFrameCounter: UInt64? { NWPSPReadSpeed()?["vblanks"]?.uint64Value }
#endif
    func setFastForward(multiplier: Int, silent: Bool) { NWPSPSetSpeed(Int32(max(1, multiplier)), silent) }
    var fastForwardGame: String? {
        let id = NWPSPConfigInfo()?["game"] as? String ?? ""
        return id.isEmpty ? nil : Self.fastForwardKey(id)
    }
    static func fastForwardKey(_ game: String) -> String { "psp:" + game }
    func manualSlots(_ ready: @escaping @MainActor (ShellManualSlots?) -> Void) {
        NWPSPStateDirectory { path in
            Task { @MainActor in
                guard let path, let files = ShellStateFiles(first: path, ending: "0.ppst"), files.prefix.hasSuffix("_") else { ready(nil); return }
                let beside: @Sendable (Int, String) -> URL = { files.url($0).deletingPathExtension().appendingPathExtension($1) }
                ready(ShellManualSlots(files: files,
                    save: { slot, done in NWPSPSaveSlot(slot, false) { ok in Task { @MainActor in done(ok) } } },
                    load: { slot, done in NWPSPSaveSlot(slot, true) { ok in Task { @MainActor in done(ok) } } },
                    nativePreview: { try? Data(contentsOf: beside($0, "jpg")) },
                    check: { ShellStateCheck.psp(files.url($0)) },
                    elsewhere: {
                        let disc = files.prefix.prefix { $0 != "_" } + "_"
                        return ShellForeignSlot.beside(files, start: String(disc)) { .otherEdition($0.split(separator: "_").joined(separator: " ")) }
                    },
                    companions: { slot in ["jpg", "undo.ppst", "undo.jpg"].map { beside(slot, $0) } }))
            }
        }
    }
    func quickSave(_ done: @escaping @MainActor (Bool) -> Void) {
        NWPSPSaveSlot(Self.quickSlot, false) { ok in MainActor.assumeIsolated { done(ok) } }
    }
    func quickLoad(_ done: @escaping @MainActor (Bool) -> Void) {
        NWPSPSaveSlot(Self.quickSlot, true) { ok in MainActor.assumeIsolated { done(ok) } }
    }
    func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        NWPSPCaptureFrame { image in MainActor.assumeIsolated { done(image) } }
    }

    func study() {
        guard !studying, !closing, host.presentedViewController == nil, host.parent?.presentedViewController == nil else { return }
        studying = true
        releaseInput()
        applyPause()
        NWPSPCaptureFrame { [weak self] image in
            MainActor.assumeIsolated {
                guard let self else { return }
                guard let image, let presenter = self.host.parent ?? UIApplication.shared.shellTopController else {
                    self.studyClosed()
                    ShellState.shared.message = L("Non riesco a catturare l'immagine del gioco.")
                    return
                }
                ShellStudy.open(image: image, from: presenter) { [weak self] in self?.studyClosed() }
                self.studySeen = false
                self.studyWatch?.invalidate()
                self.studyWatch = Timer.scheduledTimer(withTimeInterval: 0.5, repeats: true) { [weak self] _ in
                    MainActor.assumeIsolated {
                        guard let self, self.studying else { return }
                        if presenter.presentedViewController != nil { self.studySeen = true } else if self.studySeen { self.studyClosed() }
                    }
                }
            }
        }
    }
    private func studyClosed() {
        studyWatch?.invalidate(); studyWatch = nil
        guard studying else { return }
        studying = false
        applyPause()
    }

    func restart() {
        pauseMenuVisible = false
        releaseInput()
        NWPSPReset()
    }
    func quit() {
        guard !closing else { return }
        ShellSessionExit.shared.begin(self)
        DispatchQueue.main.asyncAfter(deadline: .now() + 8) { [weak self] in
            guard let self, !self.closing, Self.running === self else { return }
            ShellSessionExit.shared.cancel(self)
        }
        releaseInput()
        pauseMenuVisible = false
        editingPad = false
        if let player = host.parent, player.presentedViewController != nil {
            player.dismiss(animated: false) { NWPSPReturnToLibrary() }
        } else {
            NWPSPReturnToLibrary()
        }
    }
    func graphicsPreparation() -> (prepared: Int, total: Int)? { ShellGraphicsPreparation(NWPSPGraphicsPreparation()) }
    func skipGraphicsPreparation() { NWPSPSkipGraphicsPreparation() }
    func shaderWork() -> ShellShaderWork? {
        NWPSPReadDiagnostics()?["pipelines"].map { ShellShaderWork(stamp: $0.uint64Value) }
    }

    func readFPS() -> ShellFPSReading {
        if pauseMenuVisible || editingPad { return .paused }
        let values = NWPSPReadSpeed() ?? [:]
        guard let fps = values["fps"]?.doubleValue else { return .unavailable }
        if values["paused"]?.boolValue == true { return .paused }
        return .make(fps: fps, speedPercent: values["speed"]?.doubleValue)
    }
    func sheet(_ kind: ShellSessionSheet) -> AnyView? {
        let target = host
        switch kind {
        case .controls:
            return AnyView(NavigationStack { ShellConsoleControllerSettings(console: console) }
                .onDisappear { [weak target] in target?.pad.reload(); target?.connectControllers() })
        case .settings:
            return AnyView(ShellSettingsView.console { ShellPSPSettings(inGame: true) }
                .onDisappear { [weak target] in target?.layoutNow() })
        case .states: return AnyView(ShellManualSlotSheet(session: self, mode: .load))
        case .disc: return AnyView(ShellUMDPicker(current: path) { [weak self] url in
            NWPSPSwapUMD(url.path) { ok in
                if !ok { ShellState.shared.notify("Il gioco non accetta un altro UMD in questo momento.") }
            }
            self?.pauseMenuVisible = false
        })
        default: return nil
        }
    }
    func resetPadArrangement(landscape: Bool) {
        ShellPadCustom.reset(landscape: landscape, layout: ShellConsoleOptions(console: console).layout, console: console)
    }

    func attachExternal(_ container: ShellExternalContainer?) {
        if let current = external, current.container !== container {
            NWPSPRemoveExternalOutput(current.output)
            current.view.removeFromSuperview()
            current.container.onLayout = nil
            external = nil
            host.layoutNow()
        }
        guard let container, external == nil else { return }
        let view = ShellMetalLayerView()
        container.addSubview(view)
        external = (container, view, 0)
        host.layoutNow()
        container.onLayout = { [weak self] container in
            MainActor.assumeIsolated { self?.layoutExternal(container) }
        }
        container.setNeedsLayout()
    }

    private func layoutExternal(_ container: ShellExternalContainer) {
        guard var current = external, current.container === container else { return }
        current.view.frame = container.fit(aspect: Self.aspect)
        let scale = container.screenScale
        current.view.contentScaleFactor = scale
        let width = Int32(current.view.bounds.width * scale), height = Int32(current.view.bounds.height * scale)
        guard width > 0, height > 0 else { return }
        if current.output == 0 {
            current.output = NWPSPAddExternalOutput(current.view.metalLayer, width, height)
            external = current
        } else {
            NWPSPResizeExternalOutput(current.output, width, height)
        }
    }

    var conventionsScope: String? {
        let game = NWPSPConfigInfo()?["game"] as? String ?? ""
        return game.isEmpty ? nil : "psp:" + game
    }

    var streamPicture: (view: UIView, rect: CGRect)? {
        guard let view = host.viewIfLoaded, let chrome = host.chrome else { return nil }
        let rect = chrome.model.frames.picture
        return rect.isEmpty ? nil : (view, rect)
    }

    func applyThermal(_ mode: ShellThermal.Mode) {}
}

final class ShellMetalLayerView: UIView {
    override class var layerClass: AnyClass { CAMetalLayer.self }
    var metalLayer: CAMetalLayer { layer as! CAMetalLayer }
    override init(frame: CGRect) {
        super.init(frame: frame)
        backgroundColor = .black
        layer.isOpaque = true
        isUserInteractionEnabled = false
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
}

struct ShellSheetFrame<Content: View>: View {
    let title: LocalizedStringKey
    @ViewBuilder let content: () -> Content
    @Environment(\.dismiss) private var dismiss
    var body: some View {
        NavigationStack {
            content()
                .navigationTitle(title)
                .navigationBarTitleDisplayMode(.inline)
                .shellCloseButton()
        }
    }
}

struct ShellDismissing<Content: View>: View {
    @ViewBuilder let content: (@escaping () -> Void) -> Content
    @Environment(\.dismiss) private var dismiss
    var body: some View { content { dismiss() } }
}

#if NW_TOOLS_DEV_IMPORT
extension ShellPSPSession {
    private static var devBooted = false
    static func devBootIfRequested() {
        guard !devBooted else { return }
        devBooted = true
        let arguments = ProcessInfo.processInfo.arguments
        guard let index = arguments.firstIndex(of: "--nw-psp-boot"), index + 1 < arguments.count else { return }
        var path = arguments[index + 1]
        if !path.hasPrefix("/"), let documents = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first {
            path = documents.appendingPathComponent(path).path
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + 2) {
            guard let host = UIApplication.shared.shellTopController else { return }
            ShellState.shared.startPSP(path: path)
            _ = host
        }
    }
}
#endif

#if NW_TOOLS_DEV_IMPORT
@MainActor
enum ShellPSPDev {
    private static var timer: Timer?
    private static weak var session: ShellPSPSession?
    private static var documents: URL { FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0] }

    static func sessionStarted(_ session: ShellPSPSession) {
        self.session = session
        guard timer == nil else { return }
        timer = Timer.scheduledTimer(withTimeInterval: 0.5, repeats: true) { _ in MainActor.assumeIsolated { poll() } }
    }
    static func sessionEnded() { session = nil }

    private static func poll() {
        let request = documents.appendingPathComponent("psp-control.request")
        if let command = try? String(contentsOf: request, encoding: .utf8) {
            try? FileManager.default.removeItem(at: request)
            run(command.trimmingCharacters(in: .whitespacesAndNewlines))
        }
        sample()
    }
    private static func run(_ command: String) {
        let parts = command.split(separator: ":").map(String.init)
        guard let verb = parts.first else { return }
        switch verb {
        case "press" where parts.count > 1:
            if let bits = ShellPSPButtons.named(parts[1]) { session?.press(bits, seconds: parts.count > 2 ? Double(parts[2]) ?? 0.25 : 0.25) }
        case "pause": session?.pauseMenuVisible = true
        case "resume": session?.pauseMenuVisible = false
        case "quit": session?.quit()
        case "study": session?.study()
        case "fast": if let session { ShellFastForward.shared.press(session) }
        case "stick" where parts.count > 2:
            let x = Double(parts[1]) ?? 0, y = Double(parts[2]) ?? 0, seconds = parts.count > 3 ? Double(parts[3]) ?? 0.5 : 0.5
            session?.padInput(0, stick: CGPoint(x: x, y: -y))
            DispatchQueue.main.asyncAfter(deadline: .now() + seconds) { session?.padInput(0, stick: .zero) }
        case "set" where parts.count > 3:
            let ok = NWPSPConfigSetForScope(parts[1], NSNumber(value: Double(parts[2]) ?? 0), parts[3] != "game")
            let info = NWPSPConfigInfo() ?? [:]
            let report: [String: Any] = ["ok": ok, "game": info["game"] ?? "", "gameProfile": info["gameProfile"] ?? false,
                                         "global": NWPSPConfigValuesForScope(true) ?? [:], "effective": NWPSPConfigValuesForScope(false) ?? [:]]
            if let data = try? ShellJSON.data(report, options: [.prettyPrinted, .sortedKeys]) {
                try? data.write(to: documents.appendingPathComponent("PSPPlay-settings.json"))
            }
        case "use-global": _ = NWPSPConfigDeleteGameProfile()
        case "qsave": session?.quickSave { _ in }
        case "qload": session?.quickLoad { _ in }
        case "boot":
            let arguments = ProcessInfo.processInfo.arguments
            if let index = arguments.firstIndex(of: "--nw-psp-boot"), index + 1 < arguments.count { ShellState.shared.startPSP(path: arguments[index + 1]) }
        case "arrange": session?.editingPad = true
        case "arrange-off": session?.editingPad = false
        case "settings", "controls":
            ShellPSPSettings.devScrollTarget = parts.count > 1 ? parts[1] : nil
            guard let session, let view = session.sheet(verb == "settings" ? .settings : .controls),
                  let presenter = session.host.parent ?? UIApplication.shared.shellTopController else { return }
            let sheet = UIHostingController(rootView: view.preferredColorScheme(.dark))
            presenter.present(sheet, animated: true)
        case "dismiss-top":
            if let top = UIApplication.shared.shellTopController, top.presentingViewController != nil,
               top !== session?.host.parent { top.dismiss(animated: true) }
        case "landscape", "portrait":
            let scene = UIApplication.shared.connectedScenes.first { $0.session.role == .windowApplication } as? UIWindowScene
            scene?.requestGeometryUpdate(.iOS(interfaceOrientations: verb == "landscape" ? .landscapeRight : .portrait))
        default: break
        }
    }
    private static var lastSample: CFTimeInterval = 0
    private static func sample() {
        guard let session, CACurrentMediaTime() - lastSample >= 0.5, let host = session.host, host.isViewLoaded, let chrome = host.chrome else { return }
        lastSample = CACurrentMediaTime()
        func rect(_ r: CGRect) -> [Double] { [Double(r.minX), Double(r.minY), Double(r.width), Double(r.height)].map { ($0 * 10).rounded() / 10 } }
        let speed = NWPSPReadSpeed() ?? [:]
        let point: [String: Any] = [
            "t": Date().timeIntervalSince1970, "size": rect(host.view.bounds), "picture": rect(chrome.model.frames.picture),
            "chromeLeft": rect(chrome.model.frames.chromeLeft), "chromeRight": rect(chrome.model.frames.chromeRight),
            "padHidden": host.pad.isHidden, "padControls": host.pad.controlFrames.map(rect), "physical": host.physical,
            "pauseMenu": session.pauseMenuVisible, "editing": session.editingPad, "studying": session.studying,
            "external": session.externalActive, "fps": speed["fps"] ?? 0, "speed": speed["speed"] ?? 0, "paused": speed["paused"] ?? false,
            "buttons": speed["buttons"] ?? 0, "analog": [speed["analogX"] ?? 0, speed["analogY"] ?? 0]]
        if let data = try? ShellJSON.data(point, options: [.prettyPrinted, .sortedKeys]) {
            try? data.write(to: documents.appendingPathComponent("PSPPlay-runtime.json"), options: .atomic)
        }
    }
}
#endif

struct ShellUMDPicker: View {
    let current: String
    let choose: (URL) -> Void
    @Environment(\.dismiss) private var dismiss

    private var discs: [NWPlayerGame] {
        let currentURL = URL(fileURLWithPath: current).standardizedFileURL
        let stem = Self.stem(currentURL.gameTitle)
        return NWPlayerLibrary.games()
            .filter { $0.system == .psp && ["iso", "cso", "chd"].contains($0.url.pathExtension.lowercased()) && $0.url.standardizedFileURL != currentURL }
            .sorted { (Self.stem($0.title) == stem ? 0 : 1, $0.title) < (Self.stem($1.title) == stem ? 0 : 1, $1.title) }
    }

    private static func stem(_ title: String) -> String {
        title.replacingOccurrences(of: #"\s*\((?:Disc|UMD)\s*[0-9][^)]*\)"#, with: "", options: [.regularExpression, .caseInsensitive])
    }

    var body: some View {
        ShellSheetFrame(title: "Cambia UMD") {
            ShellForm {
                Section {
                    ForEach(discs) { disc in
                        Button {
                            dismiss()
                            choose(disc.url)
                        } label: { Label(disc.title, systemImage: "opticaldisc") }
                    }
                } footer: {
                    ShellFootnote(L("Il gioco chiede un altro UMD: scegli il disco che vuoi mettere nel lettore. Salvataggi e progressi restano quelli del gioco."))
                }
            }
        }
    }
}
