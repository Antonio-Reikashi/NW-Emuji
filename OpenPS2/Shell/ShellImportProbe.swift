// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation
import Compression

enum ShellImportProbe {
    enum Target: Hashable, Sendable {
        case ps1, ps2, psp, gc, wii, wiiu, nx, x360, xbox, vita, n3ds
        case cartridge(String)
    }

    enum Problem: Hashable, Sendable {
        case encrypted
        case truncated
        case damaged
        case missingTracks([String])
        case firmware
        case otherConsole(String)
        case variant(Variant)
        case renamed(Target, String)
        case unknown
    }

    enum Variant: String, Sendable {
        case nesMapper, fds, md32x, dsiOnly, cia, x360Disc, x360Package, xboxFiles, pspFolder, empty
    }

    struct Verdict: Hashable, Sendable {
        var target: Target?
        var problem: Problem?
        var candidates: [Target] = []
        var tier: UInt8 = 1
        var bytes = 0

        static func found(_ target: Target) -> Verdict { Verdict(target: target) }
        static func refused(_ problem: Problem, _ target: Target? = nil) -> Verdict { Verdict(target: target, problem: problem) }
        static func doubtful(_ candidates: [Target]) -> Verdict { Verdict(target: nil, problem: candidates.isEmpty ? .unknown : nil, candidates: candidates) }
    }

    final class Source {
        let size: UInt64
        private(set) var bytes = 0
        private let fd: Int32
        private let view: ((UInt64, Int) -> [UInt8]?)?
        private var cache: [UInt64: [UInt8]] = [:]

        init?(_ url: URL) {
            let fd = open(url.path, O_RDONLY)
            guard fd >= 0 else { return nil }
            var info = stat()
            guard fstat(fd, &info) == 0, info.st_mode & S_IFMT == S_IFREG else { close(fd); return nil }
            self.fd = fd
            size = UInt64(info.st_size)
            view = nil
        }

        init(size: UInt64, read: @escaping (UInt64, Int) -> [UInt8]?) {
            fd = -1
            self.size = size
            view = read
        }

        deinit { if fd >= 0 { close(fd) } }

        func read(_ offset: UInt64, _ count: Int) -> [UInt8]? {
            guard count > 0, offset < size else { return nil }
            let length = Int(min(UInt64(count), size - offset))
            if let hit = cache[offset], hit.count >= length { return Array(hit.prefix(length)) }
            var out: [UInt8]
            if let view {
                guard let data = view(offset, length), data.count == length else { return nil }
                out = data
            } else {
                out = [UInt8](repeating: 0, count: length)
                let got = out.withUnsafeMutableBytes { pread(fd, $0.baseAddress, length, off_t(offset)) }
                guard got == length else { return nil }
            }
            bytes += length
            if length <= 0x4000 { cache[offset] = out }
            return out
        }

        func exact(_ offset: UInt64, _ count: Int) -> [UInt8]? {
            guard count > 0, UInt64(count) <= size, offset <= size - UInt64(count), let data = read(offset, count), data.count == count else { return nil }
            return data
        }
    }

    static func le16(_ b: [UInt8], _ p: Int) -> UInt32 { p >= 0 && p + 1 < b.count ? UInt32(b[p]) | UInt32(b[p + 1]) << 8 : 0 }
    static func le32(_ b: [UInt8], _ p: Int) -> UInt32 { le16(b, p) | le16(b, p + 2) << 16 }
    static func le64(_ b: [UInt8], _ p: Int) -> UInt64 { UInt64(le32(b, p)) | UInt64(le32(b, p + 4)) << 32 }
    static func be16(_ b: [UInt8], _ p: Int) -> UInt32 { p >= 0 && p + 1 < b.count ? UInt32(b[p]) << 8 | UInt32(b[p + 1]) : 0 }
    static func be32(_ b: [UInt8], _ p: Int) -> UInt32 { be16(b, p) << 16 | be16(b, p + 2) }
    static func tag(_ b: [UInt8], _ p: Int, _ text: String) -> Bool {
        let t = Array(text.utf8)
        return b.count >= p + t.count && Array(b[p..<(p + t.count)]) == t
    }

    static let cartridgeExtensions = consoleExtensions.merging(ShellComputerProbe.extensions) { console, _ in console }
    private static let consoleExtensions: [String: [String]] = [
        "gb": ["gb", "gbc"], "gbc": ["gb", "gbc"], "gba": ["gba"], "nds": ["nds"], "nes": ["nes"],
        "sfc": ["snes"], "smc": ["snes"], "sms": ["sms"], "gg": ["gg"], "md": ["md"], "gen": ["md"], "bin": ["md"],
        "pce": ["pce", "sgx"], "sgx": ["sgx", "pce"], "ws": ["ws", "wsc"], "wsc": ["wsc", "ws"],
        "msx": ["msx", "msx2"], "msx2": ["msx2", "msx"], "rom": ["msx", "msx2"], "a26": ["a26"],
        "sg": ["sg1000"], "sg1000": ["sg1000"], "n64": ["n64"], "z64": ["n64"], "v64": ["n64"],
    ]

    static func extensionFits(_ ext: String, _ system: String) -> Bool {
        cartridgeExtensions[ext.lowercased()]?.contains(system) == true
    }

    static func firmwareName(_ url: URL) -> Bool {
        let name = url.deletingPathExtension().lastPathComponent.lowercased()
        return ["bin", "rom", "img", "mem", "rom0", "rom1", "rom2", "erom", "nvm", "mec"].contains(url.pathExtension.lowercased())
            && (name.contains("bios") || name.contains("firmware") || name.hasPrefix("scph") || name.hasPrefix("ps2-0"))
    }

    static func probe(_ url: URL) -> Verdict {
        guard let source = Source(url) else { return .refused(.unknown) }
        var verdict = probe(source, url: url)
        verdict.bytes = source.bytes
        return verdict
    }

    static func probe(_ source: Source, url: URL) -> Verdict {
        let ext = url.pathExtension.lowercased()
        if source.size == 0 { return .refused(.variant(.empty)) }
        if ext == "cue" { return cue(url) }
        if ext == "chd" { return .doubtful([.ps1, .ps2, .psp, .xbox]) }
        guard let head = source.read(0, 0x200), head.count >= 4 else { return .refused(.truncated) }
        if let found = container(source, head, ext) { return found }
        if let found = executable(source, head, ext) { return found }
        if let found = ShellComputerProbe.probe(source, head, ext, url: url) { return found }
        if let found = cartridge(source, head, ext) { return found }
        if let found = disc(source, ext) {
            if found.target == nil, let part = laterPart(head, url) { return part }
            if found == .found(.xbox), packedEndsEarly(source, url) { return .refused(.truncated, .xbox) }
            return found
        }
        if let part = laterPart(head, url) { return part }
        if ShellComputerProbe.systemFile(url) != nil { return .refused(.firmware) }
        if firmwareName(url) { return .refused(.firmware) }
        return weakCartridge(source, head, ext)
    }

    static func probeImage(_ source: Source) -> Verdict {
        var verdict = disc(source, "iso") ?? .doubtful([])
        if verdict.target == nil, verdict.problem == nil { verdict = .refused(.unknown) }
        verdict.bytes = source.bytes
        return verdict
    }

    static func cartridgeSystem(_ url: URL) -> String? {
        guard let source = Source(url), let head = source.read(0, 0x200), head.count >= 4 else { return nil }
        if ShellComputerProbe.extensions[url.pathExtension.lowercased()] != nil {
            guard case .cartridge(let system)? = ShellComputerProbe.probe(source, head, url.pathExtension.lowercased(), url: url)?.target else { return nil }
            return system
        }
        guard case .cartridge(let system)? = cartridge(source, head, url.pathExtension.lowercased())?.target else { return nil }
        return system
    }

