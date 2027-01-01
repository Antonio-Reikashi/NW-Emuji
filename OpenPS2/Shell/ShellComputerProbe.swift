// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation

enum ShellComputerProbe {
    typealias Source = ShellImportProbe.Source
    typealias Verdict = ShellImportProbe.Verdict

    static let systems = ["c64", "amiga", "cpc", "zx"]

    static let extensions: [String: [String]] = [
        "d64": ["c64"], "d71": ["c64"], "d81": ["c64"], "g64": ["c64"], "t64": ["c64"], "prg": ["c64"], "p00": ["c64"], "crt": ["c64"],
        "adf": ["amiga"], "adz": ["amiga"], "hdz": ["amiga"], "dms": ["amiga"], "hdf": ["amiga"], "lha": ["amiga"],
        "cdt": ["cpc"], "cpr": ["cpc"],
        "tzx": ["zx"], "z80": ["zx"], "szx": ["zx"], "trd": ["zx"], "scl": ["zx"],
        "tap": ["c64", "zx"], "dsk": ["cpc", "zx"], "sna": ["cpc", "zx"], "m3u": ["c64", "amiga", "cpc", "zx"],
    ]
    static let names = ["c64": "Commodore 64", "amiga": "Amiga", "cpc": "Amstrad CPC", "zx": "ZX Spectrum"]
    static let ambiguous: Set<String> = ["tap", "dsk", "sna", "m3u"]
    static let diskTypes: Set<String> = ["d64", "d71", "d81", "g64", "t64", "tap", "adf", "adz", "dms", "dsk", "cdt", "tzx", "trd", "scl"]

    static func fits(_ ext: String, _ system: String) -> Bool { extensions[ext.lowercased()]?.contains(system) == true }
    static func largest(_ ext: String) -> UInt64 {
        switch ext {
        case "hdf", "hdz": 4 << 30
        case "lha": 512 << 20
        default: 32 << 20
        }
    }

    static func systems(_ verdict: Verdict) -> [String] {
        let targets = verdict.target.map { [$0] } ?? verdict.candidates
        return targets.compactMap { if case .cartridge(let system) = $0, systems.contains(system) { system } else { nil } }
    }

    static func probe(_ s: Source, _ head: [UInt8], _ ext: String, url: URL? = nil) -> Verdict? {
        if ext == "m3u" { return url.map(list) }
        if let found = signature(s, head, ext) { return found }
        guard extensions[ext] != nil else { return nil }
        if s.size > largest(ext) { return .refused(.damaged) }
        switch ext {
        case "d64": return commodore(s, sizes: [174_848, 175_531, 196_608, 197_376, 205_312, 206_114], directory: 0x16500, marks: [0x41])
        case "d71": return commodore(s, sizes: [349_696, 351_062], directory: 0x16500, marks: [0x41])
        case "d81": return commodore(s, sizes: [819_200, 822_400], directory: 0x61800, marks: [0x44])
        case "prg": return program(s, head)
        case "g64", "t64", "p00", "crt": return .refused(.damaged, .cartridge("c64"))
        case "adf": return floppy(s, head)
        case "adz", "hdz", "dms", "lha": return .refused(.damaged, .cartridge("amiga"))
        case "hdf": return s.size % 512 == 0 && s.size >= 100 * 1024 ? .found(.cartridge("amiga")) : .refused(.truncated, .cartridge("amiga"))
        case "cdt", "cpr": return .refused(.damaged, .cartridge("cpc"))
        case "tzx", "szx", "scl": return .refused(.damaged, .cartridge("zx"))
        case "z80": return z80(s, head)
        case "trd": return betaDisk(s)
        case "tap": return tape(s) ? .found(.cartridge("zx")) : .doubtful([.cartridge("c64"), .cartridge("zx")])
        case "sna": return snapshot(s, head)
        case "dsk": return .refused(.damaged)
        default: return nil
        }
    }

