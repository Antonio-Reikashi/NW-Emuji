// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import GameController
import SwiftUI
import UIKit

enum ShellGCHost {
    private static let lock = NSLock()
    nonisolated(unsafe) private static var initialized = false

    static var userRoot: URL { NWStorage.dolphinUser }
    static func statesRoot(gameID: String) -> URL { NWStorage.states(NWStorage.dolphinConsole(gameID: gameID)) }

    @discardableResult
    static func prepareCore() -> Bool {
        lock.lock(); defer { lock.unlock() }
        if initialized { return true }
        try? FileManager.default.createDirectory(at: userRoot, withIntermediateDirectories: true)
        try? FileManager.default.createDirectory(at: NWStorage.states(.gc), withIntermediateDirectories: true)
        try? FileManager.default.createDirectory(at: NWStorage.states(.wii), withIntermediateDirectories: true)
        try? FileManager.default.createDirectory(at: NWPlayerSystem.gc.folder, withIntermediateDirectories: true)
        initialized = nwd_init(userRoot.path) == 1
        if initialized { applySettings() }
        return initialized
    }

    struct Disc {
        var gameID: String
        var title: String
        var image: UIImage?
        let isWii: Bool
        var encrypted = false
    }

    static let encryptedUnsupported: Int32 = -2

    static func probe(_ url: URL) -> Disc? {
        if ShellHomebrew.isDolphinExecutable(url) {
            let icon = ShellHomebrew.icon(url).flatMap { UIImage(contentsOfFile: $0.path) }
            let nested = url.deletingLastPathComponent().standardizedFileURL != NWPlayerSystem.gc.folder.standardizedFileURL
                && url.deletingLastPathComponent().standardizedFileURL != NWPlayerSystem.wii.folder.standardizedFileURL
            return Disc(gameID: "", title: ShellHomebrew.title(url, nested: nested), image: icon, isWii: ShellHomebrew.console(url) == .wii)
        }
        if ShellDecryptedOnly.disc(url) == .wiiEncrypted || !ShellConsole.wiiBuilt && ShellDecryptedOnly.disc(url) == .wiiDecrypted {
            return Disc(gameID: "", title: "", image: nil, isWii: true, encrypted: true)
        }
        var info = nwd_disc_info()
        var pixels = [UInt32](repeating: 0, count: 96 * 32)
        let ok = pixels.withUnsafeMutableBufferPointer { nwd_probe(url.path, &info, $0.baseAddress, UInt32($0.count)) }
        if ok == encryptedUnsupported { return Disc(gameID: "", title: "", image: nil, isWii: true, encrypted: true) }
        guard ok == 1 else { return nil }
        let id = withUnsafeBytes(of: info.game_id) { String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self) }
        let title = withUnsafeBytes(of: info.title) { String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self) }
        var image: UIImage?
        let width = Int(info.banner_width), height = Int(info.banner_height)
        if width > 0, height > 0, width * height <= pixels.count {
            let data = pixels.withUnsafeBufferPointer { Data(buffer: UnsafeBufferPointer(start: $0.baseAddress, count: width * height)) }
            if let provider = CGDataProvider(data: data as CFData),
               let cg = CGImage(width: width, height: height, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: width * 4,
                                space: CGColorSpaceCreateDeviceRGB(),
                                bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.first.rawValue | CGBitmapInfo.byteOrder32Little.rawValue),
                                provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent) {
                image = UIImage(cgImage: cg)
            }
        }
        var disc = Disc(gameID: id, title: title, image: image, isWii: info.is_wii != 0)
        if disc.isWii, ShellConsole.wiiBuilt {
            let detail = ShellWiiEngine.probe(url)
            if detail.code == encryptedUnsupported || detail.info?.needsTitleKey == true { disc.encrypted = true }
            if let info = detail.info {
                if !info.gameID.isEmpty { disc.gameID = info.gameID }
                if !info.title.isEmpty { disc.title = info.title }
                if let banner = info.banner { disc.image = banner }
            }
        }
        return disc
    }

    static let resolutionKey = "nw.gc.resolution", aspectKey = "nw.gc.aspect", volumeKey = "nw.gc.volume"
    static let speedLimitKey = "nw.gc.speedLimit", dualCoreKey = "nw.gc.dualCore", padMappingKey = "nw.gc.padMapping"
    static let shaderModeKey = "nw.gc.shaderMode", waitShadersKey = "nw.gc.waitShaders", smoothKey = "nw.gc.smoothPresentation"
    static let idleSkipKey = "nw.gc.idleSkipExt", frameInterpolationKey = "nw.gc.frameInterpolation"
    static let gpuIdleSpinKey = "nw.gc.gpuIdleSpin", mixerSkipSilentKey = "nw.gc.mixerSkipSilent"
    static var shaderMode: Int {
        let mode = UserDefaults.standard.object(forKey: shaderModeKey) as? Int ?? 2
        guard (0...2).contains(mode) else { UserDefaults.standard.set(2, forKey: shaderModeKey); return 2 }
        return mode
    }
    static var waitShaders: Bool { true }
    static var smoothPresentation: Bool { UserDefaults.standard.object(forKey: smoothKey) as? Bool ?? true }
    static var idleSkipExt: Bool { UserDefaults.standard.object(forKey: idleSkipKey) as? Bool ?? true }
    static var gpuIdleSpin: Int { min(1000, max(1, UserDefaults.standard.object(forKey: gpuIdleSpinKey) as? Int ?? 5)) }
    static var mixerSkipSilent: Bool { UserDefaults.standard.object(forKey: mixerSkipSilentKey) as? Bool ?? true }
    static var frameGenMode: Int { min(2, max(0, UserDefaults.standard.integer(forKey: frameInterpolationKey))) }
    static var resolution: Int { UserDefaults.standard.object(forKey: resolutionKey) as? Int ?? 1 }
    static var aspect: Int { UserDefaults.standard.object(forKey: aspectKey) as? Int ?? 0 }
    static var volume: Int { UserDefaults.standard.object(forKey: volumeKey) as? Int ?? 100 }
    static var speedLimit: Int { UserDefaults.standard.object(forKey: speedLimitKey) as? Int ?? 100 }
    static var dualCore: Bool { UserDefaults.standard.object(forKey: dualCoreKey) as? Bool ?? true }
    static var padMapping: String { UserDefaults.standard.string(forKey: padMappingKey) ?? "position" }

    static func applySettings() {
        nwd_set_option(Int32(NWD_OPT_INTERNAL_RESOLUTION.rawValue), Int32(ShellUpscale.scale(.gc) ?? resolution))
        nwd_set_option(Int32(NWD_OPT_ASPECT.rawValue), Int32(aspect))
        nwd_set_option(Int32(NWD_OPT_VOLUME.rawValue), Int32(volume))
        nwd_set_option(Int32(NWD_OPT_SPEED_LIMIT.rawValue), Int32(speedLimit))
        nwd_set_option(Int32(NWD_OPT_DUAL_CORE.rawValue), dualCore ? 1 : 0)
        nwd_set_option(Int32(NWD_OPT_SHADER_MODE.rawValue), Int32(shaderMode))
        nwd_set_option(Int32(NWD_OPT_WAIT_FOR_SHADERS.rawValue), waitShaders ? 1 : 0)
        nwd_set_option(Int32(NWD_OPT_SMOOTH_PRESENTATION.rawValue), smoothPresentation ? 1 : 0)
        nwd_set_option(Int32(NWD_OPT_IDLE_SKIP_EXT.rawValue), idleSkipExt ? 1 : 0)
        nwd_set_option(Int32(NWD_OPT_FRAME_INTERPOLATION.rawValue), Int32(frameGenMode))
        nwd_set_option(Int32(NWD_OPT_GPU_IDLE_SPIN_US.rawValue), Int32(gpuIdleSpin))
        nwd_set_option(Int32(NWD_OPT_MIXER_SKIP_SILENT.rawValue), mixerSkipSilent ? 1 : 0)
    }

    static func stats() -> nwd_stats {
        var stats = nwd_stats()
        nwd_get_stats(&stats)
        return stats
    }
}

