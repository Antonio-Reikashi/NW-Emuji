// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation
import Compression

enum ShellDiscProbe {
    private static let sector = 2048
    private static let descriptorSector = 16

    static func isPSP(_ url: URL) -> Bool {
        let ext = url.pathExtension.lowercased()
        if ext == "pbp" { return true }
        guard ["iso", "cso", "zso", "chd"].contains(ext), let pvd = descriptor(url) else { return false }
        guard pvd.count >= 40, String(decoding: pvd[1..<6], as: UTF8.self) == "CD001" else { return false }
        let system = String(decoding: pvd[8..<40], as: UTF8.self).trimmingCharacters(in: .whitespaces.union(.controlCharacters))
        return system == "PSP GAME"
    }

    enum Console { case ps1, ps2, psp, gameCube, wii }
    static func console(_ url: URL) -> Console? {
        switch ShellDecryptedOnly.disc(url) {
        case .gameCube: return .gameCube
        case .wiiEncrypted, .wiiDecrypted: return .wii
        case .unknown: break
        }
        if isPSP(url) { return .psp }
        guard let cnf = systemCNF(url) else { return nil }
        let text = String(decoding: cnf, as: UTF8.self).uppercased()
        if text.contains("BOOT2") { return .ps2 }
        if text.contains("BOOT") { return .ps1 }
        return nil
    }

    private struct SectorReader {
        let handle: FileHandle, size: Int, offset: Int
        init?(_ url: URL) {
            guard let h = try? FileHandle(forReadingFrom: url) else { return nil }
            handle = h
            for (size, offset) in [(2048, 0), (2352, 24), (2352, 16)] {
                try? h.seek(toOffset: UInt64(size * 16 + offset))
                if let d = try? h.read(upToCount: 6), d.count == 6, String(decoding: d[1..<6], as: UTF8.self) == "CD001" {
                    self.size = size; self.offset = offset; return
                }
            }
            try? h.close(); return nil
        }
        func read(_ lba: Int, _ count: Int) -> Data {
            var out = Data()
            var sector = lba
            while out.count < count {
                try? handle.seek(toOffset: UInt64(sector * size + offset))
                guard let d = try? handle.read(upToCount: 2048), !d.isEmpty else { break }
                out.append(d); sector += 1
            }
            return out.prefix(count)
        }
    }

    private static func systemCNF(_ url: URL) -> Data? {
        guard ["iso", "bin", "img", "mdf"].contains(url.pathExtension.lowercased()), let reader = SectorReader(url) else { return nil }
        defer { try? reader.handle.close() }
        let pvd = reader.read(16, 2048)
        guard pvd.count == 2048 else { return nil }
        let rootLBA = Int(le32(pvd, 156 + 2)), rootSize = min(Int(le32(pvd, 156 + 10)), 64 * 2048)
        let dir = reader.read(rootLBA, rootSize)
        var i = 0
        while i < dir.count {
            let length = Int(dir[dir.startIndex + i])
            if length == 0 { i = (i / 2048 + 1) * 2048; continue }
            guard i + 33 < dir.count else { break }
            let nameLength = Int(dir[dir.startIndex + i + 32])
            guard i + 33 + nameLength <= dir.count else { break }
            let name = String(decoding: dir[(dir.startIndex + i + 33)..<(dir.startIndex + i + 33 + nameLength)], as: UTF8.self).uppercased()
            if name.hasPrefix("SYSTEM.CNF") {
                return reader.read(Int(le32(dir, i + 2)), min(Int(le32(dir, i + 10)), 4096))
            }
            i += length
        }
        return nil
    }

    enum Destination: Hashable { case disc(NWPlayerSystem), retro, n3ds, vita, chosen }
    static let n3dsExtensions: Set<String> = ["3ds", "cci", "cxi", "3dsx", "zcci", "zcxi", "z3dsx"]
    static let n3dsGameTypes: Set<String> = ["3ds", "cci", "cxi", "app", "3dsx", "elf", "zcci", "zcxi", "z3dsx"]
    static let retroExtensions: Set<String> = Set(["gb", "gbc", "gba", "nds", "nes", "sfc", "smc", "md", "gen", "sms", "gg", "pce", "sgx",
                                                 "ws", "wsc", "msx", "msx2", "a26", "sg", "sg1000"]).union(ShellComputerProbe.extensions.keys)
    static func consoleTag(_ url: URL) -> String? {
        let tag = url.deletingPathExtension().pathExtension.lowercased()
        return ["ps2", "psp", "gc", "wii", "3ds", "psv", "nx", "xbox"].contains(tag) ? tag : nil
    }

