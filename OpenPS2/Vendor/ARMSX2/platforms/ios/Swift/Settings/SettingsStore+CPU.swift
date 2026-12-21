// SettingsStore+CPU.swift — CPU rounding/clamp labels and pure helpers
// SPDX-License-Identifier: GPL-3.0+

import Foundation

extension SettingsStore {
    static let roundModeLabels = ["Nearest", "Negative", "Positive", "Chop (Zero)"]
    static let eeClampModeLabels = ["None", "Normal", "Extra", "Full"]
    static let vuClampModeLabels = ["None", "Normal", "Extra", "Extra + Sign"]

    static let vu1ArithmeticLabels = ["Preciso", "Normale (sperimentale)"]
    static let vu1ArithmeticDescription = "Normale può migliorare la velocità, ma cambiare la grafica o il comportamento del gioco. Si applica solo ai calcoli supportati dell’interprete VU1; negli altri casi, con precisione superiore o correzioni del gioco, resta il calcolo preciso. In caso di problemi scegli Preciso."

    static func clamped(_ value: Int, to range: ClosedRange<Int>) -> Int {
        min(max(value, range.lowerBound), range.upperBound)
    }

    static func clampedEECycleRate(_ value: Int) -> Int {
        clamped(value, to: eeCycleRateRange)
    }

    static func eeClampModeFromBools(_ overflow: Bool, _ extra: Bool, _ full: Bool) -> Int {
        if full { return 3 }
        if extra { return 2 }
        if overflow { return 1 }
        return 0
    }

    static func vuClampModeFromBools(_ overflow: Bool, _ extra: Bool, _ sign: Bool) -> Int {
        if sign { return 3 }
        if extra { return 2 }
        if overflow { return 1 }
        return 0
    }
}
