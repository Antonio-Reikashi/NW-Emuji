// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import AVFoundation
import GameController
import SwiftUI
import UIKit

func WL(_ key: String) -> String { NSLocalizedString(key, tableName: "WiiU", comment: "") }

enum ShellWiiUHost {
    static var dataRoot: URL { NWStorage.engine("Wii U") }
    static let cacheRoot = NWStorage.prepared("Wii U")
    static var gamesFolder: URL {
        NWStorage.documents.appendingPathComponent("Games", isDirectory: true).appendingPathComponent("Wii U", isDirectory: true)
    }
    static let types: Set<String> = ["wua", "wuhb", "rpx"]
    static let encryptedTypes: Set<String> = ["wud", "wux"]

    @MainActor static var engineUsed = false
    static let coreQueue = DispatchQueue(label: "nw.wiiu.session", qos: .userInitiated)
    static let captureQueue = DispatchQueue(label: "nw.wiiu.capture", qos: .userInitiated)

    struct Title {
        var name: String
        var titleID: UInt64
        var homebrew: Bool
    }

    nonisolated static func probe(_ url: URL) -> (title: Title?, error: String?) {
        var info = wiiuc_title()
        let result = wiiuc_probe(url.path, &info, nil, 0)
        if result == Int32(WIIUC_E_UNSUPPORTED) { return (nil, WL("Il motore Wii U non è disponibile in questa versione.")) }
        if result == Int32(WIIUC_E_ENCRYPTED) { return (nil, WL("Questo gioco è cifrato: NW-Emuji avvia soltanto software non cifrato.")) }
        guard result == 0, info.flags & UInt32(WIIUC_TITLE_RUNNABLE) != 0 else {
            return (nil, WL("Il file non contiene un gioco Wii U leggibile."))
        }
        let name = withUnsafeBytes(of: info.name) { raw in
            String(decoding: raw.prefix(while: { $0 != 0 }), as: UTF8.self)
        }
        return (Title(name: name, titleID: info.title_id, homebrew: info.flags & UInt32(WIIUC_TITLE_HOMEBREW) != 0), nil)
    }

    static func isTitleExecutable(_ url: URL) -> Bool {
        url.pathExtension.lowercased() == "rpx" && url.deletingLastPathComponent().lastPathComponent.lowercased() == "code"
    }

    static func title(of url: URL) -> String {
        isTitleExecutable(url) ? url.deletingLastPathComponent().deletingLastPathComponent().lastPathComponent : url.gameTitle
    }

    nonisolated static func isGameFolder(_ url: URL) -> Bool {
        var directory: ObjCBool = false
        let files = FileManager.default
        guard files.fileExists(atPath: url.path, isDirectory: &directory), directory.boolValue else { return false }
        return files.fileExists(atPath: url.appendingPathComponent("code").path) && files.fileExists(atPath: url.appendingPathComponent("meta").path)
    }

    static func importFolders(_ folders: [URL]) async -> [String] {
        let target = gamesFolder
        return await Task.detached(priority: .userInitiated) { () -> [String] in
            var notes: [String] = []
            let files = FileManager.default
            try? files.createDirectory(at: target, withIntermediateDirectories: true)
            for folder in folders {
                let name = folder.lastPathComponent
                let destination = target.appendingPathComponent(name, isDirectory: true)
                if files.fileExists(atPath: destination.path) {
                    notes.append(String(format: WL("%@ è già nella libreria."), name))
                    continue
                }
                if let error = probe(folder).error {
                    notes.append(name + ": " + error)
                    continue
                }
                do { try NWPS2Files.place(folder, at: destination) } catch {
                    try? files.removeItem(at: destination)
                    notes.append(name + ": " + error.localizedDescription)
                }
            }
            return notes
        }.value
    }

    static func prefs(for game: NWPlayerGame) -> ShellWiiUPrefs { ShellWiiUPrefs(game: profileName(game)) }
    static func profileName(_ game: NWPlayerGame) -> String {
        isTitleExecutable(game.url) ? title(of: game.url) : game.url.lastPathComponent
    }

    static func applyLiveSettings(_ prefs: ShellWiiUPrefs) {
        _ = wiiuc_set_filter(Int32(prefs.presentFilter))
        _ = wiiuc_set_scaling(prefs.screenFit ? 1 : 0)
    }