    static func destination(_ url: URL) -> Destination {
        let ext = url.pathExtension.lowercased()
        switch consoleTag(url) {
        case "ps2": return .disc(.ps2)
        case "psp": return .disc(.psp)
        case "gc": return .disc(.gc)
        case "wii": return ["rvz", "wia"].contains(ext) || ShellHomebrew.isDolphinExecutable(url) ? .disc(.wii) : .chosen
        case "3ds": return .n3ds
        case "psv": return .vita
        case "nx": return ShellOptionalConsole.nx.isOn ? .disc(.nx) : .chosen
        case "xbox": return ShellOptionalConsole.xbox.isOn ? .disc(.xbox) : .chosen
        default: break
        }
        if ext == "xiso" || ["iso", "cso", "cci"].contains(ext) && ShellImportProbe.isXboxDisc(url) { return ShellOptionalConsole.xbox.isOn ? .disc(.xbox) : .chosen }
        if n3dsExtensions.contains(ext) { return .n3ds }
        if ShellWiiUHost.types.contains(ext) || ShellWiiUHost.encryptedTypes.contains(ext) { return ShellOptionalConsole.wiiu.isOn ? .disc(.wiiu) : .chosen }
        if NWPlayerSystem.switchTypes.contains(ext) || ShellDecryptedOnly.switchEncrypted.contains(ext) { return ShellOptionalConsole.nx.isOn ? .disc(.nx) : .chosen }
        if ext == "vpk" { return .vita }
        if ext == "xex" { return ShellOptionalConsole.x360.isOn ? .disc(.x360) : .chosen }
        if ShellHomebrew.isDolphinExecutable(url), let console = ShellHomebrew.console(url) {
            let system: NWPlayerSystem = console == .wii ? .wii : .gc
            return NWPlayerSystem.allCases.contains(system) ? .disc(system) : .chosen
        }
        if retroExtensions.contains(ext) { return .retro }
        switch console(url) {
        case .gameCube: return .disc(.gc)
        case .wii:
            return ["rvz", "wia"].contains(ext) ? .disc(.wii) : .chosen
        case .psp: return .disc(.psp)
        case .ps2: return .disc(.ps2)
        case .ps1: return .retro
        case nil: return .chosen
        }
    }

    enum Opened: Equatable { case routed(ShellConsole?), unknown }
    static func opened(_ url: URL) -> Opened {
        let ext = url.pathExtension.lowercased()
        guard destination(url) == .chosen else { return .routed(nil) }
        if ext == "elf", let console = elfConsole(url) { return .routed(console) }
        if let system = NWPlayerSystem.allCases.first(where: { $0.extensions.contains(ext) }) { return .routed(system.console) }
#if NW_UNIFIED_COLLECTION
        if n3dsGameTypes.contains(ext) { return .routed(.n3ds) }
#endif
#if NW_EMUJI_RETRO
        if GameSystem.cartridgeExtensions.contains(ext) || NWRetroFolders.archives.contains(ext) { return .routed(nil) }
        if ShellHomebrew.isPS1Executable(url) { return .routed(nil) }
#endif
        if NWPS2Files.archives.contains(ext) { return .routed(nil) }
        let verdict = ShellImportRouting.verdict(url)
        return verdict.target != nil || !verdict.candidates.isEmpty || verdict.problem != .unknown ? .routed(nil) : .unknown
    }