    private static func container(_ s: Source, _ head: [UInt8], _ ext: String) -> Verdict? {
        if tag(head, 0, "PFS0") || (head.count >= 0x104 && tag(head, 0x100, "HEAD")) { return .refused(.encrypted, .nx) }
        if tag(head, 0, "NUP\u{1}") { return .found(.nx) }
        if head.count >= 0x14, tag(head, 0x10, "NRO0") { return .found(.nx) }
        if tag(head, 0, "NSO0") { return .found(.nx) }
        if tag(head, 0, "XEX2") { return .found(.x360) }
        if tag(head, 0, "XBEH") { return .refused(.variant(.xboxFiles), .xbox) }
        if tag(head, 0, "CON ") || tag(head, 0, "LIVE") || tag(head, 0, "PIRS") { return .refused(.variant(.x360Package), .x360) }
        if tag(head, 0, "WUX0") || ext == "wud" { return .refused(.encrypted, .wiiu) }
        if tag(head, 0, "WUHB") { return .found(.wiiu) }
        if ext == "wua" {
            guard s.size >= 8, let tail = s.exact(s.size - 8, 8), be32(tail, 0) == 0x61BF_3A01, be32(tail, 4) == 0x169F_52D6 else { return .refused(.truncated, .wiiu) }
            return .found(.wiiu)
        }
        if tag(head, 0, "\u{7F}PKG") || ShellDecryptedOnly.packageExtension(ext) { return .refused(.encrypted) }
        if ShellDecryptedOnly.wiiContainer(head, ext) { return .refused(.encrypted, .wii) }
        if head.count >= 0x20, be32(head, 0x18) == 0x5D1C_9EA3 { return .refused(.encrypted, .wii) }
        if head.count >= 0x20, be32(head, 0x1C) == 0xC233_9F3D { return .found(.gc) }
        if head.count >= 8, le32(head, 0) == 0xB10B_C001 { return le32(head, 4) == 1 ? .refused(.encrypted, .wii) : .found(.gc) }
        if tag(head, 0, "WIA\u{1}") || tag(head, 0, "RVZ\u{1}") {
            switch head.count >= 0x4C ? be32(head, 0x48) : 0 {
            case 1: return .found(.gc)
            case 2: return .found(.wii)
            default: return .refused(.damaged)
            }
        }
        if tag(head, 0, "CISO"), head.count > 8, le32(head, 4) > 0x18, head[8] <= 1, let disc = s.exact(0x8000, 0x20) {
            if be32(disc, 0x18) == 0x5D1C_9EA3 { return .refused(.encrypted, .wii) }
            if be32(disc, 0x1C) == 0xC233_9F3D { return .found(.gc) }
        }
        if tag(head, 0, "Z3DS") { return .doubtful([.n3ds]) }
        if tag(head, 0, "3DSX") { return .found(.n3ds) }
        if head.count >= 0x104, tag(head, 0x100, "NCSD") { return head.count >= 0x160 ? ncsd(s, head) : .refused(.truncated, .n3ds) }
        if head.count >= 0x104, tag(head, 0x100, "NCCH") { return ncch(head) }
        if le32(head, 0) == 0x2020, ShellDecryptedOnly.installerExtension(ext) { return .refused(.variant(.cia), .n3ds) }
        if tag(head, 0, "\0PBP") { return pbp(s, head) }
        if tag(head, 0, "PK\u{3}\u{4}"), ext == "vpk" { return zipHas(s, "sce_sys/param.sfo") ? .found(.vita) : .refused(.damaged, .vita) }
        return nil
    }

    private static func ncsd(_ s: Source, _ head: [UInt8]) -> Verdict {
        var end: UInt64 = 0
        for index in 0..<8 {
            let offset = UInt64(le32(head, 0x120 + index * 8)) * 0x200, length = UInt64(le32(head, 0x124 + index * 8)) * 0x200
            if length > 0 { end = max(end, offset + length) }
        }
        if end > s.size { return .refused(.truncated, .n3ds) }
        let first = UInt64(le32(head, 0x120)) * 0x200
        guard first > 0, let part = s.exact(first, 0x200) else { return .refused(.damaged, .n3ds) }
        return ncch(part)
    }

    private static func ncch(_ header: [UInt8]) -> Verdict {
        guard header.count >= 0x190, tag(header, 0x100, "NCCH") else { return .refused(.damaged, .n3ds) }
        return header[0x18F] & 0x04 != 0 ? .found(.n3ds) : .refused(.encrypted, .n3ds)
    }

    private static func pbp(_ s: Source, _ head: [UInt8]) -> Verdict {
        guard head.count >= 0x28 else { return .refused(.truncated, .psp) }
        let psar = UInt64(le32(head, 0x24))
        if psar > s.size { return .refused(.truncated, .psp) }
        return .found(.psp)
    }

    private static func executable(_ s: Source, _ head: [UInt8], _ ext: String) -> Verdict? {
        if tag(head, 0, "PS-X EXE") { return s.size >= 0x800 ? .found(.ps1) : .refused(.truncated, .ps1) }
        if tag(head, 0, "\u{7F}ELF"), head.count >= 0x34 {
            if head[4] == 1, head[5] == 2 {
                let machine = be16(head, 0x12)
                if machine == 20 { return head[7] == 0xCA && head[8] == 0xFE ? .found(.wiiu) : .doubtful([.gc, .wii]) }
                return .doubtful([])
            }
            guard head[4] == 1, head[5] == 1 else { return .doubtful([]) }
            switch le16(head, 0x12) {
            case 40: return .found(.n3ds)
            case 8: return (le32(head, 0x24) >> 16) & 0xFF == 0xA2 ? .found(.psp) : .found(.ps2)
            default: return .doubtful([])
            }
        }
        if ext == "dol", head.count >= 0xE4 {
            var valid = true
            for index in 0..<18 {
                let offset = be32(head, index * 4), address = be32(head, 0x48 + index * 4), length = be32(head, 0x90 + index * 4)
                if length == 0 { continue }
                if offset < 0x100 || UInt64(offset) + UInt64(length) > s.size || address & 0xF000_0000 != 0x8000_0000 { valid = false; break }
            }
            return valid ? .doubtful([.gc, .wii]) : .refused(.damaged)
        }
        return nil
    }

    private static let gbLogo: [UInt8] = [0xCE, 0xED, 0x66, 0x66, 0xCC, 0x0D, 0x00, 0x0B, 0x03, 0x73, 0x00, 0x83, 0x00, 0x0C, 0x00, 0x0D]
    private static let gbaLogo: [UInt8] = [0x24, 0xFF, 0xAE, 0x51, 0x69, 0x9A, 0xA2, 0x21, 0x3D, 0x84, 0x82, 0x0A]
    private static let n64Orders: [[UInt8]] = [[0x80, 0x37, 0x12, 0x40], [0x37, 0x80, 0x40, 0x12], [0x40, 0x12, 0x37, 0x80]]

