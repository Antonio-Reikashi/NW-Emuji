// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation
import UIKit

enum ShellWiiDiscType: Int32 { case unknown = 0, gameCube = 1, wii = 2, wad = 3 }
enum ShellWiiContainer: Int32 {
    case other = 0, iso = 1, wbfs = 2, rvz = 3, wia = 4, ciso = 5, gcz = 6
    init(url: URL) {
        switch url.pathExtension.lowercased() {
        case "iso", "gcm": self = .iso
        case "rvz": self = .rvz
        case "wia": self = .wia
        case "ciso": self = .ciso
        case "gcz": self = .gcz
        default: self = .other
        }
    }
}

enum ShellWiiExtension: Int32, CaseIterable, Identifiable {
    case none = 0, nunchuk = 1, classic = 2
    var id: Int32 { rawValue }
}

struct ShellWiiDiscInfo {
    var discType: ShellWiiDiscType
    var container: ShellWiiContainer
    var needsTitleKey: Bool
    var region: Int32
    var defaultLanguage: Int32
    var gameID: String
    var title: String
    var maker: String
    var banner: UIImage?
    var isWii: Bool { discType == .wii || discType == .wad }
}

enum ShellWiiBits {
    static let a: UInt32 = 1 << 0, b: UInt32 = 1 << 1, one: UInt32 = 1 << 2, two: UInt32 = 1 << 3
    static let plus: UInt32 = 1 << 4, minus: UInt32 = 1 << 5, home: UInt32 = 1 << 6
    static let up: UInt32 = 1 << 7, down: UInt32 = 1 << 8, left: UInt32 = 1 << 9, right: UInt32 = 1 << 10
    static let ncC: UInt32 = 1 << 0, ncZ: UInt32 = 1 << 1
    static let ccA: UInt32 = 1 << 0, ccB: UInt32 = 1 << 1, ccX: UInt32 = 1 << 2, ccY: UInt32 = 1 << 3
    static let ccZL: UInt32 = 1 << 4, ccZR: UInt32 = 1 << 5, ccPlus: UInt32 = 1 << 6, ccMinus: UInt32 = 1 << 7
    static let ccHome: UInt32 = 1 << 8, ccUp: UInt32 = 1 << 9, ccDown: UInt32 = 1 << 10, ccLeft: UInt32 = 1 << 11
    static let ccRight: UInt32 = 1 << 12, ccL: UInt32 = 1 << 13, ccR: UInt32 = 1 << 14
}

struct ShellWiiState: Equatable {
    var buttons: UInt32 = 0
    var irX: Float = 0, irY: Float = 0
    var irOffscreen = true
    var tiltPitch: Float = 0, tiltRoll: Float = 0
    var shake: Float = 0
    var swingX: Float = 0, swingY: Float = 0
    var attachment: ShellWiiExtension = .nunchuk
    var nunchukButtons: UInt32 = 0
    var nunchukX: Float = 0, nunchukY: Float = 0
    var nunchukShake: Float = 0
    var classicButtons: UInt32 = 0
    var classicLX: Float = 0, classicLY: Float = 0, classicRX: Float = 0, classicRY: Float = 0
    var classicL: Float = 0, classicR: Float = 0

    var summary: [String: Any] {
        ["buttons": buttons, "ir": [Double(irX), Double(irY)], "irOffscreen": irOffscreen, "tilt": [Double(tiltPitch), Double(tiltRoll)],
         "shake": Double(shake), "extension": attachment.rawValue, "nunchuk": [nunchukButtons, Double(nunchukX), Double(nunchukY)] as [Any],
         "classic": [classicButtons, Double(classicLX), Double(classicLY), Double(classicRX), Double(classicRY), Double(classicL), Double(classicR)] as [Any]]
    }
}

enum ShellWiiOption: Int32 {
    case language = 10, appLanguage = 11, widescreen = 12, sensorBar = 13, irSensitivity = 14
    case pal60 = 15, screensaver = 16, speaker = 17, gameCubePads = 18
}

enum ShellWiiEngine {
    static var available: Bool {
#if NW_DOLPHIN_WII
        true
#else
        false
#endif
    }

    nonisolated(unsafe) private(set) static var lastState: [Int: ShellWiiState] = [:]
    nonisolated(unsafe) private(set) static var lastOptions: [Int32: Int32] = [:]
    private static let lock = NSLock()

