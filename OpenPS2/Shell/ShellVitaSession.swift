// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import GameController
import SwiftUI
import UIKit

enum ShellVitaButtons {
    static let select: UInt32 = 0x1, l3: UInt32 = 0x2, r3: UInt32 = 0x4, start: UInt32 = 0x8
    static let up: UInt32 = 0x10, right: UInt32 = 0x20, down: UInt32 = 0x40, left: UInt32 = 0x80
    static let l: UInt32 = 0x100, r: UInt32 = 0x200
    static let triangle: UInt32 = 0x1000, circle: UInt32 = 0x2000, cross: UInt32 = 0x4000, square: UInt32 = 0x8000
    static func mask(_ raw: Set<Int>) -> UInt32 {
        let table: [ARMSX2PadButton: UInt32] = [.up: up, .down: down, .left: left, .right: right, .cross: cross, .circle: circle,
                                                .square: square, .triangle: triangle, .L1: l, .R1: r, .L2: l, .R2: r,
                                                .start: start, .select: select, .L3: l3, .R3: r3]
        return raw.reduce(0) { value, key in value | (ARMSX2PadButton(rawValue: key).flatMap { table[$0] } ?? 0) }
    }
    static func named(_ name: String) -> UInt32? {
        ["select": select, "start": start, "up": up, "right": right, "down": down, "left": left, "l": l, "r": r,
         "triangle": triangle, "circle": circle, "cross": cross, "square": square][name.lowercased()]
    }
}

@MainActor
final class ShellVitaGameController: ShellGameScreenController {
    static let aspect: CGFloat = 960 / 544
    let titleID: String
    let gameTitle: String
    fileprivate private(set) var session: ShellVitaSession!
    private let host = NWVitaPlayHost.shared()
    private let stage = UIView()
    private let cover = ShellPictureCover()
    private let pad = ShellPadView()
    private var chrome: ShellSessionChromeController?
    private var observers: [NSObjectProtocol] = []
    private var physical = false
    private var started = false
    private var closing = false
    private let screenExit = ShellScreenExit()
    private var padBits: UInt32 = 0
    private var padLeft = CGPoint.zero, padRight = CGPoint.zero
    private var pulse: (bits: UInt32, until: CFTimeInterval) = (0, 0)
    private var pulseTimer: Timer?, tiltTimer: Timer?
    private weak var externalContainer: ShellExternalContainer?
    private var thermalCap: ShellDisplayRateCap?
    fileprivate var studying = false
    private var studyWatch: Timer?
    private var studySeen = false

