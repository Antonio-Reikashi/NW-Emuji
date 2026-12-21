// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import UIKit

extension ShellConsoleGeometry {
    static func x360Placements(size: CGSize, safe inset: UIEdgeInsets, picture: CGRect, options: ShellConsoleOptions,
                               fit: CGFloat) -> [ShellPadPlacement] {
        offsetPlacements(.x360, size: size, safe: inset, picture: picture, options: options, fit: fit)
    }

    static func x360SystemRow(mid: CGFloat, y: CGFloat, width: CGFloat, unit: CGFloat) -> [ShellPadPlacement] {
        let gap = max(4, 8 * unit)
        let side = min(40 * unit, max(1, (width - 2 * gap) / 3))
        func key(_ control: ShellPadControl, _ group: String, _ label: String, _ offset: CGFloat) -> ShellPadPlacement {
            let frame = CGRect(x: mid + offset - side / 2, y: y - side / 2, width: side, height: side)
            return ShellPadPlacement(control: control, group: group, frame: frame, label: label)
        }
        return [key(.button(.select), "select", "Back", -side - gap),
                key(.extra(ShellX360Buttons.guide), "guide", "Guide", 0),
                key(.button(.start), "start", "Start", side + gap)]
    }
}

enum ShellX360Buttons {
    static let guide = 112

    private static let bits: [(ARMSX2PadButton, UInt32)] = [
        (.up, 0x0001), (.down, 0x0002), (.left, 0x0004), (.right, 0x0008),
        (.start, 0x0010), (.select, 0x0020), (.L3, 0x0040), (.R3, 0x0080),
        (.L1, 0x0100), (.R1, 0x0200),
        (.cross, 0x1000), (.circle, 0x2000), (.square, 0x4000), (.triangle, 0x8000)
    ]

    static func mask(_ raw: Set<Int>) -> UInt32 {
        var result: UInt32 = raw.contains(guide) ? 0x0400 : 0
        for (button, bit) in bits where raw.contains(button.rawValue) { result |= bit }
        return result
    }

    static func input(buttons: @escaping (UInt32) -> Void, sticks: @escaping (Float, Float, Float, Float) -> Void,
                      triggers: @escaping (Float, Float) -> Void) -> (Set<Int>, CGPoint, CGPoint) -> Void {
        { raw, left, right in
            buttons(mask(raw))
            sticks(Float(left.x), -Float(left.y), Float(right.x), -Float(right.y))
            triggers(raw.contains(ARMSX2PadButton.L2.rawValue) ? 1 : 0, raw.contains(ARMSX2PadButton.R2.rawValue) ? 1 : 0)
        }
    }
}

extension ShellPadArt {
    func x360Face(_ label: String, size: CGSize, showMark: Bool) -> CALayer {
        let color: UIColor
        let tone: ShellPadTone
        switch label {
        case "A": color = UIColor(red: 0.35, green: 0.91, blue: 0.42, alpha: 1); tone = .green
        case "B": color = UIColor(red: 1, green: 0.31, blue: 0.29, alpha: 1); tone = .rose
        case "X": color = UIColor(red: 0.26, green: 0.66, blue: 1, alpha: 1); tone = .sky
        default: color = UIColor(red: 1, green: 0.85, blue: 0.18, alpha: 1); tone = .gold
        }
        let body = letterFace("", size: size, tone: tone, round: true, line: false)
        if showMark {
            let mark = Self.text(label, size: size, fontSize: min(size.width, size.height) * 0.51, color: color)
            mark.shadowColor = UIColor.black.cgColor
            mark.shadowOpacity = 0.85
            mark.shadowOffset = CGSize(width: 0, height: 1)
            mark.shadowRadius = 1.5
            body.addSublayer(mark)
        }
        return body
    }

    func x360SystemKey(_ label: String, size: CGSize, showMark: Bool) -> CALayer {
        let guide = label == "Guide"
        let body = letterFace("", size: size, tone: guide ? .green : nil, round: guide, line: false)
        if showMark {
            body.addSublayer(caption(label, size: size, fontSize: size.width * 0.31))
        }
        return body
    }
}