    private static func signature(_ s: Source, _ d: [UInt8], _ ext: String) -> Verdict? {
        func tag(_ at: Int, _ text: String) -> Bool { ShellImportProbe.tag(d, at, text) }
        func found(_ system: String, atLeast bytes: UInt64) -> Verdict {
            s.size >= bytes ? .found(.cartridge(system)) : .refused(.truncated, .cartridge(system))
        }
        if tag(0, "GCR-1541") || tag(0, "GCR-1571") { return found("c64", atLeast: 0x2AC) }
        if tag(0, "C64-TAPE-RAW") {
            guard let size = s.exact(16, 4) else { return .refused(.truncated, .cartridge("c64")) }
            return UInt64(ShellImportProbe.le32(size, 0)) + 20 > s.size ? .refused(.truncated, .cartridge("c64")) : .found(.cartridge("c64"))
        }
        if tag(0, "C16-TAPE-RAW") { return .refused(.otherConsole("Commodore 16 / Plus/4")) }
        if tag(0, "C64File\0") { return found("c64", atLeast: 28) }
        if tag(0, "C64 CARTRIDGE") { return found("c64", atLeast: 0x50) }
        for (name, title) in [("C128 CARTRIDGE", "Commodore 128"), ("VIC20 CARTRIDGE", "VIC-20"), ("CBM2 CARTRIDGE", "Commodore CBM-II"), ("PLUS4 CARTRIDGE", "Commodore Plus/4")] where tag(0, name) {
            return .refused(.otherConsole(title))
        }
        if ext == "t64", tag(0, "C64") { return found("c64", atLeast: 96) }
        if tag(0, "DMS!") { return found("amiga", atLeast: 56) }
        if tag(0, "RDSK") { return found("amiga", atLeast: 512) }
        if tag(0, "DOS"), d.count > 3, d[3] <= 7 { return volume(s) }
        if d.count > 6, tag(2, "-lh"), d[6] == 0x2D { return found("amiga", atLeast: 24) }
        if ext == "adz" || ext == "hdz" { return d[0] == 0x1F && d[1] == 0x8B ? found("amiga", atLeast: 18) : .refused(.damaged, .cartridge("amiga")) }
        if tag(0, "MV - SNA") {
            guard d.count > 0x6C else { return .refused(.truncated, .cartridge("cpc")) }
            let memory = UInt64(ShellImportProbe.le16(d, 0x6B)) * 1024
            return s.size >= 0x100 + (d[0x10] >= 3 ? 0 : memory) ? .found(.cartridge("cpc")) : .refused(.truncated, .cartridge("cpc"))
        }
        if tag(0, "RIFF"), tag(8, "AMS!") { return found("cpc", atLeast: 20 + UInt64(0x1000)) }
        if tag(0, "MV - CPC") || tag(0, "EXTENDED CPC DSK File") { return disk(s, d) }
        if tag(0, "ZXTape!\u{1A}") {
            guard s.size > 10 else { return .refused(.truncated) }
            return .found(.cartridge(ext == "cdt" ? "cpc" : "zx"))
        }
        if tag(0, "ZXST") { return found("zx", atLeast: 16) }
        if tag(0, "SINCLAIR") {
            guard d.count > 9 else { return .refused(.truncated, .cartridge("zx")) }
            return found("zx", atLeast: 9 + UInt64(d[8]) * 14)
        }
        return nil
    }

    private static func commodore(_ s: Source, sizes: [UInt64], directory: UInt64, marks: [UInt8]) -> Verdict {
        guard let first = sizes.first, s.size >= first else { return .refused(.truncated, .cartridge("c64")) }
        guard let map = s.exact(directory, 0x100) else { return .refused(.truncated, .cartridge("c64")) }
        if sizes.contains(s.size) || (marks.contains(map[2]) && s.size <= sizes.last! * 2) { return .found(.cartridge("c64")) }
        return .refused(.damaged, .cartridge("c64"))
    }

