// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EMUJI_RETRO
import Foundation

enum NWComputerFirmware {
    struct Item: Identifiable, Equatable, Sendable {
        let system: GameSystem
        let file: String
        let sizes: [Int]
        let title: String
        let use: String
        var id: String { system.rawValue + "/" + file }
    }
    enum Status: Equatable { case own, included, absent }

    static let changed = Notification.Name("NWComputerFirmwareChanged")

    static func items(_ system: GameSystem) -> [Item] {
        func item(_ file: String, _ sizes: [Int], _ title: String, _ use: String) -> Item { Item(system: system, file: file, sizes: sizes, title: title, use: use) }
        switch system {
        case .c64: return [item("kernal.rom", [8192], "KERNAL", L("Sempre necessario")), item("basic.rom", [8192], "BASIC", L("Sempre necessario")),
                           item("chargen.rom", [4096], "Character ROM", L("Sempre necessario")), item("1541.rom", [16_384], "1541 DOS", L("Per i dischi %@", "D64, G64")),
                           item("1571.rom", [32_768], "1571 DOS", L("Per i dischi %@", "D71")), item("1581.rom", [32_768], "1581 DOS", L("Per i dischi %@", "D81"))]
        case .amiga: return [item("kick.rom", [262_144, 524_288, 1_048_576], "Kickstart", L("Sempre necessario"))]
        case .cpc: return [item("cpc6128.rom", [32_768], "CPC 6128", L("Per il modello %@", "CPC 6128")), item("amsdos.rom", [16_384], "AMSDOS", L("Per i dischi %@", "DSK")),
                           item("cpc464.rom", [32_768], "CPC 464", L("Per il modello %@", "CPC 464")), item("cpc664.rom", [32_768], "CPC 664", L("Per il modello %@", "CPC 664"))]
        case .zx: return [item("48.rom", [16_384], "ZX Spectrum 48K", L("Per il modello %@", "48K")), item("128.rom", [32_768], "ZX Spectrum 128K", L("Per il modello %@", "128K")),
                          item("plus2.rom", [32_768], "ZX Spectrum +2", L("Per il modello %@", "+2")), item("plus3.rom", [65_536], "ZX Spectrum +3", L("Per i dischi %@", "+3 DSK")),
                          item("trdos.rom", [16_384], "TR-DOS", L("Per i dischi %@", "TRD, SCL"))]
        default: return []
        }
    }

    static func folder(_ system: GameSystem) throws -> URL {
        let folder = try PlayFirmwareStore.directory().appendingPathComponent(system.rawValue, isDirectory: true)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        return folder
    }

    static func included(_ item: Item) -> URL? {
        let name = item.file as NSString
        return Bundle.main.url(forResource: name.deletingPathExtension, withExtension: name.pathExtension, subdirectory: "Computers/" + item.system.rawValue)
    }

    static func own(_ item: Item) -> URL? {
        guard let url = try? folder(item.system).appendingPathComponent(item.file), let size = NWComputerSet.size(url), item.sizes.contains(size) else { return nil }
        return url
    }

    static func status(_ item: Item) -> Status { own(item) != nil ? .own : included(item) != nil ? .included : .absent }

    static func check(_ data: Data, as item: Item) throws {
        guard item.sizes.contains(data.count) else {
            let sizes = item.sizes.map { ByteCountFormatter.string(fromByteCount: Int64($0), countStyle: .binary) }.joined(separator: " / ")
            throw LibraryFailure("Per %@ serve un file di %@.", item.title, sizes)
        }
        guard let first = data.first, data.contains(where: { $0 != first }) else { throw LibraryFailure("Il file scelto è vuoto.") }
        if let known = ShellComputerProbe.systemFile([UInt8](data)), known.system != item.system.rawValue || known.file != item.file {
            let owner = GameSystem(rawValue: known.system).flatMap { system in items(system).first { $0.file == known.file }.map { system.title + " · " + $0.title } } ?? known.file
            throw LibraryFailure("Questo file è di un'altra parte: %@.", owner)
        }
    }

    static func install(_ data: Data, as item: Item) throws {
        try check(data, as: item)
        try data.write(to: folder(item.system).appendingPathComponent(item.file), options: .atomic)
        announce()
    }

    static func install(_ url: URL, as item: Item) throws {
        let scoped = url.startAccessingSecurityScopedResource()
        defer { if scoped { url.stopAccessingSecurityScopedResource() } }
        guard let size = NWComputerSet.size(url), size <= 1 << 20 else { throw LibraryFailure("Il file scelto non è un file di sistema.") }
        try install(Data(contentsOf: url), as: item)
    }

    static func adopt(_ url: URL) throws -> Item? {
        guard let known = ShellComputerProbe.systemFile(url), let system = GameSystem(rawValue: known.system), let item = items(system).first(where: { $0.file == known.file }) else { return nil }
        try install(Data(contentsOf: url), as: item)
        return item
    }

    static func remove(_ item: Item) throws {
        if let url = own(item) { try FileManager.default.removeItem(at: url) }
        announce()
    }

    private static func announce() {
        DispatchQueue.main.async { NotificationCenter.default.post(name: changed, object: nil) }
    }

    static func support(_ system: GameSystem) throws -> URL {
        let fm = FileManager.default
        let folder = fm.temporaryDirectory.appendingPathComponent("Computers", isDirectory: true).appendingPathComponent(system.rawValue, isDirectory: true)
        try? fm.removeItem(at: folder)
        try fm.createDirectory(at: folder, withIntermediateDirectories: true)
        for item in items(system) {
            guard let source = own(item) ?? included(item) else { continue }
            try fm.copyItem(at: source, to: folder.appendingPathComponent(item.file))
        }
        let classic = folder.appendingPathComponent("128.rom"), pentagon = folder.appendingPathComponent("pentagon.rom")
        if system == .zx, fm.fileExists(atPath: classic.path) { try fm.copyItem(at: classic, to: pentagon) }
        return folder
    }

    static func needed(_ system: GameSystem, _ text: String) -> String {
        let name = (text.components(separatedBy: CharacterSet(charactersIn: "/ \t\n:")).last { $0.contains(".") } ?? text).lowercased()
        let stem = (name as NSString).deletingPathExtension
        let aliases = ["plus3-": "plus3.rom", "plus2-": "plus2.rom", "128-": "128.rom", "128p-": "128.rom", "pentagon": "128.rom", "spectrum": "48.rom", "kernal": "kernal.rom", "basic": "basic.rom",
                       "chargen": "chargen.rom", "dos1541": "1541.rom", "dos1571": "1571.rom", "dos1581": "1581.rom", "kick": "kick.rom"]
        let file = items(system).first { $0.file == name }?.file ?? aliases.filter { stem.hasPrefix($0.key) }.max { $0.key.count < $1.key.count }?.value
        let title = items(system).first { $0.file == file }?.title ?? name
        return title.isEmpty ? system.title : title
    }
}
#endif