    private static func cartridge(_ s: Source, _ head: [UInt8], _ ext: String) -> Verdict? {
        let n = s.size
        if tag(head, 0, "NES\u{1A}") { return head.count >= 16 ? nes(head, n) : .refused(.truncated, .cartridge("nes")) }
        if tag(head, 0, "FDS\u{1A}") || tag(head, 1, "*NINTENDO-HVC*") { return .refused(.variant(.fds), .cartridge("nes")) }
        if n64Orders.contains(Array(head.prefix(4))) {
            return n >= 4096 && n % 4 == 0 && n <= 64 << 20 ? .found(.cartridge("n64")) : .refused(.truncated, .cartridge("n64"))
        }
        if head.count >= 0x150, Array(head[0x104..<0x114]) == gbLogo || gbEntry(head) {
            var sum: UInt8 = 0
            for byte in head[0x134...0x14C] { sum = sum &- byte &- 1 }
            let system = head[0x143] & 0x80 != 0 ? "gbc" : "gb"
            let logo = Array(head[0x104..<0x114]) == gbLogo
            if sum != head[0x14D] {
                if logo { return .refused(.damaged, .cartridge(system)) }
            } else {
                let sizes: [UInt8: UInt64] = [0: 32768, 1: 65536, 2: 131072, 3: 262144, 4: 524288, 5: 1048576, 6: 2097152, 7: 4194304, 8: 8388608,
                                              0x52: 1179648, 0x53: 1310720, 0x54: 1572864]
                guard let expected = sizes[head[0x148]], n <= 8 << 20 else { return .refused(.damaged, .cartridge(system)) }
                if n < 0x8000 || n < expected { return .refused(.truncated, .cartridge(system)) }
                return .found(.cartridge(system))
            }
        }
        if head.count >= 0xC0, head[0xB2] == 0x96, Array(head[4..<16]) == gbaLogo || head[3] == 0xEA {
            var sum: UInt8 = 0
            for byte in head[0xA0...0xBC] { sum = sum &- byte }
            guard sum &- 0x19 == head[0xBD] else { return .refused(.damaged, .cartridge("gba")) }
            return n <= 32 << 20 ? .found(.cartridge("gba")) : .refused(.damaged, .cartridge("gba"))
        }
        if head.count >= 0x160, le32(head, 0x20) >= 0x200, le16(head, 0x15E) == crc16(head, 0x15E) || ndsLayout(head) { return nds(head, n) }
        if let md = s.exact(0x100, 0x10), tag(md, 0, "SEGA") {
            if tag(md, 0, "SEGA 32X") || tag(md, 0, "SEGA32X") { return .refused(.variant(.md32x), .cartridge("md")) }
            if tag(md, 0, "SEGADISCSYSTEM") { return .refused(.otherConsole("Mega-CD")) }
            if n < 2048 || n % 2 != 0 || n > 32 << 20 { return .refused(.truncated, .cartridge("md")) }
            if let range = s.exact(0x1A0, 8), be32(range, 0) == 0 {
                let end = UInt64(be32(range, 4)) + 1
                if end > 0x200, end <= 32 << 20, n < end / 2 { return .refused(.truncated, .cartridge("md")) }
            }
            return .found(.cartridge("md"))
        }
        for base: UInt64 in [0x7FF0, 0x3FF0, 0x1FF0] where n >= base + 16 {
            guard let header = s.exact(base, 16), tag(header, 0, "TMR SEGA") else { continue }
            let region = header[15] >> 4
            if n > 4 << 20 { return .refused(.damaged, .cartridge(region >= 5 ? "gg" : "sms")) }
            if (5...7).contains(region) { return .found(.cartridge("gg")) }
            if (3...4).contains(region) { return .found(.cartridge("sms")) }
            return ext == "gg" ? .found(.cartridge("gg")) : .found(.cartridge("sms"))
        }
        if let snes = snes(s, ext) { return snes }
        if let ws = wonderSwan(s) { return ws }
        if n >= 8192, n <= 4 << 20 {
            for base: UInt64 in [0, 0x4000] {
                guard let h = base == 0 ? Array(head.prefix(4)) : s.exact(base, 4), h.count == 4, tag(h, 0, "AB") else { continue }
                let start = le16(h, 2)
                if ["msx", "msx2", "rom"].contains(ext) || (0x4000..<0xC000).contains(start) { return .found(.cartridge(ext == "msx2" ? "msx2" : "msx")) }
            }
        }
        return nil
    }

    private static func gbEntry(_ d: [UInt8]) -> Bool {
        let jump = (d[0x100] == 0x00 && d[0x101] == 0xC3) || d[0x100] == 0xC3 || (d[0x100] == 0x00 && d[0x101] == 0x18)
        return jump && (d[0x147] <= 0x22 || d[0x147] >= 0xFC) && d[0x149] <= 5
    }

    private static func nes(_ d: [UInt8], _ n: UInt64) -> Verdict {
        let nes2 = d[7] & 12 == 8
        if d[6] & 4 != 0 || d[7] & 3 != 0 || (!nes2 && d[7] & 12 != 0) { return .refused(.variant(.nesMapper), .cartridge("nes")) }
        if nes2 && (d[9] & 15 == 15 || d[9] >> 4 == 15 || d[11] >> 4 != 0) { return .refused(.variant(.nesMapper), .cartridge("nes")) }
        let prg = (UInt64(d[4]) + (nes2 ? UInt64(d[9] & 15) * 256 : 0)) * 16384
        let chr = (UInt64(d[5]) + (nes2 ? UInt64(d[9] >> 4) * 256 : 0)) * 8192
        if prg == 0 || prg > 8 << 20 || chr > 8 << 20 { return .refused(.damaged, .cartridge("nes")) }
        if n < 16 + prg + chr { return .refused(.truncated, .cartridge("nes")) }
        if n > 16 + prg + chr { return .refused(.damaged, .cartridge("nes")) }
        let mapper = UInt32(d[7] & 240) | UInt32(d[6] >> 4) | (nes2 ? UInt32(d[8] & 15) << 8 : 0)
        return [0, 1, 2, 3, 4, 7, 9, 10, 11, 66].contains(mapper) ? .found(.cartridge("nes")) : .refused(.variant(.nesMapper), .cartridge("nes"))
    }

    private static func nds(_ d: [UInt8], _ n: UInt64) -> Verdict {
        for field in [0x20, 0x30] {
            let start = UInt64(le32(d, field)), ram = le32(d, field + 8), size = UInt64(le32(d, field + 12))
            if start < 0x200 || size < 4 || size > 4 << 20 || ram < 0x0200_0000 || ram >= 0x0381_0000 { return .refused(.damaged, .cartridge("nds")) }
            if start + size > n { return .refused(.truncated, .cartridge("nds")) }
        }
        let used = UInt64(le32(d, 0x80))
        if used > 0x200, n < used { return .refused(.truncated, .cartridge("nds")) }
        if n > 512 << 20 { return .refused(.damaged, .cartridge("nds")) }
        return d[0x12] > 2 ? .refused(.variant(.dsiOnly), .cartridge("nds")) : .found(.cartridge("nds"))
    }

    private static func ndsLayout(_ d: [UInt8]) -> Bool {
        for field in [0x20, 0x30] {
            let entry = le32(d, field + 4), ram = le32(d, field + 8), size = le32(d, field + 12)
            guard le32(d, field) >= 0x200, size >= 4, size <= 4 << 20, ram >= 0x0200_0000, ram < 0x0381_0000, entry >= ram, entry < ram &+ size else { return false }
        }
        return true
    }

    static func crc16(_ d: [UInt8], _ count: Int) -> UInt32 {
        var crc: UInt32 = 0xFFFF
        for byte in d.prefix(count) {
            crc ^= UInt32(byte)
            for _ in 0..<8 { crc = crc & 1 != 0 ? (crc >> 1) ^ 0xA001 : crc >> 1 }
        }
        return crc & 0xFFFF
    }

