// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

final class NWTransfer: @unchecked Sendable {
#if NW_SIDELOAD_JIT
    static var group: String { NWSideloadAppGroup() ?? "" }
#else
    static let group = "group.com.reikashiway.nwemuji"
#endif
    static let storeBundle = "com.reikashiway.nwemuji"

    struct Item: Codable {
        var path: String
        var bytes: Int64
        var files: Int
        var sent = false
        var adopted = false
        var result: String?
    }
    struct Kept: Codable {
        var path: String
        var reason: String
    }
    enum State: String, Codable { case sending, sent, adopting, done }
    struct Journal: Codable {
        var version = 1
        var from: String
        var to: String
        var fromHome: String
        var started: String
        var state: State
        var items: [Item]
        var kept: [Kept]
        var preferences = false
        var finished: String?
        var rewritten: [String] = []
        var notes: [String] = []
    }
    enum Failure: Error, Equatable { case noGroup, busy, noSpace, nothingToMove, failed(String) }

    struct Places {
        var home: URL
        var group: URL
        var bundle: String

        static var current: Places? {
            guard let group = FileManager.default.containerURL(forSecurityApplicationGroupIdentifier: NWTransfer.group),
                  let bundle = Bundle.main.bundleIdentifier else { return nil }
            let home = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0].deletingLastPathComponent()
            return Places(home: home.standardizedFileURL, group: group.standardizedFileURL, bundle: bundle)
        }
    }

    static let minimumFree: Int64 = 200 * 1_048_576

    let places: Places
    private let fm = FileManager.default
    var stopAfter: Int?

    init(_ places: Places) { self.places = places }

    var folder: URL { places.group.appendingPathComponent("Transfer", isDirectory: true) }
    var payload: URL { folder.appendingPathComponent("Payload", isDirectory: true) }
    var journalURL: URL { folder.appendingPathComponent("journal.json") }
    var preferencesURL: URL { folder.appendingPathComponent("Preferences.plist") }

    func journal() -> Journal? {
        (try? Data(contentsOf: journalURL)).flatMap { try? JSONDecoder().decode(Journal.self, from: $0) }
    }
    private func save(_ journal: Journal) {
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
        try? fm.createDirectory(at: folder, withIntermediateDirectories: true)
        try? encoder.encode(journal).write(to: journalURL, options: .atomic)
    }

    static let split: [String] = [
        "Documents", "Documents/Games", "Documents/Games/*",
        "Library/Application Support", "Library/Application Support/Engines",
        "Library/Application Support/Engines/Vita", "Library/Application Support/Engines/Vita/vita",
        "Library/Application Support/Engines/Vita/vita/ux0", "Library/Application Support/Engines/Vita/vita/ux0/app",
    ]
    static let own: Set<String> = [
        "Documents/Inbox", "Documents/.Trash",
        "Library/Application Support/StorageLayout", "Library/Application Support/Diagnostics",
    ]
#if NW_NOSWITCH
    static let caches: [String] = []
#else
    static let caches = ["Library/Caches/Switch"]
