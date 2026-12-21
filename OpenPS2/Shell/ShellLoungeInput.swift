// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CoreHaptics
import GameController
import SwiftUI
import UIKit

enum ShellLoungeCommand: Hashable {
    case up, down, left, right, pageLeft, pageRight
    case confirm, back, favorite, settings, menu, options
    var repeats: Bool { [.up, .down].contains(self) }
    var rolls: Bool { [.left, .right].contains(self) }
}

enum ShellLoungeFeedback { case none, tick, bump, confirm }

@MainActor @Observable
final class ShellLoungeInput {
    private(set) var controllerConnected = false
    private(set) var glyphs: [ShellLoungeCommand: String] = [:]

    @ObservationIgnored var handler: (ShellLoungeCommand) -> ShellLoungeFeedback = { _ in .none }
    @ObservationIgnored var hold: (ShellLoungeCommand, Bool) -> Void = { _, _ in }
    @ObservationIgnored private var rolling: Set<ShellLoungeCommand> = []
    @ObservationIgnored var enabled: () -> Bool = { true }
    @ObservationIgnored var dismissOverlay: () -> Bool = { false }

    @ObservationIgnored private var timer: Timer?
    @ObservationIgnored private var observers: [NSObjectProtocol] = []
    @ObservationIgnored private var held: Set<ShellLoungeCommand> = []
    @ObservationIgnored private var nextRepeat: [ShellLoungeCommand: TimeInterval] = [:]
    @ObservationIgnored private var repeatCount: [ShellLoungeCommand: Int] = [:]
    @ObservationIgnored private var engines: [ObjectIdentifier: CHHapticEngine] = [:]
    @ObservationIgnored private var lastPad: GCController?
    @ObservationIgnored private var running = false

    func start() {
        guard !running else { return }
        running = true
        let center = NotificationCenter.default
        for name in [Notification.Name.GCControllerDidConnect, .GCControllerDidDisconnect, .GCKeyboardDidConnect, .GCKeyboardDidDisconnect,
                     ShellSessionCenter.sessionChanged] {
            observers.append(center.addObserver(forName: name, object: nil, queue: .main) { [weak self] _ in
                MainActor.assumeIsolated { self?.devicesChanged() }
            })
        }
        devicesChanged()
    }

    func stop() {
        running = false
        for observer in observers { NotificationCenter.default.removeObserver(observer) }
        observers.removeAll()
        timer?.invalidate()
        timer = nil
        held.removeAll()
        engines.values.forEach { $0.stop() }
        engines.removeAll()
    }

    @ObservationIgnored private var pads: [GCController] = []
    @ObservationIgnored private var keyboard: GCKeyboardInput?

    private func devicesChanged() {
        pads = GCController.controllers().filter(ShellPhysicalPads.isReal)
        keyboard = GCKeyboard.coalesced?.keyboardInput
        controllerConnected = !pads.isEmpty
        if let pad = pads.first?.extendedGamepad {
            glyphs = [.confirm: pad.buttonA.sfSymbolsName ?? "a.circle", .back: pad.buttonB.sfSymbolsName ?? "b.circle",
                      .settings: pad.buttonX.sfSymbolsName ?? "x.circle", .favorite: pad.buttonY.sfSymbolsName ?? "y.circle",
                      .menu: pad.buttonMenu.sfSymbolsName ?? "line.3.horizontal.circle"]
        } else {
            glyphs = [:]
        }
        let poll = running && (!pads.isEmpty || keyboard != nil) && ShellSessionCenter.shared.current == nil
        if poll, timer == nil {
            let timer = Timer(timeInterval: 1.0 / 60.0, repeats: true) { [weak self] _ in
                MainActor.assumeIsolated { self?.tick() }
            }
            RunLoop.main.add(timer, forMode: .common)
            self.timer = timer
        } else if !poll {
            timer?.invalidate()
            timer = nil
        }
    }