enum ShellGCButtons {
    static let a = UInt32(NWD_BTN_A.rawValue), b = UInt32(NWD_BTN_B.rawValue), x = UInt32(NWD_BTN_X.rawValue)
    static let y = UInt32(NWD_BTN_Y.rawValue), z = UInt32(NWD_BTN_Z.rawValue), start = UInt32(NWD_BTN_START.rawValue)
    static let up = UInt32(NWD_BTN_UP.rawValue), down = UInt32(NWD_BTN_DOWN.rawValue)
    static let left = UInt32(NWD_BTN_LEFT.rawValue), right = UInt32(NWD_BTN_RIGHT.rawValue)
    static let l = UInt32(NWD_BTN_L.rawValue), r = UInt32(NWD_BTN_R.rawValue)
    static func mask(_ raw: Set<Int>) -> UInt32 {
        let table: [ARMSX2PadButton: UInt32] = [.cross: a, .square: b, .circle: x, .triangle: y, .R2: z, .start: start,
                                                .up: up, .down: down, .left: left, .right: right, .L1: l, .R1: r]
        return raw.reduce(0) { value, key in value | (ARMSX2PadButton(rawValue: key).flatMap { table[$0] } ?? 0) }
    }
    static func named(_ name: String) -> UInt32? {
        ["a": a, "b": b, "x": x, "y": y, "z": z, "start": start, "up": up, "down": down, "left": left, "right": right,
         "l": l, "r": r][name.lowercased()]
    }
}

@MainActor
final class ShellGCGameController: ShellGameScreenController {
    static let aspect: CGFloat = 4 / 3
    let game: NWPlayerGame
    let wii: Bool
    fileprivate private(set) var wiiProfile = ShellWiiProfile.nunchuk
    private let pointerView = ShellWiiPointerView()
    private let motion = ShellWiiMotion()
    private var pointer = CGPoint.zero, pointerShown = false
    private var padRaw = Set<Int>()
    private var rawPulse: (keys: Set<Int>, until: CFTimeInterval) = ([], 0)
    private var lastPoll: CFTimeInterval = 0
    let gameTitle: String
    let gameID: String
    fileprivate let discID: String?
    fileprivate private(set) var session: ShellGCSession!
    private let stage = UIView()
    private let gameView = ShellMetalLayerView()
    private let cover = ShellPictureCover()
    private let pad = ShellPadView()
    private var chrome: ShellSessionChromeController?
    private var observers: [NSObjectProtocol] = []
    private var physical = false
    private var started = false
    fileprivate var running = false
    private var closing = false
    private var coreStopped = false
    private let screenExit = ShellScreenExit()
    private var padBits: UInt32 = 0
    private var padLeft = CGPoint.zero, padRight = CGPoint.zero
    private var pulse: (bits: UInt32, until: CFTimeInterval) = (0, 0)
    private var stickPulse: (main: CGPoint, until: CFTimeInterval) = (.zero, 0)
    private var pulseTimer: Timer?
    private var link: CADisplayLink?
    private var watch: Timer?
    private weak var externalContainer: ShellExternalContainer?
    private var thermalCap: ShellDisplayRateCap?
    fileprivate var studying = false
    private var studyWatch: Timer?
    private var studySeen = false
    private var lastPictureSize = CGSize.zero
    private let queue = DispatchQueue(label: "nw.gamecube.session", qos: .userInitiated)

