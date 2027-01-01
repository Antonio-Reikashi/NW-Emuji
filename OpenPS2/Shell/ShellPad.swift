// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import UIKit

enum ShellPadSkin: String, CaseIterable, Identifiable {
    case seta, niji, sakura, kintsugi, linea, fantasma
    case neon, ukiyoe, ryujin, hoshizora, hanabi, sumie, kitsunebi
    var id: String { rawValue }
    var title: String {
        switch self {
        case .seta: "Seta"
        case .niji: "Niji Hikari"
        case .sakura: "Sakura"
        case .kintsugi: "Kintsugi"
        case .linea: "Linea"
        case .fantasma: "Fantasma"
        case .neon: "Neon Tokyo"
        case .ukiyoe: "Ukiyo-e"
        case .ryujin: "Ryūjin"
        case .hoshizora: "Hoshizora"
        case .hanabi: "Hanabi"
        case .sumie: "Sumi-e"
        case .kitsunebi: "Kitsune-bi"
        }
    }
    var subtitle: String {
        switch self {
        case .seta: "Come il launcher di Nihon-go Wayfinder"
        case .niji: "Epica: ogni tasto brilla del suo colore"
        case .sakura: "Epica: petali di luce rosa"
        case .kintsugi: "Epica: lacca nera e oro"
        case .linea: "Minimale: solo contorni"
        case .fantasma: "Minimale: quasi invisibile"
        case .neon: "Leggendaria: tubi al neon magenta e ciano"
        case .ukiyoe: "Leggendaria: onde d'indaco su carta washi"
        case .ryujin: "Leggendaria: scaglie di giada e oro del drago"
        case .hoshizora: "Leggendaria: aurora e stelle nel cielo notturno"
        case .hanabi: "Leggendaria: lacca scura, scintille a ogni tocco"
        case .sumie: "Leggendaria: pennellate d'inchiostro bianco"
        case .kitsunebi: "Leggendaria: fuochi fatui blu della volpe"
        }
    }
    var isMinimal: Bool { self == .linea || self == .fantasma }
}

enum ShellPadLayout: String, CaseIterable, Identifiable {
    case classic, compact, wide
    var id: String { rawValue }
    var title: String {
        switch self { case .classic: "Classico"; case .compact: "Compatto"; case .wide: "Ampio" }
    }
    var scale: CGFloat { switch self { case .classic: 1; case .compact: 0.86; case .wide: 1.14 } }
}

struct ShellPadSettings {
    static var opacity: CGFloat { CGFloat(UserDefaults.standard.object(forKey: "nw.pad.opacity") as? Double ?? 0.9) }
    static var scale: CGFloat { CGFloat(UserDefaults.standard.object(forKey: "nw.pad.scale") as? Double ?? 1.0) }
    static var skin: ShellPadSkin { ShellPadSkin(rawValue: UserDefaults.standard.string(forKey: "nw.pad.skin") ?? "") ?? .seta }
    static var layout: ShellPadLayout { ShellPadLayout(rawValue: UserDefaults.standard.string(forKey: "nw.pad.layout") ?? "") ?? .classic }
}

struct ShellPadFrames {
    var landscape = false
    var picture = CGRect.zero
    var l2 = CGRect.zero, l1 = CGRect.zero, r2 = CGRect.zero, r1 = CGRect.zero
    var select = CGRect.zero, start = CGRect.zero
    var comboL = CGRect.zero, comboR = CGRect.zero, comboAll = CGRect.zero
    var faceCenter = CGPoint.zero, face: CGFloat = 0, faceGap: CGFloat = 0
    var dpad = CGRect.zero, leftStick = CGRect.zero, rightStick = CGRect.zero
    var chromeLeft = CGRect.zero, chromeRight = CGRect.zero
    var fastForward = CGRect.zero, analog = CGRect.zero
    var edge = false
    var liveBand = CGRect.zero
    var fps = CGRect.zero, battery = CGRect.zero
    var eye = CGRect.zero
}

enum ShellPadGeometry {
    static let pictureMargin: CGFloat = 8
    static let portraitBar: CGFloat = 44
    static let chromeButton: CGFloat = 34

    nonisolated(unsafe) static var aspectGame: String?
    static var aspect: CGFloat? {
        let global = ARMSX2Bridge.getINIString("EmuCore/GS", key: "AspectRatio", defaultValue: "Auto 4:3/3:2")
        let value = aspectGame.map { ARMSX2Bridge.getPerGameINIString("EmuCore/GS", key: "AspectRatio", defaultValue: global, forISO: $0) } ?? global
        return switch value {
        case "Stretch": nil
        case "16:9": 16 / 9
        case "10:7": 10 / 7
        default: 4 / 3
        }
    }

    static func pictureAspect(_ console: ShellConsole) -> CGFloat? { console == .ps2 ? aspect : console.aspect }
    static func isMirrored(_ console: ShellConsole) -> Bool {
        console == .ps2 ? UserDefaults.standard.bool(forKey: "nw.pad.mirrored") : ShellConsoleOptions(console: console).flag("mirrored")
    }

    static let fixedWhenMirrored: Set<String> = ["comboAll", "analog"]

    static func portraitContent(size: CGSize, safe: UIEdgeInsets) -> (x: CGFloat, width: CGFloat) {
        (safe.left, max(1, size.width - safe.left - safe.right))
    }
    static func sides(_ safe: UIEdgeInsets, landscape: Bool) -> (left: CGFloat, right: CGFloat) {
        guard landscape, safe.left != safe.right else { return (safe.left, safe.right) }
        let side = max(safe.left, safe.right)
        return (side, side)
    }
    static func edges(_ safe: UIEdgeInsets, landscape: Bool) -> (left: CGFloat, right: CGFloat) {
        guard landscape, safe.left != safe.right else { return (max(safe.left * 0.8, 14), max(safe.right * 0.8, 14)) }
        let edge = max(safe.left, safe.right) + 8
        return (edge, edge)
    }
    static func mirrorAxis(size: CGSize, safe: UIEdgeInsets) -> CGFloat {
        guard size.height >= size.width else { return size.width }
        let content = portraitContent(size: size, safe: safe)
        return 2 * content.x + content.width
    }

    static func frames(size: CGSize, safe: UIEdgeInsets, layout: ShellPadLayout = ShellPadSettings.layout,
                       userScale: CGFloat = ShellPadSettings.scale, controller: Bool = false, padHidden: Bool = false,
                       console: ShellConsole = .ps2) -> ShellPadFrames {
        if controller || padHidden { return keyless(size: size, safe: safe, controller: controller, console: console) }
        let mirrored = isMirrored(console)
        func at(_ fit: CGFloat) -> ShellPadFrames { frames(size: size, safe: safe, layout: layout, userScale: userScale, fit: fit, console: console) }
        func fits(_ fit: CGFloat, gap: CGFloat) -> Bool { Self.fits(at(fit), size: size, safe: safe, mirrored: mirrored, minimumGap: gap) }
        if fits(1, gap: 0.01) { return at(1) }
        var largest: CGFloat = 1
        while largest > 0.2, !fits(largest, gap: 1) { largest -= 0.02 }
        var fit = largest
        while fit >= largest * 0.85 - 0.001 {
            if fits(fit, gap: 4) { return at(fit) }
            fit -= 0.02
        }
        return at(largest)
    }

    static func keyless(size: CGSize, safe: UIEdgeInsets, controller: Bool, console: ShellConsole = .ps2) -> ShellPadFrames {
        let ratio = pictureAspect(console)
        let c = ShellSessionLayout.frames(size: size, safe: safe, aspect: ratio ?? 4 / 3, physical: controller, padHidden: !controller,
                                          controller: controller, stretch: ratio == nil)
        var f = ShellPadFrames()
        f.landscape = c.landscape; f.picture = c.picture; f.edge = c.edge
        f.chromeLeft = c.chromeLeft; f.chromeRight = c.chromeRight; f.fastForward = c.fastForward
        f.liveBand = c.liveBand; f.fps = c.fps; f.battery = c.battery; f.eye = c.eye
        return f
    }

    static func fits(_ f: ShellPadFrames, size: CGSize, safe: UIEdgeInsets, mirrored: Bool, minimumGap: CGFloat) -> Bool {
        var keys: [(group: String, frame: CGRect)] = [("l2", f.l2), ("l1", f.l1), ("r2", f.r2), ("r1", f.r1), ("comboL", f.comboL),
                                                       ("comboR", f.comboR), ("comboAll", f.comboAll), ("select", f.select), ("start", f.start),
                                                       ("dpad", f.dpad), ("lstick", f.leftStick), ("rstick", f.rightStick)]
            + (f.analog.isEmpty ? [] : [("analog", f.analog)])
        for (dx, dy) in [(0.0, -1.0), (1.0, 0.0), (0.0, 1.0), (-1.0, 0.0)] {
            let c = CGPoint(x: f.faceCenter.x + CGFloat(dx) * f.faceGap, y: f.faceCenter.y + CGFloat(dy) * f.faceGap)
            keys.append(("face", CGRect(x: c.x - f.face / 2, y: c.y - f.face / 2, width: f.face, height: f.face)))
        }
        func union(_ group: String) -> CGRect { keys.filter { $0.group == group }.reduce(CGRect.null) { $0.union($1.frame) } }
        if mirrored {
            for group in Set(keys.map(\.group)) where !fixedWhenMirrored.contains(group) {
                let frame = union(group), dx = mirrorAxis(size: size, safe: safe) - frame.maxX - frame.minX
                for i in keys.indices where keys[i].group == group { keys[i].frame = keys[i].frame.offsetBy(dx: dx, dy: 0) }
            }
        }
        let eye = ShellConsoleGeometry.visibilityKey(size: size, inset: safe, controls: keys.map(\.frame), select: union("select"),
                                                     start: union("start"), reserved: [], padArea: false)
        keys.append(("visibility", eye.frame))
        let picture = f.landscape ? f.picture.insetBy(dx: min(f.picture.width * 0.24, 160), dy: 0) : f.picture
        var chrome = [f.chromeLeft, f.chromeRight, f.fastForward].filter { !$0.isEmpty } + [f.fps, f.battery].filter { !$0.isEmpty }
        if f.landscape {
            let column = f.fastForward.isEmpty ? f.chromeLeft : f.chromeLeft.union(f.fastForward)
            chrome.append(CGRect(x: f.chromeLeft.midX - 22, y: column.minY, width: 44, height: column.height))
        }
        let screen = CGRect(origin: .zero, size: size), bottom = size.height - max(8, safe.bottom)
        for key in keys where !screen.contains(key.frame) || key.frame.maxY > bottom + 0.5 || key.frame.intersects(picture)
            || chrome.contains(where: key.frame.intersects) { return false }
        func radius(_ key: (group: String, frame: CGRect)) -> CGFloat {
            let side = min(key.frame.width, key.frame.height)
            if ["dpad", "lstick", "rstick", "visibility"].contains(key.group) { return side / 2 }
            return key.group == "face" ? min(19, side * 0.36) : min(12, side * 0.42)
        }
        for i in keys.indices {
            for j in keys.indices where j > i {
                let ra = radius(keys[i]), rb = radius(keys[j])
                let a = keys[i].frame.insetBy(dx: ra, dy: ra), b = keys[j].frame.insetBy(dx: rb, dy: rb)
                let dx = max(0, b.minX - a.maxX, a.minX - b.maxX), dy = max(0, b.minY - a.maxY, a.minY - b.maxY)
                if (dx * dx + dy * dy).squareRoot() - ra - rb < minimumGap { return false }
            }
        }
        return true
    }

