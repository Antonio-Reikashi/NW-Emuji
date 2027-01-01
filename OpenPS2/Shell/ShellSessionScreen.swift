// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit

struct ShellChromeFrames: Equatable {
    var size = CGSize.zero
    var safe = UIEdgeInsets.zero
    var landscape = false
    var picture = CGRect.zero
    var chromeLeft = CGRect.zero, chromeRight = CGRect.zero
    var fastForward = CGRect.zero
    var edge = false
    var liveBand = CGRect.zero
    var fps = CGRect.zero, battery = CGRect.zero
    var fastForwardOverlay: Bool { landscape && edge && !fastForward.isEmpty && ShellEdgeChrome.fastForwardOverlay(size: size, safe: safe) == fastForward }
    var chromeColumn: CGRect { fastForward.isEmpty ? chromeLeft : chromeLeft.union(fastForward) }
    var padExclusion: CGRect {
        if landscape, n3dsKeyStrip != nil { return picture }
        if landscape, let clear = clearCentre { return liveBand.isEmpty ? clear : clear.union(liveBand) }
        let base = landscape ? picture : picture.union(CGRect(x: 0, y: chromeLeft.minY, width: size.width, height: ShellPadGeometry.portraitBar))
        return liveBand.isEmpty ? base : base.union(liveBand)
    }
    var clearCentre: CGRect?
    var n3dsLarge: Int = 20
    var n3dsKeyStrip: CGRect?
    var eye = CGRect.zero

    init() {}
    init(_ f: ShellPadFrames, size: CGSize, safe: UIEdgeInsets) {
        self.size = size; self.safe = safe
        landscape = f.landscape; picture = f.picture; chromeLeft = f.chromeLeft; chromeRight = f.chromeRight; edge = f.edge
        fastForward = f.fastForward
        liveBand = f.liveBand; fps = f.fps; battery = f.battery; eye = f.eye
    }
}

enum ShellFastForwardPlacement {
    static let gap: CGFloat = 6
    static func under(_ pause: CGRect) -> CGRect {
        CGRect(x: pause.minX, y: pause.maxY + gap, width: pause.width, height: pause.height)
    }
    static func beside(_ pause: CGRect, leftLimit: CGFloat) -> CGRect {
        let left = pause.minX - gap - pause.width
        return CGRect(x: left >= leftLimit ? left : pause.maxX + gap, y: pause.minY, width: pause.width, height: pause.height)
    }
}

enum ShellStatusStrip {
    static let visibleKey = "nw.game.fps"
    static let height: CGFloat = 16, margin: CGFloat = 4
    static let fpsWidth: CGFloat = 96, fpsMinimum: CGFloat = 70
    static let batteryWidth: CGFloat = 60, batteryMinimum: CGFloat = 52
    static let loadWidth: CGFloat = 230, loadMinimum: CGFloat = 130
    static var shown: Bool { UserDefaults.standard.object(forKey: visibleKey) as? Bool ?? true }

    static func top(_ safe: UIEdgeInsets, _ standard: CGFloat, size: CGSize? = nil) -> CGFloat {
        if let size, bandRects(size: size, safe: safe) != nil { return safe.top + standard }
        return shown ? max(safe.top + standard, safe.top + margin + height + 4) : safe.top + standard
    }

    static let bandSize = CGSize(width: ShellEdgeChrome.column, height: 30)
    static let bandLoad: CGFloat = 46

    static func bandRects(size: CGSize, safe: UIEdgeInsets) -> (fps: CGRect, battery: CGRect)? {
        guard shown, size.width > size.height, let edge = ShellEdgeChrome.frames(size: size, safe: safe),
              let display = ShellEdgeChrome.display(size: size, safe: safe) else { return nil }
        let clearance = ShellEdgeChrome.clearance, w = bandSize.width, h = bandSize.height
        let side = ShellPadGeometry.sides(safe, landscape: true).left
        let x = min(edge.left.midX - w / 2, side - w)
        let top = size.height / 2 + display.housingLength / 2 + clearance
        let radius = display.cornerRadius, reach = radius - clearance
        var low = size.height - 8
        if x < radius {
            let dx = radius - x
            guard dx < reach else { return nil }
            low = min(low, size.height - radius + (reach * reach - dx * dx).squareRoot())
        }
        let bottom = min(low, size.height - max(8, safe.bottom) - 30 - 6)
        guard x >= clearance, bottom - top >= h else { return nil }
        let fps = CGRect(x: x, y: top + (bottom - top - h) / 2, width: w, height: h)
        let column = edge.left.union(edge.fast).insetBy(dx: -4, dy: -4)
        guard !fps.intersects(column) else { return nil }
        let tall = h + bandLoad, floor = x + w <= side - 2 ? low : bottom
        let stack = CGRect(x: size.width - fps.maxX, y: top + (floor - top - tall) / 2, width: w, height: tall)
        if floor - top >= tall, !stack.intersects(edge.right.insetBy(dx: -4, dy: -4)) { return (fps, stack) }
        return (fps, CGRect(x: size.width - fps.maxX, y: fps.minY, width: w, height: h))
    }

    static func loadRect(_ f: ShellChromeFrames) -> CGRect {
        guard !f.fps.isEmpty, !f.battery.isEmpty, f.battery.height <= height, f.fps.height <= height else { return .zero }
        var left = f.fps.maxX + 6
        let right = f.battery.minX - 6
        if f.picture.minY < f.fps.maxY { left = max(left, f.picture.maxX + 6) }
        let width = min(right - left, loadWidth)
        guard width >= loadMinimum else { return .zero }
        return CGRect(x: right - width - (right - left - width) / 2, y: f.fps.minY, width: width, height: height)
    }

    static func limits(size: CGSize, safe: UIEdgeInsets, chrome: [CGRect]) -> (left: CGFloat, right: CGFloat) {
        let landscape = size.width > size.height
        let side = ShellPadGeometry.sides(safe, landscape: landscape)
        let square = safe.bottom == 0
        let pad: CGFloat = landscape ? (square ? 8 : 2) : 14
        let radius: CGFloat = square ? 0 : 72
        let y = safe.top + margin
        let corner = y >= radius ? 0 : radius - max(0, (radius - 2) * (radius - 2) - (radius - y) * (radius - y)).squareRoot()
        var left = max(side.left + pad, corner), right = size.width - max(side.right + pad, corner)
        for c in chrome where !c.isEmpty && c.maxY > y - 4 && c.minY < y + height + 4 {
            if c.midX < size.width / 2 { left = max(left, c.maxX + 4) } else { right = min(right, c.minX - 4) }
        }
        return (left, right)
    }

    static func needsRoom(size: CGSize, safe: UIEdgeInsets, picture: CGRect, chrome: [CGRect] = []) -> Bool {
        guard shown, bandRects(size: size, safe: safe) == nil, picture.minY < safe.top + margin + height + 4 else { return false }
        let edge = limits(size: size, safe: safe, chrome: chrome)
        return picture.minX - 4 - edge.left < fpsMinimum || edge.right - 4 - picture.maxX < batteryMinimum
    }

    static func rects(size: CGSize, safe: UIEdgeInsets, picture: CGRect, chrome: [CGRect] = []) -> (fps: CGRect, battery: CGRect) {
        guard shown, size.width > 0, size.height > 0 else { return (.zero, .zero) }
        if let band = bandRects(size: size, safe: safe) { return band }
        let edge = limits(size: size, safe: safe, chrome: chrome), y = safe.top + margin
        var fpsW = min(fpsWidth, (edge.right - edge.left) / 2 - 4), batteryW = min(batteryWidth, (edge.right - edge.left) / 2 - 4)
        if picture.minY < y + height + 4 {
            fpsW = min(fpsW, picture.minX - 4 - edge.left)
            batteryW = min(batteryW, edge.right - 4 - picture.maxX)
        }
        return (CGRect(x: edge.left, y: y, width: max(0, fpsW), height: height),
                CGRect(x: edge.right - max(0, batteryW), y: y, width: max(0, batteryW), height: height))
    }
}