    init(titleID: String, title: String) {
        self.titleID = titleID
        gameTitle = title
        super.init(nibName: nil, bundle: nil)
        modalPresentationStyle = .fullScreen
        session = ShellVitaSession(controller: self, title: title)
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
        attachGameView()
        pad.console = .vita
        pad.input = { [weak self] raw, left, right in
            guard let self else { return }
            self.padBits = ShellVitaButtons.mask(raw); self.padLeft = left; self.padRight = right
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
        observers.append(NotificationCenter.default.addObserver(forName: NWVitaPlayHost.sessionEndedNotification, object: nil, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated {
                guard let self, !self.closing else { return }
                ShellState.shared.message = L("Il gioco PS Vita si è chiuso. Puoi riavviarlo dalla libreria.")
                self.close()
            }
        })
    }

    override func viewDidAppear(_ animated: Bool) {
        super.viewDidAppear(animated)
        guard !started else { return }
        started = true
        view.layoutIfNeeded()
        chrome?.playBootIntro(under: pad) { [weak self] in self?.startTitle() }
    }

    private func watchFirstFrame() {
        let host = host
        let before = host.metrics()["frames"]?.uint64Value
        cover.watch(ready: {
            guard host.running, let frames = host.metrics()["frames"]?.uint64Value else { return false }
            return frames > 0 && frames != before
        }, holding: { [weak self] in
            guard let self else { return true }
            return self.session.pauseMenuVisible || self.session.editingPad || self.session.graphicsPreparation() != nil
        })
    }

    private func applyResolution() {
        var error: NSString?
        _ = host.prepare(&error)
        ShellVitaSession.title = titleID
        host.sessionResolution = ShellUpscale.fineScale(.vita) ?? 0
    }

    private func startTitle() {
        guard !closing else { return }
        applyResolution()
        var error: NSString?
        watchFirstFrame()
        if host.startTitle(titleID, error: &error) {
            ShellLibraryMemory.played("vita:" + titleID)
            ShellVitaDev.sessionStarted(self)
        } else {
            ShellState.shared.message = ShellEngineMessage.failure(.vita, opening: L("Impossibile avviare il gioco PS Vita."), reason: error as String?)
            close()
        }
    }

    private func attachGameView() {
        let game = host.gameView
        game.removeFromSuperview()
        game.frame = stage.bounds
        game.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        stage.addSubview(game)
        cover.frame = stage.bounds
        cover.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        stage.addSubview(cover)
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
        view.setNeedsLayout()
    }

    override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        let size = view.bounds.size, safe = view.safeAreaInsets
        let editing = session.editingPad
        let landscape = size.width > size.height
        let hidden = !editing && !physical && !session.padVisible
        let frames = ShellSessionLayout.frames(size: size, safe: safe, aspect: Self.aspect, physical: landscape || (physical && !editing), padHidden: hidden,
                                               controller: physical && !editing)
        if !CGRectEqualToRect(stage.frame, frames.picture) { host.releaseInput(); stage.frame = frames.picture }
        var clear = landscape && !hidden ? frames.picture.insetBy(dx: min(frames.picture.width * 0.24, 160), dy: 0) : frames.padExclusion
        if landscape, !frames.liveBand.isEmpty { clear = clear.union(frames.liveBand) }
        pad.frame = view.bounds
        pad.safe = safe
        pad.pictureOverride = clear
        pad.gamePicture = frames.picture
        pad.isHidden = !editing && physical
        pad.reserved = [landscape ? clear : frames.picture, frames.chromeLeft, frames.chromeRight, frames.fastForward].filter { !$0.isEmpty }
        chrome?.view.frame = view.bounds
        chrome?.layout(frames)
        if let chrome { view.bringSubviewToFront(chrome.view) }
        layoutExternal()
    }

    override func viewWillTransition(to size: CGSize, with coordinator: any UIViewControllerTransitionCoordinator) {
        host.releaseInput(); pad.releaseAll()
        super.viewWillTransition(to: size, with: coordinator)
    }

    private func pushInput() {
        var bits = padBits
        if CACurrentMediaTime() < pulse.until { bits |= pulse.bits }
        host.setTouchButtons(bits, left: padLeft, right: padRight)
    }

    fileprivate func press(_ bits: UInt32, seconds: Double) {
        pulse = (bits, CACurrentMediaTime() + seconds)
        pushInput()
        pulseTimer?.invalidate()
        pulseTimer = Timer.scheduledTimer(withTimeInterval: seconds, repeats: false) { [weak self] _ in
            MainActor.assumeIsolated { self?.pulse = (0, 0); self?.pushInput() }
        }
    }

    fileprivate func tilt(x: Double, y: Double, seconds: Double) {
        padLeft = CGPoint(x: x, y: y)
        pushInput()
        tiltTimer?.invalidate()
        tiltTimer = Timer.scheduledTimer(withTimeInterval: seconds, repeats: false) { [weak self] _ in
            MainActor.assumeIsolated { self?.padLeft = .zero; self?.pushInput() }
        }
    }

    private func releaseTouch() {
        padBits = 0; padLeft = .zero; padRight = .zero; pulse = (0, 0)
        pad.releaseAll(); host.releaseInput()
    }

    fileprivate func menuPause(_ on: Bool) {
        releaseTouch()
        host.setPaused(on, reason: .menu)
    }
    fileprivate func setEditing(_ on: Bool) {
        releaseTouch()
        host.setPaused(on, reason: .menu)
        pad.editing = on
        view.setNeedsLayout()
    }
    fileprivate func reloadControls() { pad.reload(); host.reloadPreferences(); connectControllers() }