    private static func program(_ s: Source, _ d: [UInt8]) -> Verdict {
        let address = UInt64(ShellImportProbe.le16(d, 0))
        guard s.size > 2, s.size <= 65_538, address >= 0x0200, address + s.size - 2 <= 0x10000 else { return .refused(.damaged, .cartridge("c64")) }
        return .found(.cartridge("c64"))
    }

    private static func volume(_ s: Source) -> Verdict {
        if s.size == 901_120 || s.size == 1_802_240 { return .found(.cartridge("amiga")) }
        return s.size < 901_120 && s.size < 100 * 1024 ? .refused(.truncated, .cartridge("amiga")) : .found(.cartridge("amiga"))
    }

    private static func floppy(_ s: Source, _ d: [UInt8]) -> Verdict {
        if ShellImportProbe.tag(d, 0, "UAE--ADF") || ShellImportProbe.tag(d, 0, "UAE-1ADF") { return .found(.cartridge("amiga")) }
        if s.size == 901_120 || s.size == 1_802_240 { return .found(.cartridge("amiga")) }
        if s.size > 901_120, s.size <= 84 * 11_264, s.size % 11_264 == 0 { return .found(.cartridge("amiga")) }
        return .refused(s.size < 901_120 ? .truncated : .damaged, .cartridge("amiga"))
    }

    private static func tape(_ s: Source) -> Bool {
        var at: UInt64 = 0, blocks = 0
        while at < s.size, blocks < 6 {
            guard let length = s.exact(at, 2) else { return false }
            let count = Int(ShellImportProbe.le16(length, 0))
            guard count >= 2, let block = s.exact(at + 2, count), block.reduce(0, ^) == 0 else { return false }
            if blocks == 0, count == 19, block[0] != 0 || block[1] > 3 { return false }
            at += UInt64(count) + 2
            blocks += 1
        }
        return blocks > 0
    }

    private static func snapshot(_ s: Source, _ d: [UInt8]) -> Verdict {
        guard [49_179, 131_103, 147_487].contains(s.size) else {
            return s.size < 49_179 ? .refused(.truncated) : .refused(.damaged)
        }
        let stack = ShellImportProbe.le16(d, 23)
        guard d.count > 26, d[25] <= 3, d[26] <= 7, stack >= 0x4000 else { return .doubtful([.cartridge("zx"), .cartridge("cpc")]) }
        return .found(.cartridge("zx"))
    }

    private static func z80(_ s: Source, _ d: [UInt8]) -> Verdict {
        guard d.count > 34 else { return .refused(.truncated, .cartridge("zx")) }
        guard d[29] & 3 != 3, d[27] <= 1 || d[27] == 0xFF, d[28] <= 1 || d[28] == 0xFF else { return .refused(.damaged, .cartridge("zx")) }
        if ShellImportProbe.le16(d, 6) != 0 {
            return d[12] & 0x20 == 0 && s.size < 49_182 ? .refused(.truncated, .cartridge("zx")) : .found(.cartridge("zx"))
        }
        let extra = Int(ShellImportProbe.le16(d, 30))
        guard [23, 54, 55].contains(extra) else { return .refused(.damaged, .cartridge("zx")) }
        var at = UInt64(32 + extra), pages = 0
        while at < s.size {
            guard let header = s.exact(at, 3), header[2] <= 11 else { return .refused(.damaged, .cartridge("zx")) }
            let length = UInt64(ShellImportProbe.le16(header, 0))
            at += 3 + (length == 0xFFFF ? 16_384 : length)
            pages += 1
        }
        return at == s.size && pages > 0 ? .found(.cartridge("zx")) : .refused(.truncated, .cartridge("zx"))
    }

    private static func betaDisk(_ s: Source) -> Verdict {
        guard let info = s.exact(0x800, 0x100) else { return .refused(.truncated, .cartridge("zx")) }
        guard info[0xE7] == 0x10, (0x16...0x19).contains(info[0xE3]) else { return .refused(.damaged, .cartridge("zx")) }
        return .found(.cartridge("zx"))
    }

