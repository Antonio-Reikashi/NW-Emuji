// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

enum ShellSwitchSaves {
    static let profileKind = "nx-savedata"
    static let deviceKind = "nx-devicesave"
    static let kinds: Set<String> = [profileKind, deviceKind]

    private static var nand: URL { ShellSwitchHost.userRoot.appendingPathComponent("nand", isDirectory: true) }
    private static var root: URL { nand.appendingPathComponent("user/save/0000000000000000", isDirectory: true) }
    private static let deviceProfile = String(repeating: "0", count: 32)

    static var profile: String? {
        let list = nand.appendingPathComponent("system/save/8000000000000010/su/avators/profiles.dat")
        guard let data = try? Data(contentsOf: list), data.count >= 0x30 else { return nil }
        func word(_ at: Int) -> UInt64 { data.subdata(in: at..<at + 8).withUnsafeBytes { UInt64(littleEndian: $0.loadUnaligned(as: UInt64.self)) } }
        let low = word(0x10), high = word(0x18)
        guard low != 0 || high != 0 else { return nil }
        return String(format: "%016llX%016llX", high, low)
    }

    static func titleID(_ programID: UInt64) -> String { String(format: "%016llX", programID) }

    static func folder(kind: String, titleID: String) -> URL? {
        let owner: String?
        switch kind {
        case profileKind: owner = profile
        case deviceKind: owner = deviceProfile
        default: owner = nil
        }
        guard let owner else { return nil }
        return root.appendingPathComponent(owner, isDirectory: true).appendingPathComponent(titleID, isDirectory: true)
    }

    static func folders(titleID: String) -> [(kind: String, url: URL)] {
        [profileKind, deviceKind].compactMap { kind in
            guard let url = folder(kind: kind, titleID: titleID) else { return nil }
            var directory: ObjCBool = false
            return FileManager.default.fileExists(atPath: url.path, isDirectory: &directory) && directory.boolValue ? (kind, url) : nil
        }
    }

    static func remove(titleID: String) throws {
        for (_, url) in folders(titleID: titleID) {
            do { try FileManager.default.removeItem(at: url) } catch { throw ShellSaveError.io(url.lastPathComponent) }
        }
    }

    static var noProfile: String { NXL("Avvia il gioco una volta su questo dispositivo, poi importa di nuovo i suoi salvataggi.") }
}
