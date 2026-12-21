// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CoreMotion
import GameController
import UIKit

enum ShellWiiProfile: String, CaseIterable, Identifiable {
    case nunchuk, classic, remote
    var id: String { rawValue }
    var padConsole: ShellConsole { switch self { case .nunchuk: .wiiNunchuk; case .classic: .wiiClassic; case .remote: .wiiRemote } }
    var attachment: ShellWiiExtension { switch self { case .nunchuk: .nunchuk; case .classic: .classic; case .remote: .none } }
    var title: String { switch self { case .nunchuk: "Wii Remote + Nunchuk"; case .classic: "Classic Controller"; case .remote: "Wii Remote in orizzontale" } }
    var symbol: String { switch self { case .nunchuk: "av.remote"; case .classic: "gamecontroller"; case .remote: "rectangle.landscape.rotate" } }
    init?(command: String) {
        switch command.lowercased() {
        case "nunchuk": self = .nunchuk
        case "classic": self = .classic
        case "none", "remote", "sideways": self = .remote
        default: return nil
        }
    }
}

enum ShellWiiHost {
    static let languageKey = "nw.wii.language", widescreenKey = "nw.wii.widescreen", sensorBarKey = "nw.wii.sensorBar"
    static let irSensitivityKey = "nw.wii.irSensitivity", speakerKey = "nw.wii.speaker", gyroKey = "nw.wii.gyroPointer"
    static let tiltKey = "nw.wii.tilt", realShakeKey = "nw.wii.realShake", padMappingKey = "nw.wii.padMapping"
    private static func value<T>(_ key: String, _ fallback: T) -> T { UserDefaults.standard.object(forKey: key) as? T ?? fallback }
    static var language: Int { value(languageKey, -1) }
    static var widescreen: Bool { value(widescreenKey, true) }
    static var sensorBar: Int { value(sensorBarKey, 0) }
    static var irSensitivity: Int { min(5, max(1, value(irSensitivityKey, 3))) }
    static var speaker: Bool { value(speakerKey, false) }
    static var gyroPointer: Bool { value(gyroKey, false) }
    static var tilt: Bool { value(tiltKey, false) }
    static var realShake: Bool { value(realShakeKey, false) }
    static var padMapping: String { UserDefaults.standard.string(forKey: padMappingKey) ?? "classic" }

    static let languages: [(Int, String)] = [(0, "日本語"), (1, "English"), (2, "Deutsch"), (3, "Français"), (4, "Español"),
                                             (5, "Italiano"), (6, "Nederlands"), (9, "한국어")]
    static var appLanguage: Int32 {
        switch Locale.preferredLanguages.first.map({ String($0.prefix(2)) }) ?? "en" {
        case "ja": 0; case "de": 2; case "fr": 3; case "es": 4; case "it": 5; case "nl": 6; case "ko": 9; default: 1
        }
    }

    static func applySettings() {
        ShellWiiEngine.setOption(.language, Int32(language))
        ShellWiiEngine.setOption(.appLanguage, appLanguage)
        ShellWiiEngine.setOption(.widescreen, widescreen ? 1 : 0)
        ShellWiiEngine.setOption(.irSensitivity, Int32(irSensitivity))
        ShellWiiEngine.setOption(.speaker, speaker ? 1 : 0)
        renameDefaultNickname()
    }

    static func renameDefaultNickname() {
        let url = ShellGCHost.userRoot.appendingPathComponent("Wii/shared2/sys/SYSCONF")
        guard var data = try? Data(contentsOf: url), data.count == 0x4000, data.prefix(4) == Data("SCv0".utf8),
              let entry = data.range(of: Data([0x46]) + Data("IPL.NIK".utf8)) else { return }
        let size = entry.upperBound, value = size + 1
        guard value + 22 <= data.count, data[size] == 21 else { return }
        func utf16BE(_ text: String) -> [UInt8] { text.utf16.flatMap { [UInt8($0 >> 8), UInt8($0 & 0xFF)] } }
        let former = utf16BE("dolphin")
        guard Array(data[value..<value + former.count]) == former, data[value + 21] == UInt8(former.count / 2) else { return }
        var bytes = [UInt8](repeating: 0, count: 22)
        let name = utf16BE("Emuji")
        bytes.replaceSubrange(0..<name.count, with: name)
        bytes[21] = UInt8(name.count / 2)
        data.replaceSubrange(value..<value + 22, with: bytes)
        try? data.write(to: url, options: .atomic)
    }

    static var pictureAspect: CGFloat {
        if !widescreen || ShellGCHost.aspect == 2 { return 4 / 3 }
        return 16 / 9
    }

