// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit

enum ShellFastForwardMode: String, CaseIterable, Identifiable {
    case hold, toggle
    var id: String { rawValue }
    var title: LocalizedStringKey { self == .hold ? "Tieni premuto" : "Attiva/disattiva" }
}

enum ShellFastForwardOptions {
    static let speedKey = "nw.fastforward.speed", barKey = "nw.fastforward.bar", pauseKey = "nw.fastforward.pause", gamesKey = "nw.fastforward.games"
    static let oldSpeedKey = "nw.shell.fastForward"
    static let range = 2...10
    static let standard = 3
    static let presets = [2, 3, 4, 5]

    private static var defaults: UserDefaults { .standard }
    private static func whole(_ value: Any?, dividedBy unit: Double = 1) -> Int? {
        guard let number = (value as? NSNumber)?.doubleValue, number.isFinite, number > 0 else { return nil }
        return min(range.upperBound, max(range.lowerBound, Int((number / unit).rounded())))
    }

    static var speed: Int {
        get { whole(defaults.object(forKey: speedKey)) ?? whole(defaults.object(forKey: oldSpeedKey), dividedBy: 100) ?? standard }
        set { defaults.set(whole(newValue) ?? standard, forKey: speedKey); defaults.removeObject(forKey: oldSpeedKey) }
    }
    static var bar: ShellFastForwardMode {
        get { ShellFastForwardMode(rawValue: defaults.string(forKey: barKey) ?? "") ?? .hold }
        set { defaults.set(newValue.rawValue, forKey: barKey) }
    }
    static var pause: ShellFastForwardMode {
        get { ShellFastForwardMode(rawValue: defaults.string(forKey: pauseKey) ?? "") ?? .toggle }
        set { defaults.set(newValue.rawValue, forKey: pauseKey) }
    }
    static func speed(of game: String) -> Int? { whole((defaults.dictionary(forKey: gamesKey) ?? [:])[game]) }
    static func rename(_ old: String, to new: String) {
        guard let speed = speed(of: old) else { return }
        setSpeed(speed, of: new)
        setSpeed(nil, of: old)
    }
    static func setSpeed(_ speed: Int?, of game: String) {
        var games = defaults.dictionary(forKey: gamesKey) ?? [:]
        games[game] = speed
        if games.isEmpty { defaults.removeObject(forKey: gamesKey) } else { defaults.set(games, forKey: gamesKey) }
    }
}

@MainActor
@Observable
final class ShellFastForward {
    static let shared = ShellFastForward()

    private(set) var active = false
    private(set) var armed = false
    private(set) var peeking = false
    @ObservationIgnored weak var bootIntro: UIView?
    var introPlaying: Bool { bootIntro?.window != nil }
    @ObservationIgnored private var held = false
    @ObservationIgnored private weak var session: (any ShellEmulatorSession)?
    @ObservationIgnored private var observers: [NSObjectProtocol] = []
    @ObservationIgnored private var buttons = 0

    var raisesFrameRate: Bool { active || CACurrentMediaTime() - endedAt < 2.5 }
    @ObservationIgnored private var endedAt: CFTimeInterval = -60

    @ObservationIgnored var frameGenSuspended: ((Bool) -> Void)?

    private init() {
        frameGenSuspended = { NWFrameGenMeter.setSuspended($0) }
        for name in [UIApplication.willResignActiveNotification, UIApplication.didEnterBackgroundNotification] {
            observers.append(NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { _ in
                MainActor.assumeIsolated { ShellFastForward.shared.stop() }
            })
        }
    }

    static func speed(_ session: any ShellEmulatorSession) -> Int {
        session.fastForwardGame.flatMap(ShellFastForwardOptions.speed(of:)) ?? ShellFastForwardOptions.speed
    }

    static func available(_ session: any ShellEmulatorSession) -> Bool {
        guard session.capabilities.contains(.fastForward), !session.pauseMenuVisible, !session.editingPad,
              session.graphicsPreparation() == nil, !shared.introPlaying else { return false }
        if session === ShellPS2Session.shared {
            let state = ShellState.shared
            return state.screen == .playing && !state.introShowing && state.pictureShown && !state.restoringState
        }
        return true
    }