enum ShellEdgeChrome {
    static let enabledKey = "nw.game.edgeChrome"
    static let changed = Notification.Name("NWEdgeChromeChanged")
    static func notifyChanged() {
        NotificationCenter.default.post(name: changed, object: nil)
        NotificationCenter.default.post(name: ShellPadCustom.changed, object: nil)
    }
    static let insetKey = "nw.game.edgeChrome.inset"
    static let insetRange: ClosedRange<Double> = 0...16
    static let clearance: CGFloat = 4
    static let column: CGFloat = 44

    static var enabled: Bool { UserDefaults.standard.object(forKey: enabledKey) == nil ? true : UserDefaults.standard.bool(forKey: enabledKey) }
    static var userInset: CGFloat {
        CGFloat(min(insetRange.upperBound, max(insetRange.lowerBound, UserDefaults.standard.double(forKey: insetKey))))
    }

    struct Display: Equatable {
        var family: String
        var cornerRadius: CGFloat
        var housingLength: CGFloat
        var housingDepth: CGFloat
    }

    static func display(size: CGSize, safe: UIEdgeInsets) -> Display? {
        let long = max(size.width, size.height), short = min(size.width, size.height)
        let band = min(safe.left, safe.right)
        func notch(_ radius: CGFloat, _ length: CGFloat, _ depth: CGFloat) -> Display { Display(family: "notch", cornerRadius: radius, housingLength: length, housingDepth: depth) }
        func island(_ radius: CGFloat) -> Display { Display(family: "Dynamic Island", cornerRadius: radius, housingLength: 150, housingDepth: 56) }
        switch (Int(long.rounded()), Int(short.rounded())) {
        case (812, 375): return notch(44, 244, 42)
        case (896, 414): return notch(41.5, 228, 38)
        case (844, 390): return notch(47.33, 230, 38)
        case (926, 428): return notch(53.33, 230, 38)
        case (852, 393), (932, 430): return island(55)
        case (874, 402), (956, 440), (912, 420): return island(62)
        default:
            guard short < 500 else { return nil }
            if band >= 56 { return Display(family: "Dynamic Island (unknown size)", cornerRadius: 72, housingLength: 170, housingDepth: band) }
            if band >= 40 { return Display(family: "notch (unknown size)", cornerRadius: 60, housingLength: 260, housingDepth: band) }
            return nil
        }
    }

    static func fastForward(left: CGRect, size: CGSize, display: Display) -> CGRect {
        let under = ShellFastForwardPlacement.under(left)
        let housingTop = size.height / 2 - display.housingLength / 2
        return under.maxY + clearance <= housingTop ? under : .zero
    }

    static func leftButton(size: CGSize, safe: UIEdgeInsets, display: Display, inset: CGFloat, button: CGFloat) -> CGRect? {
        let band = min(safe.left, safe.right), r = button / 2, radius = display.cornerRadius
        guard band >= 36 else { return nil }
        let housingTop = size.height / 2 - display.housingLength / 2
        let reach = radius - clearance - r
        guard reach > 0 else { return nil }
        for top in [10, 4] as [CGFloat] {
            var cx = max(band / 2, column / 2 + clearance) + inset
            while cx <= band + r + inset {
                defer { cx += 1 }
                var cy = max(safe.top + top, clearance) + r
                if cx < radius {
                    let dx = radius - cx
                    guard dx <= reach else { continue }
                    if cy < radius { cy = max(cy, radius - (reach * reach - dx * dx).squareRoot()) }
                }
                let frame = CGRect(x: cx - r, y: cy - r, width: button, height: button)
                guard frame.minX >= clearance, frame.maxY + clearance <= housingTop else { continue }
                return frame
            }
        }
        return nil
    }

    static func frames(size: CGSize, safe: UIEdgeInsets, button: CGFloat = ShellPadGeometry.chromeButton) -> (left: CGRect, right: CGRect, fast: CGRect)? {
        guard size.width > size.height, enabled, let display = display(size: size, safe: safe),
              let left = leftButton(size: size, safe: safe, display: display, inset: userInset, button: button) else { return nil }
        return (left, CGRect(x: size.width - left.maxX, y: left.minY, width: button, height: button), fastForward(left: left, size: size, display: display))
    }

    static func fastForwardOverlay(size: CGSize, safe: UIEdgeInsets) -> CGRect? {
        guard let f = frames(size: size, safe: safe), f.fast.isEmpty else { return nil }
        let x = max(f.left.minX, ShellPadGeometry.sides(safe, landscape: true).left + 2)
        return CGRect(x: x, y: f.left.maxY + ShellFastForwardPlacement.gap, width: f.left.width, height: f.left.height)
    }

    static func keepOut(_ left: CGRect, _ fast: CGRect) -> CGFloat { max(left.midX + column / 2, fast.maxX) + 4 }
    static func bottom(_ left: CGRect, _ fast: CGRect) -> CGFloat { max(left.maxY, fast.maxY) }

    static func railColumn(size: CGSize, safe: UIEdgeInsets) -> (keep: CGFloat, bottom: CGFloat)? {
        frames(size: size, safe: safe).map { f in
            let fast = fastForwardOverlay(size: size, safe: safe) ?? f.fast
            return (keepOut(f.left, fast), bottom(f.left, fast))
        }
    }

    static func reaches(_ frames: [CGRect], size: CGSize, column c: (keep: CGFloat, bottom: CGFloat)) -> Bool {
        let left = CGRect(x: 0, y: 0, width: c.keep, height: c.bottom + 6)
        let right = CGRect(x: size.width - c.keep, y: 0, width: c.keep, height: c.bottom + 6)
        return frames.contains { $0.intersects(left) || $0.intersects(right) }
    }

    static func padTop(size: CGSize, safe: UIEdgeInsets, keysFrom edge: CGFloat, standard: CGFloat) -> CGFloat {
        guard let c = railColumn(size: size, safe: safe) else { return standard }
        let high = ShellStatusStrip.top(safe, 10, size: size)
        return c.keep <= edge ? high : max(high, c.bottom + 6)
    }

    static func padFloor(_ frame: CGRect, size: CGSize, safe: UIEdgeInsets, standard: CGFloat) -> CGFloat {
        guard let c = railColumn(size: size, safe: safe) else { return standard }
        return frame.minX < c.keep || frame.maxX > size.width - c.keep ? c.bottom + 6 : ShellStatusStrip.top(safe, 8, size: size)
    }
}