#endif

    private static func splits(_ path: String) -> Bool {
        split.contains { pattern in
            pattern.hasSuffix("/*") ? path.hasPrefix(String(pattern.dropLast())) && !path.dropFirst(pattern.count - 1).contains("/") : pattern == path
        }
    }

    func plan(keep: (URL, String) -> String?) -> (items: [Item], kept: [Kept]) {
        var items: [Item] = [], kept: [Kept] = []
        func walk(_ path: String) {
            let url = places.home.appendingPathComponent(path)
            for name in ((try? fm.contentsOfDirectory(atPath: url.path)) ?? []).sorted() {
                let child = path + "/" + name
                if Self.own.contains(child) { continue }
                if path == "Documents/Games/PSV", child.hasSuffix(".txt") { continue }
                if path.hasSuffix("/vita/ux0/app"), isLink(places.home.appendingPathComponent(child)) { continue }
                if Self.splits(child), isDirectory(places.home.appendingPathComponent(child)), !isLink(places.home.appendingPathComponent(child)) {
                    walk(child); continue
                }
                let item = places.home.appendingPathComponent(child)
                if let reason = keep(item, child) { kept.append(Kept(path: child, reason: reason)); continue }
                let (bytes, files) = size(item)
                items.append(Item(path: child, bytes: bytes, files: files))
            }
        }
        walk("Documents")
        walk("Library/Application Support")
        for path in Self.caches where exists(places.home.appendingPathComponent(path)) {
            let (bytes, files) = size(places.home.appendingPathComponent(path))
            items.append(Item(path: path, bytes: bytes, files: files))
        }
        return (items, kept)
    }

    func send(to: String, keep: (URL, String) -> String?, preferences: Data?) throws -> Journal {
        if var journal = journal() {
            guard journal.state == .sending, journal.from == places.bundle else { throw Failure.busy }
            return try finishSending(&journal, preferences: preferences)
        }
        guard free() >= Self.minimumFree else { throw Failure.noSpace }
        let (items, kept) = plan(keep: keep)
        guard !items.isEmpty else { throw Failure.nothingToMove }
        var journal = Journal(from: places.bundle, to: to, fromHome: places.home.path, started: Self.now(), state: .sending,
                              items: items, kept: kept)
        try? fm.createDirectory(at: payload, withIntermediateDirectories: true)
        save(journal)
        return try finishSending(&journal, preferences: preferences)
    }

    private func finishSending(_ journal: inout Journal, preferences: Data?) throws -> Journal {
        for index in journal.items.indices where !journal.items[index].sent {
            let path = journal.items[index].path
            let from = places.home.appendingPathComponent(path), to = payload.appendingPathComponent(path)
            if !exists(from) {
                journal.items[index].result = exists(to) ? "sent" : "missing"
            } else if exists(to) {
                journal.items[index].result = "sent"
            } else {
                journal.items[index].result = move(from, to) ? "sent" : "failed: errno \(errno)"
            }
            journal.items[index].sent = true
            save(journal)
        }
        if !journal.preferences {
            try? preferences?.write(to: preferencesURL, options: .atomic)
            journal.preferences = true
        }
        journal.state = .sent
        save(journal)
        return journal
    }

    @discardableResult
    func adopt(applyPreferences: ([String: Any]) -> Void) -> Journal? {
        guard var journal = journal(), journal.to == places.bundle, journal.state == .sent || journal.state == .adopting else { return nil }
        journal.state = .adopting
        save(journal)
        for index in journal.items.indices where !journal.items[index].adopted {
            let item = journal.items[index]
            guard item.result == "sent" else { journal.items[index].adopted = true; save(journal); continue }
            let from = payload.appendingPathComponent(item.path), to = places.home.appendingPathComponent(item.path)
            if exists(from) || isLink(from) {
                journal.items[index].result = place(from, at: to, notes: &journal.notes)
            } else {
                journal.items[index].result = exists(to) ? "adopted" : "missing"
            }
            journal.items[index].adopted = true
            save(journal)
        }
        if journal.preferences, let data = try? Data(contentsOf: preferencesURL),
           let values = try? PropertyListSerialization.propertyList(from: data, format: nil) as? [String: Any] {
            applyPreferences(rewrite(values, from: journal.fromHome) as? [String: Any] ?? values)
            try? fm.removeItem(at: preferencesURL)
        }
        journal.rewritten = rewriteSettings(from: journal.fromHome)
        removeEmptyFolders(payload)
        journal.state = .done
        journal.finished = Self.now()
        save(journal)
        let record = folder.appendingPathComponent("done-\(Self.stamp()).json")
        try? fm.moveItem(at: journalURL, to: record)
        writeSummary(journal)
        return journal
    }

    private func place(_ from: URL, at to: URL, notes: inout [String]) -> String {
        if isLink(from) {
            if isLink(to) || exists(to) {
                unlink(from.path)
                return "adopted"
            }
            return move(from, to) ? "adopted" : "failed: errno \(errno)"
        }
        guard exists(to) || isLink(to) else { return move(from, to) ? "adopted" : "failed: errno \(errno)" }
        let target = isLink(to) ? to.resolvingSymlinksInPath() : to
        if isDirectory(from), isDirectory(target) {
            for name in ((try? fm.contentsOfDirectory(atPath: from.path)) ?? []).sorted() {
                let result = place(from.appendingPathComponent(name), at: target.appendingPathComponent(name), notes: &notes)
                if result.hasPrefix("failed") { notes.append(relative(target.appendingPathComponent(name)) + ": " + result) }
            }
            rmdir(from.path)
            return "merged"
        }
        if sameContents(from, to) {
            unlink(from.path)
            return "adopted, same as here"
        }
        let aside = freeName(to, label: "before transfer")
        guard move(to, aside) else { return "failed: errno \(errno)" }
        notes.append(relative(to) + " → " + relative(aside))
        return move(from, to) ? "adopted, earlier kept" : "failed: errno \(errno)"
    }

    private func rewriteSettings(from: String) -> [String] {
        let engines = places.home.appendingPathComponent("Library/Application Support/Engines")
        let types: Set<String> = ["ini", "json", "yml", "yaml", "cfg", "xml", "txt", "conf", "toml"]
        var changed: [String] = []
        guard let files = fm.enumerator(at: engines, includingPropertiesForKeys: [.isRegularFileKey, .fileSizeKey, .isSymbolicLinkKey],
                                        options: [], errorHandler: nil) else { return [] }
        for case let file as URL in files {
            guard let values = try? file.resourceValues(forKeys: [.isRegularFileKey, .fileSizeKey, .isSymbolicLinkKey]) else { continue }
            if values.isSymbolicLink == true { files.skipDescendants(); continue }
            guard values.isRegularFile == true, (values.fileSize ?? 0) < 4 << 20, types.contains(file.pathExtension.lowercased()),
                  let text = try? String(contentsOf: file, encoding: .utf8) else { continue }
            let rewritten = rewrite(text, from: from) as? String ?? text
            if rewritten != text, (try? rewritten.write(to: file, atomically: true, encoding: .utf8)) != nil {
                changed.append(relative(file))
            }
        }
        return changed
    }

    private func rewrite(_ value: Any, from: String) -> Any {
        switch value {
        case let text as String:
            var result = text
            let mine = places.home.path
            for old in Self.variants(from) where result.contains(old) {
                result = result.replacingOccurrences(of: old, with: mine)
            }
            return result
        case let list as [Any]: return list.map { rewrite($0, from: from) }
        case let map as [String: Any]: return map.mapValues { rewrite($0, from: from) }
        default: return value
        }
    }
    private static func variants(_ path: String) -> [String] {
        let bare = path.hasPrefix("/private/") ? String(path.dropFirst("/private".count)) : path
        return ["/private" + bare, bare]
    }

    private func writeSummary(_ journal: Journal) {
        let documents = places.home.appendingPathComponent("Documents", isDirectory: true)
        var lines = ["NW-Emuji transfer from \(journal.from), started \(journal.started), finished \(journal.finished ?? "")", ""]
        let moved = journal.items.filter { ($0.result ?? "").hasPrefix("adopted") || $0.result == "merged" }
        lines.append("Moved: \(moved.count) items, \(moved.reduce(0) { $0 + $1.files }) files, " +
                     ByteCountFormatter.string(fromByteCount: moved.reduce(0) { $0 + $1.bytes }, countStyle: .file))
        for item in journal.items { lines.append("  \(item.result ?? "-")  \(item.path)") }
        if !journal.kept.isEmpty {
            lines.append("")
            lines.append("Stayed in the other app:")
            for kept in journal.kept { lines.append("  \(kept.path) (\(kept.reason))") }
        }
        if !journal.notes.isEmpty {
            lines.append("")
            lines.append("Notes:")
            for note in journal.notes { lines.append("  " + note) }
        }
        if !journal.rewritten.isEmpty {
            lines.append("")
            lines.append("Settings rewritten for this app:")
            for path in journal.rewritten { lines.append("  " + path) }
        }
        try? fm.createDirectory(at: documents, withIntermediateDirectories: true)
        try? (lines.joined(separator: "\n") + "\n").write(to: documents.appendingPathComponent("Transfer \(Self.stamp()).txt"),
                                                        atomically: true, encoding: .utf8)
    }

    private func move(_ from: URL, _ to: URL) -> Bool {
        try? fm.createDirectory(at: to.deletingLastPathComponent(), withIntermediateDirectories: true)
        let ok = Foundation.rename(from.path, to.path) == 0
        if ok, let remaining = stopAfter {
            if remaining <= 1 { kill(getpid(), SIGKILL) }
            stopAfter = remaining - 1
        }
        return ok
    }
    private func sameContents(_ a: URL, _ b: URL) -> Bool {
        var x = stat(), y = stat()
        guard lstat(a.path, &x) == 0, lstat(b.path, &y) == 0, (x.st_mode & S_IFMT) == S_IFREG, (y.st_mode & S_IFMT) == S_IFREG,
              x.st_size == y.st_size, let one = FileHandle(forReadingAtPath: a.path), let two = FileHandle(forReadingAtPath: b.path) else { return false }
        defer { try? one.close(); try? two.close() }
        while true {
            guard let left = try? one.read(upToCount: 1 << 20) ?? Data(), let right = try? two.read(upToCount: 1 << 20) ?? Data(), left == right else { return false }
            if left.isEmpty { return true }
        }
    }
    private func exists(_ url: URL) -> Bool { var info = stat(); return stat(url.path, &info) == 0 }
    private func isLink(_ url: URL) -> Bool {
        var info = stat()
        return lstat(url.path, &info) == 0 && (info.st_mode & S_IFMT) == S_IFLNK
    }
    private func isDirectory(_ url: URL) -> Bool {
        var info = stat()
        return stat(url.path, &info) == 0 && (info.st_mode & S_IFMT) == S_IFDIR
    }
    private func relative(_ url: URL) -> String {
        let home = places.home.path + "/"
        return url.path.hasPrefix(home) ? String(url.path.dropFirst(home.count)) : url.lastPathComponent
    }
    private func freeName(_ url: URL, label: String) -> URL {
        let folder = url.deletingLastPathComponent(), ext = url.pathExtension
        let stem = ext.isEmpty ? url.lastPathComponent : url.deletingPathExtension().lastPathComponent
        var number = 1
        while true {
            let name = stem + (number == 1 ? " (\(label))" : " (\(label) \(number))") + (ext.isEmpty ? "" : "." + ext)
            let candidate = folder.appendingPathComponent(name)
            if !exists(candidate) && !isLink(candidate) { return candidate }
            number += 1
        }
    }
    private func removeEmptyFolders(_ url: URL) {
        guard isDirectory(url), !isLink(url) else { return }
        for name in (try? fm.contentsOfDirectory(atPath: url.path)) ?? [] { removeEmptyFolders(url.appendingPathComponent(name)) }
        rmdir(url.path)
    }
    func size(_ url: URL) -> (Int64, Int) {
        let keys: [URLResourceKey] = [.isRegularFileKey, .totalFileAllocatedSizeKey, .fileSizeKey]
        if isLink(url) { return (0, 0) }
        if !isDirectory(url) {
            let values = try? url.resourceValues(forKeys: Set(keys))
            return (Int64(values?.fileSize ?? 0), 1)
        }
        var bytes: Int64 = 0, files = 0
        if let all = fm.enumerator(at: url, includingPropertiesForKeys: keys, options: [], errorHandler: nil) {
            for case let file as URL in all {
                guard let values = try? file.resourceValues(forKeys: Set(keys)), values.isRegularFile == true else { continue }
                bytes += Int64(values.fileSize ?? 0); files += 1
            }
        }
        return (bytes, files)
    }
    func free() -> Int64 {
        let values = try? places.home.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey])
        return values?.volumeAvailableCapacityForImportantUsage ?? Int64.max
    }
    private static func now() -> String { ISO8601DateFormatter().string(from: Date()) }
    private static func stamp() -> String {
        let format = DateFormatter()
        format.locale = Locale(identifier: "en_US_POSIX")
        format.dateFormat = "yyyy-MM-dd HH.mm.ss"
        return format.string(from: Date())
    }
}

