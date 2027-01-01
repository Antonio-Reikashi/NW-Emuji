// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UniformTypeIdentifiers

enum ShellConsoleFamily: String, CaseIterable, Identifiable {
    case playstation, nintendoHandheld, nintendoHome, xbox, sega, nec, bandai, computers, novels
    var id: String { rawValue }

    var title: String {
        switch self {
        case .playstation: "PlayStation"
        case .nintendoHandheld: L("Nintendo · portatili")
        case .nintendoHome: L("Nintendo · da casa")
        case .xbox: "Xbox"
        case .sega: "Sega"
        case .nec: "NEC"
        case .bandai: "Bandai"
        case .computers: L("Computer · Atari")
        case .novels: L("Visual novel")
        }
    }

    private var order: [ShellConsole] {
        switch self {
        case .playstation: [.ps2, .psp, .vita, .ps1]
        case .nintendoHandheld: [.n3ds, .nds, .gba, .gbc, .gb]
        case .nintendoHome: [.nx, .wiiu, .gc, .wii, .n64, .snes, .nes]
        case .xbox: [.x360, .xbox]
        case .sega: [.md, .sms, .gg, .sg1000]
        case .nec: [.pce, .sgx]
        case .bandai: [.ws, .wsc]
        case .computers: [.c64, .amiga, .cpc, .zx, .msx, .msx2, .a26]
        case .novels: [.vn]
        }
    }

    var members: [ShellConsole] { order.filter(\.isIncluded) }
    static var present: [ShellConsoleFamily] { allCases.filter { !$0.members.isEmpty } }
    static func of(_ console: ShellConsole) -> ShellConsoleFamily {
        allCases.first { $0.order.contains(console.isWii ? .wii : console) } ?? .playstation
    }
}

extension ShellConsole {
    static var shelf: [ShellConsole] { ShellConsoleFamily.present.flatMap(\.members) }
    var family: ShellConsoleFamily { ShellConsoleFamily.of(self) }

    var shortLabel: String {
        switch self {
        case .ps1: "PS1"; case .ps2: "PS2"; case .psp: "PSP"; case .vita: "PS Vita"; case .n3ds: "3DS"; case .gc: "GameCube"; case .wii: "Wii"; case .nx: ShellSwitchName.short; case .x360: "Xbox 360"; case .xbox: "Xbox"; case .wiiu: "Wii U"
        case .nds: "DS"; case .a26: "2600"; case .sg1000: "SG-1000"; case .n64: "N64"; case .amiga: "Amiga"; case .zx: "ZX Spectrum"; case .vn: "VN"
        default: rawValue.uppercased()
        }
    }

    var coreName: String {
        switch self {
        case .ps2: "PS2Emuji-Core"
        case .psp: "PSPEmuji-Core"
        case .vita: "PSVEmuji-Core"
        case .n3ds: "3DSEmuji-Core"
        case .gc, .wii, .wiiNunchuk, .wiiClassic, .wiiRemote: "GCWiiEmuji-Core"
        case .nx: ShellSwitchName.core
        case .x360: "X360Emuji-Core"
        case .xbox: "XboxEmuji-Core"
        case .wiiu: "WiiUEmuji-Core"
        case .vn: "HTML5Emuji-Player"
        default: "RetroEmuji-Core"
        }
    }

    var formats: [String] {
        switch self {
        case .ps2: ["ISO", "CHD", "CSO", "ZSO", "BIN", "IMG", "MDF", "GZ", "ELF"]
        case .psp: ["ISO", "CSO", "CHD", "PBP", "ELF"]
        case .vita: ["VPK"]
        case .n3ds: ShellDiscProbe.n3dsGameTypes.filter { !$0.hasPrefix("z") }.sorted().map { $0.uppercased() }
        case .gc: (NWPlayerSystem.gameCubeTypes.subtracting(ShellHomebrew.dolphinTypes).sorted() + ShellHomebrew.dolphinTypes.sorted()).map { $0.uppercased() }
        case .wii: (NWPlayerSystem.wiiTypes.subtracting(ShellHomebrew.dolphinTypes).sorted() + ShellHomebrew.dolphinTypes.sorted()).map { $0.uppercased() }
        case .ps1: ["CUE/BIN", "ISO", "ZIP", "EXE"]
        case .gb: ["GB", "ZIP"]; case .gbc: ["GBC", "ZIP"]; case .gba: ["GBA", "ZIP"]; case .nds: ["NDS", "ZIP"]
        case .snes: ["SFC", "SMC", "ZIP"]; case .nes: ["NES", "ZIP"]; case .md: ["MD", "GEN", "BIN", "ZIP"]
        case .sms: ["SMS", "ZIP"]; case .gg: ["GG", "ZIP"]; case .pce: ["PCE", "ZIP"]; case .sgx: ["SGX", "ZIP"]
        case .ws: ["WS", "ZIP"]; case .wsc: ["WSC", "ZIP"]; case .msx: ["MSX", "ROM", "ZIP"]; case .msx2: ["MSX2", "ROM", "ZIP"]
        case .a26: ["A26", "ZIP"]; case .sg1000: ["SG", "ZIP"]; case .n64: ["N64", "Z64", "V64"]
        case .c64: computer(["D64", "D71", "D81", "G64", "T64", "TAP", "PRG", "P00", "CRT", "M3U"])
        case .amiga: computer(["ADF", "ADZ", "DMS", "HDF", "HDZ", "LHA", "M3U"])
        case .cpc: computer(["DSK", "CDT", "SNA", "CPR", "M3U"])
        case .zx: computer(["TAP", "TZX", "Z80", "SNA", "SZX", "DSK", "TRD", "SCL", "M3U"])
        case .wiiNunchuk, .wiiClassic, .wiiRemote: []
        case .nx: ShellSwitchName.formats
        case .x360: [XL("Cartella con default.xex"), "XEX"]
        case .xbox: ["ISO", "XISO", "CHD", "CSO", "CCI"]
        case .wiiu: ["WUA", WL("Cartella del titolo (code, content, meta)"), "RPX", "WUHB"]
        case .vn: [L("Cartella HTML5 (index.html e tyrano)"), "ZIP"]
        }
    }

    private func computer(_ known: [String]) -> [String] {
#if NW_EMUJI_RETRO
        guard let system = GameSystem(rawValue: rawValue) else { return [] }
        return known.filter { NWComputers.takes(system, $0) } + ["ZIP"]
#else
        return []
#endif
    }