    private static let known: [String: ShellWiiProfile] = [
        "RPJ": .classic,
    ]
    static func gameDefault(_ gameID: String) -> ShellWiiProfile? { known[String(gameID.prefix(3)).uppercased()] }
    private static func choiceKey(_ gameID: String) -> String { "nw.wii.extension." + gameID }
    static func chosen(_ gameID: String) -> ShellWiiProfile? {
        UserDefaults.standard.string(forKey: choiceKey(gameID)).flatMap(ShellWiiProfile.init(rawValue:))
    }
    static func choose(_ profile: ShellWiiProfile?, for gameID: String) {
        if let profile { UserDefaults.standard.set(profile.rawValue, forKey: choiceKey(gameID)) } else { UserDefaults.standard.removeObject(forKey: choiceKey(gameID)) }
    }
    static func profile(for gameID: String, physical: Bool) -> ShellWiiProfile {
        if let chosen = chosen(gameID) { return chosen }
        if physical { return padMapping == "wiimote" ? (gameDefault(gameID) == .remote ? .remote : .nunchuk) : .classic }
        return gameDefault(gameID) ?? .nunchuk
    }
}

@MainActor
final class ShellWiiPointerView: UIView {
    var moved: ((CGPoint) -> Void)?
    private var tracking: UITouch?
    override init(frame: CGRect) {
        super.init(frame: frame)
        backgroundColor = .clear
        isMultipleTouchEnabled = false
        isAccessibilityElement = true
        accessibilityLabel = L("Puntatore del Wii Remote")
        accessibilityTraits = .allowsDirectInteraction
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    func normalized(_ point: CGPoint) -> CGPoint {
        guard bounds.width > 0, bounds.height > 0 else { return .zero }
        let x = (point.x - bounds.midX) / (bounds.width / 2), y = -(point.y - bounds.midY) / (bounds.height / 2)
        return CGPoint(x: min(1, max(-1, x)), y: min(1, max(-1, y)))
    }
    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard tracking == nil, let touch = touches.first else { return }
        tracking = touch
        moved?(normalized(touch.location(in: self)))
    }
    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        guard let tracking, touches.contains(tracking) else { return }
        moved?(normalized(tracking.location(in: self)))
    }
    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) { if let tracking, touches.contains(tracking) { self.tracking = nil } }
    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) { if let tracking, touches.contains(tracking) { self.tracking = nil } }
}

@MainActor
final class ShellWiiMotion {
    private let manager = CMMotionManager()
    private(set) var pointer = CGPoint.zero
    private(set) var tilt = (pitch: Float(0), roll: Float(0))
    private var shakeUntil: CFTimeInterval = 0
    private var lastTime: TimeInterval = 0
    var gyroPointer = false, tiltOn = false, realShake = false
    var active: Bool { gyroPointer || tiltOn || realShake }
    var shaking: Bool { CACurrentMediaTime() < shakeUntil }

    func configure() {
        gyroPointer = ShellWiiHost.gyroPointer; tiltOn = ShellWiiHost.tilt; realShake = ShellWiiHost.realShake
        if active, manager.isDeviceMotionAvailable {
            if !manager.isDeviceMotionActive {
                manager.deviceMotionUpdateInterval = 1 / 60
                manager.startDeviceMotionUpdates()
                lastTime = 0
            }
        } else {
            stop()
        }
    }
    func stop() { if manager.isDeviceMotionActive { manager.stopDeviceMotionUpdates() }; tilt = (0, 0); shakeUntil = 0 }
    func recentre() { pointer = .zero }

    func update(orientation: UIInterfaceOrientation) {
        guard active, let motion = manager.deviceMotion else { return }
        let dt = lastTime == 0 ? 0 : min(0.1, motion.timestamp - lastTime)
        lastTime = motion.timestamp
        let rate = motion.rotationRate, g = motion.gravity
        let (rx, ry, gx, gy): (Double, Double, Double, Double)
        switch orientation {
        case .landscapeRight: (rx, ry, gx, gy) = (-rate.x, -rate.y, -g.y, g.x)
        case .landscapeLeft: (rx, ry, gx, gy) = (rate.x, rate.y, g.y, -g.x)
        default: (rx, ry, gx, gy) = (-rate.y, rate.x, g.x, g.y)
        }
        _ = gy
        if gyroPointer {
            let sweep = [60.0, 50.0, 40.0, 32.0, 25.0][ShellWiiHost.irSensitivity - 1] * .pi / 180
            pointer.x = min(1, max(-1, pointer.x + CGFloat(rx * dt * 2 / sweep)))
            pointer.y = min(1, max(-1, pointer.y + CGFloat(ry * dt * 2 / sweep)))
        }
        if tiltOn {
            tilt.roll = Float(asin(min(1, max(-1, gx))) / (.pi / 2))
            tilt.pitch = Float(asin(min(1, max(-1, -g.z))) / (.pi / 2))
        }
        if realShake {
            let a = motion.userAcceleration
            if (a.x * a.x + a.y * a.y + a.z * a.z).squareRoot() > 1.4 { shakeUntil = CACurrentMediaTime() + 0.25 }
        }
    }
}