    private static func snes(_ s: Source, _ ext: String) -> Verdict? {
        let n = s.size
        guard n >= 0x8000 else { return nil }
        let copier: UInt64 = n % 1024 == 512 ? 512 : 0
        var best: (score: Int, base: UInt64)? = nil
        for base: UInt64 in [0x7FB0, 0xFFB0, 0x40FFB0] where n >= copier + base + 0x50 {
            guard let h = s.exact(copier + base, 0x50) else { continue }
            var score = 0
            if le16(h, 0x2C) ^ le16(h, 0x2E) == 0xFFFF { score += 4 }
            let modes: Set<UInt8> = base == 0x7FB0 ? [0x20, 0x22, 0x23, 0x30, 0x32, 0x33] : [0x21, 0x25, 0x31, 0x35, 0x3A]
            if modes.contains(h[0x25]) { score += 2 }
            if (0x07...0x0D).contains(h[0x27]) { score += 1 }
            if h[0x29] <= 0x14 || h[0x29] == 0x33 { score += 1 }
            if h[0x10..<0x25].allSatisfy({ (0x20...0x7E).contains($0) || $0 >= 0xA0 }) { score += 1 }
            if let vector = s.exact(copier + base + 0x4C, 2), le16(vector, 0) >= 0x8000 { score += 1 }
            if score > (best?.score ?? 0) { best = (score, base) }
        }
        guard let best, best.score >= 8 || (best.score >= 6 && ["sfc", "smc"].contains(ext)) else { return nil }
        if n > 8 << 20 | 512 { return .refused(.damaged, .cartridge("snes")) }
        if let h = s.exact(copier + best.base, 0x50), (0x07...0x0D).contains(h[0x27]) {
            let declared = UInt64(1024) << UInt64(h[0x27])
            if n - copier < declared / 2 { return .refused(.truncated, .cartridge("snes")) }
        }
        return .found(.cartridge("snes"))
    }

    private static func wonderSwan(_ s: Source) -> Verdict? {
        let n = s.size
        guard n >= 65536, n <= 16 << 20, n % 65536 == 0, let foot = s.exact(n - 16, 16), foot[0] == 0xEA else { return nil }
        let sizes: [UInt8: UInt64] = [0x00: 1 << 17, 0x01: 1 << 18, 0x02: 1 << 19, 0x03: 1 << 20, 0x04: 2 << 20, 0x05: 3 << 20, 0x06: 4 << 20,
                                      0x07: 6 << 20, 0x08: 8 << 20, 0x09: 16 << 20]
        guard let declared = sizes[foot[10]] else { return nil }
        guard declared == n else { return nil }
        return .found(.cartridge(foot[7] & 1 != 0 ? "wsc" : "ws"))
    }

    private static func weakCartridge(_ s: Source, _ head: [UInt8], _ ext: String) -> Verdict {
        if let named = cartridgeExtensions[ext], !["bin", "rom"].contains(ext), let system = named.first {
            return engineAccepts(system, s, head) ? .found(.cartridge(system)) : .refused(.damaged, .cartridge(system))
        }
        guard ["bin", "rom", ""].contains(ext) else { return .doubtful([]) }
        let out = ["a26", "pce", "sms", "sg1000"].filter { engineAccepts($0, s, head) && looksLike($0, s, head) }.map { Target.cartridge($0) }
        return .doubtful(out)
    }

    static func engineAccepts(_ system: String, _ s: Source, _ head: [UInt8]) -> Bool {
        let n = s.size
        switch system {
        case "a26": return n >= 2048 && n <= 512 * 1024 && (n % 1024 == 0 || n == 10495 || n == 10496)
        case "pce", "sgx": return n >= 8192 && n <= 4 << 20 && (n % 8192 == 0 || n % 8192 == 512)
        case "ws", "wsc": return n >= 65536 && n <= 16 << 20 && n % 65536 == 0
        case "sg1000": return n >= 1024 && n <= 64 * 1024 && n % 1024 == 0
        case "sms", "gg": return n >= 8192 && n <= 4 << 20 && n % 1024 == 0
        case "gb", "gbc":
            guard head.count >= 0x150, n >= 0x8000 else { return false }
            var sum: UInt8 = 0
            for byte in head[0x134...0x14C] { sum = sum &- byte &- 1 }
            return sum == head[0x14D]
        case "snes": return n >= 0x8000 && n <= 8 << 20 | 512
        case "nds": return head.count >= 0x40 && ndsLayout(head)
        case "gba":
            guard head.count >= 0xC0, head[0xB2] == 0x96 else { return false }
            var sum: UInt8 = 0
            for byte in head[0xA0...0xBC] { sum = sum &- byte }
            return sum &- 0x19 == head[0xBD]
        default: return false
        }
    }

    static func looksLike(_ system: String, _ s: Source, _ head: [UInt8]) -> Bool {
        let n = s.size
        switch system {
        case "a26":
            guard let v = s.exact(n - 4, 4) else { return false }
            let reset = le16(v, 0)
            return reset & 0x1000 != 0 && reset != 0xFFFF
        case "pce", "sgx":
            let base: UInt64 = n % 8192 == 512 ? 512 : 0
            guard let v = s.exact(base + 0x1FFE, 2) else { return false }
            let reset = le16(v, 0)
            return reset >= 0xE000 && reset != 0xFFFF
        case "sms", "gg", "sg1000":
            return head[0] == 0xF3 || (head[0] == 0xC3 && le16(head, 1) < 0x4000) || head[0] == 0x31 || head[0] == 0x18
        default:
            return false
        }
    }

    private struct Volume {
        let read: (Int, Int) -> [UInt8]?
        let blocks: UInt64
        let sectorBytes: UInt64
    }

    private static func volume(_ s: Source, _ ext: String) -> Volume? {
        if let head = s.exact(0, 24), tag(head, 0, "CISO") || tag(head, 0, "ZISO"), le32(head, 16) == 2048 {
            let shift = UInt64(head[21]), total = le64(head, 8), lz4 = tag(head, 0, "ZISO")
            guard total <= s.size << 16 else { return Volume(read: { _, _ in nil }, blocks: 0, sectorBytes: 0) }
            let blocks = (total + 2047) / 2048
            guard let last = s.exact(24 + blocks * 4, 4) else { return Volume(read: { _, _ in nil }, blocks: 0, sectorBytes: 0) }
            if UInt64(le32(last, 0) & 0x7FFF_FFFF) << shift > s.size { return Volume(read: { _, _ in nil }, blocks: total / 2048 + 1, sectorBytes: UInt64.max) }
            let reader: (Int, Int) -> [UInt8]? = { lba, count in
                var out: [UInt8] = []
                var sector = lba
                while out.count < count {
                    guard let entries = s.exact(24 + UInt64(sector) * 4, 8) else { return nil }
                    let first = le32(entries, 0), next = le32(entries, 4)
                    let start = UInt64(first & 0x7FFF_FFFF) << shift, end = UInt64(next & 0x7FFF_FFFF) << shift
                    guard end > start, end - start <= 4096, let block = s.exact(start, Int(end - start)) else { return nil }
                    if first & 0x8000_0000 != 0 { out += block.prefix(2048) } else {
                        var plain = [UInt8](repeating: 0, count: 2048)
                        let written = compression_decode_buffer(&plain, 2048, block, block.count, nil, lz4 ? COMPRESSION_LZ4_RAW : COMPRESSION_ZLIB)
                        guard written == 2048 else { return nil }
                        out += plain
                    }
                    sector += 1
                }
                return Array(out.prefix(count))
            }
            return Volume(read: reader, blocks: blocks, sectorBytes: 0)
        }
        for (size, offset) in [(2048, 0), (2352, 24), (2352, 16), (2336, 8)] {
            guard let d = s.exact(UInt64(size * 16 + offset), 6), tag(d, 1, "CD001") else { continue }
            let reader: (Int, Int) -> [UInt8]? = { lba, count in
                var out: [UInt8] = []
                var sector = lba
                while out.count < count {
                    guard let d = s.exact(UInt64(sector * size + offset), 2048) else { return out.isEmpty ? nil : Array(out) }
                    out += d
                    sector += 1
                }
                return Array(out.prefix(count))
            }
            return Volume(read: reader, blocks: s.size / UInt64(size), sectorBytes: UInt64(size))
        }
        return nil
    }

