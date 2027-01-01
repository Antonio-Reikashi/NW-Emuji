// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CryptoKit
import Foundation

enum ShellSaveFormat {
    static let name = "nihongo-games-wayfinder-saves"
    static let version = 1
    static let manifestName = "manifest.json"
    enum Engine {
        static let ps2 = "PS2Emuji-Core", psp = "PSPEmuji-Core", vita = "PSVEmuji-Core", n3ds = "3DSEmuji-Core", gcwii = "GCWiiEmuji-Core", nx = "NXEmuji-Core"
    }
    static func stamp(_ system: String) -> (engine: String, format: String?) {
        switch system {
        case "ps2": (Engine.ps2, StateFormat.ps2)
        case "psp": (Engine.psp, StateFormat.psp)
        case "vita": (Engine.vita, StateFormat.vita)
        case "3ds": (Engine.n3ds, StateFormat.n3ds)
        case "gc", "wii": (Engine.gcwii, StateFormat.gcwii)
        case "nx": (Engine.nx, StateFormat.nx)
        default: ("NW-Emuji-" + system, ShellNativeStateRevision.value)
        }
    }
    static let ownSystems: Set<String> = ["ps2", "psp", "vita", "3ds", "gc", "wii", "nx", "ps1", "gb", "gbc", "gba", "nds", "snes", "nes", "md", "sms", "gg",
                                          "pce", "sgx", "ws", "wsc", "msx", "msx2", "a26", "sg1000", "n64", "c64", "amiga", "cpc", "zx"]
    static let loadableKinds: Set<String> = ["state", "ps2-memcard", "psp-savedata", "vita-savedata", "3ds-save", "3ds-extdata", "gc-gci", "gc-memcard", "wii-nand-title", "nx-savedata", "nx-devicesave", "state-image", "cover-image"]

    static func timestamp(_ date: Date) -> String {
        let f = ISO8601DateFormatter()
        f.formatOptions = [.withInternetDateTime, .withFractionalSeconds]
        f.timeZone = TimeZone(identifier: "UTC")
        return f.string(from: date)
    }
}

extension ShellSaveFormat {
    enum StateFormat {
        static let ps2 = "p2s-9a590000"
        static let psp = "ppsspp-b915046"
        static let nx = "nxstate"
        static let gcwii = "dolphin-32a2b828"
        static var n3ds: String? {
            typealias Revision = @convention(c) () -> UnsafePointer<CChar>?
            guard let symbol = dlsym(UnsafeMutableRawPointer(bitPattern: -2), "NW3DSStateRevision") else { return nil }
            guard let text = unsafeBitCast(symbol, to: Revision.self)() else { return nil }
            let value = String(cString: text)
            return value.isEmpty ? nil : value
        }
        static var vita: String? {
            typealias Revision = @convention(c) () -> UnsafePointer<CChar>?
            guard let symbol = dlsym(UnsafeMutableRawPointer(bitPattern: -2), "NWOfficialVitaStateRevision") else { return nil }
            guard let text = unsafeBitCast(symbol, to: Revision.self)() else { return nil }
            let value = String(cString: text)
            return value.isEmpty ? nil : value
        }
        static func vitaCompatible(_ format: String) -> Bool {
            guard let current = vita else { return false }
            if format == current { return true }
            guard let ours = vitaFormat(current), let theirs = vitaFormat(format) else { return false }
            return ours.base == theirs.base && theirs.number >= 2 && theirs.number <= ours.number
        }
        static func vitaNumber(_ format: String) -> Int? {
            guard let ours = vita.flatMap(vitaFormat), let theirs = vitaFormat(format), theirs.base == ours.base else { return nil }
            return theirs.number
        }
        private static func vitaFormat(_ revision: String) -> (base: Substring, number: Int)? {
            let parts = revision.split(separator: "-")
            guard parts.count >= 3, parts[0] == "vita3k", parts[2].hasPrefix("nwvs"), let number = Int(parts[2].dropFirst(4)) else { return nil }
            return (parts[1], number)
        }
        static let ps2EmujiSuffix = "-emuji1"
        static let ps2Emuji = ps2 + ps2EmujiSuffix
        static func ps2Stamp(of file: URL) -> String {
            guard let handle = try? FileHandle(forReadingFrom: file) else { return ps2 }
            defer { try? handle.close() }
            guard let size = try? handle.seekToEnd(), (try? handle.seek(toOffset: size > 65536 ? size - 65536 : 0)) != nil,
                  let tail = try? handle.readToEnd(), let list = tail.range(of: Data([0x50, 0x4B, 1, 2])) else { return ps2 }
            return tail.range(of: Data("EmujiBios.bin".utf8), in: list.lowerBound..<tail.endIndex) != nil ? ps2Emuji : ps2
        }
        static func ps2Compatible(_ format: String) -> Bool {
            let core = format.hasSuffix(ps2EmujiSuffix) ? String(format.dropLast(ps2EmujiSuffix.count)) : format
            guard core.hasPrefix("p2s-"), let theirs = UInt32(core.dropFirst(4), radix: 16), let ours = UInt32(ps2.dropFirst(4), radix: 16) else { return false }
            return theirs >> 16 == ours >> 16 && theirs & 0xFFFF <= ours & 0xFFFF
        }
    }
}