    var discSystem: NWPlayerSystem? {
        switch self {
        case .ps2: .ps2
        case .psp: .psp
        case .gc: NWPlayerSystem.allCases.contains(.gc) ? .gc : nil
        case .wii: NWPlayerSystem.allCases.contains(.wii) ? .wii : nil
        case .nx: .nx
        case .x360: NWPlayerSystem.allCases.contains(.x360) ? .x360 : nil
        case .xbox: NWPlayerSystem.allCases.contains(.xbox) ? .xbox : nil
        case .wiiu: NWPlayerSystem.allCases.contains(.wiiu) ? .wiiu : nil
        case .vn: .vn
        default: nil
        }
    }

#if NW_EMUJI_RETRO
    var retroSystem: GameSystem? { GameSystem(rawValue: rawValue) }
#endif

    @MainActor var missingRequirement: String? {
        switch self {
        case .ps2:
            return ShellState.shared.canBootPS2Game ? nil : L("Serve il BIOS della tua console")
        case .vita:
            return ShellVitaLibrary.shared.firmwareNeed
        case .wii:
#if NW_DOLPHIN
            return ShellWiiEngine.available ? nil : L("Motore Wii non ancora incluso")
#else
            return nil
#endif
        default:
            return nil
        }
    }
}

extension ShellLoungeItem {
    var formatLabel: String? {
        if case .vita = source { return L("Cartella installata") }
        guard let file else { return nil }
        let ext = file.pathExtension.uppercased()
        if ext == "NWPK" { return L("Pacchetto compresso") }
        return ext.isEmpty ? nil : ext
    }

    var visibleFolder: URL? {
        guard let file else { return nil }
        let documents = NWStorage.documents.standardizedFileURL.path
        let path = file.standardizedFileURL.path
        guard path.hasPrefix(documents + "/") else { return nil }
        return file.hasDirectoryPath ? file : file.deletingLastPathComponent()
    }

#if NW_EMUJI_RETRO
    var isRetro: Bool {
        if case .other(let game) = source { return game.retro != nil }
        return false
    }
#else
    var isRetro: Bool { false }
#endif

    var weight: Double {
        var value = favorite ? 2.0 : 0
        if let played { value += max(0, 3 - Date().timeIntervalSince(played) / 86_400 / 10) }
        else if let recentRank { value += max(0, 1.5 - Double(recentRank) * 0.1) }
        return value
    }
}

extension ShellLoungeCatalog {
    @MainActor static func items(discs: [NWPlayerGame], favorites: Set<String>) -> [ShellLoungeItem] {
        rows(discs: discs, favorites: favorites).filter { row in ShellConsole.allCases.contains { $0.rawValue == row.id } }
            .flatMap(\.items)
    }

    @MainActor static func playedText(_ item: ShellLoungeItem) -> String {
        if let date = item.played { return relative.localizedString(for: date, relativeTo: Date()) }
        return item.recentRank != nil ? L("Giocato di recente") : L("Mai giocato")
    }
    @MainActor private static let relative: RelativeDateTimeFormatter = { let f = RelativeDateTimeFormatter(); f.unitsStyle = .short; return f }()
}

extension ShellLoungeItem {
    @MainActor var compressTarget: ShellCompressTarget? {
        switch source {
        case .disc(let game): return ShellCompressTarget.disc(game)
        case .vita(let title): return ShellVitaLibrary.shared.compressTarget(title)
#if NW_UNIFIED_COLLECTION
        case .other(let game):
            guard game.system == .n3ds, let url = game.additional?.url else { return nil }
            return ShellCompressTarget.threeDS(url, title: game.title)
#endif
        }
    }

    @MainActor var expandTarget: ShellCompressTarget? {
        switch source {
        case .disc(let game): return ShellCompressTarget.expand(game)
        case .vita(let title): return ShellVitaLibrary.shared.expandTarget(title)
#if NW_UNIFIED_COLLECTION
        case .other(let game):
            guard game.system == .n3ds, let url = game.additional?.url else { return nil }
            return ShellCompressTarget.expandThreeDS(url, title: game.title)
#endif
        }
    }

    static let compressedExtensions: Set<String> = ["chd", "cso", "zso", "rvz", "gcz", "wia", "ciso", "znup", "zcci", "zcxi", "z3dsx", "zip", "wua"]

    @MainActor var isCompressed: Bool {
        switch source {
        case .disc(let game) where game.system == .x360:
            return FileManager.default.fileExists(atPath: ShellCompressTarget.x360Pack(in: game.url.deletingLastPathComponent()).path)
        case .disc(let game) where game.system == .wii && game.url.pathExtension.lowercased() == "rvz":
            return NWCRvzState(game.url.path, nil) != 0
        case .disc(let game): return Self.compressedExtensions.contains(game.url.pathExtension.lowercased())
        case .vita(let title):
            return FileManager.default.fileExists(atPath: ShellCompressTarget.vitaPack(in: title.folder).path)
#if NW_UNIFIED_COLLECTION
        case .other(let game):
            return game.additional.map { Self.compressedExtensions.contains($0.url.pathExtension.lowercased()) } ?? false
#endif
        }
    }
}

extension ShellLoungeActions {
    @MainActor func launch(_ item: ShellLoungeItem, fromStart: Bool = false) {
        switch item.source {
        case .disc(let game): launchDisc(game)
        case .vita(let title): ShellVitaLibrary.shared.launch(title)
#if NW_UNIFIED_COLLECTION
        case .other(let game): ShellOtherPlayers.shared.launch(game, resume: !fromStart)
#endif
        }
    }

    @MainActor func toggleFavorite(_ item: ShellLoungeItem) {
        switch item.source {
        case .disc, .vita:
            ShellLibraryMemory.toggleFavorite(item.id)
            favoritesChanged()
#if NW_UNIFIED_COLLECTION
        case .other(let game):
            NWUnifiedLibrary.shell.favorite(game.id)
            favoritesChanged()
#endif
        }
    }

    @MainActor func removeConfirmed(_ item: ShellLoungeItem) {
        if case .disc(let game) = item.source { deleteDisc(game) } else { _ = ShellGameRemoval.remove(item, data: false) }
        favoritesChanged()
    }

    @MainActor func openSettings(_ item: ShellLoungeItem, present: (ShellLibrarySheet) -> Void) {
        if case .disc(let game) = item.source, game.system == .ps2 { discSettings(game); return }
        present(.gameSettings(item))
    }
}

enum ShellLibrarySheet: Identifiable {
    case gameSettings(ShellLoungeItem)
    case consoleSettings(ShellConsole)
    case controls(ShellConsole)
#if NW_EMUJI_RETRO
    case systemFiles(ShellConsole)
#endif
    case bios, memoryCards, saveExport, saveImport
    case editNote(ShellLoungeItem)
    case collections(ShellLoungeItem)
    case cover(ShellLoungeItem)