    static func frames(size: CGSize, safe: UIEdgeInsets, layout: ShellPadLayout, userScale: CGFloat, fit: CGFloat,
                       console: ShellConsole = .ps2) -> ShellPadFrames {
        var f = ShellPadFrames()
        guard size.width > 0, size.height > 0 else { return f }
        f.landscape = size.width > size.height
        let content = f.landscape ? (x: CGFloat(0), width: size.width) : portraitContent(size: size, safe: safe)
        let ox = content.x, w = content.width
        let u = min(w, size.height) / 402 * userScale * layout.scale * fit
        let m = pictureMargin
        let ratio = pictureAspect(console)
        let pill = CGSize(width: 60 * u, height: 24 * u)
        if f.landscape {
            let sideInset = sides(safe, landscape: true), sideEdge = edges(safe, landscape: true)
            let leftEdge = sideEdge.left, rightEdge = size.width - sideEdge.right
            let shoulder = CGSize(width: 76 * u, height: 28 * u), gapY = 6 * u
            let height = size.height - 2 * m
            let button = chromeButton
            let edge = ShellEdgeChrome.frames(size: size, safe: safe)
            f.edge = edge != nil
            let keep = edge.map { ShellEdgeChrome.keepOut($0.left, $0.fast) } ?? 0
            var shoulderLeft = max(leftEdge + 4, keep), shoulderRight = min(rightEdge - 4, size.width - keep)
            let chromeEdge = edge != nil ? max(shoulderLeft, size.width - shoulderRight) + shoulder.width + 8
                                         : max(leftEdge, size.width - rightEdge) + 4 + shoulder.width + 6 + chromeButton + 8
            var maxWidth = min(size.width - sideInset.left - sideInset.right, size.width - 2 * chromeEdge)
            let compact = edge == nil && maxWidth < size.width * 0.45
            let outerColumn = leftEdge + ShellEdgeChrome.column + 6
            if compact {
                maxWidth = size.width - 2 * outerColumn
                shoulderLeft = outerColumn; shoulderRight = size.width - outerColumn
            }
            let width = ratio.map { min(maxWidth, height * $0) } ?? maxWidth
            f.picture = CGRect(x: (size.width - width) / 2, y: m, width: width, height: height)
            let edgeButtons = edge.map { [$0.left, $0.right, $0.fast] } ?? []
            if ShellStatusStrip.needsRoom(size: size, safe: safe, picture: f.picture, chrome: edgeButtons) {
                let top = ShellStatusStrip.top(safe, m), lower = size.height - m - top
                let narrower = ratio.map { min(maxWidth, lower * $0) } ?? maxWidth
                f.picture = CGRect(x: (size.width - narrower) / 2, y: top, width: narrower, height: lower)
            }
            let railTop = ShellStatusStrip.shown ? max(10 * u, ShellStatusStrip.top(safe, 0, size: size)) : 10 * u
            f.l2 = CGRect(x: shoulderLeft, y: railTop, width: shoulder.width, height: shoulder.height)
            f.l1 = f.l2.offsetBy(dx: 0, dy: shoulder.height + gapY)
            f.r2 = CGRect(x: shoulderRight - shoulder.width, y: f.l2.minY, width: shoulder.width, height: shoulder.height)
            f.r1 = f.r2.offsetBy(dx: 0, dy: shoulder.height + gapY)
            let innerLeft = CGRect(x: f.l2.maxX + 6, y: f.l2.minY, width: button, height: button)
            let innerRight = CGRect(x: f.r2.minX - 6 - button, y: f.r2.minY, width: button, height: button)
            let outerLeft = CGRect(x: leftEdge + (ShellEdgeChrome.column - button) / 2, y: f.l2.minY, width: button, height: button)
            let outerRight = CGRect(x: size.width - outerLeft.maxX, y: f.l2.minY, width: button, height: button)
            f.chromeLeft = edge?.left ?? (compact ? outerLeft : innerLeft)
            f.chromeRight = edge?.right ?? (compact ? outerRight : innerRight)
            f.fastForward = edge.map { ShellEdgeChrome.fastForwardOverlay(size: size, safe: safe) ?? $0.fast } ?? ShellFastForwardPlacement.under(f.chromeLeft)
            let combo = CGSize(width: shoulder.width, height: 22 * u)
            f.comboL = CGRect(x: f.l1.minX, y: f.l1.maxY + gapY, width: combo.width, height: combo.height)
            f.comboR = CGRect(x: f.r1.minX, y: f.r1.maxY + gapY, width: combo.width, height: combo.height)
            let pillAnchor = compact ? outerRight : innerRight
            f.comboAll = CGRect(x: pillAnchor.midX - 22 * u, y: pillAnchor.maxY + 8 * u, width: 44 * u, height: combo.height)
            if !compact { f.comboAll.origin.x = min(f.comboAll.minX, f.r1.minX - 1 - f.comboAll.width) }
            if console == .ps1 {
                f.analog = f.comboAll.offsetBy(dx: 0, dy: combo.height + gapY)
                f.analog.size.width = 58 * u
                f.analog.origin.x = f.comboAll.maxX - f.analog.width
            }

            let dpad = 132 * u, face = 50 * u, gap = face * 0.9
            f.face = face; f.faceGap = gap
            let leftCenter = (leftEdge + f.picture.minX) / 2, rightCenter = (rightEdge + f.picture.maxX) / 2
            let cluster = max(dpad, 2 * gap + face)
            let dpadX = max(leftCenter, leftEdge + dpad / 2 + 2), faceX = min(rightCenter, rightEdge - (gap + face / 2) - 2)
            var clusterTop = max(f.comboL.maxY, f.comboAll.maxY, f.analog.maxY) + 10 * u
            let mirrored = isMirrored(console)
            let reach = mirrored ? (size.width - faceX - gap - face / 2, size.width - faceX + gap + face / 2) : (dpadX - dpad / 2, dpadX + dpad / 2)
            let column = f.fastForward.isEmpty ? f.chromeLeft : f.chromeLeft.union(f.fastForward)
            if reach.0 < column.maxX + 4, reach.1 > column.minX - 4 {
                clusterTop = max(clusterTop, column.maxY + 6)
            }
            let clusterY = clusterTop + cluster / 2
            f.dpad = CGRect(x: dpadX - dpad / 2, y: clusterY - dpad / 2, width: dpad, height: dpad)
            f.faceCenter = CGPoint(x: faceX, y: clusterY)

            let bottom = size.height - max(safe.bottom, 8)
            f.select = CGRect(x: dpadX - pill.width / 2, y: bottom - pill.height, width: pill.width, height: pill.height)
            f.start = CGRect(x: faceX - pill.width / 2, y: f.select.minY, width: pill.width, height: pill.height)
            let stick = max(64 * u, min(100 * u, f.select.minY - 6 * u - (clusterY + cluster / 2 + 6 * u)))
            let stickY = f.select.minY - 6 * u - stick / 2
            f.leftStick = CGRect(x: dpadX - stick / 2, y: stickY - stick / 2, width: stick, height: stick)
            f.rightStick = CGRect(x: faceX - stick / 2, y: stickY - stick / 2, width: stick, height: stick)
            let eyeLeft = CGRect(x: leftEdge + 2 - 1, y: bottom - 30 - 1, width: 32, height: 32)
            let eyeRight = CGRect(x: rightEdge - 2 - 30 - 1, y: bottom - 30 - 1, width: 32, height: 32)
            func reaches(_ key: KeyPath<ShellPadFrames, CGRect>, _ box: CGRect) -> Bool {
                let r = f[keyPath: key]
                guard key == \ShellPadFrames.leftStick || key == \ShellPadFrames.rightStick else { return r.intersects(box) }
                let dx = max(box.minX - r.midX, 0, r.midX - box.maxX), dy = max(box.minY - r.midY, 0, r.midY - box.maxY)
                return (dx * dx + dy * dy).squareRoot() < r.width / 2
            }
            if reaches(\.select, eyeLeft) { f.select.origin.x = eyeLeft.maxX }
            if reaches(\.leftStick, eyeLeft) {
                let dy = max(0, eyeLeft.minY - f.leftStick.midY), reach = (pow(f.leftStick.width / 2, 2) - dy * dy).squareRoot()
                f.leftStick.origin.x = eyeLeft.maxX + reach - f.leftStick.width / 2
            }
            if reaches(\.start, eyeRight) { f.start.origin.x = eyeRight.minX - f.start.width }
            if reaches(\.rightStick, eyeRight) {
                let dy = max(0, eyeRight.minY - f.rightStick.midY), reach = (pow(f.rightStick.width / 2, 2) - dy * dy).squareRoot()
                f.rightStick.origin.x = eyeRight.minX - reach - f.rightStick.width / 2
            }
            let band = ShellLiveText.reserve(landscape: true)
            if band > 0 {
                let full = f.picture, h = full.height - band - 6
                let w = ratio.map { min(full.width, h * $0) } ?? full.width
                f.picture = CGRect(x: full.midX - w / 2, y: full.minY, width: w, height: h)
                let inset = min(full.width * 0.24, 160)
                f.liveBand = CGRect(x: full.minX + inset, y: f.picture.maxY + 6, width: full.width - 2 * inset, height: band)
            }
            (f.fps, f.battery) = ShellStatusStrip.rects(size: size, safe: safe, picture: f.picture, chrome: edgeButtons)
        } else {
            let width = w - 2 * m
            let height = ratio.map { width / $0 } ?? width * 3 / 4
            f.picture = CGRect(x: ox + m, y: ShellStatusStrip.top(safe, 4), width: width, height: height)
            (f.fps, f.battery) = ShellStatusStrip.rects(size: size, safe: safe, picture: f.picture)
            let band = ShellSessionLayout.portraitBand(size: size, safe: safe)
            if band > 0 { f.liveBand = CGRect(x: ox + m, y: f.picture.maxY + 6, width: width, height: band) }
            let barY = f.picture.maxY + 6 + (band > 0 ? band + 4 : 0)
            f.chromeLeft = CGRect(x: ox + 16, y: barY, width: w / 2 - 16, height: portraitBar - 4)
            f.chromeRight = CGRect(x: ox + w / 2, y: barY, width: w / 2 - 14, height: portraitBar - 4)

            let area = CGRect(x: ox, y: barY + portraitBar, width: w, height: size.height - (barY + portraitBar) - max(safe.bottom, 8))
            let margin = 14 * u, gapY = 6 * u
            let shoulder = CGSize(width: 88 * u, height: 28 * u)
            f.l2 = CGRect(x: ox + margin, y: area.minY + 4 * u, width: shoulder.width, height: shoulder.height)
            f.l1 = f.l2.offsetBy(dx: 0, dy: shoulder.height + gapY)
            f.r2 = CGRect(x: ox + w - margin - shoulder.width, y: f.l2.minY, width: shoulder.width, height: shoulder.height)
            f.r1 = f.r2.offsetBy(dx: 0, dy: shoulder.height + gapY)
            var combo = CGSize(width: 54 * u, height: 26 * u)
            let comboY = (f.l2.minY + f.l1.maxY) / 2 - combo.height / 2
            let room = f.r2.minX - f.l2.maxX
            var spacing = min(10 * u, (room - 3 * combo.width) / 4)
            if spacing < 4 { spacing = 4; combo.width = max(1, (room - 4 * spacing) / 3) }
            let middle = (f.l2.maxX + f.r2.minX) / 2
            f.comboAll = CGRect(x: middle - combo.width / 2, y: comboY, width: combo.width, height: combo.height)
            f.comboL = f.comboAll.offsetBy(dx: -(combo.width + spacing), dy: 0)
            f.comboR = f.comboAll.offsetBy(dx: combo.width + spacing, dy: 0)

            f.select = CGRect(x: ox + w / 2 - pill.width - 8 * u, y: area.maxY - pill.height - 2 * u, width: pill.width, height: pill.height)
            f.start = f.select.offsetBy(dx: pill.width + 16 * u, dy: 0)
            var stick = 108 * u
            let face = 56 * u, gap = face * 0.88, dpad = 144 * u
            f.face = face; f.faceGap = gap
            let cluster = max(dpad, 2 * gap + face)
            let top = f.l1.maxY + 10 * u, floor = f.select.minY - 6 * u
            if cluster + stick + 12 * u > floor - top { stick = max(70 * u, floor - top - cluster - 12 * u) }
            let sticksY = floor - stick / 2
            let clusterY = (top + (sticksY - stick / 2)) / 2
            f.dpad = CGRect(x: ox + margin + 4 * u, y: clusterY - dpad / 2, width: dpad, height: dpad)
            f.faceCenter = CGPoint(x: ox + w - margin - 4 * u - gap - face / 2, y: clusterY)
            f.leftStick = CGRect(x: ox + w * 0.25 - stick / 2, y: sticksY - stick / 2, width: stick, height: stick)
            f.rightStick = CGRect(x: ox + w * 0.75 - stick / 2, y: sticksY - stick / 2, width: stick, height: stick)
            if console == .ps1 { f.analog = CGRect(x: ox + w / 2 - 34 * u, y: sticksY - 13 * u, width: 68 * u, height: 26 * u) }
        }
        return f
    }
}