    nonisolated static func captureFrame(screen: Int32 = Int32(WIIUC_SCREEN_TV)) -> UIImage? {
        var width: UInt32 = 0, height: UInt32 = 0
        guard wiiuc_capture_frame(screen, nil, 0, &width, &height) >= 0, width > 0, height > 0 else { return nil }
        let byteCount = Int(width) * Int(height) * 4
        var data = Data(count: byteCount)
        let result = data.withUnsafeMutableBytes { buffer in
            wiiuc_capture_frame(screen, buffer.bindMemory(to: UInt8.self).baseAddress, UInt32(byteCount), &width, &height)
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

final class ShellWiiUTouchScreen: UIView {
    var onTouch: ((Bool, CGPoint) -> Void)?
    private weak var finger: UITouch?

    override init(frame: CGRect) {
        super.init(frame: frame)
        backgroundColor = .black
        isMultipleTouchEnabled = false
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    private func report(_ touch: UITouch, down: Bool) {
        let point = touch.location(in: self)
        let size = bounds.size
        guard size.width > 0, size.height > 0 else { return }
        onTouch?(down, CGPoint(x: min(max(point.x / size.width, 0), 1), y: min(max(point.y / size.height, 0), 1)))
    }
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard finger == nil, let touch = touches.first else { return }
        finger = touch
        report(touch, down: true)
    }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        if let finger, touches.contains(finger) { report(finger, down: true) }
    }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        if let finger, touches.contains(finger) { report(finger, down: false); self.finger = nil }
    }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) { touchesEnded(touches, with: event) }
    func cancel() {
        if let finger { report(finger, down: false) }
        finger = nil
    }
}

final class ShellWiiUGameController: ShellGameScreenController {
    let game: NWPlayerGame
    let gameTitle: String
    fileprivate private(set) var session: ShellWiiUSession!
    private let stage = UIView()
    private let tvView = UIView()
    private let tvLayer = CAMetalLayer()
    private let padScreen = ShellWiiUTouchScreen()
    private let padLayer = CAMetalLayer()
    private let cover = ShellPictureCover()
    private let pad = ShellPadView()
    private var chrome: ShellSessionChromeController?
    private var observers: [NSObjectProtocol] = []
    private var physical = false
    private var started = false
    fileprivate var running = false
    private var closing = false
    private let screenExit = ShellScreenExit()
    private var padRaw: Set<Int> = []
    private var homeHeld = false
    private var padLeft = CGPoint.zero, padRight = CGPoint.zero
    private var link: CADisplayLink?
    private var stateTimer: Timer?
    private weak var externalContainer: ShellExternalContainer?
    private var thermalCap: ShellDisplayRateCap?
    private var lastSizes: [CGSize] = [.zero, .zero]
    private var shown: [Bool] = [true, true]
    private var swapButtons = false { didSet { pad.swapsKeyboardFaces = swapButtons } }
    private var layoutChoice = ShellWiiUScreens.Layout.both
    fileprivate private(set) var typing = false