    private static func disk(_ s: Source, _ d: [UInt8]) -> Verdict {
        guard d.count > 0x34, let track = s.exact(0x100, 0x100) else { return .refused(.truncated) }
        let extended = d[0] == 0x45, tracks = Int(d[0x30]), sides = Int(d[0x31])
        guard (1...84).contains(tracks), (1...2).contains(sides), ShellImportProbe.tag(track, 0, "Track-Info") else { return .refused(.damaged) }
        var total: UInt64 = 0x100
        if extended {
            guard tracks * sides <= 204, let table = s.exact(0x34, tracks * sides) else { return .refused(.damaged) }
            total += table.reduce(UInt64(0)) { $0 + UInt64($1) * 256 }
        } else {
            total += UInt64(ShellImportProbe.le16(d, 0x32)) * UInt64(tracks * sides)
        }
        if s.size + 0x100 < total { return .refused(.truncated) }
        let sectors = min(Int(track[0x15]), 29)
        guard sectors > 0 else { return .doubtful([.cartridge("cpc"), .cartridge("zx")]) }
        var ids: [UInt8] = [], offset = 0, boot: [UInt8]?
        for index in 0..<sectors {
            let entry = 0x18 + index * 8, id = track[entry + 2]
            let stated = extended ? Int(ShellImportProbe.le16(track, entry + 6)) : 0
            let length = stated > 0 ? stated : 128 << Int(min(track[entry + 3], 6))
            if boot == nil, id & 0x3F == 1, length >= 512 { boot = s.exact(0x200 + UInt64(offset), 512) }
            ids.append(id)
            offset += length
        }
        if ids.contains(where: { (0xC1...0xCA).contains($0) || (0x41...0x4A).contains($0) }) { return .found(.cartridge("cpc")) }
        guard let boot else { return .doubtful([.cartridge("cpc"), .cartridge("zx")]) }
        if boot.reduce(0, { $0 &+ $1 }) == 3 { return .found(.cartridge("zx")) }
        if boot[0] == 0 || boot[0] == 3, boot[1] & 0x7F <= 2, boot[2] == 40 || boot[2] == 80, boot[3] == 9, boot[4] == 2 { return .found(.cartridge("zx")) }
        for at in [UInt64(0x200), 0x1500, 0x2800] {
            guard let part = s.read(at, 0x4000) else { continue }
            if contains(part, "PLUS3DOS") { return .found(.cartridge("zx")) }
        }
        return .doubtful([.cartridge("cpc"), .cartridge("zx")])
    }

    private static func contains(_ data: [UInt8], _ text: String) -> Bool {
        let wanted = Array(text.utf8)
        guard data.count >= wanted.count else { return false }
        return (0...(data.count - wanted.count)).contains { at in data[at] == wanted[0] && data[at..<(at + wanted.count)].elementsEqual(wanted) }
    }

    static func members(_ url: URL) -> (found: [URL], missing: [String])? {
        guard let size = (try? FileManager.default.attributesOfItem(atPath: url.path)[.size] as? NSNumber)?.intValue, (1...65_536).contains(size),
              let text = (try? String(contentsOf: url, encoding: .utf8)) ?? (try? String(contentsOf: url, encoding: .isoLatin1)) else { return nil }
        let folder = url.deletingLastPathComponent()
        let listing = (try? FileManager.default.contentsOfDirectory(atPath: folder.path)) ?? []
        var found: [URL] = [], missing: [String] = []
        for raw in text.replacingOccurrences(of: "\u{FEFF}", with: "").components(separatedBy: .newlines) {
            var line = raw.trimmingCharacters(in: .whitespaces)
            if line.isEmpty || line.hasPrefix("#") { continue }
            if let bar = line.firstIndex(of: "|") { line = String(line[..<bar]) }
            let leaf = (line.replacingOccurrences(of: "\\", with: "/") as NSString).lastPathComponent
            if let match = listing.first(where: { $0.precomposedStringWithCanonicalMapping.caseInsensitiveCompare(leaf.precomposedStringWithCanonicalMapping) == .orderedSame }) {
                let member = folder.appendingPathComponent(match)
                if !found.contains(member), member != url { found.append(member) }
            } else { missing.append(leaf) }
        }
        return found.isEmpty && missing.isEmpty ? nil : (found, missing)
    }

