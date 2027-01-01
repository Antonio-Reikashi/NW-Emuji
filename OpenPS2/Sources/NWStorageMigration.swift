// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

@objc(NWStorageMigration) public final class NWStorageMigration: NSObject {
    static let layoutVersion = 1
    nonisolated(unsafe) static var reorganized = false

    struct Step: Codable {
        enum Kind: String, Codable { case move, merge, removeIfEmpty }
        var kind: Kind
        var from: String
        var to: String
        var done = false
        var expanded = false
        var result: String?
    }
    struct Journal: Codable {
        var version: Int
        var started: String
        var steps: [Step]
    }
    struct Receipt: Codable {
        var version: Int
        var completed: String
        var steps: [Step]
        var renamed: [String]
        var left: [String]
        var links: [String]
        var settings: [String]
    }

    private let fm = FileManager.default
    private let home: URL
    private let journalURL: URL
    private let receiptURL: URL
    private var stopAfter: Int?
    private var log: [String] = []

    private init(home: URL) {
        self.home = home
        let state = NWStorage.layoutState
        journalURL = state.appendingPathComponent("journal.json")
        receiptURL = state.appendingPathComponent("receipt.json")
        super.init()
#if NW_TOOLS_DEV_IMPORT
        let arguments = ProcessInfo.processInfo.arguments
        if let i = arguments.firstIndex(of: "--nw-storage-stop-after"), i + 1 < arguments.count { stopAfter = Int(arguments[i + 1]) }
#endif
    }

    @objc public static func runAtLaunch() {
        NWTransfer.adoptAtLaunch()
        NWSettingsFile.startAtLaunch()
        let documents = NWStorage.documents.standardizedFileURL
        NWStorageMigration(home: documents.deletingLastPathComponent()).run()
    }

    private func run() {
        try? fm.createDirectory(at: NWStorage.layoutState, withIntermediateDirectories: true)
        let receipt = (try? Data(contentsOf: receiptURL)).flatMap { try? JSONDecoder().decode(Receipt.self, from: $0) }
        var journal: Journal
        if let data = try? Data(contentsOf: journalURL), let saved = try? JSONDecoder().decode(Journal.self, from: data) {
            journal = saved
        } else {
            let steps = plan(firstMigration: receipt == nil && NWTransfer.arrived == nil)
            if steps.isEmpty {
                let links = NWStorageLinks.ensure()
                let settings = fixEngineSettings()
                if receipt == nil || !links.isEmpty || !settings.isEmpty {
                    writeReceipt(Receipt(version: Self.layoutVersion, completed: Self.now(), steps: receipt?.steps ?? [],
                                         renamed: receipt?.renamed ?? [], left: unknownItems(), links: links, settings: settings))
                }
                return
            }
            journal = Journal(version: Self.layoutVersion, started: Self.now(), steps: steps)
            save(journal)
        }
        execute(&journal)
        if receipt == nil, journal.steps.contains(where: { $0.result == "moved" || ($0.result ?? "").hasPrefix("renamed:") }) {
            Self.reorganized = true
        }
        let links = NWStorageLinks.ensure()
        let settings = fixEngineSettings()
        var renamed = journal.steps.compactMap { step -> String? in
            guard let result = step.result, result.hasPrefix("renamed:") else { return nil }
            return step.from + " → " + String(result.dropFirst("renamed:".count))
        }
        if let earlier = receipt { renamed = earlier.renamed + renamed }
        writeReceipt(Receipt(version: Self.layoutVersion, completed: Self.now(), steps: (receipt?.steps ?? []) + journal.steps,
                             renamed: renamed, left: unknownItems(), links: links, settings: settings))
        try? fm.removeItem(at: journalURL)
    }