enum ShellSessionLayout {
    static let retroDeck: CGFloat = 128
    static func n3dsAspect(_ twentieths: Int) -> CGFloat {
        CGFloat(400 + Int(320 / (Float(twentieths) / 20))) / 240
    }
    nonisolated(unsafe) static var n3dsLargeScreenSupported = true
    nonisolated(unsafe) static var n3dsLargeScreenMaximum = 80
    nonisolated(unsafe) static var n3dsSwapSupported = true
    static let n3dsTopRightKey = "nw.3ds.top-screen-right"
    static var n3dsLowerLeft: Bool { n3dsSwapSupported && UserDefaults.standard.object(forKey: n3dsTopRightKey) as? Bool ?? true }
    static let n3dsFitKey = "nw.3ds.fit-screen"
    static let n3dsLargeUpperKey = "nw.3ds.large-upper-screen"
    static var n3dsFit: Bool { UserDefaults.standard.object(forKey: n3dsFitKey) as? Bool ?? true }
    static var n3dsLargeUpper: Bool { n3dsLargeScreenSupported && UserDefaults.standard.object(forKey: n3dsLargeUpperKey) as? Bool ?? true }
    static func n3dsMinimumLower(screen: CGSize) -> CGFloat { min(screen.width, screen.height) < 500 ? 110 : 160 }
    static func n3dsLowerPixels(_ twentieths: Int) -> (width: Int, height: Int) {
        let p = Float(twentieths) / 20
        return (Int(320 / p), Int(240 / p))
    }
    static func n3dsLowerHeight(_ twentieths: Int, area: CGSize) -> CGFloat {
        let ratio = n3dsAspect(twentieths)
        return min(area.height, area.width / ratio) * CGFloat(n3dsLowerPixels(twentieths).height) / 240
    }
    static func padEdgeBand(_ pictureWidth: CGFloat) -> CGFloat { min(pictureWidth * 0.24, 160) }
    static let n3dsTouchClear: CGFloat = 48
    static func n3dsLarge(area: CGSize, screen: CGSize = .zero, padOnScreen: Bool = false) -> Int {
        guard n3dsLargeScreenSupported, area.width > 0, area.height > 0,
              n3dsLargeUpper else { return 20 }
        let room = 240 * area.width / area.height - 400
        let standard = room > 0 ? max(20, min(40, Int((20 * 320 / room).rounded(.up)))) : 40
        let maximum = min(80, n3dsLargeScreenMaximum)
        guard n3dsFit, maximum > 40, standard == 40 else { return standard }
        let full = room > 0 ? Int((20 * 320 / room).rounded(.up)) : maximum
        let minimum = n3dsMinimumLower(screen: screen == .zero ? area : screen)
        var best = standard
        for twentieths in 41...max(41, min(full, maximum)) where twentieths <= maximum {
            let lower = n3dsLowerPixels(twentieths)
            guard lower.width * 3 == lower.height * 4 else { continue }
            if n3dsLowerHeight(twentieths, area: area) < minimum { break }
            if padOnScreen {
                let width = min(area.width, area.height * n3dsAspect(twentieths))
                if width * CGFloat(lower.width) / CGFloat(400 + lower.width) - padEdgeBand(width) < n3dsTouchClear { break }
            }
            best = twentieths
        }
        return best
    }
    static func n3dsScreens(_ picture: CGRect, twentieths: Int, swapped: Bool) -> (upper: CGRect, lower: CGRect) {
        let lower = n3dsLowerPixels(max(20, twentieths))
        let lowerW = CGFloat(lower.width), lowerH = CGFloat(lower.height), totalW = 400 + lowerW
        let sx = picture.width / totalW, sy = picture.height / 240
        let upperX: CGFloat = swapped ? lowerW : 0, lowerX: CGFloat = swapped ? 0 : 400
        return (CGRect(x: picture.minX + upperX * sx, y: picture.minY, width: 400 * sx, height: picture.height),
                CGRect(x: picture.minX + lowerX * sx, y: picture.minY + (240 - lowerH) * sy, width: lowerW * sx, height: lowerH * sy))
    }

    static let n3dsUnderHeight: CGFloat = 144, n3dsUnderLeft: CGFloat = 260, n3dsUnderRight: CGFloat = 268
    static let n3dsUnderMiddle: CGFloat = 200, n3dsUnderMinimumUnit: CGFloat = 0.72
    static func n3dsUnderLeftLimit(safe: UIEdgeInsets) -> CGFloat {
        let side = ShellPadGeometry.sides(safe, landscape: true), edge = ShellPadGeometry.edges(safe, landscape: true)
        return max(side.left, edge.left) + 2 + 30 + 6
    }
    static func n3dsUnderStrip(size: CGSize, safe: UIEdgeInsets, below picture: CGRect) -> CGRect {
        let side = ShellPadGeometry.sides(safe, landscape: true), bottom = size.height - max(8, safe.bottom)
        return CGRect(x: side.left + 2, y: picture.maxY + 6, width: max(0, size.width - side.left - side.right - 4), height: max(0, bottom - picture.maxY - 6))
    }
    static func n3dsUnder(strip: CGRect, safe: UIEdgeInsets, unit: CGFloat) -> (u: CGFloat, middle: CGRect) {
        let leftLimit = max(strip.minX, n3dsUnderLeftLimit(safe: safe))
        let across = (strip.maxX - leftLimit - n3dsUnderMiddle - 24) / (n3dsUnderLeft + n3dsUnderRight)
        let u = max(0.01, min(unit, strip.height / n3dsUnderHeight, across))
        let left = max(leftLimit + n3dsUnderLeft * u, strip.minX + n3dsUnderRight * u) + 12
        let right = min(strip.maxX - n3dsUnderRight * u, strip.minX + strip.maxX - leftLimit - n3dsUnderLeft * u) - 12
        return (u, CGRect(x: left, y: strip.minY, width: max(0, right - left), height: strip.height))
    }
    static func n3dsPadUnit(size: CGSize, console: ShellConsole = .n3ds) -> CGFloat {
        let options = ShellConsoleOptions(console: console)
        return min(size.width, size.height) / 402 * options.scale * options.layout.scale
    }

    static let ndsPair: CGFloat = 8 / 3, ndsGap: CGFloat = 6
    static let ndsLayoutKey = "nw.play.nds.layout", ndsSwapKey = "nw.play.nds.swap"
    static var ndsAutomatic: Bool { !["side", "stacked"].contains(UserDefaults.standard.string(forKey: ndsLayoutKey) ?? "") }
    static var ndsSwapped: Bool { UserDefaults.standard.bool(forKey: ndsSwapKey) }
    static func ndsLargeSize(_ area: CGSize, keysOver: Bool) -> CGSize {
        let quarter = area.width / 4 - ndsGap
        let least = min((area.width - ndsGap) / 2, keysOver ? max(quarter, padEdgeBand(area.width) + n3dsTouchClear) : quarter)
        let main = min(area.height * 4 / 3, area.width - ndsGap - least)
        return CGSize(width: main + ndsGap + min(main, area.width - ndsGap - main), height: main * 0.75)
    }
    static func ndsScreens(_ picture: CGRect, lowerFirst: Bool, large: Bool) -> (upper: CGRect, lower: CGRect) {
        let first: CGRect, second: CGRect
        if picture.height > picture.width {
            first = CGRect(x: picture.minX, y: picture.minY, width: picture.width, height: picture.height / 2)
            second = first.offsetBy(dx: 0, dy: first.height)
        } else if large {
            let main = picture.height * 4 / 3, rest = picture.width - ndsGap - main
            first = CGRect(x: picture.maxX - main, y: picture.minY, width: main, height: picture.height)
            second = CGRect(x: picture.minX, y: picture.maxY - rest * 0.75, width: rest, height: rest * 0.75)
        } else {
            let half = (picture.width - ndsGap) / 2
            first = CGRect(x: picture.minX, y: picture.midY - half * 0.375, width: half, height: half * 0.75)
            second = first.offsetBy(dx: half + ndsGap, dy: 0)
        }
        return lowerFirst ? (second, first) : (first, second)
    }

    static func retroClear(_ frames: ShellChromeFrames) -> CGRect {
        let side = max(frames.safe.left, frames.safe.right)
        let needed = min(frames.size.width * 0.28, max(174, side + 148))
        let clear = frames.picture.insetBy(dx: min(frames.picture.width * 0.28, max(0, needed - frames.picture.minX)), dy: 0)
        return frames.liveBand.isEmpty ? clear : clear.union(frames.liveBand)
    }

    static func portraitBand(size: CGSize, safe: UIEdgeInsets) -> CGFloat {
        let band = ShellLiveText.reserve(landscape: false)
        guard size.height - safe.top - safe.bottom < size.width * 1.9 else { return band }
        return min(band, ShellLiveText.reserve(landscape: false, oneRow: true))
    }

    static func hiddenEye(size: CGSize, safe: UIEdgeInsets, n3ds: Bool = false) -> CGRect {
        let side: CGFloat = 30
        if size.width > size.height, let edge = ShellEdgeChrome.frames(size: size, safe: safe), let display = ShellEdgeChrome.display(size: size, safe: safe) {
            let c = CGPoint(x: edge.left.midX, y: size.height - max(8, safe.bottom) - side / 2)
            let radius = display.cornerRadius, clearance = ShellEdgeChrome.clearance
            let dx = max(0, radius - c.x), dy = max(0, c.y - (size.height - radius))
            let inCorner = dx > 0 && dy > 0 ? (dx * dx + dy * dy).squareRoot() + side / 2 + clearance <= radius : c.x - side / 2 >= clearance
            if inCorner, c.y - side / 2 >= size.height / 2 + display.housingLength / 2 + clearance {
                return CGRect(x: c.x - side / 2, y: c.y - side / 2, width: side, height: side)
            }
        } else if n3ds, size.width > size.height {
            let chrome = n3dsRailChrome(size: size, safe: safe)
            return CGRect(x: max(chrome.left.maxX, chrome.fast.maxX) + 8, y: chrome.left.midY - side / 2, width: side, height: side)
        }
        return ShellConsoleGeometry.visibilityKey(size: size, inset: safe, controls: [], select: .null, start: .null, reserved: [], padArea: false).frame
    }