enum ShellPadCustom {
    static let changed = Notification.Name("WayfinderPadCustomChanged")
    private static func key(_ landscape: Bool, _ layout: ShellPadLayout, _ console: ShellConsole, sizes: Bool = false) -> String { (sizes ? "nw.pad.size." : "nw.pad.custom.") + (console == .ps2 ? "" : console.rawValue + ".") + "\(landscape ? "l" : "p").\(layout.rawValue)" }
    static func load(landscape: Bool, layout: ShellPadLayout, console: ShellConsole = .ps2) -> [String: CGPoint] {
        guard let raw = UserDefaults.standard.dictionary(forKey: key(landscape, layout, console)) as? [String: [Double]] else { return [:] }
        return raw.compactMapValues { $0.count == 2 ? CGPoint(x: $0[0], y: $0[1]) : nil }
    }
    static func save(_ points: [String: CGPoint], landscape: Bool, layout: ShellPadLayout, console: ShellConsole = .ps2) {
        UserDefaults.standard.set(points.mapValues { [Double($0.x), Double($0.y)] }, forKey: key(landscape, layout, console))
        NotificationCenter.default.post(name: changed, object: nil)
    }
    static func sizes(landscape: Bool, layout: ShellPadLayout, console: ShellConsole = .ps2) -> [String: CGFloat] {
        guard let raw = UserDefaults.standard.dictionary(forKey: key(landscape, layout, console, sizes: true)) else { return [:] }
        return raw.compactMapValues { ($0 as? NSNumber).map { CGFloat($0.doubleValue) } }
            .filter { $0.value.isFinite && $0.value >= ShellPadSizing.smallest && $0.value <= ShellPadSizing.largest }
    }
    static func saveSizes(_ sizes: [String: CGFloat], landscape: Bool, layout: ShellPadLayout, console: ShellConsole = .ps2) {
        let kept = sizes.filter { $0.value != 1 }.mapValues { (Double($0) * 100).rounded() / 100 }
        let name = key(landscape, layout, console, sizes: true)
        if kept.isEmpty { UserDefaults.standard.removeObject(forKey: name) } else { UserDefaults.standard.set(kept, forKey: name) }
        NotificationCenter.default.post(name: changed, object: nil)
    }
    static func reset(landscape: Bool? = nil, layout: ShellPadLayout? = nil, console: ShellConsole = .ps2) {
        for l in (landscape.map { [$0] } ?? [true, false]) {
            for p in (layout.map { [$0] } ?? ShellPadLayout.allCases) {
                for sizes in [false, true] { UserDefaults.standard.removeObject(forKey: key(l, p, console, sizes: sizes)) }
            }
        }
        NotificationCenter.default.post(name: changed, object: nil)
    }
    static func isCustomized(landscape: Bool, layout: ShellPadLayout) -> Bool {
        !load(landscape: landscape, layout: layout).isEmpty || !sizes(landscape: landscape, layout: layout).isEmpty
    }
}

@MainActor
final class ShellPadView: UIView {
    private typealias Control = ShellPadControl
    private typealias Draw = (ShellPadArt, CGSize) -> CALayer
    private struct Element {
        let control: Control
        let group: String
        let label: String
        var home: CGRect
        var frame: CGRect
        var layer: CALayer
        var tone: ShellPadTone? = nil
        let draw: Draw
    }

    private var elements: [Element] = []
    var controlFrames: [CGRect] { elements.map(\.frame) }
    var retired = false {
        didSet { if retired, !oldValue { isHidden = true } }
    }
    private var touches: [UITouch: Control] = [:]
    private var stickOrigin: [Bool: CGPoint] = [:]
    private var lastStickTap: [Bool: TimeInterval] = [:]
    private var nxStickStart: [UITouch: TimeInterval] = [:]
    private var nxStickTaps: [Bool: TimeInterval] = [:]
    private var nxClicks: Set<UITouch> = []
    private var pressed: Set<Int> = []
    private var held: Set<Int> = []
    private lazy var turbo = ShellTurboLine { [weak self] in self?.update() }
    private var knobs: [Bool: CALayer] = [:]
    private var knobArt: [Bool: Draw] = [:]
    private var outlines: [String: CAShapeLayer] = [:]
    private var legendSkin: ShellPadSkin?
    var analogLight = false { didSet { if analogLight != oldValue { drawAnalogLight() } } }
    private func drawAnalogLight() {
        guard let element = elements.first(where: { $0.group == "analog" }) else { return }
        element.layer.sublayers?.filter { $0.name == "analog.light" }.forEach { $0.removeFromSuperlayer() }
        let side = max(4, element.layer.bounds.height * 0.17), light = CALayer()
        light.name = "analog.light"
        light.frame = CGRect(x: (element.layer.bounds.width - side) / 2, y: max(1.5, side * 0.45), width: side, height: side)
        light.cornerRadius = side / 2
        light.backgroundColor = (analogLight ? UIColor(red: 1, green: 0.27, blue: 0.22, alpha: 1) : UIColor(white: 0.5, alpha: 0.35)).cgColor
        CATransaction.begin(); CATransaction.setDisableActions(true)
        element.layer.addSublayer(light)
        CATransaction.commit()
    }
    private var lit: [Int: Set<String>] = [:]
    private var fingers: [UITouch] = []
    private var drag: (touch: UITouch, group: String, start: CGPoint, last: CGPoint, moving: Bool)?
    private var pinch: (distance: CGFloat, sizes: [String: CGFloat])?
    private var chosen: String?
    private var sizes: [String: CGFloat] = [:]
    private var steps: (base: [String: CGFloat], factor: CGFloat)?
    private var chrome: [CGRect] = []
    private var builtSize = CGSize.zero
    var reserved: [CGRect] = [] { didSet { if reserved != oldValue { setNeedsLayout() } } }
    var console: ShellConsole = .ps2 { willSet { if newValue != console { releaseAll() } } didSet { if oldValue != console { setNeedsLayout() } } }
    var input: ((Set<Int>, CGPoint, CGPoint) -> Void)?
    var keyboardRequested: (() -> Void)?
    var typed: ((Set<Int>) -> Void)?
    var keyLabels: [Int: String] = [:] { didSet { if keyLabels != oldValue { setNeedsLayout() } } }
    var keyboardInput = true
    var swapsKeyboardFaces = false
    var game: String? { didSet { if game != oldValue { setNeedsLayout() } } }
    var pictureOverride: CGRect? { didSet { if pictureOverride != oldValue { setNeedsLayout() } } }
    var session: ShellChromeFrames? { didSet { if session != oldValue { setNeedsLayout() } } }
    private var options: ShellConsoleOptions { ShellConsoleOptions(console: console) }
    var skinOverride: ShellPadSkin?
    var safe: UIEdgeInsets? { didSet { if safe != oldValue { setNeedsLayout() } } }
    var layoutOverride: ShellPadLayout?
    var editing = false {
        didSet {
            guard editing != oldValue else { return }
            releaseAll()
            chosen = nil; steps = nil
            if editing { ShellPadEditor.shared.attach(self) } else { ShellPadEditor.shared.detach(self) }
            setNeedsLayout()
        }
    }