    init(game: NWPlayerGame, disc: ShellGCHost.Disc?, wii: Bool = false) {
        self.game = game
        self.wii = wii
        gameTitle = (disc?.title.isEmpty == false ? disc?.title : nil) ?? game.title
        discID = disc?.gameID.isEmpty == false ? disc?.gameID : nil
        gameID = discID ?? (game.isHomebrew ? "HB-" + (game.relativePath as NSString).deletingPathExtension.replacingOccurrences(of: "/", with: "-") : game.title)
        super.init(nibName: nil, bundle: nil)
        modalPresentationStyle = .fullScreen
        session = ShellGCSession(controller: self, title: gameTitle, console: wii ? .wii : .gc)
    }
    private var pictureAspect: CGFloat { wii ? ShellWiiHost.pictureAspect : Self.aspect }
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
        gameView.metalLayer.contentsScale = UIScreen.main.scale
        gameView.metalLayer.framebufferOnly = true
        attachGameView()
        if wii {
            physical = ShellPhysicalPads.inUse
            wiiProfile = ShellWiiHost.profile(for: gameID, physical: physical)
            pointerView.moved = { [weak self] point in self?.pointTo(point) }
            view.addSubview(pointerView)
            motion.configure()
        }
        pad.console = wii ? wiiProfile.padConsole : .gc
        pad.input = { [weak self] raw, left, right in
            guard let self else { return }
            self.padRaw = raw
            self.padBits = ShellGCButtons.mask(raw); self.padLeft = left; self.padRight = right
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
            self.boot(state: nil)
        }
    }

    private func boot(state: URL?) {
        let layer = Unmanaged.passUnretained(gameView.metalLayer).toOpaque()
        let path = game.url.path
        ShellGCHost.applySettings()
        if wii { ShellWiiHost.applySettings() }
        cover.watch(ready: { [weak self] in
            guard self?.running == true else { return false }
            let stats = ShellGCHost.stats()
            return stats.running != 0 && stats.fps.isFinite && stats.fps > 0
        }, holding: { [weak self] in
            guard let self else { return true }
            return self.session.pauseMenuVisible || self.session.editingPad || self.session.graphicsPreparation() != nil
        })
        queue.async { [weak self] in
#if NW_SIDELOAD_JIT
            _ = nwd_use_jit_pool(NWSideloadJIT.enginePool)
#endif
            let result = nwd_boot(path, layer, state?.path)
            let ok = result == 1
            let encrypted = result == ShellGCHost.encryptedUnsupported
            DispatchQueue.main.async {
                MainActor.assumeIsolated {
                    guard let self, !self.closing else { return }
                    if ok {
                        self.running = true
                        ShellLibraryMemory.played(self.game.id)
                        self.startWatching()
                        self.pushInput()
                        ShellGCDev.sessionStarted(self)
                    } else {
                        let failed = self.wii ? L("Impossibile avviare il gioco Wii.") : L("Impossibile avviare il gioco GameCube.")
                        ShellState.shared.message = encrypted ? ShellDecryptedOnly.message : failed
                        self.close()
                    }
                }
            }
        }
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
            MainActor.assumeIsolated { if let session = self?.session, !session.editingPad, !(self?.studying ?? false) { session.pauseMenuVisible = true } }
        })
        ShellSessionCenter.shared.begin(session)
    }

    private func connectControllers() {
        physical = ShellPhysicalPads.inUse
        if wii { refreshWiiProfile() }
        if physical || (wii && motion.active), link == nil {
            let link = CADisplayLink(target: self, selector: #selector(pollControllers))
            if !(wii && motion.active) { link.preferredFrameRateRange = CAFrameRateRange(minimum: 30, maximum: 60, preferred: 60) }
            link.add(to: .main, forMode: .common)
            self.link = link
        } else if !physical && !(wii && motion.active) {
            link?.invalidate(); link = nil
            pushInput()
        }
        view.setNeedsLayout()
    }

    private func startWatching() {
        watch?.invalidate()
        watch = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated {
                guard let self, self.running, !self.closing else { return }
                ShellGCPerfLog.tick(game: self.gameID, console: self.wii ? "wii" : "gc")
                if nwd_is_running() == 0 {
                    ShellState.shared.message = self.wii ? L("Il gioco Wii si è chiuso. Puoi riavviarlo dalla libreria.")
                        : L("Il gioco GameCube si è chiuso. Puoi riavviarlo dalla libreria.")
                    self.close()
                }
            }
        }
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
        if wii {
            pointerView.frame = frames.picture
            pointerView.isUserInteractionEnabled = !editing
            if pad.console != wiiProfile.padConsole { pad.console = wiiProfile.padConsole }
        }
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

    private func surfaceChanged() {
        let size = gameView.bounds.size
        guard size != lastPictureSize, size.width > 0, size.height > 0 else { return }
        lastPictureSize = size
        gameView.metalLayer.drawableSize = CGSize(width: size.width * gameView.metalLayer.contentsScale,
                                                  height: size.height * gameView.metalLayer.contentsScale)
        guard running else { return }
        queue.async { nwd_surface_changed(nil) }
    }

    override func viewWillTransition(to size: CGSize, with coordinator: any UIViewControllerTransitionCoordinator) {
        releaseTouch()
        super.viewWillTransition(to: size, with: coordinator)
    }

    private lazy var turbo = ShellTurboLine { [weak self] in self?.pollControllers() }

    private func pushInput() {
        if wii { pushWiiInput(); return }
        var bits = padBits
        var main = CGPoint(x: padLeft.x, y: -padLeft.y), cStick = CGPoint(x: padRight.x, y: -padRight.y)
        var l: Float = bits & ShellGCButtons.l != 0 ? 1 : 0, r: Float = bits & ShellGCButtons.r != 0 ? 1 : 0
        let now = CACurrentMediaTime()
        if now < pulse.until { bits |= pulse.bits }
        if now < stickPulse.until { main = stickPulse.main }
        if physical, let pad = GCController.current?.extendedGamepad ?? GCController.controllers().first(where: ShellPhysicalPads.isReal)?.extendedGamepad {
            let letters = ShellGCHost.padMapping == "letters"
            var keys: UInt32 = 0
            func on(_ button: GCControllerButtonInput?) -> Bool { button?.isPressed ?? false }
            if on(pad.buttonA) { keys |= ShellGCButtons.a }
            if on(pad.buttonB) { keys |= letters ? ShellGCButtons.b : ShellGCButtons.x }
            if on(pad.buttonX) { keys |= letters ? ShellGCButtons.x : ShellGCButtons.b }
            if on(pad.buttonY) { keys |= ShellGCButtons.y }
            if on(pad.rightShoulder) || on(pad.leftShoulder) { keys |= ShellGCButtons.z }
            if on(pad.buttonMenu) { bits |= ShellGCButtons.start }
            if pad.dpad.up.isPressed { bits |= ShellGCButtons.up }
            if pad.dpad.down.isPressed { bits |= ShellGCButtons.down }
            if pad.dpad.left.isPressed { bits |= ShellGCButtons.left }
            if pad.dpad.right.isPressed { bits |= ShellGCButtons.right }
            if pad.leftTrigger.value > 0.5 { keys |= ShellGCButtons.l }
            if pad.rightTrigger.value > 0.5 { keys |= ShellGCButtons.r }
            let sent = turbo.filter(keys, keys: ShellGCButtons.mask(ShellConsole.gc.turboKeys))
            func trigger(_ bit: UInt32, _ value: Float) -> Float { sent & bit == keys & bit ? value : sent & bit != 0 ? 1 : 0 }
            let left = trigger(ShellGCButtons.l, pad.leftTrigger.value), right = trigger(ShellGCButtons.r, pad.rightTrigger.value)
            bits |= sent & ~(ShellGCButtons.l | ShellGCButtons.r)
            l = max(l, left); r = max(r, right)
            if left > 0.95 { bits |= ShellGCButtons.l }
            if right > 0.95 { bits |= ShellGCButtons.r }
            let ls = pad.leftThumbstick, rs = pad.rightThumbstick
            if abs(ls.xAxis.value) + abs(ls.yAxis.value) > 0.05 { main = CGPoint(x: CGFloat(ls.xAxis.value), y: CGFloat(ls.yAxis.value)) }
            if abs(rs.xAxis.value) + abs(rs.yAxis.value) > 0.05 { cStick = CGPoint(x: CGFloat(rs.xAxis.value), y: CGFloat(rs.yAxis.value)) }
        }
        nwd_set_pad(0, bits, Float(main.x), Float(main.y), Float(cStick.x), Float(cStick.y), l, r)
    }

    @objc private func pollControllers() { if running, !closing { pushInput() } }

    private func refreshWiiProfile() {
        let profile = ShellWiiHost.profile(for: gameID, physical: physical)
        guard profile != wiiProfile else { return }
        wiiProfile = profile
        padRaw = []; padLeft = .zero; padRight = .zero
        pad.releaseAll()
        view.setNeedsLayout()
        pushInput()
    }
    fileprivate func chooseWiiProfile(_ profile: ShellWiiProfile?, reconnect: Bool = true) {
        ShellWiiHost.choose(profile, for: gameID)
        let effective = ShellWiiHost.profile(for: gameID, physical: physical)
        wiiProfile = effective
        padRaw = []; padLeft = .zero; padRight = .zero
        pad.releaseAll()
        pad.console = effective.padConsole
        view.setNeedsLayout()
        if running, reconnect, ShellWiiEngine.lastState[0]?.attachment == effective.attachment { replugAttachment() } else { pushInput() }
    }
    fileprivate func pointTo(_ point: CGPoint) {
        guard running, !closing, !session.pauseMenuVisible, !session.editingPad else { return }
        pointer = point; pointerShown = true
        pushInput()
    }

    private func pushWiiInput() {
        let now = CACurrentMediaTime()
        let dt = lastPoll == 0 ? 0 : min(0.1, now - lastPoll)
        lastPoll = now
        var raw = padRaw
        if now < rawPulse.until { raw.formUnion(rawPulse.keys) }
        var left = padLeft
        if now < stickPulse.until { left = CGPoint(x: stickPulse.main.x, y: -stickPulse.main.y) }
        var state = ShellWiiInput.state(profile: wiiProfile, raw: raw, left: left, right: padRight)
        if raw.contains(ARMSX2PadButton.R3.rawValue) { motion.recentre(); pointer = .zero }
        if motion.active {
            let orientation = view.window?.windowScene?.effectiveGeometry.interfaceOrientation ?? .portrait
            motion.update(orientation: orientation)
            if motion.gyroPointer { pointer = motion.pointer; pointerShown = true }
            if motion.tiltOn { state.tiltPitch = motion.tilt.pitch; state.tiltRoll = motion.tilt.roll }
            if motion.shaking { state.shake = 1; if wiiProfile == .nunchuk { state.nunchukShake = 1 } }
        }
        if physical, let gamepad = GCController.current?.extendedGamepad ?? GCController.controllers().first(where: ShellPhysicalPads.isReal)?.extendedGamepad {
            var moved = pointer
            if ShellWiiInput.merge(&state, pad: gamepad, profile: wiiProfile, pointer: &moved, dt: dt, turbo: turbo) {
                pointer = moved; pointerShown = true
                if motion.gyroPointer { motion.recentre() }
            }
        }
        state.irX = Float(pointer.x); state.irY = Float(pointer.y); state.irOffscreen = !pointerShown
        ShellWiiEngine.setWiimote(0, state)
    }

    fileprivate func pressRaw(_ keys: Set<Int>, seconds: Double) {
        rawPulse = (keys, CACurrentMediaTime() + seconds)
        pushInput()
        schedulePulseEnd(seconds)
    }
    fileprivate func press(_ bits: UInt32, seconds: Double) {
        pulse = (bits, CACurrentMediaTime() + seconds)
        pushInput()
        schedulePulseEnd(seconds)
    }
    fileprivate func stick(_ main: CGPoint, seconds: Double) {
        stickPulse = (main, CACurrentMediaTime() + seconds)
        pushInput()
        schedulePulseEnd(seconds)
    }
    private func schedulePulseEnd(_ seconds: Double) {
        pulseTimer?.invalidate()
        pulseTimer = Timer.scheduledTimer(withTimeInterval: seconds, repeats: false) { [weak self] _ in
            MainActor.assumeIsolated { self?.pulse = (0, 0); self?.stickPulse = (.zero, 0); self?.rawPulse = ([], 0); self?.pushInput() }
        }
    }

    private func releaseTouch() {
        padBits = 0; padLeft = .zero; padRight = .zero; pulse = (0, 0); stickPulse = (.zero, 0)
        padRaw = []; rawPulse = ([], 0)
        pad.releaseAll(); nwd_release_input()
        if wii { pushInput() }
    }

    fileprivate func setPaused(_ on: Bool) {
        releaseTouch()
        if ShellPauseQuiet.enabled { link?.isPaused = on }
        queue.async { nwd_pause(on ? 1 : 0) }
    }
    fileprivate func setEditing(_ on: Bool) {
        setPaused(on)
        pad.editing = on
        view.setNeedsLayout()
    }
    fileprivate func reloadControls() {
        if wii { motion.configure(); ShellWiiHost.applySettings(); link?.invalidate(); link = nil }
        pad.reload(); connectControllers(); ShellGCHost.applySettings()
    }

    fileprivate func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        let file = FileManager.default.temporaryDirectory.appendingPathComponent("nw-gc-capture-\(UUID().uuidString).png")
        queue.async {
            let ok = nwd_screenshot(file.path, 1500) == 1
            let image = ok ? UIImage(contentsOfFile: file.path) : nil
            try? FileManager.default.removeItem(at: file)
            DispatchQueue.main.async { MainActor.assumeIsolated { done(image) } }
        }
    }

    fileprivate func stateURL(_ slot: Int) -> URL {
        stateFiles.url(slot)
    }
    fileprivate var stateFiles: ShellStateFiles {
        ShellStateFiles(folder: game.isHomebrew ? NWStorage.states(wii ? .wii : .gc) : ShellGCHost.statesRoot(gameID: gameID), prefix: gameID + ".s", suffix: "", digits: 2)
    }
    fileprivate func save(slot: Int, _ done: @escaping @MainActor (Bool) -> Void) {
        let url = stateURL(slot)
        queue.async {
            let ok = nwd_save_state(url.path) == 1
            DispatchQueue.main.async { MainActor.assumeIsolated { done(ok) } }
        }
    }
    fileprivate func load(slot: Int, _ done: @escaping @MainActor (Bool) -> Void) {
        let url = stateURL(slot)
        guard ShellStateCheck.dolphin(url, gameID: discID).loadable else { done(false); return }
        queue.async { [weak self] in
            let ok = nwd_load_state(url.path) == 1
            DispatchQueue.main.async {
                MainActor.assumeIsolated {
                    if ok, let self, self.wii { self.pushInput() }
                    done(ok)
                }
            }
        }
    }
    private static let replugStep: Double = 0.8
    fileprivate func replugAttachment() {
        var bare = ShellWiiEngine.lastState[0] ?? ShellWiiState()
        bare.attachment = .none
        ShellWiiEngine.setWiimote(0, bare)
        DispatchQueue.main.asyncAfter(deadline: .now() + Self.replugStep) { [weak self] in
            MainActor.assumeIsolated { if let self, self.running, !self.closing { self.pushInput() } }
        }
    }
    fileprivate func hasState(_ slot: Int) -> Bool { FileManager.default.fileExists(atPath: stateURL(slot).path) }

    fileprivate func study() {
        guard !studying, !closing, presentedViewController == nil else { return }
        studying = true
        releaseTouch()
        snapshot { [weak self] image in
            guard let self else { return }
            self.setPaused(true)
            guard let image else {
                self.studying = false
                self.setPaused(false)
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
        if !closing, !session.pauseMenuVisible { setPaused(false) }
    }

    fileprivate func restartGame() {
        session.pauseMenuVisible = false
        releaseTouch()
        running = false
        queue.async { nwd_stop() }
        boot(state: nil)
    }

    func close() {
        guard !closing else { return }
        closing = true
        releaseTouch()
        pulseTimer?.invalidate(); studyWatch?.invalidate(); watch?.invalidate()
        link?.invalidate(); link = nil
        motion.stop()
        thermalCap?.stop(); thermalCap = nil
        attachExternal(nil)
        for observer in observers { NotificationCenter.default.removeObserver(observer) }
        observers.removeAll()
        ShellSessionCenter.shared.end(session)
        ShellSessionExit.shared.begin(session)
        ShellGCDev.sessionEnded()
        running = false
        screenExit.leave(self)
        queue.async {
            nwd_stop()
            DispatchQueue.main.async {
                MainActor.assumeIsolated {
                    self.coreStopped = true
                    self.screenExit.afterLeaving(self) {
                        ShellGCSession.current = nil
                        ShellSessionExit.shared.finish(self.session)
                    }
                }
            }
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
        gameView.metalLayer.contentsScale = container.screenScale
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
    fileprivate var finished: Bool { closing && coreStopped && presentingViewController == nil }
    fileprivate var padConsole: ShellConsole { pad.console }
    fileprivate func touchPicture(_ point: CGPoint) { pointTo(pointerView.normalized(point)) }
    fileprivate var devInput: [String: Any] {
        ["profile": wiiProfile.rawValue, "pointerShown": pointerShown, "pointer": [Double(pointer.x), Double(pointer.y)],
         "wiimote": ShellWiiEngine.lastState[0]?.summary ?? [:], "options": ShellWiiEngine.lastOptions.mapKeys { String($0) }]
    }
}

private extension Dictionary {
    func mapKeys<T: Hashable>(_ transform: (Key) -> T) -> [T: Value] { Dictionary<T, Value>(map { (transform($0.key), $0.value) }, uniquingKeysWith: { first, _ in first }) }
}

@MainActor
@Observable
final class ShellGCSession: ShellEmulatorSession {
    static var current: ShellGCSession?
    static let quickSlot = 0

    static func launch(game: NWPlayerGame, forceWii: Bool = false) {
        if ShellSessionExit.shared.later({ launch(game: game, forceWii: forceWii) }) { return }
        let state = ShellState.shared
        NWStorageLinks.shared()
        if let previous = current {
            guard previous.controller?.finished ?? true else { return }
            current = nil
        }
        guard state.runningGame == nil, !state.stopping else {
            state.afterEndingPS2 { launch(game: game, forceWii: forceWii) }
            return
        }
        guard ShellGCHost.prepareCore() else {
            state.message = game.system == .wii ? L("Impossibile avviare il gioco Wii.") : L("Impossibile avviare il gioco GameCube.")
            return
        }
        let disc = ShellGCHost.probe(game.url)
        if disc?.encrypted == true {
            state.message = ShellDecryptedOnly.message
            return
        }
        let wii = disc?.isWii == true || forceWii
        if disc?.isWii == true, !ShellConsole.wiiBuilt {
            state.message = L("I dischi Wii non sono supportati: NW-Emuji gioca solo i dischi GameCube.")
            return
        }
        if disc?.isWii == true, !ShellWiiEngine.available {
            state.message = L("Il motore di questa versione non avvia ancora i dischi Wii.")
            return
        }
        guard let host = UIApplication.shared.shellTopController else { return }
        let controller = ShellGCGameController(game: game, disc: disc, wii: wii)
        current = controller.session
        host.present(controller, animated: true)
    }

    @ObservationIgnored fileprivate weak var controller: ShellGCGameController?
    let console: ShellConsole
    let title: String
    let capabilities: ShellSessionCapabilities
    var conventionsScope: String? { controller?.discID.map { (console == .wii ? "wii:" : "gc:") + $0 } }
    init(controller: ShellGCGameController, title: String, console: ShellConsole = .gc) {
        self.controller = controller; self.title = title; self.console = console
        capabilities = Self.supported(console: console)
    }
    static func supported(console: ShellConsole) -> ShellSessionCapabilities {
        var capabilities: ShellSessionCapabilities = [.quickSave, .quickLoad, .saveSlots, .fastForward, .snapshot, .study, .restart,
                                                      .arrangePad, .controllerSettings, .consoleSettings, .padToggle]
        if console == .wii { capabilities.insert(.wiiAttachment) }
        return capabilities
    }

    var pauseMenuVisible = false { didSet { if pauseMenuVisible != oldValue { controller?.setPaused(pauseMenuVisible) } } }
    var editingPad = false {
        didSet {
            guard editingPad != oldValue else { return }
            controller?.setEditing(editingPad)
            if editingPad { pauseMenuVisible = false }
        }
    }
    var controllerConnected: Bool { controller?.physicalConnected ?? false }
    var padVisible: Bool {
        get { ShellConsoleOptions(console: console).flag("visible", true) }
        set { ShellConsoleOptions(console: console).setPadVisible(newValue); controller?.view.setNeedsLayout() }
    }
    @ObservationIgnored private var heldChange = 0
    func setFastForward(multiplier: Int, silent: Bool) {
        heldChange += 1
        if multiplier > 1 {
            nwd_set_option(Int32(NWD_OPT_VOLUME.rawValue), 0)
            nwd_set_option(Int32(NWD_OPT_SPEED_LIMIT.rawValue), Int32(multiplier * 100))
            return
        }
        nwd_set_option(Int32(NWD_OPT_SPEED_LIMIT.rawValue), Int32(ShellGCHost.speedLimit))
        let change = heldChange
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.2) { [weak self] in
            guard self == nil || self?.heldChange == change else { return }
            nwd_set_option(Int32(NWD_OPT_VOLUME.rawValue), Int32(ShellGCHost.volume))
        }
    }
    func manualSlots(_ ready: @escaping @MainActor (ShellManualSlots?) -> Void) {
        guard let host = controller else { ready(nil); return }
        let files = host.stateFiles, gameID = host.discID
        ready(ShellManualSlots(files: files, save: host.save, load: host.load, check: { ShellStateCheck.dolphin(files.url($0), gameID: gameID) },
                               elsewhere: {
                                   guard let gameID else { return [] }
                                   return ShellForeignSlot.beside(files, start: String(gameID.prefix(3))) { .otherEdition(String($0.prefix(6))) }
                               }, usualSize: 128 << 20))
    }
    func quickSave(_ done: @escaping @MainActor (Bool) -> Void) { controller?.save(slot: Self.quickSlot, done) ?? done(false) }
    func quickLoad(_ done: @escaping @MainActor (Bool) -> Void) { controller?.load(slot: Self.quickSlot, done) ?? done(false) }
    func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        guard let controller else { done(nil); return }
        controller.snapshot(done)
    }
    func study() { controller?.study() }
    func restart() { controller?.restartGame() }
    func quit() { pauseMenuVisible = false; controller?.close() }
    func graphicsPreparation() -> (prepared: Int, total: Int)? {
        var progress = nwd_prepare_progress()
        nwd_get_prepare_progress(&progress)
        guard progress.preparing != 0 else { return nil }
        return (Int(min(progress.prepared, progress.total)), Int(progress.total))
    }
    func skipGraphicsPreparation() { nwd_skip_prepare() }
    func shaderWork() -> ShellShaderWork? {
        var stats = nwd_shader_stats()
        nwd_get_shader_stats(&stats)
        return ShellShaderWork(stamp: stats.stalls)
    }

    func readFPS() -> ShellFPSReading {
        if pauseMenuVisible || editingPad { return .paused }
        let stats = ShellGCHost.stats()
        if stats.paused != 0 { return .paused }
        guard stats.running != 0, stats.fps.isFinite, stats.vps > 0 else { return .unavailable }
        return .make(fps: stats.fps, speedPercent: stats.speed.isFinite && stats.speed > 0 ? stats.speed : nil)
    }
    func sheet(_ kind: ShellSessionSheet) -> AnyView? {
        let target = controller
        switch kind {
        case .controls:
            return AnyView(NavigationStack { ShellConsoleControllerSettings(console: console) }.onDisappear { [weak target] in target?.reloadControls() })
        case .settings where console == .wii:
            return AnyView(ShellSettingsView.console { ShellWiiSettingsView(inGame: true) }
                .onDisappear { [weak target] in target?.reloadControls() })
        case .settings:
            return AnyView(ShellSettingsView.console { ShellGCSettingsView(inGame: true) }
                .onDisappear { [weak target] in target?.reloadControls() })
        case .wiiAttachment:
            guard let target else { return nil }
            return AnyView(ShellWiiAttachmentView(gameID: target.gameID, current: target.wiiProfile) { [weak self, weak target] profile in
                target?.chooseWiiProfile(profile)
                self?.pauseMenuVisible = false
            })
        case .states: return AnyView(ShellManualSlotSheet(session: self, mode: .load))
        default:
            return nil
        }
    }
    func resetPadArrangement(landscape: Bool) {
        let pad = controller?.padConsole ?? console
        ShellPadCustom.reset(landscape: landscape, layout: ShellConsoleOptions(console: pad).layout, console: pad)
    }
    func attachExternal(_ container: ShellExternalContainer?) { controller?.attachExternal(container) }
    func applyThermal(_ mode: ShellThermal.Mode) { controller?.applyThermal(mode != .normal) }
}

@MainActor
enum ShellGCDev {
#if NW_TOOLS_DEV_IMPORT
    private static var timer: Timer?
    private static weak var controller: ShellGCGameController?
    private static var samples: [[String: Any]] = []
    private static var events: [[String: Any]] = []
    private static var documents: URL { FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0] }

    static func start() {
        guard timer == nil else { return }
        let arguments = ProcessInfo.processInfo.arguments
        if let index = arguments.firstIndex(of: "--nw-gc-boot"), index + 1 < arguments.count {
            let name = arguments[index + 1]
            DispatchQueue.main.asyncAfter(deadline: .now() + 3) { boot(name) }
        }
        if let index = arguments.firstIndex(of: "--nw-wii-boot"), index + 1 < arguments.count {
            let name = arguments[index + 1]
            DispatchQueue.main.asyncAfter(deadline: .now() + 3) { bootWii(name) }
        }
        timer = Timer.scheduledTimer(withTimeInterval: 0.5, repeats: true) { _ in MainActor.assumeIsolated { poll() } }
    }
    private static func boot(_ name: String) {
        guard let game = NWPlayerLibrary.games().first(where: { $0.system == .gc && ($0.relativePath == name || $0.title == name) }) else {
            note(["event": "boot", "ok": false, "reason": "not found: " + name]); return
        }
        ShellGCSession.launch(game: game)
    }
    private static func bootWii(_ name: String) {
        let match = { (game: NWPlayerGame) in game.relativePath == name || game.title == name || game.url.lastPathComponent == name }
        let games = NWPlayerLibrary.games()
        guard let game = games.first(where: { $0.system == .wii && match($0) }) ?? games.first(where: { $0.system == .gc && match($0) }) else {
            note(["event": "boot", "ok": false, "reason": "not found: " + name]); return
        }
        ShellGCSession.launch(game: game, forceWii: ProcessInfo.processInfo.arguments.contains("--nw-wii-stub"))
    }
    private static func wiiKeys(_ name: String, _ profile: ShellWiiProfile) -> Set<Int> {
        let common: [String: ARMSX2PadButton] = ["up": .up, "down": .down, "left": .left, "right": .right, "plus": .start, "+": .start,
                                                 "minus": .select, "-": .select, "home": .L3]
        let remote: [String: ARMSX2PadButton] = ["a": .cross, "b": .R2, "1": .square, "2": .circle, "c": .L1, "z": .L2, "shake": .triangle, "recentre": .R3]
        let classic: [String: ARMSX2PadButton] = ["a": .circle, "b": .cross, "x": .triangle, "y": .square, "l": .L1, "r": .R1, "zl": .L2, "zr": .R2]
        let key = name.lowercased()
        let table = common.merging(profile == .classic ? classic : remote) { a, _ in a }
        return table[key].map { [$0.rawValue] } ?? []
    }
    static func sessionStarted(_ controller: ShellGCGameController) { self.controller = controller; samples.removeAll(); note(["event": "started"]) }
    static func sessionEnded() { controller = nil; note(["event": "ended"]) }

    private static func note(_ event: [String: Any]) {
        var entry = event; entry["t"] = Date().timeIntervalSince1970
        events.append(entry)
        if events.count > 60 { events.removeFirst(events.count - 60) }
    }

    private static func poll() {
        let request = documents.appendingPathComponent("gc-control.request")
        if let command = try? String(contentsOf: request, encoding: .utf8) {
            try? FileManager.default.removeItem(at: request)
            run(command.trimmingCharacters(in: .whitespacesAndNewlines))
        }
        sample()
    }
    private static func run(_ command: String) {
        let parts = command.split(separator: ":").map(String.init)
        guard let verb = parts.first else { return }
        let session = ShellGCSession.current
        switch verb {
        case "boot" where parts.count > 1: boot(parts.dropFirst().joined(separator: ":"))
        case "wiiboot" where parts.count > 1: bootWii(parts.dropFirst().joined(separator: ":"))
        case "press" where parts.count > 1 && controller?.wii == true:
            if let controller {
                let keys = wiiKeys(parts[1], controller.wiiProfile)
                if !keys.isEmpty { controller.pressRaw(keys, seconds: parts.count > 2 ? Double(parts[2]) ?? 0.25 : 0.25) }
                note(["event": "press", "key": parts[1], "known": !keys.isEmpty])
            }
        case "press" where parts.count > 1:
            if let bits = ShellGCButtons.named(parts[1]) { controller?.press(bits, seconds: parts.count > 2 ? Double(parts[2]) ?? 0.25 : 0.25) }
        case "ext" where parts.count > 1:
            let profile = ShellWiiProfile(command: parts[1])
            controller?.chooseWiiProfile(profile)
            note(["event": "ext", "profile": controller?.wiiProfile.rawValue ?? "-"])
        case "reconnect": controller?.replugAttachment()
        case "extplain" where parts.count > 1:
            controller?.chooseWiiProfile(ShellWiiProfile(command: parts[1]), reconnect: false)
            note(["event": "ext", "plain": true, "profile": controller?.wiiProfile.rawValue ?? "-"])
        case "ir" where parts.count > 2:
            controller?.pointTo(CGPoint(x: Double(parts[1]) ?? 0, y: Double(parts[2]) ?? 0))
        case "touch" where parts.count > 2:
            controller?.touchPicture(CGPoint(x: Double(parts[1]) ?? 0, y: Double(parts[2]) ?? 0))
        case "attachment":
            if let view = session?.sheet(.wiiAttachment) {
                UIApplication.shared.shellTopController?.present(UIHostingController(rootView: view.preferredColorScheme(.dark)), animated: true)
            }
        case "wiisettings":
            let sheet = UIHostingController(rootView: NavigationStack { ShellWiiSettingsView(inGame: session != nil) }.preferredColorScheme(.dark))
            UIApplication.shared.shellTopController?.present(sheet, animated: true)
        case "stick" where parts.count > 2:
            let x = Double(parts[1]) ?? 0, y = Double(parts[2]) ?? 0
            controller?.stick(CGPoint(x: x, y: y), seconds: parts.count > 3 ? Double(parts[3]) ?? 1 : 1)
        case "pause": session?.pauseMenuVisible = true
        case "resume": session?.pauseMenuVisible = false
        case "quit": session?.quit()
        case "save" where parts.count > 1:
            let slot = Int(parts[1]) ?? 1
            controller?.save(slot: slot) { ok in note(["event": "save", "slot": slot, "ok": ok]) }
        case "load" where parts.count > 1:
            let slot = Int(parts[1]) ?? 1
            controller?.load(slot: slot) { ok in note(["event": "load", "slot": slot, "ok": ok]) }
        case "states":
            if let view = session?.sheet(.states) {
                UIApplication.shared.shellTopController?.present(UIHostingController(rootView: view.preferredColorScheme(.dark)), animated: true)
            }
        case "dismiss-top":
            if let top = UIApplication.shared.shellTopController, top.presentingViewController != nil, !(top is ShellGCGameController) { top.dismiss(animated: true) }
        case "back":
            func stack(_ controller: UIViewController) -> UINavigationController? {
                if let nav = controller as? UINavigationController { return nav }
                return controller.children.lazy.compactMap(stack).first
            }
            if let top = UIApplication.shared.shellTopController, let nav = stack(top) { nav.popViewController(animated: true) }
        case "settings":
            let sheet = UIHostingController(rootView: ShellSettingsView.console { ShellGCSettingsView(inGame: session != nil) }.preferredColorScheme(.dark))
            UIApplication.shared.shellTopController?.present(sheet, animated: true)
        case "landscape", "portrait":
            let scene = UIApplication.shared.connectedScenes.first { $0.session.role == .windowApplication } as? UIWindowScene
            scene?.requestGeometryUpdate(.iOS(interfaceOrientations: verb == "landscape" ? .landscapeRight : .portrait))
        case "study": session?.study()
        case "pad" where parts.count > 1:
            guard let console = parts.count > 2 ? ShellConsole.parse(parts[2]) : ShellSessionCenter.shared.current?.console else { break }
            let options = ShellConsoleOptions(console: console)
            options.setPadVisible(parts[1] == "show" || (parts[1] == "toggle" && !options.padVisible))
            note(["event": "pad", "console": console.rawValue, "visible": options.padVisible])
        case "snapshot":
            session?.snapshot { image in
                let saved = ShellSnapshots.save(image, title: "gc-dev")
                note(["event": "snapshot", "size": image.map { "\(Int($0.size.width))x\(Int($0.size.height))" } ?? "nil", "saved": saved])
            }
        default: break
        }
    }
    private static var lastSample: CFTimeInterval = 0
    private static func sample() {
        guard CACurrentMediaTime() - lastSample >= 1 else { return }
        lastSample = CACurrentMediaTime()
        let stats = ShellGCHost.stats()
        let point: [String: Any] = ["t": Date().timeIntervalSince1970, "running": stats.running != 0, "paused": stats.paused != 0,
                                    "fps": stats.fps, "vps": stats.vps, "speed": stats.speed,
                                    "session": ShellGCSession.current != nil, "pauseMenu": ShellGCSession.current?.pauseMenuVisible ?? false]
        if ShellGCSession.current != nil {
            samples.append(point)
            if samples.count > 180 { samples.removeFirst(samples.count - 180) }
        }
        var report: [String: Any] = ["game": controller?.gameTitle ?? "", "gameID": controller?.gameID ?? "", "latest": point,
                                     "samples": samples, "events": events, "console": controller?.wii == true ? "wii" : "gc",
                                     "wiiEngine": ShellWiiEngine.available]
        if let controller, controller.wii { report["wii"] = controller.devInput }
        if let data = try? ShellJSON.data(report, options: [.prettyPrinted, .sortedKeys]) {
            try? data.write(to: documents.appendingPathComponent("GCPlay-runtime.json"), options: .atomic)
        }
    }
#else
    static func start() {}
    static func sessionStarted(_ controller: ShellGCGameController) {}
    static func sessionEnded() {}
#endif
}

