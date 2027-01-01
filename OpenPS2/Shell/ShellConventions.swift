// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CryptoKit
import Foundation
import Security
import UIKit

struct ShellConventionFile: Sendable {
    let url: URL
    let inflate: (@Sendable (URL) -> Data?)?
}

struct ShellConventionPayload: @unchecked Sendable {
    var object: [String: Any]
    let count: Int
    var key: String? { object["key"] as? String }
    var title = ""
}

enum ShellUserConventions {
    static let maximumBytes = 2 << 20
    static let maximumTerms = 5000
    static let maximumFixes = 500

    static var folder: URL { NWStorage.documents.appendingPathComponent("Game Conventions", isDirectory: true) }
    private static var indexURL: URL? { ShellConventionStore.directory?.appendingPathComponent("user-index.json") }

    static func fileName(_ title: String) -> String {
        let banned = CharacterSet(charactersIn: "/\\:?%*|\"<>").union(.controlCharacters).union(.newlines)
        var name = String(String.UnicodeScalarView(title.unicodeScalars.map { banned.contains($0) ? " " : $0 }))
        name = name.trimmingCharacters(in: .whitespaces.union(CharacterSet(charactersIn: ".")))
        if name.isEmpty { name = "Game" }
        return String(name.prefix(120)) + ".json"
    }

    private static func index() -> [String: String] {
        guard let url = indexURL, let data = try? Data(contentsOf: url),
              let map = try? JSONSerialization.jsonObject(with: data) as? [String: String] else { return [:] }
        return map
    }

    private static func remember(_ key: String, _ name: String) {
        guard let url = indexURL else { return }
        var map = index()
        map[key] = name
        if let data = try? JSONSerialization.data(withJSONObject: map, options: [.sortedKeys]) { try? data.write(to: url, options: .atomic) }
    }

    static func url(key: String, title: String) -> URL {
        if let known = index()[key] {
            let url = folder.appendingPathComponent(known)
            if FileManager.default.fileExists(atPath: url.path) { return url }
        }
        return folder.appendingPathComponent(fileName(title))
    }

    static func read(key: String, title: String) -> (user: [String: Any]?, invalid: Bool) {
        let url = url(key: key, title: title)
        guard let size = (try? url.resourceValues(forKeys: [.fileSizeKey]))?.fileSize else { return (nil, false) }
        guard size <= maximumBytes, let data = try? Data(contentsOf: url),
              let root = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
              root["format"] as? String == "nwf-user-conventions", root["version"] as? Int == 1,
              let user = clean(root) else { return (nil, true) }
        remember(key, url.lastPathComponent)
        return (user, false)
    }

    enum Failure: String, Error { case tooLarge = "too-large", invalid, writeFailed = "write-failed" }

    static func write(key: String, title: String, user raw: [String: Any]) -> Result<[String: Any], Failure> {
        guard let user = clean(raw) else { return .failure(.invalid) }
        var file: [String: Any] = ["format": "nwf-user-conventions", "version": 1]
        for (k, v) in user { file[k] = v }
        guard let data = try? JSONSerialization.data(withJSONObject: file, options: [.prettyPrinted, .sortedKeys]) else { return .failure(.invalid) }
        guard data.count <= maximumBytes else { return .failure(.tooLarge) }
        var url = url(key: key, title: title)
        if FileManager.default.fileExists(atPath: url.path), read(key: key, title: title).invalid {
            let base = url.deletingPathExtension().lastPathComponent
            var n = 2
            repeat { url = folder.appendingPathComponent("\(base) (\(n)).json"); n += 1 } while FileManager.default.fileExists(atPath: url.path) && n < 100
        }
        do {
            try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            try data.write(to: url, options: .atomic)
        } catch { return .failure(.writeFailed) }
        remember(key, url.lastPathComponent)
        return .success(user)
    }

    static func ensureFile(key: String, title: String) -> URL? {
        let url = url(key: key, title: title)
        if FileManager.default.fileExists(atPath: url.path) { return url }
        if case .failure = write(key: key, title: title, user: [:]) { return nil }
        return self.url(key: key, title: title)
    }

