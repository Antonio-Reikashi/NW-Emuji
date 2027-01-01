// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EMUJI_RETRO
import CryptoKit
import Foundation

struct NWRetroReport {
    var added = 0
    var present = 0
    var unknown: [String] = []
    var errors: [String] = []
    var leftovers: [URL] = []
    var skipped = 0
    var system: [String] = []

    mutating func merge(_ other: NWRetroReport) {
        added += other.added; present += other.present
        unknown += other.unknown; errors += other.errors; leftovers += other.leftovers
        skipped += other.skipped; system += other.system
    }
    var summary: String {
        var lines: [String] = []
        if added > 0 { lines.append(L("Giochi importati · %ld", added)) }
        if present > 0 { lines.append(L("Già nella libreria · %ld", present)) }
        if !unknown.isEmpty { lines.append(L("Non riconosciuti, restano dove sono: %@", unknown.prefix(8).joined(separator: ", ") + (unknown.count > 8 ? "…" : ""))) }
        if !system.isEmpty { lines.append(L("File di sistema aggiunti: %@", Array(Set(system)).sorted().joined(separator: ", "))) }
        lines += errors.prefix(8)
        return lines.isEmpty ? L("Nessun gioco nuovo nei file scelti.") : lines.joined(separator: "\n")
    }
}

@MainActor enum NWRetroFolders {
    enum Kind: Equatable {
        case cartridge(GameSystem)
        case computer([GameSystem])
        case ps1
        case other(URL)
        case none
    }

    nonisolated static let archives: Set<String> = ["zip", "7z", "rar", "tar", "gz", "gzip", "bz2", "bzip2", "xz", "lzma", "tgz", "tbz", "tbz2", "txz"]
    nonisolated static var gameExtensions: Set<String> {
        Set(GameSystem.cartridgeExtensions).union(["cue", "iso", "img", "cso", "zso", "chd", "nwdiscs", "pbp", "gcm", "ciso", "gcz", "rvz", "wia"])
            .union(ShellDiscProbe.n3dsExtensions).union(archives).union(NWComputers.present.isEmpty ? [] : GameSystem.computerExtensions)
    }

    nonisolated static func computers(_ url: URL) -> [GameSystem] {
        let ext = url.pathExtension.lowercased()
        guard GameSystem.computerExtensions.contains(ext) || ShellImportVerdicts.shared.cached(url).map({ !ShellComputerProbe.systems($0).isEmpty }) == true else { return [] }
        return ShellComputerProbe.systems(ShellImportRouting.verdict(url)).compactMap(GameSystem.init(rawValue:)).filter { NWComputers.takes($0, ext) }
    }

    private nonisolated static func computerFailure(_ url: URL) -> String? {
        let ext = url.pathExtension.lowercased()
        guard GameSystem.computerExtensions.contains(ext),
              let system = ShellComputerProbe.systems(ShellImportRouting.verdict(url)).compactMap(GameSystem.init(rawValue:)).first(where: NWComputers.available) else { return nil }
        return NWComputers.takes(system, ext) ? nil : L("I file %@ di %@ non si possono ancora avviare.", ext.uppercased(), system.title)
    }

    static func folder(_ system: GameSystem) -> URL? { NWStorage.retroGames(system.rawValue) }
    nonisolated static func alternatives(_ a: GameSystem, _ b: GameSystem) -> Bool {
        [[GameSystem.pce, .sgx], [.msx, .msx2], [.ws, .wsc]].contains { $0.contains(a) && $0.contains(b) }
    }
    static var consoles: [GameSystem] {
        GameSystem.allCases.filter { system in
#if !NW_NATIVE_N64
            if system == .n64 { return false }
#endif
            if system.isComputer, !NWComputers.available(system) { return false }
            return folder(system) != nil
        }
    }

    private struct Entry: Codable, Equatable {
        var id: String
        var files: [String]
        var size: Int
        var modified: Double
    }
    private static var recordsURL: URL { NWStorage.collectionLibrary.appendingPathComponent("folders.json") }
    private nonisolated static var inboxURL: URL { NWStorage.layoutState.appendingPathComponent("import-inbox.json") }
    private static var loaded: [String: Entry]?
    private static var records: [String: Entry] {
        get {
            if let loaded { return loaded }
            let value = (try? JSONDecoder().decode([String: Entry].self, from: Data(contentsOf: recordsURL))) ?? [:]
            loaded = value
            return value
        }
        set {
            loaded = newValue
            try? JSONEncoder().encode(newValue).write(to: recordsURL, options: .atomic)
        }
    }

    static func visibleURL(_ id: String) -> URL? {
        guard let path = records.first(where: { $0.value.id == id })?.key else { return nil }
        return NWStorage.documents.appendingPathComponent(path)
    }

    static func shownFile(_ id: String) -> URL? {
        guard let url = visibleURL(id) else { return nil }
        let inside = url.deletingLastPathComponent()
        let set = GameSystem.computers.contains { NWStorage.retroFolders[$0.rawValue] == inside.deletingLastPathComponent().lastPathComponent }
        return url.pathExtension.lowercased() == "cue" || set ? inside : url
    }