@MainActor
enum ShellGCPerfLog {
    private static var lastWrite: CFTimeInterval = 0
    private static var lastTimes: [UInt64: Double] = [:]
    private static var lastWall: CFTimeInterval = 0

    static func tick(game: String, console: String = "gc") {
        let now = CACurrentMediaTime()
        guard now - lastWrite >= 5 else { return }
        let wall = lastWall == 0 ? 0 : now - lastWall
        lastWrite = now; lastWall = now
        let stats = ShellGCHost.stats()
        let threads = threadShares(wall: wall)
        let thermal = ProcessInfo.processInfo.thermalState.rawValue
        let line = String(format: "%.0f game=%@ console=%@ fps=%.1f vps=%.1f speed=%.1f thermal=%d paused=%d threads=%@\n",
                          Date().timeIntervalSince1970, game, console, stats.fps, stats.vps, stats.speed, thermal,
                          Int(stats.paused), threads)
        let dir = NWStorage.logs
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        let url = dir.appendingPathComponent("gc-perf.txt")
        let size = (try? FileManager.default.attributesOfItem(atPath: url.path)[.size] as? Int) ?? 0
        if size > 512 * 1024 { try? FileManager.default.removeItem(at: url) }
        if let handle = try? FileHandle(forWritingTo: url) {
            _ = try? handle.seekToEnd(); try? handle.write(contentsOf: Data(line.utf8)); try? handle.close()
        } else {
            try? Data(line.utf8).write(to: url)
        }
    }

