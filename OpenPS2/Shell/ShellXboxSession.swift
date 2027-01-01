// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import AVFoundation
import GameController
import SwiftUI
import UIKit

enum ShellXboxHost {
    static var dataRoot: URL { NWStorage.engine("Xbox") }
    static let cacheRoot = NWStorage.prepared("Xbox")
    static var gamesFolder: URL {
        NWStorage.documents.appendingPathComponent("Games", isDirectory: true).appendingPathComponent("Xbox", isDirectory: true)
    }
    static let types: Set<String> = ["iso", "xiso", "cso", "cci", "chd"]
    static let coreQueue = DispatchQueue(label: "nw.xbox.session", qos: .userInitiated)
    static let captureQueue = DispatchQueue(label: "nw.xbox.capture", qos: .userInitiated)

    struct Title {
        var name: String
        var titleID: UInt32
    }

    nonisolated static func probe(_ url: URL) -> (title: Title?, error: String?) {
        var info = xboxc_title()
        let result = xboxc_probe(url.path, &info)
        if result == Int32(XBOXC_E_UNSUPPORTED) { return (nil, XL("Il motore Xbox non è disponibile in questa versione.")) }
        guard result == 0 else { return (nil, nil) }
        let name = withUnsafeBytes(of: info.name) { raw in String(decoding: raw.prefix(while: { $0 != 0 }), as: UTF8.self) }
        return (Title(name: name, titleID: info.title_id), nil)
    }

    nonisolated static func partNumber(_ url: URL) -> Int? {
        guard ["cso", "cci"].contains(url.pathExtension.lowercased()) else { return nil }
        let part = url.deletingPathExtension().pathExtension
        guard part.count == 1, let number = Int(part), number > 0 else { return nil }
        return number
    }

    nonisolated static func parts(_ url: URL) -> [URL] {
        guard partNumber(url) == 1 else { return [url] }
        let base = url.deletingPathExtension().deletingPathExtension()
        return [url] + (2...9).map { base.appendingPathExtension(String($0)).appendingPathExtension(url.pathExtension) }
            .prefix { FileManager.default.fileExists(atPath: $0.path) }
    }

    nonisolated static func isLaterPart(_ url: URL) -> Bool {
        guard let part = partNumber(url), part > 1 else { return false }
        let first = url.deletingPathExtension().deletingPathExtension().appendingPathExtension("1").appendingPathExtension(url.pathExtension)
        return FileManager.default.fileExists(atPath: first.path)
    }

    nonisolated static func title(of url: URL) -> String {
        partNumber(url) == 1 ? url.deletingPathExtension().deletingPathExtension().lastPathComponent
            : url.deletingPathExtension().pathExtension.lowercased() == "xiso" ? url.deletingPathExtension().deletingPathExtension().lastPathComponent : url.gameTitle
    }

    static func profileName(_ game: NWPlayerGame) -> String { title(of: game.url) }
    static func prefs(for game: NWPlayerGame) -> ShellXboxPrefs { ShellXboxPrefs(game: profileName(game)) }

    @MainActor static func runningPrefs() -> ShellXboxPrefs {
        let running = ShellXboxSession.current?.game.map { prefs(for: $0) } ?? ShellXboxPrefs()
        return running.hasProfile ? running : ShellXboxPrefs()
    }

    @MainActor static func frameGenStore() -> ShellFrameGenStore {
        let target = runningPrefs()
        return ShellFrameGenStore(read: { ShellFrameGenMode(rawValue: target.frameGen) ?? .off },
                                  write: { target.frameGen = $0.rawValue; _ = xboxc_set_frame_gen(Int32($0.rawValue)) },
                                  offersSaver: false)
    }

    @MainActor static func drawnScale(_ prefs: ShellXboxPrefs) -> Int32 {
        let target = prefs.resolutionScale
        let mode = ShellUpscaleMode(rawValue: prefs.upscaleMode) ?? .off
        let drawn = mode == .off ? target : ShellUpscaleMode.scale(level: mode.rawValue, target: target)
        return Int32(max(1, min(3, drawn)))
    }