    private static func laterPart(_ head: [UInt8], _ url: URL) -> Verdict? {
        guard ["cso", "cci"].contains(url.pathExtension.lowercased()), let number = Int(url.deletingPathExtension().pathExtension), (2...9).contains(number) else { return nil }
        return .found(.xbox)
    }

    private static func unpacked(_ block: [UInt8], _ method: compression_algorithm) -> [UInt8]? {
        var plain = [UInt8](repeating: 0, count: 2048)
        return compression_decode_buffer(&plain, 2048, block, block.count, nil, method) == 2048 ? plain : nil
    }

    private static func unpackedLZ4(_ block: [UInt8], from start: Int, slack: Int) -> [UInt8]? {
        for cut in 0..<max(1, slack) where block.count - cut > start {
            if let plain = unpacked(Array(block[start..<(block.count - cut)]), COMPRESSION_LZ4_RAW) { return plain }
        }
        return nil
    }

    private static func sectors(_ s: Source) -> ((Int) -> [UInt8]?) {
        guard let head = s.exact(0, 32) else { return { _ in nil } }
        if tag(head, 0, "CCIM"), le32(head, 24) == 2048 {
            let table = le64(head, 16), shift = UInt64(head[29])
            return { lba in
                guard let entries = s.exact(table &+ UInt64(lba) * 4, 8) else { return nil }
                let first = le32(entries, 0), start = UInt64(first & 0x7FFF_FFFF) << shift, end = UInt64(le32(entries, 4) & 0x7FFF_FFFF) << shift
                guard end > start, end - start <= 8192, let block = s.exact(start, Int(end - start)) else { return nil }
                if first & 0x8000_0000 == 0 { return block.count >= 2048 ? Array(block.prefix(2048)) : nil }
                let pad = Int(block[0])
                guard block.count > pad + 1 else { return nil }
                return unpacked(Array(block[1..<(block.count - pad)]), COMPRESSION_LZ4_RAW)
            }
        }
        if tag(head, 0, "CISO"), le32(head, 16) == 2048 {
            let second = head[20] == 2, shift = UInt64(head[21])
            return { lba in
                guard let entries = s.exact(24 + UInt64(lba) * 4, 8) else { return nil }
                let first = le32(entries, 0), start = UInt64(first & 0x7FFF_FFFF) << shift, end = UInt64(le32(entries, 4) & 0x7FFF_FFFF) << shift
                guard end > start, end - start <= 8192, let block = s.exact(start, Int(end - start)) else { return nil }
                let marked = first & 0x8000_0000 != 0
                if second, marked {
                    let length = Int(le32(block, 0))
                    if length > 0, length <= block.count - 4, let plain = unpacked(Array(block[4..<(4 + length)]), COMPRESSION_LZ4_RAW) { return plain }
                    return unpackedLZ4(block, from: 0, slack: 1 << min(shift, 11))
                }
                if marked || block.count >= 2048 && second { return block.count >= 2048 ? Array(block.prefix(2048)) : nil }
                return unpacked(block, COMPRESSION_ZLIB)
            }
        }
        return { s.exact(UInt64($0) * 2048, 2048) }
    }

    private struct XboxEntry {
        let name: String
        let start: Int, size: Int
        let folder: Bool
    }

    private static func xboxFolder(_ sector: (Int) -> [UInt8]?, _ start: Int, _ size: Int) -> [XboxEntry]? {
        var dir: [UInt8] = []
        for index in 0..<((min(size, 256 * 1024) + 2047) / 2048) {
            guard let next = sector(start + index) else { return nil }
            dir += next
        }
        var out: [XboxEntry] = [], i = 0
        while i + 14 <= dir.count {
            if dir[i] == 0xFF, dir[i + 1] == 0xFF { i = (i / 2048 + 1) * 2048; continue }
            let length = Int(dir[i + 13])
            guard length > 0, i + 14 + length <= dir.count else { break }
            out.append(XboxEntry(name: String(decoding: dir[(i + 14)..<(i + 14 + length)], as: UTF8.self).lowercased(),
                                 start: Int(le32(dir, i + 4)), size: Int(le32(dir, i + 8)), folder: dir[i + 12] & 0x10 != 0))
            i = (i + 14 + length + 3) & ~3
        }
        return out
    }

    private static func endsEarly(_ s: Source, _ sector: (Int) -> [UInt8]?, _ base: Int, _ root: [XboxEntry]) -> Bool {
        if let head = s.exact(0, 4), tag(head, 0, "CISO") || tag(head, 0, "CCIM") { return false }
        var waiting = [root], seen: Set<Int> = []
        while let entries = waiting.popLast() {
            for entry in entries where entry.size > 0 {
                if UInt64(base + entry.start) * 2048 + UInt64(entry.size) > s.size { return true }
                guard entry.folder, seen.count < 1024, seen.insert(entry.start).inserted else { continue }
                guard let inside = xboxFolder(sector, base + entry.start, entry.size) else { return true }
                waiting.append(inside)
            }
        }
        return false
    }

    private static func packedEndsEarly(_ s: Source, _ url: URL) -> Bool {
        guard let head = s.exact(0, 32) else { return true }
        let table: UInt64, blocks: UInt64, shift: UInt64
        if tag(head, 0, "CCIM") {
            (table, blocks, shift) = (le64(head, 16), le64(head, 8) / 2048, UInt64(head[29]))
        } else if tag(head, 0, "CISO"), url.deletingPathExtension().pathExtension != "1", le32(head, 16) >= 2048 {
            let block = UInt64(le32(head, 16)), bytes = le64(head, 8)
            (table, blocks, shift) = (24, bytes / block + (bytes % block == 0 ? 0 : 1), UInt64(head[21]))
        } else { return false }
        guard blocks > 0, blocks < 1 << 26, table < s.size, shift < 32, let last = s.exact(table + (blocks - 1) * 4, 8) else { return true }
        let start = UInt64(le32(last, 0) & 0x7FFF_FFFF) << shift, end = UInt64(le32(last, 4) & 0x7FFF_FFFF) << shift
        return start >= s.size || end > start && end > s.size + max(2048, 1 << shift)
    }

    private static func microsoftDisc(_ s: Source) -> Verdict? {
        let sector = sectors(s)
        for base in [0, 0x208_0000, 0xFD9_0000, 0x1830_0000].map({ $0 / 2048 }) {
            guard let volume = sector(base + 32), tag(volume, 0, "MICROSOFT*XBOX*MEDIA") else { continue }
            guard let root = xboxFolder(sector, base + Int(le32(volume, 20)), Int(le32(volume, 24))) else { return .refused(.truncated, .xbox) }
            let names = Set(root.map(\.name))
            if names.contains("default.xbe") { return endsEarly(s, sector, base, root) ? .refused(.truncated, .xbox) : .found(.xbox) }
            return names.contains("default.xex") || base == 0x208_0000 / 2048 || base == 0xFD9_0000 / 2048 ? .refused(.variant(.x360Disc), .x360) : .refused(.damaged, .xbox)
        }
        return nil
    }