    var id: String {
        switch self {
        case .gameSettings(let item): "game:" + item.id
        case .consoleSettings(let console): "console:" + console.rawValue
        case .controls(let console): "controls:" + console.rawValue
#if NW_EMUJI_RETRO
        case .systemFiles(let console): "files:" + console.rawValue
#endif
        case .bios: "bios"
        case .memoryCards: "cards"
        case .saveExport: "export"
        case .saveImport: "import"
        case .editNote(let item): "note:" + item.id
        case .collections(let item): "collections:" + item.id
        case .cover(let item): "cover:" + item.id
        }
    }
}

struct ShellLibrarySheetView: View {
    let sheet: ShellLibrarySheet

    var body: some View {
        Group {
            switch sheet {
            case .gameSettings(let item): gameSettings(item)
            case .consoleSettings(let console): ShellSettingsView.console { ShellConsoleSettingsPage(console: console) }
            case .controls(let console):
                NavigationStack {
                    Group {
                        if console == .ps2 { ShellControlsSettings().navigationTitle("Comandi") } else { ShellConsoleControllerSettings(console: console) }
                    }
                    .shellCloseButton()
                }
#if NW_EMUJI_RETRO
            case .systemFiles(let console):
                if let system = console.retroSystem { NavigationStack { ShellComputerFilesView(system: system).shellCloseButton() } }
#endif
            case .bios: NavigationStack { ShellBIOSSettings().shellCloseButton() }
            case .memoryCards: NavigationStack { ShellMemoryCardSettings().shellCloseButton() }
            case .saveExport: NavigationStack { ShellSaveExportView().shellCloseButton() }
            case .saveImport: NavigationStack { ShellSaveImportView().shellCloseButton() }
            case .editNote(let item): ShellGameNoteEditor(item: item)
            case .collections(let item): ShellCollectionPicker(item: item)
            case .cover(let item): ShellCoverSheet(item: item)
            }
        }
        .preferredColorScheme(.dark)
    }

    @ViewBuilder private func gameSettings(_ item: ShellLoungeItem) -> some View {
        switch item.source {
        case .disc(let game):
            switch game.system {
            case .ps2: ShellGameSettingsView(game: game)
            case .psp: NavigationStack { ShellPSPSettings().shellCloseButton() }
            case .nx: NavigationStack { ShellSwitchSettingsView().shellCloseButton() }
            case .x360: NavigationStack { ShellX360SettingsView(game: game.url.deletingLastPathComponent().lastPathComponent).shellCloseButton() }
            case .xbox: NavigationStack { ShellXboxSettingsView(game: ShellXboxHost.profileName(game), gameTitle: game.title).shellCloseButton() }
            case .wiiu: NavigationStack { ShellWiiUSettingsView(game: ShellWiiUHost.profileName(game), gameTitle: game.title).shellCloseButton() }
            case .vn: EmptyView()
            case .gc, .wii:
#if NW_DOLPHIN
                if game.system == .gc { NavigationStack { ShellGCSettingsView().shellCloseButton() } }
                else { NavigationStack { ShellWiiSettingsView().shellCloseButton() } }
#else
                EmptyView()
#endif
            }
        case .vita(let title):
            ShellSheetFrame(title: LocalizedStringKey(title.title)) { ShellVitaSettingsView(titleID: title.id) }
#if NW_UNIFIED_COLLECTION
        case .other(let game):
#if NW_EMUJI_RETRO
            if let retro = game.retro {
                ShellSheetFrame(title: LocalizedStringKey(retro.system.title)) { ShellRetroOptionsView(system: retro.system, game: retro) }
            } else {
                ShellSheetFrame(title: LocalizedStringKey(game.title)) { ShellForm { NW3DSGraphicsOptions() } }
            }
#else
            ShellSheetFrame(title: LocalizedStringKey(game.title)) { ShellForm { NW3DSGraphicsOptions() } }
#endif
#endif
        }
    }
}

struct ShellConsoleSettingsPage: View {
    let console: ShellConsole
    var body: some View {
        switch console {
        case .ps2: ShellPS2SettingsHub()
        case .psp: ShellPSPSettings()
        case .vita: ShellVitaSettingsView(titleID: "").navigationTitle("PS Vita")
        case .nx: ShellSwitchSettingsView()
        case .x360: ShellX360SettingsView(game: nil)
        case .xbox: ShellXboxSettingsView(game: nil)
        case .wiiu: ShellWiiUSettingsView(game: nil)
#if NW_UNIFIED_COLLECTION
        case .n3ds: ShellN3DSSettingsHub()
#endif
#if NW_DOLPHIN
        case .gc: ShellGCSettingsView()
        case .wii, .wiiNunchuk, .wiiClassic, .wiiRemote: ShellWiiSettingsView()
#endif
        default:
#if NW_EMUJI_RETRO
            if let system = console.retroSystem {
                ShellRetroOptionsView(system: system).navigationTitle(system.title)
            } else {
                ShellConsoleControllerSettings(console: console)
            }
#else
            ShellConsoleControllerSettings(console: console)
#endif
        }
    }
}

extension View {
    func shellLibrarySheets(_ sheet: Binding<ShellLibrarySheet?>, emujiBIOS: Binding<Bool>) -> some View {
        self
            .sheet(item: sheet) { ShellLibrarySheetView(sheet: $0) }
            .fullScreenCover(isPresented: emujiBIOS) { ShellEmujiBIOSView { emujiBIOS.wrappedValue = false } }
    }
}

struct ShellConsoleTool: Identifiable {
    let id: String
    let title: String
    let symbol: String
    var prominent = false
    let run: () -> Void
}

@MainActor
enum ShellConsoleTools {
    static func tools(_ console: ShellConsole, open: @escaping (ShellLibrarySheet) -> Void, emujiBIOS: @escaping () -> Void,
                      includeAdd: Bool = true) -> [ShellConsoleTool] {
        let state = ShellState.shared
        var list: [ShellConsoleTool] = []
        if includeAdd {
            list.append(ShellConsoleTool(id: "add", title: L("Aggiungi"), symbol: "plus", prominent: true) { ShellImportCenter.shared.add(console) })
        }
        guard console.hasPad else { return list }
        list.append(ShellConsoleTool(id: "settings", title: L("Impostazioni"), symbol: "slider.horizontal.3") { open(.consoleSettings(console)) })
        list.append(ShellConsoleTool(id: "controls", title: L("Comandi"), symbol: "gamecontroller") { open(.controls(console)) })
        switch console {
        case .ps2:
            list.append(ShellConsoleTool(id: "bios", title: "BIOS", symbol: "cpu") { open(.bios) })
            list.append(ShellConsoleTool(id: "cards", title: L("Memory card"), symbol: "sdcard") { open(.memoryCards) })
            if state.emujiBIOS {
                list.append(ShellConsoleTool(id: "emujiBIOS", title: L("Avvia il BIOS"), symbol: "power", run: emujiBIOS))
                if state.biosAvailable {
                    list.append(ShellConsoleTool(id: "consoleBIOS", title: L("Avvia il BIOS della console"), symbol: "power") { state.bootBIOS() })
                }
            } else if state.biosAvailable {
                list.append(ShellConsoleTool(id: "consoleBIOS", title: L("Avvia il BIOS"), symbol: "power") { state.bootBIOS() })
            }
            if !state.biosAvailable {
                list.append(ShellConsoleTool(id: "importBIOS", title: L("Importa il BIOS"), symbol: "square.and.arrow.down") { ShellImportCenter.shared.importBIOS() })
            }
        case .c64, .amiga, .cpc, .zx:
            list.append(ShellConsoleTool(id: "systemFiles", title: L("File di sistema"), symbol: "cpu") { open(.systemFiles(console)) })
        default: break
        }
        return list
    }
}