    static func applyLiveSettings(_ prefs: ShellXboxPrefs) {
        _ = xboxc_set_upscale(Int32(prefs.upscaleMode))
        _ = xboxc_set_frame_gen(Int32(prefs.frameGen))
    }

    nonisolated static func captureFrame() -> UIImage? {
        var width: UInt32 = 0, height: UInt32 = 0
        guard xboxc_capture_frame(nil, 0, &width, &height) >= 0, width > 0, height > 0 else { return nil }
        let byteCount = Int(width) * Int(height) * 4
        var data = Data(count: byteCount)
        let result = data.withUnsafeMutableBytes { buffer in
            xboxc_capture_frame(buffer.bindMemory(to: UInt8.self).baseAddress, UInt32(byteCount), &width, &height)
        }
        guard result == 0, let provider = CGDataProvider(data: data as CFData),
              let image = CGImage(width: Int(width), height: Int(height), bitsPerComponent: 8, bitsPerPixel: 32,
                                  bytesPerRow: Int(width) * 4, space: CGColorSpaceCreateDeviceRGB(),
                                  bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue),
                                  provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent)
        else { return nil }
        return UIImage(cgImage: image)
    }
}

final class ShellXboxGameController: ShellGameScreenController {
    static let aspect: CGFloat = 4 / 3

    let game: NWPlayerGame
    let gameTitle: String
    fileprivate private(set) var session: ShellXboxSession!
    private let stage = UIView()
    private let gameView = ShellMetalLayerView()
    private let renderLayer = CAMetalLayer()
    private let cover = ShellPictureCover()
    private let pad = ShellPadView()
    private var chrome: ShellSessionChromeController?
    private var observers: [NSObjectProtocol] = []
    private var physical = false
    private var started = false
    fileprivate var running = false
    private var booted = false
    private var closing = false
    private let screenExit = ShellScreenExit()
    private var padRaw: Set<Int> = []
    private var padLeft = CGPoint.zero, padRight = CGPoint.zero
    private var link: CADisplayLink?
    private var stateTimer: Timer?
    private weak var externalContainer: ShellExternalContainer?
    private var thermalCap: ShellDisplayRateCap?
    private var lastPictureSize = CGSize.zero
    private var lastPictureScale: CGFloat = 0
    private(set) var startedScale: Int32 = 0
    private var pictureAspect = ShellXboxGameController.aspect
    private var swapButtons = false { didSet { pad.swapsKeyboardFaces = swapButtons } }