    static func isXboxDisc(_ url: URL) -> Bool { Source(url).flatMap(microsoftDisc)?.target == .xbox }

    private static let segaHeaders = [("SEGADISCSYSTEM", "Mega-CD"), ("SEGA SEGASATURN", "Saturn"), ("SEGA SEGAKATANA", "Dreamcast")]

    private static func disc(_ s: Source, _ ext: String) -> Verdict? {
        for offset: UInt64 in [0, 0x10] {
            if let h = s.exact(offset, 16), let match = segaHeaders.first(where: { tag(h, 0, $0.0) }) { return .refused(.otherConsole(match.1)) }
        }
        if let h = s.exact(0, 7), h == [0x01, 0x5A, 0x5A, 0x5A, 0x5A, 0x5A, 0x01] { return .refused(.otherConsole("3DO")) }
        if let found = microsoftDisc(s) { return found }
        guard let v = volume(s, ext) else { return nil }
        if v.sectorBytes == UInt64.max || v.blocks == 0 { return .refused(.truncated) }
        guard let pvd = v.read(16, 2048), pvd.count == 2048, tag(pvd, 1, "CD001") else { return .refused(.damaged) }
        let system = String(decoding: pvd[8..<40], as: UTF8.self).trimmingCharacters(in: .whitespaces.union(.controlCharacters))
        let declared = UInt64(le32(pvd, 80))
        let truncated = v.sectorBytes == 2048 && declared > 32 && v.blocks + 16 < declared
        if system == "PSP GAME" { return truncated ? .refused(.truncated, .psp) : .found(.psp) }
        let names = rootNames(v, pvd)
        let target: Target?
        if let cnf = names["SYSTEM.CNF"], let text = v.read(cnf.0, min(cnf.1, 4096)) {
            let upper = String(decoding: text, as: UTF8.self).uppercased()
            target = upper.contains("BOOT2") ? .ps2 : upper.contains("BOOT") ? .ps1 : nil
        } else if names["PSP_GAME"] != nil || names["UMD_DATA.BIN"] != nil {
            target = .psp
        } else if names["PSX.EXE"] != nil || system == "PLAYSTATION" {
            target = .ps1
        } else {
            target = nil
        }
        guard let target else { return .doubtful([]) }
        return truncated ? .refused(.truncated, target) : .found(target)
    }

    private static func rootNames(_ v: Volume, _ pvd: [UInt8]) -> [String: (Int, Int)] {
        let lba = Int(le32(pvd, 158)), size = min(Int(le32(pvd, 166)), 16 * 2048)
        guard lba > 0, size > 0, let dir = v.read(lba, size) else { return [:] }
        var out: [String: (Int, Int)] = [:]
        var i = 0
        while i + 33 < dir.count {
            let length = Int(dir[i])
            if length == 0 { i = (i / 2048 + 1) * 2048; continue }
            let nameLength = Int(dir[i + 32])
            guard i + 33 + nameLength <= dir.count, length >= 33 + nameLength else { break }
            var name = String(decoding: dir[(i + 33)..<(i + 33 + nameLength)], as: UTF8.self).uppercased()
            if let semicolon = name.firstIndex(of: ";") { name = String(name[..<semicolon]) }
            out[name] = (Int(le32(dir, i + 2)), Int(le32(dir, i + 10)))
            i += length
        }
        return out
    }

    struct CueSheet {
        var files: [String] = []
        var data = false
    }

    static func parseCue(_ url: URL) -> CueSheet? {
        guard let attributes = try? FileManager.default.attributesOfItem(atPath: url.path),
              (attributes[.size] as? NSNumber)?.intValue ?? 0 <= 64 * 1024,
              let text = (try? String(contentsOf: url, encoding: .utf8)) ?? (try? String(contentsOf: url, encoding: .isoLatin1)) else { return nil }
        var sheet = CueSheet()
        for raw in text.components(separatedBy: .newlines) {
            let line = raw.trimmingCharacters(in: .whitespaces)
            let upper = line.uppercased()
            if upper.hasPrefix("FILE ") {
                var rest = line.dropFirst(5).trimmingCharacters(in: .whitespaces)
                if rest.hasPrefix("\""), let close = rest.dropFirst().firstIndex(of: "\"") { rest = String(rest[rest.index(after: rest.startIndex)..<close]) }
                else if let space = rest.lastIndex(of: " ") { rest = String(rest[..<space]) }
                sheet.files.append(rest)
            } else if upper.hasPrefix("TRACK "), upper.contains("MODE") { sheet.data = true }
        }
        return sheet.files.isEmpty ? nil : sheet
    }

    static func cueTracks(_ url: URL) -> (found: [URL], missing: [String])? {
        guard let sheet = parseCue(url) else { return nil }
        let folder = url.deletingLastPathComponent()
        let listing = (try? FileManager.default.contentsOfDirectory(atPath: folder.path)) ?? []
        var found: [URL] = [], missing: [String] = []
        for name in sheet.files {
            let leaf = (name.replacingOccurrences(of: "\\", with: "/") as NSString).lastPathComponent
            if let match = listing.first(where: { $0.caseInsensitiveCompare(leaf) == .orderedSame }) { found.append(folder.appendingPathComponent(match)) }
            else { missing.append(leaf) }
        }
        return (found, missing)
    }

    private static func cue(_ url: URL) -> Verdict {
        guard let tracks = cueTracks(url) else { return .refused(.damaged) }
        if !tracks.missing.isEmpty { return .refused(.missingTracks(tracks.missing)) }
        guard let first = tracks.found.first, let source = Source(first) else { return .refused(.damaged) }
        for track in tracks.found where (try? track.resourceValues(forKeys: [.fileSizeKey]).fileSize).map({ $0 % 2352 != 0 && $0 % 2048 != 0 }) ?? false {
            return .refused(.truncated)
        }
        var verdict = disc(source, "bin") ?? .doubtful([])
        if verdict.target == nil, verdict.problem == nil { verdict = .refused(.unknown) }
        verdict.bytes = source.bytes
        return verdict
    }

    static func zipNames(_ s: Source) -> [String]? {
        guard s.size >= 22 else { return nil }
        let tail = min(s.size, 65_557)
        guard let end = s.exact(s.size - tail, Int(tail)) else { return nil }
        guard let eocd = stride(from: end.count - 22, through: 0, by: -1).first(where: { le32(end, $0) == 0x0605_4B50 }) else { return nil }
        var count = UInt64(le16(end, eocd + 10)), size = UInt64(le32(end, eocd + 12)), offset = UInt64(le32(end, eocd + 16))
        if offset == 0xFFFF_FFFF || count == 0xFFFF, eocd >= 20, le32(end, eocd - 20) == 0x0706_4B50,
           let record = s.exact(le64(end, eocd - 12), 56), le32(record, 0) == 0x0606_4B50 {
            count = le64(record, 32); size = le64(record, 40); offset = le64(record, 48)
        }
        guard count <= 200_000, size <= 64 << 20, size <= s.size, offset <= s.size - size, let directory = s.exact(offset, Int(size)) else { return nil }
        var names: [String] = []
        var p = 0
        while names.count < count, p + 46 <= directory.count, le32(directory, p) == 0x0201_4B50 {
            let nameLength = Int(le16(directory, p + 28)), extra = Int(le16(directory, p + 30)), comment = Int(le16(directory, p + 32))
            guard p + 46 + nameLength <= directory.count else { break }
            names.append(String(decoding: directory[(p + 46)..<(p + 46 + nameLength)], as: UTF8.self))
            p += 46 + nameLength + extra + comment
        }
        return names
    }