    private func execute(_ journal: inout Journal) {
        var index = 0
        while index < journal.steps.count {
            var step = journal.steps[index]
            if step.done { index += 1; continue }
            let from = url(step.from), to = url(step.to)
            switch step.kind {
            case .removeIfEmpty:
                step.result = removeIfEmpty(from) ? "removed" : (exists(from) ? "kept" : "missing")
                step.done = true
            case .merge where step.expanded:
                step.done = true
                step.result = "merged"
            case .move, .merge:
                guard exists(from), !isLink(from) else {
                    step.done = true
                    step.result = exists(from) ? "link" : (exists(to) ? "already" : "missing")
                    break
                }
                var target = to
                if isLink(to), isDirectory(to.resolvingSymlinksInPath()) { target = to.resolvingSymlinksInPath() }
                if exists(target) {
                    if isDirectory(from) && isDirectory(target) {
                        let children = (try? fm.contentsOfDirectory(atPath: from.path)) ?? []
                        let into = relative(target)
                        var inserted = children.sorted().map { Step(kind: .move, from: step.from + "/" + $0, to: into + "/" + $0) }
                        inserted.append(Step(kind: .removeIfEmpty, from: step.from, to: ""))
                        step.kind = .merge
                        step.expanded = true
                        journal.steps[index] = step
                        journal.steps.insert(contentsOf: inserted, at: index + 1)
                        save(journal)
                        continue
                    }
                    let free = freeName(target)
                    if move(from, free) {
                        step.result = "renamed:" + relative(free)
                    } else {
                        step.result = "failed"
                    }
                } else {
                    step.result = move(from, to) ? "moved" : "failed"
                }
                step.done = true
            }
            journal.steps[index] = step
            save(journal)
            index += 1
        }
    }

    private func move(_ from: URL, _ to: URL) -> Bool {
        try? fm.createDirectory(at: to.deletingLastPathComponent(), withIntermediateDirectories: true)
        let ok = rename(from.path, to.path) == 0
        if !ok { log.append("rename failed \(relative(from)) → \(relative(to)): errno \(errno)") }
        if ok, let remaining = stopAfter {
            if remaining <= 1 { kill(getpid(), SIGKILL) }
            stopAfter = remaining - 1
        }
        return ok
    }

    private static let documents = "Documents"
    private static let engines = "Library/Application Support/Engines"
    private static let diagnostics = "Library/Application Support/Diagnostics"
    private static let study = "Library/Application Support/Study"
    private static let staging = "Library/Application Support/StorageLayout/Staging"

    static let ps2Internal = ["inis", "cache", "covers", "gamesettings", "inputprofiles", "resources", "snaps",
                              "videos", "memcard-state-backups", "debuggerlayouts", "debuggersettings",
                              "PCSX2-iOS.ini", "PCSX2-iOS-secrets.ini", "ARMSX2-iOS.ini", "pcsx2_log.txt"]
    static let diagnosticPrefixes = ["NW3DS-", "Wayfinder", "PSPNativeSettings",
                                     "PSPPlay-", "VitaPlay-", "GCPlay-", "NWAdditionalSmoke", "NWUnifiedLauncherUI",
                                     "ShellSessionSelfTest", "AirPlay", "nw-cycle", "gc-control", "psp-control", "vita-control",
                                     "NWSaves-", "NWStoreShots"]
    static let liveTestPrefixes = ["NWUnifiedSmoke-"]
    static func isDiagnostic(_ name: String) -> Bool {
        if diagnosticPrefixes.contains(where: { name.hasPrefix($0) }) { return true }
        guard name.hasPrefix("NW"), !liveTestPrefixes.contains(where: { name.hasPrefix($0) }),
              let dash = name.firstIndex(of: "-") else { return false }
        let label = name[name.index(name.startIndex, offsetBy: 2)..<dash]
        return !label.isEmpty && label.allSatisfy { $0.isLetter || $0.isNumber }
    }
    static let studyFiles = ["WayfinderServices.plist", "WayfinderConnectivity.json"]
    static let importTypes: Set<String> = ["iso", "cso", "zso", "chd", "pbp", "elf", "img", "bin", "cue", "mdf", "gz", "gcm",
                                           "ciso", "gcz", "rvz", "wia", "3ds", "cci", "cxi", "3dsx", "app", "vpk", "rom", "zip", "7z", "rar"]
    static let kept: Set<String> = ["Games", "BIOS", "Cheats", "Mods", "Saves", "States", "Import", "Screenshots", "Inbox", "Game Conventions"]