    private static func threadShares(wall: Double) -> String {
        var list: thread_act_array_t?
        var count: mach_msg_type_number_t = 0
        guard task_threads(mach_task_self_, &list, &count) == KERN_SUCCESS, let list else { return "-" }
        defer { vm_deallocate(mach_task_self_, vm_address_t(UInt(bitPattern: list)), vm_size_t(Int(count) * MemoryLayout<thread_t>.stride)) }
        var current: [UInt64: Double] = [:]
        var rows: [(String, Double)] = []
        for i in 0..<Int(count) {
            let thread = list[i]
            defer { mach_port_deallocate(mach_task_self_, thread) }
            var info = thread_extended_info_data_t()
            var size = mach_msg_type_number_t(MemoryLayout<thread_extended_info_data_t>.size / MemoryLayout<integer_t>.size)
            let ok = withUnsafeMutablePointer(to: &info) {
                $0.withMemoryRebound(to: integer_t.self, capacity: Int(size)) {
                    thread_info(thread, thread_flavor_t(THREAD_EXTENDED_INFO), $0, &size)
                }
            }
            guard ok == KERN_SUCCESS else { continue }
            var idInfo = thread_identifier_info_data_t()
            var idSize = mach_msg_type_number_t(MemoryLayout<thread_identifier_info_data_t>.size / MemoryLayout<integer_t>.size)
            let idOK = withUnsafeMutablePointer(to: &idInfo) {
                $0.withMemoryRebound(to: integer_t.self, capacity: Int(idSize)) {
                    thread_info(thread, thread_flavor_t(THREAD_IDENTIFIER_INFO), $0, &idSize)
                }
            }
            guard idOK == KERN_SUCCESS else { continue }
            let seconds = Double(info.pth_user_time + info.pth_system_time) / 1e9
            current[idInfo.thread_id] = seconds
            guard wall > 0, let before = lastTimes[idInfo.thread_id] else { continue }
            let share = (seconds - before) / wall * 100
            guard share >= 1 else { continue }
            let name = withUnsafeBytes(of: info.pth_name) { raw -> String in
                let bytes = raw.prefix { $0 != 0 }
                return String(decoding: bytes, as: UTF8.self)
            }
            rows.append((name.isEmpty ? "t\(idInfo.thread_id % 10000)" : name.replacingOccurrences(of: " ", with: "_"), share))
        }
        lastTimes = current
        return rows.sorted { $0.1 > $1.1 }.prefix(5).map { String(format: "%@:%.0f", $0.0, $0.1) }.joined(separator: ",")
    }
}
