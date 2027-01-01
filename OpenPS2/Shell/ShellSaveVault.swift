// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CryptoKit
import Foundation

struct ShellSaveGame: @unchecked Sendable {
    let key: String
    let title: String
    let system: String
    let ids: [ShellSaveIdentity]
    var record: [String: Any] { ["title": title, "system": system, "ids": ids.map { ["kind": $0.kind, "value": $0.value] }] }

    static func key(system: String, ids: [ShellSaveIdentity]) -> String {
        let primary = ids.sorted { ($0.rank, $0.kind, $0.value) < ($1.rank, $1.kind, $1.value) }.first
        let text = system + "|" + (primary.map { $0.kind + ":" + $0.value } ?? "")
        return "g-" + SHA256.hash(data: Data(text.utf8)).shellHex.prefix(24)
    }
}

struct ShellSaveItem {
    var path: String
    var kind: String
    var fields: [String: Any] = [:]
    var source: URL
}

enum ShellSaveUse: Equatable { case load, incompatible, keep }

protocol ShellSaveLibrary: AnyObject {
    func games() -> [ShellSaveGame]
    func items(of game: ShellSaveGame, staging: URL) throws -> [ShellSaveItem]
    func use(of file: ShellSaveFileRecord, for game: ShellSaveGame) -> ShellSaveUse
    func removeSaves(of game: ShellSaveGame) throws
    func install(_ files: [(record: ShellSaveFileRecord, url: URL)], for game: ShellSaveGame) throws
}

enum ShellSaveRules {
    static let cover = "cover-image"
    static func standsAlone(_ kind: String, slot: Int?) -> Bool { kind == cover || kind == "state-image" || (kind == "state" && slot != nil) }
    static let kinds: [String: Set<String>] = [
        "ps2": ["state", "ps2-memcard"], "psp": ["state", "psp-savedata"], "vita": ["vita-savedata"],
        "3ds": ["state", "3ds-save", "3ds-extdata"], "gc": ["state", "gc-gci", "gc-memcard"], "wii": ["state", "wii-nand-title"], "nx": ShellSwitchSaves.kinds,
    ]
    static let imageExtensions = ["image/jpeg": "jpg", "image/png": "png", "image/webp": "webp"]
    static func pictureType(_ file: ShellSaveFileRecord) -> String? {
        if let mime = file.raw["mime"] as? String { return imageExtensions[mime] == nil ? nil : mime }
        let ext = (file.path as NSString).pathExtension.lowercased()
        return imageExtensions.first { $0.value == ext }?.key
    }

    static func classify(_ files: [ShellSaveFileRecord], for game: ShellSaveGame, library: ShellSaveLibrary) -> [ShellSaveUse] {
        var occupied = Set<Int>(), pictures = Set<Int>()
        var uses = files.map { file -> ShellSaveUse in
            if file.kind == "state", file.raw["slot"] != nil {
                guard let n = file.slot, ShellStateFiles.numbers.contains(n), !occupied.contains(n) else { return .keep }
                let use = library.use(of: file, for: game)
                if use == .load { occupied.insert(n) }
                return use
            }
            return library.use(of: file, for: game)
        }
        for (i, file) in files.enumerated() where file.kind == "state-image" {
            guard let n = file.slot, occupied.contains(n), pictureType(file) != nil, pictures.insert(n).inserted else { uses[i] = .keep; continue }
            uses[i] = .load
        }
        return uses
    }
    static func stateNote(_ file: ShellSaveFileRecord, system: String) -> ShellStateNote? {
        guard let engine = file.engine else { return .otherEngine }
        return ShellStateCheck.stamp(system, engine: engine, format: file.stateFormat ?? "")
    }
    static func use(_ file: ShellSaveFileRecord, system: String, engine: String?, compatible: (String) -> Bool) -> ShellSaveUse {
        if file.kind == "state" {
            guard let engine, file.engine == engine, let format = file.stateFormat, compatible(format) else { return .incompatible }
            return .load
        }
        return kinds[system]?.contains(file.kind) == true ? .load : .keep
    }
}

final class ShellSaveVault: @unchecked Sendable {
    struct Kept {
        var record: ShellSaveFileRecord
        var incompatible: Bool
        var url: URL
    }
    struct Pending {
        let id: String
        var game: ShellSaveGameRecord
        var files: [Kept]
        var scanKey: String { "pending-" + id }
    }

