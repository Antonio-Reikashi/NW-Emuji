// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UniformTypeIdentifiers

struct ShellVitaTitle: Identifiable, Hashable {
    let id: String
    let title: String
    let contentID: String
    let icon: URL?
    let folder: URL
}

enum ShellVitaSFO {
    static func read(_ url: URL) -> [String: String] {
        guard let data = try? Data(contentsOf: url, options: .mappedIfSafe), data.count >= 20, data.count <= 1 << 20 else { return [:] }
        let bytes = [UInt8](data)
        func u16(_ p: Int) -> Int { Int(bytes[p]) | Int(bytes[p + 1]) << 8 }
        func u32(_ p: Int) -> Int { u16(p) | u16(p + 2) << 16 }
        guard u32(0) == 0x4653_5000 else { return [:] }
        let keys = u32(8), values = u32(12), count = u32(16)
        guard count <= (bytes.count - 20) / 16, keys < bytes.count, values < bytes.count else { return [:] }
        var result: [String: String] = [:]
        for index in 0..<count {
            let entry = 20 + index * 16
            let keyStart = keys + u16(entry), format = u16(entry + 2), length = u32(entry + 4), offset = u32(entry + 12)
            guard format == 0x0204, keyStart < bytes.count, length > 0, length <= 4096,
                  values + offset + length <= bytes.count, let keyEnd = bytes[keyStart...].firstIndex(of: 0) else { continue }
            let key = String(decoding: bytes[keyStart..<keyEnd], as: UTF8.self)
            let raw = bytes[(values + offset)..<(values + offset + length)]
            let end = raw.firstIndex(of: 0) ?? raw.endIndex
            result[key] = String(decoding: raw[raw.startIndex..<end], as: UTF8.self)
                .components(separatedBy: .newlines).joined(separator: " ")
        }
        return result
    }
    static func validTitleID(_ value: String) -> Bool {
        value.count == 9 && value.allSatisfy { ($0 >= "A" && $0 <= "Z") || ($0 >= "0" && $0 <= "9") }
    }
}

@MainActor
@Observable
final class ShellVitaLibrary {
    static let shared = ShellVitaLibrary()
    private(set) var titles: [ShellVitaTitle] = []
    private(set) var ready = false
    private(set) var mainFirmware = false
    private(set) var fontFirmware = false
    private(set) var engineError: String?
    var busy: String?
    var progress: Double?
    var message: String?
    var notice: String?
    @ObservationIgnored private var quietImport = false
    @ObservationIgnored private var collected: [String]?
    @ObservationIgnored private var takingArrivals = false
    @ObservationIgnored private var nextArrivals: Task<Void, Never>?

    private let fm = FileManager.default
    var host: NWVitaPlayHost { NWVitaPlayHost.shared() }
    var firmwareHLEAvailable: Bool { host.firmwareHLEAvailable }
    var usingFirmwareHLE: Bool { !mainFirmware && firmwareHLEAvailable }
    var firmwareNeed: String? {
        if firmwareHLEAvailable { return nil }
        if usingFirmwareHLE || titles.isEmpty { return nil }
        if !mainFirmware { return L("Serve il firmware della tua PS Vita") }
        return fontFirmware ? nil : L("Manca il firmware dei font")
    }
    var importsFolder: URL { URL(fileURLWithPath: host.storageRoot).appendingPathComponent("imports", isDirectory: true) }

    func refresh() {
        NWVitaGames.sync(moving: host.runningTitleID == nil && ShellCompress.shared.running == nil && busy == nil)
        defer { Task { await takeArrivals() } }
        guard host.ready || fm.fileExists(atPath: host.vitaRoot) else {
            ready = false; engineError = nil; mainFirmware = false; fontFirmware = false; titles = []
            return
        }
        var error: NSString?
        ready = host.prepare(&error)
        engineError = ready ? nil : (error as String?) ?? L("PSVEmuji-Core non disponibile.")
        mainFirmware = ready && host.mainFirmware
        fontFirmware = ready && host.fontFirmware
        titles = NWVitaGames.installed().compactMap { id, folder in
            guard fm.fileExists(atPath: folder.appendingPathComponent("eboot.bin").path)
                    || fm.fileExists(atPath: ShellCompressTarget.vitaPack(in: folder).path) else { return nil }
            let sfo = ShellVitaSFO.read(folder.appendingPathComponent("sce_sys/param.sfo"))
            let icon = folder.appendingPathComponent("sce_sys/icon0.png")
            return ShellVitaTitle(id: id, title: sfo["TITLE"].flatMap { $0.isEmpty ? nil : $0 } ?? id,
                                  contentID: sfo["CONTENT_ID"] ?? "", icon: fm.fileExists(atPath: icon.path) ? icon : nil, folder: folder)
        }
        .sorted { (ShellLibraryMemory.recent.firstIndex(of: "vita:" + $0.id) ?? .max, $0.title) < (ShellLibraryMemory.recent.firstIndex(of: "vita:" + $1.id) ?? .max, $1.title) }
        NWVitaGames.removeIndex()
    }