    init(game: NWPlayerGame, title: String) {
        self.game = game
        gameTitle = title
        super.init(nibName: nil, bundle: nil)
        modalPresentationStyle = .fullScreen
        session = ShellXboxSession(controller: self, title: title)
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    override var supportedInterfaceOrientations: UIInterfaceOrientationMask { .allButUpsideDown }
    override func viewSafeAreaInsetsDidChange() { super.viewSafeAreaInsetsDidChange(); view.setNeedsLayout() }

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = UIColor(ShellTheme.stage)
        stage.backgroundColor = .black
        stage.layer.cornerRadius = 14
        stage.layer.cornerCurve = .continuous
        stage.clipsToBounds = true
        view.addSubview(stage)
        renderLayer.contentsScale = pictureScale
        renderLayer.framebufferOnly = true
        renderLayer.backgroundColor = UIColor.black.cgColor
        gameView.layer.addSublayer(renderLayer)
        attachGameView()
        pad.console = .xbox
        pad.game = ShellXboxHost.profileName(game)
        pad.input = { [weak self] raw, left, right in
            guard let self else { return }
            self.padRaw = raw; self.padLeft = left; self.padRight = right
            self.pushInput()
        }
        view.addSubview(pad)
        installChrome()
        connectControllers()
        for name in ShellPhysicalPads.notifications {
            observers.append(NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.connectControllers() }
            })
        }
    }

    override func viewDidAppear(_ animated: Bool) {
        super.viewDidAppear(animated)
        guard !started else { return }
        started = true
        view.layoutIfNeeded()
        chrome?.playBootIntro(under: pad) { [weak self] in
            guard let self, !self.closing else { return }
            self.boot()
        }
    }

    private func boot() {
        let layer = Unmanaged.passUnretained(renderLayer).toOpaque()
        let size = renderLayer.drawableSize
        let path = game.url.standardizedFileURL.path
        try? FileManager.default.createDirectory(at: ShellXboxHost.dataRoot, withIntermediateDirectories: true)
        try? FileManager.default.createDirectory(at: ShellXboxHost.cacheRoot, withIntermediateDirectories: true)
        let data = ShellXboxHost.dataRoot.path, cache = ShellXboxHost.cacheRoot.path
        let log = ShellXboxHost.cacheRoot.appendingPathComponent("engine.log").path
        let prefs = ShellXboxHost.prefs(for: game)
        let language = prefs.consoleLanguage, wide: Int32 = prefs.widescreen ? 1 : 0, high: Int32 = prefs.highDefinition ? 1 : 0
        let drawnScale = ShellXboxHost.drawnScale(prefs), upscale = Int32(prefs.upscaleMode), frameGen = Int32(prefs.frameGen)
        swapButtons = prefs.swapFaces
        startedScale = drawnScale
        pictureAspect = prefs.widescreen ? 16 / 9 : Self.aspect
        view.setNeedsLayout()
        cover.watch(ready: { [weak self] in
            guard let self, self.running else { return false }
            var stats = xboxc_stats()
            return xboxc_get_stats(&stats) == 0 && stats.frames > 0
        }, holding: { [weak self] in
            guard let self else { return true }
            return self.session.pauseMenuVisible || self.session.editingPad || self.session.graphicsPreparation() != nil
        })
        running = true
        ShellXboxHost.coreQueue.async { [self] in
            var result: Int32 = data.withCString { dataPtr in
                cache.withCString { cachePtr in
                    log.withCString { logPtr in
                        var options = xboxc_options()
                        options.data_dir = dataPtr
                        options.cache_dir = cachePtr
                        options.log_path = logPtr
                        options.language = language
                        options.widescreen = wide
                        options.high_definition = high
                        options.resolution_scale = drawnScale
                        return xboxc_create(&options)
                    }
                }
            }
            if result == 0 {
                _ = xboxc_set_upscale(upscale)
                _ = xboxc_set_frame_gen(frameGen)
                _ = xboxc_set_surface(layer, UInt32(size.width), UInt32(size.height))
                result = xboxc_run(path)
            }
            let reason = String(cString: xboxc_last_error())
            DispatchQueue.main.async {
                MainActor.assumeIsolated {
                    if result != 0 { self.coreFailed(result: result, reason: reason) } else { self.coreStarted() }
                }
            }
        }
        ShellLibraryMemory.played(game.id)
    }

    private func coreStarted() {
        guard !closing else { stopEngine(); return }
        booted = true
        stateTimer?.invalidate()
        stateTimer = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated {
                guard let self, self.running else { return }
                var stats = xboxc_stats()
                if xboxc_get_stats(&stats) == 0, stats.state == Int32(XBOXC_STATE_ENDED) {
                    self.close()
                } else if stats.aspect > 0.5, abs(CGFloat(stats.aspect) - self.pictureAspect) > 0.02 {
                    self.pictureAspect = CGFloat(stats.aspect)
                    self.view.setNeedsLayout()
                }
            }
        }
    }

    private func coreFailed(result: Int32, reason: String) {
        running = false
        ShellState.shared.message = result == Int32(XBOXC_E_UNSUPPORTED)
            ? XL("Il motore Xbox non è disponibile in questa versione.")
            : ShellEngineMessage.failure(.xbox, opening: XL("Impossibile avviare il gioco Xbox."), reason: reason)
        close()
    }

    private func attachGameView() {
        gameView.removeFromSuperview()
        gameView.frame = stage.bounds
        gameView.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        stage.addSubview(gameView)
        cover.frame = stage.bounds
        cover.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        stage.addSubview(cover)
        surfaceChanged()
    }

    private func installChrome() {
        let controller = ShellSessionChromeController(session: session)
        addChild(controller)
        controller.view.frame = view.bounds
        view.addSubview(controller.view)
        controller.didMove(toParent: self)
        chrome = controller
        observers.append(NotificationCenter.default.addObserver(forName: UIApplication.willResignActiveNotification, object: nil, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated {
                guard let session = self?.session, !session.editingPad else { return }
                session.pauseMenuVisible = true
            }
        })
        ShellSessionCenter.shared.begin(session)
        observers.append(NotificationCenter.default.addObserver(forName: AVAudioSession.interruptionNotification, object: nil, queue: .main) { [weak self] note in
            let raw = note.userInfo?[AVAudioSessionInterruptionTypeKey] as? UInt
            MainActor.assumeIsolated {
                guard let self, self.running, raw == AVAudioSession.InterruptionType.ended.rawValue else { return }
                if !self.session.pauseMenuVisible { _ = xboxc_pause(1); _ = xboxc_pause(0) }
            }
        })
    }

    private func connectControllers() {
        physical = ShellPhysicalPads.inUse
        if physical, link == nil {
            let link = CADisplayLink(target: self, selector: #selector(pollControllers))
            link.preferredFrameRateRange = CAFrameRateRange(minimum: 30, maximum: 60, preferred: 60)
            link.add(to: .main, forMode: .common)
            self.link = link
        } else if !physical {
            link?.invalidate(); link = nil
            pushInput()
        }
        view.setNeedsLayout()
    }

    override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        let size = view.bounds.size, safe = view.safeAreaInsets
        let editing = session.editingPad
        let landscape = size.width > size.height
        let edgePad = landscape && pad.console.edgePad(size)
        let hidden = !editing && !physical && !session.padVisible
        let frames = ShellSessionLayout.frames(size: size, safe: safe, aspect: pictureAspect, physical: edgePad || (physical && !editing), padHidden: hidden,
                                               controller: physical && !editing)
        var clear = edgePad && !hidden ? frames.picture.insetBy(dx: min(frames.picture.width * 0.28, 190), dy: 0) : frames.padExclusion
        if edgePad, !frames.liveBand.isEmpty { clear = clear.union(frames.liveBand) }
        if !CGRectEqualToRect(stage.frame, frames.picture) { releaseTouch(); stage.frame = frames.picture }
        pad.frame = view.bounds
        pad.safe = safe
        pad.pictureOverride = clear
        pad.gamePicture = frames.picture
        pad.isHidden = !editing && physical
        pad.reserved = [edgePad ? clear : frames.picture, frames.chromeLeft, frames.chromeRight, frames.fastForward].filter { !$0.isEmpty }
        chrome?.view.frame = view.bounds
        chrome?.layout(frames)
        if let chrome { view.bringSubviewToFront(chrome.view) }
        layoutExternal()
        surfaceChanged()
    }

    private var pictureScale: CGFloat {
        if let container = externalContainer, gameView.superview === container { return container.screenScale }
        return UIScreen.main.scale
    }

    private func surfaceChanged() {
        let size = gameView.bounds.size, scale = pictureScale
        guard size != lastPictureSize || scale != lastPictureScale, size.width > 0, size.height > 0 else { return }
        lastPictureSize = size
        lastPictureScale = scale
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        renderLayer.frame = gameView.bounds
        renderLayer.contentsScale = scale
        CATransaction.commit()
        let drawable = CGSize(width: size.width * scale, height: size.height * scale)
        renderLayer.drawableSize = drawable
        guard running else { return }
        let layer = Unmanaged.passUnretained(renderLayer).toOpaque()
        _ = xboxc_set_surface(layer, UInt32(drawable.width), UInt32(drawable.height))
    }

    override func viewWillTransition(to size: CGSize, with coordinator: any UIViewControllerTransitionCoordinator) {
        releaseTouch()
        super.viewWillTransition(to: size, with: coordinator)
    }