    static func clean(_ raw: [String: Any]) -> [String: Any]? {
        let rawTerms = raw["terms"] as? [Any] ?? [], rawHide = raw["hide"] as? [Any] ?? [], rawFixes = raw["fixes"] as? [Any] ?? []
        guard rawTerms.count <= maximumTerms, rawHide.count <= maximumTerms, rawFixes.count <= maximumFixes else { return nil }
        var terms: [[String: Any]] = []
        for item in rawTerms {
            guard let t = item as? [String: Any], let w = t["w"] as? String, let r = t["r"] as? String,
                  !w.isEmpty, w.count <= 128, !r.isEmpty, r.count <= 256,
                  w.rangeOfCharacter(from: .controlCharacters) == nil,
                  r.range(of: #"^[\p{Hiragana}\p{Katakana}ー・A-Za-z0-9 ]+$"#, options: .regularExpression) != nil else { return nil }
            var out: [String: Any] = ["w": w, "r": r]
            if let kind = t["kind"] as? String, kind.count <= 24, kind.range(of: "^[a-z]+$", options: .regularExpression) != nil { out["kind"] = kind }
            if let g = t["g"] as? String, !g.isEmpty { guard g.count <= 4000 else { return nil }; out["g"] = g }
            terms.append(out)
        }
        var hide: [String] = []
        for item in rawHide {
            guard let w = item as? String, !w.isEmpty, w.count <= 128 else { return nil }
            hide.append(w)
        }
        var fixes: [[String: Any]] = []
        for item in rawFixes {
            guard let f = item as? [String: Any], let from = f["from"] as? String, let to = f["to"] as? String,
                  !from.isEmpty, from.count <= 8, from.count == to.count, from.utf16.count == to.utf16.count,
                  from.rangeOfCharacter(from: .whitespacesAndNewlines) == nil, to.rangeOfCharacter(from: .whitespacesAndNewlines) == nil else { return nil }
            var out: [String: Any] = ["from": from, "to": to]
            for side in ["before", "after"] {
                if let c = f[side] as? String, !c.isEmpty { guard c.count <= 8 else { return nil }; out[side] = c }
            }
            fixes.append(out)
        }
        return ["terms": terms, "hide": hide, "fixes": fixes]
    }
}

enum ShellConventionScope {
    static let maximumTerms = 300

    static func valid(_ scope: String) -> Bool {
        scope.range(of: #"^((ps1|ps2|psp|vita):[a-z]{4}[0-9]{5}|(title|3ds|wiiu):[0-9a-f]{16}|rom:[0-9a-f]{64}|(gc|wii):[0-9a-z]{6}|(x360|xbox):[0-9a-f]{8})$"#, options: .regularExpression) != nil
    }

    static func compact(_ raw: String) -> String? {
        var text = raw.lowercased().filter { $0 != "-" && $0 != " " && $0 != "_" }
        if text.hasPrefix("nx:") { text = "title:" + text.dropFirst(3) }
        return valid(text) ? text : nil
    }

    @MainActor
    static func resolve(_ session: (any ShellEmulatorSession)?, done: @escaping @MainActor (String?) -> Void) {
        guard let session else { done(nil); return }
        if session.console == .ps2 {
            done(compact("ps2:" + ARMSX2Bridge.currentDiscIdentity()))
            return
        }
        if let file = session.conventionsFile {
            let console = session.console
            DispatchQueue.global(qos: .utility).async {
                let scope = ShellConventionFiles.scope(file, console: console)
                DispatchQueue.main.async { MainActor.assumeIsolated { done(scope) } }
            }
            return
        }
        done(session.conventionsScope.flatMap(compact))
    }
}

enum ShellGzip {
    static func inflate(_ data: Data, limit: Int) -> Data? {
        let bytes = [UInt8](data)
        guard bytes.count > 18, bytes[0] == 0x1f, bytes[1] == 0x8b, bytes[2] == 8 else { return nil }
        let flags = bytes[3]
        var index = 10
        if flags & 4 != 0 {
            guard index + 2 <= bytes.count else { return nil }
            index += 2 + Int(bytes[index]) + (Int(bytes[index + 1]) << 8)
        }
        for bit: UInt8 in [8, 16] where flags & bit != 0 {
            while index < bytes.count, bytes[index] != 0 { index += 1 }
            index += 1
        }
        if flags & 2 != 0 { index += 2 }
        let end = bytes.count - 8
        guard index < end else { return nil }
        let size = Int(bytes[end + 4]) | Int(bytes[end + 5]) << 8 | Int(bytes[end + 6]) << 16 | Int(bytes[end + 7]) << 24
        guard size <= limit else { return nil }
        let body = NSData(bytes: Array(bytes[index..<end]), length: end - index)
        guard let out = try? body.decompressed(using: .zlib) as Data, out.count == size else { return nil }
        return out
    }