enum ShellSaveError: Error, Equatable, CustomStringConvertible {
    case zip(ShellZipError)
    case otherFormat
    case newerVersion(Int)
    case invalid(String)
    case damaged(String)
    case io(String)
    case space(Int64)
    var description: String {
        switch self {
        case .zip(let error): return error.description
        case .otherFormat: return "not a saves export"
        case .newerVersion(let v): return "made by a newer app (version \(v))"
        case .invalid(let why): return "invalid export: \(why)"
        case .damaged(let what): return "damaged entry: \(what)"
        case .io(let what): return "I/O: \(what)"
        case .space(let bytes): return "\(bytes) bytes needed"
        }
    }
}

struct ShellSaveIdentity: Hashable {
    let kind: String
    let value: String
    var rank: Int { kind == "serial" ? 0 : kind == "fp1" ? 1 : kind == "sha256" ? 2 : 3 }
}

enum ShellSaveMatch {
    static func find<Game>(_ ids: [ShellSaveIdentity], in library: [Game], ids libraryIDs: (Game) -> [ShellSaveIdentity]) -> (game: Game, kind: String)? {
        var seen: [String] = []
        for id in ids where !seen.contains(id.kind) { seen.append(id.kind) }
        let kinds = seen.enumerated().sorted { (ShellSaveIdentity(kind: $0.element, value: "").rank, $0.offset) < (ShellSaveIdentity(kind: $1.element, value: "").rank, $1.offset) }.map(\.element)
        for kind in kinds {
            let wanted = Set(ids.filter { $0.kind == kind }.map { normalized(kind, $0.value) })
            if let game = library.first(where: { libraryIDs($0).contains { $0.kind == kind && wanted.contains(normalized(kind, $0.value)) } }) {
                return (game, kind)
            }
        }
        return nil
    }
    private static func normalized(_ kind: String, _ value: String) -> String {
        kind == "fp1" || kind == "sha256" ? value.lowercased() : value
    }
}

enum ShellSaveFingerprint {
    static let window: UInt64 = 1 << 20

    static func fp1(_ file: URL) throws -> String { try fp1(parts: [file]) }

    static func fp1(parts: [URL]) throws -> String {
        var sizes: [UInt64] = []
        for part in parts {
            let values = try? part.resourceValues(forKeys: [.fileSizeKey, .isRegularFileKey])
            guard values?.isRegularFile == true, let size = values?.fileSize else { throw ShellSaveError.io("size of \(part.lastPathComponent)") }
            sizes.append(UInt64(size))
        }
        let total = sizes.reduce(0, +)
        var sha = SHA256()
        withUnsafeBytes(of: total.littleEndian) { sha.update(bufferPointer: $0) }
        try feed(parts, sizes, from: 0, count: min(window, total), into: &sha)
        let tail = min(window, total)
        try feed(parts, sizes, from: total - tail, count: tail, into: &sha)
        return sha.finalize().shellHex
    }

