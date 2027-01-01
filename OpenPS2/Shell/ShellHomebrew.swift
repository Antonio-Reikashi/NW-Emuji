// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation

enum ShellHomebrew {
    enum Console: Sendable { case gameCube, wii }

    static let dolphinTypes: Set<String> = ["dol", "elf"]
    static let appExecutables = ["boot.dol", "boot.elf"]
    private static let maxExecutable: UInt64 = 64 << 20
    private static let hid4Pattern: UInt32 = 0x7C13_FBA6, hid4Mask: UInt32 = 0xFC1F_FFFF

    static func isDolphinExecutable(_ url: URL) -> Bool { dolphinTypes.contains(url.pathExtension.lowercased()) }

    static func console(_ url: URL) -> Console? {
        guard isDolphinExecutable(url), let handle = try? FileHandle(forReadingFrom: url) else { return nil }
        defer { try? handle.close() }
        guard let size = try? handle.seekToEnd(), size >= 0x100, size <= maxExecutable else { return nil }
        func read(_ offset: UInt64, _ count: Int) -> Data? {
            guard count >= 0, offset + UInt64(count) <= size, (try? handle.seek(toOffset: offset)) != nil,
                  let data = try? handle.read(upToCount: count), data.count == count else { return nil }
            return data
        }
        guard let head = read(0, 0x100) else { return nil }
        let ranges: [Range<UInt64>]?
        if head.prefix(4) == Data([0x7F, 0x45, 0x4C, 0x46]) {
            ranges = elfCode(head, size: size, read: read)
        } else {
            ranges = dolCode(head, size: size)
        }
        guard let ranges, !ranges.isEmpty else { return nil }
        for range in ranges {
            var offset = range.lowerBound
            while offset < range.upperBound {
                let count = Int(min(range.upperBound - offset, 1 << 20)) & ~3
                guard count > 0, let chunk = read(offset, count) else { break }
                let found = chunk.withUnsafeBytes { raw -> Bool in
                    for index in stride(from: 0, to: count, by: 4) where UInt32(bigEndian: raw.loadUnaligned(fromByteOffset: index, as: UInt32.self)) & hid4Mask == hid4Pattern {
                        return true
                    }
                    return false
                }
                if found { return .wii }
                offset += UInt64(count)
            }
        }
        return .gameCube
    }

    private static func be32(_ data: Data, _ offset: Int) -> UInt32 {
        data[data.startIndex + offset..<data.startIndex + offset + 4].reduce(0) { $0 << 8 | UInt32($1) }
    }
    private static func be16(_ data: Data, _ offset: Int) -> UInt16 {
        UInt16(data[data.startIndex + offset]) << 8 | UInt16(data[data.startIndex + offset + 1])
    }
    private static func address(_ value: UInt32) -> Bool { (0x8000_0000..<0x9400_0000).contains(value) }

    private static func dolCode(_ head: Data, size: UInt64) -> [Range<UInt64>]? {
        guard address(be32(head, 0xE0)) else { return nil }
        var code: [Range<UInt64>] = []
        for index in 0..<18 {
            let offset = UInt64(be32(head, index * 4)), target = be32(head, 0x48 + index * 4), length = UInt64(be32(head, 0x90 + index * 4))
            guard length > 0 else { continue }
            guard offset >= 0x100, offset + length <= size, address(target) else { return nil }
            if index < 7 { code.append(offset..<offset + length) }
        }
        return code
    }

    private static func elfCode(_ head: Data, size: UInt64, read: (UInt64, Int) -> Data?) -> [Range<UInt64>]? {
        guard head[head.startIndex + 4] == 1, head[head.startIndex + 5] == 2, be16(head, 0x12) == 20 else { return nil }
        let table = UInt64(be32(head, 0x1C)), entry = Int(be16(head, 0x2A)), count = Int(be16(head, 0x2C))
        guard entry >= 32, (1...64).contains(count), let headers = read(table, entry * count) else { return nil }
        var code: [Range<UInt64>] = []
        for index in 0..<count {
            let base = index * entry
            guard be32(headers, base) == 1, be32(headers, base + 24) & 1 != 0 else { continue }
            let offset = UInt64(be32(headers, base + 4)), length = UInt64(be32(headers, base + 16))
            guard offset + length <= size else { return nil }
            if length > 0 { code.append(offset..<offset + length) }
        }
        return code
    }