    static func n3dsRailChrome(size: CGSize, safe: UIEdgeInsets) -> (left: CGRect, right: CGRect, fast: CGRect) {
        let button = ShellPadGeometry.chromeButton, sideEdge = ShellPadGeometry.edges(safe, landscape: true)
        let chromeTop = ShellStatusStrip.top(safe, 10)
        let left = CGRect(x: sideEdge.left + 19, y: chromeTop, width: button, height: button)
        let right = CGRect(x: size.width - sideEdge.right - 4 - button - 15, y: chromeTop, width: button, height: button)
        return (left, right, ShellFastForwardPlacement.beside(left, leftLimit: sideEdge.left))
    }

    static func clearOfEye(width: CGFloat, ratio: CGFloat, top: CGFloat, eye: CGRect, size: CGSize) -> CGFloat {
        guard !eye.isNull, CGRect(x: size.width / 2 - width / 2, y: top, width: width, height: width / ratio).intersects(eye) else { return width }
        let under = eye.minY > top ? min(width, (eye.minY - top) * ratio) : 0
        return max(1, under, min(width, size.width - 2 * eye.maxX))
    }

    static func frames(size: CGSize, safe: UIEdgeInsets, aspect: CGFloat, physical: Bool, tallPicture: Bool = false,
                       padHidden: Bool = false, controller: Bool = false, stretch: Bool = false, deck: CGFloat = 0, ndsLarge: Bool = false) -> ShellChromeFrames {
        func compose(screensOnTop: Bool?) -> ShellChromeFrames {
            layout(size: size, safe: safe, aspect: aspect, physical: physical, tallPicture: tallPicture, padHidden: padHidden,
                   controller: controller, stretch: stretch, deck: deck, ndsLarge: ndsLarge, screensOnTop: screensOnTop)
        }
        guard size.width > size.height, tallPicture, abs(aspect - 3) < 0.001, physical || controller || padHidden, n3dsLargeUpper else {
            return compose(screensOnTop: nil)
        }
        let rails = compose(screensOnTop: false), top = compose(screensOnTop: true)
        return top.picture.height >= rails.picture.height ? top : rails
    }

