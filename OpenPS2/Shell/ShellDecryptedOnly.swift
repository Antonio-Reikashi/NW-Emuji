// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation
import SwiftUI

enum ShellDecryptedOnly {
    static let enabled: Bool = {
        true
    }()

    static var message: String { L("Questa versione accetta soltanto software non cifrato.") }

    enum Verdict { case decrypted, encrypted, unknown }

    static var vitaDeleteNote: Text {
        Text("I salvataggi restano.")
    }

    private static func read(_ url: URL, _ offset: UInt64, _ count: Int) -> [UInt8]? {
        guard let handle = try? FileHandle(forReadingFrom: url) else { return nil }
        defer { try? handle.close() }
        do {
            try handle.seek(toOffset: offset)
            guard let data = try handle.read(upToCount: count), data.count == count else { return nil }
            return [UInt8](data)
        } catch { return nil }
    }
    private static func le32(_ b: [UInt8], _ p: Int) -> UInt32 {
        UInt32(b[p]) | UInt32(b[p + 1]) << 8 | UInt32(b[p + 2]) << 16 | UInt32(b[p + 3]) << 24
    }
    private static func le64(_ b: [UInt8], _ p: Int) -> UInt64 { UInt64(le32(b, p)) | UInt64(le32(b, p + 4)) << 32 }
    private static func be16(_ b: [UInt8], _ p: Int) -> UInt16 { UInt16(b[p]) << 8 | UInt16(b[p + 1]) }
    private static func be32(_ b: [UInt8], _ p: Int) -> UInt32 {
        UInt32(b[p]) << 24 | UInt32(b[p + 1]) << 16 | UInt32(b[p + 2]) << 8 | UInt32(b[p + 3])
    }
    private static func tag(_ b: [UInt8], _ p: Int, _ text: String) -> Bool {
        let bytes = Array(text.utf8)
        return b.count >= p + bytes.count && Array(b[p..<(p + bytes.count)]) == bytes
    }

    static let n3dsExtensions: Set<String> = ["3ds", "cci", "cxi", "app", "cia", "3dsx", "elf", "zcci", "zcxi", "zcia", "z3dsx"]

    static func n3ds(_ url: URL) -> Verdict {
        guard let head = read(url, 0, 0x200) else { return .unknown }
        if tag(head, 0, "Z3DS") { return compressed3DS(url) }
        if tag(head, 0, "3DSX") || tag(head, 0, "\u{7F}ELF") { return .decrypted }
        if tag(head, 0x100, "NCSD") {
            let offset = UInt64(le32(head, 0x120)) * 0x200
            guard offset > 0, let ncch = read(url, offset, 0x200) else { return .unknown }
            return ncchVerdict(ncch)
        }
        if tag(head, 0x100, "NCCH") { return ncchVerdict(head) }
        if le32(head, 0) == 0x2020 { return cia(url, head) }
        return .unknown
    }

    private static func compressed3DS(_ url: URL) -> Verdict {
        guard let image = NWCImageOpen(url.path) else { return .unknown }
        defer { NWCImageClose(image) }
        func read(_ offset: UInt64, _ count: Int) -> [UInt8]? {
            var out = [UInt8](repeating: 0, count: count)
            return NWCImageRead(image, offset, &out, count) == Int64(count) ? out : nil
        }
        guard let head = read(0, 0x200) else { return .unknown }
        if tag(head, 0, "3DSX") { return .decrypted }
        if tag(head, 0x100, "NCSD") {
            let offset = UInt64(le32(head, 0x120)) * 0x200
            guard offset > 0, let ncch = read(offset, 0x200) else { return .unknown }
            return ncchVerdict(ncch)
        }
        return tag(head, 0x100, "NCCH") ? ncchVerdict(head) : .unknown
    }

    private static func ncchVerdict(_ header: [UInt8]) -> Verdict {
        guard tag(header, 0x100, "NCCH") else { return .unknown }
        return header[0x18F] & 0x04 != 0 ? .decrypted : .encrypted
    }