    private static func feed(_ parts: [URL], _ sizes: [UInt64], from offset: UInt64, count: UInt64, into sha: inout SHA256) throws {
        var position: UInt64 = 0, left = count, start = offset
        for (part, size) in zip(parts, sizes) {
            defer { position += size }
            guard left > 0 else { break }
            guard start < position + size else { continue }
            let local = start - position
            let n = min(size - local, left)
            let input = try ShellFileInput(url: part)
            do {
                try input.stream(at: local, count: n, chunk: 1 << 18) { piece in sha.update(data: piece) }
            } catch { throw ShellSaveError.io("read \(part.lastPathComponent)") }
            left -= n; start += n
        }
    }

    static func folderFiles(_ root: URL) -> [URL] {
        var found: [(key: [UInt8], url: URL)] = []
        func walk(_ folder: URL, _ prefix: String) {
            guard let names = try? FileManager.default.contentsOfDirectory(atPath: folder.path) else { return }
            for name in names {
                let url = folder.appendingPathComponent(name)
                guard let values = try? url.resourceValues(forKeys: [.isSymbolicLinkKey, .isRegularFileKey, .isDirectoryKey]) else { continue }
                if values.isSymbolicLink == true { continue }
                let relative = prefix.isEmpty ? name : prefix + "/" + name
                if values.isRegularFile == true { found.append((Array(relative.utf8), url)) }
                else if values.isDirectory == true { walk(url, relative) }
            }
        }
        walk(root, "")
        return found.sorted { $0.key.lexicographicallyPrecedes($1.key) }.map(\.url)
    }
}

struct ShellSaveGameRecord: @unchecked Sendable {
    var raw: [String: Any]
    var folder: String { raw["folder"] as? String ?? "" }
    var title: String { raw["title"] as? String ?? "" }
    var system: String { raw["system"] as? String ?? "" }
    var ids: [ShellSaveIdentity] {
        (raw["ids"] as? [[String: Any]] ?? []).compactMap { id in
            guard let kind = id["kind"] as? String, let value = id["value"] as? String else { return nil }
            return ShellSaveIdentity(kind: kind, value: value)
        }
    }
}

struct ShellSaveFileRecord: @unchecked Sendable {
    var raw: [String: Any]
    var path: String { raw["path"] as? String ?? "" }
    var game: String { raw["game"] as? String ?? "" }
    var kind: String { raw["kind"] as? String ?? "" }
    var size: UInt64 { (raw["size"] as? NSNumber)?.uint64Value ?? 0 }
    var sha256: String { raw["sha256"] as? String ?? "" }
    var engine: String? { raw["engine"] as? String }
    var stateFormat: String? { raw["stateFormat"] as? String }
    var slot: Int? { (raw["slot"] as? NSNumber).flatMap { CFGetTypeID($0) == CFBooleanGetTypeID() || CFNumberIsFloatType($0) ? nil : $0.intValue } }
    var scan: String? { raw["scan"] as? String }
    var relativePath: String { path.hasPrefix(game + "/") ? String(path.dropFirst(game.count + 1)) : path }
    func moved(to folder: String) -> ShellSaveFileRecord {
        var copy = raw
        copy["game"] = folder
        copy["path"] = folder + "/" + relativePath
        return ShellSaveFileRecord(raw: copy)
    }
}

struct ShellSaveManifest: @unchecked Sendable {
    var raw: [String: Any]
    var games: [ShellSaveGameRecord]
    var files: [ShellSaveFileRecord]
    var version: Int { (raw["version"] as? NSNumber)?.intValue ?? 0 }
    var appName: String { (raw["app"] as? [String: Any])?["name"] as? String ?? "" }
    var scans: String { raw["scans"] as? String ?? "none" }

    static func isHex64(_ s: String) -> Bool { s.utf8.count == 64 && s.utf8.allSatisfy { ($0 >= 48 && $0 <= 57) || ($0 >= 97 && $0 <= 102) } }
    static func isGameFolder(_ s: String) -> Bool {
        guard s.hasPrefix("games/") else { return false }
        let digits = s.dropFirst(6)
        return (4...6).contains(digits.count) && digits.allSatisfy { $0 >= "0" && $0 <= "9" }
    }
    static func isScanID(_ s: String) -> Bool {
        guard s.hasPrefix("scan-") else { return false }
        let parts = s.dropFirst(5).split(separator: "-", omittingEmptySubsequences: false)
        func ok(_ p: Substring, _ r: ClosedRange<Int>) -> Bool { r.contains(p.count) && p.allSatisfy { ($0 >= "a" && $0 <= "z") || ($0 >= "0" && $0 <= "9") } }
        return parts.count == 2 && ok(parts[0], 1...16) && ok(parts[1], 4...16)
    }