    private func plan(firstMigration: Bool) -> [Step] {
        let d = Self.documents, e = Self.engines, g = Self.diagnostics
        var steps: [Step] = []
        func add(_ from: String, _ to: String, always: Bool = false) {
            if always || present(from) { steps.append(Step(kind: .move, from: from, to: to)) }
        }
        func viaStaging(_ from: String, _ name: String, _ to: String) {
            guard present(from) else { return }
            add(from, Self.staging + "/" + name)
            add(Self.staging + "/" + name, to, always: true)
        }
        func folder(_ kind: NWStorage.Kind, _ console: NWStorage.Console) -> String { d + "/" + kind.rawValue + "/" + console.rawValue }

        let games = ((try? fm.contentsOfDirectory(atPath: url(d + "/Games").path)) ?? []).filter { !$0.hasPrefix(".") }
        let consoles = Set(NWStorage.Console.allCases.map(\.rawValue)).union(NWStorage.retroFolders.values).union(["Switch", "Xbox 360", "Wii U", NWStorage.vitaGamesFolder])
        if firstMigration && present(d + "/Games") {
            for item in games.sorted() where !consoles.contains(item) { add(d + "/Games/" + item, folder(.games, .psp) + "/" + item) }
        }
        add(d + "/iso", folder(.games, .ps2))
        viaStaging(d + "/bios", "PS2-bios", folder(.bios, .ps2))
        add(d + "/memcards", folder(.saves, .ps2))
        add(d + "/sstates", folder(.states, .ps2))
        add(d + "/savestates", folder(.states, .ps2))
        viaStaging(d + "/cheats", "PS2-cheats", folder(.cheats, .ps2))
        add(d + "/textures", folder(.mods, .ps2) + "/textures")
        add(d + "/patches", folder(.mods, .ps2) + "/patches")
        for name in Self.ps2Internal { add(d + "/" + name, e + "/PCSX2/" + name) }
        let psp = e + "/PSP"
        if present(d + "/PSP") {
            add(d + "/PSP", psp)
            add(psp + "/SAVEDATA", folder(.saves, .psp), always: true)
            add(psp + "/PPSSPP_STATE", folder(.states, .psp), always: true)
            add(psp + "/Cheats", folder(.cheats, .psp), always: true)
            add(psp + "/GAME", folder(.games, .psp), always: true)
            add(psp + "/TEXTURES", folder(.mods, .psp), always: true)
        }
        add(d + "/PAUTH", e + "/PSP/PAUTH")
        add(d + "/EXDATA", e + "/PSP/EXDATA")
        if present(d + "/Vita") {
            let vita = e + "/Vita"
            add(d + "/Vita", vita)
            add(vita + "/cheats", folder(.cheats, .vita), always: true)
            add(vita + "/shared/textures", folder(.mods, .vita) + "/textures", always: true)
            let own = NWStorage.vitaCopies[1].own
            for name in children(d + "/Vita/patch") where !own.contains(name) {
                add(vita + "/patch/" + name, folder(.mods, .vita) + "/patch/" + name, always: true)
            }
        }
        add(d + "/GameCube", folder(.games, .gc))
        add(d + "/Wii", folder(.games, .wii))
        if present(d + "/Dolphin") {
            let dolphin = e + "/Dolphin"
            add(d + "/Dolphin", dolphin)
            add(dolphin + "/GC", folder(.saves, .gc), always: true)
            add(dolphin + "/Wii/title/00010000", folder(.saves, .wii), always: true)
            add(dolphin + "/Load/Riivolution", folder(.mods, .wii) + "/Riivolution", always: true)
            for name in children(d + "/Dolphin/GameSettings") {
                add(dolphin + "/GameSettings/" + name, folder(.cheats, NWStorage.dolphinConsole(gameID: name)) + "/" + name, always: true)
            }
            for name in children(d + "/Dolphin/Load/Textures") {
                add(dolphin + "/Load/Textures/" + name, folder(.mods, NWStorage.dolphinConsole(gameID: name)) + "/Textures/" + name, always: true)
            }
            let states = (try? fm.contentsOfDirectory(atPath: url(d + "/Dolphin/StateSaves").path)) ?? []
            for name in states.sorted() {
                add(dolphin + "/StateSaves/" + name, folder(.states, NWStorage.dolphinConsole(gameID: name)) + "/" + name, always: true)
            }
            if !states.isEmpty { steps.append(Step(kind: .removeIfEmpty, from: dolphin + "/StateSaves", to: "")) }
        }
        add(d + "/3DS/Benchmarks", g + "/3DS/Benchmarks")
        let azahar = e + "/3DS/User/Azahar"
        let had3DS = present(d + "/3DS") || present(d + "/Azahar")
        add(d + "/3DS", e + "/3DS")
        add(d + "/Azahar", azahar)
        if had3DS {
            add(azahar + "/sdmc", folder(.saves, .n3ds), always: true)
            add(azahar + "/cheats", folder(.cheats, .n3ds), always: true)
            if NWStorage.n3dsSystemFolder { add(azahar + "/sysdata", folder(.bios, .n3ds), always: true) }
            add(azahar + "/load", folder(.mods, .n3ds), always: true)
            add(e + "/3DS/User/States", folder(.states, .n3ds), always: true)
        }
        add(d + "/ExperimentalGames/3ds", folder(.games, .n3ds))
        add(d + "/ExperimentalGames/psv", d + "/Import")
        if present(d + "/ExperimentalGames") { steps.append(Step(kind: .removeIfEmpty, from: d + "/ExperimentalGames", to: "")) }
        for (kind, name) in [(NWStorage.Kind.bios, "BIOS"), (.cheats, "Cheats")] where !firstMigration || !present(d + "/" + name.lowercased()) {
            for item in ((try? fm.contentsOfDirectory(atPath: url(d + "/" + name).path)) ?? []).sorted() where !item.hasPrefix(".") {
                let path = d + "/" + name + "/" + item
                if !isDirectory(url(path)) && !isLink(url(path)) { add(path, folder(kind, .ps2) + "/" + item) }
            }
        }
        add(d + "/GameLibrary", e + "/Collection/GameLibrary")
        add(d + "/Incoming", d + "/Import")
        add(d + "/Da importare", d + "/Import")
        add(d + "/logs", g + "/logs")
        add(d + "/WayfinderStudy", Self.study + "/WayfinderStudy")
        let loose = firstMigration ? (try? fm.contentsOfDirectory(atPath: url(d).path)) ?? [] : []
        for name in loose.sorted() where !name.hasPrefix(".") {
            let item = url(d + "/" + name)
            guard !isDirectory(item), !isLink(item) else { continue }
            if Self.studyFiles.contains(name) { add(d + "/" + name, Self.study + "/" + name) }
            else if Self.importTypes.contains((name as NSString).pathExtension.lowercased()) { add(d + "/" + name, d + "/Import/" + name) }
            else if Self.isDiagnostic(name) { add(d + "/" + name, g + "/" + name) }
        }
        return steps
    }

