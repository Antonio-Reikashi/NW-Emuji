// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import GameController
import SwiftUI
import UIKit

enum ShellTurboLength: String, CaseIterable, Identifiable {
    case held, next
    var id: String { rawValue }
    var title: LocalizedStringKey { self == .held ? "Finché tieni premuto" : "Fino alla pressione successiva" }
}

enum ShellTurboOptions {
    static let enabledKey = "nw.turbo.on", intervalKey = "nw.turbo.interval", lengthKey = "nw.turbo.until"
    static let range = NW_TURBO_SHORTEST...NW_TURBO_LONGEST
    static let step = 0.01
    static let standard = 0.1
    static let changed = Notification.Name("NWTurboChanged")

    static func hundredths(_ value: Double) -> Double {
        guard value.isFinite else { return standard }
        return min(range.upperBound, max(range.lowerBound, (value * 100).rounded() / 100))
    }
    static var enabled: Bool {
        get { UserDefaults.standard.object(forKey: enabledKey) as? Bool ?? false }
        set { UserDefaults.standard.set(newValue, forKey: enabledKey); apply() }
    }
    static var interval: Double {
        get { hundredths((UserDefaults.standard.object(forKey: intervalKey) as? NSNumber)?.doubleValue ?? standard) }
        set { UserDefaults.standard.set(hundredths(newValue), forKey: intervalKey); apply() }
    }
    static var length: ShellTurboLength {
        get { ShellTurboLength(rawValue: UserDefaults.standard.string(forKey: lengthKey) ?? "") ?? .held }
        set { UserDefaults.standard.set(newValue.rawValue, forKey: lengthKey); apply() }
    }
    static func apply() {
        NWTurboConfigure(enabled, interval, length == .next)
        NotificationCenter.default.post(name: changed, object: nil)
    }

    static func parse(_ text: String) -> Double? {
        let plain = text.trimmingCharacters(in: .whitespaces).replacingOccurrences(of: ",", with: ".").replacingOccurrences(of: "٫", with: ".")
        guard let value = Double(plain.hasPrefix(".") ? "0" + plain : plain), value.isFinite, value > 0 else { return nil }
        return value
    }
    static func text(_ interval: Double) -> String { interval.formatted(.number.precision(.fractionLength(2)).grouping(.never)) }
    static func rate(_ interval: Double) -> String {
        let presses = 1 / interval
        let shown = presses >= 10 ? presses.rounded() : (presses * 10).rounded() / 10
        return shown == 1 ? L("circa 1 pressione al secondo") : L("circa %@ pressioni al secondo", shown.formatted(.number.precision(.fractionLength(0...1))))
    }
}

@MainActor
enum ShellTurbo {
    private static var observers: [NSObjectProtocol] = []

    static func start() {
        guard observers.isEmpty else { return }
        ShellTurboOptions.apply()
        for name in [UIApplication.willResignActiveNotification, UIApplication.didEnterBackgroundNotification, .GCControllerDidConnect,
                     .GCControllerDidDisconnect, ShellSessionCenter.sessionChanged] {
            observers.append(NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { _ in MainActor.assumeIsolated { stop() } })
        }
        observers.append(NotificationCenter.default.addObserver(forName: ShellTurboOptions.changed, object: nil, queue: .main) { _ in MainActor.assumeIsolated { refresh() } })
    }

    static func stop() { NWTurboStop(); refresh() }
    private static func refresh() { for line in busy.allObjects { line.refresh() } }
    fileprivate static let busy = NSHashTable<ShellTurboLine>.weakObjects()

    private static var rate = (value: 0.0, time: 0.0)
    fileprivate static func gameRate(_ now: CFTimeInterval) -> Double {
        guard now - rate.time > 0.5 else { return rate.value }
        var value = 0.0
        if let session = ShellSessionCenter.shared.current, let fps = session.readFPS().fps {
            value = session.console == .n64 ? min(fps, 20) : session.console == .ps1 ? min(fps, 30) : fps
        }
        rate = (value, now)
        return value
    }
    fileprivate static var resting: Bool {
        ShellSessionCenter.shared.current.map { $0.pauseMenuVisible || $0.editingPad } ?? false
    }
}

