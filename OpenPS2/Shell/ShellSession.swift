// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import AVFoundation
import SwiftUI
import UIKit

struct ShellSessionCapabilities: OptionSet {
    let rawValue: Int
    static let quickSave = Self(rawValue: 1 << 0)
    static let quickLoad = Self(rawValue: 1 << 1)
    static let saveSlots = Self(rawValue: 1 << 2)
    static let fastForward = Self(rawValue: 1 << 3)
    static let snapshot = Self(rawValue: 1 << 4)
    static let study = Self(rawValue: 1 << 5)
    static let restart = Self(rawValue: 1 << 6)
    static let cheats = Self(rawValue: 1 << 7)
    static let discChange = Self(rawValue: 1 << 8)
    static let arrangePad = Self(rawValue: 1 << 9)
    static let controllerSettings = Self(rawValue: 1 << 10)
    static let consoleSettings = Self(rawValue: 1 << 11)
    static let padToggle = Self(rawValue: 1 << 13)
    static let wiiAttachment = Self(rawValue: 1 << 14)
}

enum ShellSessionSheet: String, Identifiable {
    case states, settings, controls, cheats, disc, wiiAttachment
    var id: String { rawValue }
}

enum ShellSpeedFigure {
    case always
    case whenOff
    case realTime
}

@MainActor enum ShellFrameTarget {
    private static var rates: [(time: CFTimeInterval, fps: Double)] = []
    static func percent(_ fps: Double) -> Double {
        if ShellFastForward.shared.raisesFrameRate { return 100 }
        let now = CACurrentMediaTime()
        rates.removeAll { now - $0.time > 20 }
        rates.append((now, fps))
        let best = rates.reduce(0) { max($0, $1.fps) }
        return fps / (best > 33 ? 60 : 30) * 100
    }
}

struct ShellFPSReading {
    var short: String
    var long: String
    var color: Color
    var fps: Double? = nil
    var speedPercent: Double? = nil
    var speedText = ""

    static let unavailable = ShellFPSReading(short: "", long: "", color: ShellTheme.muted)
    @MainActor static var paused: ShellFPSReading { ShellFPSReading(short: L("Pausa"), long: L("In pausa"), color: ShellTheme.muted) }

    @MainActor static func make(fps: Double, speedPercent: Double?, figure: ShellSpeedFigure = .whenOff) -> ShellFPSReading {
        let shown = max(0, Int(fps.rounded()))
        let speed = figure == .realTime ? ShellFrameTarget.percent(fps) : speedPercent ?? 100
        let color = speed >= 97 ? ShellTheme.mint : speed >= 85 ? ShellTheme.gold : ShellTheme.rose
        let visible = figure == .always || (figure == .whenOff && !(97...103).contains(speed))
        let percent = visible ? speedPercent.map { " · \(Int($0.rounded()))%" } ?? "" : ""
        return ShellFPSReading(short: "\(shown) FPS", long: "\(shown) FPS\(percent)", color: color, fps: fps, speedPercent: speedPercent,
                               speedText: percent)
    }
}

@MainActor
protocol ShellEmulatorSession: AnyObject {
    var console: ShellConsole { get }
    var title: String { get }
    func manualSlots(_ ready: @escaping @MainActor (ShellManualSlots?) -> Void)
    var capabilities: ShellSessionCapabilities { get }
    var pauseMenuVisible: Bool { get set }
    var editingPad: Bool { get set }
    var controllerConnected: Bool { get }
    var padVisible: Bool { get set }
    func setFastForward(multiplier: Int, silent: Bool)
    var fastForwardGame: String? { get }
    func quickSave(_ done: @escaping @MainActor (Bool) -> Void)
    func quickLoad(_ done: @escaping @MainActor (Bool) -> Void)
    func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void)
    func study()
    func restart()
    func quit()
    func readFPS() -> ShellFPSReading
    func sheet(_ kind: ShellSessionSheet) -> AnyView?
    func resetPadArrangement(landscape: Bool)
    func attachExternal(_ container: ShellExternalContainer?)
    func applyThermal(_ mode: ShellThermal.Mode)
    var streamPicture: (view: UIView, rect: CGRect)? { get }
    func screenArea(lower: Bool) -> (view: UIView, rect: CGRect)?
    var conventionsScope: String? { get }
    func graphicsPreparation() -> (prepared: Int, total: Int)?
    func skipGraphicsPreparation()
    func shaderWork() -> ShellShaderWork?
    var motors: ShellGameRumble.Motors? { get }
    var pauseDetail: String? { get }
#if NW_TOOLS_DEV_IMPORT
    var devFrameCounter: UInt64? { get }
#endif
}