    override init(frame: CGRect) {
        super.init(frame: frame)
        isMultipleTouchEnabled = true
        backgroundColor = .clear
        NotificationCenter.default.addObserver(self, selector: #selector(customChanged), name: ShellPadCustom.changed, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(customChanged), name: ShellLiveText.layoutChanged, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(motionChanged), name: UIAccessibility.reduceMotionStatusDidChangeNotification, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(motionChanged), name: .NSProcessInfoPowerStateDidChange, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(motionChanged), name: ProcessInfo.thermalStateDidChangeNotification, object: nil)
        registerForTraitChanges([UITraitDisplayScale.self]) { (pad: ShellPadView, _) in pad.setNeedsLayout() }
        ShellKeyboardPad.shared.register(self)
    }
    @objc private nonisolated func motionChanged() { DispatchQueue.main.async { [weak self] in self?.setNeedsLayout() } }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    @objc private func customChanged() {
        steps = nil
        if fingers.isEmpty { setNeedsLayout() }
    }
    var gamePicture: CGRect? { didSet { if gamePicture != oldValue { updateKeptPicture() } } }
    var isMoving: Bool { editing || (legendSkin != nil && ambientLive && !ambientResting) }

    private func updateKeptPicture() {
        let over = gamePicture.map { game in elements.contains { $0.frame.insetBy(dx: -14, dy: -14).intersects(game) } } ?? false
        let keep = over && !isHidden && !isMoving
        layer.rasterizationScale = max(1, traitCollection.displayScale)
        if layer.shouldRasterize != keep { layer.shouldRasterize = keep }
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        if editing, !fingers.isEmpty, bounds.size == builtSize { return }
        rebuild(); updateKeptPicture()
#if NW_TOOLS_DEV_IMPORT
        demoPress()
#endif
    }

#if NW_TOOLS_DEV_IMPORT
    private var demoTimer: Timer?
    private func demoPress() {
        demoTimer?.invalidate(); demoTimer = nil
        guard legendSkin != nil, ProcessInfo.processInfo.arguments.contains("--nw-pad-demo-press") else { return }
        demoTick()
        demoTimer = Timer.scheduledTimer(withTimeInterval: 0.7, repeats: true) { [weak self] _ in MainActor.assumeIsolated { self?.demoTick() } }
    }
    private func demoTick() {
        guard let skin = legendSkin else { return }
        let held: Set<Int> = [ARMSX2PadButton.cross.rawValue, ARMSX2PadButton.R1.rawValue, ARMSX2PadButton.up.rawValue]
        CATransaction.begin(); CATransaction.setDisableActions(true)
        lit.removeAll()
        for element in elements { ShellPadLegend.setPressed(element.layer, false, squeeze: true) }
        updateLegendPress(skin, now: held, combos: [])
        if let knob = knobs[true] { ShellPadLegend.setPressed(knob, true, squeeze: false) }
        CATransaction.commit()
    }
#endif
    func refreshAppearance() { setNeedsLayout() }

    private var landscape: Bool { bounds.width > bounds.height }
    private var layoutPreset: ShellPadLayout { layoutOverride ?? options.layout }

    private func rebuild() {
        if !touches.isEmpty || !fingers.isEmpty { releaseAll() }
        layer.sublayers?.forEach { $0.removeFromSuperlayer() }
        ambientResting = false
        defer { if legendSkin != nil, ambientLive { scheduleAmbientRest() } }
        if !editing { accessibilityElements = nil }
        elements.removeAll(); knobs.removeAll(); knobArt.removeAll(); sizes.removeAll(); chrome.removeAll(); knobTargets.removeAll(); outlines.removeAll(); lit.removeAll()
        let size = bounds.size
        builtSize = size
        guard size.width > 0, size.height > 0 else { return }
        let skin = skinOverride ?? options.skin
        legendSkin = skin.isLegendary ? skin : nil
        let padOpacity = options.opacity(landscape: size.width > size.height)
        alpha = editing ? 1 : (skin == .fantasma ? min(padOpacity, 0.55) : padOpacity)

        if !editing, !options.padVisible {
            alpha = 1
            addVisibilityKey(hidden: true, size: size, inset: safe ?? safeAreaInsets,
                             at: ShellSessionLayout.hiddenEye(size: size, safe: safe ?? safeAreaInsets, n3ds: console == .n3ds))
            let corner = groupFrame("visibility")
            applyCustom(["visibility"], size: size)
            applySizes(["visibility"])
            let eye = groupFrame("visibility")
            if reserved.contains(where: { $0.insetBy(dx: -4, dy: -4).intersects(eye) }) {
                move("visibility", by: CGPoint(x: corner.midX - eye.midX, y: corner.midY - eye.midY))
            }
            return
        }

        if console != .ps2 && console != .ps1 { rebuildConsole(); return }
        let f = console == .ps2 ? ShellPadGeometry.frames(size: size, safe: safe ?? safeAreaInsets, layout: layoutPreset)
            : ShellPadGeometry.frames(size: size, safe: safe ?? safeAreaInsets, layout: layoutPreset, userScale: options.scale, console: console)

        chrome = [f.chromeLeft, f.chromeRight, f.fastForward].filter { !$0.isEmpty }
        let labels = options.flag("labels", true)
        func shoulder(_ button: ARMSX2PadButton, _ group: String, _ frame: CGRect, _ label: String) {
            add(.button(button), group, frame, label) { $0.shoulder(labels ? label : "", size: $1) }
        }
        func pill(_ control: Control, _ group: String, _ frame: CGRect, _ label: String) {
            add(control, group, frame, label) { $0.pill(labels ? label : "", size: $1) }
        }
        shoulder(.L2, "l2", f.l2, "L2"); shoulder(.L1, "l1", f.l1, "L1")
        shoulder(.R2, "r2", f.r2, "R2"); shoulder(.R1, "r1", f.r1, "R1")
        pill(.combo([.L1, .L2]), "comboL", f.comboL, "L1+L2")
        pill(.combo([.R1, .R2]), "comboR", f.comboR, "R1+R2")
        pill(.combo([.L1, .L2, .R1, .R2]), "comboAll", f.comboAll, "L+R")
        pill(.button(.select), "select", f.select, "SELECT"); pill(.button(.start), "start", f.start, "START")
        let right = CGPoint(x: f.faceGap, y: 0), below = CGPoint(x: 0, y: f.faceGap), swapped = options.confirmSwapped
        let faces: [(ARMSX2PadButton, CGPoint, ShellPadArt.Mark, String)] = [
            (.triangle, CGPoint(x: 0, y: -f.faceGap), .triangle, "△"), (.circle, swapped ? below : right, .ring, "○"),
            (.cross, swapped ? right : below, .cross, "✕"), (.square, CGPoint(x: -f.faceGap, y: 0), .square, "□")]
        for (button, offset, mark, label) in faces {
            let rect = CGRect(x: f.faceCenter.x + offset.x - f.face / 2, y: f.faceCenter.y + offset.y - f.face / 2, width: f.face, height: f.face)
            add(.button(button), "face", rect, label, tone: mark.tone) { $0.face(mark, size: $1, showMark: labels) }
        }
        add(.dpad, "dpad", f.dpad, "") { $0.dpad(size: $1) }
        for (isLeft, rect) in [(true, f.leftStick), (false, f.rightStick)] where console.sticks > 0 {
            add(.stick(left: isLeft), isLeft ? "lstick" : "rstick", rect, "") { $0.stickBase(size: $1) }
            addKnob(isLeft, in: rect) { $0.stickKnob(size: $1, label: labels ? (isLeft ? "L3" : "R3") : "") }
        }
        if !f.analog.isEmpty { pill(.extra(ShellConsole.analogKey), "analog", f.analog, "ANALOG") }
        if options.flag("mirrored") {
            for group in Set(elements.map(\.group)) where !ShellPadGeometry.fixedWhenMirrored.contains(group) {
                let frame=groupFrame(group)
                move(group,by:CGPoint(x:ShellPadGeometry.mirrorAxis(size:size,safe:safe ?? safeAreaInsets)-frame.maxX-frame.minX,y:0))
            }
        }
        addVisibilityKey(hidden: false, size: size, inset: safe ?? safeAreaInsets)
        for (group, fraction) in ShellPadCustom.load(landscape: landscape, layout: layoutPreset, console: console) {
            let target = CGPoint(x: fraction.x * size.width, y: fraction.y * size.height)
            let current = groupFrame(group)
            guard !current.isNull else { continue }
            move(group, by: CGPoint(x: target.x - current.midX, y: target.y - current.midY))
        }
        applySizes()
        drawAnalogLight()
        if editing { showEditing() }
    }

    private func rebuildConsole() {
        let size=bounds.size, inset=safe ?? safeAreaInsets
        let picture=pictureOverride ?? ShellConsoleGeometry.picture(size:size,safe:inset,console:console)
        let labels=options.flag("labels",true)
        let rows=ShellConsoleGeometry.placements(size:size,safe:inset,console:console,picture:picture,options:options,session:session)
        let pair=options.confirmSwapped(in:game) ? console.confirmPair:nil
        for row in rows {
            let drawing: Draw
            let place=ShellPadPlacement.holder(of:row,in:rows,swapping:pair)
            let held=ShellPadPlacement(control:place.control,group:place.group,frame:place.frame,label:own(place))
            let tone=console.tone(held.control,group:held.group), text=labels ? held.label:"", console=console
            switch held.control {
            case .dpad, .secondDpad:
                let width=row.frame.width
                drawing={ art,size in
                    let pad=art.dpad(size:size)
                    if !text.isEmpty { pad.addSublayer(art.caption(text,size:size,fontSize:12*size.width/width)) }
                    return pad
                }
            case .stick: drawing={ $0.stickBase(size:$1,tone:tone) }
            case .button(let button) where console.sony && row.group=="face":
                drawing={ $0.face(ShellPadArt.Mark(button) ?? .cross,size:$1,showMark:labels) }
            case .button where console.microsoft && row.group=="face":
                drawing={ $0.x360Face(held.label,size:$1,showMark:labels) }
            case .button where console.microsoft && (row.group=="select" || row.group=="start"), .extra where console.microsoft:
                drawing={ $0.x360SystemKey(row.label,size:$1,showMark:labels) }
            case .button where (console == .nx || console == .wiiu) && (row.group=="minus" || row.group=="plus"), .extra where console == .nx || console == .wiiu:
                drawing={ $0.nxSystemKey(row.group,size:$1,showMark:labels) }
            case .button where row.group=="face" || console.letterGroups.contains(row.group):
                drawing={ $0.letterFace(text,size:$1,tone:tone,round:console.bigA && row.label=="A") }
            case .button where ShellConsole.pillGroups.contains(row.group):
                drawing={ $0.pill(text,size:$1) }
            default: drawing={ $0.shoulder(text,size:$1) }
            }
            add(held.control,row.group,row.frame,held.label,tone:tone,drawing)
            if case .stick(let left)=row.control { addKnob(left,in:row.frame) { $0.stickKnob(size:$1,label:text,tone:tone) } }
        }
        addVisibilityKey(hidden:false,size:size,inset:inset)
        for (group,fraction) in ShellPadCustom.load(landscape:landscape,layout:layoutPreset,console:console) {
            let frame=groupFrame(group);guard !frame.isNull else { continue }
            move(group,by:CGPoint(x:fraction.x*size.width-frame.midX,y:fraction.y*size.height-frame.midY))
        }
        for group in Set(elements.map(\.group)) {
            move(group,by:ShellConsoleGeometry.clamp(groupFrame(group),size:size,safe:inset,picture:picture,handheld:console.edgePad(size)))
        }
        applySizes()
        let saved=ShellPadCustom.load(landscape:landscape,layout:layoutPreset,console:console)
        if !saved.isEmpty, !editing {
            let covered=elements.indices.filter { index in
                guard case .extra=elements[index].control, saved[elements[index].group] == nil else { return false }
                return elements.indices.contains { $0 != index && elements[$0].frame.intersects(elements[index].frame) }
            }
            for index in covered.reversed() { elements[index].layer.removeFromSuperlayer(); elements.remove(at:index) }
        }
        if editing { for element in elements { if case .extra=element.control { layer.addSublayer(element.layer) } } }
        let eye=groupFrame("visibility")
        let others=elements.filter { $0.group != "visibility" }.map(\.frame)
        if !eye.isNull, others.contains(where: { $0.insetBy(dx: -4, dy: -4).intersects(eye) }) {
            let placed=ShellConsoleGeometry.visibilityKey(size:size,inset:inset,controls:others,select:groupFrame("select"),start:groupFrame("start"),reserved:reserved,padArea:false)
            if placed.free { move("visibility",by:CGPoint(x:placed.frame.midX-eye.midX,y:placed.frame.midY-eye.midY)) }
        }
        if editing { showEditing() }
    }

    private func own(_ row: ShellPadPlacement) -> String {
        guard case .button(let button) = row.control else { return row.label }
        return keyLabels[button.rawValue] ?? row.label
    }

    private func artwork(_ scale: CGFloat) -> ShellPadArt { ShellPadArt(skin: skinOverride ?? options.skin, scale: scale) }

    private func add(_ control: Control, _ group: String, _ frame: CGRect, _ label: String, tone: ShellPadTone? = nil, _ draw: @escaping Draw) {
        let art = draw(artwork(1), frame.size)
        art.frame = frame
        layer.addSublayer(art)
        elements.append(Element(control: control, group: group, label: label, home: frame, frame: frame, layer: art, tone: tone, draw: draw))
        startAmbient(art, frame)
    }
    private func startAmbient(_ art: CALayer, _ frame: CGRect) {
        if legendSkin != nil, ambientLive { ShellPadLegend.startAmbient(in: art, phase: min(1, max(0, frame.midX / max(1, bounds.width)))) }
    }

    private func addKnob(_ isLeft: Bool, in base: CGRect, _ draw: @escaping Draw) {
        let knob = draw(artwork(1), CGSize(width: base.width * 0.48, height: base.height * 0.48))
        knob.position = CGPoint(x: base.midX, y: base.midY)
        layer.addSublayer(knob)
        knobs[isLeft] = knob
        knobArt[isLeft] = draw
    }

    private var ambientLive: Bool { !isHidden && window != nil && ShellPadLegend.motionAllowed }
    private func stopAmbient() {
        ambientRestTimer?.invalidate(); ambientRestTimer = nil
        for element in elements { ShellPadLegend.stopAmbient(in: element.layer) }
        for knob in knobs.values { ShellPadLegend.stopAmbient(in: knob) }
    }

    private static let ambientBurst: TimeInterval = 6
    private var ambientResting = false
    private var ambientRestTimer: Timer?
    private var followingPause = false
    private var restsDuringPlay: Bool {
        keyboardInput && !editing && ShellSessionCenter.shared.current.map { !$0.pauseMenuVisible } == true
    }

    private func scheduleAmbientRest() {
        ambientRestTimer?.invalidate(); ambientRestTimer = nil
        guard keyboardInput else { return }
        let timer = Timer(timeInterval: Self.ambientBurst, repeats: false) { [weak self] _ in
            MainActor.assumeIsolated { self?.restAmbient() }
        }
        timer.tolerance = 0.5
        RunLoop.main.add(timer, forMode: .common)
        ambientRestTimer = timer
        followPause()
    }

    private func restAmbient() {
        ambientRestTimer = nil
        guard legendSkin != nil, ambientLive, !ambientResting else { return }
        guard restsDuringPlay else { scheduleAmbientRest(); return }
        for element in elements { ShellPadLegend.restAmbient(in: element.layer) }
        for knob in knobs.values { ShellPadLegend.restAmbient(in: knob) }
        ambientResting = true
        followPause()
        updateKeptPicture()
    }

    private func wakeAmbient() {
        guard legendSkin != nil, ambientLive else { return }
        if ambientResting {
            ambientResting = false
            for element in elements { ShellPadLegend.startAmbient(in: element.layer, phase: min(1, max(0, element.frame.midX / max(1, bounds.width)))) }
            updateKeptPicture()
        }
        scheduleAmbientRest()
    }

    private func followPause() {
        guard !followingPause, let session = ShellSessionCenter.shared.current else { return }
        followingPause = true
        _ = withObservationTracking { session.pauseMenuVisible } onChange: { [weak self] in
            DispatchQueue.main.async {
                MainActor.assumeIsolated {
                    guard let self else { return }
                    self.followingPause = false
                    self.wakeAmbient()
                }
            }
        }
    }

    private func addVisibilityKey(hidden: Bool, size: CGSize, inset: UIEdgeInsets, at place: CGRect? = nil) {
        let frame = place ?? ShellConsoleGeometry.visibilityKey(size: size, inset: inset, controls: elements.map(\.frame),
                                                                select: groupFrame("select"), start: groupFrame("start"),
                                                                reserved: reserved, padArea: !hidden && console.judgesEyeWhereClamped).frame
        add(.visibility, "visibility", frame, "") { art, size in
            let key = art.visibilityKey(hidden: hidden, size: size)
            if hidden { key.opacity = 0.5 }
            return key
        }
    }

    private func applyCustom(_ groups: Set<String>, size: CGSize) {
        for (group, fraction) in ShellPadCustom.load(landscape: landscape, layout: layoutPreset, console: console) where groups.contains(group) {
            let frame = groupFrame(group); guard !frame.isNull else { continue }
            move(group, by: CGPoint(x: fraction.x * size.width - frame.midX, y: fraction.y * size.height - frame.midY))
        }
    }

    private func toggleVisibility() {
        ShellKeyTap.play(ShellKeyVibration(console).level, 0.6)
        releaseAll()
        options.setPadVisible(!options.padVisible)
        UIAccessibility.post(notification: .announcement, argument: L(options.padVisible ? "Comandi a schermo visibili" : "Comandi a schermo nascosti"))
    }

    private func groupFrame(_ group: String) -> CGRect {
        elements.filter { $0.group == group }.reduce(CGRect.null) { $0.union($1.frame) }
    }

    private func move(_ group: String, by delta: CGPoint) {
        CATransaction.begin(); CATransaction.setDisableActions(true)
        for index in elements.indices where elements[index].group == group {
            elements[index].frame = elements[index].frame.offsetBy(dx: delta.x, dy: delta.y)
            elements[index].home = elements[index].home.offsetBy(dx: delta.x, dy: delta.y)
            elements[index].layer.frame = elements[index].frame
            if case .stick(let isLeft) = elements[index].control, let knob = knobs[isLeft] {
                knob.position = CGPoint(x: elements[index].frame.midX, y: elements[index].frame.midY)
            }
        }
        outlines[group]?.path = outlinePath(group)
        CATransaction.commit()
    }

    private func key(_ element: Element, _ frame: CGRect) -> ShellPadSizing.Key {
        let round: Bool = switch element.control { case .dpad, .secondDpad, .stick, .visibility: true; default: false }
        return .init(group: element.group, round: round, frame: frame)
    }
    private func homes(_ group: String) -> [ShellPadSizing.Key] { elements.filter { $0.group == group }.map { key($0, $0.home) } }

    private func field(_ group: String) -> ShellPadSizing.Field {
        let size = bounds.size, inset = safe ?? safeAreaInsets
        var obstacles = (reserved + chrome).map { ShellPadSizing.Key(group: "chrome", round: false, frame: $0) }
        if group != "visibility" { obstacles += elements.filter { $0.group == "visibility" }.map { key($0, $0.frame) } }
        let free = console == .ps2 || console == .ps1 || !(options.padVisible || editing)
        let picture = free ? nil : pictureOverride ?? ShellConsoleGeometry.picture(size: size, safe: inset, console: console)
        return .init(console: console, size: size, safe: inset, picture: picture, obstacles: obstacles)
    }

    private func applySizes(_ only: Set<String>? = nil) {
        let saved = ShellPadCustom.sizes(landscape: landscape, layout: layoutPreset, console: console)
        for (group, scale) in saved.sorted(by: { ($0.key == "visibility" ? 0 : 1, $0.key) < ($1.key == "visibility" ? 0 : 1, $1.key) }) where only?.contains(group) ?? true {
            let homes = homes(group)
            if !homes.isEmpty { resize(group, to: ShellPadSizing.allowed(scale, homes: homes, in: field(group))) }
        }
    }

    private func resize(_ group: String, to scale: CGFloat) {
        guard scale != size(of: group) else { return }
        sizes[group] = scale == 1 ? nil : scale
        let indices = elements.indices.filter { elements[$0].group == group }
        let frames = ShellPadSizing.frames(homes(group), scale: scale, in: field(group)), art = artwork(scale)
        CATransaction.begin(); CATransaction.setDisableActions(true)
        for (index, frame) in zip(indices, frames) {
            let fresh = elements[index].draw(art, frame.size)
            fresh.frame = frame
            layer.replaceSublayer(elements[index].layer, with: fresh)
            elements[index].layer = fresh
            elements[index].frame = frame
            startAmbient(fresh, frame)
            if case .stick(let isLeft) = elements[index].control, let old = knobs[isLeft], let draw = knobArt[isLeft] {
                let knob = draw(art, CGSize(width: frame.width * 0.48, height: frame.height * 0.48))
                knob.position = CGPoint(x: frame.midX, y: frame.midY)
                layer.replaceSublayer(old, with: knob)
                knobs[isLeft] = knob
            }
        }
        outlines[group]?.path = outlinePath(group)
        CATransaction.commit()
    }

    func size(of group: String) -> CGFloat { sizes[group] ?? 1 }
    func drawnFrame(of group: String) -> CGRect { groupFrame(group) }

    private func keys() -> [String: [ShellPadSizing.Key]] {
        Dictionary(grouping: elements.map { key($0, $0.home) }, by: \.group)
    }

    private func sizeAll(from base: [String: CGFloat], by factor: CGFloat) {
        for (group, scale) in ShellPadSizing.together(keys(), from: base, by: factor, in: field) { resize(group, to: scale) }
    }

    func stepSize(up: Bool) {
        guard editing, fingers.isEmpty else { return }
        if let chosen {
            resize(chosen, to: ShellPadSizing.stepped(size(of: chosen), up: up, homes: homes(chosen), in: field(chosen)))
        } else {
            let from = steps ?? (sizes, 1), before = sizes
            let factor = ShellPadSizing.tidy(from.factor + (up ? ShellPadSizing.step : -ShellPadSizing.step))
            sizeAll(from: from.base, by: factor)
            if sizes != before { steps = (from.base, factor) }
        }
        saveSizes()
        syncEditor()
    }

    func choose(_ group: String?) {
        guard editing, group != chosen else { return }
        chosen = group
        steps = nil
        styleOutlines()
        syncEditor()
    }

    private func saveSizes() {
        var saved = ShellPadCustom.sizes(landscape: landscape, layout: layoutPreset, console: console)
        for group in Set(elements.map(\.group)) {
            let shown = size(of: group), homes = homes(group)
            if let old = saved[group], ShellPadSizing.allowed(old, homes: homes, in: field(group)) == shown { continue }
            saved[group] = shown == 1 ? nil : shown
        }
        let kept = steps
        ShellPadCustom.saveSizes(saved, landscape: landscape, layout: layoutPreset, console: console)
        steps = kept
    }

    private func showEditing() {
        if let chosen, groupFrame(chosen).isNull { self.chosen = nil }
        drawOutlines()
        accessibilityElements = Set(elements.map(\.group)).sorted().map { ShellPadAccessibleControl(pad: self, group: $0, name: name(of: $0)) }
        syncEditor()
    }

    private func syncEditor() {
        guard editing else { return }
        let grow: Bool, shrink: Bool
        if let chosen {
            let homes = homes(chosen), now = size(of: chosen)
            grow = ShellPadSizing.stepped(now, up: true, homes: homes, in: field(chosen)) > now
            shrink = ShellPadSizing.stepped(now, up: false, homes: homes, in: field(chosen)) < now
        } else {
            let all = keys(), from = steps ?? (sizes, 1)
            func changes(_ step: CGFloat) -> Bool {
                ShellPadSizing.together(all, from: from.base, by: from.factor + step, in: field).contains { $0.value != size(of: $0.key) }
            }
            grow = changes(ShellPadSizing.step); shrink = changes(-ShellPadSizing.step)
        }
        ShellPadEditor.shared.update(self, name: chosen.map(name(of:)), sizes: chosen.map { [size(of: $0)] } ?? Set(elements.map(\.group)).map(size(of:)),
                                     canGrow: grow, canShrink: shrink, frame: chosen.map { convert(groupFrame($0), to: nil) } ?? .null)
    }

    private func name(of group: String) -> String {
        let own = elements.filter { $0.group == group }
        switch own.first?.control {
        case .visibility: return L("Pulsante occhio")
        case .dpad, .secondDpad: return [L("Pad direzionale"), own[0].label].filter { !$0.isEmpty }.joined(separator: " ")
        case .stick(let isLeft):
            if !elements.contains(where: { $0.control == .stick(left: !isLeft) }) { return L("Stick") }
            return L(isLeft ? "Stick sinistro" : own[0].label == "C" ? "C-Stick" : "Stick destro")
        default:
            if group == "keyboard", console.computer { return L("Tastiera") }
            let text = own.map { L($0.label) }.filter { !$0.isEmpty }.joined(separator: " ")
            return !text.isEmpty ? text : group == "capture" ? L("Cattura") : group.uppercased()
        }
    }

    private func outlinePath(_ group: String) -> CGPath {
        UIBezierPath(roundedRect: groupFrame(group).insetBy(dx: -5, dy: -5), cornerRadius: 12).cgPath
    }

    private func drawOutlines() {
        for group in Set(elements.map(\.group)) {
            let outline = CAShapeLayer()
            outline.path = outlinePath(group)
            layer.addSublayer(outline)
            outlines[group] = outline
        }
        styleOutlines()
    }

    private func styleOutlines() {
        CATransaction.begin(); CATransaction.setDisableActions(true)
        let gold = UIColor(ShellTheme.gold)
        for (group, outline) in outlines {
            let on = group == chosen
            outline.fillColor = UIColor(white: 1, alpha: on ? 0.1 : 0.03).cgColor
            outline.strokeColor = gold.withAlphaComponent(on ? 1 : chosen == nil ? 0.9 : 0.5).cgColor
            outline.lineDashPattern = on ? nil : [6, 4]
            outline.lineWidth = on ? 3 : 1.5
            outline.zPosition = on ? 1 : 0
        }
        CATransaction.commit()
    }

    private func editBegan(_ set: Set<UITouch>) {
        fingers += set
        if fingers.count == 1, let touch = fingers.first {
            let point = touch.location(in: self)
            if let element = hit(point) {
                drag = (touch, element.group, point, point, false)
                ShellKeyTap.play(ShellKeyVibration(console).level, 0.4)
            }
        } else if fingers.count == 2 {
            endDrag()
            pinch = (max(1, spread()), sizes)
            steps = nil
        }
    }

    private func spread() -> CGFloat {
        guard fingers.count >= 2 else { return 0 }
        let a = fingers[0].location(in: self), b = fingers[1].location(in: self)
        return hypot(a.x - b.x, a.y - b.y)
    }

    private func editMoved() {
        if let pinch {
            guard fingers.count >= 2 else { return }
            let factor = spread() / pinch.distance
            if let chosen {
                let wanted = ShellPadSizing.tidy((pinch.sizes[chosen] ?? 1) * factor, snap: 0.04)
                resize(chosen, to: ShellPadSizing.allowed(wanted, homes: homes(chosen), in: field(chosen)))
            } else {
                sizeAll(from: pinch.sizes, by: ShellPadSizing.tidy(factor, snap: 0.04))
            }
            syncEditor()
        } else if var now = drag {
            let point = now.touch.location(in: self)
            if !now.moving {
                guard hypot(point.x - now.start.x, point.y - now.start.y) >= 5 else { return }
                now.moving = true
                choose(now.group)
            }
            let frame = groupFrame(now.group)
            let delta = CGPoint(x: min(max(point.x - now.last.x, -frame.minX), bounds.width - frame.maxX),
                                y: min(max(point.y - now.last.y, -frame.minY), bounds.height - frame.maxY))
            move(now.group, by: delta)
            now.last = CGPoint(x: now.last.x + delta.x, y: now.last.y + delta.y)
            drag = now
            syncEditor()
        }
    }

    private func endDrag() {
        guard let now = drag else { return }
        drag = nil
        guard now.moving else { return }
        var custom = ShellPadCustom.load(landscape: landscape, layout: layoutPreset, console: console)
        let frame = groupFrame(now.group)
        custom[now.group] = CGPoint(x: frame.midX / bounds.width, y: frame.midY / bounds.height)
        ShellPadCustom.save(custom, landscape: landscape, layout: layoutPreset, console: console)
    }

    private func editEnded(_ set: Set<UITouch>, cancelled: Bool) {
        let single = fingers.count == 1 && pinch == nil
        fingers.removeAll { set.contains($0) }
        if pinch != nil {
            if fingers.isEmpty { pinch = nil; saveSizes() }
        } else if single, fingers.isEmpty {
            if drag?.moving != true, !cancelled { choose(drag?.group) }
            endDrag()
        }
        if fingers.isEmpty { setNeedsLayout() }
    }

    override func point(inside point: CGPoint, with event: UIEvent?) -> Bool {
        if editing { return bounds.contains(point) }
        guard !reserved.contains(where: { $0.contains(point) }) else { return false }
        return elements.contains { $0.frame.insetBy(dx: -14, dy: -14).contains(point) }
    }
    override func touchesBegan(_ set: Set<UITouch>, with event: UIEvent?) {
        if editing { editBegan(set); return }
        if set.contains(where: { hit($0.location(in: self)).map { $0.control != .visibility } ?? false }), ShellBrandIntroView.takePress() { return }
        for touch in set {
            guard let element = hit(touch.location(in: self)) else { continue }
            if element.control == .visibility { toggleVisibility(); return }
            touches[touch] = element.control
            if case .stick(let isLeft) = element.control {
                stickOrigin[isLeft] = CGPoint(x: element.frame.midX, y: element.frame.midY)
                if console == .ps2, input == nil, let last = lastStickTap[isLeft], touch.timestamp - last < 0.28 { tapThumb(isLeft) }
                if console == .nx || console.microsoft || console == .wiiu || console == .ps1 {
                    if let tap = nxStickTaps.removeValue(forKey: isLeft), touch.timestamp - tap < 0.3 { nxClicks.insert(touch) }
                    nxStickStart[touch] = touch.timestamp
                }
                lastStickTap[isLeft] = touch.timestamp
            }
        }
        if console.keyboard, set.contains(where: { hit($0.location(in: self))?.group == "keyboard" }) { keyboardRequested?() }
        update()
    }
    override func touchesMoved(_ set: Set<UITouch>, with event: UIEvent?) {
        if editing { editMoved(); return }
        for touch in set {
            if case .button = touches[touch], let element = hit(touch.location(in: self)), case .button = element.control { touches[touch] = element.control }
        }
        update()
    }
    override func touchesEnded(_ set: Set<UITouch>, with event: UIEvent?) {
        if editing { editEnded(set, cancelled: false) } else { release(set) }
    }
    override func touchesCancelled(_ set: Set<UITouch>, with event: UIEvent?) {
        if editing { editEnded(set, cancelled: true) } else { release(set) }
    }
    private func release(_ set: Set<UITouch>) {
        for touch in set {
            if case .stick(let isLeft) = touches[touch], let start = nxStickStart.removeValue(forKey: touch) {
                nxStickTaps[isLeft] = touch.timestamp - start < 0.25 && !nxClicks.contains(touch) ? touch.timestamp : nil
            }
            nxClicks.remove(touch)
            touches[touch] = nil
        }
        update()
    }

    private func hit(_ point: CGPoint) -> Element? {
        if editing, let chosen, let own = elements.first(where: { $0.group == chosen && $0.frame.contains(point) }) { return own }
        if let index = ShellPadSizing.hit(elements.map(\.frame), at: point) { return elements[index] }
        return editing ? elements.first { groupFrame($0.group).contains(point) } : nil
    }

    private func tapThumb(_ isLeft: Bool) {
        let button: ARMSX2PadButton = isLeft ? .L3 : .R3
        ARMSX2Bridge.setPadButton(button, pressed: true)
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.12) { ARMSX2Bridge.setPadButton(button, pressed: false) }
    }