#if NW_TOOLS_DEV_IMPORT && targetEnvironment(simulator)
    private var syntheticMask: UInt32 = 0
    private var maskID: UInt64 = 0

    fileprivate func testInput(mask: UInt32, seconds: Double) {
        guard running, !closing else { return }
        maskID &+= 1
        syntheticMask = mask
        let ticket = maskID
        pushInput()
        DispatchQueue.main.asyncAfter(deadline: .now() + seconds) { [weak self] in
            guard let self, self.running, !self.closing, self.maskID == ticket else { return }
            self.syntheticMask = 0
            self.pushInput()
        }
    }
#endif

    private lazy var turbo = ShellTurboLine { [weak self] in self?.pollControllers() }

    private func pushInput() {
        var bits = ShellX360Buttons.mask(padRaw)
        var left = CGPoint(x: padLeft.x, y: -padLeft.y), right = CGPoint(x: padRight.x, y: -padRight.y)
        var lt: Float = padRaw.contains(ARMSX2PadButton.L2.rawValue) ? 1 : 0
        var rt: Float = padRaw.contains(ARMSX2PadButton.R2.rawValue) ? 1 : 0
        if physical, let gamepad = GCController.current?.extendedGamepad ?? GCController.controllers().first(where: ShellPhysicalPads.isReal)?.extendedGamepad {
            var keys: UInt32 = 0
            func on(_ button: GCControllerButtonInput?) -> Bool { button?.isPressed ?? false }
            if on(gamepad.buttonA) { keys |= UInt32(XBOXC_BUTTON_A) }
            if on(gamepad.buttonB) { keys |= UInt32(XBOXC_BUTTON_B) }
            if on(gamepad.buttonX) { keys |= UInt32(XBOXC_BUTTON_X) }
            if on(gamepad.buttonY) { keys |= UInt32(XBOXC_BUTTON_Y) }
            if on(gamepad.leftShoulder) { keys |= UInt32(XBOXC_BUTTON_WHITE) }
            if on(gamepad.rightShoulder) { keys |= UInt32(XBOXC_BUTTON_BLACK) }
            if on(gamepad.leftThumbstickButton) { keys |= UInt32(XBOXC_BUTTON_LEFT_THUMB) }
            if on(gamepad.rightThumbstickButton) { keys |= UInt32(XBOXC_BUTTON_RIGHT_THUMB) }
            if on(gamepad.buttonMenu) { keys |= UInt32(XBOXC_BUTTON_START) }
            if on(gamepad.buttonOptions) { keys |= UInt32(XBOXC_BUTTON_BACK) }
            if gamepad.dpad.up.isPressed { keys |= UInt32(XBOXC_BUTTON_DPAD_UP) }
            if gamepad.dpad.down.isPressed { keys |= UInt32(XBOXC_BUTTON_DPAD_DOWN) }
            if gamepad.dpad.left.isPressed { keys |= UInt32(XBOXC_BUTTON_DPAD_LEFT) }
            if gamepad.dpad.right.isPressed { keys |= UInt32(XBOXC_BUTTON_DPAD_RIGHT) }
            let leftTrigger = UInt64(1) << 40, rightTrigger = UInt64(1) << 41
            let held = UInt64(keys) | (gamepad.leftTrigger.value > 0.5 ? leftTrigger : 0) | (gamepad.rightTrigger.value > 0.5 ? rightTrigger : 0)
            let sent = turbo.filter(held, keys: UInt64(ShellX360Buttons.mask(ShellConsole.xbox.turboKeys)) | leftTrigger | rightTrigger)
            func trigger(_ bit: UInt64, _ value: Float) -> Float { sent & bit == held & bit ? value : sent & bit != 0 ? 1 : 0 }
            bits |= swapButtons ? Self.swapped(UInt32(truncatingIfNeeded: sent)) : UInt32(truncatingIfNeeded: sent)
            lt = max(lt, trigger(leftTrigger, gamepad.leftTrigger.value))
            rt = max(rt, trigger(rightTrigger, gamepad.rightTrigger.value))
            let ls = gamepad.leftThumbstick, rs = gamepad.rightThumbstick
            if abs(ls.xAxis.value) + abs(ls.yAxis.value) > 0.05 { left = CGPoint(x: CGFloat(ls.xAxis.value), y: CGFloat(ls.yAxis.value)) }
            if abs(rs.xAxis.value) + abs(rs.yAxis.value) > 0.05 { right = CGPoint(x: CGFloat(rs.xAxis.value), y: CGFloat(rs.yAxis.value)) }
        }
#if NW_TOOLS_DEV_IMPORT && targetEnvironment(simulator)
        bits |= syntheticMask
#endif
        xboxc_set_buttons(bits)
        xboxc_set_sticks(Float(left.x), Float(left.y), Float(right.x), Float(right.y))
        xboxc_set_triggers(lt, rt)
    }

    private static func swapped(_ bits: UInt32) -> UInt32 {
        let a = UInt32(XBOXC_BUTTON_A), b = UInt32(XBOXC_BUTTON_B), x = UInt32(XBOXC_BUTTON_X), y = UInt32(XBOXC_BUTTON_Y)
        var out = bits & ~(a | b | x | y)
        if bits & a != 0 { out |= b }
        if bits & b != 0 { out |= a }
        if bits & x != 0 { out |= y }
        if bits & y != 0 { out |= x }
        return out
    }

    @objc private func pollControllers() { if running, !closing { pushInput() } }

    private func releaseTouch() {
        padRaw = []; padLeft = .zero; padRight = .zero
        pad.releaseAll()
        xboxc_set_buttons(0)
        xboxc_set_sticks(0, 0, 0, 0)
        xboxc_set_triggers(0, 0)
    }

    fileprivate func setPaused(_ on: Bool) {
        releaseTouch()
        if ShellPauseQuiet.enabled { link?.isPaused = on }
        guard running else { return }
        _ = xboxc_pause(on ? 1 : 0)
    }
    fileprivate func setEditing(_ on: Bool) {
        setPaused(on)
        pad.editing = on
        view.setNeedsLayout()
    }
    fileprivate func reloadControls() {
        swapButtons = ShellXboxHost.prefs(for: game).swapFaces
        pad.reload(); connectControllers()
    }

    fileprivate func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        guard running else { done(nil); return }
        ShellXboxHost.captureQueue.async {
            let image = ShellXboxHost.captureFrame()
            DispatchQueue.main.async { MainActor.assumeIsolated { done(image) } }
        }
    }

    private func openPauseMenu() {
        guard !closing, !studying, !session.editingPad else { return }
        session.pauseMenuVisible = true
    }

    fileprivate func study() {
        guard !studying, !closing, running, presentedViewController == nil else { return }
        studying = true
        releaseTouch()
        snapshot { [weak self] image in
            guard let self else { return }
            guard !self.closing else { self.studying = false; return }
            _ = xboxc_pause(1)
            guard let image else {
                self.studying = false
                if !self.session.pauseMenuVisible, !self.session.editingPad { _ = xboxc_pause(0) }
                ShellState.shared.message = L("Non riesco a catturare l'immagine del gioco.")
                return
            }
            ShellStudy.open(image: image, from: self) { [weak self] in self?.studyClosed() }
            self.studySeen = false
            self.studyWatch?.invalidate()
            self.studyWatch = Timer.scheduledTimer(withTimeInterval: 0.5, repeats: true) { [weak self] _ in
                MainActor.assumeIsolated {
                    guard let self, self.studying else { return }
                    if self.presentedViewController != nil { self.studySeen = true } else if self.studySeen { self.studyClosed() }
                }
            }
        }
    }

    private func studyClosed() {
        studyWatch?.invalidate(); studyWatch = nil
        guard studying else { return }
        studying = false
        if !closing, running, !session.pauseMenuVisible, !session.editingPad { setPaused(false) }
    }
    private var studying = false
    private var studySeen = false
    private var studyWatch: Timer?

    private func stopEngine() {
        guard running else { return }
        running = false
        ShellXboxHost.coreQueue.async {
            _ = xboxc_stop()
            _ = xboxc_set_surface(nil, 0, 0)
        }
    }

    fileprivate func restartGame() {
        session.pauseMenuVisible = false
        guard !closing, !studying, booted, running else { return }
        booted = false
        releaseTouch()
        stateTimer?.invalidate(); stateTimer = nil
        stopEngine()
        boot()
    }

    func close() {
        guard !closing else { return }
        closing = true
        studyWatch?.invalidate(); studyWatch = nil; studying = false
        stateTimer?.invalidate(); stateTimer = nil
        releaseTouch()
        link?.invalidate(); link = nil
        thermalCap?.stop(); thermalCap = nil
        attachExternal(nil)
        for observer in observers { NotificationCenter.default.removeObserver(observer) }
        observers.removeAll()
        ShellSessionCenter.shared.end(session)
        ShellSessionExit.shared.begin(session)
        stopEngine()
        screenExit.leave(self)
        ShellXboxHost.coreQueue.async {
            DispatchQueue.main.async { MainActor.assumeIsolated { self.finishClose() } }
        }
    }

    override func viewDidDisappear(_ animated: Bool) {
        super.viewDidDisappear(animated)
        if presentingViewController == nil, !closing { close() }
    }

    private func finishClose() {
        screenExit.afterLeaving(self) {
            ShellXboxSession.current = nil
            ShellSessionExit.shared.finish(self.session)
        }
    }

    fileprivate func attachExternal(_ container: ShellExternalContainer?) {
        if let current = externalContainer, current !== container {
            current.onLayout = nil
            externalContainer = nil
            attachGameView()
        }
        if let container, externalContainer == nil {
            externalContainer = container
            gameView.removeFromSuperview()
            gameView.autoresizingMask = []
            container.addSubview(gameView)
            container.onLayout = { [weak self] _ in MainActor.assumeIsolated { self?.layoutExternal() } }
        }
        chrome?.model.externalPlaceholder = externalContainer != nil
        stage.alpha = externalContainer != nil ? 0 : 1
        view.setNeedsLayout()
        layoutExternal()
    }
    private func layoutExternal() {
        guard let container = externalContainer, gameView.superview === container else { return }
        gameView.frame = container.fit(aspect: pictureAspect)
        lastPictureSize = .zero
        surfaceChanged()
    }

    fileprivate func applyThermal(_ saving: Bool) {
        if saving {
            if thermalCap == nil { thermalCap = ShellDisplayRateCap() }
            thermalCap?.update(gameFPS: 30)
        } else {
            thermalCap?.stop(); thermalCap = nil
        }
    }

    fileprivate var physicalConnected: Bool { physical }
}

