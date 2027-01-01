// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit

@MainActor
@Observable
final class ShellLoadMonitor {
    static let shared = ShellLoadMonitor()
    private(set) var load = NWSystemLoad(processor: -1, memory: -1, graphics: -1, temperature: -1, battery: -1)

    func run() async {
        while !Task.isCancelled {
            let next = read()
            if Self.shown(next) != Self.shown(load) { load = next }
            ShellBatteryMonitor.shared.update(exact: next.battery >= 0 ? Int(next.battery) : nil)
            let time = Date().timeIntervalSinceReferenceDate
            try? await Task.sleep(for: .seconds(2 - time.truncatingRemainder(dividingBy: 2)), tolerance: .milliseconds(50))
        }
    }

    private static func shown(_ load: NWSystemLoad) -> [Int] {
        [load.processor, load.memory, load.graphics, load.temperature].map { $0 >= 0 ? Int($0.rounded()) : -1 }
    }

    private func read() -> NWSystemLoad {
#if NW_TOOLS_DEV_IMPORT
        let arguments = ProcessInfo.processInfo.arguments
        if let i = arguments.firstIndex(of: "--nw-load"), i + 1 < arguments.count {
            let v = arguments[i + 1].split(separator: ",").compactMap { Double($0) }
            if v.count == 4 { return NWSystemLoad(processor: v[0], memory: v[1], graphics: v[2], temperature: v[3], battery: -1) }
        }
#endif
        return NWReadSystemLoad()
    }

    var shares: [(name: String, percent: Int)] {
        [("CPU", load.processor), ("RAM", load.memory), ("GPU", load.graphics)]
            .filter { $0.1 >= 0 }
            .map { ($0.0, Int($0.1.rounded())) }
    }
    var degrees: Int? { load.temperature >= 0 ? Int(load.temperature.rounded()) : nil }
}

struct ShellLoadGauge: View {
    var stacked = false
    @State private var monitor = ShellLoadMonitor.shared

    var body: some View {
        Group {
            if stacked {
                VStack(spacing: 0) {
                    ForEach(monitor.shares, id: \.name) { share($0.name, $0.percent) }
                    heat
                }
                .font(.system(size: 9, weight: .semibold).monospacedDigit())
                .minimumScaleFactor(0.65)
            } else {
                ViewThatFits(in: .horizontal) {
                    line(percent: true, gap: "   ").fixedSize()
                    line(percent: false, gap: "  ").minimumScaleFactor(0.7)
                }
                .font(.system(size: 10, weight: .semibold).monospacedDigit())
            }
        }
        .lineLimit(1)
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(Text(verbatim: spoken))
    }

    private func share(_ name: String, _ percent: Int, sign: Bool = true) -> Text {
        Text(verbatim: name + " ").foregroundStyle(ShellTheme.muted) + Text(verbatim: "\(percent)" + (sign ? "%" : "")).foregroundStyle(ShellTheme.ink)
    }

    private func line(percent: Bool, gap: String) -> Text {
        monitor.shares.reduce(Text(verbatim: "")) { $0 + share($1.name, $1.percent, sign: percent) + Text(verbatim: gap) } + heat
    }

    private var heat: Text {
        (Text(Image(systemName: Self.symbol(ShellThermal.shared.state))) + Text(verbatim: " " + (monitor.degrees.map { "\($0)°" } ?? Self.word(ShellThermal.shared.state))))
            .foregroundStyle(ShellThermal.shared.stateColor)
    }

    static func word(_ state: ProcessInfo.ThermalState) -> String {
        switch state {
        case .fair: L("Tiepido")
        case .serious: L("Caldo")
        case .critical: L("Bollente")
        default: L("Fresco")
        }
    }

    static func symbol(_ state: ProcessInfo.ThermalState) -> String {
        switch state {
        case .nominal: "thermometer.low"
        case .fair: "thermometer.medium"
        default: "thermometer.high"
        }
    }