    private static func list(_ url: URL) -> Verdict {
        guard let files = members(url) else { return .refused(.unknown) }
        guard files.missing.isEmpty else { return .refused(.missingTracks(files.missing)) }
        var common = Set(systems), problem: ShellImportProbe.Problem?
        for file in files.found {
            guard file.pathExtension.lowercased() != "m3u", let source = Source(file), let head = source.read(0, 0x200),
                  let verdict = probe(source, head, file.pathExtension.lowercased()) else { return .refused(.unknown) }
            if let found = verdict.problem { problem = found; break }
            common.formIntersection(systems(verdict))
        }
        if let problem { return .refused(problem) }
        let left = systems.filter(common.contains)
        return left.count == 1 ? .found(.cartridge(left[0])) : .doubtful(left.map { .cartridge($0) })
    }

    static func followers(_ files: [URL]) -> [URL: URL] {
        var out: [URL: URL] = [:]
        for list in files where list.pathExtension.lowercased() == "m3u" {
            for member in members(list)?.found ?? [] { out[member.standardizedFileURL] = list }
        }
        return out
    }

    struct Part: Equatable { let stem: String; let number: Int; let total: Int? }

    static func part(_ name: String) -> Part? {
        let patterns = [
            #"[\(\[] ?(?:disk|disc|disco|diskette|dischetto|tape|cassetta|side|part|parte|lato) ?([0-9]{1,2}|[a-h])(?: ?(?:of|di|/) ?([0-9]{1,2}|[a-h]))?(?:[ ,]+side ?([a-b12]))? ?[\)\]]"#,
            #"[ _-]+(?:disk|disc|disco|diskette|dischetto|tape|cassetta|side|part|parte|lato)[ _]?([0-9]{1,2}|[a-h])(?:[ _]?(?:of|di)[ _]?([0-9]{1,2}))?(?=$|[ _\)\]\(\[-])"#,
        ]
        for pattern in patterns {
            guard let expression = try? NSRegularExpression(pattern: pattern, options: .caseInsensitive) else { continue }
            let whole = NSRange(name.startIndex..., in: name)
            guard let match = expression.firstMatch(in: name, range: whole), let range = Range(match.range, in: name) else { continue }
            func value(_ index: Int) -> Int? {
                guard index < match.numberOfRanges, let part = Range(match.range(at: index), in: name) else { return nil }
                let text = name[part].lowercased()
                return Int(text) ?? text.unicodeScalars.first.map { Int($0.value) - 96 }
            }
            guard let first = value(1), (1...32).contains(first) else { continue }
            let number = value(3).map { (first - 1) * 2 + $0 } ?? first
            let stem = (name[..<range.lowerBound] + name[range.upperBound...]).replacingOccurrences(of: "  ", with: " ")
                .trimmingCharacters(in: CharacterSet(charactersIn: " _-"))
            guard !stem.isEmpty else { continue }
            return Part(stem: stem, number: number, total: value(3) == nil ? value(2) : value(2).map { $0 * 2 })
        }
        return nil
    }

    static func title(_ group: [URL]) -> String {
        guard let first = group.first else { return "" }
        let name = first.deletingPathExtension().lastPathComponent
        return group.count > 1 && first.pathExtension.lowercased() != "m3u" ? part(name)?.stem ?? name : name
    }

    static func disks(_ group: [URL]) -> [URL] {
        group.first?.pathExtension.lowercased() == "m3u" ? Array(group.dropFirst()) : group
    }