    private static func cia(_ url: URL, _ head: [UInt8]) -> Verdict {
        func align(_ value: UInt64) -> UInt64 { (value + 63) & ~UInt64(63) }
        let certificates = align(UInt64(le32(head, 0)))
        let ticket = align(certificates + UInt64(le32(head, 0x08)))
        let tmd = align(ticket + UInt64(le32(head, 0x0C)))
        let content = align(tmd + UInt64(le32(head, 0x10)))
        guard let signature = read(url, tmd, 4) else { return .unknown }
        let signatureSize: UInt64
        switch be32(signature, 0) {
        case 0x10000, 0x10003: signatureSize = 0x200 + 0x3C
        case 0x10001, 0x10004: signatureSize = 0x100 + 0x3C
        case 0x10002, 0x10005: signatureSize = 0x3C + 0x40
        default: return .unknown
        }
        let header = tmd + 4 + signatureSize
        guard let counts = read(url, header + 0x9E, 2) else { return .unknown }
        let count = Int(be16(counts, 0))
        guard count > 0, count <= 512, let chunks = read(url, header + 0x9C4, count * 0x30) else { return .unknown }
        for index in 0..<count where be16(chunks, index * 0x30 + 6) & 0x0001 != 0 { return .encrypted }
        guard let first = read(url, content, 0x200) else { return .unknown }
        return ncchVerdict(first)
    }

    enum Disc { case gameCube, wiiEncrypted, wiiDecrypted, unknown }

    static func disc(_ url: URL) -> Disc {
        guard let head = read(url, 0, 0x80) else { return .unknown }
        if be32(head, 0x18) == 0x5D1C_9EA3 { return .wiiEncrypted }
        if be32(head, 0x1C) == 0xC233_9F3D { return .gameCube }
        if tag(head, 0, "WBFS") { return .wiiEncrypted }
        if le32(head, 0) == 0xB10B_C001 { return le32(head, 4) == 1 ? .wiiEncrypted : .gameCube }
        if tag(head, 0, "WIA\u{1}") || tag(head, 0, "RVZ\u{1}") {
            switch be32(head, 0x48) { case 1: return .gameCube; case 2: return .wiiDecrypted; default: return .unknown }
        }
        if tag(head, 0, "CISO"), head[8] == 1, let disc = read(url, 0x8000, 0x20) {
            if be32(disc, 0x18) == 0x5D1C_9EA3 { return .wiiEncrypted }
            if be32(disc, 0x1C) == 0xC233_9F3D { return .gameCube }
        }
        if be32(head, 0) == 0x20, tag(head, 4, "Is\0\0") || tag(head, 4, "ib\0\0") || tag(head, 4, "Bk\0\0") { return .wiiEncrypted }
        return .unknown
    }

    static func vitaExecutable(_ url: URL) -> Verdict {
        vitaExecutable { offset, count in read(url, offset, count) }
    }

    private static func vitaExecutable(_ read: (UInt64, Int) -> [UInt8]?) -> Verdict {
        guard let head = read(0, 0x60) else { return .unknown }
        if tag(head, 0, "\u{7F}ELF") { return .decrypted }
        guard tag(head, 0, "SCE\0") else { return .encrypted }
        let segments = le64(head, 0x58)
        guard segments >= 0x60, segments < 1 << 32, let info = read(segments, 32) else { return .unknown }
        return le64(info, 24) == 2 ? .decrypted : .encrypted
    }

    private static func vitaPackedTitle(_ folder: URL, pack: URL) -> Bool {
        final class Names { var list: [String] = [] }
        let names = Names()
        _ = NWCPackList(pack.path, { user, relative, _ in
            guard let user, let relative else { return }
            Unmanaged<Names>.fromOpaque(user).takeUnretainedValue().list.append(String(cString: relative))
        }, Unmanaged.passUnretained(names).toOpaque())
        let executables = names.list.filter { name in
            let lower = name.lowercased()
            return lower == "eboot.bin" || (lower.hasPrefix("sce_module/") && ["suprx", "self", "skprx"].contains((lower as NSString).pathExtension))
        }
        guard executables.contains(where: { $0.lowercased() == "eboot.bin" }) else { return false }
        return executables.allSatisfy { name in
            let onDisk = folder.appendingPathComponent(name)
            if FileManager.default.fileExists(atPath: onDisk.path) { return vitaExecutable(onDisk) == .decrypted }
            return vitaExecutable { offset, count in
                var bytes = [UInt8](repeating: 0, count: count)
                return NWCPackReadRange(pack.path, name, offset, &bytes, count) == Int64(count) ? bytes : nil
            } == .decrypted
        }
    }