    func launch(_ title: ShellVitaTitle) {
        guard mainFirmware || firmwareHLEAvailable else { ShellState.shared.message = L("Per avviare un gioco PS Vita serve il firmware della tua console. Importalo con Aggiungi."); return }
        guard !ShellCompress.shared.isBusy(title.folder) else {
            ShellState.shared.message = L("Il gioco è in compressione: riprova al termine."); return
        }
        ShellVitaSession.launch(titleID: title.id, title: title.title)
    }

    func compressTarget(_ title: ShellVitaTitle) -> ShellCompressTarget? {
        ShellCompressTarget.vita(folder: title.folder, titleID: title.id, title: title.title)
    }

    func expandTarget(_ title: ShellVitaTitle) -> ShellCompressTarget? {
        ShellCompressTarget.expandVita(folder: title.folder, titleID: title.id, title: title.title)
    }

    func remove(_ title: ShellVitaTitle) {
        guard ShellVitaSFO.validTitleID(title.id), host.runningTitleID != title.id,
              !ShellCompress.shared.isBusy(title.folder) else { return }
        try? fm.removeItem(at: title.folder)
        refresh()
    }

    enum Kind: String, Identifiable, CaseIterable {
        case firmware, vpk, folder
        static var offered: [Kind] { [.vpk, .folder] }
        var id: String { rawValue }
        var title: String {
            switch self {
            case .firmware: L("Firmware PS Vita: soltanto software non cifrato (os0, vs0, sa0)")
            case .vpk: L("Gioco: file .vpk")
            case .folder: L("Gioco: cartella già estratta")
            }
        }
        var types: [UTType] { self == .vpk ? [.data] : [.folder] }
    }

    func installFirmware(_ urls: [URL]) async {
        guard !urls.isEmpty else { return }
        busy = L("Installazione del firmware…")
        defer { busy = nil; refresh() }
        let partitions = ["os0", "vs0", "sa0", "pd0"]
        var found = 0
        for url in urls {
            let scoped = url.startAccessingSecurityScopedResource()
            defer { if scoped { url.stopAccessingSecurityScopedResource() } }
            let name = url.lastPathComponent.lowercased()
            let sources: [(String, URL)] = partitions.contains(name) ? [(name, url)]
                : partitions.compactMap { part in
                    let child = url.appendingPathComponent(part, isDirectory: true)
                    var directory: ObjCBool = false
                    return fm.fileExists(atPath: child.path, isDirectory: &directory) && directory.boolValue ? (part, child) : nil
                }
            for (part, source) in sources {
                found += 1
                let decrypted = await Task.detached { ShellDecryptedOnly.vitaFirmwareDecrypted(source) }.value
                guard decrypted else { message = ShellDecryptedOnly.message; continue }
                let root = URL(fileURLWithPath: host.vitaRoot)
                let destination = root.appendingPathComponent(part, isDirectory: true)
                let incoming = root.appendingPathComponent("." + part + "-incoming", isDirectory: true)
                var moved = false
                do {
                    try fm.createDirectory(at: root, withIntermediateDirectories: true)
                    try? fm.removeItem(at: incoming)
                    moved = try await Task.detached { try NWPS2Files.place(source, at: incoming) }.value
                    try? fm.removeItem(at: destination)
                    try fm.moveItem(at: incoming, to: destination)
                } catch {
                    if moved { try? fm.moveItem(at: incoming, to: source) }
                    try? fm.removeItem(at: incoming)
                    message = L("Firmware non installato: %@", error.localizedDescription)
                }
            }
        }
        if found == 0 { message = L("Non trovo le cartelle del firmware (os0, vs0, sa0)."); return }
        if message == nil { let text = mainFirmwareInstalledMessage; if mainFirmware && fontFirmware { notice = text } else { message = text } }
    }
    private var mainFirmwareInstalledMessage: String {
        refresh()
        if mainFirmware && fontFirmware { return L("Firmware PS Vita installato.") }
        if mainFirmware { return L("Firmware installato. Aggiungi anche la cartella sa0 dei font per i testi di sistema.") }
        return L("Firmware dei font installato. Serve anche il firmware principale.")
    }