    static func parse(_ data: Data) throws -> ShellSaveManifest {
        guard let object = try? JSONSerialization.jsonObject(with: data), let raw = object as? [String: Any] else { throw ShellSaveError.invalid("manifest is not a JSON object") }
        guard raw["format"] as? String == ShellSaveFormat.name else { throw ShellSaveError.otherFormat }
        guard let number = raw["version"] as? NSNumber, !CFNumberIsFloatType(number) || number.doubleValue == number.doubleValue.rounded() else { throw ShellSaveError.invalid("version") }
        let version = number.intValue
        if version > ShellSaveFormat.version { throw ShellSaveError.newerVersion(version) }
        guard version >= 1 else { throw ShellSaveError.invalid("version") }
        guard let gameObjects = raw["games"] as? [[String: Any]], let fileObjects = raw["files"] as? [[String: Any]] else { throw ShellSaveError.invalid("games or files missing") }
        let games = gameObjects.map(ShellSaveGameRecord.init(raw:))
        var folders = Set<String>()
        for game in games {
            guard isGameFolder(game.folder), folders.insert(game.folder).inserted else { throw ShellSaveError.invalid("game folder \(game.folder)") }
            guard !game.ids.isEmpty, game.ids.allSatisfy({ !$0.kind.isEmpty && !$0.value.isEmpty }),
                  (game.raw["ids"] as? [Any])?.count == game.ids.count else { throw ShellSaveError.invalid("identities of \(game.folder)") }
            guard !game.system.isEmpty else { throw ShellSaveError.invalid("console of \(game.folder)") }
        }
        let files = fileObjects.map(ShellSaveFileRecord.init(raw:))
        var paths = Set<String>()
        for file in files {
            guard ShellSaveNames.isValidEntryName(file.path), file.path != ShellSaveFormat.manifestName, paths.insert(file.path).inserted else { throw ShellSaveError.invalid("file path \(file.path)") }
            guard folders.contains(file.game), file.path.hasPrefix(file.game + "/"), file.path.count > file.game.count + 1 else { throw ShellSaveError.invalid("\(file.path) is outside its game folder") }
            guard !file.kind.isEmpty, file.raw["size"] is NSNumber, isHex64(file.sha256) else { throw ShellSaveError.invalid("fields of \(file.path)") }
            switch file.kind {
            case "state":
                guard file.engine?.isEmpty == false, file.stateFormat != nil else { throw ShellSaveError.invalid("state fields of \(file.path)") }
            case "scan":
                let name = (file.relativePath as NSString)
                guard name.deletingLastPathComponent == "scans", name.pathExtension == "json", isScanID((name.lastPathComponent as NSString).deletingPathExtension) else { throw ShellSaveError.invalid("scan path \(file.path)") }
            case "scan-image":
                let name = (file.relativePath as NSString)
                guard name.deletingLastPathComponent == "scans", ["webp", "png", "jpg"].contains(name.pathExtension),
                      let scan = file.scan, scan == (name.lastPathComponent as NSString).deletingPathExtension else { throw ShellSaveError.invalid("scan picture \(file.path)") }
            default: break
            }
        }
        return ShellSaveManifest(raw: raw, games: games, files: files)
    }

    func json() throws -> Data {
        var object = raw
        object["games"] = games.map(\.raw)
        object["files"] = files.map(\.raw)
        return try ShellJSON.data(object, options: [.sortedKeys, .withoutEscapingSlashes, .prettyPrinted])
    }
}

struct ShellSaveVerified: @unchecked Sendable {
    let url: URL
    let manifest: ShellSaveManifest
    let entries: [String: ShellZipReader.Entry]
    let scanRecords: [String: Data]

