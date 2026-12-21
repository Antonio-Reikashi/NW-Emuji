// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import AVFoundation
import GameController
import SwiftUI
import UIKit

func NXL(_ key: String) -> String { NSLocalizedString(key, tableName: "Switch", comment: "") }

enum ShellSwitchHost {
    static var userRoot: URL { NWStorage.engine("Switch") }
    static var cacheRoot: URL {
        FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask)[0].appendingPathComponent("Switch", isDirectory: true)
    }
    static var gamesFolder: URL {
        NWStorage.documents.appendingPathComponent("Games", isDirectory: true).appendingPathComponent("Switch", isDirectory: true)
    }
    static var sdFolder: URL { gamesFolder.appendingPathComponent("SD", isDirectory: true) }

    nonisolated static func isProgramMain(_ url: URL) -> Bool {
        url.lastPathComponent == "main" && FileManager.default.fileExists(atPath: url.deletingLastPathComponent().appendingPathComponent("main.npdm").path)
    }

    nonisolated static func programMain(in folder: URL) -> URL? {
        var directory: ObjCBool = false
        guard FileManager.default.fileExists(atPath: folder.path, isDirectory: &directory), directory.boolValue else { return nil }
        return [folder.appendingPathComponent("main"), folder.appendingPathComponent("exefs").appendingPathComponent("main")].first(where: isProgramMain)
    }

    nonisolated static func isProgramFolder(_ url: URL) -> Bool { programMain(in: url) != nil }

    nonisolated static func programFolder(of url: URL) -> URL {
        let parent = url.deletingLastPathComponent()
        return parent.lastPathComponent.lowercased() == "exefs" ? parent.deletingLastPathComponent() : parent
    }

    nonisolated static func title(of url: URL) -> String {
        isProgramMain(url) ? programFolder(of: url).lastPathComponent : url.gameTitle
    }

    nonisolated static func profileName(_ url: URL) -> String {
        isProgramMain(url) ? programFolder(of: url).lastPathComponent + ".folder" : url.lastPathComponent
    }

    nonisolated static func homebrewID(_ url: URL) -> UInt64 {
        var hash: UInt64 = 0xCBF2_9CE4_8422_2325
        for byte in profileName(url).utf8 { hash = (hash ^ UInt64(byte)) &* 0x0000_0100_0000_01B3 }
        return 0x0500_0000_0000_0000 | (hash & 0x00FF_FFFF_FFFF_F000)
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
                    notes.append(String(format: NXL("%@ è già nella libreria."), name))
                    continue
                }
                if let main = programMain(in: folder), let error = probe(main).error {
                    notes.append(name + ": " + [NXL("Il file non è un gioco Nintendo Switch leggibile."), plainReason(error, url: nil)].filter { !$0.isEmpty }.joined(separator: " "))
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
    struct Driver: Sendable {
        let path: String
        let metal: Bool

        static func available(useMetal: Bool, lookup: (String) -> String?) -> [Driver] {
            var drivers: [Driver] = []
            if useMetal, let path = lookup("NWMetalDriver") {
                drivers.append(Driver(path: path, metal: true))
            }
            if let path = lookup("NWOfficialVitaEngine") ?? lookup("NXCore") {
                drivers.append(Driver(path: path, metal: false))
            }
            return drivers
        }

        static func binary(_ name: String) -> String? {
            guard let frameworks = Bundle.main.privateFrameworksURL else { return nil }
            let path = frameworks.appendingPathComponent("\(name).framework/\(name)").path
            guard let handle = dlopen(path, RTLD_NOW | RTLD_LOCAL | RTLD_FIRST) else { return nil }
            defer { dlclose(handle) }
            return dlsym(handle, "vkGetInstanceProcAddr") == nil ? nil : path
        }

        func canRetry(_ result: Int32, stopped: Bool) -> Bool {
            metal && !stopped && result == Int32(NXC_E_GPU)
        }
    }

    final class DriverReport: Sendable {
        let started: Double
        let metal: Bool

        init(started: Double, metal: Bool) {
            self.started = started
            self.metal = metal
        }

        func confirmed() {
            DispatchQueue.main.async { [self] in
                ShellBackendStatus.shared.confirmSwitchDriver(metal: metal, started: started)
            }
        }
    }

    @MainActor static func presentSettings(game: String?) {
        let page = NavigationStack {
            ShellSwitchSettingsView(game: game, gameTitle: game ?? "", inGame: game != nil).shellCloseButton()
        }.preferredColorScheme(.dark)
        let scene = UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }.first
        var top = scene?.keyWindow?.rootViewController
        while let next = top?.presentedViewController { top = next }
        top?.present(UIHostingController(rootView: page), animated: false)
    }

#if NW_TOOLS_DEV_IMPORT && targetEnvironment(simulator)
    @MainActor private static func testStick(_ name: String) {
        let parts = name.split(separator: ":", omittingEmptySubsequences: false)
        guard parts.count == 5, parts[1] == "left" || parts[1] == "right",
              let x = Float(parts[2]), let y = Float(parts[3]), x.isFinite, y.isFinite,
              abs(x) <= 1, abs(y) <= 1, let ms = Int(parts[4]), (50...10000).contains(ms) else { return }
        ShellSwitchSession.current?.controller?.testInput(stick: (parts[1] == "left", CGPoint(x: CGFloat(x), y: CGFloat(y))),
                                                         seconds: Double(ms) / 1000)
    }
#endif

    @MainActor static func press(_ name: String) {
#if NW_TOOLS_DEV_IMPORT && targetEnvironment(simulator)
        if name.hasPrefix("stick:") { testStick(name); return }
#endif
        let masks: [String: UInt32] = ["a": UInt32(NXC_BTN_A), "b": UInt32(NXC_BTN_B), "x": UInt32(NXC_BTN_X),
                                       "y": UInt32(NXC_BTN_Y), "plus": UInt32(NXC_BTN_PLUS), "minus": UInt32(NXC_BTN_MINUS),
                                       "up": UInt32(NXC_BTN_UP), "down": UInt32(NXC_BTN_DOWN),
                                       "left": UInt32(NXC_BTN_LEFT), "right": UInt32(NXC_BTN_RIGHT)]
        let parts = name.lowercased().split(separator: ":", maxSplits: 1)
        guard let key = parts.first, let mask = masks[String(key)] else { return }
        let hold = parts.count > 1 ? min(max(Double(parts[1]) ?? 200, 50), 10_000) / 1000 : 0.2
#if NW_TOOLS_DEV_IMPORT && targetEnvironment(simulator)
        ShellSwitchSession.current?.controller?.testInput(mask: mask, seconds: hold)
#else
        nxc_set_buttons(mask)
        DispatchQueue.main.asyncAfter(deadline: .now() + hold) { nxc_set_buttons(0) }
#endif
    }

