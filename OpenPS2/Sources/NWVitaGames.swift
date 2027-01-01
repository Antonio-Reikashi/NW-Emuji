// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

enum NWVitaGames {
    private struct Record: Codable {
        var known: Set<String> = []
        var left: [String: Stamp] = [:]
        var aside: [String] = []
        var index: String?
    }
    struct Stamp: Codable, Equatable {
        var files = 0
        var bytes: Int64 = 0
        var modified: Double = 0
    }
    enum Arrival {
        case title(id: String, folder: URL)
        case container(folder: URL, titles: [URL])
        case package(URL)
        var url: URL {
            switch self { case .title(_, let url), .container(let url, _), .package(let url): url }
        }
    }

    static var folder: URL { NWStorage.games(.vita) }
    static var engineFolder: URL { NWStorage.vitaEngine.appendingPathComponent("vita/ux0/app", isDirectory: true) }
    private static var recordURL: URL { NWStorage.layoutState.appendingPathComponent("vita-games.json") }

    private static let lock = NSRecursiveLock()
    nonisolated(unsafe) private static var cached: Record?
    nonisolated(unsafe) private static var suspended = false

    private static var record: Record {
        get {
            if let cached { return cached }
            let saved = (try? Data(contentsOf: recordURL)).flatMap { try? JSONDecoder().decode(Record.self, from: $0) } ?? Record()
            cached = saved
            return saved
        }
        set {
            cached = newValue
            let encoder = JSONEncoder()
            encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
            try? FileManager.default.createDirectory(at: NWStorage.layoutState, withIntermediateDirectories: true)
            try? encoder.encode(newValue).write(to: recordURL, options: .atomic)
        }
    }

    static func validID(_ name: String) -> Bool {
        name.utf8.count == 9 && name.utf8.allSatisfy { (0x41...0x5A).contains($0) || (0x30...0x39).contains($0) }
    }

    static func location(_ id: String) -> URL {
        let own = engineFolder.appendingPathComponent(id, isDirectory: true)
        return kind(own) == S_IFDIR ? own : folder.appendingPathComponent(id, isDirectory: true)
    }

    static func installed() -> [String: URL] {
        lock.lock(); defer { lock.unlock() }
        var titles: [String: URL] = [:]
        for id in record.known where kind(folder.appendingPathComponent(id)) == S_IFDIR { titles[id] = folder.appendingPathComponent(id, isDirectory: true) }
        for id in names(engineFolder) where validID(id) && kind(engineFolder.appendingPathComponent(id)) == S_IFDIR {
            titles[id] = engineFolder.appendingPathComponent(id, isDirectory: true)
        }
        return titles
    }

    static func add(_ ids: [String]) {
        lock.lock(); defer { lock.unlock() }
        let known = record.known.union(ids)
        if known != record.known { record.known = known }
    }

    @discardableResult
    static func sync(moving: Bool = true) -> [String] {
        lock.lock(); defer { lock.unlock() }
        guard !suspended else { return [] }
        let fm = FileManager.default
        var changes: [String] = []
        try? fm.createDirectory(at: folder, withIntermediateDirectories: true)
        let entries = names(engineFolder)
        let real = entries.filter { validID($0) && kind(engineFolder.appendingPathComponent($0)) == S_IFDIR }.sorted()
        for name in entries where name.hasSuffix(linkSuffix) && kind(engineFolder.appendingPathComponent(name)) == S_IFLNK {
            unlink(engineFolder.appendingPathComponent(name).path)
        }
        var current = record
        current.known.formUnion(real)
        current.known = current.known.filter { real.contains($0) || kind(folder.appendingPathComponent($0)) == S_IFDIR }
        if current.known != record.known { record = current }
        if moving { for id in real { move(id, &changes) } }

        for name in names(engineFolder) {
            let link = engineFolder.appendingPathComponent(name)
            guard kind(link) == S_IFLNK else { continue }
            if record.known.contains(name), kind(folder.appendingPathComponent(name)) == S_IFDIR, destination(link) == wanted(name) { continue }
            if unlink(link.path) == 0 { changes.append("unlinked " + name) }
        }
        for id in record.known.sorted() where kind(engineFolder.appendingPathComponent(id)) == nil && kind(folder.appendingPathComponent(id)) == S_IFDIR {
            try? fm.createDirectory(at: engineFolder, withIntermediateDirectories: true)
            changes.append((symlink(wanted(id), engineFolder.appendingPathComponent(id).path) == 0 ? "linked " : "link failed ") + id)
        }
        return changes
    }

    private static func move(_ id: String, _ changes: inout [String]) {
        let from = engineFolder.appendingPathComponent(id), to = folder.appendingPathComponent(id)
        let link = engineFolder.appendingPathComponent("." + id + linkSuffix)
        guard symlink(wanted(id), link.path) == 0 else { changes.append("kept in place \(id): errno \(errno)"); return }
        step()
        if kind(to) != nil {
            let aside = NWStorageLinks.freeName(to)
            record.aside.append(aside.lastPathComponent)
            guard renamex_np(to.path, aside.path, UInt32(RENAME_EXCL)) == 0 else {
                changes.append("kept in place \(id): errno \(errno)")
                unlink(link.path)
                return
            }
            changes.append("made room for \(id): " + aside.lastPathComponent)
            step()
        }
        guard renamex_np(from.path, to.path, UInt32(RENAME_EXCL)) == 0 else {
            changes.append("kept in place \(id): errno \(errno)")
            unlink(link.path)
            return
        }
        step()
        changes.append("moved " + id)
        if rename(link.path, from.path) != 0 { unlink(link.path) }
        step()
    }
    private static let linkSuffix = ".games-link"

