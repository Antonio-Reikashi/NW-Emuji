// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import AVFoundation
import GameController
import SwiftUI
import UIKit
import UniformTypeIdentifiers

func XL(_ key: String) -> String { NSLocalizedString(key, tableName: "X360", comment: "") }

enum ShellX360Host {
    static var dataRoot: URL { NWStorage.engine("Xbox 360") }
    static let cacheRoot = NWStorage.prepared("Xbox 360")
    static var gamesFolder: URL {
        NWStorage.documents.appendingPathComponent("Games", isDirectory: true).appendingPathComponent("Xbox 360", isDirectory: true)
    }
    static let executable = "default.xex"

    @MainActor static var engineUsed = false
    static let coreQueue = DispatchQueue(label: "nw.x360.session", qos: .userInitiated)
    static let captureQueue = DispatchQueue(label: "nw.x360.capture", qos: .userInitiated)

    struct Title {
        var name: String
        var titleID: UInt32
        var encrypted: Bool
        var number: Int
        var count: Int
    }

    nonisolated static func probe(_ url: URL) -> (title: Title?, error: String?) {
        var info = x360c_title()
        let result = x360c_probe(url.path, &info, nil, 0)
        if result == Int32(X360C_E_UNSUPPORTED) { return (nil, XL("Il motore Xbox 360 non è disponibile in questa versione.")) }
        guard result == 0, info.flags & UInt32(X360C_TITLE_EXECUTABLE_FOUND) != 0 else {
            return (nil, XL("La cartella non contiene un gioco Xbox 360 leggibile (default.xex)."))
        }
        let name = withUnsafeBytes(of: info.name) { raw in
            String(decoding: raw.prefix(while: { $0 != 0 }), as: UTF8.self)
        }
        let encrypted = info.flags & UInt32(X360C_TITLE_ENCRYPTED) != 0
        return (Title(name: name, titleID: info.title_id, encrypted: encrypted,
                      number: Int(info.disc_number), count: Int(info.disc_count)), nil)
    }

    static func title(of url: URL) -> String { url.deletingLastPathComponent().lastPathComponent }

