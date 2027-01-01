// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CryptoKit
import Foundation
import SwiftUI
import UIKit

struct ShellSaveLocator: Hashable {
    enum Console: String { case ps2, psp, vita, n3ds = "3ds", gc, wii, retro, nx }
    let console: Console
    let url: URL
    let libraryID: String
    let title: String
    var titleID: String? = nil
    var retroSystem: String? = nil
    var system: String { retroSystem ?? console.rawValue }
    var retroFolder: URL { NWStorage.collectionLibrary.appendingPathComponent("Saves").appendingPathComponent(libraryID) }
}

final class ShellSaveIdentityCache: @unchecked Sendable {
    struct Info: Codable { var serial: String?; var crc: String?; var discVersion: String?; var fp1: String? }
    private let url: URL
    private var table: [String: Info]
    private let lock = NSLock()
    init(url: URL) {
        self.url = url
        table = (try? Data(contentsOf: url)).flatMap { try? JSONDecoder().decode([String: Info].self, from: $0) } ?? [:]
    }
    private func key(_ file: URL) -> String? {
        guard let values = try? file.resourceValues(forKeys: [.fileSizeKey, .contentModificationDateKey]) else { return nil }
        return "\(file.path.replacingOccurrences(of: NSHomeDirectory(), with: "~"))|\(values.fileSize ?? 0)|\(values.contentModificationDate?.timeIntervalSince1970 ?? 0)"
    }
    func info(_ file: URL, compute: () -> (Info, keep: Bool)) -> Info {
        guard let key = key(file) else { return compute().0 }
        lock.lock()
        if let known = table[key] { lock.unlock(); return known }
        lock.unlock()
        let (info, keep) = compute()
        if keep { lock.lock(); table[key] = info; lock.unlock() }
        return info
    }
    func save() {
        lock.lock(); let copy = table; lock.unlock()
        try? FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
        if let data = try? JSONEncoder().encode(copy) { try? data.write(to: url, options: .atomic) }
    }
}

final class ShellSaveConsoleLibrary: ShellSaveLibrary, @unchecked Sendable {
    private let fm = FileManager.default
    private let ps2Engine = URL(fileURLWithPath: ARMSX2Bridge.documentsDirectory(), isDirectory: true)
    private let locators: [ShellSaveLocator]
    private let cache: ShellSaveIdentityCache
    private let backups: URL
    private let ps2VMRunning: Bool
    private let memoryCards: [Int: URL]
    private let ps2States: URL
    private let vitaSaves: URL?
    private let n3dsRevision: String?
    private let vitaRevision: String?
    static let ps2QuickSlot = 0
    private var resolved: [String: (game: ShellSaveGame, locator: ShellSaveLocator, info: ShellSaveIdentityCache.Info)] = [:]
    private var list: [ShellSaveGame]?

    @MainActor
    init(cache: ShellSaveIdentityCache, backups: URL, only: [ShellSaveLocator]? = nil) {
        self.cache = cache
        self.backups = backups
        var locators = only != nil ? [] : NWPlayerLibrary.games().filter { $0.system != .x360 && $0.system != .xbox && $0.system != .wiiu }.map { game -> ShellSaveLocator in
            let console: ShellSaveLocator.Console = game.system == .nx ? .nx : game.system == .ps2 ? .ps2 : game.system == .psp ? .psp : game.system == .gc ? .gc : .wii
            let title = game.url.lastPathComponent.uppercased() == "EBOOT.PBP" ? game.url.deletingLastPathComponent().lastPathComponent : game.title
            return ShellSaveLocator(console: console, url: game.url, libraryID: game.id, title: title)
        }
        let vita = ShellVitaLibrary.shared
        if only == nil { vita.refresh() }
        let root = URL(fileURLWithPath: NWVitaPlayHost.shared().vitaRoot, isDirectory: true)
        for title in only == nil ? vita.titles : [] {
            locators.append(ShellSaveLocator(console: .vita, url: title.folder,
                                             libraryID: "vita:" + title.id, title: title.title, titleID: title.id))
        }
        vitaSaves = vita.titles.isEmpty && !FileManager.default.fileExists(atPath: root.path) ? nil : root.appendingPathComponent("ux0/user/00/savedata", isDirectory: true)
#if NW_UNIFIED_COLLECTION
        for game in NWAdditionalLibrary.games() where only == nil && game.system == .n3ds {
            locators.append(ShellSaveLocator(console: .n3ds, url: game.url, libraryID: game.id, title: game.title))
        }
#endif
#if NW_EMUJI_RETRO
        if only == nil {
            let collection = GameLibrary(root: NWStorage.collectionLibrary)
            locators += collection.games.map {
                ShellSaveLocator(console: .retro, url: collection.romURL($0), libraryID: $0.id,
                                 title: $0.title, retroSystem: $0.system.rawValue)
            }
        }
#endif
        self.locators = locators + (only ?? [])
        ps2VMRunning = ARMSX2Bridge.isVMRunning()
        let cardFolder = URL(fileURLWithPath: ARMSX2Bridge.memoryCardDirectory(), isDirectory: true)
        var cards: [Int: URL] = [:]
        for slot in 1...2 { if let name = ARMSX2Bridge.memoryCardName(forSlot: slot), !name.isEmpty { cards[slot] = cardFolder.appendingPathComponent(name) } }
        memoryCards = cards
        let folder = ARMSX2Bridge.getINIString("Folders", key: "Savestates", defaultValue: "sstates")
        ps2States = folder.hasPrefix("/") ? URL(fileURLWithPath: folder, isDirectory: true) : folder.isEmpty || folder == "sstates" || folder == "savestates" ? NWStorage.states(.ps2) : ps2Engine.appendingPathComponent(folder, isDirectory: true)
        n3dsRevision = ShellSaveFormat.StateFormat.n3ds
        vitaRevision = ShellSaveFormat.StateFormat.vita
    }