#if NW_TOOLS_DEV_IMPORT
    @MainActor static func setFromRequest(_ request: String) {
        let parts = request.split(separator: "=", maxSplits: 1).map(String.init)
        guard parts.count == 2 else { return }
        let prefs = runningPrefs(scope: true), value = parts[1]
        switch parts[0] {
        case "docked": prefs.docked = value == "1"
        case "async": prefs.asyncShaders = value == "1"
        case "gpu": prefs.gpuHigh = value == "1"
        case "stretch": prefs.audioStretch = value == "1"
        case "filter": prefs.presentFilter = Int(value) ?? prefs.presentFilter
        case "direct": prefs.directPresent = value == "1"
        case "resolution": prefs.resolutionScale = Double(value) ?? prefs.resolutionScale
#if targetEnvironment(simulator)
        case "framegen":
            guard let raw = Int(value), let mode = ShellFrameGenMode(rawValue: raw) else { return }
            frameGenStore(prefs: prefs).write(mode)
            return
        case "upscale":
            guard let raw = Int(value), let mode = ShellUpscaleMode(rawValue: raw),
                  [.off, .quality, .performance].contains(mode) else { return }
            setUpscale(mode, for: prefs)
            return
#endif
        default: return
        }
        applyLiveSettings()
    }
#endif

    static func prefs(for game: NWPlayerGame) -> ShellSwitchPrefs { ShellSwitchPrefs(game: profileName(game.url)) }

    nonisolated(unsafe) static var runningGame: String?
    static func runningPrefs(scope: Bool = false) -> ShellSwitchPrefs {
        let prefs = ShellSwitchPrefs(game: runningGame)
        return scope && !prefs.hasProfile ? ShellSwitchPrefs(game: nil) : prefs
    }
    static var upscaleKey: String { runningPrefs().upscaleKey }

    @MainActor static func frameGenStore(prefs: ShellSwitchPrefs) -> ShellFrameGenStore {
        ShellFrameGenStore(read: { ShellFrameGenMode(rawValue: prefs.frameGen) ?? .off },
                           write: { prefs.frameGen = $0.rawValue; applyFrameGen() },
                           offersSaver: true)
    }
    @MainActor static func frameGenStore() -> ShellFrameGenStore { frameGenStore(prefs: runningPrefs(scope: true)) }
    @MainActor static func applyFrameGen() {
        guard ShellSwitchSession.current != nil else { return }
        _ = nxc_set_frame_gen(Int32(runningPrefs().frameGen))
    }

    static let coreQueue = DispatchQueue(label: "nw.switch.session", qos: .userInitiated)
    @MainActor static var coreSessions = 0
    @MainActor static var coreActive: Bool { coreSessions > 0 }
    @MainActor static var coreAbandoned = false
    @MainActor static var pendingLaunch: NWPlayerGame?
    @MainActor static func launchPending() {
        guard let game = pendingLaunch else { return }
        pendingLaunch = nil
        DispatchQueue.main.async { MainActor.assumeIsolated { ShellSwitchSession.launch(game: game) } }
    }

    @MainActor static func applyLiveSettings() {
        guard ShellSwitchSession.current?.controller?.running == true else { return }
        let prefs = runningPrefs()
        _ = nxc_set_docked(prefs.docked ? 1 : 0)
        _ = nxc_set_async_shaders(prefs.asyncShaders ? 1 : 0)
        _ = nxc_set_gpu_accuracy(prefs.gpuHigh ? 1 : 0)
        _ = nxc_set_audio_stretch(prefs.audioStretch ? 1 : 0)
        _ = nxc_set_present_filter(Int32(prefs.appliedFilter))
        _ = nxc_set_frame_gen(Int32(prefs.frameGen))
        _ = nxc_set_direct_presentation(prefs.directPresent ? 1 : 0)
        applyResolution(prefs)
    }

    @MainActor static func setUpscale(_ mode: ShellUpscaleMode, for prefs: ShellSwitchPrefs) {
        prefs.upscale = mode.rawValue
        if ShellSwitchSession.current?.controller?.running == true {
            let running = runningPrefs()
            _ = nxc_set_present_filter(Int32(running.appliedFilter))
            applyResolution(running)
        }
        ShellUpscaleGovernor.shared.settingsChanged(.nx)
    }

    static var shadersPending: (@convention(c) () -> Int32)? {
        ShellEngineSymbol.find("nxc_get_shaders_pending", in: "NXCore").map { unsafeBitCast($0, to: (@convention(c) () -> Int32).self) }
    }

    nonisolated static func setEngineSwitch(_ name: String, _ value: Int32) {
        guard let symbol = ShellEngineSymbol.find(name, in: "NXCore") else { return }
        _ = unsafeBitCast(symbol, to: (@convention(c) (Int32) -> Int32).self)(value)
    }

    nonisolated static func setSDFolder(_ path: String) {
        guard let symbol = ShellEngineSymbol.find("nxc_set_sd_directory", in: "NXCore") else { return }
        let set = unsafeBitCast(symbol, to: (@convention(c) (UnsafePointer<CChar>?) -> Int32).self)
        _ = path.withCString { set($0) }
    }

    static func programFailure(_ reason: String) -> String {
        if let range = reason.range(of: "system service ") {
            let name = reason[range.upperBound...].prefix { $0 != "," && $0 != " " }
            return String(format: NXL("Questo programma usa un servizio di sistema che l'app non offre (%@): si è fermato."), String(name))
        }
        if let range = reason.range(of: "with error ") {
            return String(format: NXL("Il programma si è fermato con l'errore %@."), String(reason[range.upperBound...]))
        }
        return NXL("Impossibile avviare il gioco Nintendo Switch.")
    }

    static let setScreenFit: (@convention(c) (Float) -> Int32)? = {
        guard let symbol = dlsym(UnsafeMutableRawPointer(bitPattern: -2), "nxc_set_screen_fit") else { return nil }
        return unsafeBitCast(symbol, to: (@convention(c) (Float) -> Int32).self)
    }()

    @MainActor private static func applyResolution(_ prefs: ShellSwitchPrefs) {
        let scale = prefs.drawnScale
        _ = setScreenFit?(prefs.fitShare)
        if nxc_set_resolution_scale(Float(scale)) == Int32(NXC_OK) { runningDrawnScale = scale }
    }

    nonisolated(unsafe) static var runningDrawnScale: Double?
    @MainActor static var resolutionPending: Bool {
        guard ShellSwitchSession.current?.controller?.running == true, let drawn = runningDrawnScale else { return false }
        return abs(runningPrefs().drawnScale - drawn) > 0.001
    }
    @MainActor static func restartRunningGame() { ShellSwitchSession.current?.restart() }

    static var guestLanguage: Int32 {
        let code = Locale.preferredLanguages.first?.lowercased() ?? "en"
        if code.hasPrefix("ja") { return 0 }
        if code.hasPrefix("fr") { return 2 }
        if code.hasPrefix("de") { return 3 }
        if code.hasPrefix("it") { return 4 }
        if code.hasPrefix("es") { return 5 }
        if code.hasPrefix("zh") { return 6 }
        if code.hasPrefix("ko") { return 7 }
        if code.hasPrefix("pt") { return 9 }
        return 1
    }

    struct Progress { var stage: Int32 = -1; var done: UInt32 = 0; var total: UInt32 = 0 }
    nonisolated(unsafe) static var progress = Progress()
    static let progressLock = NSLock()
    static let textRequest: nxc_text_fn = { _, request in
        let asked = request.map { ShellSwitchTextField.Request($0.pointee) }
        DispatchQueue.main.async {
            MainActor.assumeIsolated {
                if let asked { ShellSwitchTextField.show(asked) } else { ShellSwitchTextField.close() }
            }
        }
    }
    static func forgetProgress() { progressLock.lock(); progress = Progress(); progressLock.unlock() }
    static let reportProgress: nxc_progress_fn = { context, stage, done, total in
        if stage == Int32(NXC_STAGE_SHADERS_PREPARE), let context {
            Unmanaged<DriverReport>.fromOpaque(context).takeUnretainedValue().confirmed()
        }
        ShellSwitchHost.progressLock.lock()
        ShellSwitchHost.progress = Progress(stage: stage, done: done, total: total)
        ShellSwitchHost.progressLock.unlock()
    }
    @MainActor static func filesCaption(_ session: any ShellEmulatorSession) -> String? {
        guard session is ShellSwitchSession else { return nil }
        let progress = readProgress()
        guard progress.stage == Int32(NXC_STAGE_FILES) else { return nil }
        let percent = progress.total > 0 ? Int(UInt64(min(progress.done, progress.total)) * 100 / UInt64(progress.total)) : 0
        return String(format: NXL("Preparazione dei file del gioco… %lld%%"), Int64(percent))
    }

    static func readProgress() -> Progress {
        progressLock.lock(); defer { progressLock.unlock() }
        return progress
    }

    struct Title { var name: String; var programID: UInt64; var version: String; var icon: Data? }
    static func plainReason(_ reason: String, url: URL?) -> String {
        let text = reason.lowercased()
        if text.isEmpty { return "" }
        if text.hasPrefix("not a format version"), let url, newerContainer(url) {
            return NXL("Il file è stato creato in un formato più recente di quello che questa versione dell'app sa aprire. Aggiorna l'app.")
        }
        if text.contains("file size does not match") || text.contains("too short") || text.contains("hash mismatch")
            || text.hasPrefix("cannot read") {
            return NXL("Il file è incompleto o danneggiato: copialo di nuovo sul dispositivo.")
        }
        if text == "cannot open the file" { return NXL("L'app non riesce ad aprire il file.") }
        return ShellEngineMessage.plain(reason) ?? ""
    }

    private static func newerContainer(_ url: URL) -> Bool {
        guard let handle = try? FileHandle(forReadingFrom: url) else { return false }
        defer { try? handle.close() }
        guard let head = try? handle.read(upToCount: 4), head.count == 4 else { return false }
        return head.prefix(3) == Data("NUP".utf8) && head[head.startIndex + 3] > 1
    }

    nonisolated static func probe(_ url: URL) -> (title: Title?, error: String?) {
        var info = nxc_title()
        var icon = [UInt8](repeating: 0, count: 512 * 1024)
        let result = nxc_probe(url.path, &info, &icon, UInt32(icon.count))
        if result != Int32(NXC_OK) {
            let reason = withUnsafeBytes(of: info.error) { String(decoding: $0.prefix(while: { $0 != 0 }), as: UTF8.self) }
            return (nil, reason)
        }
        let name = withUnsafeBytes(of: info.title) { String(decoding: $0.prefix(while: { $0 != 0 }), as: UTF8.self) }
        let version = withUnsafeBytes(of: info.display_version) { String(decoding: $0.prefix(while: { $0 != 0 }), as: UTF8.self) }
        let iconData = info.icon_size > 0 ? Data(icon.prefix(Int(info.icon_size))) : nil
        let programID = info.program_id != 0 ? info.program_id : homebrewID(url)
        return (Title(name: name, programID: programID, version: version, icon: iconData), nil)
    }

    static let captureQueue = DispatchQueue(label: "nw.switch.capture", qos: .userInitiated)

    nonisolated static func captureFrame() -> UIImage? {
        var width: UInt32 = 0, height: UInt32 = 0
        guard nxc_capture_frame(nil, 0, &width, &height) == Int32(NXC_OK), width > 0, height > 0 else { return nil }
        let rowBytes = Int(width) * 4
        let byteCount = rowBytes * Int(height)
        var pixels = Data(count: byteCount)
        let result = pixels.withUnsafeMutableBytes { buffer in
            nxc_capture_frame(buffer.bindMemory(to: UInt8.self).baseAddress, UInt32(byteCount), &width, &height)
        }
        guard result == Int32(NXC_OK), let provider = CGDataProvider(data: pixels as CFData),
              let space = CGColorSpace(name: CGColorSpace.sRGB) else { return nil }
        let info = CGBitmapInfo(rawValue: CGBitmapInfo.byteOrder32Little.rawValue | CGImageAlphaInfo.noneSkipFirst.rawValue)
        guard let image = CGImage(width: Int(width), height: Int(height), bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: rowBytes,
                                  space: space, bitmapInfo: info, provider: provider, decode: nil, shouldInterpolate: true,
                                  intent: .defaultIntent) else { return nil }
        return UIImage(cgImage: image)
    }
}