    let root: URL
    private let fm = FileManager.default
    init(root: URL) { self.root = root; try? fm.createDirectory(at: root, withIntermediateDirectories: true) }

    private var keptRoot: URL { root.appendingPathComponent("kept", isDirectory: true) }
    private var pendingRoot: URL { root.appendingPathComponent("pending", isDirectory: true) }

    private func readList(_ url: URL) -> [String: Any]? {
        (try? Data(contentsOf: url)).flatMap { try? JSONSerialization.jsonObject(with: $0) as? [String: Any] }
    }
    private func write(_ object: [String: Any], _ url: URL) throws {
        let data = try ShellJSON.data(object, options: [.sortedKeys, .withoutEscapingSlashes])
        try data.write(to: url, options: .atomic)
    }
    private func files(_ object: [String: Any]?, in folder: URL) -> [Kept] {
        (object?["files"] as? [[String: Any]] ?? []).compactMap { item in
            guard let raw = item["record"] as? [String: Any] else { return nil }
            let record = ShellSaveFileRecord(raw: raw)
            return Kept(record: record, incompatible: item["incompatible"] as? Bool ?? false, url: folder.appendingPathComponent("files").appendingPathComponent(record.relativePath))
        }
    }
    private func place(_ source: URL, as record: ShellSaveFileRecord, in folder: URL) throws -> URL {
        guard ShellSaveNames.isValidEntryName(record.relativePath) else { throw ShellSaveError.invalid(record.path) }
        let target = folder.appendingPathComponent("files").appendingPathComponent(record.relativePath)
        try fm.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
        try? fm.removeItem(at: target)
        try fm.copyItem(at: source, to: target)
        return target
    }

    func kept(_ key: String) -> [Kept] {
        let folder = keptRoot.appendingPathComponent(key, isDirectory: true)
        return files(readList(folder.appendingPathComponent("kept.json")), in: folder)
    }
    func addKept(_ key: String, _ items: [(record: ShellSaveFileRecord, url: URL, incompatible: Bool)]) throws {
        guard !items.isEmpty else { return }
        let folder = keptRoot.appendingPathComponent(key, isDirectory: true)
        try fm.createDirectory(at: folder, withIntermediateDirectories: true)
        var list = kept(key)
        for item in items {
            let url = try place(item.url, as: item.record, in: folder)
            list.removeAll { $0.record.relativePath == item.record.relativePath }
            list.append(Kept(record: item.record, incompatible: item.incompatible, url: url))
        }
        try write(["files": list.map { ["record": $0.record.raw, "incompatible": $0.incompatible] }], folder.appendingPathComponent("kept.json"))
    }
    func removeKept(_ key: String) { try? fm.removeItem(at: keptRoot.appendingPathComponent(key, isDirectory: true)) }

    func pending() -> [Pending] {
        let ids = ((try? fm.contentsOfDirectory(atPath: pendingRoot.path)) ?? []).sorted()
        return ids.compactMap { id in
            let folder = pendingRoot.appendingPathComponent(id, isDirectory: true)
            guard let object = readList(folder.appendingPathComponent("pending.json")), let game = object["game"] as? [String: Any] else { return nil }
            return Pending(id: id, game: ShellSaveGameRecord(raw: game), files: files(object, in: folder))
        }
    }
    @discardableResult
    func addPending(_ game: ShellSaveGameRecord, files items: [(record: ShellSaveFileRecord, url: URL)], app: String) throws -> Pending {
        let id = UUID().uuidString.lowercased()
        let folder = pendingRoot.appendingPathComponent(id, isDirectory: true)
        try fm.createDirectory(at: folder, withIntermediateDirectories: true)
        var list: [Kept] = []
        for item in items { list.append(Kept(record: item.record, incompatible: false, url: try place(item.url, as: item.record, in: folder))) }
        try write(["game": game.raw, "files": list.map { ["record": $0.record.raw] }, "app": app], folder.appendingPathComponent("pending.json"))
        return Pending(id: id, game: game, files: list)
    }
    func removePending(_ id: String) { try? fm.removeItem(at: pendingRoot.appendingPathComponent(id, isDirectory: true)) }