    private static func layout(size: CGSize, safe: UIEdgeInsets, aspect: CGFloat, physical: Bool, tallPicture: Bool, padHidden: Bool,
                               controller: Bool, stretch: Bool, deck: CGFloat, ndsLarge: Bool, screensOnTop: Bool?) -> ShellChromeFrames {
        var f = ShellChromeFrames()
        f.size = size; f.safe = safe
        guard size.width > 0, size.height > 0 else { return f }
        let ratio = aspect.isFinite && aspect > 0 ? aspect : 4 / 3
        f.landscape = size.width > size.height
        let button = ShellPadGeometry.chromeButton
        let edge = f.landscape ? ShellEdgeChrome.frames(size: size, safe: safe) : nil
        let keep = edge.map { ShellEdgeChrome.keepOut($0.left, $0.fast) } ?? 0
        f.edge = edge != nil
        let edgeButtons = edge.map { [$0.left, $0.right, $0.fast] } ?? []
        let ndsOver = f.landscape && ndsLarge && !padHidden && !controller
        let keysHidden = padHidden || physical || controller || ndsOver
        let composite3DS = f.landscape && tallPicture && abs(ratio - 3) < 0.001
        let eye = padHidden ? hiddenEye(size: size, safe: safe, n3ds: composite3DS).insetBy(dx: -4, dy: -4) : CGRect.null
        f.eye = padHidden ? eye.insetBy(dx: 4, dy: 4) : .zero
        let ndsUnder = f.landscape && tallPicture && abs(ratio - ndsPair) < 0.01 && !ndsLarge
        let pair: CGFloat = ndsUnder ? ndsPair : 3
        let n3dsTop = ndsUnder || composite3DS && (screensOnTop ?? (!(physical || controller) || !n3dsLargeUpper))
        if n3dsTop {
            let sideInset = ShellPadGeometry.sides(safe, landscape: true), rails = n3dsRailChrome(size: size, safe: safe)
            f.chromeLeft = edge?.left ?? rails.left
            f.chromeRight = edge?.right ?? rails.right
            let top = edge != nil ? ShellStatusStrip.top(safe, 8, size: size) : f.chromeLeft.maxY + 4
            let leftInset = max(sideInset.left, 8, keep), rightInset = max(sideInset.right, 8, keep)
            let band = ShellLiveText.reserve(landscape: true)
            let area = CGSize(width: max(1, size.width - leftInset - rightInset),
                              height: max(1, size.height - max(8, safe.bottom) - top - (band > 0 ? band + 6 : 0)))
            f.n3dsLarge = ndsUnder ? 20 : n3dsLarge(area: area, screen: size, padOnScreen: !keysHidden)
            if f.n3dsLarge == 20 {
                let full = CGSize(width: max(1, size.width - leftInset - rightInset), height: max(1, size.height - max(8, safe.bottom) - top - 6))
                let keys = keysHidden ? 0 : n3dsUnderHeight * min(n3dsPadUnit(size: size, console: ndsUnder ? .nds : .n3ds), n3dsUnderMinimumUnit)
                let width = clearOfEye(width: min(full.width, max(1, full.height - keys) * pair), ratio: pair, top: top, eye: eye, size: size)
                f.picture = CGRect(x: leftInset + (full.width - width) / 2, y: top, width: width, height: width / pair)
                let strip = n3dsUnderStrip(size: size, safe: safe, below: f.picture)
                if !keysHidden { f.n3dsKeyStrip = strip }
                if band > 0 {
                    if keysHidden {
                        let w = min(f.picture.width, 640, eye.isNull ? .infinity : size.width - 2 * eye.maxX)
                        f.liveBand = CGRect(x: f.picture.midX - w / 2, y: strip.minY, width: w, height: strip.height)
                    } else {
                        f.liveBand = n3dsUnder(strip: strip, safe: safe, unit: n3dsPadUnit(size: size, console: ndsUnder ? .nds : .n3ds)).middle
                    }
                    if f.liveBand.height < 1 || f.liveBand.width < 1 { f.liveBand = .zero }
                }
            } else {
                func fit(_ area: CGSize) -> (twentieths: Int, width: CGFloat) {
                    let t = n3dsLarge(area: area, screen: size, padOnScreen: !keysHidden)
                    return (t, min(area.width, area.height * n3dsAspect(t)))
                }
                var best = (twentieths: f.n3dsLarge, width: min(area.width, area.height * n3dsAspect(f.n3dsLarge)))
                if clearOfEye(width: best.width, ratio: n3dsAspect(best.twentieths), top: top, eye: eye, size: size) < best.width {
                    let under = fit(CGSize(width: area.width, height: max(1, eye.minY - top - (band > 0 ? band + 6 : 0))))
                    let between = fit(CGSize(width: max(1, min(area.width, size.width - 2 * eye.maxX)), height: area.height))
                    best = under.width / n3dsAspect(under.twentieths) >= between.width / n3dsAspect(between.twentieths) ? under : between
                }
                f.n3dsLarge = best.twentieths
                let pictureRatio = n3dsAspect(best.twentieths), width = best.width, height = width / pictureRatio
                f.picture = CGRect(x: leftInset + (area.width - width) / 2, y: top, width: width, height: height)
                f.clearCentre = keysHidden ? nil : f.picture.insetBy(dx: padEdgeBand(f.picture.width), dy: 0)
                if band > 0 {
                    let clear = f.clearCentre ?? f.picture
                    f.liveBand = CGRect(x: clear.minX, y: f.picture.maxY + 6, width: clear.width, height: band)
                }
            }
        } else if f.landscape {
            let side = max(safe.left, safe.right)
            let oneSided = safe.left != safe.right ? ShellPadGeometry.edges(safe, landscape: true).left + 46 : 0
            let rail = keysHidden ? (edge != nil ? max(side + 8, keep) : max(84, side + 40, oneSided))
                                  : min(size.width * 0.28, max(174, side + 148))
            let bottomInset = keysHidden && (edge != nil || controller || padHidden) ? 0 : safe.bottom
            let band = ShellLiveText.reserve(landscape: true)
            func lay(_ rail: CGFloat) {
                var area = CGRect(x: rail, y: max(safe.top, 0) + 8, width: max(1, size.width - 2 * rail), height: max(1, size.height - safe.top - bottomInset - 16))
                if band > 0 { area.size.height = max(1, area.height - band - 6) }
                func place() -> CGFloat {
                    if stretch, !tallPicture { f.picture = area; return area.width / area.height }
                    if composite3DS { f.n3dsLarge = n3dsLarge(area: area.size, screen: size) }
                    let pair = ndsLarge ? ndsLargeSize(area.size, keysOver: ndsOver) : .zero
                    let pictureRatio = composite3DS ? n3dsAspect(f.n3dsLarge) : ndsLarge ? pair.width / pair.height : ratio
                    let width = min(area.width, area.height * pictureRatio), height = width / pictureRatio
                    f.picture = CGRect(x: area.midX - width / 2, y: max(area.minY, area.midY - height / 2), width: width, height: height)
                    return pictureRatio
                }
                var pictureRatio = place()
                if ShellStatusStrip.needsRoom(size: size, safe: safe, picture: f.picture, chrome: edgeButtons) {
                    let top = ShellStatusStrip.top(safe, 8)
                    area.size.height = max(1, area.maxY - top); area.origin.y = top
                    pictureRatio = place()
                }
                f.liveBand = .zero
                if band > 0 {
                    let full = min(area.width, (area.height + band + 6) * pictureRatio)
                    let bandWidth = max(f.picture.width * 0.6, full - 2 * padEdgeBand(full))
                    f.liveBand = CGRect(x: f.picture.midX - bandWidth / 2, y: f.picture.maxY + 6, width: bandWidth, height: band)
                }
            }
            lay(rail)
            if f.picture.intersects(eye) || f.liveBand.intersects(eye) { lay(max(rail, eye.maxX)) }
            if ndsOver { f.clearCentre = f.picture.insetBy(dx: padEdgeBand(f.picture.width), dy: 0) }
            if let edge {
                f.chromeLeft = edge.left; f.chromeRight = edge.right
            } else {
                let sideEdge = ShellPadGeometry.edges(safe, landscape: true)
                let leftEdge = sideEdge.left, rightEdge = size.width - sideEdge.right
                let leftX = min(leftEdge + 4 + 15, f.picture.minX - button - 8), chromeTop = ShellStatusStrip.top(safe, 10)
                f.chromeLeft = CGRect(x: max(4, leftX), y: chromeTop, width: button, height: button)
                f.chromeRight = CGRect(x: min(size.width - button - 4, max(f.picture.maxX + 8, rightEdge - 4 - button - 15)), y: chromeTop, width: button, height: button)
            }
        } else {
            let m = ShellPadGeometry.pictureMargin
            let pictureTop = ShellStatusStrip.top(safe, 4)
            let usable = size.height - (pictureTop - 4) - safe.bottom
            let content = ShellPadGeometry.portraitContent(size: size, safe: safe)
            let band = portraitBand(size: size, safe: safe)
            let bandRoom = band > 0 ? band + 4 : 0
            var cap = keysHidden ? usable - ShellPadGeometry.portraitBar - 24 - bandRoom : usable * (tallPicture ? 0.57 : 0.5)
            if !eye.isNull { cap = min(cap, eye.minY - ShellPadGeometry.portraitBar - 6 - bandRoom - pictureTop) }
            if !keysHidden, deck > 0 { cap = min(cap, max(1, size.height - safe.bottom - deck - ShellPadGeometry.portraitBar - 6 - bandRoom - pictureTop)) }
            var width = content.width - 2 * m, height = width / ratio
            if height > cap { height = max(1, cap); width = height * ratio }
            f.picture = CGRect(x: content.x + (content.width - width) / 2, y: pictureTop, width: width, height: height)
            if band > 0 { f.liveBand = CGRect(x: content.x + m, y: f.picture.maxY + 6, width: content.width - 2 * m, height: band) }
            let barY = f.picture.maxY + 6 + bandRoom
            f.chromeLeft = CGRect(x: content.x + 16, y: barY, width: content.width / 2 - 16, height: ShellPadGeometry.portraitBar - 4)
            f.chromeRight = CGRect(x: content.x + content.width / 2, y: barY, width: content.width / 2 - 14, height: ShellPadGeometry.portraitBar - 4)
        }
        if f.landscape {
            if let edge, f.chromeLeft == edge.left { f.fastForward = ShellEdgeChrome.fastForwardOverlay(size: size, safe: safe) ?? edge.fast }
            else if n3dsTop { f.fastForward = ShellFastForwardPlacement.beside(f.chromeLeft, leftLimit: ShellPadGeometry.edges(safe, landscape: true).left) }
            else { f.fastForward = ShellFastForwardPlacement.under(f.chromeLeft) }
        }
        (f.fps, f.battery) = ShellStatusStrip.rects(size: size, safe: safe, picture: f.picture, chrome: edgeButtons)
        return f
    }
}

struct ShellSessionChrome: View {
    let session: any ShellEmulatorSession
    let frames: ShellChromeFrames
    @AppStorage(ShellStatusStrip.visibleKey) private var showFPS = true
    @State private var note: String?

    var body: some View {
        ZStack(alignment: .topLeading) { content }
            .frame(width: frames.size.width, height: frames.size.height, alignment: .topLeading)
            .environment(\.layoutDirection, .leftToRight)
            .onAppear { NWFrameGenMeter.reset(); ShellShaderActivity.shared.watch() }
            .task(id: showFPS) { if showFPS { await ShellLoadMonitor.shared.run() } }
    }