    private func start(_ session: any ShellEmulatorSession, held: Bool) {
        guard !active, Self.available(session) else { return }
        active = true
        self.held = held
        self.session = session
        frameGenSuspended?(true)
        session.setFastForward(multiplier: Self.speed(session), silent: held)
    }

    func stop() {
        armed = false
        guard active else { return }
        active = false
        endedAt = CACurrentMediaTime()
        held = false
        let session = self.session
        self.session = nil
        session?.setFastForward(multiplier: 1, silent: false)
        frameGenSuspended?(false)
        if peeking { peeking = false; session?.pauseMenuVisible = true }
    }

    func press(_ session: any ShellEmulatorSession) {
        let before = active
        if ShellFastForwardOptions.bar == .toggle {
            if active { stop() } else { start(session, held: false) }
        } else if active, !held {
            stop()
        } else {
            start(session, held: true)
        }
        if active != before { ShellKeyTap.play(ShellKeyVibration(session.console).level, 0.8) }
    }
    func lift() { if active, held { stop() } }

    func buttonShown() { buttons += 1 }
    func buttonHidden() {
        buttons -= 1
        lift()
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.8) { [weak self] in
            guard let self, self.active, self.buttons <= 0, !self.peeking else { return }
            self.stop()
        }
    }

    func toggleFromPause() { armed.toggle() }
    func pauseOpened() { if !peeking { lift(); if active { stop() } } }
    func pauseClosed(_ session: any ShellEmulatorSession) {
        guard armed, !peeking, ShellSessionCenter.shared.current === session, Self.available(session) else { return }
        armed = false
        start(session, held: false)
    }
    func peek(_ session: any ShellEmulatorSession) {
        guard !active, !peeking, session.pauseMenuVisible, session.capabilities.contains(.fastForward) else { return }
        peeking = true
        session.pauseMenuVisible = false
        start(session, held: true)
        if !active { peeking = false; session.pauseMenuVisible = true }
    }

    func end(_ session: any ShellEmulatorSession) {
        if peeking { peeking = false }
        if self.session == nil || self.session === session { stop() }
    }
}

struct ShellFastForwardButton: View {
    let session: any ShellEmulatorSession
    var size: CGFloat = 36
    var plain = false
    @State private var fast = ShellFastForward.shared
    @GestureState private var pressing = false

    var body: some View {
        let active = fast.active
        Image(systemName: "forward.fill")
            .font(.system(size: size * 0.38, weight: .semibold))
            .foregroundStyle(active ? ShellTheme.onGold : ShellTheme.ink)
            .frame(width: size, height: size)
            .background {
                if active {
                    Circle().fill(ShellTheme.gold.opacity(plain ? 0.85 : 0.92))
                        .overlay(Circle().strokeBorder(Color.white.opacity(0.35), lineWidth: 1))
                        .shadow(color: ShellTheme.gold.opacity(0.5), radius: 6)
                } else if !plain {
                    ShellSilkCircle()
                }
            }
            .contentShape(Circle())
            .gesture(DragGesture(minimumDistance: 0).updating($pressing) { _, state, _ in state = true })
            .onChange(of: pressing) { _, now in now ? fast.press(session) : fast.lift() }
            .onAppear { fast.buttonShown() }
            .onDisappear { fast.buttonHidden() }
            .animation(.easeOut(duration: 0.08), value: active)
            .accessibilityElement(children: .ignore)
            .accessibilityAddTraits(active ? [.isButton, .isSelected] : .isButton)
            .accessibilityLabel("Avanti veloce")
            .accessibilityValue(Text(verbatim: "\(ShellFastForward.speed(session))×"))
            .accessibilityHint(ShellFastForwardOptions.bar == .hold ? Text("Tieni premuto per far correre il gioco; rilascia per tornare alla velocità normale.")
                                                                    : Text("Tocca per far correre il gioco; tocca ancora per tornare alla velocità normale."))
            .accessibilityAction { fast.active ? fast.stop() : fast.press(session) }
            .accessibilityIdentifier("nw.game.fastforward")
    }
}