    private static func facesSwapped(_ buttons: Set<Int>) -> Set<Int> {
        let pairs: [(ARMSX2PadButton, ARMSX2PadButton)] = [(.cross, .circle), (.circle, .cross), (.square, .triangle), (.triangle, .square)]
        let other = Dictionary(uniqueKeysWithValues: pairs.map { ($0.0.rawValue, $0.1.rawValue) })
        return Set(buttons.map { other[$0] ?? $0 })
    }

    private func update() {
        ShellPanelRate.shared.input()
        var now = Set<Int>()
        var sticks: [Bool: CGPoint] = [:]
        var activeCombos = Set<[ARMSX2PadButton]>()
        for (touch, control) in touches {
            let point = touch.location(in: self)
            switch control {
            case .visibility: continue
            case .button(let button): now.insert(button.rawValue)
            case .extra(let code): now.insert(code)
            case .combo(let buttons): for b in buttons { now.insert(b.rawValue) }; activeCombos.insert(buttons)
            case .dpad, .secondDpad:
                let second = control == .secondDpad
                guard let element = elements.first(where: { $0.control == control }) else { continue }
                let dx = point.x - element.frame.midX, dy = point.y - element.frame.midY
                if hypot(dx, dy) < element.frame.width * 0.10 { continue }
                let sector = Int(((atan2(dy, dx) + .pi) / (.pi / 4)).rounded()) % 8
                let map: [[ARMSX2PadButton]] = [[.left], [.left, .up], [.up], [.up, .right], [.right], [.right, .down], [.down], [.down, .left]]
                for b in map[sector] {
                    if second { now.insert(100 + ([ARMSX2PadButton.right,.left,.up,.down].firstIndex(of:b) ?? 0)) }
                    else { now.insert(b.rawValue) }
                }
            case .stick(let isLeft):
                if nxClicks.contains(touch) { now.insert((isLeft ? ARMSX2PadButton.L3 : .R3).rawValue) }
                guard let origin = stickOrigin[isLeft], let element = elements.first(where: { $0.control == .stick(left: isLeft) }) else { continue }
                let radius = element.frame.width * 0.42
                var v = CGPoint(x: (point.x - origin.x) / radius, y: (point.y - origin.y) / radius)
                let length = hypot(v.x, v.y)
                if length > 1 { v = CGPoint(x: v.x / length, y: v.y / length) }
                sticks[isLeft] = v
            }
        }
        if keyboardInput, !editing, window != nil {
            let keys = ShellKeyboardPad.shared.state(console)
            now.formUnion(swapsKeyboardFaces ? Self.facesSwapped(keys.buttons) : keys.buttons)
            if sticks[true] == nil, let left = keys.left { sticks[true] = left }
            if sticks[false] == nil, let right = keys.right { sticks[false] = right }
        }
        let newlyHeld = now.subtracting(held)
        held = now
        if keyboardInput, !editing { now = turbo.filter(now, console: console) }
        if turbo.repeating { activeCombos = activeCombos.filter { $0.allSatisfy { now.contains($0.rawValue) } } }
        let newlyPressed = now.subtracting(pressed)
        if input == nil, console == .ps2 {
        for raw in newlyPressed { if let button = ARMSX2PadButton(rawValue: raw) { ARMSX2Bridge.setPadButton(button, pressed: true) } }
        for raw in pressed.subtracting(now) { if let button = ARMSX2PadButton(rawValue: raw) { ARMSX2Bridge.setPadButton(button, pressed: false) } }
        }
        if !newlyHeld.isEmpty, !touches.isEmpty { ShellKeyTap.play(ShellKeyVibration(console).level, 0.55) }
        pressed = now
        CATransaction.begin(); CATransaction.setDisableActions(true)
        if let legendSkin { updateLegendPress(legendSkin, now: now, combos: activeCombos) } else {
        for element in elements {
            switch element.control {
            case .button(let b): element.layer.opacity = now.contains(b.rawValue) ? 0.55 : 1
            case .extra(let code): element.layer.opacity = now.contains(code) ? 0.55 : 1
            case .combo(let buttons): element.layer.opacity = activeCombos.contains(buttons) ? 0.55 : 1
            case .dpad: element.layer.opacity = now.contains(where: { [0, 1, 2, 3].contains($0) }) ? 0.8 : 1
            default: break
            }
        }
        }
        for isLeft in [true, false] {
            let v = sticks[isLeft] ?? .zero
            let out = hypot(v.x, v.y) < 0.08 ? CGPoint.zero : v
            if input == nil, console == .ps2 {
                if isLeft { ARMSX2Bridge.setLeftStickX(Float(out.x), y: Float(out.y)) } else { ARMSX2Bridge.setRightStickX(Float(out.x), y: Float(out.y)) }
            }
            if let knob = knobs[isLeft], let element = elements.first(where: { $0.control == .stick(left: isLeft) }) {
                moveKnob(isLeft, knob, to: CGPoint(x: element.frame.midX + v.x * element.frame.width * 0.28, y: element.frame.midY + v.y * element.frame.width * 0.28))
            }
        }
        if console == .nx || console.microsoft || console == .wiiu || console == .ps1, legendSkin == nil {
            for isLeft in [true, false] { knobs[isLeft]?.opacity = now.contains((isLeft ? ARMSX2PadButton.L3 : .R3).rawValue) ? 0.55 : 1 }
        }
        CATransaction.commit()
        let squareGate = console == .psp || console == .vita
        func axis(_ value: CGPoint?) -> CGPoint {
            guard let value else { return .zero }
            let length = hypot(value.x, value.y)
            guard length >= 0.08 else { return .zero }
            guard squareGate else { return value }
            let tilt = min(1, (length - 0.08) / 0.77)
            let scale = tilt / max(abs(value.x), abs(value.y))
            return CGPoint(x: max(-1, min(1, value.x * scale)), y: max(-1, min(1, value.y * scale)))
        }
        input?(now, axis(sticks[true]), axis(sticks[false]))
    }