extension ShellEmulatorSession {
    func manualSlots(_ ready: @escaping @MainActor (ShellManualSlots?) -> Void) { ready(nil) }
    var padVisible: Bool {
        get { ShellConsoleOptions(console: console).flag("visible", true) }
        set { ShellConsoleOptions(console: console).setPadVisible(newValue) }
    }
    var supportsExternalDisplay: Bool { true }
    var streamPicture: (view: UIView, rect: CGRect)? { nil }
    func screenArea(lower: Bool) -> (view: UIView, rect: CGRect)? { nil }
    var conventionsScope: String? { nil }
    func graphicsPreparation() -> (prepared: Int, total: Int)? { nil }
    func skipGraphicsPreparation() {}
    func shaderWork() -> ShellShaderWork? { nil }
    var pauseDetail: String? { nil }
    var motors: ShellGameRumble.Motors? { nil }
    func setFastForward(multiplier: Int, silent: Bool) {}
    var fastForwardGame: String? { nil }
#if NW_TOOLS_DEV_IMPORT
    var devFrameCounter: UInt64? { nil }
#endif
}

@MainActor func ShellGraphicsPreparation(_ values: [String: NSNumber]?) -> (prepared: Int, total: Int)? {
    guard let values, values["preparing"]?.boolValue == true else { return nil }
    let total = values["prepareTotal"]?.intValue ?? 0
    return (min(values["prepared"]?.intValue ?? 0, total), total)
}

@MainActor
@Observable
final class ShellSessionCenter {
    static let shared = ShellSessionCenter()
    var requestedSlotMode: ShellSlotMode?
    private(set) var hosted: (any ShellEmulatorSession)?

    var current: (any ShellEmulatorSession)? {
        if let hosted { return hosted }
        let state = ShellState.shared
        return state.runningGame != nil && state.screen == .playing ? ShellPS2Session.shared : nil
    }

    static let sessionChanged = Notification.Name("WayfinderShellSessionChanged")
    static func source(_ console: ShellConsole) -> String {
        switch console {
        case .ps2: "ps2"
        case .psp: "psp"
        case .n3ds: "3ds"
        case .vita: "vita"
        case .gc: "gc"
        case .wii: "wii"
        default: "retro"
        }
    }

    func begin(_ session: any ShellEmulatorSession) {
        ShellBackendStatus.shared.begin(session.console)
        hosted = session
        NWFrameGenMeter.reset()
        NotificationCenter.default.post(name: Self.sessionChanged, object: nil, userInfo: ["source": Self.source(session.console), "active": true])
        ShellAmbient.shared.set(Self.source(session.console), active: true)
        ShellThermal.shared.sessionStarted(session)
        ShellGameRumble.shared.begin(session)
        for delay in [0.0, 5, 20, 60, 180] {
            DispatchQueue.main.asyncAfter(deadline: .now() + delay) { NWExitGuardRearm() }
        }
#if NW_TOOLS_DEV_IMPORT
        ShellExternalSimulation.scheduleIfRequested()
        ShellAirPlayLoopback.shared.scheduleIfRequested()
        let arguments = ProcessInfo.processInfo.arguments
        if let index = arguments.firstIndex(of: "--nw-session-selftest"), index + 1 < arguments.count, let delay = Double(arguments[index + 1]) {
            DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [weak session] in
                guard let session else { return }
                var result: [String: Any] = ["console": session.console.rawValue, "capabilities": session.capabilities.rawValue, "fpsBefore": session.readFPS().long]
                session.pauseMenuVisible = true
                func write() {
                    guard let folder = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first,
                          let data = try? ShellJSON.data(result, options: [.prettyPrinted, .sortedKeys]) else { return }
                    try? data.write(to: folder.appendingPathComponent("ShellSessionSelfTest.json"))
                }
                DispatchQueue.main.asyncAfter(deadline: .now() + 1) {
                    result["fpsPaused"] = session.readFPS().long
                    session.quickSave { saved in
                        result["quickSave"] = saved
                        session.quickLoad { loaded in
                            result["quickLoad"] = loaded
                            session.snapshot { image in
                                result["snapshot"] = image.map { "\(Int($0.size.width))x\(Int($0.size.height))" } ?? "nil"
                                result["snapshotSaved"] = ShellSnapshots.save(image, title: "selftest-" + session.console.rawValue)
                                session.pauseMenuVisible = false
                                DispatchQueue.main.asyncAfter(deadline: .now() + 3) { result["fpsAfter"] = session.readFPS().long; write() }
                            }
                        }
                    }
                }
            }
        }
        for flag in ["--nw-session-pause", "--nw-session-arrange", "--nw-session-quit"] {
            guard let index = arguments.firstIndex(of: flag), index + 1 < arguments.count, let delay = Double(arguments[index + 1]) else { continue }
            DispatchQueue.main.asyncAfter(deadline: .now() + delay) { [weak session] in
                guard let session else { return }
                switch flag {
                case "--nw-session-arrange": session.editingPad = true
                case "--nw-session-quit": session.pauseMenuVisible = true; DispatchQueue.main.asyncAfter(deadline: .now() + 1) { session.quit() }
                default: session.pauseMenuVisible = true
                }
            }
        }
#endif
    }

    func end(_ session: any ShellEmulatorSession) {
        guard let hosted, hosted === session else { return }
        ShellFastForward.shared.end(session)
        ShellGameRumble.shared.end()
        session.attachExternal(nil)
        self.hosted = nil
        ShellAirPlayStream.shared.evaluate()
        NotificationCenter.default.post(name: Self.sessionChanged, object: nil, userInfo: ["source": Self.source(session.console), "active": false])
        ShellAmbient.shared.set(Self.source(session.console), active: false)
        NWExitGuardRearm()
    }
}