    nonisolated static func isGameFolder(_ url: URL) -> Bool {
        guard (try? url.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true,
              let names = try? FileManager.default.contentsOfDirectory(atPath: url.path) else { return false }
        return names.contains { $0.lowercased() == executable }
    }

    static func importArchives(_ archives: [URL]) async -> (added: Int, notes: [String]) {
        let staging = FileManager.default.temporaryDirectory.appendingPathComponent("NWX360Import", isDirectory: true)
        let prepared = await Task.detached(priority: .userInitiated) { () -> (folders: [URL], notes: [String], work: [URL]) in
            var folders: [URL] = [], notes: [String] = [], work: [URL] = []
            let fm = FileManager.default
            for archive in archives {
                let scratch = staging.appendingPathComponent(UUID().uuidString, isDirectory: true)
                let named = scratch.appendingPathComponent(archive.deletingPathExtension().lastPathComponent, isDirectory: true)
                work.append(scratch)
                do {
                    try fm.createDirectory(at: named, withIntermediateDirectories: true)
                    try NWArchiveReader.extractTree(archive, into: named)
                } catch {
                    notes.append(archive.lastPathComponent + ": " + error.localizedDescription)
                    continue
                }
                let found = gameFolders(in: named, depth: 3)
                if found.isEmpty { notes.append(L("%@: nessun gioco supportato nell’archivio.", archive.lastPathComponent)) }
                folders += found
            }
            return (folders, notes, work)
        }.value
        let imported = prepared.folders.isEmpty ? [] : await importFolders(prepared.folders)
        await Task.detached(priority: .utility) { for folder in prepared.work { try? FileManager.default.removeItem(at: folder) } }.value
        return (prepared.folders.count - imported.count, prepared.notes + imported)
    }

    nonisolated static func gameFolders(in folder: URL, depth: Int) -> [URL] {
        if isGameFolder(folder) { return [folder] }
        guard depth > 0, let items = try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.isDirectoryKey], options: [.skipsHiddenFiles]) else { return [] }
        return items.filter { (try? $0.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true }.flatMap { gameFolders(in: $0, depth: depth - 1) }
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
                    notes.append(String(format: XL("%@ è già nella libreria."), name))
                    continue
                }
                if let title = probe(folder).title, title.encrypted {
                    notes.append(String(format: XL("%@ è cifrato: NW-Emuji avvia soltanto software non cifrato."), name))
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

    static func importExecutables(_ files: [URL]) async -> [String] {
        let target = gamesFolder
        return await Task.detached(priority: .userInitiated) { () -> [String] in
            var notes: [String] = []
            let fm = FileManager.default
            try? fm.createDirectory(at: target, withIntermediateDirectories: true)
            for file in files {
                let base = file.deletingPathExtension().lastPathComponent
                let name = base.lowercased() == "default" ? file.deletingLastPathComponent().lastPathComponent : base
                guard let title = probe(file).title else {
                    notes.append(L("Non riconosciuti, restano dove sono: %@", file.lastPathComponent))
                    continue
                }
                if title.encrypted {
                    notes.append(String(format: XL("%@ è cifrato: NW-Emuji avvia soltanto software non cifrato."), file.lastPathComponent))
                    continue
                }
                let destination = target.appendingPathComponent(name, isDirectory: true)
                if fm.fileExists(atPath: destination.path) {
                    notes.append(String(format: XL("%@ è già nella libreria."), name))
                    continue
                }
                do {
                    try fm.createDirectory(at: destination, withIntermediateDirectories: false)
                    try NWPS2Files.place(file, at: destination.appendingPathComponent(executable))
                } catch {
                    try? fm.removeItem(at: destination)
                    notes.append(file.lastPathComponent + ": " + error.localizedDescription)
                }
            }
            return notes
        }.value
    }

    static var appLanguage: Int32 {
        let code = Locale.preferredLanguages.first.map { Locale(identifier: $0) }
        switch code?.language.languageCode?.identifier {
        case "ja": return 2
        case "de": return 3
        case "fr": return 4
        case "es": return 5
        case "it": return 6
        case "ko": return 7
        case "zh": return code?.language.script?.identifier == "Hant" ? 8 : 10
        case "pt": return 9
        case "pl": return 11
        case "ru": return 12
        default: return 1
        }
    }

    static let frameGenAvailable = true

    @MainActor static func runningPrefs() -> ShellX360Prefs {
        let running = ShellX360Session.current?.game.map { prefs(for: $0) } ?? ShellX360Prefs()
        return running.hasProfile ? running : ShellX360Prefs()
    }

    @MainActor static func frameGenStore() -> ShellFrameGenStore {
        let target = runningPrefs()
        return ShellFrameGenStore(read: { ShellFrameGenMode(rawValue: target.activeFrameGen) ?? .off },
                                  write: { target.frameGen = $0.rawValue; _ = x360c_set_frame_gen(Int32($0.rawValue)) },
                                  offersSaver: false)
    }

    static func prefs(for game: NWPlayerGame) -> ShellX360Prefs { ShellX360Prefs(game: folderName(game)) }
    static func folderName(_ game: NWPlayerGame) -> String { game.url.deletingLastPathComponent().lastPathComponent }

    @MainActor static func drawnScale(_ prefs: ShellX360Prefs) -> Int32 {
        let target = prefs.resolutionScale
        let mode = ShellUpscaleMode(rawValue: prefs.upscaleMode) ?? .off
        let drawn = mode == .off ? target : ShellUpscaleMode.scale(level: mode.rawValue, target: target)
        let limit = ShellX360Prefs.scaleUpgrade == .clampPhone && UIDevice.current.userInterfaceIdiom == .phone ? 2 : 3
        return Int32(max(1, min(limit, drawn)))
    }

    static func applyLiveSettings(_ prefs: ShellX360Prefs) {
        _ = x360c_set_upscale(Int32(prefs.upscaleMode))
        _ = x360c_set_frame_gen(Int32(frameGenAvailable ? prefs.activeFrameGen : 0))
    }

    nonisolated static func captureFrame() -> UIImage? {
        var width: UInt32 = 0, height: UInt32 = 0
        guard x360c_capture_frame(nil, 0, &width, &height) >= 0, width > 0, height > 0 else { return nil }
        let byteCount = Int(width) * Int(height) * 4
        var data = Data(count: byteCount)
        let result = data.withUnsafeMutableBytes { buffer in
            x360c_capture_frame(buffer.bindMemory(to: UInt8.self).baseAddress, UInt32(byteCount), &width, &height)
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

final class ShellX360GameController: ShellGameScreenController {
    static let aspect: CGFloat = 16 / 9

    let game: NWPlayerGame
    let gameTitle: String
    fileprivate private(set) var session: ShellX360Session!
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
    private var guideHeld = false
    private var padLeft = CGPoint.zero, padRight = CGPoint.zero
    private var link: CADisplayLink?
    private var stateTimer: Timer?
    private weak var externalContainer: ShellExternalContainer?
    private var thermalCap: ShellDisplayRateCap?
    private var lastPictureSize = CGSize.zero
    private var lastPictureScale: CGFloat = 0
    private(set) var startedScale: Int32 = 0
    private var swapButtons = false { didSet { pad.swapsKeyboardFaces = swapButtons } }

    init(game: NWPlayerGame, title: String) {
        self.game = game
        gameTitle = title
        super.init(nibName: nil, bundle: nil)
        modalPresentationStyle = .fullScreen
        session = ShellX360Session(controller: self, title: title)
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
        pad.console = .x360
        pad.game = ShellX360Host.folderName(game)
        pad.input = { [weak self] raw, left, right in
            guard let self else { return }
            self.padRaw = raw; self.padLeft = left; self.padRight = right
            self.pushInput()
            let guide = raw.contains(ShellX360Buttons.guide)
            defer { self.guideHeld = guide }
            if guide, !self.guideHeld { DispatchQueue.main.async { [weak self] in self?.openPauseMenu() } }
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
        let scale = Float(pictureScale)
        let path = game.url.deletingLastPathComponent().standardizedFileURL.path
        try? FileManager.default.createDirectory(at: ShellX360Host.dataRoot, withIntermediateDirectories: true)
        try? FileManager.default.createDirectory(at: ShellX360Host.cacheRoot, withIntermediateDirectories: true)
        let data = ShellX360Host.dataRoot.path, cache = ShellX360Host.cacheRoot.path
        let log = ShellX360Host.cacheRoot.appendingPathComponent("engine.log").path
        let prefs = ShellX360Host.prefs(for: game)
        let language = Int32(prefs.language), preferred = prefs.consoleLanguage, profile = prefs.profileName
        let drawnScale = ShellX360Host.drawnScale(prefs), upscale = Int32(prefs.upscaleMode)
        let frameGen = Int32(ShellX360Host.frameGenAvailable ? prefs.activeFrameGen : 0)
        let frameHold: Int32 = prefs.frameHold ? 1 : 0
        let quickPollWaits: Int32 = prefs.quickPollWaits ? 1 : 0
        let saveStates: Int32 = prefs.saveStates ? 1 : 0
        session.statesOffered = prefs.saveStates
        swapButtons = prefs.swapFaces
        startedScale = drawnScale
        cover.watch(ready: { [weak self] in
            guard let self, self.running else { return false }
            var stats = x360c_stats()
            return x360c_get_stats(&stats) == 0 && stats.frames > 0
        }, holding: { [weak self] in
            guard let self else { return true }
            return self.session.pauseMenuVisible || self.session.editingPad || self.session.graphicsPreparation() != nil
        })
        running = true
        ShellX360Host.engineUsed = true
        ShellX360Host.coreQueue.async { [self] in
#if NW_SIDELOAD_JIT
            _ = x360c_use_jit_pool(NWSideloadJIT.enginePool)
#endif
            var result: Int32 = data.withCString { dataPtr in
                cache.withCString { cachePtr in
                    log.withCString { logPtr in
                        profile.withCString { profilePtr in
                            var options = x360c_options()
                            options.data_dir = dataPtr
                            options.cache_dir = cachePtr
                            options.log_path = logPtr
                            options.language = language
                            options.preferred_language = preferred
                            options.log_level = 1
                            options.profile_name = profilePtr
                            return x360c_create(&options)
                        }
                    }
                }
            }
            if result == 0 {
                _ = x360c_set_resolution_scale(drawnScale)
                _ = x360c_set_upscale(upscale)
                _ = x360c_set_frame_gen(frameGen)
                _ = x360c_set_frame_hold(frameHold)
                _ = x360c_set_quick_poll_waits(quickPollWaits)
                _ = x360c_set_save_states(saveStates)
                x360c_set_surface(layer, UInt32(size.width), UInt32(size.height), scale)
                result = x360c_run(path, nil, nil)
            }
            let reason = String(cString: x360c_last_error())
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
                var stats = x360c_stats()
                if x360c_get_stats(&stats) == 0, stats.state == Int32(X360C_STATE_TITLE_ENDED) {
                    self.close()
                } else {
                    self.session.pollDisc()
                }
            }
        }
    }

    private func coreFailed(result: Int32, reason: String) {
        running = false
        ShellState.shared.message = result == Int32(X360C_E_UNSUPPORTED)
            ? XL("Il motore Xbox 360 non è disponibile in questa versione.")
            : ShellEngineMessage.failure(.x360, opening: XL("Impossibile avviare il gioco Xbox 360."), reason: reason)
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
                guard let session = self?.session, !session.editingPad, !session.discPrompt else { return }
                session.pauseMenuVisible = true
            }
        })
        ShellSessionCenter.shared.begin(session)
        x360c_set_thermal_state(Int32(ProcessInfo.processInfo.thermalState.rawValue))
        observers.append(NotificationCenter.default.addObserver(forName: ProcessInfo.thermalStateDidChangeNotification, object: nil, queue: .main) { _ in
            x360c_set_thermal_state(Int32(ProcessInfo.processInfo.thermalState.rawValue))
        })
        observers.append(NotificationCenter.default.addObserver(forName: AVAudioSession.interruptionNotification, object: nil, queue: .main) { [weak self] note in
            let raw = note.userInfo?[AVAudioSessionInterruptionTypeKey] as? UInt
            MainActor.assumeIsolated {
                guard let self, self.running, raw == AVAudioSession.InterruptionType.ended.rawValue else { return }
                if !self.session.pauseMenuVisible && !self.session.discPrompt { _ = x360c_pause(1); _ = x360c_pause(0) }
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
        let frames = ShellSessionLayout.frames(size: size, safe: safe, aspect: Self.aspect, physical: edgePad || (physical && !editing), padHidden: hidden,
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
        _ = x360c_set_surface(layer, UInt32(drawable.width), UInt32(drawable.height), Float(scale))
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
        var bits = ShellX360Buttons.mask(padRaw) & ~UInt32(X360C_BUTTON_GUIDE)
        var left = CGPoint(x: padLeft.x, y: -padLeft.y), right = CGPoint(x: padRight.x, y: -padRight.y)
        var lt: Float = padRaw.contains(ARMSX2PadButton.L2.rawValue) ? 1 : 0
        var rt: Float = padRaw.contains(ARMSX2PadButton.R2.rawValue) ? 1 : 0
        if physical, let gamepad = GCController.current?.extendedGamepad ?? GCController.controllers().first(where: ShellPhysicalPads.isReal)?.extendedGamepad {
            var keys: UInt32 = 0
            func on(_ button: GCControllerButtonInput?) -> Bool { button?.isPressed ?? false }
            if on(gamepad.buttonA) { keys |= UInt32(X360C_BUTTON_A) }
            if on(gamepad.buttonB) { keys |= UInt32(X360C_BUTTON_B) }
            if on(gamepad.buttonX) { keys |= UInt32(X360C_BUTTON_X) }
            if on(gamepad.buttonY) { keys |= UInt32(X360C_BUTTON_Y) }
            if on(gamepad.leftShoulder) { keys |= UInt32(X360C_BUTTON_LEFT_SHOULDER) }
            if on(gamepad.rightShoulder) { keys |= UInt32(X360C_BUTTON_RIGHT_SHOULDER) }
            if on(gamepad.leftThumbstickButton) { keys |= UInt32(X360C_BUTTON_LEFT_THUMB) }
            if on(gamepad.rightThumbstickButton) { keys |= UInt32(X360C_BUTTON_RIGHT_THUMB) }
            if on(gamepad.buttonMenu) { keys |= UInt32(X360C_BUTTON_START) }
            if on(gamepad.buttonOptions) { keys |= UInt32(X360C_BUTTON_BACK) }
            if gamepad.dpad.up.isPressed { keys |= UInt32(X360C_BUTTON_DPAD_UP) }
            if gamepad.dpad.down.isPressed { keys |= UInt32(X360C_BUTTON_DPAD_DOWN) }
            if gamepad.dpad.left.isPressed { keys |= UInt32(X360C_BUTTON_DPAD_LEFT) }
            if gamepad.dpad.right.isPressed { keys |= UInt32(X360C_BUTTON_DPAD_RIGHT) }
            let leftTrigger = UInt64(1) << 40, rightTrigger = UInt64(1) << 41
            let held = UInt64(keys) | (gamepad.leftTrigger.value > 0.5 ? leftTrigger : 0) | (gamepad.rightTrigger.value > 0.5 ? rightTrigger : 0)
            let sent = turbo.filter(held, keys: UInt64(ShellX360Buttons.mask(ShellConsole.x360.turboKeys)) | leftTrigger | rightTrigger)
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
        x360c_set_buttons(bits)
        x360c_set_sticks(Float(left.x), Float(left.y), Float(right.x), Float(right.y))
        x360c_set_triggers(lt, rt)
    }

    private static func swapped(_ bits: UInt32) -> UInt32 {
        let a = UInt32(X360C_BUTTON_A), b = UInt32(X360C_BUTTON_B), x = UInt32(X360C_BUTTON_X), y = UInt32(X360C_BUTTON_Y)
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
        x360c_set_buttons(0)
        x360c_set_sticks(0, 0, 0, 0)
        x360c_set_triggers(0, 0)
    }

    fileprivate func setPaused(_ on: Bool) {
        releaseTouch()
        if ShellPauseQuiet.enabled { link?.isPaused = on }
        guard running else { return }
        _ = x360c_pause(on ? 1 : 0)
    }
    fileprivate func setEditing(_ on: Bool) {
        setPaused(on)
        pad.editing = on
        view.setNeedsLayout()
    }
    fileprivate func reloadControls() {
        swapButtons = ShellX360Host.prefs(for: game).swapFaces
        pad.reload(); connectControllers()
    }

    fileprivate func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        guard running else { done(nil); return }
        ShellX360Host.captureQueue.async {
            let image = ShellX360Host.captureFrame()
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
            _ = x360c_pause(1)
            guard let image else {
                self.studying = false
                if !self.session.pauseMenuVisible, !self.session.editingPad { _ = x360c_pause(0) }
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
        let folders = session.discAccess
        session.discAccess.removeAll()
        ShellX360Host.coreQueue.async {
            _ = x360c_stop()
            for folder in folders { folder.stopAccessingSecurityScopedResource() }
        }
    }

    fileprivate func restartGame() {
        session.pauseMenuVisible = false
        guard !closing, !studying, booted, running else { return }
        booted = false
        releaseTouch()
        stateTimer?.invalidate(); stateTimer = nil
        session.discNumber = session.launchDisc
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
        ShellX360Host.coreQueue.async {
            DispatchQueue.main.async { MainActor.assumeIsolated { self.finishClose() } }
        }
    }

    override func viewDidDisappear(_ animated: Bool) {
        super.viewDidDisappear(animated)
        if presentingViewController == nil, !closing { close() }
    }

    private func finishClose() {
        screenExit.afterLeaving(self) {
            ShellX360Session.current = nil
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
        gameView.frame = container.fit(aspect: Self.aspect)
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
final class ShellX360Session: ShellEmulatorSession {
    static var current: ShellX360Session?

    static func launch(game: NWPlayerGame) {
        if ShellSessionExit.shared.later({ launch(game: game) }) { return }
        let state = ShellState.shared
        guard current == nil else { return }
        guard !ShellX360Host.engineUsed || x360c_can_restart() == 1 else {
            state.message = XL("Per aprire un altro gioco Xbox 360 chiudi NW-Emuji e riaprila.")
            return
        }
        guard state.runningGame == nil, !state.stopping else {
            state.afterEndingPS2 { launch(game: game) }
            return
        }
        let probe = ShellX360Host.probe(game.url.deletingLastPathComponent().standardizedFileURL)
        guard let title = probe.title else {
            state.message = probe.error ?? XL("La cartella non contiene un gioco Xbox 360 leggibile (default.xex).")
            return
        }
        guard !title.encrypted else {
            state.message = XL("Questo gioco è cifrato: NW-Emuji avvia soltanto software non cifrato.")
            return
        }
        guard let host = UIApplication.shared.shellTopController else { return }
        let controller = ShellX360GameController(game: game, title: ShellX360Host.title(of: game.url))
        controller.session.titleID = title.titleID
        if title.titleID != 0 && title.count > 1 {
            controller.session.discCount = title.count
            controller.session.discNumber = title.number
            controller.session.launchDisc = title.number
        }
        current = controller.session
        host.present(controller, animated: true)
    }

    @ObservationIgnored fileprivate weak var controller: ShellX360GameController?
    var game: NWPlayerGame? { controller?.game }
    let console: ShellConsole = .x360
    let title: String
    static let supported: ShellSessionCapabilities = [.fastForward, .snapshot, .study, .restart, .arrangePad, .controllerSettings, .consoleSettings,
                                                      .padToggle]
    var capabilities: ShellSessionCapabilities {
        let base = discCount > 1 ? Self.supported.union(.discChange) : Self.supported
        return statesOffered ? base.union(ShellX360States.capabilities) : base
    }
    fileprivate(set) var statesOffered = false
    fileprivate var discCount = 1
    fileprivate var discNumber = 1
    fileprivate var launchDisc = 1
    fileprivate var discPrompt = false
    fileprivate var discBusy = false
    fileprivate var discError: String?
    @ObservationIgnored fileprivate var discAccess = Set<URL>()
    @ObservationIgnored private var externalDiscs = [Int: URL]()
    @ObservationIgnored var titleID: UInt32 = 0
    var conventionsScope: String? { titleID == 0 ? nil : "x360:" + String(format: "%08X", titleID) }
    init(controller: ShellX360GameController, title: String) {
        self.controller = controller; self.title = title
    }

    var pauseMenuVisible = false {
        didSet {
            guard pauseMenuVisible != oldValue else { return }
            controller?.setPaused(pauseMenuVisible || discPrompt)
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
        x360c_get_vibration(&large, &small)
        return (large, small)
    }
    var controllerConnected: Bool { controller?.physicalConnected ?? false }
    var padVisible: Bool {
        get { ShellConsoleOptions(console: console).flag("visible", true) }
        set { ShellConsoleOptions(console: console).setPadVisible(newValue); controller?.view.setNeedsLayout() }
    }
    func manualSlots(_ ready: @escaping @MainActor (ShellManualSlots?) -> Void) {
        ready(statesOffered ? ShellX360States.slots(self) : nil)
    }
    func quickSave(_ done: @escaping @MainActor (Bool) -> Void) {
        guard statesOffered else { done(false); return }
        ShellX360States.save(self, slot: ShellX360States.quickSlot, done)
    }
    func quickLoad(_ done: @escaping @MainActor (Bool) -> Void) {
        guard statesOffered else { done(false); return }
        ShellX360States.load(self, slot: ShellX360States.quickSlot, done)
    }
    func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        guard let controller else { done(nil); return }
        controller.snapshot(done)
    }
    func setFastForward(multiplier: Int, silent: Bool) { _ = x360c_set_speed(Int32(max(1, multiplier))) }
    var fastForwardGame: String? { game.map { Self.fastForwardKey(ShellX360Host.folderName($0)) } }
    static func fastForwardKey(_ folder: String) -> String { "x360:" + folder }
    func study() { controller?.study() }
    func restart() { controller?.restartGame() }
    func quit() { controller?.close() }
    func skipGraphicsPreparation() { _ = x360c_skip_preparation() }
    func graphicsPreparation() -> (prepared: Int, total: Int)? {
        guard controller?.running == true else { return nil }
        var done: UInt32 = 0, total: UInt32 = 0
        guard x360c_get_preparation(&done, &total) != 0 else { return nil }
        return (Int(min(done, total)), Int(total))
    }
    func shaderWork() -> ShellShaderWork? {
        var stats = x360c_stats()
        guard controller?.running == true, x360c_get_stats(&stats) == 0,
              let offset = MemoryLayout<x360c_stats>.offset(of: \.generated_frames) else { return nil }
        let pending = withUnsafeBytes(of: &stats) { $0.load(fromByteOffset: offset + MemoryLayout<UInt32>.size, as: UInt32.self) }
        return ShellShaderWork(pending: Int(pending))
    }
    var pauseDetail: String? { nil }
    var streamPicture: (view: UIView, rect: CGRect)? { nil }
    func screenArea(lower: Bool) -> (view: UIView, rect: CGRect)? { nil }
#if NW_TOOLS_DEV_IMPORT
    var devFrameCounter: UInt64? {
        var stats = x360c_stats()
        return x360c_get_stats(&stats) == 0 ? stats.frames : nil
    }
#endif

    func readFPS() -> ShellFPSReading {
        if pauseMenuVisible || editingPad { return .paused }
        var stats = x360c_stats()
        guard controller?.running == true, x360c_get_stats(&stats) == 0, stats.fps.isFinite, stats.fps > 0 else {
            return .unavailable
        }
        return .make(fps: Double(stats.fps), speedPercent: nil, figure: .realTime)
    }
    func sheet(_ kind: ShellSessionSheet) -> AnyView? {
        let target = controller
        switch kind {
        case .disc where discCount > 1:
            var state = x360c_disc_state()
            guard x360c_get_disc_state(&state) == 0 else { return nil }
            discError = nil
            return AnyView(ShellX360DiscSheet(session: self, request: Int(state.requested)))
        case .controls:
            return AnyView(NavigationStack { ShellConsoleControllerSettings(console: console) }.onDisappear { [weak target] in target?.reloadControls() })
        case .settings:
            let folder = target.map { ShellX360Host.folderName($0.game) }
            return AnyView(ShellSettingsView.console {
                ShellX360SettingsView(game: folder, gameTitle: target?.gameTitle ?? "", runningScale: target?.startedScale ?? 0,
                                      applyUpscale: { x360c_set_upscale(Int32($0)) })
            }
                .onDisappear { [weak target] in
                    guard let target else { return }
                    ShellX360Host.applyLiveSettings(ShellX360Host.prefs(for: target.game))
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

extension ShellX360Session {
    fileprivate func discs() async -> [ShellX360Disc] {
        let root = ShellX360Host.gamesFolder, title = titleID, count = discCount
        return await Task.detached(priority: .userInitiated) {
            ShellX360Disc.candidates(ShellX360Disc.entries(in: root), title: title, count: count)
        }.value
    }

    private var canShowDisc: Bool {
        controller?.running == true && controller?.presentedViewController == nil &&
            !pauseMenuVisible && !editingPad && !discPrompt && UIApplication.shared.applicationState == .active
    }

    fileprivate func pollDisc() {
        guard discCount > 1, !discBusy, canShowDisc else { return }
        var state = x360c_disc_state()
        guard x360c_get_disc_state(&state) == 0, state.requested != 0 else { return }
        let number = Int(state.requested), serial = state.serial
        discBusy = true
        discError = nil
        Task { [self] in
            defer { discBusy = false }
            let candidates = await discs().filter { $0.number == number }.map(\.folder)
            let folders = [externalDiscs[number]].compactMap { $0 } + candidates
            for folder in folders {
                guard controller?.running == true else { return }
                if await insert(folder, serial: serial) { return }
            }
            var latest = x360c_disc_state()
            guard canShowDisc, let controller,
                  x360c_get_disc_state(&latest) == 0, latest.serial == serial else { return }
            discPrompt = true
            controller.setPaused(true)
            let page = ShellX360DiscSheet(session: self, request: number)
                .preferredColorScheme(.dark)
                .onDisappear { [weak self] in
                    guard let self else { return }
                    discPrompt = false
                    if !pauseMenuVisible && !editingPad { self.controller?.setPaused(false) }
                }
            let sheet = UIHostingController(rootView: page)
            sheet.isModalInPresentation = true
            controller.present(sheet, animated: true)
        }
    }

    fileprivate func insert(_ folder: URL, serial: UInt32? = nil, external: Bool = false) async -> Bool {
        guard controller?.running == true else { return false }
        let scoped = external && !discAccess.contains(folder) && folder.startAccessingSecurityScopedResource()
        let result: Int32 = await withCheckedContinuation { reply in
            ShellX360Host.coreQueue.async {
                var state = x360c_disc_state()
                guard x360c_get_disc_state(&state) == 0, serial == nil || serial == state.serial else {
                    reply.resume(returning: Int32(X360C_E_DISC_BUSY))
                    return
                }
                reply.resume(returning: x360c_swap_disc(folder.path))
            }
        }
        var state = x360c_disc_state()
        guard controller?.running == true, result == 0, x360c_get_disc_state(&state) == 0 else {
            if scoped { folder.stopAccessingSecurityScopedResource() }
            switch result {
            case Int32(X360C_E_DISC_TITLE): discError = XL("Il disco appartiene a un altro gioco.")
            case Int32(X360C_E_DISC_COUNT): discError = XL("Il numero totale di dischi non corrisponde.")
            case Int32(X360C_E_DISC_NUMBER): discError = XL("Scegli il disco richiesto dal gioco.")
            case Int32(X360C_E_DISC_ENCRYPTED): discError = XL("Questo gioco è cifrato: NW-Emuji avvia soltanto software non cifrato.")
            case Int32(X360C_E_DISC_BUSY): discError = XL("Il lettore è occupato. Riprova.")
            default: discError = XL("La cartella non contiene un gioco Xbox 360 leggibile (default.xex).")
            }
            return false
        }
        discNumber = Int(state.current)
        if scoped { discAccess.insert(folder) }
        if external { externalDiscs[discNumber] = folder }
        discError = nil
        return true
    }
}

private struct ShellX360DiscSheet: View {
    let session: ShellX360Session
    let request: Int
    @Environment(\.dismiss) private var dismiss
    @State private var choices: [ShellX360Disc] = []
    @State private var picking = false

    private func select(_ folder: URL, external: Bool = false) {
        guard !session.discBusy else { return }
        session.discBusy = true
        Task {
            defer { session.discBusy = false }
            if await session.insert(folder, external: external) { dismiss() }
        }
    }

    var body: some View {
        NavigationStack {
            ShellForm {
                Section {
                    Text(verbatim: String(format: XL("Disco %d di %d"), session.discNumber, session.discCount))
                    ForEach(choices) { disc in
                        Button { select(disc.folder) } label: {
                            Label {
                                VStack(alignment: .leading, spacing: 3) {
                                    Text(verbatim: String(format: XL("Disco %d"), disc.number))
                                    Text(verbatim: disc.folder.lastPathComponent)
                                        .font(.caption).foregroundStyle(.secondary)
                                }
                            } icon: { Image(systemName: "opticaldisc") }
                        }
                    }
                    Button { picking = true } label: {
                        Label(XL("Scegli cartella"), systemImage: "folder")
                    }
                    if session.discBusy { ProgressView() }
                } footer: {
                    if let message = session.discError { Text(verbatim: message).foregroundStyle(.red) }
                }
            }
            .navigationTitle(request == 0 ? XL("Cambia disco") : String(format: XL("Inserisci il disco %d"), request))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button(XL("Annulla")) {
                        if request != 0 { _ = x360c_swap_disc(nil) }
                        dismiss()
                    }
                }
            }
            .disabled(session.discBusy)
            .interactiveDismissDisabled(request != 0 || session.discBusy)
            .task {
                choices = await session.discs().filter {
                    $0.number != session.discNumber && (request == 0 || request == $0.number)
                }
            }
            .fileImporter(isPresented: $picking, allowedContentTypes: [.folder]) { result in
                switch result {
                case .success(let folder): select(folder, external: true)
                case .failure(let error): session.discError = error.localizedDescription
                }
            }
        }
    }
}