    private var knobTargets: [Bool: CGPoint] = [:]
    private var knobLink: CADisplayLink?
    private var knobRest = 0
    private func moveKnob(_ isLeft: Bool, _ knob: CALayer, to point: CGPoint) {
        guard (knobTargets[isLeft] ?? knob.position) != point else { return }
        knobTargets[isLeft] = point
        knobRest = 0
        guard knobLink == nil else { return }
        let link = CADisplayLink(target: ShellPadKnobTick(pad: self), selector: #selector(ShellPadKnobTick.tick(_:)))
        link.preferredFrameRateRange = CAFrameRateRange(minimum: 30, maximum: 60, preferred: 60)
        link.add(to: .main, forMode: .common)
        knobLink = link
    }
    fileprivate func drawKnobs() {
        if !knobTargets.isEmpty {
            CATransaction.begin(); CATransaction.setDisableActions(true)
            for (isLeft, point) in knobTargets { knobs[isLeft]?.position = point }
            CATransaction.commit()
            knobTargets.removeAll(keepingCapacity: true)
        } else {
            knobRest += 1
            if knobRest >= 30 || window == nil { knobLink?.invalidate(); knobLink = nil }
        }
    }

    private func updateLegendPress(_ skin: ShellPadSkin, now: Set<Int>, combos: Set<[ARMSX2PadButton]>) {
        let legend = ShellPadLegend(skin: skin)
        let bursts = !editing && !turbo.repeating && ShellPadLegend.motionAllowed
        for (index, element) in elements.enumerated() {
            var on = Set<String>()
            switch element.control {
            case .button(let b): if now.contains(b.rawValue) { on.insert("press") }
            case .extra(let code): if now.contains(code) { on.insert("press") }
            case .combo(let buttons): if combos.contains(buttons) { on.insert("press") }
            case .dpad, .secondDpad:
                let second = element.control == .secondDpad
                let codes: [(String, Int)] = second ? [("up", 102), ("down", 103), ("left", 101), ("right", 100)]
                                                    : [("up", 0), ("down", 1), ("left", 2), ("right", 3)]
                for (arm, code) in codes where now.contains(code) { on.insert("press." + arm) }
            default: continue
            }
            let before = lit[index] ?? []
            guard on != before else { continue }
            lit[index] = on
            let isPad = element.control == .dpad || element.control == .secondDpad
            if isPad {
                for arm in ["up", "down", "left", "right"] { ShellPadLegend.setPressed(element.layer, on.contains("press." + arm), name: "press." + arm, squeeze: false) }
            } else {
                ShellPadLegend.setPressed(element.layer, !on.isEmpty)
            }
            guard bursts else { continue }
            let size = element.frame.size
            for name in on.subtracting(before) {
                if isPad {
                    let d = size.width * 0.3
                    let offset: CGPoint = switch name { case "press.up": CGPoint(x: 0, y: -d); case "press.down": CGPoint(x: 0, y: d); case "press.left": CGPoint(x: -d, y: 0); default: CGPoint(x: d, y: 0) }
                    legend.burst(in: element.layer, center: CGPoint(x: size.width / 2 + offset.x, y: size.height / 2 + offset.y), radius: size.width * 0.17, tint: legend.tint(nil), outline: nil)
                } else {
                    let tint = element.tone != nil || element.group == "face" ? legend.tint(element.tone) : legend.labelTint(Self.label(of: element.control))
                    legend.burst(in: element.layer, center: CGPoint(x: size.width / 2, y: size.height / 2), radius: min(size.width, size.height) / 2,
                                 tint: tint, outline: skin == .neon || skin == .ryujin ? Self.outlinePath(of: element.layer) : nil)
                }
            }
        }
        for isLeft in [true, false] {
            guard let knob = knobs[isLeft] else { continue }
            let held = touches.values.contains(.stick(left: isLeft))
            let key = isLeft ? -1 : -2
            if (lit[key] != nil) != held {
                lit[key] = held ? ["press"] : nil
                ShellPadLegend.setPressed(knob, held, squeeze: false)
            }
        }
    }

    private static func outlinePath(of layer: CALayer) -> CGPath? {
        (layer.sublayers?.first { $0.name == "press" } as? CAShapeLayer)?.path
    }
    private static func label(of control: Control) -> String {
        switch control {
        case .button(let b):
            switch b { case .L1: "L1"; case .L2: "L2"; case .R1: "R1"; case .R2: "R2"; case .start: "START"; case .select: "SELECT"; default: "" }
        case .combo(let buttons): buttons.contains(.R1) && !buttons.contains(.L1) ? "R" : buttons.contains(.L1) && !buttons.contains(.R1) ? "L" : ""
        default: ""
        }
    }

    override func didMoveToWindow() {
        super.didMoveToWindow()
        if window == nil { releaseAll(); stopAmbient() } else if legendSkin != nil { setNeedsLayout() }
    }
    override var isHidden: Bool {
        didSet {
            if retired && !isHidden { isHidden = true; return }
            if isHidden && !oldValue { releaseAll(); stopAmbient() }
            if !isHidden && oldValue && legendSkin != nil { setNeedsLayout() }
            if isHidden != oldValue { updateKeptPicture() }
        }
    }
    func reload() { releaseAll(); refreshAppearance() }
    func keyboardChanged() {
        typed?(ShellKeyboardPad.shared.typed(console))
        update()
    }
    func releaseAll() { touches.removeAll(); fingers.removeAll(); drag = nil; pinch = nil; nxClicks.removeAll(); nxStickStart.removeAll(); nxStickTaps.removeAll(); turbo.stop(); update() }
}

private final class ShellPadKnobTick: NSObject {
    private weak var pad: ShellPadView?
    init(pad: ShellPadView) { self.pad = pad }
    @MainActor @objc func tick(_ link: CADisplayLink) { if let pad { pad.drawKnobs() } else { link.invalidate() } }
}

enum ShellPadTone { case mint, rose, sky, lilac, gold, green }

extension ShellConsole {
    var letterGroups: Set<String> { isWii ? ["a", "onetwo"] : [] }
    var bigA: Bool { self == .gc || isWii }
    static let pillGroups: Set<String> = ["select", "start", "system", "minus", "motion"]