@MainActor @Observable
final class ShellImportCenter {
    static let shared = ShellImportCenter()

    enum Request: Equatable {
        case games(ShellConsole?)
        case bios
        case vita(ShellVitaLibrary.Kind)
    }

    var request: Request? { didSet { if let request { pending = request } } }
    private var pending: Request?
    var vitaChoice = false
    private var running = 0
    var busy: Bool { running > 0 }
    private(set) var finished = 0

    func add(_ console: ShellConsole?) {
        if busy { ShellState.shared.notify(L("Importazione in corso. Puoi scegliere altri file: verranno aggiunti anche questi.")) }
        if console == .vita {
            guard vitaChoice else { vitaChoice = true; return }
            vitaChoice = false
            Task { @MainActor in self.vitaChoice = true }
        } else { present(.games(console)) }
    }
    func importBIOS() { present(.bios) }
    func importVita(_ kind: ShellVitaLibrary.Kind) { present(.vita(kind)) }

    private func present(_ next: Request) {
        guard request != nil else { request = next; return }
        request = nil
        pending = nil
        Task { @MainActor in self.request = next }
    }

    var types: [UTType] {
        if case .vita(let kind) = request { return kind.types }
        if case .games = request { return [.data, .folder] }
        return [.data]
    }
    var multiple: Bool {
        if case .vita(let kind) = request { return ShellVitaSection.multipleSelection(kind) }
        return true
    }

    func completed(_ result: Result<[URL], Error>) {
        let current = request ?? pending
        request = nil
        pending = nil
        let state = ShellState.shared
        guard case .success(let urls) = result, !urls.isEmpty, let current else {
            if case .failure(let error) = result { state.message = error.localizedDescription }
            return
        }
        switch current {
        case .vita(let kind):
            let library = ShellVitaLibrary.shared
            switch kind {
            case .firmware: begin(); Task { await library.installFirmware(urls); finish() }
            case .vpk, .folder: begin(); Task { await library.importExtracted(urls, kind: kind); finish() }
            }
        case .bios:
            begin()
            Task {
                do { try await NWPS2Files.importFiles(urls, bios: true); state.notify("BIOS importato.") }
                catch { state.message = error.localizedDescription }
                finish()
            }
        case .games(let chosen):
            begin()
            Task {
                await Self.importRouted(urls, chosen: chosen)
                finish()
            }
        }
    }


    private func begin() {
        if running == 0 { _ = NWPS2Files.takeCopied() }
        running += 1
    }

    private func finish() {
        running = max(0, running - 1)
        finished += 1
        let copied = NWPS2Files.takeCopied()
        guard !copied.isEmpty else { return }
        let state = ShellState.shared
        let note = L("Copiati invece che spostati, perché la posizione d’origine non lo permette: %@", copied.prefix(8).joined(separator: ", ") + (copied.count > 8 ? "…" : ""))
        if let message = state.message { state.message = message + "\n" + note }
        else if let notice = state.notice { state.notify(notice.text + "\n" + note) }
        else { state.notify(note) }
    }

