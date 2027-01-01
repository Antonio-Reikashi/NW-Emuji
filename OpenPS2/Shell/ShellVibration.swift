// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CoreHaptics
import GameController
import SwiftUI
import UIKit

enum ShellVibrationLevel: Int, CaseIterable, Identifiable {
    case off, light, medium, strong
    var id: Int { rawValue }
    var title: LocalizedStringKey {
        switch self {
        case .off: "Disattivata"
        case .light: "Leggera"
        case .medium: "Media"
        case .strong: "Forte"
        }
    }
}

struct ShellKeyVibration {
    let options: ShellConsoleOptions
    init(_ console: ShellConsole) { options = ShellConsoleOptions(console: console) }

    var level: ShellVibrationLevel {
        get {
            if let stored = UserDefaults.standard.object(forKey: options.key("hapticsLevel")) as? Int, let level = ShellVibrationLevel(rawValue: stored) { return level }
            return options.flag("haptics", false) ? .medium : .off
        }
        nonmutating set {
            UserDefaults.standard.set(newValue.rawValue, forKey: options.key("hapticsLevel"))
            UserDefaults.standard.set(newValue != .off, forKey: options.key("haptics"))
        }
    }
}

@MainActor
enum ShellKeyTap {
    static var general: ShellVibrationLevel { ShellKeyVibration(.ps2).level }
    static var current: ShellVibrationLevel { ShellSessionCenter.shared.current.map { ShellKeyVibration($0.console).level } ?? general }
    private static let soft = UIImpactFeedbackGenerator(style: .light), firm = UIImpactFeedbackGenerator(style: .medium)
    static func play(_ level: ShellVibrationLevel, _ intensity: CGFloat) {
        switch level {
        case .off: break
        case .light: soft.impactOccurred(intensity: intensity * 0.5)
        case .medium: soft.impactOccurred(intensity: intensity)
        case .strong: firm.impactOccurred(intensity: min(1, intensity * 1.6))
        }
    }
}

struct ShellRumbleOptions {
    static let consoles: [ShellConsole] = [.ps2, .x360, .xbox, .wiiu]
    static let controllerRange = 0.1...2.0
    let console: ShellConsole
    private var key: String { "nw.rumble." + console.rawValue }
    private var defaults: UserDefaults { .standard }

    @MainActor var controller: Double {
        get {
            if console == .ps2 { return Double(ARMSX2Bridge.getINIFloat("ARMSX2iOS/UI", key: "GameRumbleStrength", defaultValue: 0)) }
            return (defaults.object(forKey: key + ".controller") as? NSNumber)?.doubleValue ?? 0
        }
        nonmutating set {
            if console == .ps2 { ShellINI.float("ARMSX2iOS/UI", "GameRumbleStrength", 0).wrappedValue = Float(newValue) }
            else { defaults.set(newValue, forKey: key + ".controller") }
        }
    }
    @MainActor static func settleEarlierDefaults() {
        let done = "nw.rumble.settled"
        guard !UserDefaults.standard.bool(forKey: done) else { return }
        for (key, old) in [("GameRumbleStrength", Float(1)), ("PhoneRumbleStrength", 0.25)]
        where abs(ARMSX2Bridge.getINIFloat("ARMSX2iOS/UI", key: key, defaultValue: 0) - old) < 0.001 {
            ShellINI.float("ARMSX2iOS/UI", key, 0).wrappedValue = 0
        }
        UserDefaults.standard.set(true, forKey: done)
    }
    private static let phoneStrengths: [ShellVibrationLevel: Float] = [.off: 0, .light: 0.12, .medium: 0.25, .strong: 0.6]
    static func phoneStrength(_ level: ShellVibrationLevel) -> Float { phoneStrengths[level] ?? 0 }
    @MainActor var phone: ShellVibrationLevel {
        get {
            if console == .ps2 {
                let value = ARMSX2Bridge.getINIFloat("ARMSX2iOS/UI", key: "PhoneRumbleStrength", defaultValue: 0)
                return ShellVibrationLevel.allCases.min { abs(Self.phoneStrength($0) - value) < abs(Self.phoneStrength($1) - value) } ?? .off
            }
            return (defaults.object(forKey: key + ".phone") as? Int).flatMap(ShellVibrationLevel.init) ?? .off
        }
        nonmutating set {
            if console == .ps2 { ShellINI.float("ARMSX2iOS/UI", "PhoneRumbleStrength", 0).wrappedValue = Self.phoneStrength(newValue) }
            else { defaults.set(newValue.rawValue, forKey: key + ".phone") }
        }
    }
#if NW_TOOLS_DEV_IMPORT && targetEnvironment(simulator)
    @MainActor static let phoneCanVibrate = UIDevice.current.userInterfaceIdiom == .phone
#else
    @MainActor static let phoneCanVibrate = CHHapticEngine.capabilitiesForHardware().supportsHaptics
#endif
    @MainActor static var rumblingController: GCController? { GCController.controllers().first { $0.haptics != nil && $0.extendedGamepad != nil } }
}