    func tone(_ control: ShellPadControl, group: String) -> ShellPadTone? {
        if self == .gc, control == .stick(left: false) { return .gold }
        guard case .button(let button) = control, group == "face" || letterGroups.contains(group) else { return nil }
        switch self {
        case .gc: return button == .cross ? .green : button == .square ? .rose : nil
        case .n3ds, .snes: return [.triangle: .sky, .circle: .rose, .cross: .gold, .square: .green][button]
        case .n64: return button == .circle ? .sky : button == .cross ? .green : .gold
        case .gb, .gbc, .gba, .nes, .md, .sms, .gg, .sg1000, .pce, .sgx, .ws, .wsc, .msx, .msx2, .a26, .c64, .amiga, .cpc, .zx: return nil
        default:
            if group == "a" { return .sky }
            if group == "onetwo" { return button == .square ? .mint : .rose }
            return ShellPadArt.Mark(button)?.tone
        }
    }

    var sampleKeys: [(control: ShellPadControl, group: String, label: String)] {
        if self == .wiiClassic { return [(.button(.circle), "face", "a"), (.button(.cross), "face", "b"), (.button(.triangle), "face", "x"), (.button(.square), "face", "y")] }
        if isWii { return [(.button(.cross), "a", "A"), (.button(.square), "onetwo", "1"), (.button(.circle), "onetwo", "2"), (.button(.start), "system", "+")] }
        let keys = faces.prefix(4)
        return (sony ? Array(keys) : keys.sorted { $0.1 < $1.1 }).map { (.button($0.0), "face", $0.1) }
    }
}

@MainActor
struct ShellPadArt {
    enum Mark {
        case triangle, ring, cross, square
        init?(_ button: ARMSX2PadButton) {
            switch button { case .triangle: self = .triangle; case .circle: self = .ring; case .cross: self = .cross; case .square: self = .square; default: return nil }
        }
        var tone: ShellPadTone { switch self { case .triangle: .mint; case .ring: .rose; case .cross: .sky; case .square: .lilac } }
    }
    let skin: ShellPadSkin
    var scale: CGFloat = 1

    private static var ivory: UIColor { UIColor(ShellTheme.ink) }
    private static var base: UIColor { UIColor(ShellTheme.padBase).withAlphaComponent(0.94) }

    private func accent(_ tone: ShellPadTone?) -> UIColor {
        switch skin {
        case .sakura: return UIColor(ShellTheme.rose)
        case .kintsugi: return UIColor(ShellTheme.padGold)
        case .linea, .fantasma: return Self.ivory
        case .seta, .niji, .neon, .ukiyoe, .ryujin, .hoshizora, .hanabi, .sumie, .kitsunebi:
            switch tone {
            case .mint, .green: return UIColor(ShellTheme.mint)
            case .rose: return UIColor(ShellTheme.rose)
            case .sky: return UIColor(ShellTheme.sky)
            case .gold: return UIColor(ShellTheme.padGold)
            case .lilac, nil: return UIColor(ShellTheme.lilac)
            }
        }
    }

    func ink(_ tone: ShellPadTone?) -> UIColor { legend?.tint(tone) ?? accent(tone) }

    private func wash(_ tone: ShellPadTone?) -> UIColor { accent(tone == .gold ? nil : tone) }

    private func body(_ path: UIBezierPath, size: CGSize, accent: UIColor, wash tint: UIColor? = nil) -> CALayer {
        let container = CALayer()
        container.frame = CGRect(origin: .zero, size: size)
        switch skin {
        case .linea:
            container.addSublayer(Self.shape(path, fill: UIColor.clear, stroke: Self.ivory.withAlphaComponent(0.7), width: 1.4))
        case .fantasma:
            container.addSublayer(Self.shape(path, fill: UIColor(white: 0, alpha: 0.12), stroke: Self.ivory.withAlphaComponent(0.22), width: 1))
        case .kintsugi:
            let lacquer = Self.gradient(path, size: size, colors: [UIColor(ShellTheme.padLacquerHigh), UIColor(ShellTheme.padLacquerLow)])
            container.addSublayer(lacquer)
            let seam = Self.shape(path, fill: .clear, stroke: accent.withAlphaComponent(0.85), width: 1.4)
            seam.shadowColor = accent.cgColor; seam.shadowRadius = 5; seam.shadowOpacity = 0.6; seam.shadowOffset = .zero
            container.addSublayer(seam)
        case .seta, .niji, .sakura, .neon, .ukiyoe, .ryujin, .hoshizora, .hanabi, .sumie, .kitsunebi:
            let wash = skin == .niji ? 0.34 : skin == .sakura ? 0.30 : 0.18
            container.addSublayer(Self.gradient(path, size: size, colors: [Self.mix(tint ?? accent, Self.base, wash), Self.base]))
            let rim = Self.shape(path, fill: .clear, stroke: accent.withAlphaComponent(skin == .seta ? 0.42 : 0.65), width: 1)
            if skin != .seta { rim.shadowColor = accent.cgColor; rim.shadowRadius = skin == .niji ? 9 : 7; rim.shadowOpacity = 0.75; rim.shadowOffset = .zero }
            container.addSublayer(rim)
            let gloss = Self.shape(path, fill: .clear, stroke: UIColor(white: 1, alpha: 0.08), width: 1)
            gloss.transform = CATransform3DMakeTranslation(0, 1, 0)
            container.addSublayer(gloss)
        }
        if !skin.isMinimal {
            container.shadowColor = UIColor.black.cgColor; container.shadowOpacity = 0.45; container.shadowRadius = 3; container.shadowOffset = CGSize(width: 0, height: 2)
            container.shadowPath = path.cgPath
        }
        return container
    }

    private var legend: ShellPadLegend? { skin.isLegendary ? ShellPadLegend(skin: skin) : nil }

    static func glyph(_ mark: Mark, center c: CGPoint, side s: CGFloat) -> UIBezierPath {
        switch mark {
        case .triangle:
            let glyph = UIBezierPath()
            glyph.move(to: CGPoint(x: c.x, y: c.y - s * 0.20)); glyph.addLine(to: CGPoint(x: c.x + s * 0.21, y: c.y + s * 0.16))
            glyph.addLine(to: CGPoint(x: c.x - s * 0.21, y: c.y + s * 0.16)); glyph.close()
            return glyph
        case .ring: return UIBezierPath(ovalIn: CGRect(x: c.x - s * 0.19, y: c.y - s * 0.19, width: s * 0.38, height: s * 0.38))
        case .cross:
            let glyph = UIBezierPath()
            glyph.move(to: CGPoint(x: c.x - s * 0.17, y: c.y - s * 0.17)); glyph.addLine(to: CGPoint(x: c.x + s * 0.17, y: c.y + s * 0.17))
            glyph.move(to: CGPoint(x: c.x + s * 0.17, y: c.y - s * 0.17)); glyph.addLine(to: CGPoint(x: c.x - s * 0.17, y: c.y + s * 0.17))
            return glyph
        case .square: return UIBezierPath(roundedRect: CGRect(x: c.x - s * 0.17, y: c.y - s * 0.17, width: s * 0.34, height: s * 0.34), cornerRadius: s * 0.05)
        }
    }

    func face(_ mark: Mark, size: CGSize, showMark: Bool = true) -> CALayer {
        if let legend { return legend.face(mark, size: size, showMark: showMark) }
        let side = min(size.width, size.height)
        let shape: UIBezierPath = skin.isMinimal
            ? UIBezierPath(ovalIn: CGRect(origin: .zero, size: size).insetBy(dx: 1, dy: 1))
            : UIBezierPath(roundedRect: CGRect(origin: .zero, size: size).insetBy(dx: 1, dy: 1), cornerRadius: min(19 * scale, side * 0.36))
        let tint = accent(mark.tone)
        let layer = body(shape, size: size, accent: tint)
        let c = CGPoint(x: size.width / 2, y: size.height / 2), s = side
        let glyph = Self.glyph(mark, center: c, side: s)
        let markColor = skin == .linea || skin == .fantasma ? Self.ivory.withAlphaComponent(skin == .fantasma ? 0.6 : 0.9) : tint
        let markLayer = Self.shape(glyph, fill: .clear, stroke: markColor, width: max(1.8, s * 0.065))
        if skin == .niji || skin == .sakura || skin == .kintsugi {
            markLayer.shadowColor = tint.cgColor; markLayer.shadowRadius = 6; markLayer.shadowOpacity = 0.9; markLayer.shadowOffset = .zero
        }
        if showMark { layer.addSublayer(markLayer) }
        if !skin.isMinimal, side >= 36 * min(1, scale) {
            let line = UIBezierPath(roundedRect: CGRect(x: c.x - 7 * scale, y: size.height - 10 * scale, width: 14 * scale, height: 1), cornerRadius: 0.5)
            layer.addSublayer(Self.shape(line, fill: tint.withAlphaComponent(0.3), stroke: nil, width: 0))
        }
        return layer
    }

    func letterFace(_ label: String, size: CGSize, tone: ShellPadTone? = nil, round: Bool = false, line: Bool = true) -> CALayer {
        if let legend { return legend.letterFace(label, size: size, tone: tone) }
        let side = min(size.width, size.height)
        let shape: UIBezierPath = skin.isMinimal || round
            ? UIBezierPath(ovalIn: CGRect(origin: .zero, size: size).insetBy(dx: 1, dy: 1))
            : UIBezierPath(roundedRect: CGRect(origin: .zero, size: size).insetBy(dx: 1, dy: 1), cornerRadius: min(19 * scale, side * 0.36))
        let tint = accent(tone)
        let layer = body(shape, size: size, accent: tint, wash: wash(tone))
        if !label.isEmpty {
            let letter = Self.text(L(label), size: size, fontSize: side * 0.46, color: skin.isMinimal ? Self.ivory : tint)
            if skin == .niji || skin == .sakura || skin == .kintsugi {
                letter.shadowColor = tint.cgColor; letter.shadowRadius = 6; letter.shadowOpacity = 0.9; letter.shadowOffset = .zero
            }
            layer.addSublayer(letter)
        }
        if line, !skin.isMinimal, side >= 36 * min(1, scale) {
            let c = CGPoint(x: size.width / 2, y: size.height / 2)
            let line = UIBezierPath(roundedRect: CGRect(x: c.x - 7 * scale, y: size.height - 10 * scale, width: 14 * scale, height: 1), cornerRadius: 0.5)
            layer.addSublayer(Self.shape(line, fill: tint.withAlphaComponent(0.3), stroke: nil, width: 0))
        }
        return layer
    }