    static func appExecutable(in folder: URL) -> URL? {
        guard let names = try? FileManager.default.contentsOfDirectory(atPath: folder.path) else { return nil }
        for wanted in appExecutables {
            if let name = names.first(where: { $0.lowercased() == wanted }) { return folder.appendingPathComponent(name) }
        }
        return nil
    }

    static func appFolders(in url: URL) -> [URL] {
        func isFolder(_ url: URL) -> Bool {
            let values = try? url.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey])
            return values?.isDirectory == true && values?.isSymbolicLink != true
        }
        guard isFolder(url) else { return [] }
        if appExecutable(in: url) != nil { return [url] }
        let fm = FileManager.default
        func children(_ folder: URL) -> [URL] {
            ((try? fm.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.isDirectoryKey], options: [.skipsHiddenFiles])) ?? [])
                .filter(isFolder).sorted { $0.lastPathComponent.localizedStandardCompare($1.lastPathComponent) == .orderedAscending }
        }
        var found: [URL] = []
        for child in children(url) {
            if appExecutable(in: child) != nil { found.append(child) }
            else if child.lastPathComponent.lowercased() == "apps" { found += children(child).filter { appExecutable(in: $0) != nil } }
        }
        return found
    }

    private static func sidecar(_ url: URL, _ ext: String, _ shared: String) -> URL? {
        let fm = FileManager.default
        for candidate in [url.deletingPathExtension().appendingPathExtension(ext), url.deletingLastPathComponent().appendingPathComponent(shared)]
        where fm.fileExists(atPath: candidate.path) { return candidate }
        return nil
    }

    static func icon(_ url: URL) -> URL? { sidecar(url, "png", "icon.png") }

    nonisolated(unsafe) private static var names: [String: (Date, String?)] = [:]
    private static let namesLock = NSLock()

    static func metaName(_ url: URL) -> String? {
        guard let file = sidecar(url, "xml", "meta.xml") else { return nil }
        let date = (try? file.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast
        namesLock.lock()
        let known = names[file.path]
        namesLock.unlock()
        if let known, known.0 == date { return known.1 }
        var name: String?
        if let handle = try? FileHandle(forReadingFrom: file), let data = try? handle.read(upToCount: 64 << 10) {
            try? handle.close()
            let text = String(data: data, encoding: .utf8) ?? String(decoding: data, as: UTF8.self)
            if let open = text.range(of: "<name>", options: .caseInsensitive),
               let close = text.range(of: "</name>", options: .caseInsensitive, range: open.upperBound..<text.endIndex) {
                var value = String(text[open.upperBound..<close.lowerBound])
                if value.hasPrefix("<![CDATA["), value.hasSuffix("]]>") { value = String(value.dropFirst(9).dropLast(3)) }
                for (entity, plain) in [("&lt;", "<"), ("&gt;", ">"), ("&quot;", "\""), ("&apos;", "'"), ("&amp;", "&")] {
                    value = value.replacingOccurrences(of: entity, with: plain)
                }
                value = value.components(separatedBy: .whitespacesAndNewlines).filter { !$0.isEmpty }.joined(separator: " ")
                if !value.isEmpty { name = String(value.prefix(120)) }
            }
        }
        namesLock.lock()
        names[file.path] = (date, name)
        namesLock.unlock()
        return name
    }

    static let ps1Types: Set<String> = ["exe", "psx"]

    static func isPS1Executable(_ url: URL) -> Bool {
        guard ps1Types.contains(url.pathExtension.lowercased()), let handle = try? FileHandle(forReadingFrom: url) else { return false }
        defer { try? handle.close() }
        return (try? handle.read(upToCount: 8)) == Data("PS-X EXE".utf8)
    }

    static func ps1Disc(_ exe: URL, in folder: URL) throws -> URL {
        let program = try Data(contentsOf: exe)
        guard program.count >= 0x800, program.count <= 2 << 20, program.prefix(8) == Data("PS-X EXE".utf8) else {
            throw CocoaError(.fileReadCorruptFile)
        }
        let sector = 2048, exeSectors = (program.count + sector - 1) / sector
        let rootLBA = 20, cnfLBA = 21, exeLBA = 22, total = max(exeLBA + exeSectors, 300)
        var image = Data(count: total * sector)
        func put(_ bytes: [UInt8], _ offset: Int) { image.replaceSubrange(offset..<offset + bytes.count, with: bytes) }
        func text(_ value: String, _ length: Int) -> [UInt8] { Array((value + String(repeating: " ", count: length)).utf8.prefix(length)) }
        func both32(_ v: Int) -> [UInt8] { let x = UInt32(v); return [UInt8(x & 0xFF), UInt8(x >> 8 & 0xFF), UInt8(x >> 16 & 0xFF), UInt8(x >> 24), UInt8(x >> 24), UInt8(x >> 16 & 0xFF), UInt8(x >> 8 & 0xFF), UInt8(x & 0xFF)] }
        func both16(_ v: Int) -> [UInt8] { [UInt8(v & 0xFF), UInt8(v >> 8), UInt8(v >> 8), UInt8(v & 0xFF)] }
        let stamp: [UInt8] = [126, 1, 1, 0, 0, 0, 0]
        func record(_ name: [UInt8], lba: Int, size: Int, folder: Bool) -> [UInt8] {
            var r: [UInt8] = [0, 0] + both32(lba) + both32(size) + stamp + [folder ? 2 : 0, 0, 0] + both16(1) + [UInt8(name.count)] + name
            if r.count % 2 == 1 { r.append(0) }
            r[0] = UInt8(r.count)
            return r
        }
        let marker = String(decoding: program[0x4C..<0x80], as: UTF8.self)
        if marker.contains("Japan") { put(Array("Sony Computer Entertainment Inc.".utf8), 4 * sector) }
        else if marker.contains("Europe") { put(Array("Sony Computer Entertainment Euro pe".utf8), 4 * sector) }
        let cnf = Array("BOOT = cdrom:\\PSX.EXE;1\r\nTCB = 4\r\nEVENT = 10\r\nSTACK = 801FFFF0\r\n".utf8)
        let root = record([0], lba: rootLBA, size: sector, folder: true)
        var pvd: [UInt8] = [1] + Array("CD001".utf8) + [1, 0] + text("PLAYSTATION", 32) + text("HOMEBREW", 32) + [UInt8](repeating: 0, count: 8)
        pvd += both32(total) + [UInt8](repeating: 0, count: 32) + both16(1) + both16(1) + both16(sector) + both32(10)
        pvd += [18, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 19, 0, 0, 0, 0] + root
        pvd += text("", 128 * 4 + 37 * 3)
        let date = Array("0000000000000000".utf8) + [0]
        pvd += date + date + date + date + [1]
        put(pvd, 16 * sector)
        put([255] + Array("CD001".utf8) + [1], 17 * sector)
        put([1, 0, UInt8(rootLBA), 0, 0, 0, 1, 0, 0, 0], 18 * sector)
        put([1, 0, 0, 0, 0, UInt8(rootLBA), 0, 1, 0, 0], 19 * sector)
        let entries = root + record([1], lba: rootLBA, size: sector, folder: true)
            + record(Array("PSX.EXE;1".utf8), lba: exeLBA, size: program.count, folder: false)
            + record(Array("SYSTEM.CNF;1".utf8), lba: cnfLBA, size: cnf.count, folder: false)
        put(entries, rootLBA * sector)
        put(cnf, cnfLBA * sector)
        image.replaceSubrange(exeLBA * sector..<exeLBA * sector + program.count, with: program)
        let disc = folder.appendingPathComponent(exe.deletingPathExtension().lastPathComponent).appendingPathExtension("iso")
        try image.write(to: disc, options: .atomic)
        return disc
    }

    static func title(_ url: URL, nested: Bool) -> String {
        if let name = metaName(url) { return name }
        if nested, appExecutables.contains(url.lastPathComponent.lowercased()) { return url.deletingLastPathComponent().lastPathComponent }
        return url.deletingPathExtension().lastPathComponent
    }
}