    private func unknownItems() -> [String] {
        ((try? fm.contentsOfDirectory(atPath: NWStorage.documents.path)) ?? []).filter { !$0.hasPrefix(".") && !Self.kept.contains($0) }.sorted()
    }

    private func fixEngineSettings() -> [String] {
        var changes: [String] = []
        for name in ["PCSX2-iOS.ini", "ARMSX2-iOS.ini"] {
            let ini = NWStorage.ps2Engine.appendingPathComponent(name)
            guard let text = try? String(contentsOf: ini, encoding: .utf8) else { continue }
            var section = "", changed = false
            var lines: [String] = []
            for line in text.components(separatedBy: "\n") {
                let trimmed = line.trimmingCharacters(in: .whitespaces)
                if trimmed.hasPrefix("[") { section = trimmed; lines.append(line); continue }
                guard let eq = trimmed.firstIndex(of: "=") else { lines.append(line); continue }
                let key = trimmed[..<eq].trimmingCharacters(in: .whitespaces)
                let value = trimmed[trimmed.index(after: eq)...].trimmingCharacters(in: .whitespaces)
                if section == "[Folders]", value.hasPrefix("/"), value.contains("/Documents") {
                    changes.append("\(name) [Folders] \(key) removed (\(value))"); changed = true; continue
                }
                if section == "[GameISO]", key == "BootISO", value.hasPrefix("/"), let range = value.range(of: "/Documents/iso/") {
                    let relative = String(value[range.upperBound...])
                    changes.append("\(name) [GameISO] BootISO → \(relative)"); changed = true
                    lines.append("BootISO = " + relative); continue
                }
                lines.append(line)
            }
            if changed { try? lines.joined(separator: "\n").write(to: ini, atomically: true, encoding: .utf8) }
        }
        return changes
    }