@MainActor
@Observable
final class ShellPS2Session: ShellEmulatorSession {
    static let shared = ShellPS2Session()
    private var state: ShellState { ShellState.shared }
    private var thermalCap: ShellDisplayRateCap?
    private var thermalTimer: Timer?
    private var thermalActive = false

    let console = ShellConsole.ps2
    var title: String { state.runningTitle }
    var capabilities: ShellSessionCapabilities {
        [.quickSave, .quickLoad, .saveSlots, .fastForward, .snapshot, .study, .restart, .cheats, .discChange,
         .arrangePad, .controllerSettings, .consoleSettings, .padToggle]
    }
    var pauseMenuVisible: Bool {
        get { state.pauseMenuVisible }
        set { state.pauseMenuVisible = newValue }
    }
    var editingPad: Bool {
        get { state.editingPad }
        set {
            state.editingPad = newValue
            if newValue { state.pauseMenuVisible = false }
            state.setPaused(newValue)
        }
    }
    var controllerConnected: Bool { state.controllerConnected }
    var padVisible: Bool {
        get { UserDefaults.standard.object(forKey: "nw.pad.visible") as? Bool ?? true }
        set { ShellConsoleOptions(console: .ps2).setPadVisible(newValue) }
    }

#if NW_TOOLS_DEV_IMPORT
    var devFrameCounter: UInt64? { ARMSX2Bridge.gameFramesPresented() }
#endif
    func setFastForward(multiplier: Int, silent: Bool) {
        let percent = Int32(max(1, multiplier) * 100)
        if multiplier > 1, !silent { ARMSX2Bridge.setRuntimeFastForward(enabled: true, speedPercent: percent) }
        else { ARMSX2Bridge.setHeldFastForward(multiplier > 1, speedPercent: percent) }
    }
    var fastForwardGame: String? { state.runningGame.map(Self.fastForwardKey) }
    static func fastForwardKey(_ iso: String) -> String { "ps2:" + iso }
    func manualSlots(_ ready: @escaping @MainActor (ShellManualSlots?) -> Void) {
        guard let first = ARMSX2Bridge.saveState(inSlot: 0),
              let files = ShellStateFiles(first: first.filePath, ending: "00.p2s", digits: 2) else { ready(nil); return }
        do { try ShellManualSlots.preserveLegacyPS2Resume(files) }
        catch { ready(nil); return }
        let now = ShellPS2States.now()
        ready(ShellManualSlots(files: files, save: { slot, done in
            ARMSX2Bridge.saveState(toSlot: slot) { ok, _ in
                Task { @MainActor in
                    if ok { ShellPS2States.noteAccepted(files.url(slot)) }
                    done(ok)
                }
            }
        }, load: { slot, done in
            guard let record = ARMSX2Bridge.saveState(inSlot: slot), record.occupied else { done(false); return }
            ShellState.shared.loadState(record) { done($0) }
        }, nativePreview: { ARMSX2Bridge.saveStatePreview(atPath: files.url($0).path) },
           check: { ShellStateCheck.ps2(ShellPS2States.read(files.url($0)), now: now) },
           failure: { _ in ShellPS2States.refusal() }, elsewhere: { ShellPS2States.elsewhere(files) }))
    }
    func quickSave(_ done: @escaping @MainActor (Bool) -> Void) { state.quickSave { done($0) } }
    func quickLoad(_ done: @escaping @MainActor (Bool) -> Void) { state.quickLoad { done($0) } }
    func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        NWPS2Capture { image, _, resume in
            MainActor.assumeIsolated { done(image); resume?() }
        }
    }
    func study() { ShellGameActions.study() }
    func restart() { state.restart() }
    func graphicsPreparation() -> (prepared: Int, total: Int)? { ShellGraphicsPreparation(ARMSX2Bridge.graphicsPreparation()) }
    func skipGraphicsPreparation() { ARMSX2Bridge.skipGraphicsPreparation() }
    func shaderWork() -> ShellShaderWork? {
        guard let stamp = ARMSX2Bridge.graphicsActivity()["lastCompile"]?.uint64Value else { return nil }
        return ShellShaderWork(stamp: stamp)
    }
    var pauseDetail: String? { ARMSX2Bridge.isVMRunning() && !ARMSX2Bridge.isEmujiBIOSActive() ? "BIOS: della console" : nil }
    func quit() { state.stop() }
    func readFPS() -> ShellFPSReading {
        let sample = NWPS2ReadVideoFPS()
        if sample.paused.boolValue { return .paused }
        guard sample.valid.boolValue else { return .unavailable }
        let fps = sample.gameFPSValid.boolValue ? sample.gameFPS : sample.videoFPS
        return .make(fps: fps, speedPercent: sample.speedValid.boolValue ? sample.speedPercent : nil, figure: .always)
    }
    func sheet(_ kind: ShellSessionSheet) -> AnyView? {
        switch kind {
        case .states: AnyView(ShellManualSlotSheet(session: self, mode: .load))
        case .settings: AnyView(ShellSettingsView.console { ShellPS2SettingsHub() })
        case .controls: AnyView(NavigationStack { ShellControlsSettings().shellCloseButton() })
        case .cheats: AnyView(NavigationStack { ShellCheatsView(iso: state.runningGame == "BIOS" ? nil : state.runningGame, title: state.runningTitle) })
        case .disc: AnyView(ShellDiscPicker())
        case .wiiAttachment: nil
        }
    }
    func resetPadArrangement(landscape: Bool) {
        ShellPadCustom.reset(landscape: landscape, layout: ShellPadSettings.layout)
    }
    func attachExternal(_ container: ShellExternalContainer?) {}

    func applyThermal(_ mode: ShellThermal.Mode) {
        thermalTimer?.invalidate(); thermalTimer = nil
        if mode == .normal {
            thermalCap?.stop(); thermalCap = nil
            if thermalActive, ShellState.shared.runningGame != nil { ARMSX2Bridge.setSessionUpscaleCap(0) }
            thermalActive = false
            return
        }
        thermalActive = true
        ARMSX2Bridge.setSessionUpscaleCap(1)
        if thermalCap == nil { thermalCap = ShellDisplayRateCap() }
        thermalCap?.update(gameFPS: readShownRate())
        thermalTimer = Timer.scheduledTimer(withTimeInterval: 10, repeats: true) { _ in
            MainActor.assumeIsolated {
                let session = ShellPS2Session.shared
                guard ShellState.shared.runningGame != nil else { return }
                ARMSX2Bridge.setSessionUpscaleCap(1)
                session.thermalCap?.update(gameFPS: session.readShownRate())
            }
        }
    }

    private func readShownRate() -> Double {
        var game = 0.0, shown = 0.0
        if NWFrameGenMeter.readGameRate(&game, shownRate: &shown), shown > 0 { return max(shown, readGameRate()) }
        return readGameRate()
    }

    private func readGameRate() -> Double {
        let sample = NWPS2ReadVideoFPS()
        guard sample.valid.boolValue, !sample.paused.boolValue else { return 60 }
        return sample.gameFPSValid.boolValue ? sample.gameFPS : sample.videoFPS
    }

    func sessionEnded() { applyThermal(.normal) }
}