    @ViewBuilder private var content: some View {
        let f = frames
        let stacked = f.landscape && ShellStatusStrip.bandRects(size: f.size, safe: f.safe).map { $0.fps == f.fps } == true
        if showFPS, !f.fps.isEmpty, stacked {
            VStack(spacing: 1) {
                if ShellThermal.shared.mode != .normal { ShellThermalBadge(iconOnly: true, iconSide: 10) }
                if note != nil || ShellAirPlayStream.shared.streaming || ShellExternalScreen.shared.connected {
                    status(compact: true, fps: true)
                } else if ShellShaderActivity.shared.line != nil {
                    ShellShaderLine(compact: true, stacked: true)
                } else {
                    ShellFPSLabel(session: session, stacked: true)
                }
            }
            .frame(width: f.fps.width, height: f.fps.height)
            .offset(x: f.fps.minX, y: f.fps.minY)
        }
        if showFPS, !f.battery.isEmpty, stacked {
            VStack(spacing: 2) {
                if f.battery.height > ShellStatusStrip.bandSize.height { ShellLoadGauge(stacked: true) }
                ShellBatteryGauge(stacked: true)
            }
                .frame(width: f.battery.width, height: f.battery.height)
                .offset(x: f.battery.minX, y: f.battery.minY)
        }
        if showFPS, !f.fps.isEmpty, !stacked {
            HStack(spacing: 3) {
                if f.landscape {
                    ShellThermalBadge(iconOnly: true, iconSide: 14)
                    status(compact: true, fps: true)
                } else {
                    ShellFPSLabel(session: session)
                }
            }
            .frame(width: f.fps.width, height: f.fps.height, alignment: .leading)
            .offset(x: f.fps.minX, y: f.fps.minY)
        }
        if showFPS, !f.battery.isEmpty, !stacked {
            if f.landscape {
                ShellBatteryGauge()
                    .frame(width: f.battery.width, height: f.battery.height, alignment: .trailing)
                    .offset(x: f.battery.minX, y: f.battery.minY)
            }
            let load = ShellStatusStrip.loadRect(f)
            if !load.isEmpty {
                ShellLoadGauge()
                    .frame(width: load.width, height: load.height)
                    .offset(x: load.minX, y: load.minY)
            }
        }
        if f.landscape {
            let button = ShellPadGeometry.chromeButton
            if !f.fastForward.isEmpty {
                fastForward(size: button, plain: false)
                    .shellTourTarget(.fastForward)
                    .opacity(f.fastForwardOverlay ? ShellConsoleOptions(console: session.console).opacity(landscape: true) : 1)
                    .offset(x: f.fastForward.minX, y: f.fastForward.minY)
            }
            ShellGameIconButton(symbol: "pause.fill", label: "Pausa", size: button) { pause() }
                .accessibilityIdentifier("nw.game.pause")
                .shellTourTarget(.pause)
                .offset(x: f.chromeLeft.minX, y: f.chromeLeft.minY)
            if session.capabilities.contains(.study) {
                ShellWayfinderButton(size: button) { ShellTurbo.stop(); session.study() }
                    .shellTourTarget(.compass)
                    .offset(x: f.chromeRight.minX, y: f.chromeRight.minY)
            }
        } else {
            HStack(spacing: 10) {
                VStack(alignment: .leading, spacing: 2) {
                    Text(verbatim: session.title)
                        .font(ShellTheme.display(16)).foregroundStyle(ShellTheme.ink)
                        .lineLimit(1).truncationMode(.tail)
                        .frame(minWidth: 0, maxWidth: .infinity, alignment: .leading)
                    HStack(spacing: 6) {
                        ShellBackendLabel(console: session.console)
                        ShellShaderLine()
                        ShellThermalBadge()
                        status(compact: ShellThermal.shared.mode != .normal, fps: false)
                    }
                }
                Spacer(minLength: 8)
                HStack(spacing: 0) {
                    fastForward(size: 38, plain: true)
                        .shellTourTarget(.fastForward)
                    ShellGameIconButton(symbol: "pause.fill", label: "Pausa", size: 38, plain: true) { pause() }
                        .accessibilityIdentifier("nw.game.pause")
                        .shellTourTarget(.pause)
                    if session.capabilities.contains(.quickSave) {
                        ShellGameIconButton(symbol: "bookmark", label: "Salva stato", size: 38, plain: true) { quickSave() }
                            .accessibilityIdentifier("nw.game.quicksave")
                            .shellTourTarget(.saveButton)
                    }
                    if session.capabilities.contains(.study) {
                        ShellWayfinderButton(size: 38, plain: true) { ShellTurbo.stop(); session.study() }
                            .shellTourTarget(.compass)
                    }
                }
                .padding(.horizontal, 4)
                .background(Capsule().fill(ShellTheme.toolbar.opacity(0.92)))
                .overlay(Capsule().strokeBorder(ShellTheme.rim, lineWidth: 1))
            }
            .frame(width: f.chromeRight.maxX - f.chromeLeft.minX, height: f.chromeLeft.height)
            .offset(x: f.chromeLeft.minX, y: f.chromeLeft.minY)
        }
    }

    private func fastForward(size: CGFloat, plain: Bool) -> some View {
        TimelineView(.periodic(from: ShellPulse.start, by: ShellPictureState.shown(session) ? 1 : 0.5)) { _ in
            if ShellFastForward.available(session) || ShellTour.shared.shows(.fastForward, session) {
                ShellFastForwardButton(session: session, size: size, plain: plain)
            }
        }
    }

    @ViewBuilder private func status(compact: Bool, fps: Bool) -> some View {
        if let note {
            Text(LocalizedStringKey(note)).font(.system(size: compact ? 10 : 12, weight: .semibold)).foregroundStyle(ShellTheme.mint)
                .lineLimit(1).minimumScaleFactor(0.7)
        } else if ShellAirPlayStream.shared.streaming {
            Label(ShellAirPlayStream.shared.statusText, systemImage: "airplayvideo").labelStyle(.titleAndIcon)
                .font(.system(size: compact ? 10 : 12, weight: .semibold)).foregroundStyle(ShellTheme.sky)
                .lineLimit(1).minimumScaleFactor(0.6)
                .accessibilityIdentifier("nw.game.airplay")
        } else if ShellExternalScreen.shared.connected {
            Label(ShellExternalScreen.shared.displayName, systemImage: "tv").labelStyle(.titleAndIcon)
                .font(.system(size: compact ? 10 : 12, weight: .semibold)).foregroundStyle(ShellTheme.sky)
                .lineLimit(1).minimumScaleFactor(0.6)
                .accessibilityLabel(ShellExternalScreen.shared.statusText)
        } else if fps, ShellShaderActivity.shared.line != nil {
            ShellShaderLine(compact: true)
        } else if fps {
            ShellFPSLabel(session: session)
        }
    }

    private func pause() { session.pauseMenuVisible = true }

    private func quickSave() {
        ShellSessionCenter.shared.requestedSlotMode = .save
        session.pauseMenuVisible = true
    }

    private func flash(_ text: String) {
        withAnimation { note = text }
        DispatchQueue.main.asyncAfter(deadline: .now() + 2.2) { withAnimation { if note == text { note = nil } } }
    }
}

struct ShellEditBanner: View {
    let session: any ShellEmulatorSession
    let frames: ShellChromeFrames
    private let editor = ShellPadEditor.shared
    @State private var grab: CGPoint?
    static func rect(_ f: ShellChromeFrames) -> CGRect {
        ShellPadEditor.shared.bannerRect(picture: f.picture, size: f.size, safe: f.safe)
    }
    var body: some View {
        let f = frames
        let rect = Self.rect(f)
        let width = min(max(280, f.picture.width - 24), 360, f.size.width - f.safe.left - f.safe.right - 24)
        VStack(spacing: 10) {
            Capsule().fill(Color.white.opacity(0.28)).frame(width: 36, height: 4).accessibilityHidden(true)
            VStack(spacing: 4) {
                Text("Disponi i comandi").font(ShellTheme.display(17)).foregroundStyle(ShellTheme.ink)
                Text(f.landscape ? L("Trascina un comando per spostarlo. Toccalo e pizzica, o usa − e +, per cambiarne la grandezza. Vale per l'orizzontale.")
                                 : L("Trascina un comando per spostarlo. Toccalo e pizzica, o usa − e +, per cambiarne la grandezza. Vale per il verticale."))
                    .font(.system(size: 12)).foregroundStyle(ShellTheme.muted).multilineTextAlignment(.center)
                    .fixedSize(horizontal: false, vertical: true)
            }
            ShellPadSizeRow()
            HStack(spacing: 10) {
                ShellOutlineButton(title: "Ripristina", symbol: "arrow.counterclockwise") { session.resetPadArrangement(landscape: f.landscape) }
                ShellGoldButton(title: "Fine", symbol: "checkmark") { session.editingPad = false }
            }
        }
        .padding(.horizontal, 14).padding(.top, 8).padding(.bottom, 12)
        .frame(width: width)
        .background(RoundedRectangle(cornerRadius: 22, style: .continuous).fill(ShellTheme.paper.opacity(0.95)))
        .overlay(RoundedRectangle(cornerRadius: 22, style: .continuous).strokeBorder(ShellTheme.gold.opacity(0.4), lineWidth: 1))
        .onGeometryChange(for: CGSize.self) { $0.size } action: { editor.bannerSize = $0 }
        .contentShape(Rectangle())
        .gesture(DragGesture(minimumDistance: 6, coordinateSpace: .global)
            .onChanged { value in
                let start = grab ?? CGPoint(x: rect.midX, y: rect.midY)
                grab = start
                editor.bannerPlace = CGPoint(x: (start.x + value.translation.width) / max(1, f.size.width), y: (start.y + value.translation.height) / max(1, f.size.height))
            }
            .onEnded { _ in grab = nil })
        .position(x: rect.midX, y: rect.midY)
        .animation(grab == nil ? .easeOut(duration: 0.18) : nil, value: rect)
    }
}