@MainActor
final class ShellTurboLine {
    private var state = NWTurbo()
    private var timer: Timer?
    private let changed: @MainActor () -> Void

    init(_ changed: @escaping @MainActor () -> Void) { self.changed = changed }

    var repeating: Bool { state.repeating != 0 }

    func filter(_ held: UInt64, keys: UInt64) -> UInt64 {
        guard NWTurboEnabled() || NWTurboBusy(&state) else { return held }
        let now = CACurrentMediaTime(), due = NWTurboNext(&state)
        let sent = NWTurboFilter(&state, held, keys, now, due > 0 && now >= due ? ShellTurbo.gameRate(now) : 0, 0)
        schedule(NWTurboNext(&state), now)
        if NWTurboBusy(&state) { ShellTurbo.busy.add(self) } else { ShellTurbo.busy.remove(self) }
        return sent
    }
    func filter(_ held: UInt32, keys: UInt32) -> UInt32 { UInt32(truncatingIfNeeded: filter(UInt64(held), keys: UInt64(keys))) }
    func filter(_ held: UInt16, keys: UInt16) -> UInt16 { UInt16(truncatingIfNeeded: filter(UInt64(held), keys: UInt64(keys))) }
    func filter(_ held: Set<Int>, console: ShellConsole) -> Set<Int> {
        guard NWTurboEnabled() || NWTurboBusy(&state) else { return held }
        let mine = held.intersection(console.turboKeys).reduce(UInt64(0)) { $0 | 1 << UInt64($1) }
        let sent = filter(mine, keys: mine)
        guard sent != mine else { return held }
        return held.subtracting(console.turboKeys).union(console.turboKeys.filter { sent & (1 << UInt64($0)) != 0 })
    }

    fileprivate func refresh() { changed() }
    func stop() {
        state = NWTurbo()
        schedule(0, 0)
        ShellTurbo.busy.remove(self)
    }

    private func schedule(_ next: CFTimeInterval, _ now: CFTimeInterval) {
        guard next > 0 else { timer?.invalidate(); timer = nil; return }
        let date = Date(timeIntervalSinceNow: max(0, next - now))
        if let timer, timer.isValid { timer.fireDate = date; return }
        let timer = Timer(fire: date, interval: 0, repeats: false) { [weak self] _ in
            MainActor.assumeIsolated {
                guard let self else { return }
                self.timer = nil
                if !ShellTurbo.resting { self.changed() }
            }
        }
        RunLoop.main.add(timer, forMode: .common)
        self.timer = timer
    }
}

@MainActor
final class ShellTurboController {
    private let buttons: [GCControllerButtonInput]
    private var line: ShellTurboLine?
    private var held: UInt64 = 0, sent: UInt64 = 0

    init(_ buttons: [GCControllerButtonInput]) {
        self.buttons = buttons
        line = ShellTurboLine { [weak self] in self?.update() }
        for button in buttons {
            button.pressedChangedHandler = { [weak self] _, _, _ in MainActor.assumeIsolated { self?.update() } }
        }
    }
    func end(playing: Bool = true) {
        for button in buttons { button.pressedChangedHandler = nil }
        line?.stop()
        line = nil
        guard playing else { return }
        for (index, button) in buttons.enumerated() where button.isPressed != (sent & (1 << UInt64(index)) != 0) { tell(button, button.isPressed) }
    }
    private func tell(_ button: GCControllerButtonInput, _ down: Bool) { button.valueChangedHandler?(button, down ? 1 : 0, down) }
    private func update() {
        guard let line else { return }
        let pressed = buttons.enumerated().reduce(UInt64(0)) { $1.element.isPressed ? $0 | 1 << UInt64($1.offset) : $0 }
        let now = line.filter(pressed, keys: pressed)
        let real = pressed ^ held, told = (sent & ~real) | (pressed & real)
        held = pressed
        sent = now
        let wrong = now ^ told
        guard wrong != 0 else { return }
        tell(wrong)
        if wrong & real != 0 { DispatchQueue.main.async { [weak self] in if let self, self.line != nil { self.tell(wrong & real) } } }
    }
    private func tell(_ bits: UInt64) {
        for (index, button) in buttons.enumerated() where bits & (1 << UInt64(index)) != 0 { tell(button, sent & (1 << UInt64(index)) != 0) }
    }
}