@MainActor
enum ShellWiiInput {
    static func state(profile: ShellWiiProfile, raw: Set<Int>, left: CGPoint, right: CGPoint) -> ShellWiiState {
        var s = ShellWiiState()
        s.attachment = profile.attachment
        func on(_ b: ARMSX2PadButton) -> Bool { raw.contains(b.rawValue) }
        if profile == .classic {
            let table: [(ARMSX2PadButton, UInt32)] = [(.circle, ShellWiiBits.ccA), (.cross, ShellWiiBits.ccB), (.triangle, ShellWiiBits.ccX),
                                                      (.square, ShellWiiBits.ccY), (.L1, ShellWiiBits.ccL), (.R1, ShellWiiBits.ccR),
                                                      (.L2, ShellWiiBits.ccZL), (.R2, ShellWiiBits.ccZR), (.select, ShellWiiBits.ccMinus),
                                                      (.start, ShellWiiBits.ccPlus), (.L3, ShellWiiBits.ccHome), (.up, ShellWiiBits.ccUp),
                                                      (.down, ShellWiiBits.ccDown), (.left, ShellWiiBits.ccLeft), (.right, ShellWiiBits.ccRight)]
            s.classicButtons = table.reduce(0) { on($1.0) ? $0 | $1.1 : $0 }
            s.classicL = on(.L1) ? 1 : 0; s.classicR = on(.R1) ? 1 : 0
            s.classicLX = Float(left.x); s.classicLY = Float(-left.y); s.classicRX = Float(right.x); s.classicRY = Float(-right.y)
            return s
        }
        let table: [(ARMSX2PadButton, UInt32)] = [(.cross, ShellWiiBits.a), (.R2, ShellWiiBits.b), (.square, ShellWiiBits.one),
                                                  (.circle, ShellWiiBits.two), (.select, ShellWiiBits.minus), (.start, ShellWiiBits.plus),
                                                  (.L3, ShellWiiBits.home)]
        s.buttons = table.reduce(0) { on($1.0) ? $0 | $1.1 : $0 }
        s.buttons |= dpad(raw, sideways: profile == .remote)
        if on(.triangle) { s.shake = 1 }
        if profile == .nunchuk {
            if on(.L1) { s.nunchukButtons |= ShellWiiBits.ncC }
            if on(.L2) { s.nunchukButtons |= ShellWiiBits.ncZ }
            s.nunchukX = Float(left.x); s.nunchukY = Float(-left.y)
            if on(.triangle) { s.nunchukShake = 1 }
        }
        return s
    }

    static func dpad(_ raw: Set<Int>, sideways: Bool) -> UInt32 {
        let up = raw.contains(ARMSX2PadButton.up.rawValue), down = raw.contains(ARMSX2PadButton.down.rawValue)
        let left = raw.contains(ARMSX2PadButton.left.rawValue), right = raw.contains(ARMSX2PadButton.right.rawValue)
        var bits: UInt32 = 0
        if sideways {
            if up { bits |= ShellWiiBits.right }; if down { bits |= ShellWiiBits.left }
            if left { bits |= ShellWiiBits.up }; if right { bits |= ShellWiiBits.down }
        } else {
            if up { bits |= ShellWiiBits.up }; if down { bits |= ShellWiiBits.down }
            if left { bits |= ShellWiiBits.left }; if right { bits |= ShellWiiBits.right }
        }
        return bits
    }