    @discardableResult
    func importExtracted(_ urls: [URL], kind: Kind, quiet: Bool = false, replacing: Bool = true) async -> [String] {
        guard !urls.isEmpty else { return [] }
        var installed: [String] = []
        quietImport = quiet
        defer { quietImport = false }
        busy = L("Installazione del gioco…")
        defer { busy = nil; refresh() }
        let staging = importsFolder.appendingPathComponent("staging-" + UUID().uuidString, isDirectory: true)
        defer { try? fm.removeItem(at: staging) }
        for url in urls {
            let scoped = url.startAccessingSecurityScopedResource()
            defer { if scoped { url.stopAccessingSecurityScopedResource() } }
            do {
                let root: URL
                if kind == .vpk, url.pathExtension.lowercased() == "nwpk" {
                    if let id = await importPack(url, replacing: replacing) { installed.append(id) }
                    continue
                }
                if kind == .vpk {
                    guard url.pathExtension.lowercased() == "vpk" else { report(L("Scegli un file .vpk.")); continue }
                    try fm.createDirectory(at: staging, withIntermediateDirectories: true)
                    try await Task.detached { try NWArchiveReader.extractTree(url, into: staging) }.value
                    root = Self.titleRoot(in: staging) ?? staging
                } else {
                    root = Self.titleRoot(in: url) ?? url
                }
                let sfo = ShellVitaSFO.read(root.appendingPathComponent("sce_sys/param.sfo"))
                guard let id = sfo["TITLE_ID"], ShellVitaSFO.validTitleID(id),
                      fm.fileExists(atPath: root.appendingPathComponent("eboot.bin").path) else {
                    report(L("Non trovo sce_sys/param.sfo ed eboot.bin: non sembra un gioco PS Vita estratto.")); continue
                }
                guard host.runningTitleID != id else { report(L("Chiudi prima il gioco in corso.")); continue }
                guard replacing || NWVitaGames.installed()[id] == nil else { report(Self.alreadyInstalled); continue }
                guard await Task.detached(operation: { ShellDecryptedOnly.vitaTitle(root) }).value else {
                    report(ShellDecryptedOnly.message); continue
                }
                let incoming = importsFolder.appendingPathComponent("incoming-" + UUID().uuidString, isDirectory: true)
                defer { try? fm.removeItem(at: incoming) }
                try fm.createDirectory(at: importsFolder, withIntermediateDirectories: true)
                var moved = false
                if kind == .vpk { try fm.moveItem(at: root, to: incoming) }
                else { moved = try await Task.detached { try NWPS2Files.place(root, at: incoming) }.value }
                do { try settle(incoming, as: id) } catch {
                    if moved { try? fm.moveItem(at: incoming, to: root) }
                    throw error
                }
                installed.append(id)
                confirm(L("%@ installato.", sfo["TITLE"] ?? id))
            } catch {
                report(L("Installazione non riuscita: %@", error.localizedDescription))
            }
            try? fm.removeItem(at: staging)
        }
        return installed
    }

    private func settle(_ incoming: URL, as id: String) throws {
        let destination = NWVitaGames.folder.appendingPathComponent(id, isDirectory: true)
        try fm.createDirectory(at: NWVitaGames.folder, withIntermediateDirectories: true)
        if let earlier = NWVitaGames.installed()[id] { try fm.removeItem(at: earlier) }
        if fm.fileExists(atPath: destination.path) { try fm.moveItem(at: destination, to: NWStorageLinks.freeName(destination)) }
        try fm.moveItem(at: incoming, to: destination)
        NWVitaGames.add([id])
    }


    func clearInterrupted() {
        for name in (try? fm.contentsOfDirectory(atPath: importsFolder.path)) ?? [] where name.hasPrefix("staging-") || name.hasPrefix("incoming-") {
            try? fm.removeItem(at: importsFolder.appendingPathComponent(name))
        }
    }