private struct ShellBelowStatusBar: Shape {
    let top: CGFloat
    func path(in rect: CGRect) -> Path { Path(CGRect(x: rect.minX - 100, y: rect.minY - top, width: rect.width + 200, height: rect.height + top + 200)) }
}

struct ShellPauseLayer: View {
    let session: any ShellEmulatorSession
    let frames: ShellChromeFrames
    var body: some View {
        let f = frames
        let aside = ShellFastForward.shared.peeking
        ZStack(alignment: .topLeading) {
            Color.black.opacity(0.5).frame(width: f.size.width, height: f.size.height)
                .contentShape(Rectangle())
                .onTapGesture { session.pauseMenuVisible = false }
            ShellPauseView(session: session, landscape: f.landscape)
                .frame(width: f.size.width - f.safe.left - f.safe.right, height: f.size.height - f.safe.top - f.safe.bottom)
                .clipShape(ShellBelowStatusBar(top: f.landscape ? f.safe.top : 0))
                .offset(x: f.safe.left, y: f.safe.top)
                .transition(.opacity.combined(with: .scale(scale: 0.97)))
        }
        .opacity(aside ? 0 : 1)
        .onAppear { ShellFastForward.shared.pauseOpened(); ShellTurbo.stop() }
        .onDisappear { ShellTurbo.stop(); ShellFastForward.shared.pauseClosed(session) }
    }
}

struct ShellGraphicsPreparationCard: View {
    let session: any ShellEmulatorSession
    let frames: ShellChromeFrames
    static let delay: CFTimeInterval = 0.5
    static let cap: CFTimeInterval = 30
    @MainActor private static var since: CFTimeInterval?
    @MainActor private static var capped = false

    static func rect(_ f: ShellChromeFrames) -> CGRect {
        let width = min(f.picture.width - 24, 320.0)
        return CGRect(x: f.picture.midX - width / 2, y: f.picture.midY - 60, width: width, height: 120)
    }

    @MainActor static func visible(_ session: any ShellEmulatorSession) -> (prepared: Int, total: Int)? {
        guard !ShellPictureState.shown(session), let progress = session.graphicsPreparation() else { since = nil; capped = false; return nil }
        let now = CACurrentMediaTime()
        let start = since ?? now
        since = start
        if now - start >= cap, !capped {
            capped = true
            session.skipGraphicsPreparation()
        }
        return now - start >= delay ? progress : nil
    }

    var body: some View {
        if !ShellPictureState.shown(session) { card }
    }

    private var card: some View {
        TimelineView(.periodic(from: .now, by: 0.25)) { _ in
            if let progress = Self.visible(session) {
                let f = frames
                let width = Self.rect(f).width
                VStack(spacing: 10) {
                    let files = ShellSwitchHost.filesCaption(session)
                    Text(files ?? (progress.total > 0 ? L("Preparazione della grafica… %llu/%llu", UInt64(progress.prepared), UInt64(progress.total))
                                            : L("Preparazione della grafica…")))
                        .font(.system(size: 14, weight: .semibold).monospacedDigit()).foregroundStyle(ShellTheme.ink)
                        .lineLimit(1).minimumScaleFactor(0.7)
                    ProgressView(value: Double(progress.prepared), total: Double(max(progress.total, 1)))
                        .tint(ShellTheme.gold)
                    if files == nil {
                        ShellOutlineButton(title: "Salta", symbol: "forward.end") { session.skipGraphicsPreparation() }
                            .accessibilityIdentifier("nw.game.prepare.skip")
                    }
                }
                .padding(14)
                .frame(width: width)
                .background(RoundedRectangle(cornerRadius: 18, style: .continuous).fill(ShellTheme.paper.opacity(0.92)))
                .overlay(RoundedRectangle(cornerRadius: 18, style: .continuous).strokeBorder(ShellTheme.gold.opacity(0.35), lineWidth: 1))
                .position(x: f.picture.midX, y: f.picture.midY)
                .transition(.opacity)
            }
        }
    }
}

enum ShellPulse {
    static let start = Date(timeIntervalSinceReferenceDate: 0)

    @MainActor static func timer(every interval: TimeInterval, _ work: @escaping @MainActor () -> Void) -> Timer {
        let now = Date().timeIntervalSinceReferenceDate
        let first = Date(timeIntervalSinceReferenceDate: (now / interval).rounded(.down) * interval + interval)
        let timer = Timer(fire: first, interval: interval, repeats: true) { _ in MainActor.assumeIsolated { work() } }
        timer.tolerance = 0.1
        RunLoop.main.add(timer, forMode: .common)
        return timer
    }
}

@MainActor
@Observable
final class ShellPictureState {
    static let hosted = ShellPictureState()
    private var shown = false
    func set(_ value: Bool) { if shown != value { shown = value } }
    static func shown(_ session: any ShellEmulatorSession) -> Bool {
        session.console == .ps2 ? ShellState.shared.pictureShown : hosted.shown
    }
}

@MainActor
final class ShellFirstFrameWatch {
    static let fallback: CFTimeInterval = 6
#if NW_TOOLS_DEV_IMPORT
    static var lastShown: [String: Any] = [:]
#endif
    private var timer: Timer?
    private var ready: () -> Bool = { true }, holding: () -> Bool = { false }, shown: () -> Void = {}
    private var waited: CFTimeInterval = 0, last: CFTimeInterval = 0

    func start(ready: @escaping () -> Bool, holding: @escaping () -> Bool = { false }, shown: @escaping () -> Void) {
        stop()
        self.ready = ready; self.holding = holding; self.shown = shown
        waited = 0; last = CACurrentMediaTime()
        let timer = Timer(timeInterval: 1.0 / 30.0, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.tick() }
        }
        RunLoop.main.add(timer, forMode: .common)
        self.timer = timer
    }

    private func tick() {
        let now = CACurrentMediaTime()
        if !holding() { waited += now - last }
        last = now
        let signalled = ready()
        guard signalled || waited >= Self.fallback else { return }
#if NW_TOOLS_DEV_IMPORT
        Self.lastShown = ["t": Date().timeIntervalSince1970, "signalled": signalled, "waited": waited]
#endif
        let done = shown
        stop()
        done()
    }

    func stop() {
        timer?.invalidate(); timer = nil
        ready = { true }; holding = { false }; shown = {}
    }
    var waiting: Bool { timer != nil }
    isolated deinit { timer?.invalidate() }
}

@MainActor
final class ShellPictureCover: UIView {
    static let cornerRadius: CGFloat = 14
    static var fadeDuration: TimeInterval { UIAccessibility.isReduceMotionEnabled ? 0.15 : 0.3 }
    private let firstFrame = ShellFirstFrameWatch()
    private(set) var revealed = false

    init() {
        super.init(frame: .zero)
        ShellPictureState.hosted.set(false)
        backgroundColor = .black
        isUserInteractionEnabled = false
        accessibilityElementsHidden = true
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    func watch(ready: @escaping () -> Bool, holding: @escaping () -> Bool = { false }) {
        cover()
        firstFrame.start(ready: ready, holding: holding) { [weak self] in self?.reveal() }
    }

    func cover() {
        firstFrame.stop()
        layer.removeAllAnimations()
        alpha = 1
        revealed = false
        ShellPictureState.hosted.set(false)
    }

    func reveal() {
        firstFrame.stop()
        guard !revealed else { return }
        revealed = true
        ShellPictureState.hosted.set(true)
        UIView.animate(withDuration: Self.fadeDuration, delay: 0, options: [.curveEaseOut, .beginFromCurrentState, .allowUserInteraction]) {
            self.alpha = 0
        }
    }
}

@MainActor
@Observable
final class ShellChromeModel {
    var frames = ShellChromeFrames()
    var externalPlaceholder = false
}

struct ShellSessionOverlay: View {
    let session: any ShellEmulatorSession
    let model: ShellChromeModel
    @State private var external = ShellExternalScreen.shared