extension NWTransfer {
    static func exportedPreferences(_ defaults: UserDefaults = .standard, bundle: String) -> Data? {
        let values = (defaults.persistentDomain(forName: bundle) ?? [:]).filter { key, _ in
            !key.hasPrefix("Apple") && !key.hasPrefix("NS") && !key.hasPrefix("com.apple.") && !key.hasPrefix("WebKit")
        }
        return try? PropertyListSerialization.data(fromPropertyList: values, format: .binary, options: 0)
    }

    static func adoptAtLaunch() {
        guard let places = Places.current else { return }
        let transfer = NWTransfer(places)
#if NW_TOOLS_DEV_IMPORT
        let arguments = ProcessInfo.processInfo.arguments
        if let i = arguments.firstIndex(of: "--nw-transfer-stop-after"), i + 1 < arguments.count { transfer.stopAfter = Int(arguments[i + 1]) }
#endif
        guard let journal = transfer.adopt(applyPreferences: { values in
            for (key, value) in values where !NWSettingsFile.retired.contains(key) { UserDefaults.standard.set(value, forKey: key) }
        }) else { return }
        arrived = journal
        NWVitaGames.add(journal.items.compactMap { item in
            let parts = item.path.split(separator: "/")
            return parts.count == 4 && item.path.hasPrefix("Documents/Games/PSV/") && NWVitaGames.validID(String(parts[3])) ? String(parts[3]) : nil
        })
    }
    nonisolated(unsafe) static var arrived: Journal?
}