    @discardableResult
    func attachPending(to library: ShellSaveLibrary, scans: ShellScanStore, staging: URL) -> Int {
        let games = library.games()
        var attached = 0
        for waiting in pending() {
            guard let (game, _) = ShellSaveMatch.find(waiting.game.ids, in: games, ids: { $0.ids }) else { continue }
            let here = (try? library.items(of: game, staging: staging)) ?? []
            if here.contains(where: { $0.kind != ShellSaveRules.cover }) || !kept(game.key).isEmpty { continue }
            let uses = Array(zip(waiting.files, ShellSaveRules.classify(waiting.files.map(\.record), for: game, library: library)))
            do {
                try library.install(uses.filter { $0.1 == .load }.map { ($0.0.record, $0.0.url) }, for: game)
                try addKept(game.key, uses.filter { $0.1 != .load }.map { ($0.0.record, $0.0.url, $0.1 == .incompatible) })
            } catch { continue }
            scans.merge(waiting.scanKey, into: game.key, game: game.record)
            removePending(waiting.id)
            attached += 1
        }
        return attached
    }
}

struct ShellSaveImportGame: Identifiable, @unchecked Sendable {
    enum Choice { case keep, replace }
    var id: String { record.folder }
    let record: ShellSaveGameRecord
    let match: ShellSaveGame?
    let matchKind: String?
    let waiting: ShellSaveVault.Pending?
    let files: [(record: ShellSaveFileRecord, use: ShellSaveUse)]
    let scans: [ShellSaveFileRecord]
    let hasExisting: Bool
    var choice: Choice = .keep

    var kinds: [String] { files.map(\.record.kind).reduce(into: [String]()) { if !$0.contains($1) { $0.append($1) } } }
    var refusedStates: [(note: ShellStateNote, count: Int)] {
        files.filter { $0.use == .incompatible }.reduce(into: []) { list, file in
            let note = ShellSaveRules.stateNote(file.record, system: record.system) ?? .otherApp
            if let i = list.firstIndex(where: { $0.note == note }) { list[i].count += 1 } else { list.append((note, 1)) }
        }
    }
    var keptFiles: Int { files.filter { $0.use == .keep }.count }
}

struct ShellSaveImportPlan: @unchecked Sendable {
    let verified: ShellSaveVerified
    var games: [ShellSaveImportGame]
    var appName: String { verified.manifest.appName }
}

struct ShellSaveImportSummary: Equatable {
    var installedGames = 0, keptGames = 0, waitingGames = 0, files = 0, keptFiles = 0, scans = 0
}

enum ShellSaveImporter {
    static func plan(_ verified: ShellSaveVerified, library: ShellSaveLibrary, vault: ShellSaveVault, staging: URL) -> ShellSaveImportPlan {
        let games = library.games()
        let waiting = vault.pending()
        let byGame = Dictionary(grouping: verified.manifest.files) { $0.game }
        let plans = verified.manifest.games.map { record -> ShellSaveImportGame in
            let all = byGame[record.folder] ?? []
            let scans = all.filter { $0.kind == "scan" }
            let saves = all.filter { $0.kind != "scan" && $0.kind != "scan-image" }
            if let (game, kind) = ShellSaveMatch.find(record.ids, in: games, ids: { $0.ids }) {
                let uses = Array(zip(saves, ShellSaveRules.classify(saves, for: game, library: library)))
                let here = (try? library.items(of: game, staging: staging)) ?? []
                let keptPaths = Set(vault.kept(game.key).map(\.record.relativePath))
                let numbered = Set(here.filter { $0.kind == "state" }.compactMap { $0.fields["slot"] as? Int })
                let covered = here.contains { $0.kind == ShellSaveRules.cover }, own = here.contains { $0.kind != ShellSaveRules.cover }
                let existing = saves.contains { file in
                    if keptPaths.contains(file.relativePath) { return true }
                    if ["state", "state-image"].contains(file.kind), let n = file.slot { return numbered.contains(n) }
                    return file.kind == ShellSaveRules.cover ? covered : own
                }
                return ShellSaveImportGame(record: record, match: game, matchKind: kind, waiting: nil, files: uses, scans: scans, hasExisting: existing)
            }
            let other = ShellSaveMatch.find(record.ids, in: waiting, ids: { $0.game.ids })?.game
            let own: Set<String> = [ShellSaveFormat.Engine.ps2, ShellSaveFormat.Engine.psp, ShellSaveFormat.Engine.vita, ShellSaveFormat.Engine.n3ds, ShellSaveFormat.Engine.gcwii]
            let uses = saves.map { ($0, $0.kind == "state" && !own.contains($0.engine ?? "") ? ShellSaveUse.incompatible : .keep) }
            return ShellSaveImportGame(record: record, match: nil, matchKind: nil, waiting: other, files: uses, scans: scans,
                                       hasExisting: other != nil && !saves.isEmpty && !(other?.files.isEmpty ?? true))
        }
        return ShellSaveImportPlan(verified: verified, games: plans)
    }

