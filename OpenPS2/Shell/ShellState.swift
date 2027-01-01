// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import GameController
import Observation
import UIKit

@MainActor
@Observable
final class ShellState {
    static let shared = ShellState()
    static let chromeChanged = Notification.Name("WayfinderShellChromeChanged")

    enum Screen: Equatable { case library, playing }

    private(set) var screen: Screen = .library { didSet { chromeDidChange() } }
    private(set) var runningGame: String?
    private(set) var paused = false
    private(set) var stopping = false
    private(set) var retiring = false
    var pauseMenuVisible = false { didSet { if pauseMenuVisible != oldValue { setPaused(pauseMenuVisible) } } }
    var externalDisplay = false
    var editingPad = false
    private(set) var controllerConnected = ShellState.gamepadConnected()

    static func gamepadConnected() -> Bool {
#if NW_TOOLS_DEV_IMPORT
        if ProcessInfo.processInfo.arguments.contains("--nw-show-pad") { return false }
#endif
        return ShellPhysicalPads.inUse
    }
    var message: String?
    private(set) var notice: ShellNotice?
    @ObservationIgnored private var noticeTimer: Task<Void, Never>?

    func notify(_ text: String) {
        let note = ShellNotice(text: L(text))
        ShellNoticeWindow.attach()
        notice = note
        UIAccessibility.post(notification: .announcement, argument: note.text)
        noticeTimer?.cancel()
        noticeTimer = Task { [weak self] in
            try? await Task.sleep(for: .seconds(Self.noticeSeconds))
            guard !Task.isCancelled, self?.notice?.id == note.id else { return }
            self?.notice = nil
        }
    }

    func dismissNotice() {
        noticeTimer?.cancel()
        notice = nil
    }

    private var pendingBoot: (() -> Void)?
    private var observers: [Any] = []

    private init() {
        ARMSX2Bridge.applyOsdPreset(0)
        ARMSX2Bridge.setINIBool("EmuCore/GS", key: "OsdShowIndicators", value: false)
        let center = NotificationCenter.default
        observers.append(center.addObserver(forName: Notification.Name("ARMSX2iOSVMDidShutdown"), object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { ShellState.shared.vmDidShutdown() }
        })
        observers.append(center.addObserver(forName: Notification.Name("ARMSX2iOSReturnToMenu"), object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { ShellState.shared.vmDidShutdown() }
        })
        observers.append(center.addObserver(forName: Notification.Name("ARMSX2iOSEnterGameScreen"), object: nil, queue: .main) { _ in
            MainActor.assumeIsolated {
                let state = ShellState.shared
                if state.runningGame == nil { state.runningGame = ARMSX2Bridge.currentGameISOName() ?? "BIOS" }
                state.screen = .playing
            }
        })
        for name in ShellPhysicalPads.notifications {
            observers.append(center.addObserver(forName: name, object: nil, queue: .main) { _ in
                MainActor.assumeIsolated { ShellState.shared.controllerConnected = ShellState.gamepadConnected() }
            })
        }
        observers.append(center.addObserver(forName: UIApplication.willResignActiveNotification, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated {
                let state = ShellState.shared
                if state.screen == .playing, !state.pauseMenuVisible { state.pauseMenuVisible = true }
            }
        })
    }

    var biosAvailable: Bool { ARMSX2Bridge.hasBIOS() }

    static let emujiBIOSKey = "nw.ps2.emujiBIOS"
    static let bootDefaultsKey = "nw.ps2.bootDefaultsVersion"
    static let fastBootDefaultsKey = "nw.ps2.fastBootDefaultsVersion"
    static let bootDefaultsVersion = 1
    var emujiBIOS = ShellState.adoptEmujiBIOSDefault() {
        didSet { UserDefaults.standard.set(emujiBIOS, forKey: Self.emujiBIOSKey) }
    }

    private static func adoptEmujiBIOSDefault() -> Bool {
        let defaults = UserDefaults.standard
        if defaults.integer(forKey: bootDefaultsKey) < bootDefaultsVersion {
            defaults.set(true, forKey: emujiBIOSKey)
            defaults.set(bootDefaultsVersion, forKey: bootDefaultsKey)
        }
        return defaults.object(forKey: emujiBIOSKey) as? Bool ?? true
    }

    private static func adoptFastBootDefault() {
        let defaults = UserDefaults.standard
        guard defaults.integer(forKey: fastBootDefaultsKey) < bootDefaultsVersion else { return }
        ARMSX2Bridge.setINIBool("GameISO", key: "FastBoot", value: true)
        ARMSX2Bridge.setINIBool("EmuCore", key: "EnableFastBoot", value: true)
        defaults.set(bootDefaultsVersion, forKey: fastBootDefaultsKey)
    }
    var canBootPS2Game: Bool { biosAvailable || emujiBIOS }