extension ShellSwitchHost {
    private static func artworkBase(_ url: URL) -> URL? {
        guard let values = try? url.resourceValues(forKeys: [.fileSizeKey, .contentModificationDateKey]),
              let size = values.fileSize, let date = values.contentModificationDate else { return nil }
        let key = "\(profileName(url))-\(size)-\(Int(date.timeIntervalSince1970))"
        let safe = key.map { $0.isLetter || $0.isNumber || $0 == "-" ? $0 : "_" }
        return cacheRoot.appendingPathComponent("art", isDirectory: true).appendingPathComponent(String(safe))
    }

    static func cachedArtwork(_ url: URL) -> ShellGameArtwork? {
        guard let base = artworkBase(url),
              let data = try? Data(contentsOf: base.appendingPathExtension("json")),
              let json = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return nil }
        let icon = base.appendingPathExtension("icon")
        return ShellGameArtwork(icon: FileManager.default.fileExists(atPath: icon.path) ? icon : nil, background: nil,
                                title: json["title"] as? String)
    }

    static func artwork(_ url: URL) async -> ShellGameArtwork? {
        if let artwork = cachedArtwork(url) { return artwork }
        guard let base = artworkBase(url) else { return nil }
        return await Task.detached(priority: .utility) { () -> ShellGameArtwork? in
            guard let title = probe(url).title else { return nil }
            try? FileManager.default.createDirectory(at: base.deletingLastPathComponent(), withIntermediateDirectories: true)
            var result = ShellGameArtwork(icon: nil, background: nil, title: title.name.isEmpty ? nil : title.name)
            if let icon = title.icon, (try? icon.write(to: base.appendingPathExtension("icon"))) != nil {
                result.icon = base.appendingPathExtension("icon")
            }
            let json: [String: Any] = result.title.map { ["title": $0] } ?? [:]
            if let data = try? JSONSerialization.data(withJSONObject: json) { try? data.write(to: base.appendingPathExtension("json")) }
            return result
        }.value
    }
}