    private static func wanted(_ id: String) -> String {
        NWStorageLinks.relativePath(from: engineFolder, to: folder.appendingPathComponent(id))
    }

    static func suspendLinks() {
        lock.lock(); defer { lock.unlock() }
        suspended = true
        for name in names(engineFolder) where kind(engineFolder.appendingPathComponent(name)) == S_IFLNK {
            unlink(engineFolder.appendingPathComponent(name).path)
        }
    }
    static func resumeLinks(installed id: String?) {
        lock.lock(); defer { lock.unlock() }
        suspended = false
        if let id, validID(id), kind(engineFolder.appendingPathComponent(id)) == S_IFDIR {
            try? FileManager.default.removeItem(at: folder.appendingPathComponent(id))
        }
        sync()
    }

    static let settled: Double = 10
    static let packages: Set<String> = ["vpk", "nwpk"]

    static func arrivals() -> (ready: [Arrival], copying: Bool) {
        lock.lock()
        let record = Self.record
        lock.unlock()
        var ready: [Arrival] = [], copying = false
        for name in names(folder).sorted() where !name.hasPrefix(".") && !record.known.contains(name) && !record.aside.contains(name) && name != record.index {
            let item = folder.appendingPathComponent(name)
            var arrival: Arrival?
            switch kind(item) {
            case S_IFDIR:
                if validID(name), isTitle(item) { arrival = .title(id: name, folder: item) }
                else {
                    let titles = isTitle(item) ? [item] : names(item).filter { !$0.hasPrefix(".") }.sorted()
                        .map { item.appendingPathComponent($0, isDirectory: true) }.filter { kind($0) == S_IFDIR && isTitle($0) }
                    if !titles.isEmpty { arrival = .container(folder: item, titles: titles) }
                }
            case S_IFREG:
                if packages.contains(item.pathExtension.lowercased()) { arrival = .package(item) }
            default: break
            }
            guard arrival != nil || kind(item) == S_IFDIR else { continue }
            let (stamp, changed) = look(item)
            if record.left[name] == stamp { continue }
            if abs(Date().timeIntervalSince1970 - changed) < settled { copying = true; continue }
            if let arrival { ready.append(arrival) }
        }
        return (ready, copying)
    }

    static func leave(_ item: URL) {
        let stamp = look(item).stamp
        lock.lock(); defer { lock.unlock() }
        record.left = record.left.filter { kind(folder.appendingPathComponent($0.key)) != nil }
        record.left[item.lastPathComponent] = stamp
    }

    static func place(_ title: URL, as id: String) -> Bool {
        guard validID(id), installed()[id] == nil else { return false }
        let target = folder.appendingPathComponent(id)
        var one = stat(), two = stat()
        if lstat(title.path, &one) == 0, lstat(target.path, &two) == 0, one.st_ino == two.st_ino { return rename(title.path, target.path) == 0 }
        return renamex_np(title.path, target.path, UInt32(RENAME_EXCL)) == 0
    }

    static func removeIfEmpty(_ folder: URL) {
        guard Set(names(folder)).isSubset(of: [".DS_Store"]) else { return }
        unlink(folder.appendingPathComponent(".DS_Store").path)
        rmdir(folder.path)
    }

    static func removeIndex() {
        lock.lock(); defer { lock.unlock() }
        guard let name = record.index else { return }
        let file = folder.appendingPathComponent(name)
        guard kind(file) == nil || unlink(file.path) == 0 else { return }
        record.index = nil
    }

    private static func isTitle(_ folder: URL) -> Bool {
        let fm = FileManager.default
        if fm.fileExists(atPath: folder.appendingPathComponent(folder.lastPathComponent + ".psv.nwpk").path) { return true }
        return fm.fileExists(atPath: folder.appendingPathComponent("eboot.bin").path)
            && fm.fileExists(atPath: folder.appendingPathComponent("sce_sys/param.sfo").path)
    }
    private static func look(_ item: URL) -> (stamp: Stamp, changed: Double) {
        var result = Stamp(), changed = 0.0
        func add(_ path: String) {
            var info = stat()
            guard lstat(path, &info) == 0 else { return }
            result.modified = max(result.modified, Double(info.st_mtimespec.tv_sec))
            changed = max(changed, Double(info.st_ctimespec.tv_sec))
            if info.st_mode & S_IFMT == S_IFREG { result.files += 1; result.bytes += Int64(info.st_size) }
        }
        add(item.path)
        if kind(item) == S_IFDIR, let all = FileManager.default.enumerator(atPath: item.path) {
            for case let name as String in all { add(item.path + "/" + name) }
        }
        return (result, changed)
    }
    private static func names(_ folder: URL) -> [String] { (try? FileManager.default.contentsOfDirectory(atPath: folder.path)) ?? [] }
    private static func destination(_ link: URL) -> String? { try? FileManager.default.destinationOfSymbolicLink(atPath: link.path) }
    private static func kind(_ url: URL) -> mode_t? {
        var info = stat()
        return lstat(url.path, &info) == 0 ? info.st_mode & S_IFMT : nil
    }

#if NW_TOOLS_DEV_IMPORT
    nonisolated(unsafe) private static var stopAfter: Int = {
        let arguments = ProcessInfo.processInfo.arguments
        guard let index = arguments.firstIndex(of: "--nw-vita-games-stop-after"), index + 1 < arguments.count else { return 0 }
        return Int(arguments[index + 1]) ?? 0
    }()
    private static func step() {
        guard stopAfter > 0 else { return }
        stopAfter -= 1
        if stopAfter == 0 { kill(getpid(), SIGKILL) }
    }
#else
    private static func step() {}
#endif
}