    static func importRouted(_ urls: [URL], chosen: ShellConsole?) async {
        let scoped = urls.filter { $0.startAccessingSecurityScopedResource() }
        defer { scoped.forEach { $0.stopAccessingSecurityScopedResource() } }
        defer { ShellImportVerdicts.shared.unload() }
        var discs: [NWPlayerSystem: [URL]] = [:]
        var retro: [URL] = [], n3ds: [URL] = [], vita: [URL] = []
        let chosenTarget = chosen.flatMap(ShellImportProbe.Target.init)
#if NW_EMUJI_RETRO
        let unpackHere = chosen == nil || chosen?.retroSystem != nil
#endif
        let novels = await Task.detached(priority: .userInitiated) {
            urls.filter { (chosen == .vn && ShellNovelHost.isDirectory($0)) || ShellNovelHost.isGameFolder($0) || ShellNovelHost.isGameArchive($0, any: chosen == .vn) }
        }.value
        let novelImport = novels.isEmpty ? (added: 0, notes: [String]()) : await ShellNovelHost.importItems(novels)
        let urls = urls.filter { !novels.contains($0) }
        let x360 = ShellOptionalConsole.x360.isOn ? urls.filter(ShellX360Host.isGameFolder) : []
        let x360Archives = chosen == .x360 && ShellOptionalConsole.x360.isOn ? urls.filter { !x360.contains($0) && NWPS2Files.archives.contains($0.pathExtension.lowercased()) } : []
        let x360Unpacked = x360Archives.isEmpty ? (added: 0, notes: [String]()) : await ShellX360Host.importArchives(x360Archives)
        let x360Notes = (x360.isEmpty ? [] : await ShellX360Host.importFolders(x360)) + x360Unpacked.notes
        let wiiu = ShellOptionalConsole.wiiu.isOn ? urls.filter(ShellWiiUHost.isGameFolder) : []
        let wiiuNotes = wiiu.isEmpty ? [] : await ShellWiiUHost.importFolders(wiiu)
#if NW_DOLPHIN
        let apps = await Task.detached(priority: .userInitiated) { urls.filter { !x360.contains($0) && !x360Archives.contains($0) && !wiiu.contains($0) }.flatMap(ShellHomebrew.appFolders) }.value
#else
        let apps: [URL] = []
#endif
        let rest = urls.filter { !x360.contains($0) && !x360Archives.contains($0) && !wiiu.contains($0) && !apps.contains($0) }
        let appPaths = apps.map { $0.standardizedFileURL.path + "/" }
        let titles = await Task.detached(priority: .userInitiated) { ShellImportRouting.titleFolders(rest) }.value
        var files = titles.files.filter { file in !appPaths.contains { file.standardizedFileURL.path.hasPrefix($0) } }
        let vitaFolders = titles.vita
        var skippedNotes: [String] = titles.psp.map { ShellImportProbe.message(.variant(.pspFolder), file: $0.lastPathComponent, console: .psp) }
#if NW_UNIFIED_COLLECTION && NW_EMUJI_RETRO
        let wrapFolder = FileManager.default.temporaryDirectory.appendingPathComponent("NWPS1Exe-" + UUID().uuidString, isDirectory: true)
        defer { try? FileManager.default.removeItem(at: wrapFolder) }
        if files.contains(where: { ShellHomebrew.ps1Types.contains($0.pathExtension.lowercased()) }) {
            let picked = files
            let (wrapped, wrapNotes) = await Task.detached(priority: .userInitiated) { () -> ([URL], [String]) in
                var notes: [String] = []
                let out = picked.compactMap { file -> URL? in
                    guard ShellHomebrew.ps1Types.contains(file.pathExtension.lowercased()) else { return file }
                    guard ShellHomebrew.isPS1Executable(file),
                          (try? FileManager.default.createDirectory(at: wrapFolder, withIntermediateDirectories: true)) != nil,
                          let disc = try? ShellHomebrew.ps1Disc(file, in: wrapFolder) else {
                        notes.append(L("Non riconosciuti, restano dove sono: %@", file.lastPathComponent))
                        return nil
                    }
                    return disc
                }
                return (out, notes)
            }.value
            files = wrapped
            skippedNotes += wrapNotes
        }
#endif
        let available = ShellImportRouting.available
        let picked = files
        let (routes, tracks) = await Task.detached(priority: .userInitiated) { () -> ([(URL, ShellImportProbe.Verdict?, ShellImportProbe.Route)], [URL: URL]) in
            let followers = ShellImportProbe.cueFollowers(picked).merging(ShellComputerProbe.followers(picked)) { first, _ in first }
            return (picked.compactMap { url in
                if followers[url.standardizedFileURL] != nil { return nil }
                let ext = url.pathExtension.lowercased()
#if NW_EMUJI_RETRO
                if NWRetroFolders.archives.contains(ext) {
                    if unpackHere { return (url, nil, .target(.ps1)) }
                    if let chosenTarget, chosenTarget.discSystem != nil { return (url, nil, .target(chosenTarget)) }
                }
#endif
                let verdict = ShellImportRouting.verdict(url)
                return (url, verdict, ShellImportProbe.route(verdict, ext: ext, chosen: chosenTarget, available: available))
            }, followers)
        }.value
        var doubtful: [(URL, [ShellImportProbe.Target])] = [], systemFiles: [String] = []
        for (url, verdict, route) in routes {
            let followers = tracks.filter { $0.value == url }.map(\.key)
            switch route {
            case .target(let target):
                if case .cartridge = target, verdict?.target == nil, verdict != nil { ShellImportVerdicts.shared.remember(.found(target), for: url) }
                if target == .ps2, url.pathExtension.lowercased() == "cue" {
                    retro.append(url)
                    discs[.ps2, default: []] += followers
                } else if let system = target.discSystem {
                    discs[system, default: []].append(url)
                } else if target == .n3ds {
                    n3ds.append(url)
                } else if target == .vita {
                    vita.append(url)
                } else {
                    retro.append(url)
                    retro += followers
                }
            case .trial(let candidates):
                doubtful.append((url, candidates))
            case .refuse(let problem):
#if NW_EMUJI_RETRO
                if problem == .firmware, let item = try? NWComputerFirmware.adopt(url) { systemFiles.append(item.title); continue }
#endif
                skippedNotes.append(ShellImportRouting.message(problem, url: url, target: verdict?.target))
            }
        }
#if NW_EMUJI_RETRO
        if !doubtful.isEmpty {
            let outcome = await NWRetroTrial.resolve(doubtful)
            for (url, system) in outcome.resolved {
                ShellImportVerdicts.shared.remember(.found(.cartridge(system)), for: url)
                retro.append(url)
                retro += tracks.filter { $0.value == url }.map(\.key)
            }
            if !outcome.undecided.isEmpty { skippedNotes.append(ShellImportProbe.askMessage(outcome.undecided.map(\.lastPathComponent))) }
        }
#else
        if !doubtful.isEmpty { skippedNotes.append(ShellImportProbe.askMessage(doubtful.map { $0.0.lastPathComponent })) }
#endif
        let missing = ShellImportProbe.missingDiscs(picked.map(\.lastPathComponent))
        if !missing.isEmpty { skippedNotes.append(L("Manca un disco del gioco, aggiungilo quando vuoi: %@", missing.prefix(4).joined(separator: ", "))) }
        let before = libraryIDs()
        var present = 0
        var notes: [String] = novelImport.notes + x360Notes + wiiuNotes + skippedNotes
#if NW_DOLPHIN
        if !apps.isEmpty { notes += await importApps(apps) }
#endif
#if NW_UNIFIED_COLLECTION && NW_EMUJI_RETRO
        if !retro.isEmpty {
            let report = await NWUnifiedLibrary.shell.importRetro(retro)
            present += report.present
            if !report.unknown.isEmpty {
                notes.append(L("Non riconosciuti, restano dove sono: %@", report.unknown.prefix(8).joined(separator: ", ") + (report.unknown.count > 8 ? "…" : "")))
            }
            notes += report.errors.prefix(8)
            systemFiles += report.system
            for archive in report.leftovers {
                if let system = chosen?.discSystem { discs[system, default: []].append(archive) }
                else { notes.append(L("%@: nessun gioco supportato nell’archivio.", archive.lastPathComponent)) }
            }
        }
#endif
        for (system, files) in discs.sorted(by: { $0.key.rawValue < $1.key.rawValue }) where !files.isEmpty {
            do {
                switch system {
                case .ps2: try await NWPS2Files.importFiles(files, bios: false)
                case .psp: try await NWPS2Files.importFiles(files, bios: false, psp: true)
                case .x360:
                    notes += await ShellX360Host.importExecutables(files)
                case .xbox:
                    try FileManager.default.createDirectory(at: ShellXboxHost.gamesFolder, withIntermediateDirectories: true)
                    try await NWPS2Files.importFiles(files, bios: false, customRoot: ShellXboxHost.gamesFolder, customTypes: ShellXboxHost.types)
                case .vn:
                    notes.append(L("Non riconosciuti, restano dove sono: %@", files.prefix(8).map(\.lastPathComponent).joined(separator: ", ")))
                case .wiiu:
                    try FileManager.default.createDirectory(at: ShellWiiUHost.gamesFolder, withIntermediateDirectories: true)
                    for url in files where ShellWiiUHost.encryptedTypes.contains(url.pathExtension.lowercased()) {
                        notes.append(url.lastPathComponent + ": " + WL("WUD e WUX sono immagini cifrate del disco: NW-Emuji avvia soltanto software non cifrato (WUA o cartella del titolo)."))
                    }
                    let plain = files.filter { !ShellWiiUHost.encryptedTypes.contains($0.pathExtension.lowercased()) }
                    if !plain.isEmpty { try await NWPS2Files.importFiles(plain, bios: false, customRoot: ShellWiiUHost.gamesFolder, customTypes: ShellWiiUHost.types) }
                case .nx:
                    try FileManager.default.createDirectory(at: ShellSwitchHost.gamesFolder, withIntermediateDirectories: true)
                    for url in files where ShellDecryptedOnly.switchEncrypted.contains(url.pathExtension.lowercased()) {
                        notes.append(url.lastPathComponent + ": " + ShellDecryptedOnly.message)
                    }
                    let plain = files.filter { !ShellDecryptedOnly.switchEncrypted.contains($0.pathExtension.lowercased()) }
                    if !plain.isEmpty { try await NWPS2Files.importFiles(plain, bios: false, customRoot: ShellSwitchHost.gamesFolder, customTypes: NWPlayerSystem.switchTypes) }
                case .gc, .wii:
#if NW_DOLPHIN
                    for url in files {
                        if ShellHomebrew.isDolphinExecutable(url), ShellHomebrew.console(url) == nil {
                            notes.append(L("Non riconosciuti, restano dove sono: %@", url.lastPathComponent))
                            continue
                        }
                        let target = NWPlayerSystem.dolphinFolder(for: url, chosen: system)
                        try FileManager.default.createDirectory(at: target.folder, withIntermediateDirectories: true)
                        try await NWPS2Files.importFiles([url], bios: false, customRoot: target.folder, customTypes: target.extensions)
                    }
#else
                    break
#endif
                }
            } catch { notes.append(error.localizedDescription) }
        }
#if NW_UNIFIED_COLLECTION
        if !n3ds.isEmpty {
            await NWUnifiedLibrary.shell.importFiles(n3ds, destination: .n3ds)
            NWUnifiedLibrary.shell.message = nil
        }
#endif
        if !vita.isEmpty { await ShellVitaLibrary.shared.importExtracted(vita, kind: .vpk) }
        if !vitaFolders.isEmpty { await ShellVitaLibrary.shared.importExtracted(vitaFolders, kind: .folder) }
        guard !(discs.isEmpty && retro.isEmpty && n3ds.isEmpty && !(vita.isEmpty && vitaFolders.isEmpty) && skippedNotes.isEmpty && x360.isEmpty && x360Archives.isEmpty && wiiu.isEmpty && apps.isEmpty && novels.isEmpty) else { return }
        let added = libraryIDs().subtracting(before).count + novelImport.added + x360.count + x360Unpacked.added - (x360Notes.count - x360Unpacked.notes.count) + wiiu.count - wiiuNotes.count
        var lines: [String] = []
        if added > 0 { lines.append(L("Giochi importati · %ld", added)) }
        if present > 0 { lines.append(L("Già nella libreria · %ld", present)) }
        if !systemFiles.isEmpty { lines.append(L("File di sistema aggiunti: %@", Array(Set(systemFiles)).sorted().joined(separator: ", "))) }
        if notes.isEmpty {
            ShellState.shared.notify(lines.isEmpty ? L("Nessun gioco nuovo nei file scelti.") : lines.joined(separator: "\n"))
        } else {
            ShellState.shared.dismissNotice()
            ShellState.shared.message = (lines + notes).joined(separator: "\n")
        }
    }

#if NW_DOLPHIN
    static func importApps(_ folders: [URL]) async -> [String] {
        await Task.detached(priority: .userInitiated) { () -> [String] in
            var notes: [String] = []
            let fm = FileManager.default
            for folder in folders {
                let name = folder.lastPathComponent
                guard let executable = ShellHomebrew.appExecutable(in: folder), let console = ShellHomebrew.console(executable) else {
                    notes.append(L("Non riconosciuti, restano dove sono: %@", name))
                    continue
                }
                let system: NWPlayerSystem = console == .wii ? .wii : .gc
                guard NWPlayerSystem.allCases.contains(system) else {
                    notes.append(name + ": " + L("Il motore di questa versione non avvia ancora i dischi Wii."))
                    continue
                }
                let destination = system.folder.appendingPathComponent(name, isDirectory: true)
                if fm.fileExists(atPath: destination.path) {
                    notes.append(L("%@ è già nella libreria.", name))
                    continue
                }
                do {
                    try fm.createDirectory(at: system.folder, withIntermediateDirectories: true)
                    try NWPS2Files.place(folder, at: destination)
                } catch {
                    try? fm.removeItem(at: destination)
                    notes.append(name + ": " + error.localizedDescription)
                }
            }
            return notes
        }.value
    }
#endif