    static func apply(_ plan: ShellSaveImportPlan, library: ShellSaveLibrary, vault: ShellSaveVault, scans: ShellScanStore, staging: URL,
                      progress: ((Int, Int) -> Void)? = nil) throws -> ShellSaveImportSummary {
        let reader: ShellZipReader
        do { reader = try ShellZipReader(url: plan.verified.url) } catch let error as ShellZipError { throw ShellSaveError.zip(error) }
        var summary = ShellSaveImportSummary()
        let fm = FileManager.default
        for (index, game) in plan.games.enumerated() {
            progress?(index, plan.games.count)
            let folder = staging.appendingPathComponent(UUID().uuidString, isDirectory: true)
            try fm.createDirectory(at: folder, withIntermediateDirectories: true)
            defer { try? fm.removeItem(at: folder) }
            func extract(_ record: ShellSaveFileRecord) throws -> URL {
                guard let entry = plan.verified.entries[record.path], ShellSaveNames.isValidEntryName(record.relativePath) else { throw ShellSaveError.invalid(record.path) }
                let url = folder.appendingPathComponent(record.relativePath)
                try fm.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
                let sha: String
                do { sha = try reader.extract(entry, to: url) } catch { throw ShellSaveError.damaged(record.path) }
                guard sha == record.sha256 else { throw ShellSaveError.damaged(record.path) }
                return url
            }
            let skipSaves = game.hasExisting && game.choice == .keep
            var scanKey: String
            if let target = game.match {
                scanKey = target.key
                if !skipSaves && !game.files.isEmpty {

                    var load: [(record: ShellSaveFileRecord, url: URL)] = []
                    var keep: [(record: ShellSaveFileRecord, url: URL, incompatible: Bool)] = []
                    for (record, use) in game.files {
                        let url = try extract(record)
                        if use == .load { load.append((record, url)) } else { keep.append((record, url, use == .incompatible)) }
                    }
                    if game.hasExisting, load.contains(where: { !ShellSaveRules.standsAlone($0.record.kind, slot: $0.record.slot) }) {
                        try library.removeSaves(of: target)
                    }
                    try library.install(load, for: target)
                    try vault.addKept(target.key, keep)
                    summary.installedGames += 1
                    summary.files += load.count
                    summary.keptFiles += keep.count
                } else if skipSaves { summary.keptGames += 1 }
            } else {
                if let other = game.waiting, skipSaves {
                    scanKey = other.scanKey
                    summary.keptGames += 1
                } else {
                    if let other = game.waiting { vault.removePending(other.id) }
                    let files = try game.files.map { ($0.record, try extract($0.record)) }
                    let added = try vault.addPending(game.record, files: files, app: plan.appName)
                    if let other = game.waiting { scans.merge(other.scanKey, into: added.scanKey, game: nil) }
                    scanKey = added.scanKey
                    summary.waitingGames += 1
                    summary.keptFiles += files.count
                }
            }
            let pictures = Dictionary(plan.verified.manifest.files.filter { $0.kind == "scan-image" && $0.game == game.record.folder }.map { ($0.scan ?? "", $0) }, uniquingKeysWith: { first, _ in first })
            let meta = game.match?.record ?? game.record.raw
            for scan in game.scans {
                guard let data = plan.verified.scanRecords[scan.path] else { continue }
                let id = ((scan.relativePath as NSString).lastPathComponent as NSString).deletingPathExtension
                var pictureURL: URL?
                var ext: String?
                if let picture = pictures[id] {
                    pictureURL = try extract(picture)
                    ext = (picture.relativePath as NSString).pathExtension
                }
                if scans.addImported(scanKey, game: meta, record: data, picture: pictureURL, pictureExt: ext) != nil { summary.scans += 1 }
            }
        }
        progress?(plan.games.count, plan.games.count)
        return summary
    }
}

