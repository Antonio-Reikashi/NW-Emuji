// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI
import UIKit

enum ShellUpscaleMode: Int, CaseIterable, Identifiable {
    case off = 0, quality = 1, balanced = 2, performance = 3, automatic = 4
    var id: Int { rawValue }

    static func ratio(_ level: Int) -> Double {
        switch level {
        case 1: 0.75
        case 2: 0.6
        default: 0.5
        }
    }

    static func scale(level: Int, target: Int) -> Int {
        let s = ratio(level) * Double(target)
        var n = level >= 3 ? Int(s.rounded(.down)) : Int(s.rounded())
        if target > 1 && n >= target { n = target - 1 }
        return min(max(1, target), max(1, n))
    }

    static func fineScale(level: Int, target: Int) -> Double {
        max(0.5, (ratio(level) * Double(target) * 8).rounded() / 8)
    }
}

struct ShellUpscaleTarget {
    let key: String
    let live: Bool
    var fine = false
    let target: () -> Int

    func drawn(level: Int) -> Double {
        fine ? ShellUpscaleMode.fineScale(level: level, target: target()) : Double(ShellUpscaleMode.scale(level: level, target: target()))
    }
    var modes: [ShellUpscaleMode] { live ? ShellUpscaleMode.allCases : ShellUpscaleMode.allCases.filter { $0 != .automatic } }
}

enum ShellUpscale {
    private static let vitaEngine = dlsym(UnsafeMutableRawPointer(bitPattern: -2), "NWOfficialVitaSetSessionResolution") != nil

    static func target(_ console: ShellConsole) -> ShellUpscaleTarget? {
        switch console {
        case .ps2:
            return ShellUpscaleTarget(key: "nw.ps2.emujiUpscale", live: true) {
                let game = ARMSX2Bridge.currentGameISOName()
                let global = ARMSX2Bridge.getINIFloat("EmuCore/GS", key: "upscale_multiplier", defaultValue: 1)
                let value = game == nil || game == "BIOS" ? global
                    : ARMSX2Bridge.getPerGameINIFloat("EmuCore/GS", key: "upscale_multiplier", defaultValue: global, forISO: game!)
                return max(1, Int(value.rounded()))
            }
        case .psp:
            return ShellUpscaleTarget(key: "nw.psp.emujiUpscale", live: true) {
                let value = (NWPSPConfigValues()["internalResolution"])?.intValue ?? 2
                guard value <= 0 else { return value }
                let bounds = UIScreen.main.nativeBounds
                return max(1, Int((max(bounds.width, bounds.height) / 480).rounded(.up)))
            }
#if NW_UNIFIED_COLLECTION && NW_EXPERIMENTAL_ENGINE_SLICES
        case .n3ds:
            return ShellUpscaleTarget(key: "nw.3ds.emujiUpscale", live: true) {
                NW3DSGraphicsPreferences.validScale(UserDefaults.standard.integer(forKey: NW3DSGraphicsPreferences.resolutionKey))
            }
#endif
#if NW_DOLPHIN
        case .gc, .wii, .wiiNunchuk, .wiiClassic, .wiiRemote:
            return ShellUpscaleTarget(key: "nw.gc.emujiUpscale", live: true) { ShellGCHost.resolution }
#endif
        case .vita:
            guard vitaEngine else { return nil }
            return ShellUpscaleTarget(key: "nw.vita.emujiUpscale", live: false, fine: true) { ShellVitaSession.configuredResolution }
        case .nx:
            return ShellUpscaleTarget(key: ShellSwitchHost.upscaleKey, live: false) { 1 }
        default:
            return nil
        }
    }

    static func supports(_ console: ShellConsole) -> Bool { target(console) != nil || console.microsoft }

    static func mode(_ console: ShellConsole) -> ShellUpscaleMode {
        guard let target = target(console) else { return .off }
        return ShellUpscaleMode(rawValue: UserDefaults.standard.integer(forKey: target.key)) ?? .off
    }