    func sample(_ control: ShellPadControl, label: String, size: CGSize, console: ShellConsole, tone: ShellPadTone?) -> CALayer {
        if console.sony, case .button(let button) = control, let mark = Mark(button) { return face(mark, size: size) }
        return letterFace(label, size: size, tone: tone, round: console.bigA && label == "A")
    }

    func dpad(size: CGSize) -> CALayer {
        if let legend { return legend.dpad(size: size) }
        let tint = skin == .seta || skin == .niji ? UIColor(ShellTheme.lilac) : accent(nil)
        let container: CALayer
        let arm = size.width * 0.34
        let c = CGPoint(x: size.width / 2, y: size.height / 2)
        if skin.isMinimal {
            container = CALayer(); container.frame = CGRect(origin: .zero, size: size)
            let cross = UIBezierPath(roundedRect: CGRect(x: c.x - arm / 2, y: size.height * 0.04, width: arm, height: size.height * 0.92), cornerRadius: arm * 0.3)
            cross.append(UIBezierPath(roundedRect: CGRect(x: size.width * 0.04, y: c.y - arm / 2, width: size.width * 0.92, height: arm), cornerRadius: arm * 0.3))
            container.addSublayer(Self.shape(cross, fill: skin == .fantasma ? UIColor(white: 0, alpha: 0.12) : .clear, stroke: Self.ivory.withAlphaComponent(skin == .fantasma ? 0.22 : 0.6), width: 1.2))
        } else {
            container = body(UIBezierPath(ovalIn: CGRect(origin: .zero, size: size).insetBy(dx: 1, dy: 1)), size: size, accent: tint)
            let vertical = UIBezierPath(roundedRect: CGRect(x: c.x - arm / 2, y: size.height * 0.07, width: arm, height: size.height * 0.86), cornerRadius: 10 * scale)
            let horizontal = UIBezierPath(roundedRect: CGRect(x: size.width * 0.07, y: c.y - arm / 2, width: size.width * 0.86, height: arm), cornerRadius: 10 * scale)
            container.addSublayer(Self.shape(vertical, fill: tint.withAlphaComponent(0.10), stroke: nil, width: 0))
            container.addSublayer(Self.shape(horizontal, fill: tint.withAlphaComponent(0.10), stroke: nil, width: 0))
            container.addSublayer(Self.shape(UIBezierPath(ovalIn: CGRect(x: c.x - 2, y: c.y - 2, width: 4, height: 4)), fill: tint.withAlphaComponent(0.5), stroke: nil, width: 0))
        }
        for angle in [0.0, 90.0, 180.0, 270.0] {
            let chevron = UIBezierPath()
            chevron.move(to: CGPoint(x: -arm * 0.17, y: arm * 0.08)); chevron.addLine(to: CGPoint(x: 0, y: -arm * 0.09)); chevron.addLine(to: CGPoint(x: arm * 0.17, y: arm * 0.08))
            let r = angle * .pi / 180
            chevron.apply(CGAffineTransform(rotationAngle: r).concatenating(CGAffineTransform(translationX: c.x + sin(r) * size.width * 0.33, y: c.y - cos(r) * size.height * 0.33)))
            let color = skin.isMinimal ? Self.ivory.withAlphaComponent(skin == .fantasma ? 0.55 : 0.85) : tint
            container.addSublayer(Self.shape(chevron, fill: .clear, stroke: color, width: max(1.6, arm * 0.07)))
        }
        return container
    }

    func shoulder(_ label: String, size: CGSize) -> CALayer {
        if label == Self.keyboardSign {
            let key = shoulder("", size: size)
            key.addSublayer(Self.keyboardKey(size: size))
            return key
        }
        if let legend { return legend.shoulder(label, size: size) }
        let path = UIBezierPath(roundedRect: CGRect(origin: .zero, size: size).insetBy(dx: 1, dy: 1), cornerRadius: min(12 * scale, size.height * 0.42))
        let layer = body(path, size: size, accent: accent(nil))
        layer.addSublayer(Self.text(L(label), size: size, fontSize: size.height * 0.46, color: skin.isMinimal ? Self.ivory : accent(nil)))
        return layer
    }

    func pill(_ label: String, size: CGSize) -> CALayer {
        if let legend { return legend.pill(label, size: size) }
        let path = UIBezierPath(roundedRect: CGRect(origin: .zero, size: size).insetBy(dx: 1, dy: 1), cornerRadius: min(12 * scale, size.height * 0.42))
        let layer = body(path, size: size, accent: accent(nil))
        layer.addSublayer(Self.text(L(label), size: size, fontSize: size.height * 0.42, color: skin.isMinimal ? Self.ivory : accent(nil).withAlphaComponent(0.95)))
        return layer
    }

    func stickBase(size: CGSize, tone: ShellPadTone? = nil) -> CALayer {
        if let legend { return legend.stickBase(size: size, tone: tone) }
        let path = UIBezierPath(ovalIn: CGRect(origin: .zero, size: size).insetBy(dx: 1, dy: 1))
        if skin.isMinimal { return Self.shape(path, fill: skin == .fantasma ? UIColor(white: 0, alpha: 0.08) : .clear, stroke: Self.ivory.withAlphaComponent(skin == .fantasma ? 0.18 : 0.45), width: 1) }
        let layer = body(path, size: size, accent: accent(tone), wash: wash(tone))
        layer.opacity = 0.85
        return layer
    }

    func stickKnob(size: CGSize, label: String, tone: ShellPadTone? = nil) -> CALayer {
        if let legend { return legend.stickKnob(size: size, label: label, tone: tone) }
        let path = UIBezierPath(ovalIn: CGRect(origin: .zero, size: size))
        let knob: CALayer
        if skin.isMinimal {
            knob = Self.shape(path, fill: UIColor(white: 1, alpha: skin == .fantasma ? 0.10 : 0.06), stroke: Self.ivory.withAlphaComponent(skin == .fantasma ? 0.35 : 0.8), width: 1.2)
        } else {
            knob = CALayer()
            let tint = accent(tone)
            knob.addSublayer(Self.gradient(path, size: size, colors: [Self.mix(wash(tone), UIColor(ShellTheme.padKnobHigh), 0.35), UIColor(ShellTheme.padKnobLow)]))
            let rim = Self.shape(path, fill: .clear, stroke: tint.withAlphaComponent(0.6), width: 1.2)
            if skin != .seta { rim.shadowColor = tint.cgColor; rim.shadowRadius = 8; rim.shadowOpacity = 0.8; rim.shadowOffset = .zero }
            knob.addSublayer(rim)
            knob.shadowColor = UIColor.black.cgColor; knob.shadowOpacity = 0.5; knob.shadowRadius = 4; knob.shadowOffset = CGSize(width: 0, height: 2); knob.shadowPath = path.cgPath
        }
        knob.bounds = CGRect(origin: .zero, size: size)
        knob.addSublayer(Self.text(L(label), size: size, fontSize: size.height * 0.28, color: skin.isMinimal ? Self.ivory.withAlphaComponent(0.8) : accent(tone)))
        return knob
    }

    static func shape(_ path: UIBezierPath, fill: UIColor?, stroke: UIColor?, width: CGFloat) -> CAShapeLayer {
        let layer = CAShapeLayer()
        layer.path = path.cgPath
        layer.fillColor = (fill ?? .clear).cgColor
        layer.strokeColor = stroke?.cgColor
        layer.lineWidth = width
        layer.lineCap = .round; layer.lineJoin = .round
        layer.contentsScale = UIScreen.main.scale
        return layer
    }

    static func gradient(_ path: UIBezierPath, size: CGSize, colors: [UIColor]) -> CALayer {
        let g = CAGradientLayer()
        g.frame = CGRect(origin: .zero, size: size)
        g.colors = colors.map(\.cgColor)
        g.startPoint = CGPoint(x: 0, y: 0); g.endPoint = CGPoint(x: 1, y: 1)
        let mask = CAShapeLayer(); mask.path = path.cgPath
        g.mask = mask
        return g
    }

    static func mix(_ a: UIColor, _ b: UIColor, _ t: CGFloat) -> UIColor {
        var (r1, g1, b1, a1, r2, g2, b2, a2): (CGFloat, CGFloat, CGFloat, CGFloat, CGFloat, CGFloat, CGFloat, CGFloat) = (0, 0, 0, 0, 0, 0, 0, 0)
        a.getRed(&r1, green: &g1, blue: &b1, alpha: &a1); b.getRed(&r2, green: &g2, blue: &b2, alpha: &a2)
        return UIColor(red: r1 * t + r2 * (1 - t), green: g1 * t + g2 * (1 - t), blue: b1 * t + b2 * (1 - t), alpha: a1 * t + a2 * (1 - t))
    }

    static func fitted(_ string: String, size: CGSize, font: UIFont, kern: CGFloat) -> UIFont {
        let room = size.width - max(10, min(size.height * 0.8, size.width * 0.25))
        let measured = (string as NSString).size(withAttributes: [.font: font, .kern: kern]).width
        guard measured > room, room > 0 else { return font }
        return font.withSize(max(7, font.pointSize * room / measured))
    }

    static func text(_ string: String, size: CGSize, fontSize: CGFloat, color: UIColor) -> CATextLayer {
        let layer = CATextLayer()
        let font = fitted(string, size: size, font: .systemFont(ofSize: max(9, fontSize), weight: .bold), kern: 0.2)
        layer.string = NSAttributedString(string: string, attributes: [.font: font, .foregroundColor: color, .kern: 0.2])
        layer.alignmentMode = .center
        layer.contentsScale = UIScreen.main.scale
        layer.frame = CGRect(x: 0, y: (size.height - font.lineHeight) / 2, width: size.width, height: font.lineHeight)
        return layer
    }

    static let keyboardSign = "⌨\u{FE0E}"

    static func keyboardKey(size: CGSize) -> CALayer {
        let layer = CALayer()
        layer.frame = CGRect(origin: .zero, size: size)
        let configuration = UIImage.SymbolConfiguration(pointSize: min(size.height * 0.52, size.width * 0.3), weight: .medium)
        guard let symbol = UIImage(systemName: "keyboard", withConfiguration: configuration)?.withTintColor(UIColor(ShellTheme.ink), renderingMode: .alwaysOriginal) else { return layer }
        let picture = CALayer()
        picture.contents = UIGraphicsImageRenderer(size: symbol.size).image { _ in symbol.draw(at: .zero) }.cgImage
        picture.contentsScale = UIScreen.main.scale
        picture.frame = CGRect(x: (size.width - symbol.size.width) / 2, y: (size.height - symbol.size.height) / 2, width: symbol.size.width, height: symbol.size.height)
        layer.addSublayer(picture)
        return layer
    }

    func caption(_ string: String, size: CGSize, fontSize: CGFloat) -> CALayer {
        legend?.caption(string, size: size, fontSize: fontSize) ?? Self.text(string, size: size, fontSize: fontSize, color: UIColor(ShellTheme.ink))
    }

    func visibilityKey(hidden: Bool, size: CGSize) -> CALayer {
        legend?.visibilityKey(hidden: hidden, size: size) ?? Self.visibilityKey(hidden: hidden, size: size)
    }

    static func visibilityKey(hidden: Bool, size: CGSize) -> CALayer {
        let disc = CAShapeLayer()
        disc.frame = CGRect(origin: .zero, size: size)
        disc.path = UIBezierPath(ovalIn: disc.bounds.insetBy(dx: 0.5, dy: 0.5)).cgPath
        disc.fillColor = UIColor(ShellTheme.padBase).withAlphaComponent(0.82).cgColor
        disc.strokeColor = UIColor(ShellTheme.gold).withAlphaComponent(0.55).cgColor
        disc.lineWidth = 1
        let configuration = UIImage.SymbolConfiguration(pointSize: size.height * 0.42, weight: .semibold)
        if let symbol = UIImage(systemName: hidden ? "eye" : "eye.slash", withConfiguration: configuration)?
            .withTintColor(UIColor(ShellTheme.ink), renderingMode: .alwaysOriginal) {
            let image = UIGraphicsImageRenderer(size: symbol.size).image { _ in symbol.draw(at: .zero) }
            let glyph = CALayer()
            glyph.contents = image.cgImage
            glyph.contentsGravity = .resizeAspect
            glyph.contentsScale = UIScreen.main.scale
            let side = size.height * 0.56
            glyph.frame = CGRect(x: (size.width - side) / 2, y: (size.height - side) / 2, width: side, height: side)
            disc.addSublayer(glyph)
        }
        return disc
    }
}