enum ShellSaveExportScans: String, CaseIterable { case images, text, none }

struct ShellSaveExportSummary: Equatable { var games = 0, files = 0, scans = 0, bytes: UInt64 = 0 }

struct ShellSaveExportSize: Equatable, Sendable { var states: Int64 = 0, other: Int64 = 0 }

enum ShellSaveExporter {
    static func method(_ kind: String, size: UInt64) -> ShellZipWriter.Method {
        if kind == "scan-image" || kind == "state" || kind == ShellSaveRules.cover { return .store }
        return size > 256 << 20 ? .store : .deflate
    }

    private static func isState(_ kind: String) -> Bool { kind == "state" || kind == "state-image" }

    static func size(library: ShellSaveLibrary, vault: ShellSaveVault, staging: URL) -> ShellSaveExportSize {
        defer { try? FileManager.default.removeItem(at: staging) }
        var size = ShellSaveExportSize()
        func add(_ file: URL, _ kind: String) {
            var file = file
            file.removeAllCachedResourceValues()
            let bytes = Int64((try? file.resourceValues(forKeys: [.fileSizeKey]))?.fileSize ?? 0)
            if isState(kind) { size.states += bytes } else { size.other += bytes }
        }
        for game in library.games() {
            for item in (try? library.items(of: game, staging: staging.appendingPathComponent(game.key, isDirectory: true))) ?? [] { add(item.source, item.kind) }
            for kept in vault.kept(game.key) { add(kept.url, kept.record.kind) }
        }
        for waiting in vault.pending() { for file in waiting.files { add(file.url, file.record.kind) } }
        return size
    }