    @MainActor static func merge(_ s: inout ShellWiiState, pad: GCExtendedGamepad, profile: ShellWiiProfile, pointer: inout CGPoint, dt: Double, turbo: ShellTurboLine) -> Bool {
        func on(_ b: GCControllerButtonInput?) -> Bool { b?.isPressed ?? false }
        var raw = Set<Int>()
        if pad.dpad.up.isPressed { raw.insert(ARMSX2PadButton.up.rawValue) }
        if pad.dpad.down.isPressed { raw.insert(ARMSX2PadButton.down.rawValue) }
        if pad.dpad.left.isPressed { raw.insert(ARMSX2PadButton.left.rawValue) }
        if pad.dpad.right.isPressed { raw.insert(ARMSX2PadButton.right.rawValue) }
        let ls = pad.leftThumbstick, rs = pad.rightThumbstick
        if profile == .classic {
            var bits: UInt32 = 0
            let table: [(GCControllerButtonInput?, UInt32)] = [(pad.buttonA, ShellWiiBits.ccB), (pad.buttonB, ShellWiiBits.ccA), (pad.buttonX, ShellWiiBits.ccY),
                                                               (pad.buttonY, ShellWiiBits.ccX), (pad.leftShoulder, ShellWiiBits.ccL), (pad.rightShoulder, ShellWiiBits.ccR),
                                                               (pad.leftTrigger, ShellWiiBits.ccZL), (pad.rightTrigger, ShellWiiBits.ccZR), (pad.buttonMenu, ShellWiiBits.ccPlus),
                                                               (pad.buttonOptions, ShellWiiBits.ccMinus), (pad.buttonHome, ShellWiiBits.ccHome)]
            for (button, bit) in table where on(button) { bits |= bit }
            bits = turbo.filter(bits, keys: ~(ShellWiiBits.ccPlus | ShellWiiBits.ccMinus | ShellWiiBits.ccHome))
            if raw.contains(ARMSX2PadButton.up.rawValue) { bits |= ShellWiiBits.ccUp }
            if raw.contains(ARMSX2PadButton.down.rawValue) { bits |= ShellWiiBits.ccDown }
            if raw.contains(ARMSX2PadButton.left.rawValue) { bits |= ShellWiiBits.ccLeft }
            if raw.contains(ARMSX2PadButton.right.rawValue) { bits |= ShellWiiBits.ccRight }
            s.classicButtons |= bits
            s.classicL = max(s.classicL, bits & ShellWiiBits.ccL != 0 ? 1 : 0); s.classicR = max(s.classicR, bits & ShellWiiBits.ccR != 0 ? 1 : 0)
            if abs(ls.xAxis.value) + abs(ls.yAxis.value) > 0.05 { s.classicLX = ls.xAxis.value; s.classicLY = ls.yAxis.value }
            if abs(rs.xAxis.value) + abs(rs.yAxis.value) > 0.05 { s.classicRX = rs.xAxis.value; s.classicRY = rs.yAxis.value }
            return false
        }
        let sideways = profile == .remote
        let table: [(GCControllerButtonInput?, UInt32)] = sideways
            ? [(pad.buttonA, ShellWiiBits.one), (pad.buttonB, ShellWiiBits.two), (pad.buttonX, ShellWiiBits.a), (pad.buttonY, ShellWiiBits.b),
               (pad.leftShoulder, ShellWiiBits.b), (pad.buttonMenu, ShellWiiBits.plus), (pad.buttonOptions, ShellWiiBits.minus), (pad.buttonHome, ShellWiiBits.home)]
            : [(pad.buttonA, ShellWiiBits.a), (pad.buttonB, ShellWiiBits.b), (pad.buttonX, ShellWiiBits.one), (pad.buttonY, ShellWiiBits.two),
               (pad.rightTrigger, ShellWiiBits.b), (pad.buttonMenu, ShellWiiBits.plus), (pad.buttonOptions, ShellWiiBits.minus), (pad.buttonHome, ShellWiiBits.home)]
        var held = UInt64(table.reduce(UInt32(0)) { on($1.0) ? $0 | $1.1 : $0 })
        let c = UInt64(1) << 40, z = UInt64(1) << 41
        if profile == .nunchuk, on(pad.leftShoulder) { held |= c }
        if profile == .nunchuk, on(pad.leftTrigger) { held |= z }
        let sent = turbo.filter(held, keys: ~UInt64(ShellWiiBits.plus | ShellWiiBits.minus | ShellWiiBits.home))
        s.buttons |= UInt32(truncatingIfNeeded: sent)
        s.buttons |= dpad(raw, sideways: sideways)
        if on(pad.rightShoulder) { s.shake = 1; if profile == .nunchuk { s.nunchukShake = 1 } }
        if profile == .nunchuk {
            if sent & c != 0 { s.nunchukButtons |= ShellWiiBits.ncC }
            if sent & z != 0 { s.nunchukButtons |= ShellWiiBits.ncZ }
            if abs(ls.xAxis.value) + abs(ls.yAxis.value) > 0.05 { s.nunchukX = ls.xAxis.value; s.nunchukY = ls.yAxis.value }
        }
        let x = Double(rs.xAxis.value), y = Double(rs.yAxis.value)
        var moved = false
        if abs(x) + abs(y) > 0.12 {
            pointer.x = min(1, max(-1, pointer.x + CGFloat(x * dt * 1.8)))
            pointer.y = min(1, max(-1, pointer.y + CGFloat(y * dt * 1.8)))
            moved = true
        }
        if on(pad.rightThumbstickButton) { pointer = .zero; moved = true }
        return moved
    }
}