    private static func zipHas(_ s: Source, _ member: String) -> Bool {
        zipNames(s)?.contains { $0.replacingOccurrences(of: "\\", with: "/").lowercased().hasSuffix(member) } ?? false
    }

    enum FolderKind: Equatable, Sendable { case vita, pspExtracted, none }

    static func folder(_ url: URL) -> FolderKind {
        let fm = FileManager.default
        func has(_ path: String) -> Bool { fm.fileExists(atPath: url.appendingPathComponent(path).path) }
        if has("sce_sys/param.sfo") && has("eboot.bin") { return .vita }
        if has("PSP_GAME/SYSDIR") || has("PSP_GAME/PARAM.SFO") { return .pspExtracted }
        return .none
    }

    static func cueFollowers(_ files: [URL]) -> [URL: URL] {
        var out: [URL: URL] = [:]
        for cue in files where cue.pathExtension.lowercased() == "cue" {
            for track in cueTracks(cue)?.found ?? [] { out[track.standardizedFileURL] = cue }
        }
        return out
    }

    static func discNumber(_ name: String) -> (stem: String, number: Int, total: Int?)? {
        guard let range = name.range(of: #"\((Disc|Disk|CD) ?([0-9]+)( of ([0-9]+))?\)"#, options: [.regularExpression, .caseInsensitive]) else { return nil }
        let inner = name[range].dropFirst().dropLast()
        let numbers = inner.split(whereSeparator: { !$0.isNumber }).compactMap { Int($0) }
        guard let number = numbers.first, (0...99).contains(number) else { return nil }
        return (String(name[..<range.lowerBound]).trimmingCharacters(in: .whitespaces), number, numbers.count > 1 ? min(numbers[1], 99) : nil)
    }

    static func missingDiscs(_ names: [String]) -> [String] {
        var sets: [String: (numbers: Set<Int>, total: Int?)] = [:]
        for name in names {
            guard let disc = discNumber((name as NSString).deletingPathExtension) else { continue }
            var entry = sets[disc.stem] ?? ([], nil)
            entry.numbers.insert(disc.number)
            entry.total = disc.total ?? entry.total
            sets[disc.stem] = entry
        }
        var out: [String] = []
        for (stem, entry) in sets.sorted(by: { $0.key < $1.key }) {
            let top = max(entry.total ?? 0, entry.numbers.max() ?? 0)
            guard top > 1 else { continue }
            let absent = (1...top).filter { !entry.numbers.contains($0) }
            if !absent.isEmpty { out.append(stem + " (" + absent.map(String.init).joined(separator: ", ") + ")") }
        }
        return out
    }
}

extension ShellImportProbe {
    enum Route: Equatable, Sendable {
        case target(Target)
        case trial([Target])
        case refuse(Problem)
    }

    static func route(_ verdict: Verdict, ext: String, chosen: Target?, available: Set<Target>) -> Route {
        if let problem = verdict.problem {
            if problem == .unknown, let chosen, accepts(chosen, ext), available.contains(chosen) { return .target(chosen) }
            return .refuse(problem)
        }
        if let target = verdict.target {
            guard available.contains(target) else { return .refuse(.otherConsole(name(target))) }
            if case .cartridge = target { return .target(target) }
            return accepts(target, ext) ? .target(target) : .refuse(.renamed(target, canonical(target)))
        }
        let usable = verdict.candidates.filter { available.contains($0) }
        if let chosen, usable.contains(chosen) || (verdict.candidates.isEmpty && accepts(chosen, ext)), available.contains(chosen) { return .target(chosen) }
        let carts = usable.filter { if case .cartridge = $0 { return true } else { return false } }
        if !carts.isEmpty { return .trial(carts) }
        return .refuse(.unknown)
    }

    static func accepts(_ target: Target, _ ext: String) -> Bool {
        switch target {
        case .ps2: return ["iso", "cso", "chd", "elf", "img", "bin", "mdf", "zso", "gz", "cue"].contains(ext)
        case .psp: return ["iso", "cso", "chd", "pbp", "elf"].contains(ext)
        case .ps1: return ["cue", "iso", "img", "bin", "chd", "nwdiscs", "exe", "psx"].contains(ext)
        case .gc: return ["iso", "gcm", "ciso", "gcz", "rvz", "wia", "dol", "elf"].contains(ext)
        case .wii: return ["rvz", "wia", "dol", "elf"].contains(ext)
        case .nx: return ["nup", "znup", "nro", "nso"].contains(ext)
        case .x360: return ext == "xex"
        case .xbox: return ["iso", "xiso", "cso", "cci", "chd"].contains(ext)
        case .wiiu: return ["wua", "wuhb", "rpx"].contains(ext)
        case .vita: return ext == "vpk"
        case .n3ds: return ["3ds", "cci", "cxi", "app", "3dsx", "elf", "zcci", "zcxi", "z3dsx"].contains(ext)
        case .cartridge(let system): return extensionFits(ext, system)
        }
    }

    static func canonical(_ target: Target) -> String {
        switch target {
        case .ps1: return "cue"
        case .ps2, .psp, .gc, .xbox: return "iso"
        case .wii: return "rvz"
        case .wiiu: return "wua"
        case .nx: return "nup"
        case .x360: return "xex"
        case .vita: return "vpk"
        case .n3ds: return "3ds"
        case .cartridge(let system) where ShellComputerProbe.systems.contains(system):
            return ["c64": "d64", "amiga": "adf", "cpc": "dsk", "zx": "tzx"][system] ?? system
        case .cartridge(let system): return cartridgeExtensions.first { $0.value.first == system }?.key ?? system
        }
    }

    static func name(_ target: Target) -> String {
        switch target {
        case .ps1: return "PlayStation"
        case .ps2: return "PlayStation 2"
        case .psp: return "PlayStation Portable"
        case .gc: return "Nintendo GameCube"
        case .wii: return "Nintendo Wii"
        case .wiiu: return "Wii U"
        case .nx: return "Nintendo Switch"
        case .x360: return "Xbox 360"
        case .xbox: return "Xbox"
        case .vita: return "PlayStation Vita"
        case .n3ds: return "Nintendo 3DS"
        case .cartridge(let system): return cartridgeNames[system] ?? ShellComputerProbe.names[system] ?? system.uppercased()
        }
    }

    static let cartridgeNames: [String: String] = [
        "gb": "Game Boy", "gbc": "Game Boy Color", "gba": "Game Boy Advance", "snes": "Super Nintendo", "nes": "NES / Famicom",
        "sms": "Master System", "gg": "Game Gear", "md": "Mega Drive / Genesis", "pce": "PC Engine / TurboGrafx-16", "sgx": "SuperGrafx",
        "ws": "WonderSwan", "wsc": "WonderSwan Color", "msx": "MSX", "msx2": "MSX2", "a26": "Atari 2600", "nds": "Nintendo DS",
        "sg1000": "Sega SG-1000", "n64": "Nintendo 64",
    ]