extension ShellConsole {
    var turboKeys: Set<Int> {
        var keys: [ARMSX2PadButton]
        switch self {
        case .wii, .wiiNunchuk, .wiiRemote: keys = [.cross, .R2, .square, .circle, .L1, .L2]
        case .gc: keys = faces.map(\.0) + [.L1, .R1, .R2]
        case .n64: keys = faces.map(\.0) + [.L1, .R1, .L2]
        case .wiiClassic, .ps2, .ps1, .n3ds, .nx, .wiiu, .x360, .xbox: keys = [.cross, .circle, .square, .triangle, .L1, .R1, .L2, .R2]
        default: keys = faces.map(\.0) + (shoulders ? [.L1, .R1] : [])
        }
        return Set(keys.map(\.rawValue))
    }
}

struct ShellTurboSection: View {
    @State private var enabled = ShellTurboOptions.enabled
    @State private var interval = ShellTurboOptions.interval
    @State private var length = ShellTurboOptions.length
    @State private var text = ShellTurboOptions.text(ShellTurboOptions.interval)
    @FocusState private var typing: Bool

    var body: some View {
        Section {
            Toggle("Pulsanti turbo", isOn: $enabled)
                .onChange(of: enabled) { _, on in ShellTurboOptions.enabled = on }
                .accessibilityIdentifier("nw.turbo.on")
            if enabled {
                VStack(alignment: .leading, spacing: 4) {
                    ShellValueRow { Text("Tempo tra due pressioni") } value: {
                        HStack(spacing: 4) {
                            TextField("", text: $text)
                                .keyboardType(.decimalPad).monospacedDigit().foregroundStyle(ShellPage.text)
                                .fixedSize().frame(minWidth: 30).focused($typing)
                                .accessibilityLabel("Tempo tra due pressioni")
                                .accessibilityIdentifier("nw.turbo.interval")
                            Text("s").accessibilityHidden(true)
                        }
                        .contentShape(Rectangle())
                        .onTapGesture { typing = true }
                    } accessory: {
                        Stepper("Tempo tra due pressioni", value: Binding(get: { interval }, set: { set($0); text = ShellTurboOptions.text(interval) }),
                                in: ShellTurboOptions.range, step: ShellTurboOptions.step)
                            .labelsHidden()
                    }
                    ShellCaption(Text(verbatim: ShellTurboOptions.rate(interval)))
                }
                .onSubmit { typing = false }
                .onChange(of: text) { _, new in if typing, let value = ShellTurboOptions.parse(new) { set(value) } }
                .onChange(of: typing) { _, now in if !now { text = ShellTurboOptions.text(interval) } }
                .toolbar {
                    ToolbarItemGroup(placement: .keyboard) {
                        if typing { Spacer(); Button("Fine") { typing = false } }
                    }
                }
                ShellPicker("Durata della raffica", selection: $length) { ForEach(ShellTurboLength.allCases) { Text($0.title).tag($0) } }
                    .onChange(of: length) { _, new in ShellTurboOptions.length = new }
                    .accessibilityIdentifier("nw.turbo.until")
            }
        } header: { Text("Pulsanti turbo") } footer: {
            ShellFootnote("Tieni premuto per 2 secondi un pulsante d'azione o dorsale: da lì si preme da solo a raffica. Vale per tutte le console, sullo schermo, con un controller e con la tastiera; non per pad, levette, Start e Select.",
                          "Con «Fino alla pressione successiva» la raffica continua anche quando alzi il dito: si ferma premendo di nuovo lo stesso pulsante, oppure quando apri la pausa, esci dall'app o scolleghi il controller. Puoi averne più di uno in funzione.",
                          "La velocità massima dipende dal gioco: se è più lento della tua scelta, le pressioni rallentano quanto basta perché non ne perda nessuna. Nei giochi in cui tieni premuto a lungo un pulsante, per esempio per accelerare, spegni il turbo.")
        }
    }
    private func set(_ value: Double) {
        interval = ShellTurboOptions.hundredths(value)
        ShellTurboOptions.interval = interval
    }
}