    private static var alreadyInstalled: String { L("Questo gioco è già installato. Per sostituirlo, elimina prima quello nella libreria.") }

    private func takeArrivals() async {
        guard !takingArrivals, busy == nil else { return }
        takingArrivals = true
        nextArrivals?.cancel()
        defer { takingArrivals = false }
        let (ready, copying) = await Task.detached(priority: .utility) { NWVitaGames.arrivals() }.value
        var problems: [String] = [], added = false
        for arrival in ready {
            let name = arrival.url.lastPathComponent
            switch arrival {
            case .title(let id, let folder):
                guard await Self.accepts(folder) else { problems.append(name + ": " + ShellDecryptedOnly.message); await Self.leave(folder); continue }
                NWVitaGames.add([id])
                added = true
            case .container(let folder, let titles):
                var refused: String?
                for title in titles {
                    guard let id = ShellVitaSFO.read(title.appendingPathComponent("sce_sys/param.sfo"))["TITLE_ID"], NWVitaGames.validID(id) else {
                        refused = L("Non trovo sce_sys/param.sfo ed eboot.bin: non sembra un gioco PS Vita estratto."); continue
                    }
                    guard await Self.accepts(title) else { refused = ShellDecryptedOnly.message; continue }
                    guard NWVitaGames.place(title, as: id) else { refused = Self.alreadyInstalled; continue }
                    NWVitaGames.add([id])
                    added = true
                }
                if let refused { problems.append(name + ": " + refused); await Self.leave(folder) }
                else if fm.fileExists(atPath: folder.path) { NWVitaGames.removeIfEmpty(folder) }
            case .package(let url):
                guard busy == nil, ShellSessionCenter.shared.current == nil, ShellCompress.shared.running == nil else { continue }
                collected = []
                let installed = await importExtracted([url], kind: .vpk, replacing: false)
                let reasons = collected ?? []
                collected = nil
                if let id = installed.first, Self.complete(NWVitaGames.location(id), id) { try? fm.removeItem(at: url) }
                else { problems.append(name + ": " + (reasons.last ?? L("Installazione non riuscita."))); await Self.leave(url) }
            }
        }
        if !problems.isEmpty { message = problems.joined(separator: "\n\n") }
        if added { refresh() }
        if copying {
            nextArrivals = Task { [weak self] in
                try? await Task.sleep(for: .seconds(5))
                guard !Task.isCancelled, UIApplication.shared.applicationState == .active else { return }
                self?.nextArrivals = nil
                await self?.takeArrivals()
            }
        }
    }
    private nonisolated static func accepts(_ title: URL) async -> Bool {
        await Task.detached { ShellDecryptedOnly.vitaTitle(title) }.value
    }
    private nonisolated static func leave(_ item: URL) async { await Task.detached { NWVitaGames.leave(item) }.value }
    private static func complete(_ folder: URL, _ id: String) -> Bool {
        let fm = FileManager.default
        return ShellVitaSFO.read(folder.appendingPathComponent("sce_sys/param.sfo"))["TITLE_ID"] == id
            && (fm.fileExists(atPath: folder.appendingPathComponent("eboot.bin").path) || fm.fileExists(atPath: ShellCompressTarget.vitaPack(in: folder).path))
    }

