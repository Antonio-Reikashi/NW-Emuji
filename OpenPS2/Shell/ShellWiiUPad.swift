// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import UIKit

extension ShellConsoleGeometry {
    static func wiiuPlacements(size: CGSize, safe inset: UIEdgeInsets, picture: CGRect, options: ShellConsoleOptions,
                               fit: CGFloat) -> [ShellPadPlacement] {
        offsetPlacements(.wiiu, size: size, safe: inset, picture: picture, options: options, fit: fit)
            .filter { $0.group != "capture" }
    }
}

enum ShellWiiUButtons {
    static let home = ShellOffsetKey.home

    private static let bits: [(ARMSX2PadButton, UInt32)] = [
        (.circle, 0x8000), (.cross, 0x4000), (.triangle, 0x2000), (.square, 0x1000),
        (.left, 0x0800), (.right, 0x0400), (.up, 0x0200), (.down, 0x0100),
        (.L2, 0x0080), (.R2, 0x0040), (.L1, 0x0020), (.R1, 0x0010),
        (.start, 0x0008), (.select, 0x0004),
        (.L3, 0x40000), (.R3, 0x20000)
    ]

    static func mask(_ raw: Set<Int>) -> UInt32 {
        var result: UInt32 = 0
        for (button, bit) in bits where raw.contains(button.rawValue) { result |= bit }
        return result
    }
}

enum ShellWiiUScreens {
    enum Layout: Int, CaseIterable {
        case both = 0
        case gamepadLarge = 1
        case tvOnly = 2
        case gamepadOnly = 3

        var showsTV: Bool { self != .gamepadOnly }
        var showsGamePad: Bool { self != .tvOnly }

        static func sideBySide(size: CGSize, safe: UIEdgeInsets) -> Bool {
            let inner = min(size.width, size.height) >= 600 && max(safe.left, safe.right) >= 80
            return size.width > size.height && !inner
        }

        static let inset: CGFloat = 0.42
        static let overlayShare: CGFloat = 0.5

        func aspect(landscape: Bool, overlay: Bool = false) -> CGFloat {
            switch self {
            case .tvOnly, .gamepadOnly: return 16 / 9
            case .both, .gamepadLarge:
                if overlay { return 16 / 9 / (1 + Self.overlayShare) }
                if landscape { return 16 / 9 * (1 + Self.inset) }
                return 16 / 9 / (self == .both ? 2 : 1.6)
            }
        }
        func tall(landscape: Bool, size: CGSize) -> Bool {
            !landscape && size.height >= 700 && (self == .both || self == .gamepadLarge)
        }

        func split(_ area: CGRect, landscape: Bool, overlay: Bool = false) -> (tv: CGRect?, gamepad: CGRect?) {
            switch self {
            case .tvOnly: return (area, nil)
            case .gamepadOnly: return (nil, area)
            case .both, .gamepadLarge:
                if overlay {
                    let large = area.height / (1 + Self.overlayShare), small = area.height - large
                    func screen(_ height: CGFloat, _ y: CGFloat) -> CGRect {
                        CGRect(x: area.midX - height * 8 / 9, y: y, width: height * 16 / 9, height: height)
                    }
                    let tv = screen(self == .both ? large : small, area.minY)
                    return (tv, screen(self == .both ? small : large, tv.maxY))
                }
                let large: CGRect, small: CGRect
                if landscape {
                    let w = area.width / (1 + Self.inset)
                    large = CGRect(x: area.minX, y: area.minY, width: w, height: area.height)
                    let sw = area.width - w, sh = sw * 9 / 16
                    small = CGRect(x: large.maxX, y: area.maxY - sh, width: sw, height: sh)
                } else {
                    let h = min(area.width * 9 / 16, area.height / (self == .both ? 2 : 1.6))
                    let top = min(h, area.height - h)
                    let w = top * 16 / 9
                    let tv = CGRect(x: area.midX - w / 2, y: area.minY, width: w, height: top)
                    let pad = CGRect(x: area.minX, y: area.maxY - h, width: area.width, height: h)
                    return (tv, pad)
                }
                return self == .both ? (large, small) : (small, large)
            }
        }

        func mainScreen(_ picture: CGRect, landscape: Bool, overlay: Bool) -> CGRect {
            let screens = split(picture, landscape: landscape, overlay: overlay)
            return (self == .gamepadLarge ? screens.gamepad : screens.tv) ?? screens.gamepad ?? picture
        }

        func keyClearance(_ picture: CGRect, overlay: Bool) -> CGRect {
            func centre(_ r: CGRect) -> CGRect { r.insetBy(dx: min(r.width * 0.28, 190), dy: 0) }
            let screens = split(picture, landscape: false, overlay: overlay)
            guard overlay, let tv = screens.tv, let gamepad = screens.gamepad else { return centre(picture) }
            return gamepad.union(centre(tv))
        }
    }
}