    private func url(_ relative: String) -> URL { home.appendingPathComponent(relative) }
    private func relative(_ url: URL) -> String {
        let path = url.standardizedFileURL.path
        for base in [home.standardizedFileURL.path, home.resolvingSymlinksInPath().path].map({ $0 + "/" }) where path.hasPrefix(base) {
            return String(path.dropFirst(base.count))
        }
        let resolved = url.resolvingSymlinksInPath().path, base = home.resolvingSymlinksInPath().path + "/"
        return resolved.hasPrefix(base) ? String(resolved.dropFirst(base.count)) : path
    }
    private func children(_ relative: String) -> [String] {
        ((try? fm.contentsOfDirectory(atPath: url(relative).path)) ?? []).filter { !$0.hasPrefix(".") }.sorted()
    }
    private func present(_ relative: String) -> Bool {
        let item = url(relative)
        guard exists(item) else { return false }
        return ((try? fm.contentsOfDirectory(atPath: item.deletingLastPathComponent().path)) ?? []).contains(item.lastPathComponent)
    }
    private func exists(_ url: URL) -> Bool { var info = stat(); return lstat(url.path, &info) == 0 }
    private func isLink(_ url: URL) -> Bool { var info = stat(); return lstat(url.path, &info) == 0 && (info.st_mode & S_IFMT) == S_IFLNK }
    private func isDirectory(_ url: URL) -> Bool { var info = stat(); return lstat(url.path, &info) == 0 && (info.st_mode & S_IFMT) == S_IFDIR }
    private func removeIfEmpty(_ url: URL) -> Bool { isDirectory(url) && rmdir(url.path) == 0 }

    private func freeName(_ url: URL) -> URL { NWStorageLinks.freeName(url) }

    private func save(_ journal: Journal) {
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
        if let data = try? encoder.encode(journal) { try? data.write(to: journalURL, options: .atomic) }
    }
    private func writeReceipt(_ value: Receipt) {
        var value = value
        if !log.isEmpty { value.renamed += log }
        let encoder = JSONEncoder()
        encoder.outputFormatting = [.prettyPrinted, .sortedKeys]
        if let data = try? encoder.encode(value) { try? data.write(to: receiptURL, options: .atomic) }
    }
    private static func now() -> String { ISO8601DateFormatter().string(from: Date()) }
}