    static func verify(_ url: URL, progress: ((UInt64, UInt64) -> Void)? = nil) throws -> ShellSaveVerified {
        let reader: ShellZipReader
        do { reader = try ShellZipReader(url: url) } catch let error as ShellZipError { throw ShellSaveError.zip(error) }
        var byName: [String: ShellZipReader.Entry] = [:]
        for entry in reader.entries {
            if entry.isDirectory && entry.size == 0 { continue }
            guard byName[entry.name] == nil else { throw ShellSaveError.invalid("\(entry.name) appears twice") }
            byName[entry.name] = entry
        }
        guard let manifestEntry = byName[ShellSaveFormat.manifestName] else { throw ShellSaveError.otherFormat }
        let manifestData: Data
        do { manifestData = try reader.data(manifestEntry, limit: 64 << 20) } catch let error as ShellZipError { throw ShellSaveError.zip(error) }
        let manifest = try ShellSaveManifest.parse(manifestData)
        let listed = Set(manifest.files.map(\.path))
        for name in byName.keys where name != ShellSaveFormat.manifestName && !listed.contains(name) { throw ShellSaveError.invalid("\(name) is not listed") }
        for path in listed where byName[path] == nil { throw ShellSaveError.invalid("\(path) is missing") }
        let total = manifest.files.reduce(UInt64(0)) { $0 + $1.size }
        var done: UInt64 = 0
        var records: [String: Data] = [:]
        for file in manifest.files {
            let entry = byName[file.path]!
            guard entry.size == file.size else { throw ShellSaveError.damaged(file.path) }
            var sha = SHA256()
            var small = file.kind == "scan" ? Data() : nil
            do {
                try reader.read(entry) { piece in
                    sha.update(bufferPointer: piece)
                    if small != nil { guard small!.count + piece.count <= 1 << 20 else { throw ShellZipError.corrupt("scan record too large") }; small!.append(contentsOf: piece) }
                }
            } catch let error as ShellZipError { throw error == .corrupt("scan record too large") ? ShellSaveError.invalid("\(file.path) is too large") : ShellSaveError.damaged(file.path) }
            guard sha.finalize().shellHex == file.sha256 else { throw ShellSaveError.damaged(file.path) }
            if let small { records[file.path] = small }
            done += file.size
            progress?(done, total)
        }
        let pictures = Dictionary(grouping: manifest.files.filter { $0.kind == "scan-image" }) { "\($0.game)/\($0.scan ?? "")" }
        let scans = Set(manifest.files.filter { $0.kind == "scan" }.map { "\($0.game)/\((($0.relativePath as NSString).lastPathComponent as NSString).deletingPathExtension)" })
        for key in pictures.keys where !scans.contains(key) { throw ShellSaveError.invalid("picture without its scan: \(key)") }
        for (key, list) in pictures where list.count > 1 { throw ShellSaveError.invalid("\(key) has several pictures") }
        for file in manifest.files where file.kind == "scan" {
            guard let data = records[file.path], let json = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any] else { throw ShellSaveError.invalid("scan record \(file.path)") }
            let id = ((file.relativePath as NSString).lastPathComponent as NSString).deletingPathExtension
            guard json["id"] as? String == id else { throw ShellSaveError.invalid("scan id of \(file.path)") }
            let image = json["image"] as? String ?? "none"
            let hasPicture = pictures["\(file.game)/\(id)"] != nil
            if image != "none" && !hasPicture { throw ShellSaveError.invalid("scan without its picture: \(file.path)") }
            if image == "none" && hasPicture { throw ShellSaveError.invalid("picture of a scan without picture: \(file.path)") }
        }
        return ShellSaveVerified(url: url, manifest: manifest, entries: byName, scanRecords: records)
    }
}

enum ShellSaveHeaders {
    static func read(_ url: URL, _ offset: UInt64, _ count: Int) -> Data? {
        guard let input = try? ShellFileInput(url: url) else { return nil }
        return try? input.read(at: offset, count: count)
    }
    static func ascii(_ data: Data) -> String? {
        let text = String(decoding: data, as: UTF8.self)
        return text.count == data.count && text.allSatisfy({ ($0 >= "A" && $0 <= "Z") || ($0 >= "0" && $0 <= "9") }) ? text : nil
    }
    private static func le64(_ d: Data, _ o: Int) -> UInt64 { (0..<8).reduce(UInt64(0)) { $0 | UInt64(d[d.startIndex + o + $1]) << (8 * UInt64($1)) } }
    private static func le32(_ d: Data, _ o: Int) -> UInt32 { (0..<4).reduce(UInt32(0)) { $0 | UInt32(d[d.startIndex + o + $1]) << (8 * UInt32($1)) } }

