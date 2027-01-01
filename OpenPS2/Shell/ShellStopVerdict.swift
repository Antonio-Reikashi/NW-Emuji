// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

struct ShellStopFacts: Equatable {
    enum Kind: UInt32 { case none, signal, exception, exit }
    enum State: UInt32 { case starting, active, away, closed }

    var kind: Kind
    var state: State
    var build: UInt32
    var boot: UInt64
}

struct ShellStopVerdict: Equatable {
    var report: Bool
    var ask: Bool
    static let quiet = ShellStopVerdict(report: false, ask: false)

    static func of(_ facts: ShellStopFacts, build: UInt32, boot: UInt64, asksWithoutSignal: Bool = true) -> ShellStopVerdict {
        switch facts.kind {
        case .signal, .exception:
            return ShellStopVerdict(report: true, ask: facts.build == build && (facts.state == .active || facts.state == .starting))
        case .exit:
            guard facts.state == .active else { return .quiet }
            return ShellStopVerdict(report: true, ask: facts.build == build)
        case .none:
            let sameBoot = facts.boot > 0 && boot > 0 && max(facts.boot, boot) - min(facts.boot, boot) <= 120
            guard facts.state == .active, facts.build == build, sameBoot, asksWithoutSignal else { return .quiet }
            return ShellStopVerdict(report: true, ask: true)
        }
    }
}