    static func unzip(_ data: Data, limit: Int) -> Data? {
        let b = [UInt8](data.prefix(64))
        guard b.count >= 30, b[0] == 0x50, b[1] == 0x4b, b[2] == 3, b[3] == 4 else { return nil }
        func le16(_ i: Int) -> Int { Int(b[i]) | Int(b[i + 1]) << 8 }
        func le32(_ i: Int) -> Int { le16(i) | le16(i + 2) << 16 }
        let flags = le16(6), method = le16(8), packed = le32(18), size = le32(22)
        guard flags & 8 == 0, size <= limit, packed > 0 || size == 0 else { return nil }
        let start = 30 + le16(26) + le16(28)
        guard start + packed <= data.count else { return nil }
        let body = data.subdata(in: data.startIndex + start..<data.startIndex + start + packed)
        switch method {
        case 0: return body.count == size ? body : nil
        case 8:
            guard let out = try? (body as NSData).decompressed(using: .zlib) as Data, out.count == size else { return nil }
            return out
        default: return nil
        }
    }
}

enum ShellConventionFiles {
    private static let limit = 64 << 20

    static func scope(_ file: ShellConventionFile, console: ShellConsole) -> String? {
        switch console {
        case .n3ds:
            return titleID(file.url).map { "3ds:" + $0 }
        case .gb, .gbc, .gba, .snes:
            return digest(file, snes: console == .snes).map { "rom:" + $0 }
        case .ps1:
            return discSerial(file.url).flatMap { ShellConventionScope.compact("ps1:" + $0) }
        default:
            return nil
        }
    }