    static func visibleFiles(_ id: String) -> [URL] {
        records.filter { $0.value.id == id }.flatMap { $0.value.files }.map { NWStorage.documents.appendingPathComponent($0) }
    }

    static func replaceVisible(_ id: String, with files: [URL]) {
        guard let first = files.first, let key = relative(first) else { return }
        var all = records
        for (path, entry) in all where entry.id == id { all[path] = nil }
        all[key] = Entry(id: id, files: files.compactMap(relative), size: files.compactMap(fileSize).reduce(0, +), modified: files.map(modified).max() ?? 0)
        records = all
    }

    static func replaceVisible(_ id: String, with file: URL) {
        guard let key = relative(file) else { return }
        var all = records
        for (path, entry) in all where entry.id == id { all[path] = nil }
        all[key] = Entry(id: id, files: [key], size: fileSize(file) ?? 0, modified: modified(file))
        records = all
    }

    static func forget(_ id: String) {
        var all = records
        for (path, entry) in all where entry.id == id {
            for file in entry.files { try? FileManager.default.removeItem(at: NWStorage.documents.appendingPathComponent(file)) }
            let parent = NWStorage.documents.appendingPathComponent(path).deletingLastPathComponent()
            let holders = (["ps1"] + GameSystem.computers.map(\.rawValue)).compactMap { NWStorage.retroFolders[$0] }
            if !holders.contains(parent.lastPathComponent), holders.contains(parent.deletingLastPathComponent().lastPathComponent) {
                rmdir(parent.path)
            }
            all[path] = nil
        }
        records = all
    }

    nonisolated static func systemFile(_ url: URL) -> Bool {
        let name = url.deletingPathExtension().lastPathComponent.lowercased()
        return ["bin", "rom", "img", "mem"].contains(url.pathExtension.lowercased())
            && (name.contains("bios") || name.contains("firmware") || name.hasPrefix("scph") || name.hasPrefix("ps2-0"))
    }

    nonisolated static func detect(_ url: URL) -> Kind {
        let ext = url.pathExtension.lowercased()
        guard !systemFile(url) else { return .none }
        if ext == "cue" { return cue(url) }
        if ext == "nwdiscs" { return .ps1 }
        let computers = computers(url)
        if !computers.isEmpty { return .computer(computers) }
        if ["iso", "bin", "img", "chd"].contains(ext) {
            switch ShellDiscProbe.console(url) {
            case .ps1: return .ps1
            case .ps2: return disc(.ps2, ext)
            case .psp: return disc(.psp, ext)
            case .gameCube: return disc(.gc, ext)
            case .wii: return ShellConsole.wiiBuilt ? disc(.wii, ext) : .none
            case nil: break
            }
            if ext == "bin", NWPS1Disc.looksLikeRawDisc(url) { return .ps1 }
            if ShellImportRouting.verdict(url).target == .ps1 { return .ps1 }
        }
        if let system = cartridge(url) { return .cartridge(system) }
        guard !GameSystem.cartridgeExtensions.contains(ext), ShellImportRouting.verdict(url).problem == nil else { return .none }
        switch ShellDiscProbe.destination(url) {
        case .disc(let system): return disc(system, ext)
        case .n3ds: return NWStorage.built(.n3ds) && ShellDiscProbe.n3dsGameTypes.contains(ext) ? .other(NWStorage.games(.n3ds)) : .none
        case .retro, .vita, .chosen: return .none
        }
    }

    private nonisolated static func disc(_ system: NWPlayerSystem, _ ext: String) -> Kind {
        NWPlayerSystem.allCases.contains(system) && system.extensions.contains(ext) ? .other(system.folder) : .none
    }

    private nonisolated static func cue(_ url: URL) -> Kind {
        switch ShellImportRouting.verdict(url).target {
        case .ps1?: return .ps1
        case .ps2?: return .other(NWPlayerSystem.ps2.folder)
        default: return .none
        }
    }

    nonisolated static func cartridge(_ url: URL) -> GameSystem? {
        guard let ext = cartridgeExtension(url), let size = fileSize(url), size > 0,
              size <= (ext == "nds" ? 512 : 64) * 1024 * 1024,
              var data = try? Data(contentsOf: url, options: .mappedIfSafe) else { return nil }
        if (["sfc", "smc"].contains(ext) && data.count % 32768 == 512) || (["pce", "sgx"].contains(ext) && data.count % 8192 == 512) {
            data = Data(data.dropFirst(512))
        }
        return try? CartridgeInfo.inspect(data, extension: ext).system
    }

    nonisolated static func cartridgeExtension(_ url: URL) -> String? {
        let ext = url.pathExtension.lowercased()
        guard !archives.contains(ext) else { return nil }
        let known = ShellImportVerdicts.shared.cached(url)?.target ?? ShellImportProbe.cartridgeSystem(url).map { .cartridge($0) }
        if case .cartridge(let raw)? = known, let system = GameSystem(rawValue: raw), !ShellImportProbe.extensionFits(ext, raw),
           GameSystem.cartridgeExtensions.contains(system.romExtension) {
            return system.romExtension
        }
        return GameSystem.cartridgeExtensions.contains(ext) ? ext : nil
    }