    static func sets(_ files: [URL]) -> [[URL]] {
        var groups: [String: [(Int, URL)]] = [:]
        for file in files where diskTypes.contains(file.pathExtension.lowercased()) {
            guard let part = part(file.deletingPathExtension().lastPathComponent) else { continue }
            let key = file.deletingLastPathComponent().standardizedFileURL.path + "\u{0}" + file.pathExtension.lowercased() + "\u{0}" + part.stem.lowercased()
            groups[key, default: []].append((part.number, file))
        }
        return groups.sorted { $0.key < $1.key }.compactMap { _, found in
            let ordered = found.sorted { ($0.0, $0.1.lastPathComponent) < ($1.0, $1.1.lastPathComponent) }
            guard ordered.count > 1, Set(ordered.map(\.0)).count == ordered.count, ordered.first?.0 == 1 else { return nil }
            return ordered.map(\.1)
        }
    }

    struct SystemFile: Equatable, Sendable { let system: String; let file: String }

    static func systemFile(_ d: [UInt8]) -> SystemFile? {
        func starts(_ bytes: [UInt8]) -> Bool { d.starts(with: bytes) }
        func reset(_ at: Int, _ address: UInt32) -> Bool { d.count >= at + 2 && ShellImportProbe.le16(d, at) == address }
        switch d.count {
        case 262_144, 524_288:
            if d[0] == 0x11, [0x11, 0x14, 0x16].contains(d[1]), d[2] == 0x4E, d[3] == 0xF9 || d[3] == 0xF8 { return SystemFile(system: "amiga", file: "kick.rom") }
        case 1_048_576:
            let halves = [0x18, 0x80018].map { String(decoding: d[$0 ..< $0 + 8], as: UTF8.self) }
            if Set(halves) == ["AROS ROM", "AROS EXT"] { return SystemFile(system: "amiga", file: "kick.rom") }
        case 8192:
            if starts([0x94, 0xE3, 0x7B, 0xE3]) { return SystemFile(system: "c64", file: "basic.rom") }
            if reset(0x1FFC, 0xFCE2) { return SystemFile(system: "c64", file: "kernal.rom") }
        case 4096:
            if starts([0x3C, 0x66, 0x6E, 0x6E, 0x60, 0x62, 0x3C, 0x00]) { return SystemFile(system: "c64", file: "chargen.rom") }
        case 16_384:
            if reset(0x3FFC, 0xEAA0) { return SystemFile(system: "c64", file: "1541.rom") }
            if starts([0xF3, 0xAF, 0x11, 0xFF, 0xFF, 0xC3, 0xCB, 0x11]) { return SystemFile(system: "zx", file: "48.rom") }
            if d[0] == 1, contains(d, "CPM RO") { return SystemFile(system: "cpc", file: "amsdos.rom") }
            if contains(d, "TR-DOS") { return SystemFile(system: "zx", file: "trdos.rom") }
        case 32_768:
            if starts([0xF3, 0x01, 0x2B, 0x69, 0x0B, 0x78]) { return SystemFile(system: "zx", file: contains(d, "Amstrad") ? "plus2.rom" : "128.rom") }
            if starts([0x01, 0x89, 0x7F, 0xED, 0x49]), d[0x4000] == 0x80, d[0x4001] == 1, d[0x4002] < 3 {
                return SystemFile(system: "cpc", file: ["cpc464.rom", "cpc664.rom", "cpc6128.rom"][Int(d[0x4002])])
            }
            if contains(d, "CBM DOS V10 1581") { return SystemFile(system: "c64", file: "1581.rom") }
            if contains(d, "CBM DOS V3.0 1571") { return SystemFile(system: "c64", file: "1571.rom") }
        case 65_536:
            if contains(d, "PLUS3DOS") { return SystemFile(system: "zx", file: "plus3.rom") }
        default: break
        }
        return nil
    }

    static func systemFile(_ url: URL) -> SystemFile? {
        guard ["rom", "bin", "img", "a500", "a600", "a1200"].contains(url.pathExtension.lowercased()), let source = Source(url),
              [4096, 8192, 16_384, 32_768, 65_536, 262_144, 524_288, 1_048_576].contains(source.size), let data = source.exact(0, Int(source.size)) else { return nil }
        return systemFile(data)
    }
}