enum NWStorageLinks {
    @discardableResult
    static func ensure() -> [String] {
        let fm = FileManager.default
        var changes: [String] = []
        for (kind, consoles) in NWStorage.visible {
            for console in consoles where NWStorage.built(console) {
                try? fm.createDirectory(at: NWStorage.folder(kind, console), withIntermediateDirectories: true)
            }
        }
        try? fm.createDirectory(at: NWStorage.importFolder, withIntermediateDirectories: true)
#if NW_EMUJI_RETRO
        for system in NWStorage.retroFolders.keys {
#if !NW_NATIVE_N64
            if system == "n64" { continue }
#endif
            if let computer = GameSystem(rawValue: system), computer.isComputer, !NWComputers.available(computer) { continue }
            if let folder = NWStorage.retroGames(system) { try? fm.createDirectory(at: folder, withIntermediateDirectories: true) }
        }
#endif
        for (link, target) in NWStorage.links {
            try? fm.createDirectory(at: target, withIntermediateDirectories: true)
            let wanted = relativePath(from: link.deletingLastPathComponent(), to: target)
            var info = stat()
            if lstat(link.path, &info) == 0 {
                switch info.st_mode & S_IFMT {
                case S_IFLNK:
                    if (try? fm.destinationOfSymbolicLink(atPath: link.path)) == wanted { continue }
                    unlink(link.path)
                    changes.append("relinked " + link.lastPathComponent)
                case S_IFDIR:
                    merge(link, into: target, changes: &changes)
                    guard rmdir(link.path) == 0 else { changes.append("kept folder " + link.path); continue }
                default:
                    changes.append("kept file " + link.path); continue
                }
            } else {
                try? fm.createDirectory(at: link.deletingLastPathComponent(), withIntermediateDirectories: true)
            }
            if symlink(wanted, link.path) == 0 { changes.append("linked " + link.lastPathComponent) }
        }
        changes += shared()
        changes += vitaCopies()
        changes += NWVitaGames.sync()
        if !NWStorage.n3dsSystemFolder, NWStorage.built(.n3ds), (try? fm.destinationOfSymbolicLink(atPath: NWStorage.n3dsSysdata.path)) != nil {
            if unlink(NWStorage.n3dsSysdata.path) == 0 { changes.append("unlinked sysdata") }
        }
        return changes
    }

    @discardableResult
    static func shared() -> [String] {
        let fm = FileManager.default
        var changes: [String] = []
        for (folder, gc, wii) in NWStorage.sharedLinks {
            try? fm.createDirectory(at: gc, withIntermediateDirectories: true)
            try? fm.createDirectory(at: wii, withIntermediateDirectories: true)
            var info = stat()
            if lstat(folder.path, &info) == 0 && (info.st_mode & S_IFMT) == S_IFLNK { unlink(folder.path) }
            try? fm.createDirectory(at: folder, withIntermediateDirectories: true)
            for name in (try? fm.contentsOfDirectory(atPath: folder.path)) ?? [] {
                let item = folder.appendingPathComponent(name)
                guard lstat(item.path, &info) == 0 else { continue }
                if (info.st_mode & S_IFMT) == S_IFLNK {
                    var target = stat()
                    if stat(item.path, &target) != 0 { unlink(item.path); changes.append("unlinked " + name) }
                    continue
                }
                let console = NWStorage.dolphinConsole(gameID: name)
                var to = (console == .wii ? wii : gc).appendingPathComponent(name)
                var other = stat()
                if lstat(to.path, &other) == 0 { to = freeName(to) }
                if rename(item.path, to.path) == 0 { changes.append("moved " + name + " to " + console.rawValue) }
            }
            for source in [gc, wii] {
                for name in ((try? fm.contentsOfDirectory(atPath: source.path)) ?? []).sorted() where !name.hasPrefix(".") {
                    let link = folder.appendingPathComponent(name)
                    guard lstat(link.path, &info) != 0 else { continue }
                    if symlink(relativePath(from: folder, to: source.appendingPathComponent(name)), link.path) == 0 { changes.append("linked " + name) }
                }
            }
        }
        return changes
    }