    var runningTitle: String {
        guard let name = runningGame else { return "" }
        if name == "BIOS" { return "BIOS" }
        let file = (name as NSString).lastPathComponent
        let folder = ((name as NSString).deletingLastPathComponent as NSString).lastPathComponent
        if file.uppercased() == "EBOOT.PBP", !folder.isEmpty { return folder }
        return (file as NSString).deletingPathExtension
    }

    static let quickSlot = 0
    func quickSave(_ done: @escaping @MainActor @Sendable (Bool) -> Void) {
        ARMSX2Bridge.saveState(toSlot: Self.quickSlot) { saved, _ in Task { @MainActor in done(saved) } }
    }
    func quickLoad(_ done: @escaping @MainActor @Sendable (Bool) -> Void) {
        guard let slot = ARMSX2Bridge.saveState(inSlot: Self.quickSlot), slot.occupied else { done(false); return }
        loadState(slot, done)
    }

    func loadState(_ slot: ARMSX2SaveStateSlotInfo, _ done: @escaping @MainActor (Bool) -> Void) {
        let kind = ARMSX2Bridge.saveStateBIOSKind(atPath: slot.filePath)
        if kind >= 0, let game = runningGame, game != "BIOS", !stopping,
           (kind == 1) != ARMSX2Bridge.isEmujiBIOSActive(), kind == 1 || biosAvailable {
            bootBIOSOverride = kind == 1
            stateAfterBoot = (slot.slot, done, .distantFuture)
            pendingBoot = { [weak self] in self?.performBoot(iso: game) }
            stop()
            return
        }
        readState(slot, done)
    }
    private func readState(_ slot: ARMSX2SaveStateSlotInfo, _ done: @escaping @MainActor (Bool) -> Void) {
        let file = URL(fileURLWithPath: slot.filePath)
        ARMSX2Bridge.loadState(fromSlot: slot.slot, expectedModified: slot.modifiedDate, keepingUndo: false) { loaded, _ in
            Task { @MainActor in
                if loaded { ShellPS2States.noteAccepted(file) } else { ShellPS2States.noteRefusal(file) }
                done(loaded)
            }
        }
    }

    @ObservationIgnored private var bootBIOSOverride: Bool?
    @ObservationIgnored private var stateAfterBoot: (slot: Int, done: @MainActor (Bool) -> Void, deadline: Date)?
    var restoringState: Bool { stateAfterBoot != nil }

    private func loadStateWhenBooted() {
        guard let pending = stateAfterBoot else { return }
        let fail: @MainActor (ShellStateNote) -> Void = { [weak self] note in
            self?.message = L("Lo stato non è stato caricato.") + " " + note.text
            pending.done(false)
        }
        guard runningGame != nil, !stopping else { stateAfterBoot = nil; pending.done(false); return }
        if ARMSX2Bridge.isVMRunning(), ARMSX2Bridge.hasValidSaveStateGame(),
           let info = ARMSX2Bridge.saveState(inSlot: pending.slot), info.occupied {
            stateAfterBoot = nil
            readState(info) { loaded in if loaded { pending.done(true) } else { fail(ShellPS2States.refusal()) } }
            return
        }
        guard Date() < pending.deadline else { stateAfterBoot = nil; fail(.noAnswer); return }
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.5) { [weak self] in self?.loadStateWhenBooted() }
    }

    func boot(iso: String) {
        if ShellSessionExit.shared.later({ [weak self] in self?.boot(iso: iso) }) { return }
        guard canBootPS2Game else {
            message = "Per avviare i giochi PS2 attiva il BIOS di Emuji (Console › PlayStation 2) oppure importa il BIOS della tua console."
            return
        }
        let start: () -> Void = { [weak self] in self?.performBoot(iso: iso) }
        if runningGame != nil || stopping {
            pendingBoot = start
            if !stopping { stop() }
            return
        }
        start()
    }

    func bootBIOS() {
        if ShellSessionExit.shared.later({ [weak self] in self?.bootBIOS() }) { return }
        guard biosAvailable else { return }
        if runningGame != nil || stopping { pendingBoot = { [weak self] in _ = self?.bootBIOS() }; if !stopping { stop() }; return }
        ARMSX2Bridge.setINIString("GameISO", key: "BootISO", value: "")
        ARMSX2Bridge.setEmujiBIOSForNextBoot(false)
        begin(name: "BIOS") { ARMSX2Bridge.requestVMBoot() }
    }

    private func performBoot(iso: String) {
        let useEmujiBIOS = bootBIOSOverride ?? emujiBIOS
        bootBIOSOverride = nil
        bootStarted = Date()
        bootWithEmujiBIOS = useEmujiBIOS
        Self.adoptFastBootDefault()
        ARMSX2Bridge.setEmujiBIOSForNextBoot(useEmujiBIOS)
        ARMSX2Bridge.bootISO(iso)
        begin(name: iso) { ARMSX2Bridge.requestVMBoot(loadLastSaveState: false) }
        if stateAfterBoot != nil {
            stateAfterBoot?.deadline = Date().addingTimeInterval(120)
            loadStateWhenBooted()
        }
    }

    private(set) var introShowing = false
    private var afterIntro: (() -> Void)?
    private(set) var pictureShown = false
    @ObservationIgnored private let firstFrame = ShellFirstFrameWatch()

    private func watchFirstFrame() {
        let presented = ARMSX2Bridge.gameFramesPresented()
        firstFrame.start(ready: { ARMSX2Bridge.gameFramesPresented() != presented },
                         holding: { [weak self] in
                             guard let self else { return true }
                             return self.paused || ARMSX2Bridge.graphicsPreparation()["preparing"]?.boolValue == true
                         },
                         shown: { [weak self] in self?.pictureShown = true })
    }
    func finishBootIntro() {
        let start = afterIntro
        afterIntro = nil
        introShowing = false
        start?()
    }

    private func begin(name: String, boot: @escaping () -> Void) {
        ARMSX2Bridge.prepareGameRenderViewForCurrentRenderer()
        firstFrame.stop()
        pictureShown = false
        NWFrameGenMeter.reset()
        let start: () -> Void = { [weak self] in self?.watchFirstFrame(); boot() }
        runningGame = name
        paused = false
        pauseMenuVisible = false
        screen = .playing
        UIApplication.shared.isIdleTimerDisabled = true
        if ShellBrandIntro.plays {
            afterIntro = start
            introShowing = true
        } else {
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.05, execute: start)
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + 2) { [weak self] in
            if self?.runningGame != nil { ShellThermal.shared.sessionStarted(ShellPS2Session.shared) }
        }
