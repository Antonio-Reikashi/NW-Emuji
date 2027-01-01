// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI
import UIKit
import GameController

enum ShellConsole: String, CaseIterable, Identifiable {
    case ps2, psp, vita, n3ds = "3ds", gc, wii, nx, x360, xbox, wiiu
    case wiiNunchuk = "wii.nunchuk", wiiClassic = "wii.classic", wiiRemote = "wii.remote"
    case ps1, gb, gbc, gba, nds, snes, nes, md, sms, gg, pce, sgx, ws, wsc, msx, msx2, a26, sg1000, n64
    case c64, amiga, cpc, zx
    case vn
    var id: String { rawValue }
    var title: String {
        let key: String = switch self {
        case .ps1: "PlayStation"; case .ps2: "PlayStation 2"; case .psp: "PSP"; case .vita: "PS Vita"; case .n3ds: "Nintendo 3DS"; case .gc: "Nintendo GameCube"
        case .nx: ShellSwitchName.console
        case .x360: "Xbox 360"
        case .xbox: "Xbox"
        case .wiiu: "Wii U"
        case .wii: "Nintendo Wii"; case .wiiNunchuk: "Wii Remote + Nunchuk"; case .wiiClassic: "Classic Controller"
        case .wiiRemote: "Wii Remote in orizzontale"
        case .gb: "Game Boy"; case .gbc: "Game Boy Color"; case .gba: "Game Boy Advance"; case .nds: "Nintendo DS"
        case .snes: "Super Nintendo"; case .nes: "NES"; case .md: "Mega Drive"; case .sms: "Master System"; case .gg: "Game Gear"
        case .pce: "PC Engine"; case .sgx: "SuperGrafx"; case .ws: "WonderSwan"; case .wsc: "WonderSwan Color"
        case .msx: "MSX"; case .msx2: "MSX2"; case .a26: "Atari 2600"; case .sg1000: "Sega SG-1000"; case .n64: "Nintendo 64"
        case .c64: "Commodore 64"; case .amiga: "Amiga"; case .cpc: "Amstrad CPC"; case .zx: "ZX Spectrum"
        case .vn: "Visual novel (TyranoScript)"
        }
        return L(key)
    }
    static var included: [ShellConsole] { allCases.filter(\.isIncluded) }
    var isIncluded: Bool {
        if self == .nx { return ShellOptionalConsole.nx.isOn }
        if self == .x360 { return ShellOptionalConsole.x360.isOn }
        if self == .xbox { return ShellOptionalConsole.xbox.isOn }
        if self == .wiiu { return ShellOptionalConsole.wiiu.isOn }
        if self == .vn { return true }
#if !NW_NATIVE_N64
        if self == .n64 { return false }
#endif
        if self == .wii { return ShellConsole.wiiBuilt }
        if isWii { return false }
#if NW_EMUJI_RETRO
        if self == .gc { return ShellConsole.gameCubeBuilt }
        if computer { return GameSystem(rawValue: rawValue).map(NWComputers.available) ?? false }
        return true
#else
        if self == .gc { return ShellConsole.gameCubeBuilt }
        return [.ps2, .psp, .vita, .n3ds].contains(self)
#endif
    }
    static var wiiBuilt: Bool {
#if NW_DOLPHIN && (NW_DOLPHIN_WII || NW_TOOLS_DEV_IMPORT)
        true
#else
        false
#endif
    }
    var isWii: Bool { self == .wii || self == .wiiNunchuk || self == .wiiClassic || self == .wiiRemote }
    var padProfile: ShellConsole { self == .wii ? .wiiNunchuk : self }
    var microsoft: Bool { self == .x360 || self == .xbox }
    var optionsConsole: ShellConsole { isWii ? .wii : self }
    var classic: Bool { [.ps1, .gb, .gbc, .gba, .nds, .snes, .nes, .md, .sms, .gg, .pce, .sgx, .ws, .wsc, .msx, .msx2, .a26, .sg1000, .n64, .c64, .amiga, .cpc, .zx].contains(self) }
    var computer: Bool { self == .c64 || self == .amiga || self == .cpc || self == .zx }
    var judgesEyeWhereClamped: Bool { self == .gc || isWii || self == .psp || self == .vita || self == .n3ds || self == .nx || microsoft || self == .wiiu || (classic && self != .ps1) }
    var fitsLayout: Bool { self == .gc || self == .psp || self == .vita || self == .n3ds || self == .nx || microsoft || self == .wiiu || (classic && self != .ps1) }
    static var gameCubeBuilt: Bool {
#if NW_DOLPHIN
        true
#else
        false
#endif
    }
    static func parse(_ value: String) -> Self? {
        let aliases = [ShellSwitchName.alias:"nx", "xbox360":"x360", "wii_u":"wiiu", "gamecube":"gc", "ngc":"gc", "rvl":"wii", "n3ds":"3ds", "3DS":"3ds", "genesis":"md", "megadrive":"md", "atari2600":"a26", "psvita":"vita", "commodore64":"c64", "amstrad":"cpc", "amstradcpc":"cpc", "spectrum":"zx", "zxspectrum":"zx"]
        return Self(rawValue: aliases[value] ?? value.lowercased()).flatMap { $0.isIncluded ? $0 : nil }
    }
    static let analogKey = 113
    var sticks: Int { self == .nx || microsoft || self == .wiiu ? 2 : self == .ps2 || self == .ps1 || self == .vita || self == .n3ds || self == .gc ? 2 : self == .psp || self == .n64 ? 1 : 0 }
    var nintendo: Bool { [.n3ds, .nds, .snes, .gc, .nx, .wiiu].contains(self) }
    var sony: Bool { [.ps1, .ps2, .psp, .vita].contains(self) }
    var handheld: Bool { self == .psp || self == .vita }
    func edgePad(_ size: CGSize) -> Bool { handheld || (classic && self != .ps1 && self != .nds && size.width > size.height && size.height < 500) || (self == .wiiu && size.width > size.height) || ((self == .gc || isWii || self == .nx || microsoft) && size.width >= size.height * 1.9) }
    var dualPad: Bool { self == .ws || self == .wsc }
    var keyboard: Bool { self == .msx || self == .msx2 || computer }
    var hasPad: Bool { self != .vn }
    var confirmPair: (confirm: ARMSX2PadButton, cancel: ARMSX2PadButton)? {
        switch self {
        case .ps1, .ps2, .psp, .vita, .x360, .xbox: (.cross, .circle)
        case .gc: (.cross, .square)
        case .wii, .wiiNunchuk, .wiiRemote: (.cross, .R2)
        case .wiiClassic, .n3ds, .nds, .snes, .nes, .gb, .gbc, .gba, .n64, .nx, .wiiu: (.circle, .cross)
        default: nil
        }
    }
    var shoulders: Bool { microsoft || sony || nintendo || self == .gba || self == .n64 || computer }
    var select: String? {
        if microsoft { return "Back" }
        if self == .nx || self == .wiiu { return "−" }
        if [.sms,.gg,.sg1000,.ws,.wsc,.gc,.n64].contains(self) { return nil }
        return self == .md ? "MODE" : computer ? "SELECT" : keyboard ? "SPACE" : "SELECT"
    }
    var start: String { microsoft ? "Start" : (self == .nx || self == .wiiu) ? "+" : self == .gc ? "START" : self == .sms ? "PAUSE" : [.pce,.sgx].contains(self) ? "RUN" : self == .a26 ? "RESET" : computer ? "START" : keyboard ? "ENTER" : "START" }
    var aspect: CGFloat {
        switch self {
        case .n3ds: 5/6; case .nds: 2/3; case .psp,.vita,.wii,.wiiNunchuk,.wiiClassic,.wiiRemote,.nx,.x360,.wiiu: 16/9; case .gba: 3/2
        case .gb,.gbc: 10/9; case .ws,.wsc: 14/9; default: 4/3
        }
    }
    var faces: [(ARMSX2PadButton,String)] {
        if microsoft { return [(.triangle,"Y"),(.circle,"B"),(.cross,"A"),(.square,"X")] }
        if sony { return [(.triangle,"△"),(.circle,"○"),(.cross,"✕"),(.square,"□")] }
        if self == .gc { return [(.cross,"A"),(.square,"B"),(.circle,"X"),(.triangle,"Y")] }
        if nintendo { return [(.triangle,"X"),(.circle,"A"),(.cross,"B"),(.square,"Y")] }
        if self == .md { return [(.cross,"A"),(.circle,"B"),(.square,"C"),(.triangle,"X"),(.L3,"Y"),(.R3,"Z")] }
        if self == .a26 { return [(.circle,"FIRE")] }
        if computer { return [(.triangle,"X"),(.circle,"A"),(.cross,"B"),(.square,"Y")] }
        if self == .n64 { return [(.cross,"B"),(.circle,"A"),(.R3,"C↓"),(.square,"C←"),(.triangle,"C↑"),(.L3,"C→")] }
        return [(.cross,[.sms,.gg,.sg1000].contains(self) ? "1" : [.pce,.sgx].contains(self) ? "II" : "B"),
                (.circle,[.sms,.gg,.sg1000].contains(self) ? "2" : [.pce,.sgx].contains(self) ? "I" : "A")]
    }
    func mask(_ raw: Set<Int>) -> UInt16 {
        if microsoft { return UInt16(ShellX360Buttons.mask(raw)) }
        if self == .wiiu { return UInt16(truncatingIfNeeded: ShellWiiUButtons.mask(raw)) }
        let table: [(ARMSX2PadButton,UInt16)]
        if self == .n3ds {
            table = [(.up,1<<4),(.down,1<<5),(.left,1<<6),(.right,1<<7),(.circle,1<<8),(.cross,1),(.triangle,1<<9),(.square,1<<1),(.L1,1<<10),(.R1,1<<11),(.L2,1<<12),(.R2,1<<13),(.select,1<<2),(.start,1<<3)]
        } else if self == .ps1 {
            table = [(.right,1),(.left,2),(.up,4),(.down,8),(.cross,16),(.circle,32),(.select,64),(.start,128),(.L1,256),(.R1,512),(.square,1024),(.triangle,2048),(.R2,4096),(.L2,8192),(.L3,16384),(.R3,32768)]
        } else if self == .n64 {
            table = [(.right,1),(.left,2),(.up,4),(.down,8),(.circle,16),(.cross,32),(.L2,64),(.start,128),(.L1,256),(.R1,512),(.triangle,1024),(.R3,2048),(.square,4096),(.L3,8192)]
        } else if self == .md {
            table = [(.right,1),(.left,2),(.up,4),(.down,8),(.cross,16),(.circle,32),(.square,4096),(.triangle,1024),(.L3,2048),(.R3,8192),(.select,64),(.start,128)]
        } else {
            table = [(.right,1),(.left,2),(.up,4),(.down,8),(.circle,16),(.cross,32),(.select,64),(.start,128),(.L1,256),(.R1,512),(.triangle,1024),(.square,self == .md ? 4096:2048),(.R3,8192)]
        }
        var value = table.reduce(UInt16(0)) { raw.contains($1.0.rawValue) ? $0 | $1.1 : $0 }
        if dualPad {
            for (index,bit) in [UInt16(1<<12),1<<13,1<<14,1<<8].enumerated() where raw.contains(100+index) { value |= bit }
        }
        return value
    }
}