@MainActor
@Observable
final class ShellXboxSession: ShellEmulatorSession {
    static var current: ShellXboxSession?

    static func launch(game: NWPlayerGame) {
        if ShellSessionExit.shared.later({ launch(game: game) }) { return }
        let state = ShellState.shared
        guard current == nil else { return }
        guard state.runningGame == nil, !state.stopping else {
            state.afterEndingPS2 { launch(game: game) }
            return
        }
        let probe = ShellXboxHost.probe(game.url.standardizedFileURL)
        guard let title = probe.title else {
            let alone = ShellXboxHost.partNumber(game.url) == 1 && ShellXboxHost.parts(game.url).count == 1
            state.message = probe.error ?? String(format: XL(alone ? "%@ è diviso in più file: importa anche le parti successive." : "%@ non contiene un gioco Xbox leggibile."), game.url.lastPathComponent)
            return
        }
        guard let host = UIApplication.shared.shellTopController else { return }
        let controller = ShellXboxGameController(game: game, title: game.title)
        controller.session.titleID = title.titleID
        current = controller.session
        host.present(controller, animated: true)
    }

    @ObservationIgnored fileprivate weak var controller: ShellXboxGameController?
    var game: NWPlayerGame? { controller?.game }
    let console: ShellConsole = .xbox
    let title: String
    static let supported: ShellSessionCapabilities = [.snapshot, .study, .restart, .arrangePad, .controllerSettings, .consoleSettings,
                                                      .padToggle, .quickSave, .quickLoad, .saveSlots]
    var capabilities: ShellSessionCapabilities { Self.supported }
    @ObservationIgnored var titleID: UInt32 = 0
    var conventionsScope: String? { titleID == 0 ? nil : "xbox:" + String(format: "%08X", titleID) }
    init(controller: ShellXboxGameController, title: String) {
        self.controller = controller; self.title = title
    }