    private nonisolated static func cartridgeFailure(_ url: URL) -> String? {
        guard let ext = cartridgeExtension(url), let size = fileSize(url), size > 0, size <= 512 * 1024 * 1024,
              let data = try? Data(contentsOf: url, options: .mappedIfSafe) else { return nil }
        do { _ = try CartridgeInfo.inspect(data, extension: ext); return nil } catch { return error.localizedDescription }
    }

    nonisolated static func fileSize(_ url: URL) -> Int? {
        guard let values = try? url.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey, .fileSizeKey]),
              values.isRegularFile == true, values.isSymbolicLink != true else { return nil }
        return values.fileSize
    }
    private nonisolated static func modified(_ url: URL) -> Double {
        ((try? url.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate ?? .distantPast).timeIntervalSince1970
    }
    private nonisolated static func isDirectory(_ url: URL) -> Bool {
        (try? url.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey])).map { $0.isDirectory == true && $0.isSymbolicLink != true } ?? false
    }
    nonisolated static func relative(_ url: URL) -> String? { NWPlayerPaths.gameRelativePath(url, in: NWStorage.documents) }

    private nonisolated static func files(in folder: URL, recursive: Bool) -> [URL] {
        let fm = FileManager.default
        if !recursive {
            return ((try? fm.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.isRegularFileKey], options: [.skipsHiddenFiles])) ?? [])
                .filter { fileSize($0) != nil && !$0.lastPathComponent.hasPrefix(".") }
                .sorted { $0.path < $1.path }
        }
        var out: [URL] = []
        let walker = fm.enumerator(at: folder, includingPropertiesForKeys: [.isRegularFileKey], options: [.skipsHiddenFiles])
        while let url = walker?.nextObject() as? URL {
            if isDirectory(url) {
                if fm.fileExists(atPath: url.appendingPathComponent("sce_sys").path) { walker?.skipDescendants() }
                continue
            }
            if fileSize(url) != nil { out.append(url) }
        }
        return out.sorted { $0.path < $1.path }
    }

    private nonisolated static func groups(_ files: [URL]) -> [[URL]] {
        var used = Set<URL>()
        var out: [[URL]] = []
        let byFolder = Dictionary(grouping: files) { $0.deletingLastPathComponent().standardizedFileURL }
        for (_, siblings) in byFolder.sorted(by: { $0.key.path < $1.key.path }) {
            for cue in siblings where cue.pathExtension.lowercased() == "cue" {
                if let parts = try? NWPS1Disc.parts(for: cue, in: siblings) {
                    used.insert(cue); used.formUnion(parts)
                    out.append([cue] + parts)
                }
            }
            for list in siblings where list.pathExtension.lowercased() == "m3u" {
                guard let members = ShellComputerProbe.members(list), members.missing.isEmpty, !members.found.isEmpty, members.found.allSatisfy({ !used.contains($0) }) else { continue }
                used.insert(list); used.formUnion(members.found)
                out.append([list] + members.found)
            }
            for set in ShellComputerProbe.sets(siblings.filter { !used.contains($0) }) {
                used.formUnion(set)
                out.append(set)
            }
            for file in siblings where !used.contains(file) { out.append([file]) }
        }
        return out
    }

    private nonisolated static func identical(_ a: URL, _ b: URL) -> Bool {
        guard let sa = fileSize(a), sa == fileSize(b), let ha = try? FileHandle(forReadingFrom: a), let hb = try? FileHandle(forReadingFrom: b) else { return false }
        defer { try? ha.close(); try? hb.close() }
        while true {
            let x = (try? ha.read(upToCount: 4 << 20)) ?? nil, y = (try? hb.read(upToCount: 4 << 20)) ?? nil
            if x != y { return false }
            if x == nil || x!.isEmpty { return true }
        }
    }

    enum Delivery { case placed(URL), present(URL), refused }

    nonisolated static func deliver(_ group: [URL], kind: Kind, move: Bool) throws -> Delivery {
        let fm = FileManager.default
        guard let entry = group.first else { return .refused }
        var folder: URL
        switch kind {
        case .cartridge(let system): guard let f = NWStorage.retroGames(system.rawValue) else { return .refused }; folder = f
        case .computer(let systems): guard systems.count == 1, let f = NWStorage.retroGames(systems[0].rawValue) else { return .refused }; folder = f
        case .ps1: folder = NWStorage.retroGames("ps1")!
        case .other(let f): folder = f
        case .none: return .refused
        }
        if case .other(let f) = kind, group.contains(where: { ShellDecryptedOnly.refuses($0, name: $0.lastPathComponent, root: f) }) { return .refused }
        if group.count > 1 || entry.pathExtension.lowercased() == "cue" {
            var stem = entry.deletingPathExtension().lastPathComponent
            if case .computer = kind { stem = ShellComputerProbe.title(group) }
            var set = folder.appendingPathComponent(stem, isDirectory: true)
            if fm.fileExists(atPath: set.path) {
                if group.allSatisfy({ identical($0, set.appendingPathComponent($0.lastPathComponent)) }) {
                    return .present(set.appendingPathComponent(entry.lastPathComponent))
                }
                set = NWStorageLinks.freeName(set)
            }
            if move, entry.deletingLastPathComponent().standardizedFileURL == set.standardizedFileURL { return .placed(entry) }
            try fm.createDirectory(at: set, withIntermediateDirectories: true)
            for file in group {
                let target = set.appendingPathComponent(file.lastPathComponent)
                if move { try fm.moveItem(at: file, to: target) } else { try copy(file, to: target) }
            }
            if move { removeEmptyImportFolder(entry.deletingLastPathComponent()) }
            return .placed(set.appendingPathComponent(entry.lastPathComponent))
        }
        try fm.createDirectory(at: folder, withIntermediateDirectories: true)
        var name = entry.lastPathComponent
        if case .cartridge = kind, let ext = cartridgeExtension(entry), ext != entry.pathExtension.lowercased() {
            name = entry.deletingPathExtension().lastPathComponent + "." + ext
        }
        var target = folder.appendingPathComponent(name)
        if fm.fileExists(atPath: target.path) {
            if identical(entry, target) { return .present(target) }
            target = NWStorageLinks.freeName(target)
        }
        if move { try fm.moveItem(at: entry, to: target); removeEmptyImportFolder(entry.deletingLastPathComponent()) }
        else { try copy(entry, to: target) }
        return .placed(target)
    }

    private nonisolated static func removeEmptyImportFolder(_ folder: URL) {
        let inbox = NWStorage.importFolder.standardizedFileURL.resolvingSymlinksInPath().path + "/"
        guard folder.standardizedFileURL.resolvingSymlinksInPath().path.hasPrefix(inbox) else { return }
        rmdir(folder.path)
    }

    private nonisolated static func copy(_ source: URL, to target: URL) throws {
        try NWPS2Files.place(source, at: target)
    }

    private nonisolated static func extract(_ archive: URL, into folder: URL) throws -> [URL] {
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let members = try NWCollectionArchiveReader.extract(archive, into: folder)
        var out: [URL] = []
        let named = folder.appendingPathComponent("named", isDirectory: true)
        try FileManager.default.createDirectory(at: named, withIntermediateDirectories: true)
        for member in members {
            guard let source = member.temporaryURL else { continue }
            let name = (member.name as NSString).lastPathComponent
            guard !name.isEmpty, !name.hasPrefix(".") else { continue }
            var target = named.appendingPathComponent(name)
            if FileManager.default.fileExists(atPath: target.path) { target = NWStorageLinks.freeName(target) }
            try FileManager.default.moveItem(at: source, to: target)
            out.append(target)
        }
        return out
    }

    static func place(_ urls: [URL], library: GameLibrary) async -> NWRetroReport {
        let known = Set(library.games.map(\.id))
        let keepPacked = UserDefaults.standard.bool(forKey: "nw.retro.keep-packed")
        return await Task.detached(priority: .userInitiated) {
            var report = NWRetroReport()
            let scoped = urls.filter { $0.startAccessingSecurityScopedResource() }
            defer { scoped.forEach { $0.stopAccessingSecurityScopedResource() } }
            let temporary = FileManager.default.temporaryDirectory.appendingPathComponent("NWRetroImport-" + UUID().uuidString, isDirectory: true)
            defer { try? FileManager.default.removeItem(at: temporary) }
            var files: [URL] = []
            var fromArchive: [URL: URL] = [:]
            var systemArchives = Set<URL>()
            for url in urls {
                if isDirectory(url) { files += Self.files(in: url, recursive: true); continue }
                guard archives.contains(url.pathExtension.lowercased()) else { files.append(url); continue }
                if keepPacked, url.pathExtension.lowercased() == "zip", let system = packedCartridge(url) {
                    do {
                        switch try deliver([url], kind: .cartridge(system), move: false) {
                        case .placed: break
                        case .present: report.present += 1
                        case .refused: report.errors.append(url.lastPathComponent + ": " + ShellDecryptedOnly.message)
                        }
                    } catch { report.errors.append(url.lastPathComponent + ": " + error.localizedDescription) }
                    continue
                }
                let folder = temporary.appendingPathComponent(UUID().uuidString, isDirectory: true)
                do {
                    let members = try extract(url, into: folder)
                    if members.isEmpty { report.leftovers.append(url) }
                    for member in members {
                        if let item = try? NWComputerFirmware.adopt(member) { report.system.append(item.title); systemArchives.insert(url); continue }
                        fromArchive[member] = url
                    }
                    files += members
                } catch { report.leftovers.append(url) }
            }
            var usedArchives = Set<URL>()
            for group in groups(files) {
                guard let entry = group.first else { continue }
                var kind = detect(entry)
                if case .computer(let systems) = kind, systems.count > 1 {
                    guard let chosen = await ShellComputerChoice.shared.ask(ShellComputerProbe.title(group), systems) else {
                        if let archive = fromArchive[entry] { usedArchives.insert(archive) }
                        report.unknown.append(entry.lastPathComponent)
                        continue
                    }
                    kind = .computer([chosen])
                }
                if kind == .none {
                    guard fromArchive[entry] == nil else { continue }
                    if let problem = ShellImportVerdicts.shared.cached(entry)?.problem, problem != .unknown {
                        report.errors.append(ShellImportRouting.message(problem, url: entry, target: ShellImportVerdicts.shared.cached(entry)?.target))
                    } else if let reason = computerFailure(entry) ?? cartridgeFailure(entry) {
                        report.errors.append(entry.lastPathComponent + ": " + reason)
                    } else if gameExtensions.contains(entry.pathExtension.lowercased()) { report.unknown.append(entry.lastPathComponent) }
                    continue
                }
                if let archive = fromArchive[entry] { usedArchives.insert(archive) }
                if case .cartridge = kind, let id = contentID(entry), known.contains(id) { report.present += 1; continue }
                if case .computer = kind, group.count == 1, let id = NWComputerSet.identity(entry), known.contains(id) { report.present += 1; continue }
                do {
                    switch try deliver(group, kind: kind, move: fromArchive[entry] != nil) {
                    case .placed: break
                    case .present: report.present += 1
                    case .refused: report.errors.append(entry.lastPathComponent + ": " + ShellDecryptedOnly.message)
                    }
                } catch { report.errors.append(entry.lastPathComponent + ": " + error.localizedDescription) }
            }
            for archive in Set(fromArchive.values) where !usedArchives.contains(archive) && !systemArchives.contains(archive) && !report.leftovers.contains(archive) {
                report.leftovers.append(archive)
            }
            return report
        }.value
    }

    private nonisolated static func packedCartridge(_ url: URL) -> GameSystem? {
        guard let (data, info) = NWRetroPack.load(url, limit: 512 * 1024 * 1024) else { return nil }
        let ext = (info.member as NSString).pathExtension.lowercased()
        var bytes = data
        if (["sfc", "smc"].contains(ext) && bytes.count % 32768 == 512) || (["pce", "sgx"].contains(ext) && bytes.count % 8192 == 512) {
            bytes = Data(bytes.dropFirst(512))
        }
        guard let system = try? CartridgeInfo.inspect(bytes, extension: ext).system, bytes.count <= NWRetroPack.memoryLimit(system) else { return nil }
        return system
    }

    private nonisolated static func contentID(_ url: URL) -> String? {
        let ext = url.pathExtension.lowercased()
        guard var data = try? Data(contentsOf: url, options: .mappedIfSafe) else { return nil }
        if (["sfc", "smc"].contains(ext) && data.count % 32768 == 512) || (["pce", "sgx"].contains(ext) && data.count % 8192 == 512) {
            data = Data(data.dropFirst(512))
        }
        return NWRetroHash.sha256(data)
    }

    private struct Stamp: Codable, Equatable { var size: Int; var modified: Double }

    private nonisolated static func sortInbox() -> (moved: Int, left: [String], errors: [String]) {
        let fm = FileManager.default
        let keepPacked = UserDefaults.standard.bool(forKey: "nw.retro.keep-packed")
        let documents = NWStorage.documents
        var seen = (try? JSONDecoder().decode([String: Stamp].self, from: Data(contentsOf: inboxURL))) ?? [:]
        var candidates: [URL] = []
        let inbox = NWStorage.importFolder
        if !fm.fileExists(atPath: inbox.appendingPathComponent("manifest.json").path) { candidates += files(in: inbox, recursive: true) }
        let extensions = gameExtensions
        candidates += (files(in: documents, recursive: false) + files(in: documents.appendingPathComponent(NWStorage.Kind.games.rawValue), recursive: false))
            .filter { extensions.contains($0.pathExtension.lowercased()) }
        var moved = 0, left: [String] = [], errors: [String] = []
        var now: [String: Stamp] = [:]
        let temporary = fm.temporaryDirectory.appendingPathComponent("NWRetroInbox-" + UUID().uuidString, isDirectory: true)
        defer { try? fm.removeItem(at: temporary) }
        func stamp(_ url: URL) -> Stamp { Stamp(size: fileSize(url) ?? 0, modified: modified(url)) }
        func remember(_ url: URL, note: Bool) {
            guard let key = relative(url) else { return }
            now[key] = stamp(url)
            if note && extensions.contains(url.pathExtension.lowercased()) { left.append(url.lastPathComponent) }
        }
        for group in groups(candidates) {
            guard let entry = group.first, let key = relative(entry) else { continue }
            if let old = seen[key], old == stamp(entry) {
                now[key] = old
                if extensions.contains(entry.pathExtension.lowercased()) && !archives.contains(entry.pathExtension.lowercased()) && detect(entry) == .none { left.append(entry.lastPathComponent) }
                continue
            }
            if keepPacked, entry.pathExtension.lowercased() == "zip", let system = packedCartridge(entry),
               let result = try? deliver([entry], kind: .cartridge(system), move: true) {
                if case .placed = result { moved += 1 }
                continue
            }
            if archives.contains(entry.pathExtension.lowercased()) {
                let folder = temporary.appendingPathComponent(UUID().uuidString, isDirectory: true)
                guard let members = try? extract(entry, into: folder), !members.isEmpty else { remember(entry, note: true); continue }
                var any = false
                for member in groups(members) {
                    guard let first = member.first else { continue }
                    let kind = detect(first)
                    guard kind != .none, let result = try? deliver(member, kind: kind, move: true) else { continue }
                    if case .refused = result { continue }
                    if case .placed = result { moved += 1 }
                    any = true
                }
                remember(entry, note: !any)
                continue
            }
            let kind = detect(entry)
            guard kind != .none else { group.forEach { remember($0, note: $0 == entry) }; continue }
            do {
                switch try deliver(group, kind: kind, move: true) {
                case .placed: moved += 1
                case .present, .refused: group.forEach { remember($0, note: $0 == entry) }
                }
            } catch { errors.append(entry.lastPathComponent + ": " + error.localizedDescription) }
        }
        seen = now
        try? fm.createDirectory(at: NWStorage.layoutState, withIntermediateDirectories: true)
        try? JSONEncoder().encode(seen).write(to: inboxURL, options: .atomic)
        return (moved, left, errors)
    }

    private static var syncing = false
    private static var failed: [String: Stamp] = [:]
    private(set) static var leftInInbox: [String] = []

    static func sync(_ library: GameLibrary, again: Bool = false) async -> NWRetroReport {
        var report = NWRetroReport()
        guard !syncing, !library.locked else { return report }
        syncing = true
        defer { syncing = false; ShellImportVerdicts.shared.unload() }
        if again { failed = [:] }
        let inbox = await Task.detached(priority: .utility) { sortInbox() }.value
        leftInInbox = inbox.left
        report.errors += inbox.errors

        var all = records
        var seen = Set<String>()
        var present = Set<String>()
        var moved = true
        for _ in 0..<2 where moved {
            moved = false
            for system in consoles {
                guard let folder = folder(system) else { continue }
                let found = await Task.detached(priority: .utility) { groups(files(in: folder, recursive: true)) }.value
                for group in found {
                    guard let entry = group.first, let key = relative(entry) else { continue }
                    let paths = group.compactMap(relative)
                    let size = group.compactMap(fileSize).reduce(0, +), changed = group.map(modified).max() ?? 0
                    if let old = all[key], old.files == paths, old.size == size, old.modified == changed,
                       library.games.contains(where: { $0.id == old.id }) {
                        seen.insert(old.id); present.formUnion(paths); continue
                    }
                    let stamp = Stamp(size: size, modified: changed)
                    if failed[key] == stamp { report.skipped += 1; continue }
                    func refuse(_ error: any Error) {
                        report.errors.append(entry.lastPathComponent + ": " + error.localizedDescription)
                        if !(error is CancellationError) { failed[key] = stamp }
                    }
                    let ext = entry.pathExtension.lowercased()
                    if system.isComputer, archives.contains(ext) {
                        do {
                            let place = FileManager.default.temporaryDirectory.appendingPathComponent("NWComputer-" + UUID().uuidString, isDirectory: true)
                            defer { try? FileManager.default.removeItem(at: place) }
                            let inside = try await Task.detached(priority: .utility) { () -> [([URL], [GameSystem])] in
                                groups(try extract(entry, into: place)).map { ($0, $0.first.map(computers) ?? []) }.filter { !$0.1.isEmpty }
                            }.value
                            if inside.count == 1, inside[0].1.contains(system) {
                                let title = inside[0].0.count > 1 ? ShellComputerProbe.title(inside[0].0) : entry.deletingPathExtension().lastPathComponent
                                let result = try await library.addComputer(ShellComputerProbe.disks(inside[0].0), title: title, system: system)
                                if result.added { report.added += 1 } else if !seen.contains(result.game.id) { report.present += 1 }
                                if result.game.system != system { library.changeSystem(result.game, to: system) }
                                all[key] = Entry(id: result.game.id, files: paths, size: size, modified: changed)
                                seen.insert(result.game.id); present.formUnion(paths)
                                continue
                            }
                            failed[key] = stamp
                            if inside.isEmpty { report.unknown.append(entry.lastPathComponent); continue }
                            for (files, systems) in inside {
                                let target = systems.contains(system) ? system : systems[0]
                                if case .placed = try await Task.detached(priority: .utility, operation: { try deliver(files, kind: .computer([target]), move: true) }).value { moved = true }
                            }
                        } catch { refuse(error) }
                        continue
                    }
                    if system == .ps1, ext == "chd" || ext == "nwdiscs", group.count == 1 {
                        do {
                            let title = entry.deletingPathExtension().lastPathComponent
                            let result = ext == "chd" ? try await library.addPS1Packed(entry, title: title)
                                : try await library.addPS1Set(entry, title: title)
                            if result.added { report.added += 1 } else if !seen.contains(result.game.id) { report.present += 1 }
                            all[key] = Entry(id: result.game.id, files: paths, size: size, modified: changed)
                            seen.insert(result.game.id); present.formUnion(paths)
                        } catch {
                            refuse(error)
                        }
                        continue
                    }
                    if ext == "zip", group.count == 1,
                       let packed = await Task.detached(priority: .utility, operation: { NWRetroPack.inspect(entry) }).value {
                        do {
                            let game: LibraryGame
                            if let id = packed.id, let known = library.games.first(where: { $0.id == id && $0.bytes == packed.bytes }) {
                                game = known
                            } else {
                                let before = library.games.count
                                game = try await library.importPacked(entry, titleOverride: entry.deletingPathExtension().lastPathComponent)
                                if library.games.count > before { report.added += 1 } else if !seen.contains(game.id) { report.present += 1 }
                            }
                            if game.system != system, !alternatives(game.system, system) {
                                _ = try await Task.detached(priority: .utility) { try deliver(group, kind: .cartridge(game.system), move: true) }.value
                                moved = true
                                continue
                            }
                            if game.system != system { library.changeSystem(game, to: system) }
                            let current = library.games.first { $0.id == game.id } ?? game
                            if library.isPacked(current) { shareBlocks(entry, with: library.packedURL(current), bytes: fileSize(entry) ?? -1, sameContents: true) }
                            all[key] = Entry(id: game.id, files: paths, size: size, modified: changed)
                            seen.insert(game.id); present.formUnion(paths)
                        } catch {
                            refuse(error)
                        }
                        continue
                    }
                    guard gameExtensions.contains(ext), !archives.contains(ext) else { continue }
                    let kind = await Task.detached(priority: .utility) { detect(entry) }.value
                    let misplaced: Bool
                    switch kind {
                    case .other: misplaced = true
                    case .ps1: misplaced = system != .ps1
                    case .computer(let systems): misplaced = systems.count == 1 && systems[0] != system
                    case .cartridge(let detected): misplaced = system == .ps1 || system.isComputer || (detected != system && !alternatives(detected, system))
                    case .none: misplaced = false
                    }
                    do {
                        if misplaced {
                            _ = try await Task.detached(priority: .utility) { try deliver(group, kind: kind, move: true) }.value
                            moved = true
                            continue
                        }
                        switch kind {
                        case .none, .other:
                            report.unknown.append(entry.lastPathComponent)
                        case .computer(let systems):
                            guard systems.contains(system) else { report.unknown.append(entry.lastPathComponent); continue }
                            let result = try await library.addComputer(ShellComputerProbe.disks(group), title: ShellComputerProbe.title(group), system: system)
                            if result.added { report.added += 1 } else if !seen.contains(result.game.id) { report.present += 1 }
                            if result.game.system != system { library.changeSystem(result.game, to: system) }
                            all[key] = Entry(id: result.game.id, files: paths, size: size, modified: changed)
                            seen.insert(result.game.id); present.formUnion(paths)
                        case .ps1:
                            let parts = Array(group.dropFirst())
                            let result = try await library.addPS1(entry, parts: ext == "cue" ? parts : [entry])
                            if result.added { report.added += 1 } else if !seen.contains(result.game.id) { report.present += 1 }
                            all[key] = Entry(id: result.game.id, files: paths, size: size, modified: changed)
                            seen.insert(result.game.id); present.formUnion(paths)
                        case .cartridge:
                            let before = library.games.count
                            let game = try await library.importFile(entry, titleOverride: entry.deletingPathExtension().lastPathComponent)
                            if library.games.count > before { report.added += 1 } else if !seen.contains(game.id) { report.present += 1 }
                            if game.system != system, library.alternativeSystems(for: game).contains(system) { library.changeSystem(game, to: system) }
                            let current = library.games.first { $0.id == game.id } ?? game
                            if !library.isPacked(current) { shareBlocks(entry, with: library.romURL(current), bytes: game.bytes) }
                            all[key] = Entry(id: game.id, files: paths, size: size, modified: changed)
                            seen.insert(game.id); present.formUnion(paths)
                        }
                    } catch {
                        refuse(error)
                    }
                }
            }
        }
        for (key, entry) in all where !present.contains(key) && !moved {
            all[key] = nil
            let gone = entry.files.allSatisfy { !FileManager.default.fileExists(atPath: NWStorage.documents.appendingPathComponent($0).path) }
            if gone, !seen.contains(entry.id), library.games.contains(where: { $0.id == entry.id && !$0.isDemo }) { library.remove(entry.id) }
        }
        let listed = Set(all.values.map(\.id))
        for game in library.games where !game.isDemo && !listed.contains(game.id) && !seen.contains(game.id) {
            if let published = publish(game, library: library) { all[published.0] = published.1 }
        }
        records = all
        return report
    }

    private static func shareBlocks(_ visible: URL, with engine: URL, bytes: Int, sameContents: Bool = false) {
        guard fileSize(visible) == bytes, fileSize(engine) == bytes else { return }
        if sameContents, (try? Data(contentsOf: visible, options: .alwaysMapped)) != (try? Data(contentsOf: engine, options: .alwaysMapped)) { return }
        let pending = engine.deletingLastPathComponent().appendingPathComponent(".clone-" + UUID().uuidString)
        do {
            try FileManager.default.copyItem(at: visible, to: pending)
            guard rename(pending.path, engine.path) == 0 else { throw CocoaError(.fileWriteUnknown) }
        } catch { try? FileManager.default.removeItem(at: pending) }
    }

    private nonisolated static func unused(_ url: URL) -> URL {
        var info = stat()
        return lstat(url.path, &info) == 0 ? NWStorageLinks.freeName(url) : url
    }

    static func safeName(_ title: String) -> String {
        let clean = title.components(separatedBy: CharacterSet(charactersIn: "/:\\\0")).joined(separator: "-").trimmingCharacters(in: .whitespacesAndNewlines)
        return clean.isEmpty || clean.hasPrefix(".") ? "Game" : String(clean.prefix(120))
    }

    private static func publish(_ game: LibraryGame, library: GameLibrary) -> (String, Entry)? {
        let fm = FileManager.default
        guard let folder = folder(game.system) else { return nil }
        let source = library.romURL(game)
        do {
            try fm.createDirectory(at: folder, withIntermediateDirectories: true)
            var created: [URL]
            if game.system == .ps1 {
                let packed = source.appendingPathComponent("disc.chd"), set = source.appendingPathComponent(NWPS1Set.fileName)
                if fm.fileExists(atPath: set.path) {
                    let target = unused(folder.appendingPathComponent(safeName(game.title) + ".nwdiscs"))
                    try copy(set, to: target)
                    created = [target]
                } else if fm.fileExists(atPath: packed.path) {
                    let target = unused(folder.appendingPathComponent(safeName(game.title) + ".chd"))
                    try copy(packed, to: target)
                    created = [target]
                } else {
                    guard let disc = ps1Files(source, title: safeName(game.title), folder: folder) else { return nil }
                    created = disc
                }
            } else if game.system.isComputer {
                let disks = NWComputerSet.disks(source)
                guard !disks.isEmpty, disks.allSatisfy({ fileSize($0) != nil }) else { return nil }
                if disks.count == 1 {
                    let target = unused(folder.appendingPathComponent(safeName(game.title) + "." + disks[0].pathExtension))
                    try copy(disks[0], to: target)
                    created = [target]
                } else {
                    let set = unused(folder.appendingPathComponent(safeName(game.title), isDirectory: true))
                    try fm.createDirectory(at: set, withIntermediateDirectories: true)
                    let list = set.appendingPathComponent(safeName(game.title) + ".m3u")
                    try Data((disks.map(\.lastPathComponent).joined(separator: "\n") + "\n").utf8).write(to: list, options: .atomic)
                    created = [list]
                    for disk in disks {
                        let target = set.appendingPathComponent(disk.lastPathComponent)
                        try copy(disk, to: target)
                        created.append(target)
                    }
                }
            } else {
                let stored = library.storedURL(game)
                guard fileSize(stored) != nil else { return nil }
                let packed = stored != source
                let target = unused(folder.appendingPathComponent(safeName(game.title) + "." + game.system.romExtension + (packed ? ".zip" : "")))
                try copy(stored, to: target)
                created = [target]
            }
            guard let key = relative(created[0]) else { return nil }
            return (key, Entry(id: game.id, files: created.compactMap(relative), size: created.compactMap(fileSize).reduce(0, +),
                               modified: created.map(modified).max() ?? 0))
        } catch { return nil }
    }

    static func ps1Files(_ disc: URL, title: String, folder: URL) -> [URL]? {
        guard let layout = try? String(contentsOf: disc.appendingPathComponent("layout.txt"), encoding: .utf8) else { return nil }
        let lines = layout.split(separator: "\n").map { $0.split(separator: " ").compactMap { Int($0) } }
        guard let head = lines.first, head.count == 3, (1...99).contains(head[1]) else { return nil }
        let sector = head[0], count = head[1], tracks = Array(lines.dropFirst().prefix(head[2]))
        let parts = (0..<count).map { disc.appendingPathComponent("part\($0)") }
        let sizes = parts.compactMap(fileSize)
        guard sizes.count == count else { return nil }
        let fm = FileManager.default
        if tracks.isEmpty && count == 1 {
            let target = unused(folder.appendingPathComponent(title + (sector == 2048 ? ".iso" : ".bin")))
            guard (try? copy(parts[0], to: target)) != nil else { return nil }
            return [target]
        }
        let set = unused(folder.appendingPathComponent(title, isDirectory: true))
        var starts = [0]
        for size in sizes.dropLast() { starts.append(starts.last! + size / sector) }
        func msf(_ lba: Int) -> String { String(format: "%02d:%02d:%02d", lba / 4500, (lba / 75) % 60, lba % 75) }
        let names = (0..<count).map { count == 1 ? title + ".bin" : title + " (Track \($0 + 1)).bin" }
        var sheet = "", current = -1
        for track in tracks where track.count == 4 {
            let part = starts.lastIndex { $0 <= track[2] } ?? 0
            if part != current { sheet += "FILE \"\(names[part])\" BINARY\n"; current = part }
            sheet += String(format: "  TRACK %02d %@\n", track[0], track[1] == 1 ? "AUDIO" : "MODE2/2352")
            if track[2] != track[3] { sheet += "    INDEX 00 " + msf(track[2] - starts[part]) + "\n" }
            sheet += "    INDEX 01 " + msf(track[3] - starts[part]) + "\n"
        }
        do {
            try fm.createDirectory(at: set, withIntermediateDirectories: true)
            var out = [set.appendingPathComponent(title + ".cue")]
            for (index, part) in parts.enumerated() {
                let target = set.appendingPathComponent(names[index])
                try copy(part, to: target)
                out.append(target)
            }
            try Data(sheet.utf8).write(to: out[0], options: .atomic)
            return out
        } catch {
            try? fm.removeItem(at: set)
            return nil
        }
    }
}

enum NWRetroHash {
    static func sha256(_ data: Data) -> String { SHA256.hash(data: data).map { String(format: "%02x", $0) }.joined() }
}
#endif