struct ShellConsoleOptions {
    let console: ShellConsole
    private var defaults: UserDefaults { .standard }
    func key(_ suffix: String) -> String {
        let owner = console.optionsConsole
        return owner == .ps2 ? "nw.pad." + suffix : "nw.pad.\(owner.rawValue)." + suffix
    }
    var wiiGyroPointer: Bool { defaults.object(forKey: "nw.wii.gyroPointer") as? Bool ?? false }
    func number(_ name: String, _ fallback: Double) -> CGFloat {
        let value = defaults.object(forKey:key(name)) as? Double ?? fallback
        return CGFloat(value.isFinite ? value : fallback)
    }
    func flag(_ name: String, _ fallback: Bool = false) -> Bool { defaults.object(forKey:key(name)) as? Bool ?? fallback }
    var padVisible: Bool { flag("visible", true) }
    func setPadVisible(_ visible: Bool) {
        defaults.set(visible, forKey: key("visible"))
        NotificationCenter.default.post(name: ShellPadCustom.changed, object: nil)
    }
    var scale: CGFloat { min(1.25,max(0.8,number("scale",1))) }
    static let opacityRange: ClosedRange<Double> = 0.02...1
    static func defaultOpacity(landscape: Bool) -> Double { landscape ? 0.3 : 0.9 }
    func opacityKey(landscape: Bool) -> String { key(landscape ? "opacity.landscape" : "opacity.portrait") }
    func userOpacity(landscape: Bool) -> CGFloat? {
        let raw = defaults.object(forKey: opacityKey(landscape: landscape)) as? Double ?? defaults.object(forKey: key("opacity")) as? Double
        return raw.flatMap { $0.isFinite ? CGFloat(min(Self.opacityRange.upperBound, max(Self.opacityRange.lowerBound, $0))) : nil }
    }
    func opacity(landscape: Bool) -> CGFloat { userOpacity(landscape: landscape) ?? CGFloat(Self.defaultOpacity(landscape: landscape)) }
    func setOpacity(_ value: Double, landscape: Bool) {
        guard value.isFinite else { return }
        defaults.set(min(Self.opacityRange.upperBound, max(Self.opacityRange.lowerBound, value)), forKey: opacityKey(landscape: landscape))
        NotificationCenter.default.post(name: ShellPadCustom.changed, object: nil)
    }
    var ownSkin: ShellPadSkin? { console.optionsConsole == .ps2 ? nil : ShellPadSkin(rawValue: defaults.string(forKey: key("skin")) ?? "") }
    var skin: ShellPadSkin { ownSkin ?? ShellPadSettings.skin }
    var layout: ShellPadLayout { ShellPadLayout(rawValue:defaults.string(forKey:key("layout")) ?? "") ?? .classic }
}

@MainActor enum ShellPhysicalPads {
    static var controllerConnected: Bool { GCController.controllers().contains(where: isReal) }
    static var inUse: Bool { controllerConnected || keyboardHidesPad }
    static var keyboardHidesPad: Bool { ShellPlatform.isMac && GCKeyboard.coalesced != nil && !macPadShown }
    private static let macPadKey = "nw.pad.mac"
    static var macPadShown: Bool { UserDefaults.standard.bool(forKey: macPadKey) }
    static func setMacPadShown(_ shown: Bool) {
        UserDefaults.standard.set(shown, forKey: macPadKey)
        NotificationCenter.default.post(name: changed, object: nil)
    }
    static let changed = Notification.Name("NWPhysicalPadsChanged")
    static let notifications: [Notification.Name] = [.GCControllerDidConnect, .GCControllerDidDisconnect, .GCKeyboardDidConnect,
                                                     .GCKeyboardDidDisconnect, changed]
    static var heldButtons: Set<ObjectIdentifier> {
        var held: Set<ObjectIdentifier> = []
        for controller in GCController.controllers() where isReal(controller) {
            guard let pad = controller.extendedGamepad else { continue }
            let buttons = [pad.buttonA, pad.buttonB, pad.buttonX, pad.buttonY, pad.leftShoulder, pad.rightShoulder, pad.leftTrigger, pad.rightTrigger,
                           pad.dpad.up, pad.dpad.down, pad.dpad.left, pad.dpad.right, pad.buttonMenu,
                           pad.buttonOptions, pad.buttonHome, pad.leftThumbstickButton, pad.rightThumbstickButton].compactMap { $0 }
            for button in buttons where button.isPressed { held.insert(ObjectIdentifier(button)) }
        }
        return held
    }
    static func isReal(_ controller: GCController) -> Bool {
        guard controller.extendedGamepad != nil, !controller.isSnapshot else { return false }
#if NW_TOOLS_DEV_IMPORT
        if ProcessInfo.processInfo.arguments.contains("--nw-show-pad") { return false }
#endif
        let name = (controller.productCategory + " " + (controller.vendorName ?? "")).lowercased()
        return !["keyboard","simulator","virtual"].contains(where: name.contains)
    }
}

enum ShellPadControl: Hashable {
    case button(ARMSX2PadButton), combo([ARMSX2PadButton]), dpad, secondDpad, stick(left:Bool)
    case extra(Int)
    case visibility
}
struct ShellPadPlacement {
    let control: ShellPadControl
    let group: String
    var frame: CGRect
    let label: String
    static func holder(of row: ShellPadPlacement, in rows: [ShellPadPlacement], swapping pair: (confirm: ARMSX2PadButton, cancel: ARMSX2PadButton)?) -> ShellPadPlacement {
        guard let pair else { return row }
        let other: ARMSX2PadButton
        if row.control == .button(pair.confirm) { other = pair.cancel } else if row.control == .button(pair.cancel) { other = pair.confirm } else { return row }
        return rows.first { $0.control == .button(other) } ?? row
    }
}

enum ShellConsoleGeometry {
    static func picture(size: CGSize, safe: UIEdgeInsets, console: ShellConsole) -> CGRect {
        let portrait = size.height >= size.width
        let area: CGRect
        if portrait {
            let top = safe.top + 66
            area = CGRect(x:safe.left+8,y:top,width:max(1,size.width-safe.left-safe.right-16),height:max(1,(size.height-top-safe.bottom)*(console == .n3ds || console == .nds ? 0.46:0.57)))
        } else {
            let rail = min(size.width*0.28,max(174,max(safe.left,safe.right)+148))
            area = CGRect(x:rail,y:safe.top+8,width:max(1,size.width-2*rail),height:max(1,size.height-safe.top-safe.bottom-16))
        }
        if !portrait && console == .n3ds {
            return ShellSessionLayout.frames(size: size, safe: safe, aspect: 3, physical: false, tallPicture: true).picture
        }
        let ratio = !portrait && (console == .n3ds || console == .nds) ? (console == .n3ds ? 3.0:8.0/3):console.aspect
        let w = min(area.width,area.height*ratio), h = w/ratio
        return CGRect(x:area.midX-w/2,y:area.minY+(portrait ? 0:(area.height-h)/2),width:w,height:h)
    }
    static func placements(size: CGSize, safe inset: UIEdgeInsets, console: ShellConsole,
                           picture: CGRect, options: ShellConsoleOptions, session: ShellChromeFrames? = nil) -> [ShellPadPlacement] {
        if console.isWii { return wiiPlacements(size: size, safe: inset, profile: console.padProfile, picture: picture, options: options) }
        if console.fitsLayout { return fittedPlacements(size: size, safe: inset, console: console, picture: picture, options: options, session: console.classic || console == .wiiu ? session : nil) }
        return placements(size: size, safe: inset, console: console, picture: picture, options: options, fit: 1)
    }