    @MainActor static func setMode(_ mode: ShellUpscaleMode, for console: ShellConsole) {
        guard let target = target(console) else { return }
        UserDefaults.standard.set(mode.rawValue, forKey: target.key)
        ShellUpscaleGovernor.shared.settingsChanged(console)
    }

    nonisolated(unsafe) static var autoLevel: (key: String, level: Int)?

    static func level(_ console: ShellConsole) -> Int {
        guard let target = target(console) else { return 0 }
        let mode = mode(console)
        guard mode == .automatic else { return mode.rawValue }
        if let auto = autoLevel, auto.key == target.key { return auto.level }
        return 1
    }

    static func scale(_ console: ShellConsole) -> Int? {
        guard let target = target(console) else { return nil }
        let level = level(console)
        return level == 0 ? nil : ShellUpscaleMode.scale(level: level, target: target.target())
    }

    static func fineScale(_ console: ShellConsole) -> Double? {
        guard let target = target(console) else { return nil }
        let level = level(console)
        return level == 0 ? nil : target.drawn(level: level)
    }
}

enum ShellUpscaleSaving {
    static func share(drawn: Double, chosen: Double) -> Double { chosen > 0 ? max(0, 1 - (drawn * drawn) / (chosen * chosen)) : 0 }
    private static func percent(_ share: Double) -> String { share.formatted(.percent.precision(.fractionLength(0))) }
    static func text(low: Double, high: Double) -> Text {
        if high < 0.01 { return Text("Il gioco è già alla risoluzione più bassa. Emuji-Upscale può rendere l’immagine più nitida, ma il dispositivo non lavora di meno.") }
        if high - low > 0.01 { return Text("Pixel da disegnare: da \(percent(low)) a \(percent(high)) circa in meno.") }
        return Text("Pixel da disegnare: circa \(percent(high)) in meno.")
    }
}

@MainActor
final class ShellUpscaleGovernor {
    static let shared = ShellUpscaleGovernor()
    private var started = false
    private var timer: Timer?
    private var running: ShellConsole?
    private var busySeconds = 0
    private var calmSince: Date?
    private var calmNeeded: TimeInterval = 15
    private var raisedAt: Date?
    private var changedAt = Date.distantPast
    private var ticks = 0
    private var absentTicks = 0
    private var applied: (key: String, scale: Int?)?

    static func start() { shared.begin() }

    private func begin() {
        guard !started else { return }
        started = true
#if NW_TOOLS_DEV_IMPORT
        if ProcessInfo.processInfo.arguments.contains("--nw-upscale-log") {
            NWEmujiUpscale.logging = true
            NWEmujiUpscale.startGPUMeter()
        }
#endif
        follow()
        tick()
    }

    private func follow() {
        let playing = withObservationTracking {
            ShellSessionCenter.shared.current != nil
        } onChange: {
            DispatchQueue.main.async { MainActor.assumeIsolated { ShellUpscaleGovernor.shared.follow() } }
        }
        if playing, timer == nil { timer = ShellPulse.timer(every: 1) { ShellUpscaleGovernor.shared.tick() } }
    }

    func settingsChanged(_ console: ShellConsole) {
        guard let running, ShellUpscale.target(running)?.key == ShellUpscale.target(console)?.key else { return }
        restartLevel(running)
        apply(running)
        tick()
    }

    private func restartLevel(_ console: ShellConsole) {
        busySeconds = 0
        calmSince = nil
        calmNeeded = 15
        raisedAt = nil
        if let target = ShellUpscale.target(console) { ShellUpscale.autoLevel = (target.key, 1) }
    }