    static func vitaTitle(_ folder: URL) -> Bool {
        let pack = ShellCompressTarget.vitaPack(in: folder)
        if FileManager.default.fileExists(atPath: pack.path) {
            let modules = (try? FileManager.default.contentsOfDirectory(at: folder.appendingPathComponent("sce_module", isDirectory: true),
                                                                         includingPropertiesForKeys: nil)) ?? []
            return vitaPackedTitle(folder, pack: pack) && modules.filter { ["suprx", "self", "skprx"].contains($0.pathExtension.lowercased()) }
                .allSatisfy { vitaExecutable($0) == .decrypted }
        }
        guard vitaExecutable(folder.appendingPathComponent("eboot.bin")) == .decrypted else { return false }
        let modules = (try? FileManager.default.contentsOfDirectory(at: folder.appendingPathComponent("sce_module", isDirectory: true),
                                                                     includingPropertiesForKeys: nil)) ?? []
        return modules.filter { ["suprx", "self", "skprx"].contains($0.pathExtension.lowercased()) }
            .allSatisfy { vitaExecutable($0) == .decrypted }
    }

    static func vitaFirmwareDecrypted(_ partition: URL) -> Bool {
        guard let files = FileManager.default.enumerator(at: partition, includingPropertiesForKeys: [.isRegularFileKey]) else { return false }
        for case let file as URL in files where ["suprx", "skprx", "self"].contains(file.pathExtension.lowercased()) {
            if vitaExecutable(file) != .decrypted { return false }
        }
        return true
    }

    static func pspRefused(_ url: URL) -> Bool {
        guard let head = read(url, 0, 0x28), tag(head, 0, "\0PBP") else { return false }
        let sfo = UInt64(le32(head, 0x08)), sfoEnd = UInt64(le32(head, 0x0C)), psar = UInt64(le32(head, 0x24))
        if let image = read(url, psar, 10),
           tag(image, 0, "NPUMDIMG") || tag(image, 0, "PSISOIMG") || tag(image, 0, "PSTITLEIMG") { return true }
        guard sfoEnd > sfo, sfoEnd - sfo <= 0x10000, let param = read(url, sfo, Int(sfoEnd - sfo)) else { return false }
        return sfoString(param, "CATEGORY") == "ME"
    }

    private static func sfoString(_ b: [UInt8], _ key: String) -> String? {
        guard b.count >= 20, tag(b, 0, "\0PSF") else { return nil }
        let keys = Int(le32(b, 8)), values = Int(le32(b, 12)), count = Int(le32(b, 16))
        guard count < 256, 20 + count * 16 <= b.count else { return nil }
        for index in 0..<count {
            let entry = 20 + index * 16
            let name = keys + Int(UInt16(b[entry]) | UInt16(b[entry + 1]) << 8)
            guard name < b.count, let end = b[name...].firstIndex(of: 0),
                  String(decoding: b[name..<end], as: UTF8.self) == key else { continue }
            let start = values + Int(le32(b, entry + 12)), length = Int(le32(b, entry + 4))
            guard start >= 0, length >= 0, start + length <= b.count else { return nil }
            return String(decoding: b[start..<(start + length)].prefix { $0 != 0 }, as: UTF8.self)
        }
        return nil
    }

    static let switchEncrypted: Set<String> = ["nsp", "nsz", "xci", "xcz", "nca", "ncz", "nax", "tik"]

    static func refuses(_ file: URL, name: String, root: URL) -> Bool {
        let ext = (name as NSString).pathExtension.lowercased()
        let folder = root.standardizedFileURL.path
        if switchEncrypted.contains(ext) { return true }
        if folder == NWPlayerSystem.gc.folder.standardizedFileURL.path || folder == NWPlayerSystem.wii.folder.standardizedFileURL.path {
            if ["wad", "wbfs"].contains(ext) { return true }
            switch disc(file) {
            case .wiiEncrypted: return true
            case .wiiDecrypted: return !ShellConsole.wiiBuilt
            default: return false
            }
        }
        if folder == NWStorage.games(.n3ds).standardizedFileURL.path { return n3ds(file) == .encrypted }
        if folder == NWStorage.games(.psp).standardizedFileURL.path, ext == "pbp" { return pspRefused(file) }
        return false
    }

    static func refusesOpened(_ url: URL) -> Bool {
        let ext = url.pathExtension.lowercased()
        if ["pkg", "pup", "rif", "wad", "wbfs"].contains(ext) || switchEncrypted.contains(ext) || url.lastPathComponent.lowercased() == "work.bin" { return true }
        if n3dsExtensions.contains(ext) { return n3ds(url) == .encrypted }
        if ext == "pbp" { return pspRefused(url) }
        if ["iso", "gcm", "ciso", "gcz", "rvz", "wia"].contains(ext) {
            switch disc(url) {
            case .wiiEncrypted: return true
            case .wiiDecrypted: return !ShellConsole.wiiBuilt
            default: return false
            }
        }
        return false
    }
}