    private static func fittedPlacements(size: CGSize, safe inset: UIEdgeInsets, console: ShellConsole, picture: CGRect,
                                         options: ShellConsoleOptions, session: ShellChromeFrames?) -> [ShellPadPlacement] {
        let landscape = size.width > size.height
        var chrome: [CGRect] = []
        if console.handheld || console == .n3ds || console == .nx || console.microsoft || console == .wiiu || session != nil {
            let home: CGFloat = console == .xbox ? 4 / 3 : 16 / 9
            let aspect: CGFloat = console == .n3ds ? (landscape ? 3 : 5 / 6) : (console == .nx || console.microsoft || console == .wiiu) ? home : 480 / 272
            let frames = session ?? ShellSessionLayout.frames(size: size, safe: inset, aspect: aspect,
                                                   physical: (console.handheld || ((console == .nx || console.microsoft || console == .wiiu) && console.edgePad(size))) && landscape,
                                                   tallPicture: console == .n3ds)
            chrome = [frames.chromeLeft, frames.chromeRight] + (landscape ? [frames.fastForward] : [])
            if landscape { chrome.append(CGRect(x: frames.chromeLeft.midX - 22, y: frames.chromeColumn.minY, width: 44, height: frames.chromeColumn.height)) }
            chrome += [frames.fps, frames.battery].filter { !$0.isEmpty }
        }
        let pair = console == .nds && landscape ? session ?? ShellSessionLayout.frames(size: size, safe: inset, aspect: ShellSessionLayout.ndsPair, physical: false, tallPicture: true,
                                                                                       ndsLarge: ShellSessionLayout.ndsAutomatic) : nil
        let lower = console == .n3ds && landscape ? n3dsLowerOverlay(size: size, safe: inset) : pair.flatMap(ndsLowerOverlay)
        let column = landscape && console.handheld && chrome.count > 2 && !chrome[2].isEmpty ? chrome[0].union(chrome[2]) : nil
        func rows(_ fit: CGFloat) -> [ShellPadPlacement] { placements(size: size, safe: inset, console: console, picture: picture, options: options, fit: fit, column: column, pair: pair) }
        func fits(_ fit: CGFloat, gap: CGFloat) -> Bool {
            let placed = rows(fit)
            return fitsOnScreen(placed, size: size, safe: inset, picture: picture, handheld: console.edgePad(size), minimumGap: gap,
                                chrome: chrome, sonyFaces: console.sony, judgeEyeWhereClamped: console.judgesEyeWhereClamped)
                && (lower.map { lowerCentreFree(placed, lower: $0, size: size, safe: inset, picture: picture) } ?? true)
        }
        if console != .gc, console != .nx, !console.microsoft, console != .wiiu, fits(1, gap: 0.01) { return rows(1) }
        var largest: CGFloat = 1
        while largest > 0.2, !fits(largest, gap: 1) { largest -= 0.02 }
        var fit = largest
        while fit >= largest * 0.85 - 0.001 {
            if fits(fit, gap: 4) { return rows(fit) }
            fit -= 0.02
        }
        return rows(largest)
    }

    static func n3dsLowerOverlay(size: CGSize, safe: UIEdgeInsets) -> CGRect? {
        let f = ShellSessionLayout.frames(size: size, safe: safe, aspect: 3, physical: false, tallPicture: true)
        guard f.n3dsKeyStrip == nil, f.n3dsLarge > 20 else { return nil }
        return ShellSessionLayout.n3dsScreens(f.picture, twentieths: f.n3dsLarge, swapped: ShellSessionLayout.n3dsLowerLeft).lower
    }

    static func ndsLowerOverlay(_ f: ShellChromeFrames) -> CGRect? {
        guard f.landscape, f.clearCentre != nil else { return nil }
        return ShellSessionLayout.ndsScreens(f.picture, lowerFirst: ShellSessionLayout.ndsSwapped, large: true).lower
    }

    static func lowerCentreFree(_ rows: [ShellPadPlacement], lower: CGRect, size: CGSize, safe: UIEdgeInsets, picture: CGRect) -> Bool {
        let c = CGPoint(x: lower.midX, y: lower.midY)
        var placed = rows
        for group in Set(rows.map(\.group)) {
            let frame = placed.filter { $0.group == group }.reduce(CGRect.null) { $0.union($1.frame) }
            let delta = clamp(frame, size: size, safe: safe, picture: picture, handheld: false)
            for i in placed.indices where placed[i].group == group { placed[i].frame = placed[i].frame.offsetBy(dx: delta.x, dy: delta.y) }
        }
        return !placed.contains { row in
            let side = min(row.frame.width, row.frame.height)
            let round = row.control == .dpad || row.control == .stick(left: true) || row.control == .stick(left: false)
            let r = round ? side / 2 : row.group == "face" ? min(19, side * 0.36) : min(12, side * 0.42)
            let inner = row.frame.insetBy(dx: r, dy: r)
            let dx = max(inner.minX - c.x, 0, c.x - inner.maxX), dy = max(inner.minY - c.y, 0, c.y - inner.maxY)
            return (dx * dx + dy * dy).squareRoot() <= r + 1
        }
    }

    static func diamondSpread(_ side: CGFloat, sony: Bool) -> CGFloat {
        let radius = sony ? min(19, side * 0.36) : min(12, side * 0.42)
        return side - 2 * radius + (2 * radius + 0.3) / 2.squareRoot()
    }