    private func tick() {
        let session = ShellSessionCenter.shared.current
        let console = session?.console
        func key(_ console: ShellConsole?) -> String? { console.flatMap { ShellUpscale.target($0)?.key } }
        if console == nil, running != nil {
            absentTicks += 1
            if absentTicks < 5 { return }
        }
        absentTicks = 0
        if console == nil { timer?.invalidate(); timer = nil }
        if key(console) != key(running) || (console == nil) != (running == nil) {
            running = console
            ShellUpscale.autoLevel = nil
            ticks = 0
            applied = nil
            if let console { restartLevel(console); apply(console) }
        }
        ticks += 1
        if console == .ps2, ticks % 10 == 0, ShellUpscale.mode(.ps2) != .off { apply(.ps2, force: true) }
        let mode = console.map(ShellUpscale.mode) ?? .off
        let active = mode != .off
        if NWEmujiUpscale.active != active { NWEmujiUpscale.active = active }
        guard let session, let console, mode == .automatic, ShellUpscale.target(console)?.live == true else { return }
        NWEmujiUpscale.startGPUMeter()
        if session.pauseMenuVisible || session.editingPad { calmSince = nil; busySeconds = 0; return }
        evaluate(console)
    }

    private func evaluate(_ console: ShellConsole) {
        guard let target = ShellUpscale.target(console) else { return }
        let now = Date()
        let busy = NWEmujiUpscale.gpuBusyShare()
        let state = ShellThermal.shared.state
        let hot = state == .serious || state == .critical
        let level = ShellUpscale.level(console)
        busySeconds = busy > 0.85 ? busySeconds + 1 : 0
        if (hot || busySeconds >= 3) && level < 3 {
            guard now.timeIntervalSince(changedAt) >= 3 else { return }
            if let raisedAt, now.timeIntervalSince(raisedAt) < 30 { calmNeeded = min(120, calmNeeded * 2) }
            set(level + 1, target: target, console: console, now: now)
            busySeconds = 0
        } else if !hot && busy >= 0 && busy < 0.55 && level > 1 {
            let since = calmSince ?? now
            calmSince = since
            if now.timeIntervalSince(since) >= calmNeeded {
                set(level - 1, target: target, console: console, now: now)
                raisedAt = now
            }
        } else {
            calmSince = nil
        }
    }

    private func set(_ level: Int, target: ShellUpscaleTarget, console: ShellConsole, now: Date) {
        ShellUpscale.autoLevel = (target.key, level)
        changedAt = now
        calmSince = nil
        apply(console)
    }

    private static let pspSetResolution: (@convention(c) (Int32) -> Void)? = {
        guard let symbol = dlsym(UnsafeMutableRawPointer(bitPattern: -2), "NWPSPSetUpscaleResolution") else { return nil }
        return unsafeBitCast(symbol, to: (@convention(c) (Int32) -> Void).self)
    }()

    private func apply(_ console: ShellConsole, force: Bool = false) {
        guard let target = ShellUpscale.target(console) else { return }
        let scale = ShellUpscale.scale(console)
        if !force, let applied, applied.key == target.key, applied.scale == scale { return }
        applied = (target.key, scale)
        switch console {
        case .ps2:
            ARMSX2Bridge.setSessionUpscale(Float(ShellUpscale.scale(.ps2) ?? 0))
        case .psp:
            Self.pspSetResolution?(Int32(ShellUpscale.scale(.psp) ?? 0))
#if NW_UNIFIED_COLLECTION && NW_EXPERIMENTAL_ENGINE_SLICES
        case .n3ds:
            (ShellSessionCenter.shared.current as? Shell3DSSession)?.refreshGraphics()
#endif
#if NW_DOLPHIN
        case .gc, .wii, .wiiNunchuk, .wiiClassic, .wiiRemote:
            ShellGCHost.applySettings()
#endif
        default:
            break
        }
    }
}

struct ShellUpscaleRows: View {
    let console: ShellConsole
    @State private var mode: ShellUpscaleMode = .off