enum ShellPS2States {
    @MainActor static func now() -> ShellStateCheck.PS2Now {
        let imported = ARMSX2Bridge.availableBIOSInfos().filter(\.valid), chosen = ARMSX2Bridge.defaultBIOSName()
        var now = ShellStateCheck.PS2Now(emuji: ARMSX2Bridge.isEmujiBIOSActive(), imported: imported.map(\.descriptionText), ownEmuji: kept(ownKey).first,
                                          refusedEmuji: Set(kept(refusedKey)))
        if now.emuji {
            if ShellState.shared.biosAvailable { now.bios = imported.first { $0.fileName == chosen }?.descriptionText ?? "" }
        } else {
            now.bios = ARMSX2Bridge.runningBIOSName()
            now.checksum = ARMSX2Bridge.runningBIOSChecksum()
        }
        return now
    }
    static func read(_ url: URL) -> ShellStateCheck.PS2State? {
        guard let facts = ARMSX2Bridge.saveStateFacts(atPath: url.path) else { return nil }
        return ShellStateCheck.PS2State(version: (facts["version"] as? NSNumber)?.uint32Value ?? 0, bios: facts["bios"] as? String ?? "",
                                        checksum: (facts["checksum"] as? NSNumber)?.uint32Value ?? 0, emuji: (facts["emuji"] as? NSNumber)?.uint64Value)
    }
    static func refusal() -> ShellStateNote { ShellStateCheck.ps2(problem: ARMSX2Bridge.lastLoadProblem()) }

    private static let ownKey = "nw.ps2.emujiBIOS.ownStates", refusedKey = "nw.ps2.emujiBIOS.refusedStates"
    private static var build: String { Bundle.main.infoDictionary?["CFBundleVersion"] as? String ?? "" }
    private static func kept(_ key: String) -> [UInt64] {
        let values = UserDefaults.standard.stringArray(forKey: key) ?? []
        return values.first == build ? values.dropFirst().compactMap { UInt64($0, radix: 16) } : []
    }
    private static func keep(_ values: [UInt64], _ key: String) {
        UserDefaults.standard.set([build] + values.map { String($0, radix: 16) }, forKey: key)
    }
    static func noteAccepted(_ url: URL) {
        guard let emuji = read(url)?.emuji, kept(ownKey) != [emuji] else { return }
        keep([emuji], ownKey)
    }
    static func noteRefusal(_ url: URL) {
        ShellStateCheck.remember(url, refusal())
        guard refusal() == .otherEmujiBIOS, let emuji = read(url)?.emuji else { return }
        keep(Set(kept(refusedKey)).union([emuji]).sorted(), refusedKey)
    }