@MainActor
final class ShellGameRumble {
    static let shared = ShellGameRumble()
    typealias Motors = (large: Float, small: Float)

    private weak var session: (any ShellEmulatorSession)?
    private var timer: Timer?
    private var last: Motors = (0, 0)
    private var controller: (pad: GCController, engine: CHHapticEngine, player: CHHapticAdvancedPatternPlayer)?
    private var failed: ObjectIdentifier?
    private var strength = 0.0, phone = ShellVibrationLevel.off
    private var test: Task<Void, Never>?

    private init() {
        for name in [UIApplication.willResignActiveNotification, UIApplication.didEnterBackgroundNotification] {
            NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { _ in
                MainActor.assumeIsolated { ShellGameRumble.shared.silence() }
            }
        }
    }

    func begin(_ session: any ShellEmulatorSession) { self.session = session; refresh() }
    func end() { session = nil; refresh() }

    func refresh() {
        timer?.invalidate(); timer = nil
        silence()
        guard let session, session.console != .ps2, ShellRumbleOptions.consoles.contains(session.console) else { return }
        let options = ShellRumbleOptions(console: session.console)
        strength = options.controller
        phone = ShellRumbleOptions.phoneCanVibrate ? options.phone : .off
        guard strength > 0 || phone != .off else { return }
        let timer = Timer(timeInterval: 1.0 / 30, repeats: true) { _ in MainActor.assumeIsolated { ShellGameRumble.shared.tick() } }
        timer.tolerance = 0.01
        RunLoop.main.add(timer, forMode: .common)
        self.timer = timer
    }

    private func tick() {
        let motors = session?.motors ?? (0, 0)
        guard abs(motors.large - last.large) > 0.01 || abs(motors.small - last.small) > 0.01 else { return }
        last = motors
        play(motors, strength: strength, phone: phone)
    }

    func silence() {
        test?.cancel(); test = nil
        last = (0, 0)
        ARMSX2Bridge.stopGameRumble()
        if let controller {
            try? controller.player.stop(atTime: CHHapticTimeImmediate)
            controller.engine.stop()
        }
        controller = nil
        failed = nil
    }

    private func play(_ motors: Motors, strength: Double, phone: ShellVibrationLevel) {
        if let pad = ShellRumbleOptions.rumblingController {
            guard strength > 0, let player = player(pad) else { return }
            let level = min(1, max(motors.large, motors.small * 0.75) * Float(strength))
            let sharpness = motors.large >= motors.small ? Float(0.2) : 0.8
            try? player.sendParameters([CHHapticDynamicParameter(parameterID: .hapticIntensityControl, value: level, relativeTime: 0),
                                        CHHapticDynamicParameter(parameterID: .hapticSharpnessControl, value: sharpness - 0.5, relativeTime: 0)],
                                       atTime: CHHapticTimeImmediate)
        } else if phone != .off {
            ARMSX2Bridge.setDeviceRumble(large: motors.large, small: motors.small, strength: ShellRumbleOptions.phoneStrength(phone))
        }
    }

    private func player(_ pad: GCController) -> CHHapticAdvancedPatternPlayer? {
        if let controller, controller.pad === pad { return controller.player }
        guard failed != ObjectIdentifier(pad) else { return nil }
        do {
            guard let engine = pad.haptics?.createEngine(withLocality: .default) else { failed = ObjectIdentifier(pad); return nil }
            engine.playsHapticsOnly = true
            Self.watch(engine)
            try engine.start()
            let event = CHHapticEvent(eventType: .hapticContinuous, parameters: [CHHapticEventParameter(parameterID: .hapticIntensity, value: 1),
                                                                                 CHHapticEventParameter(parameterID: .hapticSharpness, value: 0.5)], relativeTime: 0, duration: 1)
            let silent = CHHapticDynamicParameter(parameterID: .hapticIntensityControl, value: 0, relativeTime: 0)
            let player = try engine.makeAdvancedPlayer(with: CHHapticPattern(events: [event], parameters: [silent]))
            player.loopEnabled = true
            player.loopEnd = 1
            try player.start(atTime: CHHapticTimeImmediate)
            controller = (pad, engine, player)
            return player
        } catch { failed = ObjectIdentifier(pad); return nil }
    }
    nonisolated private static func watch(_ engine: CHHapticEngine) {
        let gone: @Sendable () -> Void = { DispatchQueue.main.async { MainActor.assumeIsolated { ShellGameRumble.shared.controller = nil } } }
        engine.stoppedHandler = { _ in gone() }
        engine.resetHandler = { gone() }
    }