    static func message(_ problem: Problem, file: String, console: Target?) -> String {
        func text(_ key: String, _ args: CVarArg...) -> String { String(format: NSLocalizedString(key, comment: ""), arguments: args) }
        switch problem {
        case .encrypted:
            if console == .wii { return file + ": " + text("Soltanto software non cifrato (RVZ, WIA).") }
            return file + ": " + text("Questa versione accetta soltanto software non cifrato.")
        case .truncated: return text("%@ è incompleto: il file è più corto di quanto dichiara. Copialo di nuovo dall’originale.", file)
        case .damaged: return text("%@ ha un’intestazione non valida: il file potrebbe essere danneggiato.", file)
        case .missingTracks(let names) where file.lowercased().hasSuffix(".m3u"):
            return text("%@: mancano i dischi indicati nella lista (%@). Importali insieme alla lista.", file, names.prefix(4).joined(separator: ", "))
        case .missingTracks(let names): return text("%@: mancano i file indicati nel CUE (%@). Importali insieme al CUE.", file, names.prefix(4).joined(separator: ", "))
        case .firmware: return text("%@ sembra un BIOS o un firmware: importalo dalle impostazioni della console, non fra i giochi.", file)
        case .otherConsole(let name): return text("%@ è un gioco per %@, una console che questa versione non avvia.", file, name)
        case .renamed(let target, let ext): return text("%@ è un gioco per %@ con un’estensione che la console non usa: rinominalo in .%@ e importalo di nuovo.", file, name(target), ext)
        case .unknown: return text("Non riconosciuti, restano dove sono: %@", file)
        case .variant(let variant):
            switch variant {
            case .nesMapper: return text("%@: questa variante di cartuccia NES non è ancora supportata.", file)
            case .fds: return text("%@: i dischi Famicom Disk System non sono supportati.", file)
            case .md32x: return text("%@: le cartucce 32X non sono supportate in questa versione.", file)
            case .dsiOnly: return text("%@: i titoli solo DSi non sono supportati.", file)
            case .cia: return text("%@: i pacchetti CIA non si avviano. Usa il gioco in formato 3DS, CCI, CXI o 3DSX.", file)
            case .x360Disc: return text("%@: per Xbox 360 importa la cartella estratta del gioco (con default.xex), non l’immagine del disco.", file)
            case .x360Package: return text("%@: per Xbox 360 importa la cartella estratta del gioco (con default.xex), non il pacchetto.", file)
            case .xboxFiles: return text("%@: per Xbox importa l’immagine del disco (ISO, CHD, CSO o CCI), non i file estratti.", file)
            case .pspFolder: return text("%@: per PSP importa l’immagine del disco (ISO, CSO, CHD) o l’EBOOT.PBP, non la cartella estratta.", file)
            case .empty: return text("%@ è vuoto.", file)
            }
        }
    }

    static func askMessage(_ files: [String]) -> String {
        String(format: NSLocalizedString("Non riesco a capire la console di questi file: %@. Importali dalla sezione della loro console.", comment: ""),
               files.prefix(8).joined(separator: ", ") + (files.count > 8 ? "…" : ""))
    }
}

final class ShellImportVerdicts: @unchecked Sendable {
    static let shared = ShellImportVerdicts()

    private struct Stored: Codable {
        var target: String?
        var problem: String?
        var detail: [String]?
        var candidates: [String]
        var used: Double
    }

    private let lock = NSLock()
    private var entries: [String: Stored]?
    private var dirty = false
    private let limit = 4096
    var location: URL = FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask)[0].appendingPathComponent("import-verdicts.json")

    static func key(_ url: URL) -> String? {
        var info = stat()
        guard stat(url.path, &info) == 0, info.st_mode & S_IFMT == S_IFREG else { return nil }
        return "\(info.st_dev):\(info.st_ino):\(info.st_size):\(info.st_mtimespec.tv_sec).\(info.st_mtimespec.tv_nsec)"
    }

    func verdict(_ url: URL, probe: (URL) -> ShellImportProbe.Verdict = ShellImportProbe.probe) -> ShellImportProbe.Verdict {
        guard let key = Self.key(url) else { return probe(url) }
        if let hit = cached(key) { return hit }
        let fresh = probe(url)
        store(fresh, key: key)
        return fresh
    }

    func remember(_ verdict: ShellImportProbe.Verdict, for url: URL) {
        guard let key = Self.key(url) else { return }
        store(verdict, key: key)
    }

    func cached(_ url: URL) -> ShellImportProbe.Verdict? { Self.key(url).flatMap(cached) }

    private func cached(_ key: String) -> ShellImportProbe.Verdict? {
        lock.lock(); defer { lock.unlock() }
        load()
        guard var hit = entries?[key] else { return nil }
        hit.used = Date().timeIntervalSince1970
        entries?[key] = hit
        let problem = Self.problem(hit.problem, hit.detail)
        if case .unknown? = problem, hit.problem != "unknown" { return nil }
        var verdict = ShellImportProbe.Verdict(target: hit.target.flatMap(Self.target), problem: problem,
                                               candidates: hit.candidates.compactMap(Self.target))
        verdict.tier = 0
        return verdict
    }

    private func store(_ verdict: ShellImportProbe.Verdict, key: String) {
        lock.lock(); defer { lock.unlock() }
        load()
        let (problem, detail) = Self.text(verdict.problem)
        entries?[key] = Stored(target: verdict.target.map(Self.text), problem: problem, detail: detail,
                               candidates: verdict.candidates.map(Self.text), used: Date().timeIntervalSince1970)
        if let count = entries?.count, count > limit, let sorted = entries?.sorted(by: { $0.value.used < $1.value.used }) {
            for (old, _) in sorted.prefix(count - limit) { entries?[old] = nil }
        }
        dirty = true
    }

    func flush() {
        lock.lock(); defer { lock.unlock() }
        guard dirty, let entries, let data = try? JSONEncoder().encode(entries) else { return }
        try? FileManager.default.createDirectory(at: location.deletingLastPathComponent(), withIntermediateDirectories: true)
        try? data.write(to: location, options: .atomic)
        dirty = false
    }

    func unload() {
        flush()
        lock.lock(); entries = nil; lock.unlock()
    }

    private func load() {
        guard entries == nil else { return }
        entries = (try? JSONDecoder().decode([String: Stored].self, from: Data(contentsOf: location))) ?? [:]
    }

    private static func text(_ target: ShellImportProbe.Target) -> String {
        switch target {
        case .cartridge(let system): return "cart:" + system
        default: return "\(target)"
        }
    }

    private static func target(_ text: String) -> ShellImportProbe.Target? {
        if text.hasPrefix("cart:") { return .cartridge(String(text.dropFirst(5))) }
        let all: [ShellImportProbe.Target] = [.ps1, .ps2, .psp, .gc, .wii, .wiiu, .nx, .x360, .xbox, .vita, .n3ds]
        return all.first { "\($0)" == text }
    }

    private static func text(_ problem: ShellImportProbe.Problem?) -> (String?, [String]?) {
        guard let problem else { return (nil, nil) }
        switch problem {
        case .missingTracks(let names): return ("missingTracks", names)
        case .otherConsole(let name): return ("otherConsole", [name])
        case .variant(let variant): return ("variant", [variant.rawValue])
        case .renamed(let target, let ext): return ("renamed", [text(target), ext])
        default: return ("\(problem)", nil)
        }
    }

    private static func problem(_ text: String?, _ detail: [String]?) -> ShellImportProbe.Problem? {
        switch text {
        case nil: return nil
        case "missingTracks": return .missingTracks(detail ?? [])
        case "otherConsole": return .otherConsole(detail?.first ?? "")
        case "variant": return (detail?.first).flatMap(ShellImportProbe.Variant.init(rawValue:)).map { .variant($0) } ?? .unknown
        case "renamed": return detail.flatMap { d in d.count == 2 ? target(d[0]).map { .renamed($0, d[1]) } : nil } ?? .unknown
        case "encrypted": return .encrypted
        case "truncated": return .truncated
        case "damaged": return .damaged
        case "firmware": return .firmware
        default: return .unknown
        }
    }
}