    static func probe(_ url: URL) -> (code: Int32, info: ShellWiiDiscInfo?) {
#if NW_DOLPHIN_WII
        var info = nwd_disc_info_ex()
        info.struct_size = UInt32(MemoryLayout<nwd_disc_info_ex>.size)
        var pixels = [UInt32](repeating: 0, count: 256 * 128)
        let code = pixels.withUnsafeMutableBufferPointer { nwd_probe_ex(url.path, &info, $0.baseAddress, UInt32($0.count)) }
        guard code == 1 || code == -2 else { return (Int32(code), nil) }
        let result = ShellWiiDiscInfo(
            discType: ShellWiiDiscType(rawValue: info.disc_type) ?? .unknown,
            container: ShellWiiContainer(rawValue: info.container) ?? .other,
            needsTitleKey: info.needs_title_key != 0, region: info.region, defaultLanguage: info.default_language,
            gameID: text(info.game_id), title: text(info.title), maker: text(info.maker),
            banner: banner(pixels, width: Int(info.banner_width), height: Int(info.banner_height)))
        return (Int32(code), result)
#else
        var info = nwd_disc_info()
        var pixels = [UInt32](repeating: 0, count: 96 * 32)
        let code = pixels.withUnsafeMutableBufferPointer { nwd_probe(url.path, &info, $0.baseAddress, UInt32($0.count)) }
        guard code == 1 || code == -2 else { return (Int32(code), nil) }
        let header = ShellDecryptedOnly.disc(url)
        let wii = info.is_wii != 0 || header == .wiiEncrypted || header == .wiiDecrypted
        let result = ShellWiiDiscInfo(
            discType: wii ? .wii : .gameCube, container: ShellWiiContainer(url: url),
            needsTitleKey: header == .wiiEncrypted, region: -1, defaultLanguage: -1,
            gameID: text(info.game_id), title: text(info.title), maker: text(info.maker),
            banner: banner(pixels, width: Int(info.banner_width), height: Int(info.banner_height)))
        return (Int32(code), result)
#endif
    }

    static func setWiimote(_ player: Int, _ state: ShellWiiState?) {
        lock.lock()
        if let state { lastState[player] = state } else { lastState[player] = nil }
        lock.unlock()
#if NW_DOLPHIN_WII
        guard let state else { nwd_set_wiimote(Int32(player), nil); return }
        var raw = nwd_wiimote_state()
        raw.struct_size = UInt32(MemoryLayout<nwd_wiimote_state>.size)
        raw.buttons = state.buttons
        raw.ir_x = state.irX; raw.ir_y = state.irY; raw.ir_offscreen = state.irOffscreen ? 1 : 0
        raw.tilt_pitch = state.tiltPitch; raw.tilt_roll = state.tiltRoll
        raw.shake = state.shake; raw.swing_x = state.swingX; raw.swing_y = state.swingY
        raw.`extension` = state.attachment.rawValue
        raw.nc_buttons = state.nunchukButtons; raw.nc_x = state.nunchukX; raw.nc_y = state.nunchukY; raw.nc_shake = state.nunchukShake
        raw.cc_buttons = state.classicButtons
        raw.cc_lx = state.classicLX; raw.cc_ly = state.classicLY; raw.cc_rx = state.classicRX; raw.cc_ry = state.classicRY
        raw.cc_l = state.classicL; raw.cc_r = state.classicR
        nwd_set_wiimote(Int32(player), &raw)
#endif
    }

    static func setOption(_ option: ShellWiiOption, _ value: Int32) {
        lock.lock(); lastOptions[option.rawValue] = value; lock.unlock()
#if NW_DOLPHIN_WII
        nwd_set_option(option.rawValue, value)
#endif
    }

    private static func text<T>(_ tuple: T) -> String {
        withUnsafeBytes(of: tuple) { String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self) }
    }

    private static func banner(_ pixels: [UInt32], width: Int, height: Int) -> UIImage? {
        guard width > 0, height > 0, width * height <= pixels.count else { return nil }
        let data = pixels.withUnsafeBufferPointer { Data(buffer: UnsafeBufferPointer(start: $0.baseAddress, count: width * height)) }
        guard let provider = CGDataProvider(data: data as CFData),
              let image = CGImage(width: width, height: height, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: width * 4,
                                  space: CGColorSpaceCreateDeviceRGB(),
                                  bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.first.rawValue | CGBitmapInfo.byteOrder32Little.rawValue),
                                  provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent) else { return nil }
        return UIImage(cgImage: image)
    }
}