    static func discSerial(_ url: URL) -> String? {
        var target = url
        if url.pathExtension.lowercased() == "cue", let cue = try? String(contentsOf: url, encoding: .utf8),
           let line = cue.split(whereSeparator: \.isNewline).first(where: { $0.uppercased().hasPrefix("FILE") }),
           let first = line.firstIndex(of: "\""), let last = line.lastIndex(of: "\""), first < last {
            target = url.deletingLastPathComponent().appendingPathComponent(String(line[line.index(after: first)..<last]))
        }
        guard let handle = try? FileHandle(forReadingFrom: target) else { return nil }
        defer { try? handle.close() }
        guard let head = try? handle.read(upToCount: 1 << 20) else { return nil }
        let text = String(decoding: head.map { $0 < 0x80 ? $0 : 0x20 }, as: UTF8.self)
        guard let range = text.range(of: #"BOOT\s*=\s*cdrom:\\?([A-Z]{4})[_-](\d{3})\.(\d{2})"#, options: .regularExpression) else { return nil }
        let found = String(text[range])
        guard let serial = found.range(of: #"[A-Z]{4}[_-]\d{3}\.\d{2}"#, options: .regularExpression) else { return nil }
        return found[serial].replacingOccurrences(of: "_", with: "").replacingOccurrences(of: "-", with: "").replacingOccurrences(of: ".", with: "")
    }

    static func titleID(_ url: URL) -> String? {
        guard let handle = try? FileHandle(forReadingFrom: url) else { return nil }
        defer { try? handle.close() }
        func read(_ offset: UInt64) -> [UInt8]? {
            guard (try? handle.seek(toOffset: offset)) != nil, let data = try? handle.read(upToCount: 0x200), data.count == 0x200 else { return nil }
            return [UInt8](data)
        }
        func word(_ b: [UInt8], _ at: Int) -> UInt64 { (0..<4).reduce(0) { $0 | UInt64(b[at + $1]) << UInt64(8 * $1) } }
        guard var header = read(0) else { return nil }
        if Array(header[0x100..<0x104]) == Array("NCSD".utf8) {
            let units = word(header, 0x120)
            guard units > 0, let inner = read(units * 0x200) else { return nil }
            header = inner
        }
        guard Array(header[0x100..<0x104]) == Array("NCCH".utf8) else { return nil }
        let id = word(header, 0x108) | word(header, 0x10c) << 32
        return id == 0 ? nil : String(format: "%016llx", id)
    }

    static func digest(_ file: ShellConventionFile, snes: Bool) -> String? {
        let attributes = try? FileManager.default.attributesOfItem(atPath: file.url.path)
        let size = (attributes?[.size] as? NSNumber)?.int64Value ?? -1
        let stamp = (attributes?[.modificationDate] as? Date)?.timeIntervalSince1970 ?? 0
        guard size > 0 else { return nil }
        let key = "\(file.url.path)|\(size)|\(Int64(stamp))|\(snes ? 1 : 0)"
        if let known = DigestCache.shared.value(key) { return known }
        let ext = file.url.pathExtension.lowercased()
        let result: String?
        if ext == "zip" || ext == "gz" {
            var inner: Data?
            if let load = file.inflate { inner = load(file.url) }
            if inner == nil, let data = try? Data(contentsOf: file.url, options: .mappedIfSafe) {
                inner = ext == "gz" ? ShellGzip.inflate(data, limit: limit) : ShellGzip.unzip(data, limit: limit)
            }
            result = inner.map { hash(memory: $0, snes: snes) }
        } else {
            result = hash(file: file.url, length: size, snes: snes)
        }
        if let result { DigestCache.shared.store(key, result) }
        return result
    }

    private static func skip(_ length: Int64, snes: Bool) -> Int { snes && length % 32768 == 512 ? 512 : 0 }

    private static func hash(memory data: Data, snes: Bool) -> String {
        let drop = skip(Int64(data.count), snes: snes)
        return hex(SHA256.hash(data: data.dropFirst(drop)))
    }

    private static func hash(file url: URL, length: Int64, snes: Bool) -> String? {
        guard let handle = try? FileHandle(forReadingFrom: url) else { return nil }
        defer { try? handle.close() }
        if (try? handle.seek(toOffset: UInt64(skip(length, snes: snes)))) == nil { return nil }
        var hasher = SHA256()
        while true {
            do {
                guard let chunk = try handle.read(upToCount: 1 << 20), !chunk.isEmpty else { break }
                hasher.update(data: chunk)
            } catch { return nil }
        }
        return hex(hasher.finalize())
    }

    private static func hex<D: Digest>(_ digest: D) -> String { digest.map { String(format: "%02x", $0) }.joined() }
}

private final class DigestCache: @unchecked Sendable {
    static let shared = DigestCache()
    private let lock = NSLock()
    private var values: [String: String]?
    private let limit = 200

    private var url: URL? { ShellConventionStore.directory?.appendingPathComponent("digests.json") }

    private func load() -> [String: String] {
        if let values { return values }
        let loaded = url.flatMap { try? Data(contentsOf: $0) }.flatMap { try? JSONDecoder().decode([String: String].self, from: $0) } ?? [:]
        values = loaded
        return loaded
    }

    func value(_ key: String) -> String? {
        lock.lock(); defer { lock.unlock() }
        return load()[key]
    }

    func store(_ key: String, _ digest: String) {
        lock.lock(); defer { lock.unlock() }
        var all = load()
        if all.count >= limit { all.removeAll() }
        all[key] = digest
        values = all
        if let url, let data = try? JSONEncoder().encode(all) { try? data.write(to: url, options: .atomic) }
    }
}

final class ShellConventionStore: @unchecked Sendable {
    static let shared = ShellConventionStore()

    private static let week: TimeInterval = 7 * 24 * 3600
    private static let pause: TimeInterval = 600
    private static let packLimit = 64 << 20
    private static let inflatedLimit = 256 << 20

    private struct State: Codable {
        var checked: TimeInterval
        var sha256: String
        var version: Int
    }

    private let lock = NSLock()
    private var running = false
    private var attempted: Date?
    private var titles: [String: Any]?
    private var ai: [String] = []
    private let session: URLSession

    private init() {
        let configuration = URLSessionConfiguration.ephemeral
        configuration.httpCookieStorage = nil
        configuration.httpShouldSetCookies = false
        configuration.urlCache = nil
        configuration.requestCachePolicy = .reloadIgnoringLocalAndRemoteCacheData
        configuration.timeoutIntervalForRequest = 30
        configuration.timeoutIntervalForResource = 180
        session = URLSession(configuration: configuration)
        NotificationCenter.default.addObserver(forName: UIApplication.didReceiveMemoryWarningNotification, object: nil, queue: nil) { [weak self] _ in
            self?.lock.lock()
            self?.titles = nil
            self?.lock.unlock()
        }
    }

    static var directory: URL? {
        guard var base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first else { return nil }
        base.appendPathComponent(developmentBase == nil ? "Conventions" : "Conventions-dev", isDirectory: true)
        try? FileManager.default.createDirectory(at: base, withIntermediateDirectories: true)
        var values = URLResourceValues()
        values.isExcludedFromBackup = true
        try? base.setResourceValues(values)
        return base
    }

    private static var developmentBase: URL? {
#if NW_TOOLS_DEV_IMPORT
        let arguments = ProcessInfo.processInfo.arguments
        guard let index = arguments.firstIndex(of: "--nw-conventions-base"), index + 1 < arguments.count else { return nil }
        let value = arguments[index + 1]
        if value.hasPrefix("/") { return URL(fileURLWithPath: value, isDirectory: true) }
        if let url = URL(string: value), url.scheme == "http", ["localhost", "127.0.0.1"].contains(url.host ?? "") { return url }
#endif
        return nil
    }

    private static var base: URL {
        developmentBase ?? URL(string: "https://www.nihongowayfinder.com/conventions/v1/")!
    }

    private var statePath: URL? { Self.directory?.appendingPathComponent("state.json") }
    private var packPath: URL? { Self.directory?.appendingPathComponent("pack.json") }

    private func readState() -> State? {
        statePath.flatMap { try? Data(contentsOf: $0) }.flatMap { try? JSONDecoder().decode(State.self, from: $0) }
    }

    private func writeState(_ state: State) {
        if let url = statePath, let data = try? JSONEncoder().encode(state) { try? data.write(to: url, options: .atomic) }
    }

    func refresh() {
        lock.lock()
        let hasPack = packPath.map { FileManager.default.fileExists(atPath: $0.path) } ?? false
        var due = !hasPack || Date().timeIntervalSince1970 - (readState()?.checked ?? 0) >= Self.week
        var wait = attempted.map { Date().timeIntervalSince($0) < Self.pause } ?? false
        if Self.developmentBase != nil { due = true; wait = false }
        guard !running, due, !wait else { lock.unlock(); return }
        running = true
        attempted = Date()
        lock.unlock()
        Task.detached(priority: .utility) { [self] in
            await check()
            finish()
        }
    }

    private func finish() { lock.lock(); running = false; lock.unlock() }

    private func snapshot() -> (state: State?, hasPack: Bool) {
        lock.lock(); defer { lock.unlock() }
        return (readState(), packPath.map { FileManager.default.fileExists(atPath: $0.path) } ?? false)
    }

    private func record(_ state: State) { lock.lock(); writeState(state); lock.unlock() }

    private func store(_ inflated: Data, _ state: State) {
        lock.lock(); defer { lock.unlock() }
        if let url = packPath, (try? inflated.write(to: url, options: .atomic)) != nil {
            writeState(state)
            titles = nil
        }
    }

    private func check() async {
        guard let manifest = await fetch(Self.base.appendingPathComponent("manifest.json")), manifest.count <= 65536,
              let root = try? JSONSerialization.jsonObject(with: manifest) as? [String: Any],
              let version = root["version"] as? Int,
              let all = (root["files"] as? [String: Any])?["all"] as? [String: Any],
              let bytes = all["bytes"] as? Int, bytes > 0, bytes <= Self.packLimit,
              let sha = (all["sha256"] as? String)?.lowercased(), sha.range(of: "^[0-9a-f]{64}$", options: .regularExpression) != nil else { return }
        let (state, hasPack) = snapshot()
        if let state, state.sha256 == sha, hasPack {
            record(State(checked: Date().timeIntervalSince1970, sha256: sha, version: version))
            return
        }
        guard let packed = await fetchFile(Self.base.appendingPathComponent("all.json.gz")), packed.count == bytes,
              hex(SHA256.hash(data: packed)) == sha,
              let inflated = ShellGzip.inflate(packed, limit: Self.inflatedLimit),
              let pack = try? JSONSerialization.jsonObject(with: inflated) as? [String: Any],
              pack["format"] as? String == "nwf-conventions", pack["version"] as? Int == 1, pack["titles"] is [String: Any] else {
#if NW_TOOLS_DEV_IMPORT
            ShellConventionLog.write("pack rejected")
#endif
            return
        }
        store(inflated, State(checked: Date().timeIntervalSince1970, sha256: sha, version: version))
#if NW_TOOLS_DEV_IMPORT
        ShellConventionLog.write("pack stored")
#endif
    }

    private func hex<D: Digest>(_ digest: D) -> String { digest.map { String(format: "%02x", $0) }.joined() }

    private func request(_ url: URL) -> URLRequest {
        var request = URLRequest(url: url)
        request.httpShouldHandleCookies = false
        request.cachePolicy = .reloadIgnoringLocalAndRemoteCacheData
        return request
    }

    private func fetch(_ url: URL) async -> Data? {
        guard let (data, response) = try? await session.data(for: request(url)) else { return nil }
        if let http = response as? HTTPURLResponse, http.statusCode != 200 { return nil }
        return data
    }

    private func fetchFile(_ url: URL) async -> Data? {
        guard let (file, response) = try? await session.download(for: request(url)) else { return nil }
        defer { try? FileManager.default.removeItem(at: file) }
        if let http = response as? HTTPURLResponse, http.statusCode != 200 { return nil }
        let size = (try? FileManager.default.attributesOfItem(atPath: file.path)[.size] as? NSNumber)?.intValue ?? 0
        guard size > 0, size <= Self.packLimit else { return nil }
        return try? Data(contentsOf: file)
    }

    func payload(scope: String, title: String) -> ShellConventionPayload? {
        guard var payload = payload(scope: scope) else { return nil }
        payload.title = title
        if let key = payload.key, let user = ShellUserConventions.read(key: key, title: title).user { payload.object["user"] = user }
        return payload
    }

    func payload(scope: String) -> ShellConventionPayload? {
        guard ShellConventionScope.valid(scope) else { return nil }
        let key = Self.privateKey(scope)
        lock.lock(); defer { lock.unlock() }
        if titles == nil,
           let url = packPath, let data = try? Data(contentsOf: url),
           let root = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
           let loaded = root["titles"] as? [String: Any] {
            titles = loaded
            ai = (root["ai"] as? [String] ?? []).filter { $0.count <= 12 }
        }
        let raw = (titles?[scope] as? [String: Any])?["terms"] as? [[String: Any]] ?? []
        let terms = raw.compactMap(Self.clean).prefix(ShellConventionScope.maximumTerms)
        guard !terms.isEmpty else { return ShellConventionPayload(object: ["key": key], count: 0) }
        return ShellConventionPayload(object: ["key": key, "ai": ai, "terms": Array(terms)], count: terms.count)
    }

    private static let secretKey = "nw.conventions.secret"

    private static var keychainQuery: [String: Any] {
        [kSecClass as String: kSecClassGenericPassword, kSecAttrService as String: secretKey, kSecAttrAccount as String: "v1"]
    }

    private static func secret() -> Data {
        var lookup = keychainQuery
        lookup[kSecReturnData as String] = true
        lookup[kSecMatchLimit as String] = kSecMatchLimitOne
        var found: CFTypeRef?
        if SecItemCopyMatching(lookup as CFDictionary, &found) == errSecSuccess, let data = found as? Data, data.count == 32 { return data }
        if let stored = UserDefaults.standard.data(forKey: secretKey), stored.count == 32 { return stored }
        let fresh = SymmetricKey(size: .bits256).withUnsafeBytes { Data($0) }
        var add = keychainQuery
        add[kSecValueData as String] = fresh
        add[kSecAttrAccessible as String] = kSecAttrAccessibleAfterFirstUnlock
        if SecItemAdd(add as CFDictionary, nil) != errSecSuccess { UserDefaults.standard.set(fresh, forKey: secretKey) }
        return fresh
    }

    static func privateKey(_ scope: String) -> String {
        let secret = secret()
        let code = HMAC<SHA256>.authenticationCode(for: Data(scope.utf8), using: SymmetricKey(data: secret))
        return Data(code).map { String(format: "%02x", $0) }.joined()
    }

    private static func clean(_ term: [String: Any]) -> [String: Any]? {
        guard let word = term["w"] as? String, !word.isEmpty, word.count <= 64 else { return nil }
        var out: [String: Any] = ["w": word]
        if let reading = term["r"] as? String, reading.count <= 64 { out["r"] = reading }
        if let kind = term["kind"] as? String, kind.count <= 24 { out["kind"] = kind }
        for key in ["g", "n"] {
            guard let map = term[key] as? [String: Any] else { continue }
            let text = map.compactMapValues { ($0 as? String).flatMap { $0.count <= 400 ? $0 : nil } }
            if !text.isEmpty { out[key] = text }
        }
        return out
    }
}

#if NW_TOOLS_DEV_IMPORT
enum ShellConventionLog {
    static func write(_ line: String) {
        NSLog("[conventions] %@", line)
        guard let docs = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first else { return }
        let url = docs.appendingPathComponent("conventions-dev.log")
        let data = Data((line + "\n").utf8)
        if let handle = try? FileHandle(forWritingTo: url) {
            defer { try? handle.close() }
            _ = try? handle.seekToEnd()
            try? handle.write(contentsOf: data)
        } else {
            try? data.write(to: url)
        }
    }
}
#endif