enum ShellSwitchButtons {
    static func mask(_ raw: Set<Int>) -> UInt32 {
        let table: [(ARMSX2PadButton, UInt32)] = [
            (.circle, UInt32(NXC_BTN_A)), (.cross, UInt32(NXC_BTN_B)),
            (.triangle, UInt32(NXC_BTN_X)), (.square, UInt32(NXC_BTN_Y)),
            (.L1, UInt32(NXC_BTN_L)), (.R1, UInt32(NXC_BTN_R)),
            (.L2, UInt32(NXC_BTN_ZL)), (.R2, UInt32(NXC_BTN_ZR)),
            (.L3, UInt32(NXC_BTN_LSTICK)), (.R3, UInt32(NXC_BTN_RSTICK)),
            (.start, UInt32(NXC_BTN_PLUS)), (.select, UInt32(NXC_BTN_MINUS)),
            (.up, UInt32(NXC_BTN_UP)), (.down, UInt32(NXC_BTN_DOWN)),
            (.left, UInt32(NXC_BTN_LEFT)), (.right, UInt32(NXC_BTN_RIGHT)),
        ]
        var bits: UInt32 = 0
        for (key, bit) in table where raw.contains(key.rawValue) { bits |= bit }
        return bits
    }
}

@MainActor
final class ShellSwitchGameController: ShellGameScreenController {
    static let aspect: CGFloat = 16 / 9

    let game: NWPlayerGame
    let gameTitle: String
    fileprivate private(set) var session: ShellSwitchSession!
    private let stage = UIView()
    private let gameView = ShellMetalLayerView()
    private let renderLayer = CAMetalLayer()
    private let cover = ShellPictureCover()
    private var heldPicture: UIImageView?
    private let pad = ShellPadView()
    private var chrome: ShellSessionChromeController?
    private var observers: [NSObjectProtocol] = []
    private var physical = false
    private var started = false
    fileprivate var running = false
    private var closing = false
    private var coreStopped = true
    private var padBits: UInt32 = 0
    private var systemKeys: Set<Int> = []
    private var padLeft = CGPoint.zero, padRight = CGPoint.zero
    private var link: CADisplayLink?
    private weak var externalContainer: ShellExternalContainer?
    private var thermalCap: ShellDisplayRateCap?
    private var lastPictureSize = CGSize.zero
    private var stopRequest = ShellSwitchStopRequest()