    static func elsewhere(_ files: ShellStateFiles) -> [ShellForeignSlot] {
        guard let bracket = files.prefix.firstIndex(of: "(") else { return [] }
        let serial = files.prefix[..<bracket]
        return ShellForeignSlot.beside(files, start: String(serial)) { prefix in
            .otherEdition(serial + prefix.dropFirst(serial.count).filter { $0.isHexDigit })
        }
    }
}

@MainActor
final class ShellDisplayRateCap: NSObject {
    private var link: CADisplayLink?
    private var rate: Float = 0

    func update(gameFPS: Double) {
        let target: Float = gameFPS <= 32 ? 30 : gameFPS <= 52 ? 50 : 60
        if link == nil {
            let link = CADisplayLink(target: self, selector: #selector(tick))
            link.add(to: .main, forMode: .common)
            self.link = link
        }
        guard target != rate else { return }
        rate = target
        link?.preferredFrameRateRange = CAFrameRateRange(minimum: target, maximum: target, preferred: target)
    }

    func stop() { link?.invalidate(); link = nil; rate = 0 }
    @objc private func tick() {}
}

@MainActor
enum ShellSnapshots {
    static func save(_ image: UIImage?, title: String) -> Bool {
        guard let data = image?.pngData(),
              let documents = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first else { return false }
        let folder = documents.appendingPathComponent("Screenshots", isDirectory: true)
        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let formatter = DateFormatter()
        formatter.dateFormat = "yyyy-MM-dd HH.mm.ss"
        let name = title.isEmpty ? ShellAppName.value : title.replacingOccurrences(of: "/", with: "-")
        return (try? data.write(to: folder.appendingPathComponent("\(name) \(formatter.string(from: Date())).png"))) != nil
    }
}

#if NW_TOOLS_DEV_IMPORT
@MainActor
enum ShellCycleDev {
    private static var timer: Timer?
    private static var documents: URL { FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0] }
    private static var log: [[String: Any]] = []
    @Observable final class Sheets { var pspSettings = false }
    static let sheets = Sheets()