    fileprivate func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        host.captureFrame { image in MainActor.assumeIsolated { done(image) } }
    }

    fileprivate func study() {
        guard !studying, !closing, presentedViewController == nil else { return }
        studying = true
        releaseTouch()
        host.captureFrame { [weak self] image in
            MainActor.assumeIsolated {
                guard let self else { return }
                self.host.setPaused(true, reason: .menu)
                guard let image else {
                    self.studying = false
                    self.host.setPaused(false, reason: .menu)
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
    }

    private func studyClosed() {
        studyWatch?.invalidate(); studyWatch = nil
        guard studying else { return }
        studying = false
        if !closing, !session.pauseMenuVisible { host.setPaused(false, reason: .menu) }
    }

    fileprivate func restartGame() {
        session.pauseMenuVisible = false
        releaseTouch()
        host.stop()
        applyResolution()
        var error: NSString?
        watchFirstFrame()
        if !host.startTitle(titleID, error: &error) {
            ShellState.shared.message = ShellEngineMessage.failure(.vita, opening: L("Impossibile avviare il gioco PS Vita."), reason: error as String?)
            close()
        }
    }

    func close() {
        guard !closing else { return }
        closing = true
        ShellVitaSession.title = ""
        releaseTouch()
        pulseTimer?.invalidate(); tiltTimer?.invalidate(); studyWatch?.invalidate()
        thermalCap?.stop(); thermalCap = nil
        attachExternal(nil)
        for observer in observers { NotificationCenter.default.removeObserver(observer) }
        observers.removeAll()
        ShellSessionCenter.shared.end(session)
        ShellSessionExit.shared.begin(session)
        ShellVitaDev.sessionEnded()
        screenExit.afterLeaving(self) { [self] in
            if host.running { host.stop() }
            host.gameView.removeFromSuperview()
            ShellVitaLibrary.shared.refresh()
            ShellVitaSession.current = nil
            ShellSessionExit.shared.finish(session)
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
            let game = host.gameView
            game.removeFromSuperview()
            game.autoresizingMask = []
            container.addSubview(game)
            container.onLayout = { [weak self] _ in MainActor.assumeIsolated { self?.layoutExternal() } }
        }
        chrome?.model.externalPlaceholder = externalContainer != nil
        stage.alpha = externalContainer != nil ? 0 : 1
        view.setNeedsLayout()
        layoutExternal()
    }
    private func layoutExternal() {
        guard let container = externalContainer, host.gameView.superview === container else { return }
        host.gameView.frame = container.fit(aspect: Self.aspect)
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
    fileprivate var finished: Bool { closing && presentingViewController == nil && !host.running }
}

@MainActor
@Observable
final class ShellVitaSession: ShellEmulatorSession {
    static var current: ShellVitaSession?

    nonisolated(unsafe) static var title = ""
    nonisolated static var configuredResolution: Int {
        guard let host = NWVitaPlayHost.shared().handle else { return 1 }
        var snapshot = NWOfficialConfigValues()
        snapshot.struct_size = UInt32(MemoryLayout<NWOfficialConfigValues>.size)
        var message = [CChar](repeating: 0, count: 256)
        guard NWOfficialConfigGet(host, title, &snapshot, &message, message.count) == 0 else { return 1 }
        let values = withUnsafeBytes(of: snapshot.values) { Array($0.bindMemory(to: Double.self)) }
        return max(1, Int(values[Int(NWConfigResolution.rawValue)].rounded()))
    }

    static func exactGraphics(_ titleID: String) {
        guard let host = NWVitaPlayHost.shared().handle else { return }
        var changed = false
        for scope in ["", titleID] {
            var snapshot = NWOfficialConfigValues()
            snapshot.struct_size = UInt32(MemoryLayout<NWOfficialConfigValues>.size)
            var message = [CChar](repeating: 0, count: 256)
            guard NWOfficialConfigGet(host, scope, &snapshot, &message, message.count) == 0 else { continue }
            if !scope.isEmpty && snapshot.has_game_override == 0 { continue }
            let values = withUnsafeBytes(of: snapshot.values) { Array($0.bindMemory(to: Double.self)) }
            for (key, value) in [(NWConfigAsyncPipelines, 0.0), (NWConfigPrecompileShaders, 1.0)] where values[Int(key.rawValue)] != value {
                if NWOfficialConfigSet(host, scope, key, value, &message, message.count) == 0 { changed = true }
            }
        }
        if changed { NWVitaPlayHost.shared().reloadPreferences() }
    }

    static func launch(titleID: String, title: String) {
        if ShellSessionExit.shared.later({ launch(titleID: titleID, title: title) }) { return }
        let state = ShellState.shared
        NWStorageLinks.vitaCopies()
        if current == nil { NWVitaGames.sync() }
        if let previous = current {
            guard previous.controller?.finished ?? true else { return }
            current = nil
        }
        guard state.runningGame == nil, !state.stopping else {
            state.afterEndingPS2 { launch(titleID: titleID, title: title) }
            return
        }
        var error: NSString?
        guard NWVitaPlayHost.shared().prepare(&error) else {
            state.message = ShellEngineMessage.failure(.vita, opening: L("Impossibile avviare il gioco PS Vita."), reason: error as String?)
            return
        }
        let installed = NWVitaGames.location(titleID)
        guard ShellDecryptedOnly.vitaTitle(installed) else { state.message = ShellDecryptedOnly.message; return }
        exactGraphics(titleID)
        guard let host = UIApplication.shared.shellTopController else { return }
        let controller = ShellVitaGameController(titleID: titleID, title: title)
        current = controller.session
        host.present(controller, animated: true)
    }

    @ObservationIgnored fileprivate weak var controller: ShellVitaGameController?
    func graphicsPreparation() -> (prepared: Int, total: Int)? { ShellGraphicsPreparation(NWVitaPlayHost.shared().metrics()) }
    func skipGraphicsPreparation() { NWVitaPlayHost.shared().skipGraphicsPreparation() }
    func shaderWork() -> ShellShaderWork? {
        NWVitaPlayHost.shared().metrics()["pipelineSkips"].map { ShellShaderWork(stamp: $0.uint64Value) }
    }
    var titleID: String { controller?.titleID ?? "" }
    var conventionsScope: String? { titleID.isEmpty ? nil : "vita:" + titleID }
    let console = ShellConsole.vita
    let title: String
    static let supported = ShellSessionCapabilities([.snapshot, .study, .restart, .arrangePad, .controllerSettings, .consoleSettings, .padToggle])
        .union(NWVitaPlayHost.canSetSpeed ? .fastForward : [])
    let capabilities = ShellVitaSession.supported.union(NWVitaPlayHost.shared().stateRevision != nil ? [.quickSave, .quickLoad, .saveSlots] : [])
    nonisolated static func stateFiles(titleID: String) -> ShellStateFiles {
        ShellStateFiles(folder: NWStorage.states(.vita).appendingPathComponent(titleID, isDirectory: true), prefix: "slot-", suffix: ".nwvs")
    }
    static func stateFile(titleID: String, slot: Int) -> URL { stateFiles(titleID: titleID).url(slot) }
    init(controller: ShellVitaGameController, title: String) { self.controller = controller; self.title = title }

    var pauseMenuVisible = false { didSet { if pauseMenuVisible != oldValue { controller?.menuPause(pauseMenuVisible) } } }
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
        guard let id = controller?.titleID, capabilities.contains(.saveSlots) else { ready(nil); return }
        let files = Self.stateFiles(titleID: id)
        ready(ShellManualSlots(files: files,
                               save: { [weak self] slot, done in self?.writeState(slot, done) ?? done(false) },
                               load: { [weak self] slot, done in self?.readState(slot, done) ?? done(false) },
                               check: { ShellStateCheck.vita(files.url($0), titleID: id) },
                               failure: { [weak self] _ in self?.refusal ?? .unreadable },
                               usualSize: 600 << 20))
    }
    func quickSave(_ done: @escaping @MainActor (Bool) -> Void) { writeState(0, done) }
    func quickLoad(_ done: @escaping @MainActor (Bool) -> Void) {
        readState(0) { [weak self] ok in
            if !ok, let self, let refusal { tell(refusal.text, saving: false) }
            done(ok)
        }
    }
    @ObservationIgnored private var refusal: ShellStateNote?
    private func writeState(_ slot: Int, _ done: @escaping @MainActor (Bool) -> Void) {
        guard let id = controller?.titleID else { done(false); return }
        let url = Self.stateFile(titleID: id, slot: slot)
        try? FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        withStatePause { host in
            var error: NSString?
            let ok = host.saveState(url.path, error: &error)
            if !ok, let error { NSLog("PS Vita state not saved: %@", error) }
            ShellDiagnostics.stateResult = host.lastStateResult
            done(ok)
            if !ok { tell(Self.saveProblem(host.lastStateResult), saving: true) }
        }
    }
    private func readState(_ slot: Int, _ done: @escaping @MainActor (Bool) -> Void) {
        guard let id = controller?.titleID else { done(false); return }
        let url = Self.stateFile(titleID: id, slot: slot)
        guard FileManager.default.fileExists(atPath: url.path) else { done(false); return }
        withStatePause { host in
            var error: NSString?
            var incompatible: ObjCBool = false
            let ok = host.loadState(url.path, incompatible: &incompatible, error: &error)
            if !ok, let error { NSLog("PS Vita state not loaded: %@", error) }
            ShellDiagnostics.stateResult = host.lastStateResult
            refusal = ok ? nil : Self.refusal(host.lastStateResult, error as String? ?? "")
            done(ok)
        }
    }
    private static func refusal(_ result: Int, _ words: String) -> ShellStateNote {
        switch result {
        case 2: return .text(L("Non è stato possibile caricare lo stato in questo momento. Riprova tra qualche istante."))
        case 3: return .damaged
        case 4: return .text(L("Il caricamento dello stato si è interrotto. Riavvia il gioco."))
        default: return ShellStateCheck.vita(problem: words) ?? .unreadable
        }
    }
    private static func saveProblem(_ result: Int) -> String {
        switch result {
        case 2: L("Non è stato possibile salvare lo stato in questo momento. Riprova tra qualche istante.")
        case 3: L("Non è stato possibile scrivere il file dello stato.")
        case 5: L("Per questo gioco gli stati non sono ancora disponibili. Usa il salvataggio del gioco.")
        default: L("Salvataggio non riuscito.")
        }
    }
    private func tell(_ message: String, saving: Bool) {
        guard var top: UIViewController = controller else { return }
        while let next = top.presentedViewController, !next.isBeingDismissed { top = next }
        let alert = UIAlertController(title: L(saving ? "Salva stato" : "Carica stato"), message: message, preferredStyle: .alert)
        alert.addAction(UIAlertAction(title: L("OK"), style: .default))
        top.present(alert, animated: true)
    }
    private func withStatePause(_ work: (NWVitaPlayHost) -> Void) {
        let host = NWVitaPlayHost.shared()
        let wasPaused = host.paused
        if !wasPaused { host.setPaused(true, reason: .menu) }
        work(host)
        if !wasPaused && !pauseMenuVisible && !editingPad { host.setPaused(false, reason: .menu) }
    }
    func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        guard let controller else { done(nil); return }
        controller.snapshot(done)
    }
    func setFastForward(multiplier: Int, silent: Bool) { NWVitaPlayHost.shared().setSpeed(multiplier) }
    var fastForwardGame: String? { titleID.isEmpty ? nil : Self.fastForwardKey(titleID) }
    static func fastForwardKey(_ titleID: String) -> String { "vita:" + titleID }
    func study() { controller?.study() }
    func restart() { controller?.restartGame() }
    func quit() { controller?.close() }
    func readFPS() -> ShellFPSReading {
        if pauseMenuVisible || editingPad { pacingMarks.removeAll(); return .paused }
        let values = NWVitaPlayHost.shared().metrics()
        if values["paused"]?.boolValue == true { pacingMarks.removeAll(); return .paused }
        guard let fps = values["fps"]?.doubleValue, fps.isFinite else { return .unavailable }
        return .make(fps: fps, speedPercent: values["speed"]?.doubleValue, figure: .realTime, onTime: deliversOnTime(values))
    }
    private struct PacingMark { let time: CFTimeInterval; let frames, onTime, vblanks: Double }
    @ObservationIgnored private var pacingMarks: [PacingMark] = []
    private func deliversOnTime(_ values: [String: NSNumber]) -> Bool {
        guard let frames = values["guestFrames"]?.doubleValue, let onTime = values["guestOnTime"]?.doubleValue,
              let vblanks = values["guestVblanks"]?.doubleValue else { return false }
        let mark = PacingMark(time: CACurrentMediaTime(), frames: frames, onTime: onTime, vblanks: vblanks)
        if let last = pacingMarks.last, frames < last.frames || vblanks < last.vblanks || mark.time - last.time > 3 { pacingMarks.removeAll() }
        pacingMarks.append(mark)
        while pacingMarks.count > 2, mark.time - pacingMarks[1].time >= 2 { pacingMarks.removeFirst() }
        guard let first = pacingMarks.first, mark.time - first.time >= 1, frames - first.frames >= 5 else { return false }
        return onTime - first.onTime >= 0.95 * (frames - first.frames)
            && vblanks - first.vblanks >= 0.95 * 60 * (mark.time - first.time)
    }
    func sheet(_ kind: ShellSessionSheet) -> AnyView? {
        let target = controller
        switch kind {
        case .controls:
            return AnyView(NavigationStack { ShellConsoleControllerSettings(console: console) }.onDisappear { [weak target] in target?.reloadControls() })
        case .settings:
            return AnyView(ShellSettingsView.console { ShellVitaSettingsView(titleID: target?.titleID ?? "").navigationTitle("PS Vita") }
                .onDisappear { [weak target] in target?.reloadControls() })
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

@MainActor
enum ShellVitaDev {
#if NW_TOOLS_DEV_IMPORT
    private static var timer: Timer?
    private static weak var controller: ShellVitaGameController?
    private static var samples: [[String: Any]] = []
    private static var documents: URL { FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0] }

    private static var lastEnd: [String: Any] = [:]
    private static var touchTimer: Timer?
    static func start() {
        guard timer == nil else { return }
        NotificationCenter.default.addObserver(forName: NWVitaPlayHost.sessionEndedNotification, object: nil, queue: .main) { note in
            var end: [String: Any] = ["t": Date().timeIntervalSince1970]
            for (key, value) in note.userInfo ?? [:] { end["\(key)"] = "\(value)" }
            MainActor.assumeIsolated { lastEnd = end }
        }
        let arguments = ProcessInfo.processInfo.arguments
        if let index = arguments.firstIndex(of: "--nw-vita-boot"), index + 1 < arguments.count {
            let id = arguments[index + 1]
            DispatchQueue.main.asyncAfter(deadline: .now() + 3) { boot(id) }
        }
        timer = Timer.scheduledTimer(withTimeInterval: 0.5, repeats: true) { _ in MainActor.assumeIsolated { poll() } }
    }
    private static func boot(_ id: String) {
        let library = ShellVitaLibrary.shared
        library.refresh()
        let title = library.titles.first { $0.id == id }?.title ?? id
        ShellVitaSession.launch(titleID: id, title: title)
    }
    static func sessionStarted(_ controller: ShellVitaGameController) { self.controller = controller; samples.removeAll() }
    static func sessionEnded() { controller = nil }

    private static func poll() {
        let request = documents.appendingPathComponent("vita-control.request")
        if let command = try? String(contentsOf: request, encoding: .utf8) {
            try? FileManager.default.removeItem(at: request)
            run(command.trimmingCharacters(in: .whitespacesAndNewlines))
        }
        sample()
    }
    private static func touch(x: Float, y: Float, seconds: Double, rear: Bool) {
        guard let handle = NWVitaPlayHost.shared().handle else { return }
        var input = NWOfficialTouchInput()
        input.struct_size = UInt32(MemoryLayout<NWOfficialTouchInput>.size)
        let point = NWOfficialTouchPoint(id: 0, x: min(max(x, 0), 1), y: min(max(y, 0), 1), pressure: 1)
        if rear {
            input.rear_count = 1
            input.rear.0 = point
        } else {
            input.front_count = 1
            input.front.0 = point
        }
        NWOfficialVitaSubmitTouch(handle, &input)
        touchTimer?.invalidate()
        touchTimer = Timer.scheduledTimer(withTimeInterval: seconds, repeats: false) { _ in
            var none = NWOfficialTouchInput()
            none.struct_size = UInt32(MemoryLayout<NWOfficialTouchInput>.size)
            NWOfficialVitaSubmitTouch(handle, &none)
        }
    }
    private static func run(_ command: String) {
        let parts = command.split(separator: ":").map(String.init)
        guard let verb = parts.first else { return }
        let session = ShellVitaSession.current
        switch verb {
        case "boot" where parts.count > 1: boot(parts[1])
        case "press" where parts.count > 1:
            if let bits = ShellVitaButtons.named(parts[1]) { controller?.press(bits, seconds: parts.count > 2 ? Double(parts[2]) ?? 0.25 : 0.25) }
        case "stick" where parts.count > 2:
            if let x = Double(parts[1]), let y = Double(parts[2]) { controller?.tilt(x: x, y: y, seconds: parts.count > 3 ? Double(parts[3]) ?? 0.5 : 0.5) }
        case "touch" where parts.count > 2:
            if let x = Float(parts[1]), let y = Float(parts[2]) {
                touch(x: x, y: y, seconds: parts.count > 3 ? Double(parts[3]) ?? 0.2 : 0.2, rear: parts.count > 4 && parts[4] == "rear")
            }
        case "type" where parts.count > 1:
            if let field = textEntryField() {
                field.insertText(parts.dropFirst().joined(separator: ":"))
                field.sendActions(for: .editingChanged)
            }
        case "enter":
            if let field = textEntryField() { _ = field.delegate?.textFieldShouldReturn?(field) }
        case "pause": session?.pauseMenuVisible = true
        case "resume": session?.pauseMenuVisible = false
        case "quit": session?.quit()
        case "dismiss-top":
            if let top = UIApplication.shared.shellTopController, top.presentingViewController != nil, !(top is ShellVitaGameController) { top.dismiss(animated: true) }
        case "settings":
            let id = ShellVitaSession.current?.controller?.titleID ?? ""
            let sheet = UIHostingController(rootView: ShellSettingsView.console { ShellVitaSettingsView(titleID: id).navigationTitle("PS Vita") }.preferredColorScheme(.dark))
            UIApplication.shared.shellTopController?.present(sheet, animated: true)
        case "landscape", "portrait":
            let scene = UIApplication.shared.connectedScenes.first { $0.session.role == .windowApplication } as? UIWindowScene
            scene?.requestGeometryUpdate(.iOS(interfaceOrientations: verb == "landscape" ? .landscapeRight : .portrait))
        case "study": session?.study()
        case "snapshot":
            session?.snapshot { image in
                let saved = ShellSnapshots.save(image, title: "vita-dev")
                try? ShellJSON.data(["snapshot": image.map { "\(Int($0.size.width))x\(Int($0.size.height))" } ?? "nil", "saved": saved])
                    .write(to: documents.appendingPathComponent("VitaPlay-snapshot.json"))
            }
        default: break
        }
    }
    private static func textEntryField() -> UITextField? {
        func find(_ view: UIView) -> UITextField? {
            if let field = view as? UITextField, field.accessibilityIdentifier == "official-vita-text-entry" { return field }
            for child in view.subviews { if let field = find(child) { return field } }
            return nil
        }
        let scenes = UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }
        for window in scenes.flatMap(\.windows) { if let field = find(window) { return field } }
        return nil
    }
    private static var lastSample: CFTimeInterval = 0
    private static func sample() {
        let host = NWVitaPlayHost.shared()
        guard host.ready, CACurrentMediaTime() - lastSample >= 1 else { return }
        lastSample = CACurrentMediaTime()
        var point: [String: Any] = ["t": Date().timeIntervalSince1970, "running": host.running, "paused": host.paused,
                                    "session": ShellVitaSession.current != nil, "pauseMenu": ShellVitaSession.current?.pauseMenuVisible ?? false,
                                    "mainFirmware": host.mainFirmware, "fontFirmware": host.fontFirmware]
        for (key, value) in host.metrics() { point[key] = value }
        samples.append(point)
        if samples.count > 120 { samples.removeFirst(samples.count - 120) }
        let report: [String: Any] = ["title": host.runningTitleID ?? "", "latest": point, "samples": samples, "lastEnd": lastEnd]
        if let data = try? ShellJSON.data(report, options: [.prettyPrinted, .sortedKeys]) {
            try? data.write(to: documents.appendingPathComponent("VitaPlay-runtime.json"), options: .atomic)
        }
    }
#else
    static func start() {}
    static func sessionStarted(_ controller: ShellVitaGameController) {}
    static func sessionEnded() {}
#endif
}