    nonisolated static func expandFolders(_ urls: [URL]) -> [URL] {
        urls.flatMap { url -> [URL] in
            guard (try? url.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true else { return [url] }
            var out: [URL] = []
            let walker = FileManager.default.enumerator(at: url, includingPropertiesForKeys: [.isRegularFileKey], options: [.skipsHiddenFiles])
            while let file = walker?.nextObject() as? URL {
                if (try? file.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile) == true { out.append(file) }
            }
            return out.sorted { $0.path < $1.path }
        }
    }

    private static func libraryIDs() -> Set<String> {
        var ids = Set(NWPlayerLibrary.games().map(\.id))
#if NW_UNIFIED_COLLECTION
        ids.formUnion(NWAdditionalLibrary.games().map(\.id))
#if NW_EMUJI_RETRO
        ids.formUnion(NWUnifiedLibrary.shell.retro.games.map(\.id))
#endif
#endif
        return ids
    }

    func importDropped(_ providers: [NSItemProvider]) -> Bool {
        let files = providers.filter { $0.hasItemConformingToTypeIdentifier(UTType.data.identifier) || $0.hasItemConformingToTypeIdentifier(UTType.folder.identifier) }
        guard !files.isEmpty else { return false }
        begin()
        let folder = FileManager.default.temporaryDirectory.appendingPathComponent("NWDrop-" + UUID().uuidString, isDirectory: true)
        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let group = DispatchGroup(), dropped = ShellDroppedFiles()
        for provider in files {
            let suggested = provider.suggestedName
            group.enter()
            let type = provider.hasItemConformingToTypeIdentifier(UTType.folder.identifier) ? UTType.folder : UTType.data
            _ = provider.loadFileRepresentation(forTypeIdentifier: type.identifier) { url, _ in
                defer { group.leave() }
                guard let url else { return }
                var name = suggested ?? url.lastPathComponent
                if (name as NSString).pathExtension.isEmpty, !url.pathExtension.isEmpty { name += "." + url.pathExtension }
                var target = folder.appendingPathComponent((name as NSString).lastPathComponent)
                if FileManager.default.fileExists(atPath: target.path) { target = NWStorageLinks.freeName(target) }
                if (try? FileManager.default.copyItem(at: url, to: target)) != nil { dropped.add(target) }
            }
        }
        group.notify(queue: .main) {
            Task { @MainActor in
                let urls = dropped.urls
                if urls.isEmpty { ShellState.shared.notify("Nessun gioco nuovo nei file scelti.") }
                else { await Self.importRouted(urls, chosen: nil) }
                try? FileManager.default.removeItem(at: folder)
                self.finish()
            }
        }
        return true
    }

    func importOpened(_ url: URL) {
        if request != nil { request = nil; pending = nil }
        vitaChoice = false
        begin()
        ShellState.shared.notify("Importazione…")
        Task {
            let scoped = url.startAccessingSecurityScopedResource()
            let route = await Self.probeOpened(url)
            switch route {
            case .timedOut:
                ShellState.shared.dismissNotice()
                ShellState.shared.message = L("%@ non si può leggere ora: forse è ancora in download. Riprova quando il file è sul dispositivo.", url.lastPathComponent)
            case .routed(let console): await Self.importRouted([url], chosen: console)
            case .unknown:
                ShellState.shared.dismissNotice()
                if let off = ShellOptionalConsole.owner(of: url), !off.isOn {
                    ShellState.shared.message = off.offMessage
                } else {
                    ShellState.shared.message = L("Non riconosciuti, restano dove sono: %@", url.lastPathComponent)
                }
            case .refused:
                ShellState.shared.dismissNotice()
                ShellState.shared.message = ShellDecryptedOnly.message
            }
            if scoped { url.stopAccessingSecurityScopedResource() }
            let inbox = NWStorage.documents.appendingPathComponent("Inbox", isDirectory: true).standardizedFileURL.path + "/"
            if url.standardizedFileURL.path.hasPrefix(inbox) { try? FileManager.default.removeItem(at: url) }
            finish()
        }
    }
}

extension ShellImportCenter {
    enum OpenedRoute: Sendable { case routed(ShellConsole?), unknown, refused, timedOut }