    private func tick() {
        var now = Set<ShellLoungeCommand>()
        for pad in pads {
            guard let gamepad = pad.extendedGamepad else { continue }
            let before = now.count
            read(gamepad, into: &now)
            if now.count > before { lastPad = pad }
        }
        if let keyboard {
            func key(_ code: GCKeyCode) -> Bool { keyboard.button(forKeyCode: code)?.isPressed ?? false }
            if key(.upArrow) { now.insert(.up) }
            if key(.downArrow) { now.insert(.down) }
            if key(.leftArrow) { now.insert(.left) }
            if key(.rightArrow) { now.insert(.right) }
            if key(.returnOrEnter) || key(.spacebar) { now.insert(.confirm) }
            if key(.escape) || key(.deleteOrBackspace) { now.insert(.back) }
            if key(.keyF) { now.insert(.favorite) }
            if key(.keyI) { now.insert(.settings) }
            if key(.pageUp) { now.insert(.pageLeft) }
            if key(.pageDown) { now.insert(.pageRight) }
        }
        if now.isEmpty && held.isEmpty { return }
        let time = ProcessInfo.processInfo.systemUptime
        guard enabled() else {
            if now.contains(.back), !held.contains(.back), dismissOverlay() { play(.tick) }
            held = now.intersection([.back])
            nextRepeat.removeAll()
            for command in rolling { hold(command, false) }
            rolling.removeAll()
            return
        }
        for command in now.subtracting(held) {
            fire(command)
            if command.repeats { nextRepeat[command] = time + 0.42; repeatCount[command] = 0 }
            if command.rolls { nextRepeat[command] = time + 0.32 }
        }
        for command in now.intersection(held) {
            guard let due = nextRepeat[command], time >= due else { continue }
            if command.rolls {
                nextRepeat[command] = nil
                rolling.insert(command)
                hold(command, true)
            } else if command.repeats {
                fire(command)
                nextRepeat[command] = time + 0.36
            }
        }
        for command in held.subtracting(now) {
            nextRepeat[command] = nil; repeatCount[command] = nil
            if rolling.remove(command) != nil { hold(command, false) }
        }
        held = now
    }

    private func read(_ pad: GCExtendedGamepad, into set: inout Set<ShellLoungeCommand>) {
        let x = pad.leftThumbstick.xAxis.value, y = pad.leftThumbstick.yAxis.value
        func beyond(_ value: Float, _ command: ShellLoungeCommand) -> Bool { value > (held.contains(command) ? 0.35 : 0.55) }
        if abs(x) > abs(y) {
            if beyond(x, .right) { set.insert(.right) }
            if beyond(-x, .left) { set.insert(.left) }
        } else {
            if beyond(y, .up) { set.insert(.up) }
            if beyond(-y, .down) { set.insert(.down) }
        }
        if pad.dpad.up.isPressed { set.insert(.up) }
        if pad.dpad.down.isPressed { set.insert(.down) }
        if pad.dpad.left.isPressed { set.insert(.left) }
        if pad.dpad.right.isPressed { set.insert(.right) }
        if pad.buttonA.isPressed { set.insert(.confirm) }
        if pad.buttonB.isPressed { set.insert(.back) }
        if pad.buttonX.isPressed { set.insert(.settings) }
        if pad.buttonY.isPressed { set.insert(.favorite) }
        if pad.leftShoulder.isPressed { set.insert(.pageLeft) }
        if pad.rightShoulder.isPressed { set.insert(.pageRight) }
        if pad.buttonMenu.isPressed { set.insert(.menu) }
        if pad.buttonOptions?.isPressed == true { set.insert(.options) }
    }

    private func fire(_ command: ShellLoungeCommand) { play(handler(command)) }

    func play(_ feedback: ShellLoungeFeedback) {
        guard feedback != .none, ShellKeyTap.general != .off, let pad = lastPad ?? pads.first, let engine = engine(for: pad) else { return }
        let (intensity, sharpness): (Float, Float) = switch feedback {
        case .tick: (0.32, 0.75)
        case .bump: (0.55, 0.15)
        case .confirm: (0.85, 0.5)
        case .none: (0, 0)
        }
        let event = CHHapticEvent(eventType: .hapticTransient, parameters: [
            CHHapticEventParameter(parameterID: .hapticIntensity, value: intensity),
            CHHapticEventParameter(parameterID: .hapticSharpness, value: sharpness)], relativeTime: 0)
        do {
            let player = try engine.makePlayer(with: CHHapticPattern(events: [event], parameters: []))
            try player.start(atTime: CHHapticTimeImmediate)
        } catch {
            engines[ObjectIdentifier(pad)] = nil
        }
    }

    private func engine(for pad: GCController) -> CHHapticEngine? {
        let key = ObjectIdentifier(pad)
        if let engine = engines[key] { return engine }
        guard let engine = pad.haptics?.createEngine(withLocality: .default) else { return nil }
        engine.playsHapticsOnly = true
        engine.isAutoShutdownEnabled = true
        guard (try? engine.start()) != nil else { return nil }
        engines[key] = engine
        return engine
    }

    static func touchTick(_ feedback: ShellLoungeFeedback) {
        switch feedback {
        case .tick: ShellKeyTap.play(ShellKeyTap.general, 0.4)
        case .bump: ShellKeyTap.play(ShellKeyTap.general, 0.6)
        case .confirm: ShellKeyTap.play(ShellKeyTap.general, 0.9)
        case .none: break
        }
    }
}