    static func gameID(_ url: URL) -> String? {
        guard let head = read(url, 0, 16) else { return nil }
        let magic = String(decoding: head.prefix(4), as: UTF8.self)
        var offset: UInt64 = 0
        if magic == "RVZ\u{1}" || magic == "WIA\u{1}" { offset = 0x58 }
        else if magic == "CISO" { offset = 0x8000 }
        else if head.prefix(4) == Data([0xB1, 0x0B, 0xC0, 0x01]) { return nil }
        return read(url, offset, 6).flatMap(ascii)
    }

    private static func ncch(_ url: URL) -> UInt64? {
        guard let head = read(url, 0x100, 0x30) else { return nil }
        let magic = String(decoding: head.prefix(4), as: UTF8.self)
        if magic == "NCCH" { return 0 }
        guard magic == "NCSD" else { return nil }
        let offset = UInt64(le32(head, 0x20)) * 0x200
        return offset > 0 && read(url, offset + 0x100, 4) == Data("NCCH".utf8) ? offset : nil
    }
    static func titleID(_ url: URL) -> String? {
        guard let head = read(url, 0x100, 0x20) else { return nil }
        let magic = String(decoding: head.prefix(4), as: UTF8.self)
        let field: Int
        if magic == "NCSD" { field = 0x08 } else if magic == "NCCH" { field = 0x18 } else { return nil }
        let value = le64(head, field)
        return value == 0 ? nil : String(format: "%016llX", value)
    }
    static func extdataID(_ url: URL) -> UInt64? {
        guard let base = ncch(url), let header = read(url, base + 0x100, 0x100) else { return nil }
        let exheaderSize = le32(header, 0x80)
        let flags7 = header[header.startIndex + 0x8F]
        guard exheaderSize >= 0x400, flags7 & 0x04 != 0, let storage = read(url, base + 0x200 + 0x230, 0x20) else { return nil }
        let otherAttributes = storage[storage.startIndex + 0x1F]
        let id = le64(storage, 0)
        return otherAttributes & 0x02 == 0 && id != 0 ? id : nil
    }
    static func derivedExtdataID(_ titleID: String) -> UInt64? {
        guard let low = UInt32(titleID.suffix(8), radix: 16) else { return nil }
        return UInt64((low >> 8) & 0xFFFFF)
    }
}

enum ShellScanText {
    static func normalized(_ text: String) -> String {
        let nfkc = text.precomposedStringWithCompatibilityMapping
        return nfkc.split(whereSeparator: { $0.isWhitespace }).joined(separator: " ")
    }
    static func distance(_ a: String?, _ b: String?) -> Int? {
        guard let a, let b, a.count == 16, b.count == 16, let x = UInt64(a, radix: 16), let y = UInt64(b, radix: 16) else { return nil }
        return (x ^ y).nonzeroBitCount
    }
    static func prefixUTF16(_ text: String, _ limit: Int) -> String {
        guard text.utf16.count > limit else { return text }
        var result = ""
        var used = 0
        for character in text {
            let n = character.utf16.count
            if used + n > limit { break }
            result.append(character); used += n
        }
        return result
    }
}

enum ShellNativeStateRevision {
    static let value = "ios-arm64-collection-v1-ea667ad-f4d3238-0b92893"
}

enum ShellJSON {
    static func finite(_ value: Any) -> Any {
        switch value {
        case let number as NSNumber where CFNumberIsFloatType(number):
            return number.doubleValue.isFinite ? number : NSNumber(value: 0)
        case let dictionary as [String: Any]:
            return dictionary.mapValues(finite)
        case let array as [Any]:
            return array.map(finite)
        default:
            return value
        }
    }

    static func data(_ object: Any, options: JSONSerialization.WritingOptions = []) throws -> Data {
        try JSONSerialization.data(withJSONObject: finite(object), options: options)
    }
}
