// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import UIKit

extension ShellConsoleGeometry {
    static func nxPlacements(size: CGSize, safe inset: UIEdgeInsets, picture: CGRect, options: ShellConsoleOptions,
                             fit: CGFloat) -> [ShellPadPlacement] {
        offsetPlacements(.nx, size: size, safe: inset, picture: picture, options: options, fit: fit)
    }

    static func offsetPlacements(_ console: ShellConsole, size: CGSize, safe inset: UIEdgeInsets, picture: CGRect,
                                 options: ShellConsoleOptions, fit: CGFloat) -> [ShellPadPlacement] {
        let landscape = size.width > size.height
        let content = landscape ? (x: CGFloat(0), width: size.width) : ShellPadGeometry.portraitContent(size: size, safe: inset)
        let u = min(content.width, size.height) / 402 * options.scale * options.layout.scale * fit
        let edgePad = console.edgePad(size)

        let trigger = landscape ? CGSize(width: 56 * u, height: 28 * u) : CGSize(width: 84 * u, height: 30 * u)
        let system = (landscape ? 32 : 36) * u
        let stick = (landscape ? 100 : 108) * u
        let dpad = (landscape ? 120 : 136) * u
        let face = (landscape ? 48 : 54) * u
        let spread = max(face * 0.9, diamondSpread(face, sony: false))
        let cluster = 2 * spread + face
        let gapX = 8 * u, gapY = 10 * u

        let sideEdge = ShellPadGeometry.edges(inset, landscape: landscape)
        var outerLeft = landscape ? max(sideEdge.left, inset.left) + 2 : content.x + 14
        var outerRight = landscape ? size.width - max(sideEdge.right, inset.right) - 2 : content.x + content.width - 14
        let eyeInner = outerLeft + (landscape ? 30 : 32) + 6
        let eyeInnerRight = outerRight - (landscape ? 30 : 32) - 6
        let cornerLeft = outerLeft, cornerRight = outerRight
        if landscape, let column = ShellEdgeChrome.railColumn(size: size, safe: inset) {
            outerLeft = max(outerLeft, column.keep + 1)
            outerRight = min(outerRight, size.width - column.keep - 1)
        }
        let mid = content.x + content.width / 2
        let roomLeft = (landscape ? picture.minX - 4 : mid - 6) - outerLeft
        let roomRight = outerRight - (landscape ? picture.maxX + 4 : mid + 6)

        var obstacles: [CGRect] = []
        if landscape {
            let frames = ShellSessionLayout.frames(size: size, safe: inset, aspect: 16 / 9, physical: edgePad)
            obstacles = [frames.chromeLeft, frames.chromeRight, frames.fastForward, frames.fps, frames.battery].filter { !$0.isEmpty }
            if let column = ShellEdgeChrome.railColumn(size: size, safe: inset) {
                obstacles.append(CGRect(x: 0, y: 0, width: column.keep, height: column.bottom + 6))
                obstacles.append(CGRect(x: size.width - column.keep, y: 0, width: column.keep, height: column.bottom + 6))
            }
            obstacles = obstacles.map { $0.insetBy(dx: -4, dy: -4) }
        }

        struct Hand {
            var shoulders: [(ARMSX2PadButton, String, String)]
            var system: (ARMSX2PadButton, String, String)
            var extra: (Int, String)
            var upper: ShellPadControl, upperSide: CGFloat
            var lower: ShellPadControl, lowerSide: CGFloat
        }
        let thumbsHigh = options.flag("highThumbs", true)
        let xbox = console.microsoft, guide = console == .x360
        let leftHand = Hand(shoulders: [(.L2, "l2", xbox ? "LT" : "ZL"), (.L1, "l1", guide ? "LB" : xbox ? "White" : "L")], system: (.select, "minus", "−"), extra: (ShellOffsetKey.capture, "capture"),
                            upper: thumbsHigh ? .stick(left: true) : .dpad, upperSide: thumbsHigh ? stick : dpad,
                            lower: thumbsHigh ? .dpad : .stick(left: true), lowerSide: thumbsHigh ? dpad : stick)
        let rightHand = Hand(shoulders: [(.R2, "r2", xbox ? "RT" : "ZR"), (.R1, "r1", guide ? "RB" : xbox ? "Black" : "R")], system: (.start, "plus", "+"), extra: (ShellOffsetKey.home, "home"),
                             upper: .button(.circle), upperSide: cluster, lower: .stick(left: false), lowerSide: stick)
        let mirrored = options.flag("mirrored")
        let sides = [(mirrored ? rightHand : leftHand, true), (mirrored ? leftHand : rightHand, false)]

        let top = landscape ? inset.top + (edgePad ? 44 : 106) : picture.maxY + 8
        let floor = size.height - max(8, inset.bottom)
        let rowWidth = 2 * trigger.width + gapX + 10 * u + system, stackWidth = trigger.width + 10 * u + system
        let stacked = !landscape || rowWidth > min(roomLeft, roomRight)
        let shoulderHeight = stacked ? 2 * trigger.height + 8 * u : max(trigger.height, system)
        let laneLeft = eyeInner - outerLeft, laneRight = outerRight - eyeInnerRight
        let lift = sides.contains { hand, onLeft in (onLeft ? roomLeft - laneLeft : roomRight - laneRight) < hand.lowerSide * 0.8 }
        let upperRow = max(leftHand.upperSide, rightHand.upperSide)
        let lowerRow = max(leftHand.lowerSide, rightHand.lowerSide)

        func frame(_ onLeft: Bool, d: CGFloat, y: CGFloat, w: CGFloat, h: CGFloat) -> CGRect {
            CGRect(x: onLeft ? outerLeft + d : outerRight - d - w, y: y, width: w, height: h)
        }
        func blocked(_ r: CGRect) -> CGRect? { obstacles.first { $0.intersects(r) } }

        func shoulderPlace(_ onLeft: Bool, at y: CGFloat) -> (d: CGFloat, y: CGFloat) {
            let width = stacked ? stackWidth : rowWidth
            let room = onLeft ? roomLeft : roomRight
            var d: CGFloat = 0, row = y
            for _ in 0..<4 {
                guard let hit = blocked(frame(onLeft, d: d, y: row, w: width, h: shoulderHeight)) else { break }
                let inward = onLeft ? hit.maxX + 2 - outerLeft : outerRight - hit.minX + 2
                if inward + width <= room { d = inward } else { d = 0; row = hit.maxY + 2 }
            }
            return (d, row)
        }

        var lowerY = floor - lowerRow - (lift ? 38 : 0)
        var upperY = lowerY - 12 * u - upperRow
        var shoulderY = upperY - gapY - shoulderHeight
        let natural = (shoulderY, upperY)
        let minShoulder = max(shoulderPlace(true, at: top).y, shoulderPlace(false, at: top).y)
        if shoulderY < minShoulder {
            shoulderY = minShoulder
            upperY = shoulderY + shoulderHeight + gapY
            lowerY = max(lowerY, upperY + upperRow + 8 * u)
        } else {
            let spare = shoulderY - minShoulder
            let air = min(spare / 3, 20 * u)
            upperY = natural.1 - air
            shoulderY = natural.0 - 2 * air
        }
        for (onLeft, hand) in sides.map({ ($0.1, $0.0) }) {
            let r = frame(onLeft, d: 0, y: upperY + (upperRow - hand.upperSide) / 2, w: hand.upperSide, h: hand.upperSide)
            if let hit = blocked(r) { upperY = max(upperY, hit.maxY + 2) }
        }
        lowerY = max(lowerY, upperY + upperRow + 8 * u)

        var rows: [ShellPadPlacement] = []
        func add(_ control: ShellPadControl, _ group: String, _ label: String, _ r: CGRect) {
            rows.append(ShellPadPlacement(control: control, group: group, frame: r, label: label))
        }
        func place(_ control: ShellPadControl, side: CGFloat, centre: CGPoint) {
            let r = CGRect(x: centre.x - side / 2, y: centre.y - side / 2, width: side, height: side)
            switch control {
            case .stick(let left): add(control, left ? "lstick" : "rstick", left ? "L" : "R", r)
            case .dpad: add(.dpad, "dpad", "", r)
            default:
                let k = side / cluster, key = face * k
                let offsets = [CGPoint(x: 0, y: -1), CGPoint(x: 1, y: 0), CGPoint(x: 0, y: 1), CGPoint(x: -1, y: 0)]
                for (index, entry) in console.faces.enumerated() {
                    let c = CGPoint(x: centre.x + offsets[index].x * spread * k, y: centre.y + offsets[index].y * spread * k)
                    add(.button(entry.0), "face", entry.1, CGRect(x: c.x - key / 2, y: c.y - key / 2, width: key, height: key))
                }
            }
        }
        for (hand, onLeft) in sides {
            let room = onLeft ? roomLeft : roomRight
            let row = shoulderPlace(onLeft, at: shoulderY)
            var d = row.d
            if !stacked {
                for (button, group, label) in hand.shoulders {
                    add(.button(button), group, label, frame(onLeft, d: d, y: row.y + (shoulderHeight - trigger.height) / 2, w: trigger.width, h: trigger.height))
                    d += trigger.width + gapX
                }
                d += 10 * u - gapX
            } else {
                for (index, (button, group, label)) in hand.shoulders.enumerated() {
                    add(.button(button), group, label, frame(onLeft, d: d, y: row.y + CGFloat(index) * (trigger.height + 8 * u), w: trigger.width, h: trigger.height))
                }
                d += trigger.width + 10 * u
            }
            let small = max(22, min(30, 28 * u))
            if landscape {
                let key = frame(onLeft, d: d, y: row.y + (shoulderHeight - system) / 2, w: system, h: system)
                if xbox {
                    add(.button(onLeft ? .select : .start), onLeft ? "select" : "start", onLeft ? "Back" : "Start", key)
                } else {
                    add(.button(hand.system.0), hand.system.1, hand.system.2, key)
                }
                let x = lift ? 36 : (30 - small) / 2, y = lift ? floor - (30 + small) / 2 : floor - 36 - small
                let extra = CGRect(x: onLeft ? cornerLeft + x : cornerRight - x - small, y: y, width: small, height: small)
                if !xbox {
                    add(.extra(hand.extra.0), hand.extra.1, "", extra)
                } else if guide, !onLeft {
                    add(.extra(ShellX360Buttons.guide), "guide", "Guide", extra)
                }
            } else if xbox {
                if onLeft {
                    rows += x360SystemRow(mid: mid, y: row.y + shoulderHeight / 2, width: content.width - 28 - 2 * d, unit: u, guide: guide)
                }
            } else if room - d - system - small >= 8 * u {
                add(.button(hand.system.0), hand.system.1, hand.system.2, frame(onLeft, d: d, y: row.y + (shoulderHeight - system) / 2, w: system, h: system))
                let gap = max(8 * u, min(14 * u, (room - d - system - small) / 2))
                add(.extra(hand.extra.0), hand.extra.1, "", frame(onLeft, d: d + system + gap, y: row.y + (shoulderHeight - small) / 2, w: small, h: small))
            } else {
                let side = (shoulderHeight - 8 * u) / 2
                add(.button(hand.system.0), hand.system.1, hand.system.2, frame(onLeft, d: d, y: row.y, w: side, h: side))
                add(.extra(hand.extra.0), hand.extra.1, "", frame(onLeft, d: d, y: row.y + side + 8 * u, w: side, h: side))
            }

            let upperSide = min(hand.upperSide, max(room, hand.upperSide * 0.8))
            let upper = frame(onLeft, d: 0, y: upperY + (upperRow - upperSide) / 2, w: upperSide, h: upperSide)
            place(hand.upper, side: upperSide, centre: CGPoint(x: upper.midX, y: upper.midY))
            let lane = lift ? 0 : onLeft ? laneLeft : laneRight
            let inset = xbox ? max(lane, room * 0.20) : lane
            let lowerSide = min(hand.lowerSide, max(room - inset, hand.lowerSide * (xbox ? 0.65 : 0.8)))
            let lowerD = max(0, min(max(inset, upperSide * 0.3), room - lowerSide))
            let lower = frame(onLeft, d: lowerD, y: lowerY + (lowerRow - lowerSide) / 2, w: lowerSide, h: lowerSide)
            place(hand.lower, side: lowerSide, centre: CGPoint(x: lower.midX, y: lower.midY))
        }
        return rows
    }
}