    private static func elfConsole(_ url: URL) -> ShellConsole? {
        guard let handle = try? FileHandle(forReadingFrom: url) else { return nil }
        defer { try? handle.close() }
        guard let head = try? handle.read(upToCount: 0x28), head.count == 0x28, head.prefix(4) == Data([0x7F, 0x45, 0x4C, 0x46]),
              head[head.startIndex + 4] == 1, head[head.startIndex + 5] == 1 else { return nil }
        let machine = UInt16(head[head.startIndex + 0x12]) | UInt16(head[head.startIndex + 0x13]) << 8
#if NW_UNIFIED_COLLECTION
        if machine == 40 { return .n3ds }
#endif
        if machine == 8 { return (le32(head, 0x24) >> 16) & 0xFF == 0xA2 ? .psp : .ps2 }
        return nil
    }

    @MainActor static func moveMisplacedDiscs() {
        let fm = FileManager.default
        let movable: Set<String> = ["iso", "cso", "zso", "bin", "img", "gcm", "ciso", "rvz", "wia", "gcz"]
        for system in NWPlayerSystem.allCases {
            guard let names = try? fm.contentsOfDirectory(atPath: system.folder.path) else { continue }
            for name in names where movable.contains((name as NSString).pathExtension.lowercased()) {
                let source = system.folder.appendingPathComponent(name)
                let owner: NWPlayerSystem?
                switch console(source) {
                case .ps2: owner = .ps2
                case .psp: owner = .psp
                case .gameCube: owner = NWPlayerSystem.allCases.contains(.gc) ? .gc : nil
                case .wii: owner = NWPlayerSystem.allCases.contains(.wii) ? .wii : nil
                case .ps1, nil: owner = nil
                }
                guard let owner, owner != system else { continue }
                let target = owner.folder.appendingPathComponent(name)
                guard !fm.fileExists(atPath: target.path) else { continue }
                try? fm.createDirectory(at: owner.folder, withIntermediateDirectories: true)
                try? fm.moveItem(at: source, to: target)
            }
        }
    }

    private static func descriptor(_ url: URL) -> Data? {
        if url.pathExtension.lowercased() == "chd" {
            guard let image = NWCImageOpen(url.path) else { return nil }
            defer { NWCImageClose(image) }
            var out = Data(count: sector)
            let read = out.withUnsafeMutableBytes { NWCImageRead(image, UInt64(sector * descriptorSector), $0.baseAddress, sector) }
            return read == Int64(sector) ? out : nil
        }
        guard let handle = try? FileHandle(forReadingFrom: url) else { return nil }
        defer { try? handle.close() }
        guard let head = try? handle.read(upToCount: 24), head.count == 24 else { return nil }
        let magic = String(decoding: head[0..<4], as: UTF8.self)
        guard magic == "CISO" || magic == "ZISO" else {
            try? handle.seek(toOffset: UInt64(sector * descriptorSector))
            return try? handle.read(upToCount: sector)
        }
        let blockSize = Int(le32(head, 16)), shift = Int(head[21])
        guard blockSize == sector else { return nil }
        try? handle.seek(toOffset: UInt64(24 + descriptorSector * 4))
        guard let entries = try? handle.read(upToCount: 8), entries.count == 8 else { return nil }
        let first = le32(entries, 0), next = le32(entries, 4)
        let start = UInt64(first & 0x7FFF_FFFF) << shift, end = UInt64(next & 0x7FFF_FFFF) << shift
        guard end > start, end - start <= UInt64(sector * 2) else { return nil }
        try? handle.seek(toOffset: start)
        guard let block = try? handle.read(upToCount: Int(end - start)) else { return nil }
        if first & 0x8000_0000 != 0 { return block.prefix(sector) }
        var out = Data(count: sector)
        let algorithm = magic == "ZISO" ? COMPRESSION_LZ4_RAW : COMPRESSION_ZLIB
        let written = out.withUnsafeMutableBytes { dst in
            block.withUnsafeBytes { src in
                compression_decode_buffer(dst.bindMemory(to: UInt8.self).baseAddress!, sector,
                                          src.bindMemory(to: UInt8.self).baseAddress!, block.count, nil, algorithm)
            }
        }
        return written == sector ? out : nil
    }

    private static func le32(_ data: Data, _ offset: Int) -> UInt32 {
        let base = data.startIndex + offset
        return UInt32(data[base]) | UInt32(data[base + 1]) << 8 | UInt32(data[base + 2]) << 16 | UInt32(data[base + 3]) << 24
    }
}