    func tryOut(_ console: ShellConsole) {
        silence()
        if console == .ps2 { ARMSX2Bridge.testControllerRumble(); return }
        let options = ShellRumbleOptions(console: console), strength = options.controller, phone = options.phone
        test = Task { @MainActor in
            for (motors, seconds) in [((0.4, 0), 0.25), ((1, 0), 0.45), ((0, 1), 0.3)] as [(Motors, Double)] {
                play(motors, strength: strength, phone: phone)
                try? await Task.sleep(for: .seconds(seconds))
                if Task.isCancelled { return }
            }
            silence()
        }
    }
}

struct ShellVibrationSection: View {
    let console: ShellConsole
    @State private var keys: ShellVibrationLevel
    @State private var controller: Double
    @State private var phone: ShellVibrationLevel

    init(console: ShellConsole) {
        self.console = console
        _keys = State(initialValue: ShellKeyVibration(console).level)
        _controller = State(initialValue: ShellRumbleOptions(console: console).controller)
        _phone = State(initialValue: ShellRumbleOptions(console: console).phone)
    }
    private var rumbles: Bool { ShellRumbleOptions.consoles.contains(console) }
    private var hasPhone: Bool { ShellRumbleOptions.phoneCanVibrate && !ShellPlatform.isMac }
    private var general: Bool { console == .ps2 }
    private var hasKeys: Bool { hasPhone || (general && ShellRumbleOptions.rumblingController != nil) }

    var body: some View {
        if rumbles || hasKeys {
            Section {
                if hasKeys {
                    levels("Tasti a schermo", $keys).accessibilityIdentifier("nw.vibration.keys")
                        .onChange(of: keys) { _, level in ShellKeyVibration(console).level = level; ShellKeyTap.play(level, 0.55) }
                }
                if rumbles {
                    Toggle("Gioco sul controller", isOn: Binding(get: { controller > 0 }, set: { set($0 ? 1 : 0) }))
                        .accessibilityIdentifier("nw.vibration.controller")
                    if controller > 0 {
                        ShellSliderRow("Intensità", value: "\(Int((controller * 100).rounded()))%", position: Binding(get: { controller }, set: set),
                                       in: ShellRumbleOptions.controllerRange, step: 0.1)
                    }
                    if hasPhone {
                        levels("Gioco sull'iPhone, senza controller", $phone).accessibilityIdentifier("nw.vibration.phone")
                            .onChange(of: phone) { _, level in ShellRumbleOptions(console: console).phone = level; ShellGameRumble.shared.refresh() }
                    }
                    Button("Prova la vibrazione") { ShellGameRumble.shared.tryOut(console) }
                        .disabled(controller <= 0 && phone == .off)
                        .accessibilityIdentifier("nw.vibration.try")
                }
            } header: { Text("Vibrazione") } footer: {
                ShellFootnote(general ? "Niente vibra finché non lo attivi qui. «Tasti a schermo» vale anche per la libreria e lo studio; la vibrazione del gioco si ferma in pausa e quando esci dall'app."
                                      : rumbles ? "Niente vibra finché non lo attivi qui. La vibrazione del gioco si ferma in pausa e quando esci dall'app."
                                      : "Niente vibra finché non lo attivi qui.")
            }
            .onDisappear { ShellGameRumble.shared.silence() }
        }
    }
    private func set(_ value: Double) {
        controller = value
        ShellRumbleOptions(console: console).controller = value
        ShellGameRumble.shared.refresh()
    }
    private func levels(_ title: LocalizedStringKey, _ value: Binding<ShellVibrationLevel>) -> some View {
        ShellPicker(title, selection: value) { ForEach(ShellVibrationLevel.allCases) { Text($0.title).tag($0) } }
    }
}