    private func identities(_ locator: ShellSaveLocator) -> (ids: [ShellSaveIdentity], info: ShellSaveIdentityCache.Info) {
        if locator.console == .vita, let id = locator.titleID {
            return ([ShellSaveIdentity(kind: "serial", value: "vita:" + id)], ShellSaveIdentityCache.Info(serial: id))
        }
        if locator.console == .retro {
            return ([ShellSaveIdentity(kind: "sha256", value: locator.libraryID)], ShellSaveIdentityCache.Info())
        }
        let vmRunning = ps2VMRunning
        let info = cache.info(locator.url) {
            var info = ShellSaveIdentityCache.Info()
            info.fp1 = try? ShellSaveFingerprint.fp1(locator.url)
            switch locator.console {
            case .ps2:
                if !vmRunning, let relative = NWPlayerPaths.gameRelativePath(locator.url, in: NWPlayerSystem.ps2.folder) {
                    let metadata = ARMSX2Bridge.gameMetadata(forISO: relative)
                    if let serial = metadata["serial"], !serial.isEmpty { info.serial = serial; info.crc = metadata["crc"] }
                }
            case .psp:
                if let found = NWGameArtParser.extract(locator.url), let id = found.discID, id.count == 9 {
                    info.serial = id; info.discVersion = found.discVersion
                }
            case .gc, .wii:
                if let id = Self.homebrewID(locator) { info.serial = id; break }
                info.serial = ShellSaveHeaders.gameID(locator.url)
#if NW_DOLPHIN
                if info.serial == nil, ShellGCHost.prepareCore(), let id = ShellGCHost.probe(locator.url)?.gameID, ShellSaveHeaders.ascii(Data(id.utf8)) != nil, id.count == 6 {
                    info.serial = id
                }
#endif
            case .n3ds: info.serial = ShellSaveHeaders.titleID(locator.url)
            case .vita, .retro: break
            case .nx: info.serial = ShellSwitchHost.probe(locator.url).title.map { ShellSwitchSaves.titleID($0.programID) }
            }
            return (info, !(locator.console == .ps2 && vmRunning && info.serial == nil))
        }
        var ids: [ShellSaveIdentity] = []
        if let serial = info.serial {
            switch locator.console {
            case .psp: ids.append(ShellSaveIdentity(kind: "serial", value: "psp:" + serial.prefix(4) + "-" + serial.dropFirst(4)))
            default: ids.append(ShellSaveIdentity(kind: "serial", value: locator.console.rawValue + ":" + serial))
            }
        }
        if let fp1 = info.fp1 { ids.append(ShellSaveIdentity(kind: "fp1", value: fp1)) }
        return (ids, info)
    }

    func games() -> [ShellSaveGame] {
        if let list { return list }
        var games: [ShellSaveGame] = []
        for locator in locators {
            let (ids, info) = identities(locator)
            guard !ids.isEmpty else { continue }
            let game = ShellSaveGame(key: ShellSaveGame.key(system: locator.system, ids: ids), title: locator.title, system: locator.system, ids: ids)
            guard resolved[game.key] == nil else { continue }
            resolved[game.key] = (game, locator, info)
            games.append(game)
        }
        cache.save()
        list = games
        return games
    }

    func libraryID(of game: ShellSaveGame) -> String? {
        _ = games()
        return resolved[game.key]?.locator.libraryID
    }

    func game(for locator: ShellSaveLocator) -> ShellSaveGame? {
        _ = games()
        return resolved.values.first { $0.locator.libraryID == locator.libraryID }?.game
    }