    var pauseMenuVisible = false {
        didSet {
            guard pauseMenuVisible != oldValue else { return }
            controller?.setPaused(pauseMenuVisible)
        }
    }
    var editingPad = false {
        didSet {
            guard editingPad != oldValue else { return }
            controller?.setEditing(editingPad)
            if editingPad { pauseMenuVisible = false }
        }
    }
    var motors: ShellGameRumble.Motors? {
        guard controller?.running == true, !pauseMenuVisible, !editingPad else { return (0, 0) }
        var large: Float = 0, small: Float = 0
        xboxc_get_vibration(&large, &small)
        return (large, small)
    }
    var controllerConnected: Bool { controller?.physicalConnected ?? false }
    var padVisible: Bool {
        get { ShellConsoleOptions(console: console).flag("visible", true) }
        set { ShellConsoleOptions(console: console).setPadVisible(newValue); controller?.view.setNeedsLayout() }
    }
    func manualSlots(_ ready: @escaping @MainActor (ShellManualSlots?) -> Void) {
        ready(ShellXboxStates.slots(self))
    }
    func quickSave(_ done: @escaping @MainActor (Bool) -> Void) {
        ShellXboxStates.save(self, slot: ShellXboxStates.quickSlot, done)
    }
    func quickLoad(_ done: @escaping @MainActor (Bool) -> Void) {
        ShellXboxStates.load(self, slot: ShellXboxStates.quickSlot, done)
    }
    func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        guard let controller else { done(nil); return }
        controller.snapshot(done)
    }
    func study() { controller?.study() }
    func restart() { controller?.restartGame() }
    func quit() { controller?.close() }
    func skipGraphicsPreparation() { _ = xboxc_skip_preparation() }
    func graphicsPreparation() -> (prepared: Int, total: Int)? {
        guard controller?.running == true else { return nil }
        var done: UInt32 = 0, total: UInt32 = 0
        guard xboxc_get_preparation(&done, &total) != 0 else { return nil }
        return (Int(min(done, total)), Int(total))
    }
    func shaderWork() -> ShellShaderWork? {
        var stats = xboxc_stats()
        guard controller?.running == true, xboxc_get_stats(&stats) == 0,
              stats.shaders_pending > 0 || stats.frames > 0 else { return nil }
        return ShellShaderWork(pending: Int(stats.shaders_pending))
    }
    var pauseDetail: String? { nil }
    var streamPicture: (view: UIView, rect: CGRect)? { nil }
    func screenArea(lower: Bool) -> (view: UIView, rect: CGRect)? { nil }