    static func start() {
        guard timer == nil else { return }
        timer = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { _ in MainActor.assumeIsolated { poll() } }
    }
    private static func poll() {
        let request = documents.appendingPathComponent("nw-cycle.request")
        if let command = try? String(contentsOf: request, encoding: .utf8) {
            try? FileManager.default.removeItem(at: request)
            run(command.trimmingCharacters(in: .whitespacesAndNewlines))
        }
        write()
    }
    private static func run(_ command: String) {
        guard let colon = command.firstIndex(of: ":") ?? (["quit", "landscape", "portrait", "skipprepare", "pspsettings", "closepspsettings", "pause", "resume"].contains(command) ? command.endIndex : nil) else { return }
        let verb = String(command[..<colon]), argument = colon < command.endIndex ? String(command[command.index(after: colon)...]) : ""
        log.append(["t": Date().timeIntervalSince1970, "command": command])
        switch verb {
        case "vita":
            let title = ShellVitaLibrary.shared.titles.first { $0.id == argument }?.title ?? argument
            ShellVitaSession.launch(titleID: argument, title: title)
        case "psp": ShellState.shared.startPSP(path: argument.hasPrefix("/") ? argument : documents.appendingPathComponent(argument).path)
        case "ps2": argument == "BIOS" ? ShellState.shared.bootBIOS() : ShellState.shared.boot(iso: argument)
        case "nx":
            if argument.hasPrefix("/") {
                let depth = ShellSwitchHost.gamesFolder.standardizedFileURL.pathComponents.count - 1
                ShellSwitchSession.launch(game: NWPlayerGame(system: .nx, relativePath: String(repeating: "../", count: depth) + argument.dropFirst()))
            } else if let game = NWPlayerLibrary.games().first(where: { $0.system == .nx && ($0.url.lastPathComponent == argument || $0.relativePath == argument) }) {
                ShellSwitchSession.launch(game: game)
            }
        case "x360":
            if argument.hasPrefix("/") {
                try? FileManager.default.createDirectory(at: ShellX360Host.gamesFolder, withIntermediateDirectories: true)
                let depth = ShellX360Host.gamesFolder.standardizedFileURL.pathComponents.count - 1
                let file = (argument as NSString).appendingPathComponent(ShellX360Host.executable)
                ShellX360Session.launch(game: NWPlayerGame(system: .x360, relativePath: String(repeating: "../", count: depth) + file.dropFirst()))
            } else if let game = NWPlayerLibrary.games().first(where: { $0.system == .x360 && $0.title == argument }) {
                ShellX360Session.launch(game: game)
            }
#if NW_TOOLS_DEV_IMPORT && targetEnvironment(simulator)
        case "x360press": ShellX360Session.current?.devPress(UInt32(argument, radix: 16) ?? 0, seconds: 0.2)
#endif
        case "wiiu":
            if argument.hasPrefix("/") {
                try? FileManager.default.createDirectory(at: ShellWiiUHost.gamesFolder, withIntermediateDirectories: true)
                let depth = ShellWiiUHost.gamesFolder.standardizedFileURL.pathComponents.count - 1
                ShellWiiUSession.launch(game: NWPlayerGame(system: .wiiu, relativePath: String(repeating: "../", count: depth) + argument.dropFirst()))
            } else if let game = NWPlayerLibrary.games().first(where: { $0.system == .wiiu && $0.title == argument }) {
                ShellWiiUSession.launch(game: game)
            }
#if NW_TOOLS_DEV_IMPORT && targetEnvironment(simulator)
        case "wiiupress": ShellWiiUSession.current?.devPress(UInt32(argument, radix: 16) ?? 0, seconds: 0.2)
        case "wiiutouch":
            let xy = argument.split(separator: ",").compactMap { Float($0) }
            if xy.count == 2 { ShellWiiUSession.current?.devTouch(x: xy[0], y: xy[1], seconds: 0.2) }
#endif
        case "nxsettings": ShellSwitchHost.presentSettings(game: argument.isEmpty ? nil : argument)
        case "nxpress": ShellSwitchHost.press(argument)
        case "nxset": ShellSwitchHost.setFromRequest(argument)
        case "nxrestart": ShellSwitchHost.restartRunningGame()
        case "study": ShellSessionCenter.shared.current?.study()
        case "snapshot":
            ShellSessionCenter.shared.current?.snapshot { image in
                try? image?.pngData()?.write(to: Self.documents.appendingPathComponent("nw-snapshot.png"))
                Self.log.append(["t": Date().timeIntervalSince1970, "snapshot": image.map { "\(Int($0.size.width))x\(Int($0.size.height))" } ?? "nil"])
            }
        case "saves":
            let saves = ShellSaves.shared
            let library = saves.library(), vault = saves.vault, scans = saves.scans, staging = saves.staging
            let report = Self.documents.appendingPathComponent("nw-saves.txt")
            let file = argument.hasPrefix("import:") ? Self.documents.appendingPathComponent(String(argument.dropFirst(7))) : nil
            let target = Self.documents.appendingPathComponent("nw-saves-export.zip")
            saves.queue.async {
                var line: String
                do {
                    if let file {
                        var plan = ShellSaveImporter.plan(try ShellSaveVerified.verify(file), library: library, vault: vault, staging: staging)
                        for i in plan.games.indices where plan.games[i].hasExisting { plan.games[i].choice = .replace }
                        let s = try ShellSaveImporter.apply(plan, library: library, vault: vault, scans: scans, staging: staging)
                        line = "import games \(plan.games.count) installed \(s.installedGames) waiting \(s.waitingGames) files \(s.files) kept \(s.keptFiles)"
                    } else if argument == "size" {
                        let size = ShellSaveExporter.size(library: library, vault: vault, staging: staging)
                        line = "states \(size.states) other \(size.other)"
                    } else if argument.hasPrefix("delete:") {
                        let games = library.games().filter { $0.title == String(argument.dropFirst(7)) }
                        for game in games { try library.removeSaves(of: game, slots: true) }
                        line = "deleted \(games.count)"
                    } else {
                        let s = try ShellSaveExporter.export(to: target, scans: ShellSaveExportScans.none, states: argument != "only", library: library, vault: vault, store: scans,
                                                             appName: ShellAppName.value, staging: staging)
                        line = "export games \(s.games) files \(s.files) bytes \(s.bytes)"
                    }
                } catch { line = "failed \(error)" }
                try? FileManager.default.removeItem(at: staging)
                try? line.write(to: report, atomically: true, encoding: .utf8)
            }
        case "nxtext": ShellSwitchTextField.devAnswer(argument)
        case "tap", "hold", "drag":
            let n = argument.split(separator: ",").compactMap { Double($0) }
            if verb == "tap", n.count == 2 { ShellDevTap.tap(CGPoint(x: n[0], y: n[1])) }
            if verb == "hold", n.count == 3 { ShellDevTap.hold(CGPoint(x: n[0], y: n[1]), n[2]) }
            if verb == "drag", n.count == 4 { ShellDevTap.drag(from: CGPoint(x: n[0], y: n[1]), to: CGPoint(x: n[2], y: n[3])) }
        case "backup": if let content = ShellBackupChoice.Content(rawValue: argument) { ShellBackupChoice.choose(content) }
        case "cover":
            let parts = argument.split(separator: "|", maxSplits: 1).map(String.init)
            Task { @MainActor in
                if parts.count == 2, let data = try? Data(contentsOf: documents.appendingPathComponent(parts[1])) { _ = await ShellCovers.shared.set(data, for: parts[0]) }
                else if parts.count == 1 { ShellCovers.shared.remove(parts[0]) }
                let rows = ShellLoungeCatalog.rows(discs: NWPlayerLibrary.games(), favorites: []).flatMap(\.items)
                let list = Dictionary(rows.map { ($0.id, $0.artIsCover ? $0.art?.lastPathComponent ?? "" : "") }, uniquingKeysWith: { a, _ in a })
                if let data = try? ShellJSON.data(list, options: [.prettyPrinted, .sortedKeys]) { try? data.write(to: documents.appendingPathComponent("nw-covers.json")) }
            }
        case "states":
            guard let session = ShellSessionCenter.shared.current else { return }
            let parts = argument.split(separator: ":").map(String.init)
            session.manualSlots { bank in
                guard let bank else { return }
                let report: @MainActor (Bool) -> Void = { ok in
                    var failure = ""
                    if !ok, parts.first == "load", parts.count > 1, let number = Int(parts[1]), let note = bank.failure(number) {
                        ShellStateCheck.remember(bank.file(number), note)
                        failure = note.text
                    }
                    let listing = bank.listing(session.console.rawValue)
                    let rows = listing.entries.map { ["n": $0.number, "bytes": $0.bytes, "loads": $0.load.loadable, "note": $0.load.note?.text ?? "", "file": $0.url.lastPathComponent, "playTime": $0.metadata.playTime ?? -1] as [String: Any] }
                    let others = bank.elsewhere().map { ["n": $0.number, "note": $0.note.text] as [String: Any] }
                    let result: [String: Any] = ["elsewhere": others, "failure": failure, "time": ShellPlayClock.shared.seconds(bank.files) ?? -1, "command": command, "ok": ok, "states": rows, "total": listing.total, "t": Date().timeIntervalSince1970]
                    if let data = try? ShellJSON.data(result, options: [.prettyPrinted, .sortedKeys]) { try? data.write(to: documents.appendingPathComponent("nw-states.json"), options: .atomic) }
                }
                let number = parts.count > 1 ? Int(parts[1]) : ShellStateFiles.next(after: bank.files.saved)
                switch parts.first {
                case "save": if let number { bank.save(number, report) }
                case "load": if let number { bank.load(number, report) }
                case "remove": if let number { report((try? ShellManualSlots.remove(bank.file(number), companions: bank.companions(number))) != nil) }
                default: report(true)
                }
            }
        case "dismiss":
            if let top = UIApplication.shared.shellTopController, !(top is ShellSwitchGameController) {
                top.presentingViewController?.dismiss(animated: false)
            }
#if NW_DOLPHIN
        case "gc", "wii":
            if let game = NWPlayerLibrary.games().first(where: { $0.url.lastPathComponent == argument || $0.relativePath == argument }) {
                ShellGCSession.launch(game: game)
            }
#endif
#if NW_UNIFIED_COLLECTION && NW_EXPERIMENTAL_ENGINE_SLICES
        case "3ds": ShellOtherPlayers.shared.additional = NWAdditionalGame(system: .n3ds, filename: argument)
#endif
#if NW_UNIFIED_COLLECTION
        case "other":
            if let game = NWUnifiedLibrary.shell.games.first(where: { $0.id == argument }) { ShellOtherPlayers.shared.launch(game, resume: false) }
#endif
        case "skipprepare": ShellSessionCenter.shared.current?.skipGraphicsPreparation()
        case "crash": NWDiagDevCrash(argument == "abort" ? 2 : 1)
        case "exit":
            let threads = argument == "2" ? 2 : 1
            let go = DispatchSemaphore(value: 0)
            for _ in 0..<threads { Thread.detachNewThread { go.wait(); exit(0) } }
            DispatchQueue.global().asyncAfter(deadline: .now() + 0.2) { for _ in 0..<threads { go.signal() } }
        case "pspsettings": sheets.pspSettings = true
        case "closepspsettings": sheets.pspSettings = false
        case "landscape", "portrait":
            let scene = UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }.first
            scene?.requestGeometryUpdate(.iOS(interfaceOrientations: verb == "landscape" ? .landscapeRight : .portrait))
        case "pause": ShellSessionCenter.shared.current?.pauseMenuVisible = true
        case "resume": ShellSessionCenter.shared.current?.pauseMenuVisible = false
        case "framegen":
            let modes: [String: ShellFrameGenMode] = ["off": .off, "60": .to60, "30": .to30, "saver": .saver]
            if let session = ShellSessionCenter.shared.current, let mode = modes[argument] {
                ShellFrameGenStore.running(session)?.write(mode)
                ShellFrameGenStore.forgetRunningMode()
            }
        case "ps2slot":
            if let number = Int(argument), let slot = ARMSX2Bridge.saveState(inSlot: number), slot.occupied {
                ShellState.shared.loadState(slot) { _ in }
            }
        case "ps2save":
            if let number = Int(argument) { ARMSX2Bridge.saveState(toSlot: number) { _, _ in } }
        case "slot":
            if let number = Int(argument), let session = ShellSessionCenter.shared.current {
                session.manualSlots { slots in slots?.load(number) { _ in } }
            }
        case "pspslot":
            if let number = Int(argument) { NWPSPSaveSlot(number, true) { _ in } }
        case "ff":
            guard let session = ShellSessionCenter.shared.current else { return }
            if argument == "on" { ShellFastForward.shared.press(session) } else { ShellFastForward.shared.lift() }
            traceSpeed(command)
        case "quit":
            guard let session = ShellSessionCenter.shared.current else { return }
            session.pauseMenuVisible = true
            DispatchQueue.main.asyncAfter(deadline: .now() + 1) { session.quit() }
        default: break
        }
    }
    private static var speedTimer: Timer?
    private static var speedTrace: [[String: Any]] = []
    private static var speedUntil = Date.distantPast
    private static func traceSpeed(_ command: String) {
        speedTrace.append(["t": Date().timeIntervalSince1970, "command": command, "held": ShellFastForward.shared.active])
        speedUntil = Date().addingTimeInterval(8)
        guard speedTimer == nil else { return }
        speedTimer = Timer.scheduledTimer(withTimeInterval: 0.1, repeats: true) { _ in
            MainActor.assumeIsolated {
                guard Date() < speedUntil, let session = ShellSessionCenter.shared.current else {
                    speedTimer?.invalidate(); speedTimer = nil; return
                }
                let reading = session.readFPS()
                var sample: [String: Any] = ["t": Date().timeIntervalSince1970, "held": ShellFastForward.shared.active, "label": ShellFPSLabel.text(reading, session: session)]
                if let speed = reading.speedPercent { sample["speed"] = speed }
                if let fps = reading.fps { sample["fps"] = fps }
                if let frames = session.devFrameCounter { sample["frames"] = frames }
                speedTrace.append(sample)
                if speedTrace.count > 4000 { speedTrace.removeFirst(speedTrace.count - 4000) }
                if let data = try? ShellJSON.data(["console": session.console.rawValue, "samples": speedTrace], options: [.sortedKeys]) {
                    try? data.write(to: documents.appendingPathComponent("nw-ff.json"), options: .atomic)
                }
            }
        }
    }

    private static func write() {
        var info = task_vm_info_data_t()
        var count = mach_msg_type_number_t(MemoryLayout<task_vm_info_data_t>.size / MemoryLayout<natural_t>.size)
        let ok = withUnsafeMutablePointer(to: &info) { $0.withMemoryRebound(to: integer_t.self, capacity: Int(count)) { task_info(mach_task_self_, task_flavor_t(TASK_VM_INFO), $0, &count) } }
        var threads: thread_act_array_t?
        var threadCount: mach_msg_type_number_t = 0
        if task_threads(mach_task_self_, &threads, &threadCount) == KERN_SUCCESS, let threads {
            for index in 0..<Int(threadCount) { mach_port_deallocate(mach_task_self_, threads[index]) }
            vm_deallocate(mach_task_self_, vm_address_t(UInt(bitPattern: threads)), vm_size_t(Int(threadCount) * MemoryLayout<thread_act_t>.stride))
        }
        var report: [String: Any] = ["t": Date().timeIntervalSince1970, "threads": Int(threadCount),
                                     "footprintMB": ok == KERN_SUCCESS ? Double(info.phys_footprint) / 1_048_576 : -1,
                                     "virtualMB": ok == KERN_SUCCESS ? Double(info.virtual_size) / 1_048_576 : -1,
                                     "session": ShellSessionCenter.shared.current.map { ShellSessionCenter.source($0.console) } ?? "",
                                     "ps2": ShellState.shared.runningGame ?? "", "vitaRunning": NWVitaPlayHost.shared().running,
                                     "vitaSession": ShellVitaSession.current != nil, "log": Array(log.suffix(20))]
        if let session = ShellSessionCenter.shared.current {
            report["frameGen"] = ShellFrameGenStore.running(session)?.read().rawValue ?? -1
            report["fpsLabel"] = ShellFPSLabel.text(session.readFPS(), session: session)
            report["paused"] = session.pauseMenuVisible
            report["fastForwardHeld"] = ShellFastForward.shared.active
            report["fastForwardAvailable"] = ShellFastForward.available(session)
            if let speed = session.readFPS().speedPercent { report["speed"] = speed }
        }
        report["pictureShown"] = ShellFirstFrameWatch.lastShown
        report["ps2PictureShown"] = ShellState.shared.pictureShown
        report["ps2GameFrames"] = ARMSX2Bridge.gameFramesPresented()
        var game = 0.0, shown = 0.0
        if NWFrameGenMeter.readGameRate(&game, shownRate: &shown) { report["meterGame"] = game; report["meterShown"] = shown }
#if NW_DOLPHIN
        report["gcRunning"] = nwd_is_running() != 0
        report["gcSession"] = ShellGCSession.current != nil
#endif
#if NW_UNIFIED_COLLECTION && NW_EXPERIMENTAL_ENGINE_SLICES
        report["n3dsCore"] = NW3DSSession.coreActive()
        report["n3dsPlayer"] = ShellOtherPlayers.shared.additional != nil
#endif
        if let data = try? ShellJSON.data(report, options: [.prettyPrinted, .sortedKeys]) {
            try? data.write(to: documents.appendingPathComponent("nw-cycle.json"), options: .atomic)
        }
    }
}
#endif