    private func tree(_ root: URL, as prefix: String, kind: String, fields: [String: Any] = [:]) -> [ShellSaveItem] {
        ShellSaveFingerprint.folderFiles(root).compactMap { url in
            let relative = String(url.path.dropFirst(root.path.count + 1))
            guard ShellSaveNames.isValidEntryName(prefix + "/" + relative) else { return nil }
            return ShellSaveItem(path: prefix + "/" + relative, kind: kind, fields: fields, source: url)
        }
    }
    private func children(_ folder: URL) -> [URL] {
        ((try? fm.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.isDirectoryKey], options: [.skipsHiddenFiles])) ?? []).sorted { $0.lastPathComponent < $1.lastPathComponent }
    }
    private func isDirectory(_ url: URL) -> Bool { var d: ObjCBool = false; return fm.fileExists(atPath: url.path, isDirectory: &d) && d.boolValue }
    private func state(_ url: URL, slot: Int?, engine: String, format: String) -> ShellSaveItem {
        var fields: [String: Any] = ["engine": engine, "stateFormat": format]
        if let slot {
            fields["slot"] = slot
            let meta = ShellSlotMetadata.read(url)
            fields["engine"] = meta.engine ?? engine
            fields["stateFormat"] = meta.stateFormat ?? format
            fields["label"] = meta.label
            fields["savedAt"] = meta.savedAt ?? (try? url.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate).map(ShellSlotMetadata.timestamp)
            fields["gameTitle"] = meta.gameTitle
            fields["playTime"] = meta.playTime
        } else {
            let meta = ShellSlotMetadata.read(url)
            fields["savedAt"] = meta.savedAt
            fields["playTime"] = meta.playTime
        }
        return ShellSaveItem(path: slot.map { "state-\($0).bin" } ?? "state.bin", kind: "state", fields: fields, source: url)
    }

    private func ps2Folders(_ serial: String) -> (String) -> Bool {
        let compact = serial.replacingOccurrences(of: "-", with: "")
        return { name in name.contains(serial) || (!compact.isEmpty && name.contains(compact)) }
    }
    private var ps2StateFolders: [URL] {
        var folders = [ps2States]
        if !folders.contains(NWStorage.states(.ps2)) { folders.append(NWStorage.states(.ps2)) }
        return folders
    }
    private func ps2StateFiles(_ serial: String, _ crc: String, in folder: URL) -> ShellStateFiles {
        ShellStateFiles(folder: folder, prefix: "\(serial) (\(crc.uppercased())).", suffix: ".p2s", digits: 2)
    }
    private func ps2States(_ serial: String, _ crc: String) -> [(URL, Int)] {
        var found: [Int: URL] = [:]
        for folder in ps2StateFolders {
            let files = ps2StateFiles(serial, crc, in: folder)
            for slot in files.saved where found[slot] == nil { found[slot] = files.url(slot) }
        }
        return found.map { ($0.value, $0.key) }.sorted { $0.1 < $1.1 }
    }
    private func pspStateFiles(_ id: String, version: String) -> ShellStateFiles {
        ShellStateFiles(folder: NWStorage.states(.psp), prefix: "\(id)_\(version)_", suffix: ".ppst")
    }
    private func n3dsStateFiles(_ game: URL) -> ShellStateFiles {
        ShellStateFiles(folder: NWStorage.states(.n3ds).appendingPathComponent(game.deletingPathExtension().lastPathComponent, isDirectory: true), prefix: "slot-", suffix: ".cst")
    }
    private func gcStateFiles(_ id: String, _ console: ShellSaveLocator.Console) -> ShellStateFiles {
        let folder = id.hasPrefix("HB-") ? NWStorage.states(console == .wii ? .wii : .gc) : gcStates(id)
        return ShellStateFiles(folder: folder, prefix: id + ".s", suffix: "", digits: 2)
    }
    static func homebrewID(_ locator: ShellSaveLocator) -> String? {
        guard locator.console == .gc || locator.console == .wii, ShellHomebrew.isDolphinExecutable(locator.url),
              let slash = locator.libraryID.firstIndex(of: "/") else { return nil }
        let relative = String(locator.libraryID[locator.libraryID.index(after: slash)...])
        return "HB-" + (relative as NSString).deletingPathExtension.replacingOccurrences(of: "/", with: "-")
    }
    static func retroStateFiles(_ folder: URL) -> ShellStateFiles {
        ShellStateFiles(folder: folder, prefix: "slot-", suffix: ".state", resumeName: "resume.state")
    }
    private func stateFiles(_ locator: ShellSaveLocator, _ info: ShellSaveIdentityCache.Info) -> ShellStateFiles? {
        switch locator.console {
        case .ps2: info.serial.flatMap { serial in info.crc.map { ps2StateFiles(serial, $0, in: ps2States) } }
        case .psp: info.serial.map { pspStateFiles($0, version: info.discVersion ?? "1.00") }
        case .vita: locator.titleID.map(ShellVitaSession.stateFiles)
        case .n3ds: n3dsStateFiles(locator.url)
        case .gc, .wii: info.serial.map { gcStateFiles($0, locator.console) }
        case .nx: info.serial.map(ShellSwitchStates.files(titleID:))
        case .retro: Self.retroStateFiles(locator.retroFolder)
        }
    }
    private var gcRoot: URL { NWStorage.dolphinUser }
    private var gcCards: URL { NWStorage.saves(.gc) }
    private func gcStates(_ id: String) -> URL { NWStorage.states(NWStorage.dolphinConsole(gameID: id)) }
    private var n3dsSD: URL { NWStorage.saves(.n3ds).appendingPathComponent("Nintendo 3DS", isDirectory: true) }
    private var n3dsIDs: [URL] {
        let found = children(n3dsSD).filter(isDirectory).flatMap { a in children(a).filter(isDirectory) }
        return found.isEmpty ? [n3dsSD.appendingPathComponent(String(repeating: "0", count: 32) + "/" + String(repeating: "0", count: 32), isDirectory: true)] : found
    }
    private static func n3dsLow(_ titleID: String) -> String { String(titleID.suffix(8)).lowercased() }
    private static func n3dsHigh(_ titleID: String) -> String { String(titleID.prefix(8)).lowercased() }
    private static func n3dsExtdata(_ url: URL, _ titleID: String) -> (path: String, id: String, derived: Bool)? {
        let declared = ShellSaveHeaders.extdataID(url)
        guard let id = declared ?? ShellSaveHeaders.derivedExtdataID(titleID) else { return nil }
        if declared == nil { NSLog("NWSaves: 3DS %@ extdata ID derived from the title ID (no readable extended header)", titleID) }
        return (String(format: "%08x/%08x", UInt32(id >> 32), UInt32(id & 0xFFFF_FFFF)), String(format: "%016llx", id), declared == nil)
    }
    private static func gcRegion(_ id: String) -> String {
        let c = id.count >= 4 ? Array(id)[3] : "E"
        return c == "J" ? "JAP" : c == "K" ? "KOR" : c == "E" || c == "N" ? "USA" : "EUR"
    }
    private func gciFiles(_ id: String) -> [URL] {
        var result: [URL] = []
        for region in children(gcCards) where isDirectory(region) {
            for card in ["Card A", "Card B"] {
                for url in children(region.appendingPathComponent(card, isDirectory: true)) where url.pathExtension.lowercased() == "gci" {
                    if let head = ShellSaveHeaders.read(url, 0, 6), String(decoding: head, as: UTF8.self) == id { result.append(url) }
                }
            }
        }
        return result
    }
    private lazy var gcRawSlots: [Int: String] = {
        guard let text = try? String(contentsOf: gcRoot.appendingPathComponent("Config/Dolphin.ini"), encoding: .utf8) else { return [:] }
        var section = "", values: [String: String] = [:]
        for raw in text.split(whereSeparator: \.isNewline) {
            let line = raw.trimmingCharacters(in: .whitespaces)
            if line.hasPrefix("[") { section = line; continue }
            guard section == "[Core]", let eq = line.firstIndex(of: "=") else { continue }
            values[line[..<eq].trimmingCharacters(in: .whitespaces)] = line[line.index(after: eq)...].trimmingCharacters(in: .whitespaces)
        }
        var slots: [Int: String] = [:]
        for (slot, letter) in [(1, "A"), (2, "B")] where values["Slot" + letter] == "1" { slots[slot] = values["Memcard\(letter)Path"] ?? "" }
        return slots
    }()
    private func gcRawCard(_ slot: Int, _ id: String) -> URL? {
        guard let configured = gcRawSlots[slot] else { return nil }
        if !configured.isEmpty { return URL(fileURLWithPath: configured) }
        return gcCards.appendingPathComponent("MemoryCard\(slot == 1 ? "A" : "B").\(Self.gcRegion(id) == "KOR" ? "USA" : Self.gcRegion(id)).raw")
    }

    private func wiiTitle(_ id: String) -> [URL] {
        let low = id.prefix(4).utf8.map { String(format: "%02x", $0) }.joined()
        return [NWStorage.saves(.wii), gcRoot.appendingPathComponent("Wii/title/00010004", isDirectory: true)].map { $0.appendingPathComponent(low, isDirectory: true) }.filter { isDirectory($0.appendingPathComponent("data")) }
    }

    func items(of game: ShellSaveGame, staging: URL) throws -> [ShellSaveItem] {
        _ = games()
        guard let (_, locator, info) = resolved[game.key] else { return [] }
        var items: [ShellSaveItem] = []
        switch locator.console {
        case .nx:
            guard let id = info.serial else { return [] }
            for (kind, folder) in ShellSwitchSaves.folders(titleID: id) { items += tree(folder, as: kind, kind: kind) }
            let files = ShellSwitchStates.files(titleID: id)
            for slot in files.saved {
                items.append(state(files.url(slot), slot: slot == 0 ? nil : slot, engine: ShellSaveFormat.Engine.nx, format: ShellSaveFormat.StateFormat.nx))
            }
        case .retro:
            let folder = locator.retroFolder
            let battery = folder.appendingPathComponent("battery.sav")
            if fm.fileExists(atPath: battery.path) { items.append(ShellSaveItem(path: "battery.sav", kind: "battery", source: battery)) }
            items += tree(folder.appendingPathComponent("disks", isDirectory: true), as: "disks", kind: "computer-disk")
            let files = Self.retroStateFiles(folder)
            for n in files.saved {
                items.append(state(files.url(n), slot: n == 0 ? nil : n, engine: "NW-Emuji-" + game.system, format: ShellNativeStateRevision.value))
            }
        case .ps2:
            guard let serial = info.serial else { return [] }
            let matches = ps2Folders(serial)
            for (slot, card) in memoryCards.sorted(by: { $0.key < $1.key }) {
                if isDirectory(card) {
                    for folder in children(card) where isDirectory(folder) && matches(folder.lastPathComponent) {
                        items += tree(folder, as: "ps2-memcard-\(slot)/" + folder.lastPathComponent, kind: "ps2-memcard", fields: ["slot": slot])
                    }
                } else if let reader = try? ShellPS2MemoryCard(url: card) {
                    let out = staging.appendingPathComponent("ps2-memcard-\(slot)", isDirectory: true)
                    for folder in (try? reader.folders()) ?? [] where matches(folder.name) {
                        try reader.extract(folder, to: out)
                        items += tree(out.appendingPathComponent(folder.name), as: "ps2-memcard-\(slot)/" + folder.name, kind: "ps2-memcard", fields: ["slot": slot])
                    }
                }
            }
            if let crc = info.crc {
                for (url, slot) in ps2States(serial, crc) {
                    items.append(state(url, slot: slot == Self.ps2QuickSlot ? nil : slot, engine: ShellSaveFormat.Engine.ps2, format: ShellSaveFormat.StateFormat.ps2Stamp(of: url)))
                }
            }
        case .psp:
            guard let id = info.serial else { return [] }
            for folder in children(NWStorage.saves(.psp)) where isDirectory(folder) && folder.lastPathComponent.hasPrefix(id) {
                items += tree(folder, as: "psp-savedata/" + folder.lastPathComponent, kind: "psp-savedata")
            }
            for url in children(NWStorage.states(.psp)) where url.pathExtension == "ppst" && url.lastPathComponent.hasPrefix(id + "_") {
                let parts = url.deletingPathExtension().lastPathComponent.split(separator: "_")
                guard parts.count == 3, let slot = Int(parts[2]) else { continue }
                items.append(state(url, slot: slot == 0 ? nil : slot, engine: ShellSaveFormat.Engine.psp, format: ShellSaveFormat.StateFormat.psp))
            }
        case .vita:
            if let id = locator.titleID, let saves = vitaSaves { items += tree(saves.appendingPathComponent(id, isDirectory: true), as: "vita-savedata", kind: "vita-savedata") }
            if let id = locator.titleID, let revision = vitaRevision {
                let files = ShellVitaSession.stateFiles(titleID: id)
                for slot in files.saved {
                    items.append(state(files.url(slot), slot: slot == 0 ? nil : slot, engine: ShellSaveFormat.Engine.vita, format: revision))
                }
            }
        case .n3ds:
            if let title = info.serial {
                for ids in n3dsIDs {
                    items += tree(ids.appendingPathComponent("title/\(Self.n3dsHigh(title))/\(Self.n3dsLow(title))/data", isDirectory: true), as: "3ds-save", kind: "3ds-save")
                    if let ext = Self.n3dsExtdata(locator.url, title) {
                        items += tree(ids.appendingPathComponent("extdata/" + ext.path, isDirectory: true), as: "3ds-extdata", kind: "3ds-extdata",
                                      fields: ["extdataId": ext.id, "extdataIdSource": ext.derived ? "derived" : "exheader"])
                    }
                }
            }
            if let revision = n3dsRevision {
                let files = n3dsStateFiles(locator.url)
                for slot in files.saved {
                    items.append(state(files.url(slot), slot: slot == 0 ? nil : slot, engine: ShellSaveFormat.Engine.n3ds, format: revision))
                }
            }
        case .gc, .wii:
            guard let id = info.serial else { return [] }
            let homebrew = id.hasPrefix("HB-")
            if locator.console == .gc && !homebrew {
                for url in gciFiles(id) { items.append(ShellSaveItem(path: "gc-gci/" + url.lastPathComponent, kind: "gc-gci", source: url)) }
                for slot in [1, 2] {
                    if let card = gcRawCard(slot, id), fm.fileExists(atPath: card.path) {
                        items.append(ShellSaveItem(path: "gc-memcard-\(slot).raw", kind: "gc-memcard", fields: ["slot": slot], source: card))
                    }
                }
            } else if !homebrew {
                for title in wiiTitle(id) { items += tree(title.appendingPathComponent("data", isDirectory: true), as: "wii-nand-title/data", kind: "wii-nand-title") }
            }
            let files = gcStateFiles(id, locator.console)
            for slot in files.saved {
                items.append(state(files.url(slot), slot: slot == 0 ? nil : slot, engine: ShellSaveFormat.Engine.gcwii, format: ShellSaveFormat.StateFormat.gcwii))
            }
        }
        for entry in items where entry.kind == "state" {
            guard let slot = entry.fields["slot"] as? Int else { continue }
            let picture = ShellSlotMetadata.picture(entry.source)
            if let mime = ShellSlotMetadata.imageMIME(picture), let ext = ShellSaveRules.imageExtensions[mime] {
                items.append(ShellSaveItem(path: "state-\(slot).\(ext)", kind: "state-image", fields: ["slot": slot, "mime": mime], source: picture))
            }
        }
        if let cover = ShellCoverFiles.standard.url(locator.libraryID) {
            items.append(ShellSaveItem(path: ShellCoverFiles.saveName, kind: ShellSaveRules.cover, fields: ["mime": "image/jpeg"], source: cover))
        }
        return items
    }

    func use(of file: ShellSaveFileRecord, for game: ShellSaveGame) -> ShellSaveUse {
        if file.kind == ShellSaveRules.cover { return ShellSaveRules.pictureType(file) == nil || file.relativePath != ShellCoverFiles.saveName ? .keep : .load }
        switch game.system {
        case "ps2": return ShellSaveRules.use(file, system: "ps2", engine: ShellSaveFormat.Engine.ps2, compatible: { file.slot == nil ? ShellSaveFormat.StateFormat.ps2Compatible($0) : [ShellSaveFormat.StateFormat.ps2, ShellSaveFormat.StateFormat.ps2Emuji].contains($0) })
        case "psp": return ShellSaveRules.use(file, system: "psp", engine: ShellSaveFormat.Engine.psp) { $0 == ShellSaveFormat.StateFormat.psp }
        case "vita":
            let revision = vitaRevision
            return ShellSaveRules.use(file, system: "vita", engine: ShellSaveFormat.Engine.vita) { revision != nil && ShellSaveFormat.StateFormat.vitaCompatible($0) }
        case "3ds":
            let revision = n3dsRevision
            return ShellSaveRules.use(file, system: "3ds", engine: ShellSaveFormat.Engine.n3ds) { revision != nil && $0 == revision }
        case "nx": return ShellSaveRules.use(file, system: "nx", engine: ShellSaveFormat.Engine.nx) { $0 == ShellSaveFormat.StateFormat.nx }
        case "gc", "wii":
            if file.kind == "gc-memcard" { return game.system == "gc" && gcRawSlots[file.slot ?? 1] != nil ? .load : .keep }
            return ShellSaveRules.use(file, system: game.system, engine: ShellSaveFormat.Engine.gcwii) { $0 == ShellSaveFormat.StateFormat.gcwii }
        default:
            if resolved[game.key]?.locator.console == .retro {
                if file.kind == "battery" || file.kind == "computer-disk" { return .load }
                return ShellSaveRules.use(file, system: game.system, engine: "NW-Emuji-" + game.system) { $0 == ShellNativeStateRevision.value }
            }
            return .keep
        }
    }

    func removeSaves(of game: ShellSaveGame) throws { try removeSaves(of: game, slots: false) }

    func removeSaves(of game: ShellSaveGame, slots: Bool) throws {
        _ = games()
        guard let (_, locator, info) = resolved[game.key] else { return }
        defer { if slots, let files = stateFiles(locator, info) { ShellPlayClock.forget(files) } }
        if locator.console == .nx {
            guard let id = info.serial else { return }
            let files = ShellSwitchStates.files(titleID: id)
            for slot in files.saved where slots || slot == 0 { try ShellManualSlots.remove(files.url(slot), companions: [ShellSwitchStates.view(files.url(slot))]) }
            if slots { try? fm.removeItem(at: files.folder) }
            try ShellSwitchSaves.remove(titleID: id)
            return
        }
        let staging = fm.temporaryDirectory.appendingPathComponent("nw-saves-remove-" + UUID().uuidString, isDirectory: true)
        defer { try? fm.removeItem(at: staging) }
        let current = try items(of: game, staging: staging)
        if locator.console == .ps2, let serial = info.serial {
            let matches = ps2Folders(serial)
            for card in memoryCards.values where !isDirectory(card) {
                guard let reader = try? ShellPS2MemoryCard(url: card) else { continue }
                let names = ((try? reader.folders()) ?? []).map(\.name).filter(matches)
                if names.isEmpty { continue }
                try backup(card)
                try ShellPS2MemoryCard.install(folders: staging, names: [], into: card, removing: names)
            }
        }
        var folders = Set<URL>()
        for item in current where !item.source.path.hasPrefix(staging.path) && item.kind != "gc-memcard" && item.kind != ShellSaveRules.cover {
            if !slots, (item.kind == "state" || item.kind == "state-image"), item.fields["slot"] != nil { continue }
            if item.kind == "state" { try? ShellManualSlots.remove(item.source, companions: Self.companions(item.source, locator.console)) } else { try? fm.removeItem(at: item.source) }
            if item.kind != "state" && item.kind != "gc-gci" { folders.insert(item.source.deletingLastPathComponent()) }
        }
        for folder in folders.sorted(by: { $0.path.count > $1.path.count }) where (try? fm.contentsOfDirectory(atPath: folder.path))?.isEmpty == true {
            try? fm.removeItem(at: folder)
        }
    }

    private static func companions(_ state: URL, _ console: ShellSaveLocator.Console) -> [URL] {
        let stem = state.deletingPathExtension()
        switch console {
        case .psp: return ["jpg", "undo.ppst", "undo.jpg"].map(stem.appendingPathExtension)
        case .n3ds: return [stem.appendingPathExtension("png")]
        default: return []
        }
    }

    private func backup(_ card: URL) throws {
        try fm.createDirectory(at: backups, withIntermediateDirectories: true)
        let stamp = ISO8601DateFormatter().string(from: Date()).replacingOccurrences(of: ":", with: "-")
        try fm.copyItem(at: card, to: backups.appendingPathComponent(card.deletingPathExtension().lastPathComponent + " " + stamp + "." + card.pathExtension))
    }

    private func put(_ source: URL, at target: URL) throws {
        try fm.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
        let temporary = target.deletingLastPathComponent().appendingPathComponent(".nw-" + UUID().uuidString)
        try fm.copyItem(at: source, to: temporary)
        if fm.fileExists(atPath: target.path) { _ = try fm.replaceItemAt(target, withItemAt: temporary) } else { try fm.moveItem(at: temporary, to: target) }
    }
    private static func tail(_ path: String, dropping depth: Int) -> String? {
        let parts = path.split(separator: "/").map(String.init)
        guard parts.count > depth else { return nil }
        return parts.dropFirst(depth).joined(separator: "/")
    }

    func install(_ files: [(record: ShellSaveFileRecord, url: URL)], for game: ShellSaveGame) throws {
        guard !files.isEmpty else { return }
        _ = games()
        guard let (_, locator, info) = resolved[game.key] else { throw ShellSaveError.io("game") }
        var memcard: [Int: [String]] = [:]
        let tree = fm.temporaryDirectory.appendingPathComponent("nw-saves-card-" + UUID().uuidString, isDirectory: true)
        defer { try? fm.removeItem(at: tree) }
        let pictures = Dictionary(grouping: files.filter { $0.record.kind == "state-image" }, by: { $0.record.slot })
        for (record, url) in files {
            let path = record.relativePath
            switch record.kind {
            case ShellSaveRules.cover:
                guard let jpeg = (try? Data(contentsOf: url)).flatMap(ShellCoverFiles.prepared) else { throw ShellSaveError.damaged(record.path) }
                try ShellCoverFiles.standard.set(jpeg, for: locator.libraryID)
                DispatchQueue.main.async { MainActor.assumeIsolated { ShellCovers.shared.reload() } }
            case "battery" where locator.console == .retro:
                try put(url, at: locator.retroFolder.appendingPathComponent("battery.sav"))
            case "computer-disk" where locator.console == .retro:
                guard let rest = Self.tail(path, dropping: 1) else { continue }
                try put(url, at: locator.retroFolder.appendingPathComponent("disks", isDirectory: true).appendingPathComponent(rest))
            case "state":
                let slot = record.slot
                if let slot, !ShellStateFiles.numbers.contains(slot) { continue }
                guard let target = stateFiles(locator, info)?.url(slot ?? 0) else { continue }
                if locator.console == .nx { try? fm.removeItem(at: ShellSwitchStates.view(target)) }
                if let slot {
                    let picture = ShellSlotMetadata.picture(target)
                    let incoming = pictures[slot]?.first
                    if let incoming, ShellSlotMetadata.imageMIME(incoming.url) != ShellSaveRules.pictureType(incoming.record) { throw ShellSaveError.damaged(incoming.record.path) }
                    try put(url, at: target)
                    let m = record.raw
                    try ShellSlotMetadata(label: ShellSlotMetadata.name(m["label"] as? String), savedAt: m["savedAt"] as? String,
                                          gameTitle: m["gameTitle"] as? String, playTime: m["playTime"] as? Int, engine: record.engine, stateFormat: record.stateFormat).write(target)
                    if let incoming { try put(incoming.url, at: picture) }
                    else if fm.fileExists(atPath: picture.path) { try fm.removeItem(at: picture) }
                } else {
                    try put(url, at: target)
                    for old in [ShellSlotMetadata.url(target), ShellSlotMetadata.picture(target)] { try? fm.removeItem(at: old) }
                    let savedAt = record.raw["savedAt"] as? String, playTime = record.raw["playTime"] as? Int
                    if savedAt != nil || playTime != nil {
                        try ShellSlotMetadata(savedAt: savedAt, playTime: playTime, engine: record.engine, stateFormat: record.stateFormat).write(target)
                    }
                }
            case "ps2-memcard":
                guard let rest = Self.tail(path, dropping: 1), let folder = rest.split(separator: "/").first.map(String.init) else { continue }
                let slot = record.slot ?? Int(path.split(separator: "/")[0].dropFirst("ps2-memcard-".count)) ?? 1
                let card = memoryCards[slot] ?? memoryCards[1] ?? memoryCards.values.first
                guard let card else { throw ShellSaveError.io("memory card") }
                if isDirectory(card) {
                    try put(url, at: card.appendingPathComponent(rest))
                } else {
                    try put(url, at: tree.appendingPathComponent("\(slot)").appendingPathComponent(rest))
                    if !(memcard[slot] ?? []).contains(folder) { memcard[slot, default: []].append(folder) }
                }
            case "psp-savedata":
                guard let rest = Self.tail(path, dropping: 1) else { continue }
                try put(url, at: NWStorage.saves(.psp).appendingPathComponent(rest))
            case "vita-savedata":
                guard let rest = Self.tail(path, dropping: 1), let id = locator.titleID, let saves = vitaSaves else { continue }
                try put(url, at: saves.appendingPathComponent(id).appendingPathComponent(rest))
            case "3ds-save", "3ds-extdata":
                guard let rest = Self.tail(path, dropping: 1), let title = info.serial, let ids = n3dsIDs.first else { continue }
                let base: URL
                if record.kind == "3ds-save" { base = ids.appendingPathComponent("title/\(Self.n3dsHigh(title))/\(Self.n3dsLow(title))/data") }
                else if let ext = Self.n3dsExtdata(locator.url, title) { base = ids.appendingPathComponent("extdata/" + ext.path) }
                else { continue }
                try put(url, at: base.appendingPathComponent(rest))
            case "gc-memcard":
                guard let id = info.serial, let card = gcRawCard(record.slot ?? 1, id) else { continue }
                if fm.fileExists(atPath: card.path) { try backup(card) }
                try put(url, at: card)
                let check = try ShellFileInput(url: card)
                var sha = SHA256()
                try check.stream(at: 0, count: check.size) { sha.update(data: $0) }
                guard sha.finalize().shellHex == record.sha256 else { throw ShellSaveError.io(L("La memory card non è stata scritta correttamente.")) }
            case "gc-gci":
                guard let id = info.serial else { continue }
                try put(url, at: gcCards.appendingPathComponent("\(Self.gcRegion(id))/Card A/" + (path as NSString).lastPathComponent))
            case "wii-nand-title":
                guard let rest = Self.tail(path, dropping: 1), let id = info.serial else { continue }
                let low = id.prefix(4).utf8.map { String(format: "%02x", $0) }.joined()
                try put(url, at: NWStorage.saves(.wii).appendingPathComponent(low).appendingPathComponent(rest))
            case ShellSwitchSaves.profileKind, ShellSwitchSaves.deviceKind:
                guard let rest = Self.tail(path, dropping: 1), let id = info.serial else { continue }
                guard let base = ShellSwitchSaves.folder(kind: record.kind, titleID: id) else { throw ShellSaveError.io(ShellSwitchSaves.noProfile) }
                try put(url, at: base.appendingPathComponent(rest))
            default: continue
            }
        }
        for (slot, names) in memcard {
            guard let card = memoryCards[slot] ?? memoryCards[1] ?? memoryCards.values.first else { continue }
            try backup(card)
            do { try ShellPS2MemoryCard.install(folders: tree.appendingPathComponent("\(slot)"), names: names, into: card, removing: names) }
            catch ShellPS2MemoryCard.Failure.full { throw ShellSaveError.io(L("La memory card è piena.")) }
        }
    }
}