    @MainActor static func caption(_ mode: ShellUpscaleMode) -> LocalizedStringKey {
        switch mode {
        case .off where ShellStatusStrip.shown: "Emuji-Upscale alleggerisce il dispositivo: il gioco viene disegnato più piccolo, poi l’immagine viene ingrandita e resa più nitida. Attivalo se un gioco va a scatti o il dispositivo scalda. Aiuta quando la GPU, indicata sullo schermo durante il gioco, è vicina al 100%. Se è bassa, la velocità non cambia."
        case .off: "Emuji-Upscale alleggerisce il dispositivo: il gioco viene disegnato più piccolo, poi l’immagine viene ingrandita e resa più nitida. Attivalo se un gioco va a scatti o il dispositivo scalda. Se il rallentamento non dipende dalla grafica, la velocità non cambia."
        case .quality: "È il modo che cambia meno l’immagine. Il dispositivo lavora un po’ meno. I dettagli più piccoli possono sembrare leggermente sfocati. Parti da qui."
        case .balanced: "Una via di mezzo. Il dispositivo lavora meno che con Qualità, ma le scritte piccole e i dettagli lontani sono meno definiti. Sceglilo se con Qualità il dispositivo scalda ancora."
        case .performance: "Alleggerisce il dispositivo il più possibile. Usalo per i giochi che vanno a scatti o quando il dispositivo è molto caldo. In cambio l’immagine è meno definita e le scritte piccole possono essere difficili da leggere."
        case .automatic: "Sceglie l’app mentre giochi. Se il dispositivo scalda o la grafica fatica, l’immagine diventa meno definita. Quando torna tutto tranquillo, migliora di nuovo. Il cambio si può notare."
        }
    }

    private var saving: Text? {
        guard let target = ShellUpscale.target(console), mode != .off else { return nil }
        let chosen = Double(target.target())
        func share(_ level: Int) -> Double { ShellUpscaleSaving.share(drawn: target.drawn(level: level), chosen: chosen) }
        let levels = mode == .automatic ? 1...3 : mode.rawValue...mode.rawValue
        return ShellUpscaleSaving.text(low: share(levels.lowerBound), high: share(levels.upperBound))
    }

    private var shownCaption: LocalizedStringKey? {
        guard mode != .off, mode != .automatic, let target = ShellUpscale.target(console) else { return Self.caption(mode) }
        if target.drawn(level: mode.rawValue) >= Double(target.target()) { return nil }
        return Self.caption(allSame ? .performance : mode)
    }

    private func repeats(_ mode: ShellUpscaleMode) -> Bool {
        guard let target = ShellUpscale.target(console) else { return false }
        switch mode {
        case .off, .quality: return false
        case .balanced, .performance: return target.drawn(level: mode.rawValue) == target.drawn(level: mode.rawValue - 1)
        case .automatic: return target.drawn(level: 1) == target.drawn(level: 3)
        }
    }

    private var allSame: Bool {
        guard let target = ShellUpscale.target(console), mode != .off else { return false }
        return target.drawn(level: 1) == target.drawn(level: 3) && target.drawn(level: 1) < Double(target.target())
    }

    private func label(_ mode: ShellUpscaleMode) -> LocalizedStringKey {
        switch mode {
        case .off: "Spento"
        case .quality: "Qualità"
        case .balanced: "Bilanciato"
        case .performance: "Prestazioni"
        case .automatic: "Automatico"
        }
    }

    var body: some View {
        ShellPicker(selection: Binding(get: { mode }, set: { mode = $0; ShellUpscale.setMode($0, for: console) })) {
            ForEach(ShellUpscale.target(console)?.modes ?? [.off]) { Text(label($0)).tag($0).selectionDisabled(repeats($0)) }
        } label: {
            Label { Text(verbatim: "Emuji-Upscale") } icon: { Image(systemName: "arrow.up.left.and.arrow.down.right") }
        } note: {
            if let shownCaption { ShellCaption(shownCaption) }
            if let saving { ShellCaption(saving.fontWeight(.medium)) }
            if allSame { ShellCaption("Con la risoluzione scelta, Qualità, Bilanciato e Prestazioni danno lo stesso risultato.") }
            if mode != .off, ShellUpscale.target(console)?.live == false { ShellCaption("La risoluzione cambia dal prossimo avvio del gioco.") }
        }
        .accessibilityIdentifier("nw.upscale.mode")
        .padding(.vertical, 2)
        .onAppear { mode = ShellUpscale.mode(console) }
    }
}

struct ShellUpscaleSheet: View {
    let console: ShellConsole
    var body: some View {
        ShellSheetFrame(title: "Emuji-Upscale") {
            ShellForm { Section { ShellUpscaleRows(console: console) } }
        }
    }
}