#if !NW_STUDY_LEGACY_OVERLAY
        DispatchQueue.main.asyncAfter(deadline: .now() + 12) { [weak self] in
            if self?.runningGame != nil { ShellStudy.prewarm() }
        }
#endif
    }

    func setPaused(_ value: Bool) {
        guard runningGame != nil, ARMSX2Bridge.isVMRunning() else { return }
        ARMSX2Bridge.setVMPaused(value)
        paused = value
    }

    func resume() { pauseMenuVisible = false }

    func restart() {
        guard let game = runningGame else { return }
        if game == "BIOS" { pendingBoot = { [weak self] in _ = self?.bootBIOS() } }
        else { pendingBoot = { [weak self] in _ = self?.performBoot(iso: game) } }
        stop()
    }

    func stop() {
        guard runningGame != nil, !stopping else { return }
        let leaving = pendingBoot == nil || pendingIsOtherConsole
        if leaving {
            editingPad = false
            retiring = true
            screen = .library
        }
        stopping = true
        pauseMenuVisible = false
        if afterIntro != nil {
            afterIntro = nil
            introShowing = false
            vmDidShutdown()
        } else {
            ARMSX2Bridge.requestVMStop()
        }
    }

    private var bootStarted: Date?
    private var bootWithEmujiBIOS = false

    private func vmDidShutdown() {
        if !stopping, bootWithEmujiBIOS, let started = bootStarted, Date().timeIntervalSince(started) < 30 {
            message = "L'avvio non è riuscito, probabilmente a causa di un problema di compatibilità con il BIOS di Emuji. Riprova con un BIOS della tua console."
        }
        bootStarted = nil
        firstFrame.stop()
        pictureShown = false
        ARMSX2Bridge.clearGameRenderView()
        ShellFastForward.shared.end(ShellPS2Session.shared)
        ShellTurbo.stop()
        ARMSX2Bridge.stopGameRumble()
        ShellPS2Session.shared.sessionEnded()
        editingPad = false
        runningGame = nil
        paused = false
        stopping = false
        pauseMenuVisible = false
        screen = .library
        retiring = false
        UIApplication.shared.isIdleTimerDisabled = false
        if pendingBoot == nil || pendingIsOtherConsole { ARMSX2Bridge.releaseIdleVM() }
        pendingIsOtherConsole = false
        if let next = pendingBoot {
            pendingBoot = nil
            DispatchQueue.main.async(execute: next)
        }
    }

    func afterEndingPS2(_ start: @escaping () -> Void) {
        guard runningGame != nil || stopping else { start(); return }
        pendingBoot = start
        pendingIsOtherConsole = true
        if !stopping { stop() }
    }
    @ObservationIgnored private var pendingIsOtherConsole = false

    func startPSP(path: String) {
        if ShellSessionExit.shared.later({ [weak self] in self?.startPSP(path: path) }) { return }
        guard runningGame == nil, !stopping else {
            afterEndingPS2 { [weak self] in self?.startPSP(path: path) }
            return
        }
        guard let host = UIApplication.shared.shellTopController else { return }
        ShellPSPSession.start(path: path, from: host)
    }

    private func chromeDidChange() {
        NotificationCenter.default.post(name: Self.chromeChanged, object: nil)
    }
}