@MainActor @Observable
final class ShellSaves {
    static let shared = ShellSaves()
    static let scansKey = "nw.saves.scans"
    static var scansEnabled: Bool { UserDefaults.standard.object(forKey: scansKey) as? Bool ?? true }

    private(set) var revision = 0
    @ObservationIgnored let queue = DispatchQueue(label: "nw.saves", qos: .userInitiated)
    @ObservationIgnored let root: URL = {
        let base = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("NWSaves", isDirectory: true)
        try? FileManager.default.createDirectory(at: base, withIntermediateDirectories: true)
        return base
    }()
    @ObservationIgnored lazy var vault = ShellSaveVault(root: root.appendingPathComponent("vault", isDirectory: true))
    @ObservationIgnored lazy var scans = ShellScanStore(root: root.appendingPathComponent("scans", isDirectory: true))
    @ObservationIgnored lazy var identities = ShellSaveIdentityCache(url: FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask)[0]
                                                                     .appendingPathComponent("NWSaves/identities.json"))
    var staging: URL { FileManager.default.temporaryDirectory.appendingPathComponent("nw-saves-" + UUID().uuidString, isDirectory: true) }
    var backups: URL { root.appendingPathComponent("memory-card-backups", isDirectory: true) }

    func library() -> ShellSaveConsoleLibrary { ShellSaveConsoleLibrary(cache: identities, backups: backups) }
    func changed() { revision += 1 }

    var gameRunning: Bool {
        if ShellState.shared.runningGame != nil || ShellPSPSession.isRunning || ShellVitaSession.current != nil || ShellSwitchSession.current != nil { return true }
#if NW_DOLPHIN
        if ShellGCSession.current != nil { return true }
#endif
#if NW_UNIFIED_COLLECTION
        if ShellOtherPlayers.shared.additional != nil { return true }
#if NW_EMUJI_RETRO
        if ShellOtherPlayers.shared.retroIsPresented { return true }
#endif
#endif
        return false
    }

    static func exportName(_ date: Date = Date()) -> String {
        let f = DateFormatter(); f.locale = Locale(identifier: "en_US_POSIX"); f.dateFormat = "yyyy-MM-dd"
        return "\(ShellAppName.value) · \(L("salvataggi")) · \(f.string(from: date)).zip"
    }

    func attachWaiting() {
        guard !vault.pending().isEmpty, !gameRunning else { return }
        let library = library(), vault = vault, scans = scans, staging = staging
        queue.async {
            let attached = vault.attachPending(to: library, scans: scans, staging: staging)
            try? FileManager.default.removeItem(at: staging)
            if attached > 0 { DispatchQueue.main.async { MainActor.assumeIsolated { ShellSaves.shared.changed() } } }
        }
    }

    func currentLocator() -> ShellSaveLocator? {
        if let iso = ShellState.shared.runningGame, iso != "BIOS" {
            let game = NWPlayerGame(system: .ps2, relativePath: iso)
            return ShellSaveLocator(console: .ps2, url: game.url, libraryID: game.id, title: ShellState.shared.runningTitle)
        }
#if NW_UNIFIED_COLLECTION
#if NW_EMUJI_RETRO
        if let game = ShellOtherPlayers.shared.activeRetroGame {
            return ShellSaveLocator(console: .retro, url: NWUnifiedLibrary.shell.retro.romURL(game), libraryID: game.id, title: game.title, retroSystem: game.system.rawValue)
        }
#endif
        if let game = ShellOtherPlayers.shared.additional {
            return ShellSaveLocator(console: .n3ds, url: game.url, libraryID: game.id, title: game.title)
        }
#endif
        guard let id = ShellLibraryMemory.recent.first else { return nil }
        if id.hasPrefix("vita:") {
            let titleID = String(id.dropFirst(5))
            let title = ShellVitaLibrary.shared.titles.first { $0.id == titleID }?.title ?? titleID
            return ShellSaveLocator(console: .vita, url: NWVitaGames.location(titleID),
                                    libraryID: id, title: title, titleID: titleID)
        }
        let parts = id.split(separator: "/", maxSplits: 1).map(String.init)
        guard parts.count == 2, let system = NWPlayerSystem(rawValue: parts[0]), system != .x360, system != .xbox, system != .wiiu else { return nil }
        let game = NWPlayerGame(system: system, relativePath: parts[1])
        let console: ShellSaveLocator.Console = system == .nx ? .nx : system == .ps2 ? .ps2 : system == .psp ? .psp : system == .gc ? .gc : .wii
        return ShellSaveLocator(console: console, url: game.url, libraryID: game.id, title: game.title)
    }

    func incompatibleSlots(_ completion: @escaping @MainActor ([ShellForeignSlot]) -> Void) {
        guard let locator = currentLocator() else { completion([]); return }
        let library = ShellSaveConsoleLibrary(cache: identities, backups: backups, only: [locator]), vault = vault
        queue.async {
            let game = library.game(for: locator)
            let kept = game.map { vault.kept($0.key) } ?? [], system = game?.system ?? ""
            let slots = kept.compactMap { item -> ShellForeignSlot? in
                guard item.incompatible, item.record.kind == "state", let n = item.record.slot, ShellStateFiles.numbers.contains(n) else { return nil }
                return ShellForeignSlot(id: item.record.path, number: n, label: ShellSlotMetadata.name(item.record.raw["label"] as? String),
                                        note: ShellSaveRules.stateNote(item.record, system: system) ?? .importAgain)
            }.sorted { ($0.number, $0.id) < ($1.number, $1.id) }
            DispatchQueue.main.async { completion(slots) }
        }
    }

    func recordScan(_ record: [String: Any], frame: CGImage?) -> ShellScanCapture? {
        guard Self.scansEnabled, let locator = currentLocator() else { return nil }
        let capture = ShellScanCapture()
        let library = ShellSaveConsoleLibrary(cache: identities, backups: backups, only: [locator]), scans = scans
        queue.async {
            guard let game = library.game(for: locator) else { return }
            let added = scans.addCapture(game.key, game: game.record, record: record, frame: frame)
            switch added {
            case .new(let id)?, .duplicate(let id)?: capture.set(key: game.key, id: id)
            case nil: break
            }
            DispatchQueue.main.async { MainActor.assumeIsolated { ShellSaves.shared.changed() } }
        }
        return capture
    }

    func setFocus(_ capture: ShellScanCapture, _ focus: Int) {
        let scans = scans
        queue.async { if let (key, id) = capture.value { scans.setFocus(key, id, focus) } }
    }
}

final class ShellScanCapture: @unchecked Sendable {
    private var stored: (String, String)?
    private let lock = NSLock()
    func set(key: String, id: String) { lock.lock(); stored = (key, id); lock.unlock() }
    var value: (String, String)? { lock.lock(); defer { lock.unlock() }; return stored }
}
