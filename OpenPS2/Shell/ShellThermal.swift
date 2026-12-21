// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit

@MainActor
@Observable
final class ShellThermal {
    static let shared = ShellThermal()
    static let hysteresis: TimeInterval = 60

    enum Mode: Int, Comparable {
        case normal, saving, critical
        static func < (a: Mode, b: Mode) -> Bool { a.rawValue < b.rawValue }
    }

    private(set) var mode: Mode = .normal
    private(set) var state = ProcessInfo.processInfo.thermalState
    private var coolSince: Date?
    private var timer: Timer?
    private var observer: Any?
    private var simulated: ProcessInfo.ThermalState?

    private init() {
#if NW_TOOLS_DEV_IMPORT
        let arguments = ProcessInfo.processInfo.arguments
        if let index = arguments.firstIndex(of: "--nw-thermal"), index + 1 < arguments.count {
            simulated = ["fair": .fair, "serious": .serious, "critical": .critical][arguments[index + 1]]
        }
#endif
        observer = NotificationCenter.default.addObserver(forName: ProcessInfo.thermalStateDidChangeNotification, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { ShellThermal.shared.evaluate() }
        }
        evaluate()
        followCooling()
    }

    static func start() { _ = shared }

    private func followCooling() {
        if mode == .normal {
            timer?.invalidate(); timer = nil
        } else if timer == nil {
            timer = ShellPulse.timer(every: 5) { ShellThermal.shared.evaluate() }
        }
    }

    func evaluate() {
        let now = simulated ?? ProcessInfo.processInfo.thermalState
        if state != now { state = now }
        let target: Mode = state == .critical ? .critical : state == .serious ? .saving : .normal
        if target > mode {
            coolSince = nil
            set(target)
        } else if target < mode {
            let now = Date()
            if let since = coolSince {
                if now.timeIntervalSince(since) >= Self.hysteresis { coolSince = nil; set(target) }
            } else {
                coolSince = now
            }
        } else {
            coolSince = nil
        }
    }

    private func set(_ new: Mode) {
        let old = mode
        mode = new
        followCooling()
        guard let session = ShellSessionCenter.shared.current else { return }
        session.applyThermal(new)
        if new == .critical, old != .critical, !session.editingPad { session.pauseMenuVisible = true }
    }

    func sessionStarted(_ session: any ShellEmulatorSession) {
        if mode != .normal { session.applyThermal(mode) }
        if mode == .critical {
            DispatchQueue.main.asyncAfter(deadline: .now() + 1) { [weak session] in
                if let session, self.mode == .critical, !session.editingPad { session.pauseMenuVisible = true }
            }
        }
    }

    var badgeText: String? {
        switch mode {
        case .normal: nil
        case .saving: L("Telefono caldo: modalità risparmio")
        case .critical: L("Telefono troppo caldo: gioco in pausa")
        }
    }

    var stateText: String {
        switch state {
        case .nominal: L("Temperatura normale")
        case .fair: L("Temperatura un po' alta")
        case .serious: L("Temperatura alta")
        case .critical: L("Temperatura critica")
        @unknown default: L("Temperatura normale")
        }
    }

    var stateColor: Color {
        switch state {
        case .nominal: ShellTheme.mint
        case .fair: ShellTheme.gold
        default: ShellTheme.rose
        }
    }
}

struct ShellThermalBadge: View {
    var compact = false
    var iconOnly = false
    var iconSide: CGFloat = 22
    @State private var thermal = ShellThermal.shared
    var body: some View {
        if let text = thermal.badgeText {
            let symbol = thermal.mode == .critical ? "thermometer.high" : "thermometer.medium"
            let fill = thermal.mode == .critical ? ShellTheme.rose : ShellTheme.gold
            Group {
                if iconOnly {
                    Image(systemName: symbol).font(.system(size: iconSide * 0.5, weight: .bold))
                        .frame(width: iconSide, height: iconSide)
                        .background(Circle().fill(fill))
                        .accessibilityLabel(text)
                } else if compact {
                    Text("\(Image(systemName: symbol)) \(text)")
                        .font(.system(size: 8.5, weight: .semibold)).multilineTextAlignment(.center)
                        .lineLimit(2).minimumScaleFactor(0.8)
                        .padding(.horizontal, 5).padding(.vertical, 3)
                        .frame(width: 88)
                        .background(RoundedRectangle(cornerRadius: 8, style: .continuous).fill(fill))
                } else {
                    HStack(spacing: 5) {
                        Image(systemName: symbol)
                        Text(text).lineLimit(1).minimumScaleFactor(0.6)
                    }
                    .padding(.horizontal, 8).padding(.vertical, 3)
                    .background(Capsule().fill(fill))
                }
            }
            .font(.system(size: 10.5, weight: .semibold))
            .foregroundStyle(ShellTheme.onGold)
            .accessibilityElement(children: .combine)
            .accessibilityIdentifier("nw.game.thermal")
        }
    }
}

struct ShellThermalRow: View {
    @State private var thermal = ShellThermal.shared
    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack(alignment: .firstTextBaseline, spacing: 8) {
                Image(systemName: "thermometer.medium").foregroundStyle(thermal.stateColor)
                (Text(thermal.stateText).foregroundColor(ShellTheme.ink)
                 + (thermal.mode == .saving ? Text(" ") + Text("· modalità risparmio attiva").foregroundColor(ShellTheme.gold) : Text("")))
                    .fixedSize(horizontal: false, vertical: true)
            }
            .font(.system(size: 13, weight: .medium))
            if thermal.mode == .critical {
                Text("Il telefono è troppo caldo e il gioco è in pausa. Lascialo raffreddare qualche minuto lontano da fonti di calore, poi riprendi.")
                    .font(.system(size: 12)).foregroundStyle(ShellTheme.rose)
                    .fixedSize(horizontal: false, vertical: true)
            } else if thermal.mode == .saving {
                Text("Per raffreddare il telefono la grafica è più leggera. Torna normale dopo almeno un minuto a temperatura regolare.")
                    .font(.system(size: 12)).foregroundStyle(ShellTheme.muted)
                    .fixedSize(horizontal: false, vertical: true)
            }
        }
        .accessibilityElement(children: .combine)
        .accessibilityIdentifier("nw.pause.thermal")
    }
}