struct ShellFastForwardSettings: View {
    @State private var speed = ShellFastForwardOptions.speed
    @State private var custom = !ShellFastForwardOptions.presets.contains(ShellFastForwardOptions.speed)
    @State private var bar = ShellFastForwardOptions.bar
    @State private var pause = ShellFastForwardOptions.pause
    private static let customTag = 0

    var body: some View {
        ShellForm {
            Section {
                ShellPicker("Velocità avanti veloce", selection: Binding(get: { custom ? Self.customTag : speed }, set: { value in
                    custom = value == Self.customTag
                    set(custom ? (ShellFastForwardOptions.presets.contains(speed) ? (ShellFastForwardOptions.presets.last ?? speed) + 1 : speed) : value)
                })) {
                    ForEach(ShellFastForwardOptions.presets, id: \.self) { Text(verbatim: "\($0)×").tag($0) }
                    Text("Personalizzata").tag(Self.customTag)
                }
                .accessibilityIdentifier("nw.fastforward.speed")
                if custom {
                    Stepper(value: Binding(get: { speed }, set: set), in: ShellFastForwardOptions.range) {
                        ShellInfoRow("Velocità personalizzata") { Text(verbatim: "\(speed)×").monospacedDigit() }
                    }
                    .accessibilityIdentifier("nw.fastforward.custom")
                }
            } footer: {
                ShellFootnote("È la velocità massima: se il dispositivo non ce la fa, il gioco corre quanto può. Vale per tutti i pulsanti e per ogni console che può correre: PS2, PSP, PS Vita, Xbox 360, 3DS, GameCube, Wii, Wii U e console retro. Da 2× a 10×, il massimo che i motori accettano.")
            }
            Section {
                mode("Pulsante nella barra del gioco", $bar).onChange(of: bar) { _, new in ShellFastForwardOptions.bar = new }
                    .accessibilityIdentifier("nw.fastforward.bar")
                mode("Pulsante «Veloce» nella pausa", $pause).onChange(of: pause) { _, new in ShellFastForwardOptions.pause = new }
                    .accessibilityIdentifier("nw.fastforward.pause")
            } header: { Text("Pulsanti") } footer: {
                ShellFootnote("Il tasto «Avanti veloce» della tastiera segue il pulsante della barra. «Tieni premuto» nella pausa: il menu si fa da parte e il gioco corre finché tieni il dito. La velocità normale torna sempre quando apri la pausa, esci dall'app o chiudi il gioco.")
            }
        }
        .navigationTitle("Avanti veloce")
        .navigationBarTitleDisplayMode(.inline)
    }

    private func set(_ value: Int) { speed = value; ShellFastForwardOptions.speed = value }
    private func mode(_ title: LocalizedStringKey, _ value: Binding<ShellFastForwardMode>) -> some View {
        ShellPicker(title, selection: value) { ForEach(ShellFastForwardMode.allCases) { Text($0.title).tag($0) } }
    }
}

struct ShellFastForwardRow: View {
    let game: String?
    var body: some View {
        if let game {
            ShellFastForwardGameRow(game: game)
        } else {
            NavigationLink { ShellFastForwardSettings() } label: { ShellInfoRow("Avanti veloce") { Text(verbatim: "\(ShellFastForwardOptions.speed)×") } }
        }
    }
}

struct ShellFastForwardGameRow: View {
    let game: String
    @State private var speed: Int
    init(game: String) {
        self.game = game
        _speed = State(initialValue: ShellFastForwardOptions.speed(of: game) ?? 0)
    }
    var body: some View {
        ShellPicker("Velocità avanti veloce", selection: $speed) {
            Text(L("Come le altre (%@)", "\(ShellFastForwardOptions.speed)×")).tag(0)
            ForEach(Array(ShellFastForwardOptions.range), id: \.self) { Text(verbatim: "\($0)×").tag($0) }
        }
        .onChange(of: speed) { _, new in ShellFastForwardOptions.setSpeed(new == 0 ? nil : new, of: game) }
        .accessibilityIdentifier("nw.fastforward.game")
    }
}
