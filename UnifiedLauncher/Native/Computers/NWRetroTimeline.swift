// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EMUJI_RETRO
import Foundation

struct NWRetroTimeline {
    var tick = 1.0 / 50
    private(set) var last = -1.0
    private(set) var base = 0.0
    private(set) var span = 1.0
    private var waited = 0
    private var pictures = 0

    mutating func arrive(changed: Bool, at now: Double) {
        let expected = last + tick
        if last < 0 || abs(now - expected) > tick * 2 {
            if last >= 0, now - expected > tick * 8 { pictures = 0 }
            last = now
        } else {
            last = expected + (now - expected) * 0.08
        }
        waited += 1
        guard changed else { return }
        if waited > 8 {
            pictures = 0
            span = 1
        } else if pictures > 0 {
            let steps = Double(waited)
            span = pictures == 1 || abs(steps - span) >= 1.5 ? steps : span + (steps - span) * 0.25
        }
        span = min(6, max(1, span))
        base = last
        waited = 0
        pictures += 1
    }

    func phase(at time: Double) -> Double {
        guard pictures > 1, span * tick > 0 else { return 1 }
        return min(1, max(0, (time - base) / (span * tick)))
    }

    mutating func reset() {
        let kept = tick
        self = NWRetroTimeline()
        tick = kept
    }
}

struct NWRetroShown {
    private var owed = 0

    mutating func game() { owed = min(owed + 1, 4) }
    mutating func extra() -> Bool {
        if owed > 0 { owed -= 1; return false }
        return true
    }
    mutating func reset() { owed = 0 }
}
#endif