    private func importPack(_ url: URL, replacing: Bool) async -> String? {
        let incoming = importsFolder.appendingPathComponent("incoming-" + UUID().uuidString, isDirectory: true)
        defer { try? fm.removeItem(at: incoming) }
        do {
            try fm.createDirectory(at: incoming, withIntermediateDirectories: true)
            var files: [String] = ShellCompressWorker.vitaMirrors
            let listed = Self.packFiles(url.path).filter { $0 == "eboot.bin" || $0.lowercased().hasPrefix("sce_module/") }
            files += listed
            for relative in files {
                let size = NWCPackReadFile(url.path, relative, nil, 0)
                guard size >= 0, size < 256 << 20 else { continue }
                var data = Data(count: Int(size))
                let read = data.withUnsafeMutableBytes { NWCPackReadFile(url.path, relative, $0.baseAddress, Int(size)) }
                guard read == size else { continue }
                let target = incoming.appendingPathComponent(relative)
                try fm.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
                try data.write(to: target)
            }
            let sfo = ShellVitaSFO.read(incoming.appendingPathComponent("sce_sys/param.sfo"))
            guard let id = sfo["TITLE_ID"], ShellVitaSFO.validTitleID(id) else {
                report(L("Non trovo sce_sys/param.sfo ed eboot.bin: non sembra un gioco PS Vita estratto.")); return nil
            }
            guard host.runningTitleID != id else { report(L("Chiudi prima il gioco in corso.")); return nil }
            guard replacing || NWVitaGames.installed()[id] == nil else { report(Self.alreadyInstalled); return nil }
            guard fm.fileExists(atPath: incoming.appendingPathComponent("eboot.bin").path),
                  await Task.detached(operation: { ShellDecryptedOnly.vitaTitle(incoming) }).value else {
                report(ShellDecryptedOnly.message); return nil
            }
            for relative in files where !ShellCompressWorker.vitaMirrors.contains(relative) {
                try? fm.removeItem(at: incoming.appendingPathComponent(relative))
            }
            try? fm.removeItem(at: incoming.appendingPathComponent("sce_module"))
            let pack = ShellCompressTarget.vitaPack(in: incoming.deletingLastPathComponent().appendingPathComponent(id))
            let packed = incoming.appendingPathComponent(pack.lastPathComponent)
            let moved = try await Task.detached { try NWPS2Files.place(url, at: packed) }.value
            do { try settle(incoming, as: id) } catch {
                if moved { try? fm.moveItem(at: packed, to: url) }
                throw error
            }
            confirm(L("%@ installato.", sfo["TITLE"] ?? id))
            return id
        } catch {
            report(L("Installazione non riuscita: %@", error.localizedDescription))
            return nil
        }
    }

    private func report(_ text: String) {
        if collected != nil { collected?.append(text) } else if !quietImport { message = text }
    }
    private func confirm(_ text: String) { if !quietImport { notice = text } }

    nonisolated static func packFiles(_ path: String) -> [String] {
        final class Box { var names: [String] = [] }
        let box = Box()
        _ = NWCPackList(path, { user, relative, _ in
            guard let user, let relative else { return }
            Unmanaged<Box>.fromOpaque(user).takeUnretainedValue().names.append(String(cString: relative))
        }, Unmanaged.passUnretained(box).toOpaque())
        return box.names
    }

    private nonisolated static func titleRoot(in folder: URL) -> URL? {
        let fm = FileManager.default
        if fm.fileExists(atPath: folder.appendingPathComponent("sce_sys/param.sfo").path) { return folder }
        let children = ((try? fm.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.isDirectoryKey])) ?? [])
            .filter { !$0.lastPathComponent.hasPrefix(".") && !$0.lastPathComponent.hasPrefix("__MACOSX") }
        if children.count == 1, fm.fileExists(atPath: children[0].appendingPathComponent("sce_sys/param.sfo").path) { return children[0] }
        return nil
    }
}

enum ShellVitaSection {
    static var importNote: String { ShellDecryptedOnly.message }
    static func multipleSelection(_ kind: ShellVitaLibrary.Kind?) -> Bool { true }
}

struct ShellVitaIcon: View {
    let title: ShellVitaTitle
    var body: some View {
        if let url = title.icon, let image = UIImage(contentsOfFile: url.path) {
            Image(uiImage: image).resizable().scaledToFill()
                .clipShape(RoundedRectangle(cornerRadius: 14, style: .continuous))
                .contentShape(RoundedRectangle(cornerRadius: 14, style: .continuous))
                .overlay(RoundedRectangle(cornerRadius: 14, style: .continuous).strokeBorder(ShellTheme.rim, lineWidth: 1))
        } else {
            ShellVitaCover(title: title.title)
        }
    }
}

struct ShellVitaCover: View {
    let title: String
    var body: some View {
        ZStack {
            LinearGradient(colors: [Color(hex: 0x2B2F6B), Color(hex: 0x1F5A6E)], startPoint: .topLeading, endPoint: .bottomTrailing)
            Image(uiImage: ShellTheme.compass).resizable().scaledToFit().opacity(0.16).padding(6).offset(x: 12, y: 14)
            VStack(spacing: 2) {
                Text(String(title.prefix(1)).uppercased()).font(ShellTheme.display(22)).foregroundStyle(.white)
                Text(verbatim: "VITA").font(.system(size: 9, weight: .bold)).tracking(1.5).foregroundStyle(.white.opacity(0.75))
            }
        }
        .clipShape(RoundedRectangle(cornerRadius: 14, style: .continuous))
    }
}