#if NW_TOOLS_DEV_IMPORT
    var devFrameCounter: UInt64? {
        var stats = xboxc_stats()
        return xboxc_get_stats(&stats) == 0 ? stats.frames : nil
    }
#endif

    func readFPS() -> ShellFPSReading {
        if pauseMenuVisible || editingPad { return .paused }
        var stats = xboxc_stats()
        guard controller?.running == true, xboxc_get_stats(&stats) == 0, stats.fps.isFinite, stats.fps > 0 else {
            return .unavailable
        }
        return .make(fps: Double(stats.fps), speedPercent: nil, figure: .realTime)
    }
    func sheet(_ kind: ShellSessionSheet) -> AnyView? {
        let target = controller
        switch kind {
        case .controls:
            return AnyView(NavigationStack { ShellConsoleControllerSettings(console: console) }.onDisappear { [weak target] in target?.reloadControls() })
        case .settings:
            let folder = target.map { ShellXboxHost.profileName($0.game) }
            return AnyView(ShellSettingsView.console {
                ShellXboxSettingsView(game: folder, gameTitle: target?.gameTitle ?? "", runningScale: target?.startedScale ?? 0,
                                      applyUpscale: { xboxc_set_upscale(Int32($0)) })
            }
                .onDisappear { [weak target] in
                    guard let target else { return }
                    ShellXboxHost.applyLiveSettings(ShellXboxHost.prefs(for: target.game))
                    target.reloadControls()
                })
        default:
            return nil
        }
    }
    func resetPadArrangement(landscape: Bool) {
        ShellPadCustom.reset(landscape: landscape, layout: ShellConsoleOptions(console: console).layout, console: console)
    }
    func attachExternal(_ container: ShellExternalContainer?) { controller?.attachExternal(container) }
    func applyThermal(_ mode: ShellThermal.Mode) { controller?.applyThermal(mode != .normal) }

#if NW_TOOLS_DEV_IMPORT && targetEnvironment(simulator)
    func devPress(_ mask: UInt32, seconds: Double) { controller?.testInput(mask: mask, seconds: seconds) }
#endif
}