    nonisolated static func probeOpened(_ url: URL, seconds: Double = 30) async -> OpenedRoute {
        await withCheckedContinuation { continuation in
            let once = ShellOpenedOnce(continuation)
            Task.detached(priority: .userInitiated) {
                if ShellDecryptedOnly.refusesOpened(url) { once.resume(.refused); return }
                switch ShellDiscProbe.opened(url) {
                case .routed(let console): once.resume(.routed(console))
                case .unknown: once.resume(.unknown)
                }
            }
            Task.detached {
                try? await Task.sleep(for: .seconds(seconds))
                once.resume(.timedOut)
            }
        }
    }
}

private final class ShellOpenedOnce: @unchecked Sendable {
    private let lock = NSLock()
    private var continuation: CheckedContinuation<ShellImportCenter.OpenedRoute, Never>?
    init(_ continuation: CheckedContinuation<ShellImportCenter.OpenedRoute, Never>) { self.continuation = continuation }
    func resume(_ value: ShellImportCenter.OpenedRoute) {
        lock.lock()
        let pending = continuation
        continuation = nil
        lock.unlock()
        pending?.resume(returning: value)
    }
}

private final class ShellDroppedFiles: @unchecked Sendable {
    private let lock = NSLock()
    private var list: [URL] = []
    func add(_ url: URL) { lock.lock(); list.append(url); lock.unlock() }
    var urls: [URL] { lock.lock(); defer { lock.unlock() }; return list }
}

private struct ShellImportCenterHost: ViewModifier {
    @State private var center = ShellImportCenter.shared
    @State private var vita = ShellVitaLibrary.shared
    @State private var state = ShellState.shared

    func body(content: Content) -> some View {
        content
            .fileImporter(isPresented: Binding(get: { center.request != nil }, set: { if !$0 { center.request = nil } }),
                          allowedContentTypes: center.types, allowsMultipleSelection: center.multiple) { center.completed($0) }
            .onDrop(of: [.data, .folder], isTargeted: nil) { center.importDropped($0) }
            .confirmationDialog("Aggiungi a PS Vita", isPresented: $center.vitaChoice, titleVisibility: .visible) {
                ForEach(ShellVitaLibrary.Kind.offered) { kind in Button(kind.title) { center.importVita(kind) } }
            } message: { Text(ShellVitaSection.importNote) }
#if NW_EMUJI_RETRO
            .modifier(ShellComputerChoiceHost())
#endif
            .onChange(of: vita.message) { _, message in if let message { state.message = message; vita.message = nil } }
            .onChange(of: vita.notice) { _, notice in if let notice { state.notify(notice); vita.notice = nil } }
    }
}

extension View {
    func shellImportCenter() -> some View { modifier(ShellImportCenterHost()) }
}

struct ShellCollection: Codable, Identifiable, Hashable {
    var id: String
    var name: String
    var games: [String]
    var created: Date
}

struct ShellGameNote: Codable, Equatable {
    var title: String?
    var note: String?
    var isEmpty: Bool { (title ?? "").isEmpty && (note ?? "").isEmpty }
}

@MainActor @Observable
final class ShellArchive {
    static let shared = ShellArchive()
    private(set) var collections: [ShellCollection] = []
    private(set) var notes: [String: ShellGameNote] = [:]
    private(set) var revision = 0

    private struct Stored: Codable {
        var format = 1
        var collections: [ShellCollection]
        var notes: [String: ShellGameNote]
    }
    @ObservationIgnored private let url = NWStorage.applicationSupport.appendingPathComponent("NWLibrary/archive.json")

    private init() {
        guard let data = try? Data(contentsOf: url), let stored = try? JSONDecoder().decode(Stored.self, from: data) else { return }
        collections = stored.collections
        notes = stored.notes
    }

    func title(for id: String) -> String? { notes[id]?.title.flatMap { $0.isEmpty ? nil : $0 } }
    func note(for id: String) -> String? { notes[id]?.note.flatMap { $0.isEmpty ? nil : $0 } }

    func setNote(_ id: String, title: String, note: String) {
        let clean = ShellGameNote(title: String(title.trimmingCharacters(in: .whitespacesAndNewlines).prefix(120)),
                                  note: String(note.trimmingCharacters(in: .whitespacesAndNewlines).prefix(600)))
        notes[id] = clean.isEmpty ? nil : clean
        save()
    }

    @discardableResult
    func create(_ name: String, with game: String? = nil) -> ShellCollection? {
        let clean = String(name.trimmingCharacters(in: .whitespacesAndNewlines).prefix(60))
        guard !clean.isEmpty else { return nil }
        let collection = ShellCollection(id: UUID().uuidString, name: clean, games: game.map { [$0] } ?? [], created: Date())
        collections.append(collection)
        save()
        return collection
    }

    func rename(_ id: String, to name: String) {
        let clean = String(name.trimmingCharacters(in: .whitespacesAndNewlines).prefix(60))
        guard !clean.isEmpty, let index = collections.firstIndex(where: { $0.id == id }) else { return }
        collections[index].name = clean
        save()
    }