    @discardableResult
    static func vitaCopies() -> [String] {
        let fm = FileManager.default
        var changes: [String] = []
        for (index, entry) in NWStorage.vitaCopies.enumerated() {
            let record = NWStorage.layoutState.appendingPathComponent("vita-copies-\(index).json")
            let copied = Set((try? JSONDecoder().decode([String].self, from: Data(contentsOf: record))) ?? [])
            guard fm.fileExists(atPath: entry.visible.path) || !copied.isEmpty else { continue }
            var now = Set<String>()
            let base = entry.visible.standardizedFileURL.path + "/"
            let files = fm.enumerator(at: entry.visible, includingPropertiesForKeys: [.isRegularFileKey], options: [.skipsHiddenFiles])
            while let url = files?.nextObject() as? URL {
                guard (try? url.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile) == true else { continue }
                let rel = String(url.standardizedFileURL.path.dropFirst(base.count))
                guard !rel.isEmpty, !entry.own.contains(rel) else { continue }
                let target = entry.engine.appendingPathComponent(rel)
                let a = try? fm.attributesOfItem(atPath: url.path), b = try? fm.attributesOfItem(atPath: target.path)
                if b != nil && !copied.contains(rel) { changes.append("kept engine file " + rel); continue }
                now.insert(rel)
                if let a, let b, a[.size] as? Int == b[.size] as? Int, a[.modificationDate] as? Date == b[.modificationDate] as? Date { continue }
                try? fm.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
                try? fm.removeItem(at: target)
                if (try? fm.copyItem(at: url, to: target)) != nil { changes.append("copied " + rel) }
            }
            for rel in copied.subtracting(now) {
                try? fm.removeItem(at: entry.engine.appendingPathComponent(rel))
                changes.append("removed copy " + rel)
            }
            if now != copied {
                try? fm.createDirectory(at: NWStorage.layoutState, withIntermediateDirectories: true)
                try? JSONEncoder().encode(now.sorted()).write(to: record, options: .atomic)
            }
        }
        return changes
    }

    static func merge(_ folder: URL, into target: URL, changes: inout [String]) {
        for name in (try? FileManager.default.contentsOfDirectory(atPath: folder.path)) ?? [] {
            let from = folder.appendingPathComponent(name)
            var to = target.appendingPathComponent(name)
            var a = stat(), b = stat()
            if lstat(to.path, &b) == 0 {
                if lstat(from.path, &a) == 0, (a.st_mode & S_IFMT) == S_IFDIR, (b.st_mode & S_IFMT) == S_IFDIR {
                    merge(from, into: to, changes: &changes)
                    rmdir(from.path)
                    continue
                }
                to = freeName(to)
            }
            if rename(from.path, to.path) == 0 { changes.append("moved " + from.lastPathComponent + " into " + target.lastPathComponent) }
        }
    }

    static func relativePath(from folder: URL, to target: URL) -> String {
        let a = folder.standardizedFileURL.pathComponents, b = target.standardizedFileURL.pathComponents
        var common = 0
        while common < a.count, common < b.count, a[common] == b[common] { common += 1 }
        return (Array(repeating: "..", count: a.count - common) + b[common...]).joined(separator: "/")
    }

    static func freeName(_ url: URL) -> URL {
        let folder = url.deletingLastPathComponent(), ext = url.pathExtension
        let stem = ext.isEmpty ? url.lastPathComponent : url.deletingPathExtension().lastPathComponent
        var n = 2
        while true {
            let name = "\(stem) (\(n))" + (ext.isEmpty ? "" : "." + ext)
            let candidate = folder.appendingPathComponent(name)
            var info = stat()
            if lstat(candidate.path, &info) != 0 { return candidate }
            n += 1
        }
    }
}