    var body: some View {
        let f = model.frames
        ZStack(alignment: .topLeading) {
            Color.clear.frame(width: f.size.width, height: f.size.height).allowsHitTesting(false)
            if model.externalPlaceholder {
                ZStack {
                    RoundedRectangle(cornerRadius: 14, style: .continuous).fill(Color.black).allowsHitTesting(false)
                    ShellExternalPlaceholder()
                }
                .frame(width: f.picture.width, height: f.picture.height)
                .offset(x: f.picture.minX, y: f.picture.minY)
            }
            if !session.editingPad, !session.pauseMenuVisible, !model.externalPlaceholder {
                ShellLiveTextLayer(frames: f)
            }
            let touring = ShellTour.shared.showsChrome(session)
            if session.editingPad {
                ShellEditBanner(session: session, frames: f)
            } else if !session.pauseMenuVisible || touring {
                ShellSessionChrome(session: session, frames: f)
                ShellGraphicsPreparationCard(session: session, frames: f)
            }
            if (session.pauseMenuVisible && !touring) || ShellFastForward.shared.peeking {
                ShellPauseLayer(session: session, frames: f)
            }
            ShellTourLayer(session: session, frames: f)
        }
        .frame(width: f.size.width, height: f.size.height, alignment: .topLeading)
        .coordinateSpace(.named(ShellTour.space))
        .animation(.easeOut(duration: 0.16), value: session.pauseMenuVisible)
        .environment(\.colorScheme, .dark)
    }
}

final class ShellPassthroughView: UIView {
    var interactive: (CGPoint) -> Bool = { _ in false }
    override func point(inside point: CGPoint, with event: UIEvent?) -> Bool { interactive(point) }
}

@MainActor
enum ShellGameStatusBar {
    static func hidden(in controller: UIViewController) -> Bool {
        guard !ShellPlatform.isMac else { return true }
        let size = controller.viewIfLoaded?.window?.bounds.size ?? controller.presentingViewController?.viewIfLoaded?.window?.bounds.size
            ?? controller.viewIfLoaded?.bounds.size ?? .zero
        return size.width >= size.height
    }

    static func follow(_ coordinator: any UIViewControllerTransitionCoordinator, _ controller: UIViewController) {
        coordinator.animate(alongsideTransition: { [weak controller] _ in controller?.setNeedsStatusBarAppearanceUpdate() })
    }
}

class ShellGameScreenController: UIViewController {
    override var prefersStatusBarHidden: Bool { ShellGameStatusBar.hidden(in: self) }
    override var preferredStatusBarStyle: UIStatusBarStyle { .lightContent }
    override var preferredStatusBarUpdateAnimation: UIStatusBarAnimation { .fade }
    override var prefersHomeIndicatorAutoHidden: Bool { true }
    override func viewWillTransition(to size: CGSize, with coordinator: any UIViewControllerTransitionCoordinator) {
        super.viewWillTransition(to: size, with: coordinator)
        ShellGameStatusBar.follow(coordinator, self)
    }
}

@MainActor
final class ShellSessionChromeController: UIViewController {
    let model = ShellChromeModel()
    private weak var session: (any ShellEmulatorSession)?
    private var hosting: UIHostingController<ShellSessionOverlay>?

    init(session: any ShellEmulatorSession) {
        self.session = session
        super.init(nibName: nil, bundle: nil)
        hosting = UIHostingController(rootView: ShellSessionOverlay(session: session, model: model))
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    override func loadView() {
        let container = ShellPassthroughView()
        container.backgroundColor = .clear
        container.interactive = { [weak self] point in
            MainActor.assumeIsolated { self?.claims(point) ?? false }
        }
        view = container
    }

    override func viewDidLoad() {
        super.viewDidLoad()
        NotificationCenter.default.addObserver(self, selector: #selector(edgeChromeChanged), name: ShellEdgeChrome.changed, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(edgeChromeChanged), name: ShellLiveText.layoutChanged, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(edgeChromeChanged), name: ShellPadCustom.changed, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(sessionLeaving(_:)), name: ShellSessionExit.leaving, object: nil)
        NotificationCenter.default.addObserver(self, selector: #selector(sessionReturning(_:)), name: ShellSessionExit.returning, object: nil)
        stripShown = ShellStatusStrip.shown
        stripObserver = NotificationCenter.default.addObserver(forName: UserDefaults.didChangeNotification, object: nil, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated {
                guard let self, ShellStatusStrip.shown != self.stripShown else { return }
                self.stripShown = ShellStatusStrip.shown
                NotificationCenter.default.post(name: ShellPadCustom.changed, object: nil)
                self.edgeChromeChanged()
            }
        }
        guard let hosting else { return }
        hosting.safeAreaRegions = []
        hosting.view.backgroundColor = .clear
        hosting.view.isOpaque = false
        addChild(hosting)
        hosting.view.frame = view.bounds
        hosting.view.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        view.addSubview(hosting.view)
        hosting.didMove(toParent: self)
    }

    private var stripShown = true
    private var stripObserver: NSObjectProtocol?
    override func willMove(toParent parent: UIViewController?) {
        super.willMove(toParent: parent)
        if parent == nil, let stripObserver { NotificationCenter.default.removeObserver(stripObserver); self.stripObserver = nil }
    }

    @objc private func sessionLeaving(_ note: Notification) {
        guard let session, (note.object as AnyObject?) === session else { return }
        view.isHidden = true
        retirePads(true)
    }

    @objc private func sessionReturning(_ note: Notification) {
        guard let session, (note.object as AnyObject?) === session else { return }
        view.isHidden = false
        retirePads(false)
        parent?.view.setNeedsLayout()
    }

    private func retirePads(_ retired: Bool) {
        func visit(_ root: UIView) {
            for child in root.subviews {
                if let pad = child as? ShellPadView { pad.retired = retired } else { visit(child) }
            }
        }
        if let screen = parent?.view { visit(screen) }
    }

    @objc private func edgeChromeChanged() {
        parent?.view.setNeedsLayout()
        view.setNeedsLayout()
    }

    private weak var bootIntro: ShellBrandIntroView?
    private var bootRect = CGRect.zero
    private var bootRadius: CGFloat = 0

    func playBootIntro(under pad: UIView, then start: @escaping () -> Void) {
        guard ShellBrandIntro.plays else { start(); return }
        loadViewIfNeeded()
        let intro = ShellBrandIntroView(radius: bootRadius, pressSkips: true, completion: start)
        bootIntro = intro
        ShellFastForward.shared.bootIntro = intro
        pad.superview?.insertSubview(intro, belowSubview: pad)
        placeBootIntro()
    }

    private func placeBootIntro() {
        guard let bootIntro, let host = bootIntro.superview else { return }
        bootIntro.frame = host.convert(bootRect, from: view)
    }

    func layout(_ frames: ShellChromeFrames, bootPicture: CGRect? = nil, bootRadius: CGFloat = ShellPictureCover.cornerRadius) {
        bootRect = bootPicture ?? frames.picture
        self.bootRadius = bootRadius
        placeBootIntro()
        bootIntro?.radius = bootRadius
        if model.frames != frames { model.frames = frames }
    }

    private func claims(_ point: CGPoint) -> Bool {
        if let session, session.pauseMenuVisible || presentedViewController != nil { return true }
        guard let session else { return false }
        let f = model.frames
        if session.editingPad { return ShellEditBanner.rect(f).contains(point) }
        if ShellGraphicsPreparationCard.visible(session) != nil, ShellGraphicsPreparationCard.rect(f).contains(point) { return true }
        if !f.liveBand.isEmpty, f.liveBand.contains(point), ShellLiveText.shared.running, ShellLiveText.shared.placement == .band { return true }
        if f.landscape {
            return [f.chromeLeft, f.chromeRight, f.fastForward].contains { !$0.isEmpty && $0.insetBy(dx: -4, dy: -4).contains(point) }
        }
        return f.chromeLeft.union(f.chromeRight).insetBy(dx: 0, dy: -2).contains(point)
    }
}