    static func fitsOnScreen(_ rows: [ShellPadPlacement], size: CGSize, safe inset: UIEdgeInsets, picture: CGRect, handheld: Bool,
                             minimumGap: CGFloat = 1, chrome: [CGRect] = [], sonyFaces: Bool = false,
                             judgeEyeWhereClamped: Bool = true) -> Bool {
        var keys = rows.map { (group: $0.group, round: $0.control == .dpad || $0.control == .secondDpad || $0.control == .stick(left: true) || $0.control == .stick(left: false), frame: $0.frame) }
        func union(_ group: String) -> CGRect { keys.filter { $0.group == group }.reduce(CGRect.null) { $0.union($1.frame) } }
        let eye = visibilityKey(size: size, inset: inset, controls: keys.map(\.frame), select: union("select"), start: union("start"),
                                reserved: [picture] + chrome.prefix(size.width > size.height ? 3 : 2), padArea: judgeEyeWhereClamped)
        keys.append((group: "visibility", round: true, frame: eye.frame))
        for group in Set(keys.map(\.group)) {
            let delta = clamp(union(group), size: size, safe: inset, picture: picture, handheld: handheld)
            for i in keys.indices where keys[i].group == group { keys[i].frame = keys[i].frame.offsetBy(dx: delta.x, dy: delta.y) }
        }
        let screen = CGRect(origin: .zero, size: size), bottom = size.height - max(8, inset.bottom)
        for key in keys where !screen.contains(key.frame) || key.frame.maxY > bottom + 0.5 || key.frame.intersects(picture)
            || chrome.contains(where: key.frame.intersects) { return false }
        func radius(_ key: (group: String, round: Bool, frame: CGRect)) -> CGFloat {
            let side = min(key.frame.width, key.frame.height)
            return key.round ? side / 2 : key.group == "face" ? min(19, side * 0.36) : min(12, side * 0.42)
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

    static func placements(size: CGSize, safe inset: UIEdgeInsets, console: ShellConsole,
                           picture: CGRect, options: ShellConsoleOptions, fit: CGFloat, edgeTop: CGFloat? = nil,
                           column: CGRect? = nil, pair: ShellChromeFrames? = nil) -> [ShellPadPlacement] {
        let landscape = size.width > size.height
        if console.microsoft { return offsetPlacements(console, size: size, safe: inset, picture: picture, options: options, fit: fit) }
        if console == .wiiu { return wiiuPlacements(size: size, safe: inset, picture: picture, options: options, fit: fit) }
        if console == .nx { return nxPlacements(size: size, safe: inset, picture: picture, options: options, fit: fit) }
        if console == .nds, landscape, let pair {
            if let strip = pair.n3dsKeyStrip { return n3dsUnderPlacements(size: size, safe: inset, strip: strip, options: options, fit: fit, console: .nds) }
            if let lower = ndsLowerOverlay(pair) {
                return overlayPlacements(size: size, safe: inset, options: options, fit: fit, console: .nds, lower: lower, lowerLeft: ShellSessionLayout.ndsSwapped ? nil : true)
            }
        }
        if console == .n3ds, landscape { return n3dsLandscapePlacements(size: size, safe: inset, options: options, fit: fit) }
        if landscape, edgeTop == nil, let column = ShellEdgeChrome.railColumn(size: size, safe: inset) {
            let highest = ShellStatusStrip.top(inset, 10, size: size)
            let high = placements(size: size, safe: inset, console: console, picture: picture, options: options, fit: fit, edgeTop: highest)
            if !ShellEdgeChrome.reaches(high.map(\.frame), size: size, column: column) { return high }
            return placements(size: size, safe: inset, console: console, picture: picture, options: options, fit: fit,
                              edgeTop: max(highest, column.bottom + 6))
        }
        var rows: [ShellPadPlacement] = []
        let content = landscape ? (x: CGFloat(0), width: size.width) : ShellPadGeometry.portraitContent(size: size, safe: inset)
        let ox = content.x, w = content.width
        let u = min(w, size.height) / 402 * options.scale * options.layout.scale * fit
        func rect(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat) -> CGRect { CGRect(x: x - w / 2, y: y - h / 2, width: w, height: h) }
        func key(_ button: ARMSX2PadButton, _ group: String, _ text: String, _ frame: CGRect) {
            rows.append(ShellPadPlacement(control: .button(button), group: group, frame: frame, label: text))
        }
        let shoulder = landscape ? CGSize(width: 76 * u, height: 28 * u) : CGSize(width: 88 * u, height: 28 * u)
        let pill = CGSize(width: 60 * u, height: 24 * u)
        var dpad = landscape ? 132 * u : 144 * u
        var face = landscape ? 50 * u : 56 * u
        var gap = face * (landscape ? 0.9 : 0.88)
        let diamond = console != .gc && console.faces.count == 4
        if diamond { gap = max(gap, diamondSpread(face, sony: console.sony)) }
        let maxStick = landscape ? 100 * u : 108 * u, minStick = landscape ? 64 * u : 70 * u

        let sideEdge = ShellPadGeometry.edges(inset, landscape: landscape)
        let leftEdge = sideEdge.left, rightEdge = size.width - sideEdge.right
        let margin = 14 * u
        let leftX: CGFloat, rightX: CGFloat
        if landscape {
            leftX = max((leftEdge + picture.minX) / 2, leftEdge + dpad / 2 + 2)
            rightX = min((rightEdge + picture.maxX) / 2, rightEdge - (gap + face / 2) - 2)
        } else {
            leftX = ox + margin + 4 * u + dpad / 2
            rightX = ox + w - margin - 4 * u - gap - face / 2
        }

        let top = landscape ? edgeTop ?? inset.top + (console.handheld ? 44 : 106) : picture.maxY + 8
        let bottom = size.height - max(8, inset.bottom)
        var shoulderBottom = top
        if console.shoulders {
            let y = top + shoulder.height / 2
            let lx = landscape ? leftX : ox + margin + shoulder.width / 2, rx = landscape ? rightX : ox + w - margin - shoulder.width / 2
            if console == .gc {
                key(.L1, "l1", "L", rect(lx, y, shoulder.width, shoulder.height)); key(.R1, "r1", "R", rect(rx, y, shoulder.width, shoulder.height))
                let zw = shoulder.width * 0.62
                let zx = landscape ? rx : rx - shoulder.width / 2 - 6 * u - zw / 2
                let zy = landscape ? y + shoulder.height + 6 * u : y
                key(.R2, "z", "Z", rect(zx, zy, zw, shoulder.height))
            } else if console == .n64 {
                let half = (shoulder.width - 6 * u) / 2
                key(.L1, "l1", "L", rect(lx - half / 2, y, half, shoulder.height))
                key(.L2, "z", "Z", rect(lx + half / 2 + 6 * u, y, half, shoulder.height))
                key(.R1, "r1", "R", rect(rx, y, shoulder.width, shoulder.height))
            } else if console == .n3ds || console == .ps1 {
                let w = (shoulder.width - 6 * u) / 2, shift = (w + 6 * u) / 2
                let playStation = console == .ps1
                key(.L1, "l1", playStation ? "L1" : "L", rect(lx - shift, y, w, shoulder.height))
                key(.L2, "l2", playStation ? "L2" : "ZL", rect(lx + shift, y, w, shoulder.height))
                key(.R2, "r2", playStation ? "R2" : "ZR", rect(rx - shift, y, w, shoulder.height))
                key(.R1, "r1", playStation ? "R1" : "R", rect(rx + shift, y, w, shoulder.height))
            } else if console.computer, landscape {
                let half = (shoulder.width - 6 * u) / 2
                key(.L1, "l1", "L", rect(lx, y, shoulder.width, shoulder.height))
                key(.L2, "keyboard", "⌨\u{FE0E}", rect(rx - half / 2 - 3 * u, y, half, shoulder.height))
                key(.R1, "r1", "R", rect(rx + half / 2 + 3 * u, y, half, shoulder.height))
            } else {
                key(.L1, "l1", "L", rect(lx, y, shoulder.width, shoulder.height)); key(.R1, "r1", "R", rect(rx, y, shoulder.width, shoulder.height))
                if console.computer { key(.L2, "keyboard", "⌨\u{FE0E}", rect((lx + rx) / 2, y, shoulder.width, shoulder.height)) }
            }
            shoulderBottom = top + shoulder.height + (console == .gc && landscape ? shoulder.height + 6 * u : 0)
        }
        if console.keyboard, !console.computer { key(.L2, "keyboard", "Tastiera MSX", rect(rightX, top + 16 * u, min(120 * u, w / 2 - margin), 30 * u)); shoulderBottom = top + 32 * u }

        let pillY = bottom - pill.height / 2 - 2 * u
        if let select = console.select {
            key(.select, "select", select, rect(landscape ? leftX : ox + w / 2 - pill.width / 2 - 8 * u, pillY, pill.width, pill.height))
            key(.start, "start", console.start, rect(landscape ? rightX : ox + w / 2 + pill.width / 2 + 8 * u, pillY, pill.width, pill.height))
        } else if console != .sg1000 {
            key(.start, "start", console.start, rect(landscape ? rightX : ox + w / 2, pillY, pill.width, pill.height))
        }

        var clusterTop = shoulderBottom + 10 * u
        if landscape, edgeTop == nil, let column {
            let span = max(dpad, 2 * gap + face) / 2, axis = ShellPadGeometry.mirrorAxis(size: size, safe: inset)
            let reach = options.flag("mirrored") ? (axis - rightX - span, axis - rightX + span) : (leftX - span, leftX + span)
            if reach.0 < column.maxX + 4, reach.1 > column.minX - 4 { clusterTop = max(clusterTop, column.maxY + 6) }
        }
        let floor = pillY - pill.height / 2 - 6 * u
        let space = max(80 * u, floor - clusterTop)
        let needsLower = console.sticks > 0 || console.dualPad
        var cluster = max(dpad, 2 * gap + face)
        var stick = needsLower ? min(maxStick, max(minStick, space - cluster - 12 * u)) : 0
        if needsLower, cluster + stick + 12 * u > space {
            let k = max(0.6, (space - stick - 12 * u) / cluster)
            dpad *= k; face *= k; gap *= k; cluster *= k
            if diamond { gap = max(gap, diamondSpread(face, sony: console.sony)) }
        }
        let lowerY = floor - stick / 2
        let ps2Deck = !landscape && console.handheld
        let clusterY = ps2Deck ? (clusterTop + lowerY - stick / 2) / 2 : needsLower ? clusterTop + cluster / 2 : clusterTop + space / 2

        if console == .gc {
            let pad = min(dpad * 0.78, max(60 * u, space - stick - 12 * u))
            rows.append(ShellPadPlacement(control: .stick(left: true), group: "lstick", frame: rect(leftX, clusterTop + stick / 2, stick, stick), label: ""))
            rows.append(ShellPadPlacement(control: .dpad, group: "dpad", frame: rect(leftX, floor - pad / 2, pad, pad), label: ""))
        } else if console == .n3ds, options.flag("highThumbs", true) {
            let pad = min(dpad, max(64 * u, space - stick - 12 * u))
            rows.append(ShellPadPlacement(control: .stick(left: true), group: "lstick", frame: rect(leftX, clusterTop + stick / 2, stick, stick), label: ""))
            rows.append(ShellPadPlacement(control: .dpad, group: "dpad", frame: rect(leftX, floor - pad / 2, pad, pad), label: ""))
        } else {
            rows.append(ShellPadPlacement(control: .dpad, group: "dpad", frame: rect(leftX, clusterY, dpad, dpad), label: console.dualPad ? "X" : ""))
            if console.dualPad {
                let side = min(dpad * 0.85, stick * 1.1)
                rows.append(ShellPadPlacement(control: .secondDpad, group: "ypad", frame: rect(leftX, floor - side / 2, side, side), label: "Y"))
            } else if console.sticks > 0 {
                let x = landscape || (console.sticks == 1 && !ps2Deck) ? leftX : ox + w * 0.25
                rows.append(ShellPadPlacement(control: .stick(left: true), group: "lstick", frame: rect(x, lowerY, stick, stick), label: ""))
            }
        }

        var faces = console.faces
        if console == .md, !options.flag("sixButtons", true) { faces = Array(faces.prefix(3)) }
        let gcA = face * 1.16, gcS = face * 0.8, gcGap = 6 * u
        let gcReach = gcA / 2 + gcGap + gcS / 2
        let gcHalfWidth = gcReach + gcS / 2
        let gcX = min(rightX, rightEdge - gcHalfWidth - 2)
        let gcY = max(clusterY, clusterTop + gcHalfWidth)
        let gcBottom = gcY + max(gcA / 2, face * 0.42 + gcS / 2)
        for (index, entry) in faces.enumerated() where console == .gc {
            let offsets: [(CGFloat, CGFloat)] = [(0, 0), (-gcReach, face * 0.42), (gcReach, -face * 0.2), (-face * 0.24, -gcReach)]
            let side = index == 0 ? gcA : gcS
            key(entry.0, "face", entry.1, rect(gcX + offsets[index].0, gcY + offsets[index].1, side, side))
        }
        for (index, entry) in faces.enumerated() where console != .gc {
            let centre: CGPoint
            switch faces.count {
            case 4:
                let offsets = [CGPoint(x: 0, y: -1), CGPoint(x: 1, y: 0), CGPoint(x: 0, y: 1), CGPoint(x: -1, y: 0)]
                centre = CGPoint(x: rightX + offsets[index].x * gap, y: clusterY + offsets[index].y * gap)
            case 3, 6:
                let step = face + 4 * u
                let x = min(rightX, rightEdge - step - face / 2)
                centre = CGPoint(x: x + CGFloat(index % 3 - 1) * step, y: clusterY + (index < 3 ? 0.58 : -0.58) * face)
            case 2:
                centre = CGPoint(x: rightX + (index == 0 ? -0.56 : 0.56) * face, y: clusterY + (index == 0 ? 0.34 : -0.34) * face)
            default:
                centre = CGPoint(x: rightX, y: clusterY)
            }
            let side = faces.count <= 2 ? face * 1.06 : face
            key(entry.0, "face", entry.1, rect(centre.x, centre.y, side, side))
        }
        if console.sticks > 1 {
            let x = console == .gc ? gcX : landscape ? rightX : ox + w * 0.75
            let diameter = console == .n3ds ? max(34 * u, stick * 0.55) : console == .gc ? max(50 * u, stick * 0.78) : stick
            let y = console == .gc ? gcBottom + 10 * u + diameter / 2
                : console == .n3ds && options.flag("highThumbs", true) ? clusterY + cluster / 2 + 8 * u + diameter / 2 : lowerY
            rows.append(ShellPadPlacement(control: .stick(left: false), group: "rstick", frame: rect(x, min(y, floor - diameter / 2), diameter, diameter),
                                          label: console == .gc || console == .n3ds ? "C" : ""))
        }

        if options.flag("mirrored") {
            for group in Set(rows.map(\.group)) {
                let frame = rows.filter { $0.group == group }.reduce(CGRect.null) { $0.union($1.frame) }
                let dx = ShellPadGeometry.mirrorAxis(size: size, safe: inset) - frame.maxX - frame.minX
                for i in rows.indices where rows[i].group == group { rows[i].frame = rows[i].frame.offsetBy(dx: dx, dy: 0) }
            }
        }
        return rows
    }

    private static func n3dsLandscapePlacements(size: CGSize, safe inset: UIEdgeInsets, options: ShellConsoleOptions, fit: CGFloat) -> [ShellPadPlacement] {
        let screens = ShellSessionLayout.frames(size: size, safe: inset, aspect: 3, physical: false, tallPicture: true)
        if let strip = screens.n3dsKeyStrip {
            return n3dsUnderPlacements(size: size, safe: inset, strip: strip, options: options, fit: fit)
        }
        let lowerLeft = ShellSessionLayout.n3dsLowerLeft
        return overlayPlacements(size: size, safe: inset, options: options, fit: fit, console: .n3ds,
                                 lower: ShellSessionLayout.n3dsScreens(screens.picture, twentieths: screens.n3dsLarge, swapped: lowerLeft).lower,
                                 lowerLeft: screens.n3dsLarge > 20 ? lowerLeft : nil)
    }

    private static func overlayPlacements(size: CGSize, safe inset: UIEdgeInsets, options: ShellConsoleOptions, fit: CGFloat, console: ShellConsole,
                                          lower lowerScreen: CGRect, lowerLeft: Bool?) -> [ShellPadPlacement] {
        let mirrored = options.flag("mirrored"), sticks = console.sticks > 0
        let lowSide = lowerLeft.map { $0 != mirrored }
        let lowerCentre = CGPoint(x: mirrored ? size.width - lowerScreen.midX : lowerScreen.midX, y: lowerScreen.midY)
        func aboveLowerCentre(_ x: CGFloat, radius: CGFloat, _ y: CGFloat) -> CGFloat {
            let reach = radius + 2, dx = abs(x - lowerCentre.x)
            return dx >= reach ? y : min(y, lowerCentre.y - (reach * reach - dx * dx).squareRoot())
        }
        var rows: [ShellPadPlacement] = []
        let u = min(size.width, size.height) / 402 * options.scale * options.layout.scale * fit
        func rect(_ x: CGFloat, _ y: CGFloat, _ w: CGFloat, _ h: CGFloat) -> CGRect { CGRect(x: x - w / 2, y: y - h / 2, width: w, height: h) }
        func key(_ button: ARMSX2PadButton, _ group: String, _ text: String, _ frame: CGRect) {
            rows.append(ShellPadPlacement(control: .button(button), group: group, frame: frame, label: text))
        }
        let sideInset = ShellPadGeometry.sides(inset, landscape: true)
        let leftEdge = sideInset.left + 2, rightEdge = size.width - sideInset.right - 2
        let top = ShellEdgeChrome.padTop(size: size, safe: inset, keysFrom: leftEdge + 2 * u, standard: inset.top + 102)
        let bottom = size.height - max(8, inset.bottom)
        let sh = 28 * u, sw = 56 * u

        let wide = sticks ? sw : 80 * u
        key(.L1, "l1", "L", rect(leftEdge + 2 * u + wide / 2, top + sh / 2, wide, sh))
        if sticks { key(.L2, "l2", "ZL", rect(leftEdge + 2 * u + sw * 1.5 + 8 * u, top + sh / 2, sw, sh)) }
        let dpad = 132 * u, stick = 100 * u
        if lowSide == true {
            let x = leftEdge + 2 * u + dpad / 2
            rows.append(ShellPadPlacement(control: .dpad, group: "dpad", frame: rect(x, aboveLowerCentre(x, radius: dpad / 2, top + sh + 8 * u + dpad / 2), dpad, dpad), label: ""))
            if sticks {
                rows.append(ShellPadPlacement(control: .stick(left: true), group: "lstick",
                                              frame: rect(leftEdge + 2 * u + stick / 2, bottom - 2 * u - stick / 2, stick, stick), label: ""))
            }
        } else {
            if sticks {
                rows.append(ShellPadPlacement(control: .stick(left: true), group: "lstick",
                                              frame: rect(leftEdge + 2 * u + stick / 2, top + sh + 8 * u + stick / 2, stick, stick), label: ""))
            }
            rows.append(ShellPadPlacement(control: .dpad, group: "dpad", frame: rect(leftEdge + 2 * u + dpad / 2, bottom - 2 * u - dpad / 2, dpad, dpad), label: ""))
        }

        key(.R1, "r1", "R", rect(rightEdge - 2 * u - wide / 2, top + sh / 2, wide, sh))
        if sticks { key(.R2, "r2", "ZR", rect(rightEdge - 2 * u - sw * 1.5 - 8 * u, top + sh / 2, sw, sh)) }
        let face = 50 * u, gap = max(face * 0.9, diamondSpread(face, sony: false)), cluster = 2 * gap + face
        let pill = CGSize(width: 56 * u, height: 24 * u)
        let pillY = bottom - 2 * u - pill.height / 2
        let low = lowSide == false
        let faceX = rightEdge - 2 * u - cluster / 2
        let faceY = low ? aboveLowerCentre(faceX, radius: gap + face * 0.71, top + sh + 8 * u + cluster / 2) : pillY - pill.height / 2 - 8 * u - cluster / 2
        let offsets = [CGPoint(x: 0, y: -1), CGPoint(x: 1, y: 0), CGPoint(x: 0, y: 1), CGPoint(x: -1, y: 0)]
        for (index, entry) in console.faces.enumerated() {
            key(entry.0, "face", entry.1, rect(faceX + offsets[index].x * gap, faceY + offsets[index].y * gap, face, face))
        }
        if sticks {
            let nub = max(34 * u, stick * 0.55)
            let nubCentre = low ? CGPoint(x: rightEdge - 2 * u - nub / 2, y: pillY - pill.height / 2 - 8 * u - nub / 2)
                                : CGPoint(x: faceX - gap, y: top + sh + 8 * u + nub / 2)
            rows.append(ShellPadPlacement(control: .stick(left: false), group: "rstick", frame: rect(nubCentre.x, nubCentre.y, nub, nub), label: "C"))
        }
        key(.start, "start", console.start, rect(rightEdge - 2 * u - pill.width / 2, pillY, pill.width, pill.height))
        key(.select, "select", console.select ?? "SELECT", rect(rightEdge - 2 * u - pill.width * 1.5 - 8 * u, pillY, pill.width, pill.height))

        if options.flag("mirrored") {
            let pills: Set<String> = ["select", "start"]
            for groups in Set(rows.map(\.group)).subtracting(pills).map({ Set([$0]) }) + [pills] {
                let frame = rows.filter { groups.contains($0.group) }.reduce(CGRect.null) { $0.union($1.frame) }
                let dx = size.width - frame.maxX - frame.minX
                for i in rows.indices where groups.contains(rows[i].group) { rows[i].frame = rows[i].frame.offsetBy(dx: dx, dy: 0) }
            }
        }
        return rows
    }

    private static func n3dsUnderPlacements(size: CGSize, safe inset: UIEdgeInsets, strip: CGRect, options: ShellConsoleOptions,
                                            fit: CGFloat, console: ShellConsole = .n3ds) -> [ShellPadPlacement] {
        var rows: [ShellPadPlacement] = []
        let u = ShellSessionLayout.n3dsUnder(strip: strip, safe: inset, unit: ShellSessionLayout.n3dsPadUnit(size: size, console: console)).u * fit
        func key(_ button: ARMSX2PadButton, _ group: String, _ text: String, _ frame: CGRect) {
            rows.append(ShellPadPlacement(control: .button(button), group: group, frame: frame, label: text))
        }
        let leftEdge = ShellSessionLayout.n3dsUnderLeftLimit(safe: inset), rightEdge = strip.maxX, floor = strip.maxY - 2 * u
        let sh = 28 * u, sw = 56 * u, dpad = 132 * u, stick = 100 * u

        let pad = CGRect(x: leftEdge, y: floor - dpad, width: dpad, height: dpad)
        rows.append(ShellPadPlacement(control: .dpad, group: "dpad", frame: pad, label: ""))
        let circle = CGRect(x: pad.maxX + 8 * u, y: floor - stick, width: stick, height: stick)
        if console == .n3ds {
            rows.append(ShellPadPlacement(control: .stick(left: true), group: "lstick", frame: circle, label: ""))
            let l = CGRect(x: circle.minX, y: circle.minY - 8 * u - sh, width: sw, height: sh)
            key(.L1, "l1", "L", l)
            key(.L2, "l2", "ZL", l.offsetBy(dx: sw + 8 * u, dy: 0))
        } else {
            key(.L1, "l1", "L", CGRect(x: pad.maxX + 10 * u, y: pad.minY, width: 76 * u, height: 34 * u))
        }

        let face = 50 * u, gap = max(face * 0.9, diamondSpread(face, sony: false)), cluster = 2 * gap + face
        let faceX = rightEdge - cluster / 2, faceY = floor - cluster / 2
        let offsets = [CGPoint(x: 0, y: -1), CGPoint(x: 1, y: 0), CGPoint(x: 0, y: 1), CGPoint(x: -1, y: 0)]
        for (index, entry) in console.faces.enumerated() {
            let c = CGPoint(x: faceX + offsets[index].x * gap, y: faceY + offsets[index].y * gap)
            key(entry.0, "face", entry.1, CGRect(x: c.x - face / 2, y: c.y - face / 2, width: face, height: face))
        }
        let columnRight = faceX - cluster / 2 - 8 * u, pill = CGSize(width: 56 * u, height: 24 * u)
        let start = CGRect(x: columnRight - pill.width, y: floor - pill.height, width: pill.width, height: pill.height)
        key(.start, "start", console.start, start)
        key(.select, "select", console.select ?? "SELECT", start.offsetBy(dx: -pill.width - 8 * u, dy: 0))
        if console == .n3ds {
            let nub = max(34 * u, stick * 0.55)
            let cStick = CGRect(x: columnRight - 60 * u - nub / 2, y: start.minY - 8 * u - nub, width: nub, height: nub)
            rows.append(ShellPadPlacement(control: .stick(left: false), group: "rstick", frame: cStick, label: "C"))
            let r = CGRect(x: columnRight - sw, y: cStick.minY - 8 * u - sh, width: sw, height: sh)
            key(.R1, "r1", "R", r)
            key(.R2, "r2", "ZR", r.offsetBy(dx: -sw - 8 * u, dy: 0))
        } else {
            key(.R1, "r1", "R", CGRect(x: columnRight - 78 * u, y: faceY - cluster / 2, width: 76 * u, height: 34 * u))
        }

        if options.flag("mirrored") {
            let pills: Set<String> = ["select", "start"]
            for groups in Set(rows.map(\.group)).subtracting(pills).map({ Set([$0]) }) + [pills] {
                let frame = rows.filter { groups.contains($0.group) }.reduce(CGRect.null) { $0.union($1.frame) }
                let dx = size.width - frame.maxX - frame.minX
                for i in rows.indices where groups.contains(rows[i].group) { rows[i].frame = rows[i].frame.offsetBy(dx: dx, dy: 0) }
            }
        }
        return rows
    }

    static func clamp(_ frame: CGRect, size: CGSize, safe inset: UIEdgeInsets, picture: CGRect, handheld: Bool) -> CGPoint {
        let landscape = size.width > size.height
        let standard = landscape ? inset.top + (handheld ? 40 : 102) : picture.maxY + 8
        func floor(_ x: CGFloat) -> CGFloat {
            landscape ? ShellEdgeChrome.padFloor(CGRect(x: x, y: frame.minY, width: frame.width, height: frame.height), size: size, safe: inset, standard: standard) : standard
        }
        var x = max(inset.left + 2, min(frame.minX, size.width - inset.right - frame.width - 2))
        var y = max(floor(x), min(frame.minY, size.height - max(8, inset.bottom) - frame.height))
        if landscape, CGRect(x: x, y: y, width: frame.width, height: frame.height).intersects(picture) {
            x = frame.midX < size.width / 2 ? picture.minX - frame.width - 4 : picture.maxX + 4
            y = max(floor(x), min(frame.minY, size.height - max(8, inset.bottom) - frame.height))
        }
        return CGPoint(x: x - frame.minX, y: y - frame.minY)
    }

    static func visibilityKey(size: CGSize, inset: UIEdgeInsets, controls: [CGRect], select: CGRect, start: CGRect,
                              reserved: [CGRect], padArea: Bool) -> (frame: CGRect, free: Bool) {
        let side: CGFloat = 30
        let bottom = size.height - max(8, inset.bottom) - side / 2
        let portrait = size.height >= size.width
        let sideEdge = ShellPadGeometry.edges(inset, landscape: !portrait)
        let leftX = (portrait ? inset.left + 14 : sideEdge.left) + side / 2 + 2
        let rightX = size.width - (portrait ? inset.right + 14 : sideEdge.right) - side / 2 - 2
        var candidates = [CGPoint(x: leftX, y: bottom), CGPoint(x: rightX, y: bottom)]
        if !select.isNull { candidates.append(CGPoint(x: select.minX - 8 - side / 2, y: select.midY)) }
        if !start.isNull { candidates.append(CGPoint(x: start.maxX + 8 + side / 2, y: start.midY)) }
        candidates.append(CGPoint(x: leftX, y: bottom - side - 8))
        candidates.append(CGPoint(x: rightX, y: bottom - side - 8))
        let blocked = controls + reserved
        func placed(_ c: CGPoint) -> CGRect {
            var r = CGRect(x: c.x - side / 2, y: c.y - side / 2, width: side, height: side)
            r.origin.y = min(r.minY, size.height - max(8, inset.bottom) - side)
            if padArea { r.origin.x = max(inset.left + 2, min(r.minX, size.width - inset.right - side - 2)) }
            return r
        }
        func free(_ c: CGPoint) -> Bool {
            let r = placed(c)
            return r.minX >= 0 && r.maxX <= size.width && !blocked.contains { $0.insetBy(dx: -4, dy: -4).intersects(r) }
        }
        let chosen = candidates.first(where: free)
        let fallback = padArea ? candidates[0] : candidates.first { c in !blocked.contains { $0.intersects(placed(c)) } } ?? candidates[0]
        return (placed(chosen ?? fallback), chosen != nil)
    }

    private struct WiiBlock {
        var size: CGSize
        var keys: [(control: ShellPadControl, group: String, label: String, frame: CGRect)]
        var flexible = false
        static func key(_ control: ShellPadControl, _ group: String, _ label: String, _ width: CGFloat, _ height: CGFloat) -> WiiBlock {
            WiiBlock(size: CGSize(width: width, height: height), keys: [(control, group, label, CGRect(x: 0, y: 0, width: width, height: height))])
        }
        static func stick(left: Bool, _ side: CGFloat) -> WiiBlock {
            var block = key(.stick(left: left), left ? "lstick" : "rstick", "", side, side)
            block.flexible = true
            return block
        }
        func scaled(_ f: CGFloat) -> WiiBlock {
            WiiBlock(size: CGSize(width: size.width * f, height: size.height * f),
                     keys: keys.map { ($0.control, $0.group, $0.label, CGRect(x: $0.frame.minX * f, y: $0.frame.minY * f, width: $0.frame.width * f, height: $0.frame.height * f)) },
                     flexible: flexible)
        }
        func resized(_ side: CGFloat) -> WiiBlock {
            var block = self
            block.size = CGSize(width: side, height: side)
            block.keys = keys.map { ($0.control, $0.group, $0.label, CGRect(x: 0, y: 0, width: side, height: side)) }
            return block
        }
    }

    static func wiiPlacements(size: CGSize, safe inset: UIEdgeInsets, profile: ShellConsole, picture: CGRect,
                              options: ShellConsoleOptions) -> [ShellPadPlacement] {
        let landscape = size.width > size.height
        let content = landscape ? (x: CGFloat(0), width: size.width) : ShellPadGeometry.portraitContent(size: size, safe: inset)
        let mid = content.x + content.width / 2
        let u = min(content.width, size.height) / 402 * options.scale * options.layout.scale
        let gap = 8 * u, gapX = 6 * u
        let shoulder = CGSize(width: (landscape ? 76 : 88) * u, height: 28 * u)
        let pill = CGSize(width: (landscape ? 52 : 58) * u, height: (landscape ? 24 : 26) * u)
        let face = (landscape ? 46 : 52) * u, bigA = (landscape ? 58 : 66) * u
        let dpad = (landscape ? 108 : 132) * u
        let stickRange = landscape ? (64 * u)...(100 * u) : (70 * u)...(108 * u)
        let gyro = options.wiiGyroPointer
        typealias Key = WiiBlock

        let system = [Key.key(.button(.select), "system", "−", pill.width * 0.8, pill.height),
                      Key.key(.button(.L3), "system", "HOME", pill.width * 1.1, pill.height),
                      Key.key(.button(.start), "system", "+", pill.width * 0.8, pill.height)]
        var motion = [Key.key(.button(.triangle), "motion", "Scuoti", pill.width * 1.2, pill.height)]
        if gyro { motion.append(Key.key(.button(.R3), "motion", "Ricentra", pill.width * 1.3, pill.height)) }
        func diamond(_ side: CGFloat) -> Key {
            let spread = side * 1.12, extent = 2 * spread + side
            let at: [(ARMSX2PadButton, String, CGFloat, CGFloat)] = [(.triangle, "x", 0, -1), (.circle, "a", 1, 0), (.cross, "b", 0, 1), (.square, "y", -1, 0)]
            return Key(size: CGSize(width: extent, height: extent), keys: at.map { button, label, dx, dy in
                (.button(button), "face", label, CGRect(x: extent / 2 + dx * spread - side / 2, y: extent / 2 + dy * spread - side / 2, width: side, height: side))
            })
        }
        func oneTwo(_ side: CGFloat) -> Key {
            let width = 2 * side + 0.3 * side, height = side * 1.62
            return Key(size: CGSize(width: width, height: height), keys: [
                (.button(.square), "onetwo", "1", CGRect(x: 0, y: height - side, width: side, height: side)),
                (.button(.circle), "onetwo", "2", CGRect(x: width - side, y: 0, width: side, height: side))])
        }

        var left: [[Key]] = [], right: [[Key]] = [], bottomRow: [Key] = []
        switch profile {
        case .wiiClassic:
            let half = shoulder.width * 0.62
            left = [[Key.key(.button(.L1), "lshoulder", "L", half, shoulder.height), Key.key(.button(.L2), "lshoulder", "ZL", half, shoulder.height)],
                    [Key.key(.dpad, "dpad", "", dpad * 0.86, dpad * 0.86)],
                    [Key.stick(left: true, stickRange.upperBound)]]
            right = [[Key.key(.button(.R2), "rshoulder", "ZR", half, shoulder.height), Key.key(.button(.R1), "rshoulder", "R", half, shoulder.height)],
                     [diamond(face * 0.82)],
                     [Key.stick(left: false, stickRange.upperBound)]]
            if landscape {
                left.append([Key.key(.button(.select), "minus", "−", pill.width * 0.8, pill.height)])
                right.append([system[1], system[2]])
            } else {
                bottomRow = system
            }
        case .wiiRemote:
            left = [[Key.key(.dpad, "dpad", "", dpad, dpad)], motion]
            right = [[Key.key(.button(.R2), "ab", "B", shoulder.width * 0.62, shoulder.height),
                      Key.key(.button(.cross), "ab", "A", shoulder.width * 0.62, shoulder.height)],
                     [oneTwo(face * 1.06)], system]
        default:
            left = [[Key.key(.button(.L1), "nunchuk", "C", shoulder.width * 0.62, shoulder.height)],
                    [Key.key(.button(.L2), "nunchuk", "Z", shoulder.width, shoulder.height * 1.15)],
                    [Key.stick(left: true, stickRange.upperBound)], motion]
            let pad = Key.key(.dpad, "dpad", "", dpad * (landscape ? 0.78 : 0.86), dpad * (landscape ? 0.78 : 0.86))
            let a = Key.key(.button(.cross), "a", "A", bigA, bigA)
            right = [[Key.key(.button(.R2), "b", "B", shoulder.width, shoulder.height)]]
            right += landscape ? [[pad, a]] : [[pad], [a]]
            right += [system, [Key.key(.button(.square), "onetwo", "1", face, face), Key.key(.button(.circle), "onetwo", "2", face, face)]]
        }

        let sideInset = ShellPadGeometry.sides(inset, landscape: landscape), sideEdge = ShellPadGeometry.edges(inset, landscape: landscape)
        let leftEdge = max(sideEdge.left, sideInset.left + 2)
        let rightEdge = min(size.width - sideEdge.right, size.width - sideInset.right - 2)
        let top = landscape ? ShellEdgeChrome.padTop(size: size, safe: inset, keysFrom: leftEdge, standard: inset.top + 106) : picture.maxY + 8
        let bottom = size.height - max(8, inset.bottom)
        let eye: CGFloat = 30 + 8
        var leftArea: CGRect, rightArea: CGRect
        if landscape {
            leftArea = CGRect(x: leftEdge, y: top, width: picture.minX - 6 - leftEdge, height: bottom - eye - top)
            rightArea = CGRect(x: picture.maxX + 6, y: top, width: rightEdge - picture.maxX - 6, height: bottom - top)
        } else {
            leftArea = CGRect(x: leftEdge, y: top, width: mid - 6 - leftEdge, height: bottom - eye - top)
            rightArea = CGRect(x: mid + 6, y: top, width: rightEdge - mid - 6, height: bottom - top)
        }

        func rowSize(_ row: [Key], _ f: CGFloat = 1) -> CGSize {
            CGSize(width: row.reduce(0) { $0 + $1.size.width } + gapX * f * CGFloat(max(0, row.count - 1)), height: row.map(\.size.height).max() ?? 0)
        }
        func columnSize(_ rows: [[Key]]) -> CGSize {
            let sizes = rows.map { rowSize($0) }
            let width = sizes.map(\.width).max() ?? 0
            let height: CGFloat = sizes.reduce(0) { $0 + $1.height } + gap * CGFloat(max(0, rows.count - 1))
            return CGSize(width: width, height: height)
        }
        var bottomHeight: CGFloat = 0
        if !bottomRow.isEmpty {
            let row = rowSize(bottomRow)
            let f = min(1, (rightEdge - leftEdge) / row.width)
            bottomHeight = row.height * f + gap
            leftArea.size.height = min(leftArea.height, bottom - bottomHeight - top)
            rightArea.size.height = bottom - bottomHeight - top
        }
        func fitSticks(_ rows: [[Key]], _ area: CGRect) -> [[Key]] {
            guard rows.contains(where: { $0.contains(where: \.flexible) }) else { return rows }
            let fixed = rows.filter { !$0.contains(where: \.flexible) }.reduce(0) { $0 + rowSize($1).height } + gap * CGFloat(rows.count - 1)
            let side = min(area.width, min(stickRange.upperBound, max(stickRange.lowerBound, area.height - fixed)))
            return rows.map { row in row.map { $0.flexible ? $0.resized(side) : $0 } }
        }
        left = fitSticks(left, leftArea); right = fitSticks(right, rightArea)
        var factor: CGFloat = 1
        for (rows, area) in [(left, leftArea), (right, rightArea)] where !rows.isEmpty {
            let need = columnSize(rows)
            factor = min(factor, area.width / max(1, need.width), area.height / max(1, need.height))
        }
        if !bottomRow.isEmpty { factor = min(factor, (rightEdge - leftEdge) / max(1, rowSize(bottomRow).width)) }
        factor = max(0.1, factor)

        var placements: [ShellPadPlacement] = []
        func place(_ row: [Key], centreX: CGFloat, minY: CGFloat, height: CGFloat) {
            let width = rowSize(row, factor).width
            var x = centreX - width / 2
            for block in row {
                let y = minY + (height - block.size.height) / 2
                for key in block.keys {
                    placements.append(ShellPadPlacement(control: key.control, group: key.group, frame: key.frame.offsetBy(dx: x, dy: y), label: key.label))
                }
                x += block.size.width + gapX * factor
            }
        }
        func layout(_ rows: [[Key]], in area: CGRect) {
            let scaled = rows.map { $0.map { $0.scaled(factor) } }
            let heights = scaled.map { rowSize($0, factor).height }
            let content = heights.reduce(0, +)
            let count = CGFloat(max(1, scaled.count - 1))
            let spacing = scaled.count > 1 ? min(max(gap * factor, (area.height - content) / count), gap * factor + 24 * u) : 0
            var y = area.minY + max(0, (area.height - content - spacing * CGFloat(scaled.count - 1)) / 2)
            for (row, height) in zip(scaled, heights) {
                place(row, centreX: area.midX, minY: y, height: height)
                y += height + spacing
            }
        }
        layout(left, in: leftArea)
        layout(right, in: rightArea)
        if !bottomRow.isEmpty {
            let row = bottomRow.map { $0.scaled(factor) }
            let height = rowSize(row, factor).height
            place(row, centreX: mid, minY: bottom - height, height: height)
        }

        if options.flag("mirrored") {
            for group in Set(placements.map(\.group)) {
                let frame = placements.filter { $0.group == group }.reduce(CGRect.null) { $0.union($1.frame) }
                let dx = ShellPadGeometry.mirrorAxis(size: size, safe: inset) - frame.maxX - frame.minX
                for i in placements.indices where placements[i].group == group { placements[i].frame = placements[i].frame.offsetBy(dx: dx, dy: 0) }
            }
        }
        return placements
    }
}

struct ShellConsolePadSurface: UIViewRepresentable {
    let console: ShellConsole
    var editing = false
    var token = 0
    var viewport: CGRect? = nil
    var safe: UIEdgeInsets? = nil
    var reserved: [CGRect] = []
    var picture: CGRect? = nil
    var session: ShellChromeFrames? = nil
    func makeUIView(context: Context) -> ShellPadView { let pad = ShellPadView(); pad.console = console; pad.input = { _,_,_ in }; pad.keyboardInput = false; return pad }
    func updateUIView(_ pad: ShellPadView, context: Context) {
#if NW_EMUJI_RETRO
        if console.computer, let system = GameSystem(rawValue:console.rawValue) { pad.keyLabels = ShellComputerPad.labels(system,.computer(system)) }
#endif
        pad.console = console; pad.editing = editing; pad.pictureOverride = viewport; pad.session = session; pad.safe = safe; pad.reserved = reserved; pad.gamePicture = picture; pad.refreshAppearance()
    }
    static func dismantleUIView(_ pad: ShellPadView, coordinator: ()) { pad.releaseAll() }
}

struct ShellConsoleControllerSettings: View {
    let console: ShellConsole
#if NW_EMUJI_RETRO
    var game: LibraryGame? = nil
#endif
    @Environment(\.dismiss) private var dismiss
    @State private var revision = 0
    @State private var arrange = false
    @State private var landscape = true
    @State private var wiiProfile = ShellConsole.wiiNunchuk
    private var padConsole: ShellConsole { console.isWii ? wiiProfile : console }
    private var options: ShellConsoleOptions { ShellConsoleOptions(console:console) }
    private func skinsChanged() { revision += 1; NotificationCenter.default.post(name: ShellPadCustom.changed, object: nil) }
    private var commonSkin: Binding<Bool> {
        Binding(get: { options.ownSkin == nil }, set: { common in
            if common { UserDefaults.standard.removeObject(forKey: options.key("skin")) }
            else { UserDefaults.standard.set(options.skin.rawValue, forKey: options.key("skin")) }
            skinsChanged()
        })
    }
    private var skinChoice: Binding<String> {
        Binding(get: { options.skin.rawValue }, set: { value in
            let key = options.ownSkin == nil ? ShellConsoleOptions(console: .ps2).key("skin") : options.key("skin")
            UserDefaults.standard.set(value, forKey: key)
            skinsChanged()
        })
    }
    private func binding<T>(_ key: String, _ fallback: T) -> Binding<T> {
        Binding(get:{UserDefaults.standard.object(forKey:options.key(key)) as? T ?? fallback},set:{UserDefaults.standard.set($0,forKey:options.key(key));revision += 1;NotificationCenter.default.post(name:ShellPadCustom.changed,object:nil)})
    }
    var body: some View {
        ShellForm {
            Section("Anteprima") {
                GeometryReader { geo in
                    let canvas = landscape ? CGSize(width:844,height:390):CGSize(width:390,height:844)
                    let safe = landscape ? UIEdgeInsets(top:0,left:47,bottom:21,right:47):UIEdgeInsets(top:59,left:0,bottom:34,right:0)
                    let viewport = console.isWii ? ShellSessionLayout.frames(size:canvas,safe:safe,aspect:padConsole.aspect,physical:false).padExclusion : nil
                    ShellConsolePadSurface(console:padConsole,token:revision,viewport:viewport,safe:safe)
                        .frame(width:canvas.width,height:canvas.height)
                        .scaleEffect(geo.size.width/canvas.width,anchor:.topLeading)
                }.aspectRatio(landscape ? 844.0/390:390.0/844,contentMode:.fit)
                    .frame(maxHeight:landscape ? 210:700).background(ShellTheme.stage).clipped().allowsHitTesting(false)
                Toggle("Orizzontale",isOn:$landscape)
                if console.isWii {
                    ShellPicker("Accessorio",selection:$wiiProfile) {
                        ForEach([ShellConsole.wiiNunchuk,.wiiClassic,.wiiRemote]) { Text(LocalizedStringKey($0.title)).tag($0) }
                    }
                }
            }
            Section {
                Toggle("Stesso stile su tutte le console", isOn: commonSkin)
                ShellSkinGrid(console: padConsole, selection: skinChoice)
            } header: { Text("Stile") } footer: {
                ShellFootnote("Con l'interruttore acceso lo stile che scegli qui cambia anche sulle altre console; spento, vale solo per questa.")
            }
            Section("Il tuo controller") {
                ShellPicker("Disposizione",selection:binding("layout","classic")) { ForEach(ShellPadLayout.allCases) { Text(LocalizedStringKey($0.title)).tag($0.rawValue) } }
                ShellSliderRow("Dimensione", value: "\(Int((binding("scale", 1.0).wrappedValue * 100).rounded()))%", position: binding("scale", 1.0), in: 0.8...1.25, step: 0.05)
                ShellPadOpacitySliders(console:console) { revision += 1 }
                Toggle("Inverti pad e pulsanti",isOn:binding("mirrored",false))
                if console.confirmPair != nil { ShellConfirmSwapRow(console:console) { revision += 1 } }
                Toggle("Mostra etichette",isOn:binding("labels",true))
                Toggle("Mostra i comandi a schermo",isOn:binding("visible",true))
                if console == .n3ds || console == .nx || console.microsoft || console == .wiiu { Toggle("Pollici alti",isOn:binding("highThumbs",true)) }
                if console == .nx || console.microsoft || console == .wiiu { Text(NXL("Tocca due volte una levetta e tieni il dito per premerla: resta premuta mentre la muovi.")).font(.footnote).foregroundStyle(ShellTheme.muted) }
                if console == .md { Toggle("Sei pulsanti",isOn:binding("sixButtons",true)) }
            }
            ShellTurboSection()
            ShellVibrationSection(console: console)
            Section("Disposizione libera") {
                Button("Disponi i comandi") { arrange = true }
                Button("Ripristina tutte le disposizioni",role:.destructive) {
                    for pad in console.isWii ? [ShellConsole.wiiNunchuk,.wiiClassic,.wiiRemote] : [console] { ShellPadCustom.reset(console:pad) }
                    revision += 1
                }
                Text("Trascina i gruppi. Ogni console conserva una disposizione per orientamento e preset.").shellFootnote()
            }
#if NW_EMUJI_RETRO
            if let system = GameSystem(rawValue:console.rawValue) {
                if system.isComputer { ShellComputerControlSections(system:system,game:game) }
                ShellRetroMappingSection(system: system)
            }
#endif
        }
        .id(console)
#if NW_EMUJI_RETRO
        .onReceive(NotificationCenter.default.publisher(for:NWComputerOptions.changed)) { _ in revision += 1 }
#endif
        .navigationTitle(console.title)
        .navigationBarTitleDisplayMode(.inline)
        .shellCloseButton()
        .fullScreenCover(isPresented:$arrange) { ShellConsoleArrange(console:padConsole) }
    }
}
extension ShellConsoleOptions {
    var confirmSwapped: Bool { confirmSwapped(in: nil) }
    func confirmSwapped(in game: String?) -> Bool {
        guard console.confirmPair != nil else { return false }
        if let chosen = defaults.object(forKey: key("swapConfirm")) as? Bool { return chosen }
        return switch console {
        case .x360: ShellX360Prefs(game: game, store: defaults).swapFaces
        case .xbox: ShellXboxPrefs(game: game, store: defaults).swapFaces
        case .wiiu: ShellWiiUPrefs(game: game, store: defaults).swapFaces
        default: false
        }
    }
    func setConfirmSwapped(_ on: Bool) {
        defaults.set(on, forKey: key("swapConfirm"))
        NotificationCenter.default.post(name: ShellPadCustom.changed, object: nil)
    }
    func keepConfirmSwap() {
        if defaults.object(forKey: key("swapConfirm")) == nil { defaults.set(confirmSwapped, forKey: key("swapConfirm")) }
    }
}

struct ShellConfirmSwapRow: View {
    let console: ShellConsole
    var changed: () -> Void = {}
    @State private var on: Bool

    init(console: ShellConsole, changed: @escaping () -> Void = {}) {
        self.console = console
        self.changed = changed
        _on = State(initialValue: ShellConsoleOptions(console: console).confirmSwapped)
    }
    var body: some View {
        ShellToggleRow(console.sony ? "Scambia ✕ e ○" : "Scambia A e B",
                       caption: "I due pulsanti si scambiano di posto sullo schermo: utile nei giochi giapponesi, che spesso invertono conferma e annulla. Controller e tastiera restano come sono.", isOn: $on)
            .onChange(of: on) { _, new in ShellConsoleOptions(console: console).setConfirmSwapped(new); changed() }
            .accessibilityIdentifier("nw.pad.swap-confirm")
    }
}
struct ShellPadOpacitySliders: View {
    let console: ShellConsole
    var changed: () -> Void = {}
    @State private var portrait = 0.9
    @State private var landscape = 0.3
    private var options: ShellConsoleOptions { ShellConsoleOptions(console: console) }

    var body: some View {
        Group {
            row("Opacità in verticale", value: $portrait, landscape: false)
            row("Opacità in orizzontale", value: $landscape, landscape: true)
        }
        .onAppear {
            portrait = Double(options.opacity(landscape: false))
            landscape = Double(options.opacity(landscape: true))
        }
    }

    private func row(_ title: LocalizedStringKey, value: Binding<Double>, landscape isLandscape: Bool) -> some View {
        ShellSliderRow(title, value: "\(Int((value.wrappedValue * 100).rounded()))%", position: value, in: ShellConsoleOptions.opacityRange, step: 0.01)
            .onChange(of: value.wrappedValue) { _, new in options.setOpacity(new, landscape: isLandscape); changed() }
    }
}

private struct ShellConsoleArrange: View {
    let console: ShellConsole
    @Environment(\.dismiss) private var dismiss
    @State private var revision = 0
    var body: some View {
        ZStack(alignment:.top) {
            ShellTheme.stage.ignoresSafeArea()
            ShellConsolePadSurface(console:console,editing:true,token:revision).ignoresSafeArea()
            HStack {
                Button("Ripristina") { ShellPadCustom.reset(console:console);revision += 1 }
                Spacer(); Text(console.title).font(ShellTheme.display(15)); Spacer()
                Button("Fine") { dismiss() }
            }.padding().background(ShellTheme.toolbar)
            GeometryReader { geo in
                let safe = UIEdgeInsets(top:geo.safeAreaInsets.top,left:geo.safeAreaInsets.leading,bottom:geo.safeAreaInsets.bottom,right:geo.safeAreaInsets.trailing)
                let size = CGSize(width:geo.size.width+safe.left+safe.right,height:geo.size.height+safe.top+safe.bottom)
                let rect = ShellPadEditor.shared.bannerRect(picture:ShellConsoleGeometry.picture(size:size,safe:safe,console:console),size:size,safe:safe)
                ShellPadSizeRow().padding(12).frame(width:280)
                    .background(RoundedRectangle(cornerRadius:22,style:.continuous).fill(ShellTheme.paper.opacity(0.95)))
                    .overlay(RoundedRectangle(cornerRadius:22,style:.continuous).strokeBorder(ShellTheme.gold.opacity(0.4),lineWidth:1))
                    .onGeometryChange(for:CGSize.self) { $0.size } action: { ShellPadEditor.shared.bannerSize = $0 }
                    .position(x:rect.midX-safe.left,y:rect.midY-safe.top)
                    .animation(.easeOut(duration:0.18),value:rect)
            }
        }.tint(ShellTheme.gold).foregroundStyle(ShellTheme.ink)
    }
}
#if NW_TOOLS_DEV_IMPORT
struct ShellConsolePreview: View {
    let console: ShellConsole
    @State private var settings = false
    var body: some View {
        GeometryReader { geo in
            let safe = UIEdgeInsets(top:geo.safeAreaInsets.top,left:geo.safeAreaInsets.leading,bottom:geo.safeAreaInsets.bottom,right:geo.safeAreaInsets.trailing)
            let picture = ShellConsoleGeometry.picture(size:geo.size,safe:safe,console:console)
            ZStack(alignment:.topLeading) {
                ShellTheme.stage
                RoundedRectangle(cornerRadius:12).fill(ShellTheme.panel).frame(width:picture.width,height:picture.height).position(x:picture.midX,y:picture.midY)
                Text(console.title).font(ShellTheme.display(20)).foregroundStyle(ShellTheme.muted).position(x:picture.midX,y:picture.midY)
                ShellConsolePadSurface(console:console,viewport:picture)
                Button { settings = true } label: { Image(systemName:"slider.horizontal.3").padding(12).background(ShellTheme.toolbar,in:Circle()) }
                    .position(x:safe.left+30,y:safe.top+28).accessibilityLabel("Controller")
            }.foregroundStyle(ShellTheme.ink)
        }.ignoresSafeArea().sheet(isPresented:$settings) { NavigationStack { ShellConsoleControllerSettings(console:console) } }
    }
}
#endif