    static func export(to url: URL, scans option: ShellSaveExportScans, states: Bool = true, library: ShellSaveLibrary, vault: ShellSaveVault, store: ShellScanStore,
                       appName: String, date: Date = Date(), staging: URL, forceZip64: Bool = false,
                       progress: ((Int, Int) -> Void)? = nil) throws -> ShellSaveExportSummary {
        let fm = FileManager.default
        try fm.createDirectory(at: staging, withIntermediateDirectories: true)
        defer { try? fm.removeItem(at: staging) }

        struct Game {
            var raw: [String: Any]
            var preferredFolder: String?
            var files: [(record: [String: Any], source: URL, kind: String)] = []
            var scanKey: String?
        }
        var games: [Game] = []
        var usedKeys = Set<String>()
        for game in library.games() {
            usedKeys.insert(game.key)
            let items = (try? library.items(of: game, staging: staging.appendingPathComponent(game.key, isDirectory: true))) ?? []
            let kept = vault.kept(game.key).filter { states || !isState($0.record.kind) }
            var entry = Game(raw: game.record, scanKey: game.key)
            var taken = Set(kept.map(\.record.relativePath))
            for k in kept { entry.files.append((k.record.raw, k.url, k.record.kind)) }
            for item in items where states || !isState(item.kind) {
                var path = item.path
                var n = 2
                while taken.contains(path) {
                    let ext = (item.path as NSString).pathExtension
                    let base = ext.isEmpty ? item.path : String(item.path.dropLast(ext.count + 1))
                    path = base + "-\(n)" + (ext.isEmpty ? "" : "." + ext); n += 1
                }
                taken.insert(path)
                var raw = item.fields
                raw["path"] = path
                raw["kind"] = item.kind
                entry.files.append((raw, item.source, item.kind))
            }
            if entry.files.isEmpty && (option == .none || store.entries(game.key).isEmpty) { continue }
            games.append(entry)
        }
        for waiting in vault.pending() {
            usedKeys.insert(waiting.scanKey)
            var raw = waiting.game.raw
            let folder = raw.removeValue(forKey: "folder") as? String
            var entry = Game(raw: raw, preferredFolder: folder, scanKey: waiting.scanKey)
            for k in waiting.files where states || !isState(k.record.kind) { entry.files.append((k.record.raw, k.url, k.record.kind)) }
            games.append(entry)
        }
        if option != .none {
            for key in store.keys() where !usedKeys.contains(key) {
                guard let meta = store.meta(key), (meta["ids"] as? [Any])?.isEmpty == false, !store.entries(key).isEmpty else { continue }
                games.append(Game(raw: meta, scanKey: key))
            }
        }
        var folders = Set<String>()
        var assigned = [String](repeating: "", count: games.count)
        for (i, g) in games.enumerated() { if let f = g.preferredFolder, ShellSaveManifest.isGameFolder(f), folders.insert(f).inserted { assigned[i] = f } }
        var next = 1
        for i in games.indices where assigned[i].isEmpty {
            while folders.contains(String(format: "games/%04d", next)) { next += 1 }
            assigned[i] = String(format: "games/%04d", next); folders.insert(assigned[i])
        }

        let temporary = url.deletingLastPathComponent().appendingPathComponent(".nw-export-\(UUID().uuidString).zip")
        defer { try? fm.removeItem(at: temporary) }
        let writer = try ShellZipWriter(url: temporary, forceZip64: forceZip64, date: date)
        var manifestGames: [ShellSaveGameRecord] = []
        var manifestFiles: [ShellSaveFileRecord] = []
        var summary = ShellSaveExportSummary()
        for (index, game) in games.enumerated() {
            progress?(index, games.count)
            let folder = assigned[index]
            var raw = game.raw
            raw["folder"] = folder
            var wrote = false
            for file in game.files {
                var record = ShellSaveFileRecord(raw: file.record)
                let relative = record.raw["game"] != nil ? record.relativePath : record.path
                record.raw["game"] = folder
                record.raw["path"] = folder + "/" + relative
                let size = UInt64(((try? file.source.resourceValues(forKeys: [.fileSizeKey]))?.fileSize) ?? 0)
                let written = try writer.add(name: record.path, file: file.source, method: method(file.kind, size: size))
                if let expected = record.raw["sha256"] as? String, expected != written.sha256 { throw ShellSaveError.damaged(record.path) }
                record.raw["size"] = NSNumber(value: written.size)
                record.raw["sha256"] = written.sha256
                manifestFiles.append(record)
                summary.files += 1; summary.bytes += written.size
                wrote = true
            }
            if option != .none, let key = game.scanKey {
                for entry in store.entries(key).reversed() {
                    guard var data = store.record(key, entry.id) else { continue }
                    let base = folder + "/scans/" + entry.id
                    var picture: URL? = option == .images ? store.imageURL(key, entry) : nil
                    if picture.map({ !fm.fileExists(atPath: $0.path) }) == true { picture = nil }
                    if picture == nil && entry.image != "none" {
                        guard var json = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any] else { continue }
                        json["image"] = "none"; json.removeValue(forKey: "type")
                        data = try ShellJSON.data(json, options: [.sortedKeys, .withoutEscapingSlashes])
                    }
                    let record = try writer.add(name: base + ".json", data: data, method: .deflate)
                    manifestFiles.append(ShellSaveFileRecord(raw: ["path": base + ".json", "game": folder, "kind": "scan", "scan": entry.id,
                                                                    "size": NSNumber(value: record.size), "sha256": record.sha256]))
                    if let picture, let ext = entry.ext {
                        let written = try writer.add(name: base + "." + ext, file: picture, method: .store)
                        let mime = ext == "webp" ? "image/webp" : ext == "png" ? "image/png" : "image/jpeg"
                        manifestFiles.append(ShellSaveFileRecord(raw: ["path": base + "." + ext, "game": folder, "kind": "scan-image", "scan": entry.id,
                                                                        "type": mime, "quality": entry.image == "thumb" ? "thumb" : "full",
                                                                        "size": NSNumber(value: written.size), "sha256": written.sha256]))
                    }
                    summary.scans += 1
                    wrote = true
                }
            }
            if wrote { manifestGames.append(ShellSaveGameRecord(raw: raw)); summary.games += 1 }
        }
        let manifest = ShellSaveManifest(raw: ["format": ShellSaveFormat.name, "version": ShellSaveFormat.version,
                                               "created": ShellSaveFormat.timestamp(date), "app": ["name": appName],
                                               "scans": option.rawValue, "scanCount": summary.scans],
                                         games: manifestGames, files: manifestFiles)
        try writer.add(name: ShellSaveFormat.manifestName, data: try manifest.json(), method: .deflate)
        try writer.finish()
        try? fm.removeItem(at: url)
        try fm.moveItem(at: temporary, to: url)
        progress?(games.count, games.count)
        return summary
    }
}