    init(game: NWPlayerGame, title: String) {
        self.game = game
        gameTitle = title
        super.init(nibName: nil, bundle: nil)
        modalPresentationStyle = .fullScreen
        session = ShellSwitchSession(controller: self, title: title)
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
        renderLayer.contentsScale = UIScreen.main.scale
        renderLayer.framebufferOnly = true
        renderLayer.backgroundColor = UIColor.black.cgColor
        gameView.layer.addSublayer(renderLayer)
        attachGameView()
        pad.console = .nx
        pad.input = { [weak self] raw, left, right in
            guard let self else { return }
            self.padBits = ShellSwitchButtons.mask(raw); self.padLeft = left; self.padRight = right
            self.pushInput()
            let system = raw.intersection([ShellSwitchKey.home, ShellSwitchKey.capture]), pressed = system.subtracting(self.systemKeys)
            self.systemKeys = system
            if pressed.contains(ShellSwitchKey.capture) { self.saveStill() }
            if pressed.contains(ShellSwitchKey.home) { DispatchQueue.main.async { [weak self] in self?.openPauseMenu() } }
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
        let scale = Float(renderLayer.contentsScale)
        let path = game.url.path
        try? FileManager.default.createDirectory(at: ShellSwitchHost.userRoot, withIntermediateDirectories: true)
        try? FileManager.default.createDirectory(at: ShellSwitchHost.cacheRoot, withIntermediateDirectories: true)
        let user = ShellSwitchHost.userRoot.path, cache = ShellSwitchHost.cacheRoot.path
        try? FileManager.default.createDirectory(at: ShellSwitchHost.sdFolder, withIntermediateDirectories: true)
        let sd = ShellSwitchHost.sdFolder.path
        let choice = ShellBackendStatus.shared.switchChoice
        ShellSwitchHost.runningGame = ShellSwitchHost.profileName(game.url)
        let prefs = ShellSwitchHost.prefs(for: game)
        let resolution = Float(prefs.drawnScale)
        let frameGen = Int32(prefs.frameGen)
        let presentFilter = Int32(prefs.appliedFilter)
        let screenFit = prefs.fitShare
        ShellSwitchHost.runningDrawnScale = Double(resolution)
        let docked: Int32 = prefs.docked ? 1 : 0
        let asyncShaders: Int32 = prefs.asyncShaders ? 1 : 0
        let gpuAccuracy: Int32 = prefs.gpuHigh ? 1 : 0
        let audioStretch: Int32 = prefs.audioStretch ? 1 : 0
        let restInWaits: Int32 = prefs.restInWaits ? 1 : 0
        let directPresent: Int32 = prefs.directPresent ? 1 : 0
        let copyLoops: Int32 = prefs.copyLoops ? 1 : 0
        let blockSamples: Int32 = prefs.blockSamples ? 1 : 0
        let shortSleeps: Int32 = prefs.shortSleeps ? 1 : 0
        let fusedPairs: Int32 = prefs.fusedPairs ? 1 : 0
        let pacedWaits: Int32 = prefs.pacedWaits ? 1 : 0
        let floatLoops: Int32 = prefs.floatLoops ? 1 : 0
        let versionedUploads: Int32 = prefs.versionedUploads ? 1 : 0
        let language = prefs.consoleLanguage
        ShellSwitchHost.progressLock.lock(); ShellSwitchHost.progress = .init(); ShellSwitchHost.progressLock.unlock()
        cover.watch(ready: { [weak self] in
            guard let self, self.running else { return false }
            return ShellSwitchHost.readProgress().stage == Int32(NXC_STAGE_RUNNING)
        }, holding: { [weak self] in
            guard let self else { return true }
            return self.session.pauseMenuVisible || self.session.editingPad || self.session.graphicsPreparation() != nil
        })
        coreStopped = false
        running = true
        let stop = ShellSwitchStopRequest()
        stopRequest = stop
        ShellSwitchHost.coreSessions += 1
        ShellSwitchHost.coreQueue.async { [self] in
            let drivers = ShellSwitchHost.Driver.available(useMetal: choice.useMetal, lookup: ShellSwitchHost.Driver.binary)
            var result = Int32(NXC_E_GPU)
            var created = false
            for (index, driver) in drivers.enumerated() {
                if stop.isSet {
                    result = Int32(NXC_E_STOPPED)
                    break
                }
                ShellSwitchHost.progressLock.lock()
                ShellSwitchHost.progress = .init()
                ShellSwitchHost.progressLock.unlock()
                ShellSwitchHost.setSDFolder(sd)
                result = user.withCString { userPtr in
                    cache.withCString { cachePtr in
                        driver.path.withCString { driverPtr in
                            var options = nxc_options(user_dir: userPtr, cache_dir: cachePtr, vulkan_path: driverPtr,
                                                      resolution_scale: resolution, docked: docked, async_shaders: asyncShaders,
                                                      language: language, gpu_accuracy: gpuAccuracy, audio_stretch: audioStretch)
                            return nxc_create(&options)
                        }
                    }
                }
                created = result == Int32(NXC_OK)
                if created, stop.isSet {
                    result = Int32(NXC_E_STOPPED)
                } else if created {
                    _ = nxc_set_frame_gen(frameGen)
                    _ = ShellSwitchHost.setScreenFit?(screenFit)
                    _ = nxc_set_present_filter(presentFilter)
                    _ = nxc_set_rest_in_waits(restInWaits)
                    _ = nxc_set_direct_presentation(directPresent)
                    _ = nxc_set_native_copy_loops(copyLoops)
                    _ = nxc_set_block_samples(blockSamples)
                    ShellSwitchHost.setEngineSwitch("nxc_set_short_sleeps", shortSleeps)
                    ShellSwitchHost.setEngineSwitch("nxc_set_fused_pairs", fusedPairs)
                    ShellSwitchHost.setEngineSwitch("nxc_set_paced_waits", pacedWaits)
                    ShellSwitchHost.setEngineSwitch("nxc_set_native_float_loops", floatLoops)
                    ShellSwitchHost.setEngineSwitch("nxc_set_versioned_uploads", versionedUploads)
#if !NW_DECRYPTED_ONLY
                    _ = nxc_set_driver_report(1)
#endif
                    _ = nxc_set_split_depth_passes(1)
                    nxc_set_surface(layer, UInt32(size.width), UInt32(size.height), scale)
                    nxc_set_text_input(ShellSwitchHost.textRequest, nil)
                    let report = ShellSwitchHost.DriverReport(started: choice.started, metal: driver.metal)
                    result = withExtendedLifetime(report) {
                        nxc_run(path, ShellSwitchHost.reportProgress, Unmanaged.passUnretained(report).toOpaque())
                    }
                    nxc_set_text_input(nil, nil)
                }
                guard index + 1 < drivers.count, driver.canRetry(result, stopped: stop.isSet) else { break }
                if created {
                    nxc_destroy()
                    created = false
                }
            }
            let reason = drivers.isEmpty ? NXL("Driver grafico non disponibile.") : String(cString: nxc_last_error())
            DispatchQueue.main.async { [result] in
                MainActor.assumeIsolated { self.coreDidStop(result: result, reason: reason) }
            }
            if created { nxc_destroy() }
            DispatchQueue.main.async {
                MainActor.assumeIsolated {
                    ShellSwitchHost.coreSessions -= 1
                    if !ShellSwitchHost.coreActive {
                        ShellSwitchHost.coreAbandoned = false
                        ShellSwitchHost.launchPending()
                    }
                }
            }
        }
        ShellLibraryMemory.played(game.id)
    }

    private func coreDidStop(result: Int32, reason: String) {
        guard !coreStopped else { return }
        running = false
        coreStopped = true
        stopGeneration += 1
        stoppingBadge?.removeFromSuperview(); stoppingBadge = nil
        if closing { finishClose(); return }
        if result != Int32(NXC_OK), result != Int32(NXC_E_STOPPED) {
            ShellState.shared.message = Self.message(for: result, reason: reason)
        }
        close()
    }

    private func stopWatchdog() {
        DispatchQueue.main.asyncAfter(deadline: .now() + 3) { [weak self] in
            MainActor.assumeIsolated {
                guard let self, self.closing, !self.coreStopped else { return }
                ShellSwitchHost.coreAbandoned = true
                self.coreDidStop(result: Int32(NXC_E_STOPPED), reason: "")
            }
        }
    }

    private static func message(for result: Int32, reason: String) -> String {
        switch result {
        case Int32(NXC_E_CONTAINER):
            return [NXL("Il file non è un gioco Nintendo Switch leggibile."), ShellSwitchHost.plainReason(reason, url: nil)]
                .filter { !$0.isEmpty }.joined(separator: " ")
        case Int32(NXC_E_NO_CPU): return NXL("L’interprete della CPU non è disponibile per questo gioco.")
        case Int32(NXC_E_GPU): return NXL("La grafica del gioco non si è avviata.")
        case Int32(NXC_E_GPU_LOST): return NXL("La grafica si è interrotta e il gioco è stato chiuso. Puoi riaprirlo dal tuo ultimo salvataggio.")
        case Int32(NXC_E_SPACE): return NXL("Non c'è abbastanza spazio libero per preparare i file del gioco. Libera spazio sul telefono e riprova.")
        case Int32(NXC_E_PROGRAM): return ShellSwitchHost.programFailure(reason)
        default: return NXL("Impossibile avviare il gioco Nintendo Switch.")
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
            MainActor.assumeIsolated {
                guard let session = self?.session, !session.editingPad else { return }
                session.pauseMenuVisible = true
                ShellSwitchStates.saveAutomatically(programID: session.programID)
            }
        })
        ShellSessionCenter.shared.begin(session)
        observers.append(NotificationCenter.default.addObserver(forName: UIApplication.didReceiveMemoryWarningNotification, object: nil, queue: .main) { _ in
            nxc_trim_memory()
        })
        nxc_set_thermal_state(Int32(ProcessInfo.processInfo.thermalState.rawValue))
        observers.append(NotificationCenter.default.addObserver(forName: ProcessInfo.thermalStateDidChangeNotification, object: nil, queue: .main) { _ in
            nxc_set_thermal_state(Int32(ProcessInfo.processInfo.thermalState.rawValue))
        })
        observers.append(NotificationCenter.default.addObserver(forName: AVAudioSession.interruptionNotification, object: nil, queue: .main) { [weak self] note in
            let raw = note.userInfo?[AVAudioSessionInterruptionTypeKey] as? UInt
            MainActor.assumeIsolated {
                guard let self, self.running, raw == AVAudioSession.InterruptionType.ended.rawValue else { return }
                if !self.session.pauseMenuVisible { nxc_pause(1); nxc_pause(0) }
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

    private func surfaceChanged() {
        let size = gameView.bounds.size
        guard size != lastPictureSize, size.width > 0, size.height > 0 else { return }
        lastPictureSize = size
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        renderLayer.frame = gameView.bounds
        CATransaction.commit()
        let scale = renderLayer.contentsScale
        let drawable = CGSize(width: size.width * scale, height: size.height * scale)
        renderLayer.drawableSize = drawable
        guard running else { return }
        let layer = Unmanaged.passUnretained(renderLayer).toOpaque()
        nxc_set_surface(layer, UInt32(drawable.width), UInt32(drawable.height), Float(scale))
    }

    override func viewWillTransition(to size: CGSize, with coordinator: any UIViewControllerTransitionCoordinator) {
        releaseTouch()
        super.viewWillTransition(to: size, with: coordinator)
    }

#if NW_TOOLS_DEV_IMPORT && targetEnvironment(simulator)
    private var syntheticMask: UInt32 = 0
    private var syntheticStick: (Bool, CGPoint)?
    private var maskID: UInt64 = 0
    private var stickID: UInt64 = 0

    fileprivate func testInput(mask: UInt32 = 0, stick: (Bool, CGPoint)? = nil, seconds: Double) {
        guard running, !closing else { return }
        if let stick {
            stickID &+= 1
            syntheticStick = stick
        } else {
            maskID &+= 1
            syntheticMask = mask
        }
        let ticket = stick == nil ? maskID : stickID
        pushInput()
        DispatchQueue.main.asyncAfter(deadline: .now() + seconds) { [weak self] in
            guard let self, self.running, !self.closing else { return }
            if stick == nil {
                guard self.maskID == ticket else { return }
                self.syntheticMask = 0
            } else {
                guard self.stickID == ticket else { return }
                self.syntheticStick = nil
            }
            self.pushInput()
        }
    }
#endif

    private lazy var turbo = ShellTurboLine { [weak self] in self?.pollControllers() }

    private func pushInput() {
        var bits = padBits
        var left = CGPoint(x: padLeft.x, y: -padLeft.y), right = CGPoint(x: padRight.x, y: -padRight.y)
        if physical, let gamepad = GCController.current?.extendedGamepad ?? GCController.controllers().first(where: ShellPhysicalPads.isReal)?.extendedGamepad {
            let letters = ShellSwitchHost.prefs(for: game).padMapping == "letters"
            var keys: UInt32 = 0
            func on(_ button: GCControllerButtonInput?) -> Bool { button?.isPressed ?? false }
            if on(gamepad.buttonA) { keys |= letters ? UInt32(NXC_BTN_A) : UInt32(NXC_BTN_B) }
            if on(gamepad.buttonB) { keys |= letters ? UInt32(NXC_BTN_B) : UInt32(NXC_BTN_A) }
            if on(gamepad.buttonX) { keys |= letters ? UInt32(NXC_BTN_X) : UInt32(NXC_BTN_Y) }
            if on(gamepad.buttonY) { keys |= letters ? UInt32(NXC_BTN_Y) : UInt32(NXC_BTN_X) }
            if on(gamepad.leftShoulder) { keys |= UInt32(NXC_BTN_L) }
            if on(gamepad.rightShoulder) { keys |= UInt32(NXC_BTN_R) }
            if gamepad.leftTrigger.value > 0.5 { keys |= UInt32(NXC_BTN_ZL) }
            if gamepad.rightTrigger.value > 0.5 { keys |= UInt32(NXC_BTN_ZR) }
            if on(gamepad.leftThumbstickButton) { keys |= UInt32(NXC_BTN_LSTICK) }
            if on(gamepad.rightThumbstickButton) { keys |= UInt32(NXC_BTN_RSTICK) }
            if on(gamepad.buttonMenu) { keys |= UInt32(NXC_BTN_PLUS) }
            if on(gamepad.buttonOptions) { keys |= UInt32(NXC_BTN_MINUS) }
            if gamepad.dpad.up.isPressed { keys |= UInt32(NXC_BTN_UP) }
            if gamepad.dpad.down.isPressed { keys |= UInt32(NXC_BTN_DOWN) }
            if gamepad.dpad.left.isPressed { keys |= UInt32(NXC_BTN_LEFT) }
            if gamepad.dpad.right.isPressed { keys |= UInt32(NXC_BTN_RIGHT) }
            bits |= turbo.filter(keys, keys: ShellSwitchButtons.mask(ShellConsole.nx.turboKeys))
            let ls = gamepad.leftThumbstick, rs = gamepad.rightThumbstick
            if abs(ls.xAxis.value) + abs(ls.yAxis.value) > 0.05 { left = CGPoint(x: CGFloat(ls.xAxis.value), y: CGFloat(ls.yAxis.value)) }
            if abs(rs.xAxis.value) + abs(rs.yAxis.value) > 0.05 { right = CGPoint(x: CGFloat(rs.xAxis.value), y: CGFloat(rs.yAxis.value)) }
        }
#if NW_TOOLS_DEV_IMPORT && targetEnvironment(simulator)
        bits |= syntheticMask
        if let (isLeft, value) = syntheticStick {
            if isLeft { left = value } else { right = value }
        }
#endif
        nxc_set_buttons(bits)
        nxc_set_sticks(Float(left.x), Float(left.y), Float(right.x), Float(right.y))
    }

    @objc private func pollControllers() { if running, !closing { pushInput() } }

    private func releaseTouch() {
        padBits = 0; padLeft = .zero; padRight = .zero
        pad.releaseAll()
        nxc_set_buttons(0)
        nxc_set_sticks(0, 0, 0, 0)
    }

    fileprivate func setPaused(_ on: Bool) {
        releaseTouch()
        nxc_pause(on ? 1 : 0)
    }
    fileprivate func setEditing(_ on: Bool) {
        setPaused(on)
        pad.editing = on
        view.setNeedsLayout()
    }
    fileprivate func reloadControls() {
        pad.reload(); connectControllers()
    }

    fileprivate func holdPicture(_ image: UIImage?, rate: Double) {
        heldPicture?.removeFromSuperview()
        let held = UIImageView(image: image)
        held.backgroundColor = .black; held.contentMode = .scaleAspectFit; held.frame = gameView.bounds
        held.autoresizingMask = [.flexibleWidth, .flexibleHeight]; held.isUserInteractionEnabled = false
        gameView.addSubview(held)
        heldPicture = held
        nxc_set_muted(1)
        Task { [weak self, weak held] in
            var running = 0.0, waited = 0.0
            while waited < 20, running < 1.5, let self, self.running, !self.closing, self.heldPicture === held {
                try? await Task.sleep(for: .milliseconds(200))
                if !self.session.pauseMenuVisible { waited += 0.2 }
                guard ShellSwitchHost.readProgress().stage == Int32(NXC_STAGE_RUNNING) else { continue }
                if !self.session.pauseMenuVisible { running += 0.2 }
                var stats = nxc_stats()
                if running >= 0.6, nxc_get_stats(&stats) == Int32(NXC_OK), rate > 0, stats.fps >= rate * 0.85 { break }
            }
            guard let held else { nxc_set_muted(0); return }
            if self?.heldPicture === held { self?.heldPicture = nil; nxc_set_muted(0) }
            UIView.animate(withDuration: ShellPictureCover.fadeDuration, animations: { held.alpha = 0 }) { _ in held.removeFromSuperview() }
        }
    }

    fileprivate func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        guard running, !coreStopped else { done(nil); return }
        ShellSwitchHost.captureQueue.async {
            let image = ShellSwitchHost.captureFrame()
            DispatchQueue.main.async { MainActor.assumeIsolated { done(image) } }
        }
    }

    private func openPauseMenu() {
        guard !closing, !studying, !session.editingPad else { return }
        session.pauseMenuVisible = true
    }

    private func saveStill() {
        snapshot { [weak self] image in
            guard let self, ShellSnapshots.save(image, title: self.session.title) else { return }
            let flash = CALayer()
            flash.frame = self.stage.bounds
            flash.cornerRadius = self.stage.layer.cornerRadius
            flash.borderWidth = 3
            flash.borderColor = UIColor(ShellTheme.gold).cgColor
            flash.opacity = 0
            self.stage.layer.addSublayer(flash)
            let fade = CABasicAnimation(keyPath: "opacity")
            fade.fromValue = 1; fade.toValue = 0; fade.duration = 0.5
            flash.add(fade, forKey: nil)
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.5) { flash.removeFromSuperlayer() }
            UIAccessibility.post(notification: .announcement, argument: L("Istantanea salvata in File › Screenshots."))
        }
    }

    fileprivate func study() {
        guard !studying, !closing, running, presentedViewController == nil else { return }
        studying = true
        releaseTouch()
        snapshot { [weak self] image in
            guard let self else { return }
            guard !self.closing else { self.studying = false; return }
            nxc_pause(1)
            guard let image else {
                self.studying = false
                if !self.session.pauseMenuVisible, !self.session.editingPad { nxc_pause(0) }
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

    fileprivate func restartGame() {
        session.pauseMenuVisible = false
        releaseTouch()
        guard !closing else { return }
        guard running else { boot(); return }
        restartPending = true
        stopRequest.set()
        nxc_stop()
        showStoppingSoon("Riavvio…")
    }
    private var restartPending = false

    func close() {
        if restartPending, coreStopped, !closing {
            restartPending = false
            boot()
            return
        }
        guard !closing else { return }
        closing = true
        studyWatch?.invalidate(); studyWatch = nil; studying = false
        releaseTouch()
        link?.invalidate(); link = nil
        thermalCap?.stop(); thermalCap = nil
        attachExternal(nil)
        for observer in observers { NotificationCenter.default.removeObserver(observer) }
        observers.removeAll()
        ShellSessionCenter.shared.end(session)
        if running {
            stopRequest.set(); nxc_stop(); showStoppingSoon("Chiusura…"); stopWatchdog()
        } else {
            finishClose()
        }
    }

    private var stoppingBadge: UIView?
    private var stopGeneration = 0
    private func showStoppingSoon(_ key: String) {
        let generation = stopGeneration
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.5) { [weak self] in
            MainActor.assumeIsolated {
                guard let self, !self.coreStopped, generation == self.stopGeneration, self.stoppingBadge == nil else { return }
                let spinner = UIActivityIndicatorView(style: .medium)
                spinner.color = .white
                spinner.startAnimating()
                let label = UILabel()
                label.text = NXL(key)
                label.textColor = .white
                label.font = .preferredFont(forTextStyle: .headline)
                let row = UIStackView(arrangedSubviews: [spinner, label])
                row.spacing = 10
                row.alignment = .center
                let badge = UIView()
                badge.backgroundColor = UIColor.black.withAlphaComponent(0.7)
                badge.layer.cornerRadius = 14
                badge.layer.cornerCurve = .continuous
                badge.addSubview(row)
                row.translatesAutoresizingMaskIntoConstraints = false
                badge.translatesAutoresizingMaskIntoConstraints = false
                self.view.addSubview(badge)
                NSLayoutConstraint.activate([
                    row.leadingAnchor.constraint(equalTo: badge.leadingAnchor, constant: 18),
                    row.trailingAnchor.constraint(equalTo: badge.trailingAnchor, constant: -18),
                    row.topAnchor.constraint(equalTo: badge.topAnchor, constant: 12),
                    row.bottomAnchor.constraint(equalTo: badge.bottomAnchor, constant: -12),
                    badge.centerXAnchor.constraint(equalTo: self.stage.centerXAnchor),
                    badge.centerYAnchor.constraint(equalTo: self.stage.centerYAnchor),
                ])
                self.stoppingBadge = badge
            }
        }
    }

    override func viewDidDisappear(_ animated: Bool) {
        super.viewDidDisappear(animated)
        if presentingViewController == nil, !closing { close() }
    }

    private func finishClose() {
        let finish = {
            ShellSwitchSession.current = nil; ShellSwitchHost.runningGame = nil; ShellSwitchHost.runningDrawnScale = nil
            ShellSwitchTextField.close()
            ShellSwitchHost.launchPending()
        }
        if let presenter = presentingViewController { presenter.dismiss(animated: true, completion: finish) } else { finish() }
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
        renderLayer.contentsScale = container.screenScale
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
    fileprivate var finished: Bool { closing && coreStopped && presentingViewController == nil }
}

@MainActor
@Observable
final class ShellSwitchSession: ShellEmulatorSession {
    static var current: ShellSwitchSession?

    static func launch(game: NWPlayerGame) {
        let state = ShellState.shared
        if let previous = current {
            guard previous.controller?.finished ?? true else {
                if let stale = previous.controller, stale.presentingViewController == nil {
                    ShellSwitchHost.pendingLaunch = game
                    stale.close()
                }
                return
            }
            current = nil
        }
        guard !ShellSwitchHost.coreActive else {
            ShellSwitchHost.pendingLaunch = game
            nxc_stop()
            if ShellSwitchHost.coreAbandoned { state.message = NXL("Il gioco precedente si sta ancora chiudendo: questo partirà appena possibile.") }
            return
        }
        guard state.runningGame == nil, !state.stopping else {
            state.afterEndingPS2 { launch(game: game) }
            return
        }
        let probe = ShellSwitchHost.probe(game.url)
        guard let title = probe.title else {
            let reason = probe.error ?? ""
            ShellDiagnostics.noteRefusedFile(console: .nx, reason: reason)
            state.message = [NXL("Il file non è un gioco Nintendo Switch leggibile."), ShellSwitchHost.plainReason(reason, url: game.url)]
                .filter { !$0.isEmpty }.joined(separator: " ")
            return
        }
        guard let host = UIApplication.shared.shellTopController else { return }
        let controller = ShellSwitchGameController(game: game, title: title.name.isEmpty ? game.title : title.name)
        controller.session.programID = title.programID
        current = controller.session
        host.present(controller, animated: true)
    }

    @ObservationIgnored fileprivate weak var controller: ShellSwitchGameController?
    let console: ShellConsole = .nx
    let title: String
    static let supported: ShellSessionCapabilities = [.snapshot, .study, .restart, .arrangePad, .controllerSettings, .consoleSettings, .padToggle]
    let capabilities = ShellSwitchSession.supported.union(ShellSwitchStates.capabilities)
    @ObservationIgnored var programID: UInt64 = 0
    var conventionsScope: String? { programID == 0 ? nil : "nx:" + String(format: "%016llX", programID) }
    init(controller: ShellSwitchGameController, title: String) {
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
    var controllerConnected: Bool { controller?.physicalConnected ?? false }
    var padVisible: Bool {
        get { ShellConsoleOptions(console: console).flag("visible", true) }
        set { ShellConsoleOptions(console: console).setPadVisible(newValue); controller?.view.setNeedsLayout() }
    }
    func manualSlots(_ ready: @escaping @MainActor (ShellManualSlots?) -> Void) {
        ready(ShellSwitchStates.slots(programID: programID, over: controller))
    }
    func quickSave(_ done: @escaping @MainActor (Bool) -> Void) { ShellSwitchStates.save(programID: programID, slot: 0, over: controller, done) }
    func quickLoad(_ done: @escaping @MainActor (Bool) -> Void) { ShellSwitchStates.load(programID: programID, slot: 0, over: controller, done) }
    func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        guard let controller else { done(nil); return }
        controller.snapshot(done)
    }
    func holdPicture(_ image: UIImage?, rate: Double) { controller?.holdPicture(image, rate: rate) }
    func study() { controller?.study() }
    func restart() { controller?.restartGame() }
    func quit() { pauseMenuVisible = false; controller?.close() }
    func skipGraphicsPreparation() { _ = nxc_skip_preparation() }
    func graphicsPreparation() -> (prepared: Int, total: Int)? {
        let progress = ShellSwitchHost.readProgress()
        let preparing = progress.stage >= 0 && progress.stage < Int32(NXC_STAGE_RUNNING)
        guard controller?.running == true, preparing || progress.stage == Int32(NXC_STAGE_FILES) else { return nil }
        return (Int(min(progress.done, progress.total)), Int(progress.total))
    }
    func shaderWork() -> ShellShaderWork? {
        guard controller?.running == true, let pending = ShellSwitchHost.shadersPending?() else { return nil }
        return pending < 0 ? nil : ShellShaderWork(pending: Int(pending))
    }
    var pauseDetail: String? { nil }

    func readFPS() -> ShellFPSReading {
        if pauseMenuVisible || editingPad { return .paused }
        var stats = nxc_stats()
        guard controller?.running == true, nxc_get_stats(&stats) == Int32(NXC_OK), stats.fps.isFinite, stats.fps > 0 else {
            return .unavailable
        }
        return .make(fps: stats.fps, speedPercent: stats.speed.isFinite && stats.speed > 0 ? stats.speed * 100 : nil, figure: .realTime)
    }
    func sheet(_ kind: ShellSessionSheet) -> AnyView? {
        let target = controller
        switch kind {
        case .controls:
            return AnyView(NavigationStack { ShellConsoleControllerSettings(console: console) }.onDisappear { [weak target] in target?.reloadControls() })
        case .settings:
            let game = target?.game
            return AnyView(ShellSettingsView.console {
                ShellSwitchSettingsView(game: game.map { ShellSwitchHost.profileName($0.url) }, gameTitle: target?.gameTitle ?? "", inGame: true)
            }
                .onDisappear { [weak target] in target?.reloadControls() })
        case .states where ShellSwitchStates.offered: return AnyView(ShellManualSlotSheet(session: self, mode: .load))
        default:
            return nil
        }
    }
    func resetPadArrangement(landscape: Bool) {
        ShellPadCustom.reset(landscape: landscape, layout: ShellConsoleOptions(console: console).layout, console: console)
    }
    func attachExternal(_ container: ShellExternalContainer?) { controller?.attachExternal(container) }
    func applyThermal(_ mode: ShellThermal.Mode) { controller?.applyThermal(mode != .normal) }
}

final class ShellSwitchStopRequest: @unchecked Sendable {
    private let lock = NSLock()
    private var value = false
    var isSet: Bool { lock.lock(); defer { lock.unlock() }; return value }
    func set() { lock.lock(); value = true; lock.unlock() }
}

@MainActor
enum ShellSwitchTextField {
    struct Request: Sendable {
        var header, sub, guide, initial, ok: String
        var maxLength, minLength: Int
        var password, cancelAllowed, refused: Bool
        nonisolated init(_ raw: nxc_text_request) {
            func text(_ pointer: UnsafePointer<CChar>?) -> String { pointer.map { String(cString: $0) } ?? "" }
            header = text(raw.header); sub = text(raw.sub); guide = text(raw.guide); initial = text(raw.initial); ok = text(raw.ok)
            maxLength = Int(raw.max_length); minLength = Int(raw.min_length)
            password = raw.password != 0; cancelAllowed = raw.cancel_allowed != 0; refused = raw.refused != 0
        }
    }

    private static weak var shown: UIAlertController?
    private static let answers = DispatchQueue(label: "nw.switch.text", qos: .userInitiated)

    static func show(_ request: Request) {
        close()
        guard var top: UIViewController = ShellSwitchSession.current?.controller else {
            answer(nil); return
        }
        while let next = top.presentedViewController, !next.isBeingDismissed { top = next }
        var lines = [request.sub].filter { !$0.isEmpty }
        if request.maxLength > 0 { lines.append(String(format: NXL("Al massimo %lld caratteri."), Int64(request.maxLength))) }
        let alert = UIAlertController(title: request.header.isEmpty ? NXL("Scrivi il testo") : request.header,
                                      message: lines.isEmpty ? nil : lines.joined(separator: "\n"), preferredStyle: .alert)
        let confirm = UIAlertAction(title: request.ok.isEmpty ? L("OK") : request.ok, style: .default) { [weak alert] _ in
            answer(alert?.textFields?.first?.text ?? "")
        }
        alert.addTextField { field in
            field.placeholder = request.guide.isEmpty ? nil : request.guide
            field.text = request.initial
            field.isSecureTextEntry = request.password
            field.clearButtonMode = .whileEditing
            field.autocorrectionType = .no
            field.accessibilityIdentifier = "nw.switch.text"
            let limit = { [weak field, weak confirm] in
                guard let field else { return }
                if request.maxLength > 0, let value = field.text, value.utf16.count > request.maxLength {
                    var cut = value
                    while cut.utf16.count > request.maxLength { cut.removeLast() }
                    field.text = cut
                }
                confirm?.isEnabled = (field.text ?? "").utf16.count >= request.minLength
            }
            field.addAction(UIAction { _ in limit() }, for: .editingChanged)
            limit()
        }
        alert.addAction(confirm)
        if request.cancelAllowed { alert.addAction(UIAlertAction(title: L("Annulla"), style: .cancel) { _ in answer(nil) }) }
        alert.preferredAction = confirm
        confirm.isEnabled = request.initial.utf16.count >= request.minLength
        shown = alert
        top.present(alert, animated: true)
    }

    static func close() {
        guard let alert = shown else { return }
        shown = nil
        if alert.presentingViewController != nil { alert.dismiss(animated: false) }
    }

    private static func answer(_ text: String?) {
        shown = nil
        answers.async {
            if let text { _ = text.withCString { nxc_submit_text($0) } } else { _ = nxc_submit_text(nil) }
        }
    }

#if NW_TOOLS_DEV_IMPORT
    static func devAnswer(_ text: String) {
        guard let alert = shown else { return }
        alert.textFields?.first?.text = text
        alert.dismiss(animated: false)
        answer(text)
    }
#endif
}