    private var spoken: String {
        (monitor.shares.map { "\($0.name) \($0.percent)%" } + [monitor.degrees.map { "\($0) °C" } ?? ShellThermal.shared.stateText])
            .joined(separator: ", ")
    }
}

struct ShellBatteryEstimate: Codable {
    var pace: [Bool: Double] = [:]
    private(set) var shown: Int?
    private var low = 0.0, high = 0.0, value = 0.0
    private var reported = 0
    private var charging = false
    private var time: TimeInterval = 0

    private var begun = false, away = true, measured: Set<Bool> = [], crossing: (value: Double, time: TimeInterval)?
    private var settling = true
    private enum CodingKeys: CodingKey { case pace, shown, low, high, value, reported, charging, time }

    private static func usual(_ charging: Bool) -> Double { (charging ? 40 : 30) / 3600 }
    private func limits(_ charging: Bool) -> ClosedRange<Double> {
        let known = measured.contains(charging) ? pace[charging] : nil
        let slow = (charging ? 20.0 : 18) / 3600, fast = (charging ? 90.0 : 75) / 3600
        return min(slow, (known ?? slow) * 0.8)...max(fast, (known ?? fast) * 1.25)
    }

    mutating func interrupt() { away = true; crossing = nil }

    mutating func update(reported new: Int, charging plugged: Bool, at now: TimeInterval) {
        let first = shown == nil, passed = max(0, now - time)
        let window = Double(new) - 2.5...Double(new) + 2.5
        if plugged != charging, !first { crossing = nil; settling = true }
        if first || (away && reported == 0) {
            (low, high, value) = (window.lowerBound, window.upperBound, Double(new))
        } else {
            let fall = limits(false), rise = limits(true), speed = pace[plugged] ?? Self.usual(plugged)
            if away {
                if !plugged || plugged != charging { low -= fall.upperBound * passed }
                if plugged || plugged != charging { high += rise.upperBound * passed }
            } else if charging {
                low += rise.lowerBound * passed; high += rise.upperBound * passed
            } else {
                low -= fall.upperBound * passed; high -= fall.lowerBound * passed
            }
            value += (plugged ? speed : -speed) * passed
            let step = new - reported
            if !away, abs(step) == 5 {
                let edge = Double(new + reported) / 2, along = plugged == charging && step == (plugged ? 5 : -5)
                if along, let last = crossing, now > last.time, abs(edge - last.value) == 5 {
                    let seen = 5 / (now - last.time)
                    pace[plugged] = measured.contains(plugged) ? ((pace[plugged] ?? seen) + seen) / 2 : seen
                    measured.insert(plugged)
                }
                crossing = along ? (edge, now) : nil
                (low, high, value) = (edge, edge, edge)
            } else if away || step != 0, high < window.lowerBound || low > window.upperBound {
                (low, high, value) = (window.lowerBound, window.upperBound, Double(new))
                crossing = nil
            }
        }
        (low, high) = (low.held(in: window), high.held(in: window))
        if crossing != nil, measured.contains(plugged) { value = value.held(in: window) }
        else {
            let middle = (low + high) / 2, slack = max(0, 2 - (high - low) / 2)
            value = value.held(in: middle - slack...middle + slack)
        }
        (reported, charging, time, away) = (new, plugged, now, false)
        show()
    }

    private mutating func show() {
        let plain = reported >= 100 || reported <= 5 || reported % 5 != 0
        let goal = plain ? reported : min(max(Int(value.rounded()), reported - 2), reported + 2)
        guard begun, let now = shown, abs(goal - now) <= 5 else { shown = goal; begun = true; return }
        let against = charging ? goal < now : goal > now
        if abs(goal - now) > 2 { settling = true }
        if goal == now { settling = false }
        if goal != now, settling || !against { shown = now + (goal > now ? 1 : -1) }
    }
}

private extension Double {
    func held(in range: ClosedRange<Double>) -> Double { min(max(self, range.lowerBound), range.upperBound) }
}