enum ShellOffsetKey {
    static let home = 110, capture = 111
}

extension ShellPadArt {
    func nxSystemKey(_ group: String, size: CGSize, showMark: Bool) -> CALayer {
        let tone: ShellPadTone? = skin != .neon ? nil : ["minus": .lilac, "plus": .gold, "home": .sky, "capture": .rose][group]
        let body = letterFace("", size: size, tone: tone, line: false)
        guard showMark else { return body }
        let side = min(size.width, size.height), c = CGPoint(x: size.width / 2, y: size.height / 2), arm = side * 0.2
        let mark = UIBezierPath()
        switch group {
        case "home":
            mark.move(to: CGPoint(x: c.x - arm * 1.15, y: c.y - arm * 0.1)); mark.addLine(to: CGPoint(x: c.x, y: c.y - arm * 1.1))
            mark.addLine(to: CGPoint(x: c.x + arm * 1.15, y: c.y - arm * 0.1))
            mark.move(to: CGPoint(x: c.x - arm * 0.75, y: c.y - arm * 0.35)); mark.addLine(to: CGPoint(x: c.x - arm * 0.75, y: c.y + arm))
            mark.addLine(to: CGPoint(x: c.x + arm * 0.75, y: c.y + arm)); mark.addLine(to: CGPoint(x: c.x + arm * 0.75, y: c.y - arm * 0.35))
        case "capture":
            mark.append(UIBezierPath(ovalIn: CGRect(x: c.x - arm, y: c.y - arm, width: 2 * arm, height: 2 * arm)))
        default:
            mark.move(to: CGPoint(x: c.x - arm, y: c.y)); mark.addLine(to: CGPoint(x: c.x + arm, y: c.y))
            if group == "plus" { mark.move(to: CGPoint(x: c.x, y: c.y - arm)); mark.addLine(to: CGPoint(x: c.x, y: c.y + arm)) }
        }
        let width = group == "minus" || group == "plus" ? max(2, side * 0.09) : max(1.5, side * 0.06)
        let layer = ShellPadArt.shape(mark, fill: nil, stroke: ink(tone), width: width)
        layer.frame = CGRect(origin: .zero, size: size)
        if group == "capture" {
            let dot = arm * 0.42
            layer.addSublayer(ShellPadArt.shape(UIBezierPath(ovalIn: CGRect(x: c.x - dot, y: c.y - dot, width: 2 * dot, height: 2 * dot)), fill: ink(tone), stroke: nil, width: 0))
        }
        body.addSublayer(layer)
        return body
    }
}