    func delete(_ id: String) { collections.removeAll { $0.id == id }; save() }

    func moveGame(_ old: String, to new: String) {
        guard old != new else { return }
        var changed = false
        for index in collections.indices {
            if let position = collections[index].games.firstIndex(of: old) { collections[index].games[position] = new; changed = true }
        }
        if let note = notes.removeValue(forKey: old) { notes[new] = note; changed = true }
        if changed { save() }
    }

    func contains(_ game: String, in id: String) -> Bool { collections.first { $0.id == id }?.games.contains(game) ?? false }

    func toggle(_ game: String, in id: String) {
        guard let index = collections.firstIndex(where: { $0.id == id }) else { return }
        if let position = collections[index].games.firstIndex(of: game) { collections[index].games.remove(at: position) }
        else { collections[index].games.append(game) }
        save()
    }

    private func save() {
        revision += 1
        let stored = Stored(collections: collections, notes: notes)
        let url = url
        Task.detached(priority: .utility) {
            guard let data = try? JSONEncoder().encode(stored) else { return }
            try? FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
            try? data.write(to: url, options: .atomic)
        }
    }
}

struct ShellGameNoteEditor: View {
    let item: ShellLoungeItem
    @State private var title = ""
    @State private var note = ""
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            ShellForm {
                Section {
                    TextField(item.title, text: $title)
                        .accessibilityIdentifier("nw.note.title")
                } header: { Text("Titolo") } footer: { ShellFootnote("Il file del gioco non cambia: il titolo vale solo nella libreria.") }
                Section("Nota") {
                    TextField("Una riga sul gioco, dove sei arrivato…", text: $note, axis: .vertical)
                        .lineLimit(3...8)
                        .accessibilityIdentifier("nw.note.text")
                }
            }
            .navigationTitle("Modifica i dati")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("Annulla") { dismiss() } }
                ToolbarItem(placement: .confirmationAction) {
                    Button("Salva") { ShellArchive.shared.setNote(item.id, title: title, note: note); dismiss() }
                        .accessibilityIdentifier("nw.note.save")
                }
            }
            .onAppear {
                title = ShellArchive.shared.title(for: item.id) ?? ""
                note = ShellArchive.shared.note(for: item.id) ?? ""
            }
        }
    }
}

struct ShellCollectionPicker: View {
    let item: ShellLoungeItem
    @State private var archive = ShellArchive.shared
    @State private var newName = ""

    var body: some View {
        NavigationStack {
            ShellForm {
                if !archive.collections.isEmpty {
                    Section("Raccolte") {
                        ForEach(archive.collections) { collection in
                            Button { archive.toggle(item.id, in: collection.id) } label: {
                                HStack {
                                    Text(verbatim: collection.name).foregroundStyle(ShellPage.text)
                                    Spacer()
                                    if archive.contains(item.id, in: collection.id) {
                                        Image(systemName: "checkmark").foregroundStyle(ShellPage.accent)
                                    }
                                }
                            }
                        }
                    }
                }
                Section {
                    HStack {
                        TextField("Nuova raccolta", text: $newName)
                            .accessibilityIdentifier("nw.collection.name")
                        Button("Crea") { archive.create(newName, with: item.id); newName = "" }
                            .disabled(newName.trimmingCharacters(in: .whitespaces).isEmpty)
                            .accessibilityIdentifier("nw.collection.create")
                    }
                } footer: { ShellFootnote("Le raccolte restano su questo dispositivo.") }
            }
            .navigationTitle(Text(verbatim: item.title))
            .navigationBarTitleDisplayMode(.inline)
            .shellCloseButton()
        }
    }
}

enum ShellCoverImages {
    nonisolated(unsafe) private static let cache: NSCache<NSString, UIImage> = {
        let cache = NSCache<NSString, UIImage>(); cache.totalCostLimit = 96 << 20; return cache
    }()

    static func cached(_ url: URL, pixels: Int) -> UIImage? { cache.object(forKey: key(url, pixels)) }

    static func load(_ url: URL, pixels: Int) async -> UIImage? {
        let key = key(url, pixels)
        if let image = cache.object(forKey: key) { return image }
        let path = url.path
        let image = await Task.detached(priority: .utility) { () -> UIImage? in
            guard let source = CGImageSourceCreateWithURL(URL(fileURLWithPath: path) as CFURL, nil) else { return nil }
            let options: [CFString: Any] = [kCGImageSourceCreateThumbnailFromImageAlways: true, kCGImageSourceThumbnailMaxPixelSize: pixels,
                                            kCGImageSourceCreateThumbnailWithTransform: true, kCGImageSourceShouldCacheImmediately: true]
            guard let image = CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary) else { return nil }
            return UIImage(cgImage: image)
        }.value
        if let image { cache.setObject(image, forKey: key, cost: max(1, Int(image.size.width * image.size.height * 4))) }
        return image
    }

    private static func key(_ url: URL, _ pixels: Int) -> NSString { "\(url.path)|\(pixels)" as NSString }
}

struct ShellItemArt: Equatable {
    var photo: UIImage?
    var icon: UIImage?
    var background: UIImage?
    var isEmpty: Bool { photo == nil && icon == nil }
    static func == (a: Self, b: Self) -> Bool { a.photo === b.photo && a.icon === b.icon && a.background === b.background }

    static func load(art url: URL?, background: URL?, icon: Bool, pixels: Int) async -> ShellItemArt {
        var art = ShellItemArt()
        guard let url else { return art }
        if icon {
            art.icon = await ShellCoverImages.load(url, pixels: min(pixels, 512))
            if let background { art.background = await ShellCoverImages.load(background, pixels: pixels) }
        } else {
            art.photo = await ShellCoverImages.load(url, pixels: pixels)
        }
        return art
    }
    static func cached(art url: URL?, background: URL?, icon: Bool, pixels: Int) -> ShellItemArt? {
        guard let url else { return nil }
        if icon {
            guard let image = ShellCoverImages.cached(url, pixels: min(pixels, 512)) else { return nil }
            return ShellItemArt(icon: image, background: background.flatMap { ShellCoverImages.cached($0, pixels: pixels) })
        }
        return ShellCoverImages.cached(url, pixels: pixels).map { ShellItemArt(photo: $0) }
    }
}

extension ShellLoungeItem {
    func titled(_ value: String) -> ShellLoungeItem {
        ShellLoungeItem(id: id, title: value, console: console, source: source, art: art, background: background, artIsIcon: artIsIcon,
                        artIsPhoto: artIsPhoto, favorite: favorite, played: played, recentRank: recentRank, file: file)
    }
}

extension ShellLoungeTone {
    static let collection = ShellLoungeTone(deep: 0x2A2118, light: 0x7A6346, glow: 0xE6C9A0, kanji: "集", kana: "しゅう")
}