    init(game: NWPlayerGame, title: String) {
        self.game = game
        gameTitle = title
        super.init(nibName: nil, bundle: nil)
        modalPresentationStyle = .fullScreen
        session = ShellWiiUSession(controller: self, title: title)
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
        for layer in [tvLayer, padLayer] {
            layer.contentsScale = UIScreen.main.scale
            layer.framebufferOnly = true
            layer.backgroundColor = UIColor.black.cgColor
        }
        tvView.backgroundColor = .black
        tvView.isUserInteractionEnabled = false
        tvView.layer.addSublayer(tvLayer)
        padScreen.layer.addSublayer(padLayer)
        padScreen.onTouch = { down, point in wiiuc_set_touch(down ? 1 : 0, Float(point.x), Float(point.y)) }
        layoutChoice = ShellWiiUHost.prefs(for: game).screens
        attachPictures()
        pad.console = .wiiu
        pad.game = ShellWiiUHost.profileName(game)
        pad.input = { [weak self] raw, left, right in
            guard let self else { return }
            self.padRaw = raw; self.padLeft = left; self.padRight = right
            self.pushInput()
            let home = raw.contains(ShellWiiUButtons.home)
            defer { self.homeHeld = home }
            if home, !self.homeHeld { DispatchQueue.main.async { [weak self] in self?.openPauseMenu() } }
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

    private var screens: ShellWiiUScreens.Layout { externalContainer != nil ? .gamepadOnly : layoutChoice }

    private func boot() {
        let tv = Unmanaged.passUnretained(tvLayer).toOpaque(), gamepad = Unmanaged.passUnretained(padLayer).toOpaque()
        let tvSize = tvLayer.drawableSize, padSize = padLayer.drawableSize
        let scale = Float(tvLayer.contentsScale)
        let showPad = screens.showsGamePad, showTV = screens.showsTV || externalContainer != nil
        let path = game.url.standardizedFileURL.path
        try? FileManager.default.createDirectory(at: ShellWiiUHost.dataRoot, withIntermediateDirectories: true)
        try? FileManager.default.createDirectory(at: ShellWiiUHost.cacheRoot, withIntermediateDirectories: true)
        let data = ShellWiiUHost.dataRoot.path, cache = ShellWiiUHost.cacheRoot.path
        let log = ShellWiiUHost.cacheRoot.appendingPathComponent("engine.log").path
        let prefs = ShellWiiUHost.prefs(for: game)
        let language = Int32(prefs.language), account = prefs.accountName
        let filter = Int32(prefs.presentFilter), fit: Int32 = prefs.screenFit ? 1 : 0
        let fusedRecords: Int32 = prefs.fusedRecords ? 1 : 0
        let mergeClears = prefs.renderOption("gpuMergeClears"), deadStores = prefs.renderOption("gpuDeadStores"), deferClears = prefs.renderOption("gpuDeferClears")
        let audioAdaptive = prefs.renderOption("audioAdaptive"), audioCatchUp = prefs.renderOption("audioCatchUp")
        let saveStates: Int32 = prefs.saveStates ? 1 : 0
        self.session?.statesOffered = prefs.saveStates
        swapButtons = prefs.swapFaces
        cover.watch(ready: { [weak self] in
            guard let self, self.running else { return false }
            var stats = wiiuc_stats()
            return wiiuc_get_stats(&stats) == 0 && stats.frames > 0
        }, holding: { [weak self] in
            guard let self else { return true }
            return self.session.pauseMenuVisible || self.session.editingPad || self.session.graphicsPreparation() != nil
        })
        running = true
        ShellWiiUHost.engineUsed = true
        NWExitGuardSetEngineStop { _ = wiiuc_stop() }
        let session = self.session!
        ShellWiiUHost.coreQueue.async { [self] in
#if NW_SIDELOAD_JIT
            _ = wiiuc_use_jit_pool(NWSideloadJIT.enginePool)
#endif
            var result: Int32 = data.withCString { dataPtr in
                cache.withCString { cachePtr in
                    log.withCString { logPtr in
                        account.withCString { accountPtr in
                            var options = wiiuc_options()
                            options.data_dir = dataPtr
                            options.cache_dir = cachePtr
                            options.log_path = logPtr
                            options.language = language
                            options.log_level = 1
                            options.account_name = accountPtr
                            options.region = -1
                            return wiiuc_create(&options)
                        }
                    }
                }
            }
            if result == 0 {
                _ = wiiuc_set_option("cpu.fused_records", fusedRecords)
                _ = wiiuc_set_option("gpu.merge_clears", mergeClears)
                _ = wiiuc_set_option("gpu.dead_stores", deadStores)
                _ = wiiuc_set_option("gpu.defer_clears", deferClears)
                _ = wiiuc_set_option("audio.adaptive", audioAdaptive)
                _ = wiiuc_set_option("audio.catch_up", audioCatchUp)
                _ = wiiuc_set_option("save_states", saveStates)
                _ = wiiuc_set_filter(filter)
                _ = wiiuc_set_scaling(fit)
                wiiuc_set_text_input(ShellWiiUKeyboard.engineCallback, nil)
                wiiuc_set_surface(Int32(WIIUC_SCREEN_TV), showTV ? tv : nil, UInt32(tvSize.width), UInt32(tvSize.height), scale)
                wiiuc_set_surface(Int32(WIIUC_SCREEN_GAMEPAD), showPad ? gamepad : nil, UInt32(padSize.width), UInt32(padSize.height), scale)
                let context = Unmanaged.passUnretained(session).toOpaque()
                result = wiiuc_run(path, { ctx, stage, done, total in
                    guard let ctx else { return }
                    let session = Unmanaged<ShellWiiUSession>.fromOpaque(ctx).takeUnretainedValue()
                    let prepared = stage == Int32(WIIUC_STAGE_SHADERS) || stage == Int32(WIIUC_STAGE_PIPELINES)
                    DispatchQueue.main.async {
                        MainActor.assumeIsolated { session.preparing = prepared ? (Int(done), Int(total)) : nil }
                    }
                }, context)
            }
            let reason = String(cString: wiiuc_last_error())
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
        session.preparing = nil
        stateTimer = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated {
                guard let self, self.running else { return }
                var stats = wiiuc_stats()
                if wiiuc_get_stats(&stats) == 0, stats.state == Int32(WIIUC_STATE_TITLE_ENDED) { self.close() }
            }
        }
    }

    private func coreFailed(result: Int32, reason: String) {
        running = false
        switch result {
        case Int32(WIIUC_E_UNSUPPORTED): ShellState.shared.message = WL("Il motore Wii U non è disponibile in questa versione.")
        case Int32(WIIUC_E_ENCRYPTED): ShellState.shared.message = WL("Questo gioco è cifrato: NW-Emuji avvia soltanto software non cifrato.")
        default: ShellState.shared.message = ShellEngineMessage.failure(.wiiu, opening: WL("Impossibile avviare il gioco Wii U."), reason: reason)
        }
        close()
    }

    private func attachPictures() {
        for v in [tvView, padScreen] where v.superview !== stage { v.removeFromSuperview(); stage.addSubview(v) }
        cover.frame = stage.bounds
        cover.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        cover.isUserInteractionEnabled = false
        stage.addSubview(cover)
        view.setNeedsLayout()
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
        wiiuc_set_thermal_state(Int32(ProcessInfo.processInfo.thermalState.rawValue))
        observers.append(NotificationCenter.default.addObserver(forName: ProcessInfo.thermalStateDidChangeNotification, object: nil, queue: .main) { _ in
            wiiuc_set_thermal_state(Int32(ProcessInfo.processInfo.thermalState.rawValue))
        })
        observers.append(NotificationCenter.default.addObserver(forName: AVAudioSession.interruptionNotification, object: nil, queue: .main) { [weak self] note in
            let raw = note.userInfo?[AVAudioSessionInterruptionTypeKey] as? UInt
            MainActor.assumeIsolated {
                guard let self, self.running, raw == AVAudioSession.InterruptionType.ended.rawValue else { return }
                if !self.session.pauseMenuVisible { _ = wiiuc_pause(1); _ = wiiuc_pause(0) }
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
        let layout = screens
        let edgePad = landscape && pad.console.edgePad(size)
        let hidden = !editing && !physical && !session.padVisible
        func arrange(_ overlay: Bool) -> (frames: ShellChromeFrames, sideBySide: Bool) {
            let sideBySide = !overlay && ShellWiiUScreens.Layout.sideBySide(size: size, safe: safe)
            return (ShellSessionLayout.frames(size: size, safe: safe, aspect: layout.aspect(landscape: sideBySide, overlay: overlay),
                                              physical: edgePad || (physical && !editing), tallPicture: layout.tall(landscape: sideBySide || overlay, size: size),
                                              padHidden: hidden, controller: physical && !editing), sideBySide)
        }
        var overlay = edgePad && !hidden && (editing || !physical)
        var (frames, sideBySide) = arrange(overlay)
        if edgePad, !overlay, layout.showsTV, layout.showsGamePad {
            let stacked = arrange(true)
            let main = layout.mainScreen(frames.picture, landscape: sideBySide, overlay: false)
            let stackedMain = layout.mainScreen(stacked.frames.picture, landscape: false, overlay: true)
            if stackedMain.width * stackedMain.height > main.width * main.height { overlay = true; (frames, sideBySide) = stacked }
        }
        var clear = edgePad && !hidden ? layout.keyClearance(frames.picture, overlay: overlay) : frames.padExclusion
        if edgePad, !frames.liveBand.isEmpty { clear = clear.union(frames.liveBand) }
        if !CGRectEqualToRect(stage.frame, frames.picture) { releaseTouch(); stage.frame = frames.picture }
        let split = layout.split(CGRect(origin: .zero, size: frames.picture.size), landscape: sideBySide, overlay: overlay)
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        stage.backgroundColor = split.tv != nil && split.gamepad != nil && overlay ? .clear : .black
        if externalContainer == nil {
            tvView.isHidden = split.tv == nil
            tvView.frame = split.tv ?? .zero
        }
        padScreen.isHidden = split.gamepad == nil
        padScreen.frame = split.gamepad ?? .zero
        CATransaction.commit()
        pad.frame = view.bounds
        pad.safe = safe
        pad.pictureOverride = clear
        pad.session = frames
        pad.gamePicture = frames.picture
        pad.isHidden = !editing && physical
        pad.reserved = [edgePad ? clear : frames.picture, frames.chromeLeft, frames.chromeRight, frames.fastForward].filter { !$0.isEmpty }
        chrome?.view.frame = view.bounds
        chrome?.layout(frames)
        if let chrome { view.bringSubviewToFront(chrome.view) }
        layoutExternal()
        surfacesChanged()
    }

    private func surfacesChanged() {
        for screen in 0..<2 {
            let host: UIView = screen == 0 ? tvView : padScreen
            let layer = screen == 0 ? tvLayer : padLayer
            let size = host.bounds.size
            let visible = !host.isHidden && size.width > 0 && size.height > 0
            guard size != lastSizes[screen] || visible != shown[screen] else { continue }
            lastSizes[screen] = size
            shown[screen] = visible
            CATransaction.begin()
            CATransaction.setDisableActions(true)
            layer.frame = host.bounds
            CATransaction.commit()
            let scale = layer.contentsScale
            let drawable = CGSize(width: max(1, size.width * scale), height: max(1, size.height * scale))
            if visible { layer.drawableSize = drawable }
            guard running else { continue }
            let pointer = visible ? Unmanaged.passUnretained(layer).toOpaque() : nil
            _ = wiiuc_set_surface(Int32(screen), pointer, UInt32(drawable.width), UInt32(drawable.height), Float(scale))
        }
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

    fileprivate func testTouch(x: Float, y: Float, seconds: Double) {
        guard running, !closing else { return }
        wiiuc_set_touch(1, x, y)
        DispatchQueue.main.asyncAfter(deadline: .now() + seconds) { wiiuc_set_touch(0, x, y) }
    }
#endif

    private lazy var turbo = ShellTurboLine { [weak self] in self?.pollControllers() }

    private func pushInput() {
        guard !typing else {
            wiiuc_set_buttons(0)
            wiiuc_set_sticks(0, 0, 0, 0)
            return
        }
        var bits = ShellWiiUButtons.mask(padRaw) & ~UInt32(WIIUC_BUTTON_HOME)
        var left = CGPoint(x: padLeft.x, y: -padLeft.y), right = CGPoint(x: padRight.x, y: -padRight.y)
        if physical, let gamepad = GCController.current?.extendedGamepad ?? GCController.controllers().first(where: ShellPhysicalPads.isReal)?.extendedGamepad {
            var keys: UInt32 = 0
            func on(_ button: GCControllerButtonInput?) -> Bool { button?.isPressed ?? false }
            if on(gamepad.buttonA) { keys |= UInt32(WIIUC_BUTTON_B) }
            if on(gamepad.buttonB) { keys |= UInt32(WIIUC_BUTTON_A) }
            if on(gamepad.buttonX) { keys |= UInt32(WIIUC_BUTTON_Y) }
            if on(gamepad.buttonY) { keys |= UInt32(WIIUC_BUTTON_X) }
            if on(gamepad.leftShoulder) { keys |= UInt32(WIIUC_BUTTON_L) }
            if on(gamepad.rightShoulder) { keys |= UInt32(WIIUC_BUTTON_R) }
            if gamepad.leftTrigger.value > 0.5 { keys |= UInt32(WIIUC_BUTTON_ZL) }
            if gamepad.rightTrigger.value > 0.5 { keys |= UInt32(WIIUC_BUTTON_ZR) }
            if on(gamepad.leftThumbstickButton) { keys |= UInt32(WIIUC_BUTTON_STICK_L) }
            if on(gamepad.rightThumbstickButton) { keys |= UInt32(WIIUC_BUTTON_STICK_R) }
            if on(gamepad.buttonMenu) { keys |= UInt32(WIIUC_BUTTON_PLUS) }
            if on(gamepad.buttonOptions) { keys |= UInt32(WIIUC_BUTTON_MINUS) }
            if gamepad.dpad.up.isPressed { keys |= UInt32(WIIUC_BUTTON_UP) }
            if gamepad.dpad.down.isPressed { keys |= UInt32(WIIUC_BUTTON_DOWN) }
            if gamepad.dpad.left.isPressed { keys |= UInt32(WIIUC_BUTTON_LEFT) }
            if gamepad.dpad.right.isPressed { keys |= UInt32(WIIUC_BUTTON_RIGHT) }
            let sent = turbo.filter(keys, keys: ShellWiiUButtons.mask(ShellConsole.wiiu.turboKeys))
            bits |= swapButtons ? Self.swapped(sent) : sent
            let ls = gamepad.leftThumbstick, rs = gamepad.rightThumbstick
            if abs(ls.xAxis.value) + abs(ls.yAxis.value) > 0.05 { left = CGPoint(x: CGFloat(ls.xAxis.value), y: CGFloat(ls.yAxis.value)) }
            if abs(rs.xAxis.value) + abs(rs.yAxis.value) > 0.05 { right = CGPoint(x: CGFloat(rs.xAxis.value), y: CGFloat(rs.yAxis.value)) }
        }
#if NW_TOOLS_DEV_IMPORT && targetEnvironment(simulator)
        bits |= syntheticMask
#endif
        wiiuc_set_buttons(bits & ~UInt32(WIIUC_BUTTON_HOME))
        wiiuc_set_sticks(Float(left.x), Float(left.y), Float(right.x), Float(right.y))
    }

    private static func swapped(_ bits: UInt32) -> UInt32 {
        let a = UInt32(WIIUC_BUTTON_A), b = UInt32(WIIUC_BUTTON_B), x = UInt32(WIIUC_BUTTON_X), y = UInt32(WIIUC_BUTTON_Y)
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
        padScreen.cancel()
        wiiuc_set_buttons(0)
        wiiuc_set_sticks(0, 0, 0, 0)
        wiiuc_set_touch(0, 0, 0)
    }

    fileprivate func setPaused(_ on: Bool) {
        releaseTouch()
        if ShellPauseQuiet.enabled { link?.isPaused = on }
        guard running else { return }
        _ = wiiuc_pause(on || typing ? 1 : 0)
    }

    fileprivate func textRequested(_ request: ShellWiiUKeyboard.Request?) {
        guard let request else {
            ShellWiiUKeyboard.close()
            typingEnded()
            return
        }
        guard running, !closing else { _ = wiiuc_submit_text(nil); return }
        typing = true
        releaseTouch()
        link?.isPaused = true
        _ = wiiuc_pause(1)
        ShellWiiUKeyboard.show(request, from: self) { [weak self] _ in self?.typingEnded() }
    }

    private func typingEnded() {
        guard typing else { return }
        typing = false
        releaseTouch()
        link?.isPaused = ShellPauseQuiet.enabled && (session.pauseMenuVisible || session.editingPad)
        guard running, !closing, !studying, !session.pauseMenuVisible, !session.editingPad else { return }
        _ = wiiuc_pause(0)
    }
    fileprivate func setEditing(_ on: Bool) {
        setPaused(on)
        pad.editing = on
        view.setNeedsLayout()
    }
    fileprivate func setGamePadScreen(_ shown: Bool) {
        let own = ShellWiiUHost.prefs(for: game)
        let target = own.hasProfile ? own : ShellWiiUPrefs()
        target.gamepadShown = shown
        reloadControls()
    }
    fileprivate func reloadControls() {
        let prefs = ShellWiiUHost.prefs(for: game)
        swapButtons = prefs.swapFaces
        layoutChoice = prefs.screens
        pad.reload(); connectControllers()
    }

    fileprivate func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        guard running else { done(nil); return }
        let screen = Int32(screens.showsTV ? WIIUC_SCREEN_TV : WIIUC_SCREEN_GAMEPAD)
        ShellWiiUHost.captureQueue.async {
            let image = ShellWiiUHost.captureFrame(screen: screen)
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
            _ = wiiuc_pause(1)
            guard let image else {
                self.studying = false
                if !self.session.pauseMenuVisible, !self.session.editingPad { _ = wiiuc_pause(0) }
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
        wiiuc_set_text_input(nil, nil)
        ShellWiiUKeyboard.close()
        typing = false
        NWExitGuardSetEngineStop(nil)
        ShellWiiUHost.coreQueue.async { _ = wiiuc_stop() }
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
        ShellWiiUHost.coreQueue.async {
            DispatchQueue.main.async { MainActor.assumeIsolated { self.finishClose() } }
        }
    }

    override func viewDidDisappear(_ animated: Bool) {
        super.viewDidDisappear(animated)
        if presentingViewController == nil, !closing { close() }
    }

    private func finishClose() {
        screenExit.afterLeaving(self) {
            ShellWiiUSession.current = nil
            ShellSessionExit.shared.finish(self.session)
        }
    }

    fileprivate func attachExternal(_ container: ShellExternalContainer?) {
        if let current = externalContainer, current !== container {
            current.onLayout = nil
            externalContainer = nil
            tvView.removeFromSuperview()
            stage.insertSubview(tvView, at: 0)
        }
        if let container, externalContainer == nil {
            externalContainer = container
            tvView.removeFromSuperview()
            tvView.isHidden = false
            container.addSubview(tvView)
            container.onLayout = { [weak self] _ in MainActor.assumeIsolated { self?.layoutExternal() } }
        }
        chrome?.model.externalPlaceholder = false
        lastSizes = [.zero, .zero]
        view.setNeedsLayout()
        layoutExternal()
    }
    private func layoutExternal() {
        guard let container = externalContainer, tvView.superview === container else { return }
        tvView.frame = container.fit(aspect: 16 / 9)
        tvLayer.contentsScale = container.screenScale
        lastSizes[0] = .zero
        surfacesChanged()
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
final class ShellWiiUSession: ShellEmulatorSession {
    static var current: ShellWiiUSession?

    static func launch(game: NWPlayerGame) {
        if ShellSessionExit.shared.later({ launch(game: game) }) { return }
        let state = ShellState.shared
        guard current == nil else { return }
        guard !ShellWiiUHost.engineUsed || wiiuc_can_restart() == 1 else {
            state.message = WL("Per aprire un altro gioco Wii U chiudi NW-Emuji e riaprila.")
            return
        }
        guard state.runningGame == nil, !state.stopping else {
            state.afterEndingPS2 { launch(game: game) }
            return
        }
        let probe = ShellWiiUHost.probe(game.url.standardizedFileURL)
        guard let title = probe.title else {
            state.message = probe.error ?? WL("Il file non contiene un gioco Wii U leggibile.")
            return
        }
        guard let host = UIApplication.shared.shellTopController else { return }
        let controller = ShellWiiUGameController(game: game, title: ShellWiiUHost.title(of: game.url))
        controller.session.titleID = title.titleID
        current = controller.session
        host.present(controller, animated: true)
    }

    @ObservationIgnored fileprivate weak var controller: ShellWiiUGameController?
    var game: NWPlayerGame? { controller?.game }
    let console: ShellConsole = .wiiu
    let title: String
    static let supported: ShellSessionCapabilities = [.fastForward, .snapshot, .study, .arrangePad, .controllerSettings, .consoleSettings, .padToggle, .gamepadScreen]
    var capabilities: ShellSessionCapabilities { statesOffered ? Self.supported.union(ShellWiiUStates.capabilities) : Self.supported }
    @ObservationIgnored var statesOffered = false
    @ObservationIgnored var titleID: UInt64 = 0
    var preparing: (done: Int, total: Int)?
    var conventionsScope: String? { titleID == 0 ? nil : "wiiu:" + String(format: "%016llX", titleID) }
    init(controller: ShellWiiUGameController, title: String) {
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
        guard controller?.running == true, !pauseMenuVisible, !editingPad, controller?.typing != true else { return (0, 0) }
        let motor = wiiuc_get_vibration()
        return (motor, 0)
    }
    var controllerConnected: Bool { controller?.physicalConnected ?? false }
    var padVisible: Bool {
        get { ShellConsoleOptions(console: console).flag("visible", true) }
        set { ShellConsoleOptions(console: console).setPadVisible(newValue); controller?.view.setNeedsLayout() }
    }
    var gamepadScreenShown: Bool {
        get { controller.map { ShellWiiUHost.prefs(for: $0.game).gamepadShown } ?? false }
        set { controller?.setGamePadScreen(newValue) }
    }
    func manualSlots(_ ready: @escaping @MainActor (ShellManualSlots?) -> Void) {
        ready(statesOffered ? ShellWiiUStates.slots(self) : nil)
    }
    func quickSave(_ done: @escaping @MainActor (Bool) -> Void) {
        guard statesOffered else { done(false); return }
        ShellWiiUStates.save(self, slot: ShellWiiUStates.quickSlot, done)
    }
    func quickLoad(_ done: @escaping @MainActor (Bool) -> Void) {
        guard statesOffered else { done(false); return }
        ShellWiiUStates.load(self, slot: ShellWiiUStates.quickSlot, done)
    }
    func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        guard let controller else { done(nil); return }
        controller.snapshot(done)
    }
    func setFastForward(multiplier: Int, silent: Bool) { _ = wiiuc_set_speed(Int32(max(1, multiplier))) }
    var fastForwardGame: String? { game.map { Self.fastForwardKey(ShellWiiUHost.profileName($0)) } }
    static func fastForwardKey(_ name: String) -> String { "wiiu:" + name }
    func study() { controller?.study() }
    func restart() {}
    func quit() { pauseMenuVisible = false; controller?.close() }
    func skipGraphicsPreparation() { wiiuc_skip_preparation() }
    func graphicsPreparation() -> (prepared: Int, total: Int)? { preparing.map { ($0.done, $0.total) } }
    func shaderWork() -> ShellShaderWork? {
        var stats = wiiuc_stats()
        guard controller?.running == true, wiiuc_get_stats(&stats) == 0, stats.state == Int32(WIIUC_STATE_RUNNING),
              let offset = MemoryLayout<wiiuc_stats>.offset(of: \.shaders_total) else { return nil }
        let pending = withUnsafeBytes(of: &stats) { $0.load(fromByteOffset: offset + MemoryLayout<UInt32>.size, as: UInt32.self) }
        return ShellShaderWork(pending: Int(pending))
    }
    var pauseDetail: String? { nil }
    var streamPicture: (view: UIView, rect: CGRect)? { nil }
    func screenArea(lower: Bool) -> (view: UIView, rect: CGRect)? { nil }
#if NW_TOOLS_DEV_IMPORT
    var devFrameCounter: UInt64? {
        var stats = wiiuc_stats()
        return wiiuc_get_stats(&stats) == 0 ? stats.frames : nil
    }
#endif

    func readFPS() -> ShellFPSReading {
        if pauseMenuVisible || editingPad || controller?.typing == true { return .paused }
        var stats = wiiuc_stats()
        guard controller?.running == true, wiiuc_get_stats(&stats) == 0, stats.fps.isFinite, stats.fps > 0 else {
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
            let profile = target.map { ShellWiiUHost.profileName($0.game) }
            return AnyView(ShellSettingsView.console {
                ShellWiiUSettingsView(game: profile, gameTitle: target?.gameTitle ?? "")
            }
                .onDisappear { [weak target] in
                    guard let target else { return }
                    ShellWiiUHost.applyLiveSettings(ShellWiiUHost.prefs(for: target.game))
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
    func textRequested(_ request: ShellWiiUKeyboard.Request?) {
        guard let controller else {
            if request != nil { _ = wiiuc_submit_text(nil) }
            return
        }
        controller.textRequested(request)
    }
    func applyThermal(_ mode: ShellThermal.Mode) { controller?.applyThermal(mode != .normal) }

#if NW_TOOLS_DEV_IMPORT && targetEnvironment(simulator)
    func devPress(_ mask: UInt32, seconds: Double) { controller?.testInput(mask: mask, seconds: seconds) }
    func devTouch(x: Float, y: Float, seconds: Double) { controller?.testTouch(x: x, y: y, seconds: seconds) }
#endif
}
