// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit

struct ShellLoungeItem: Identifiable {
    enum Source {
        case disc(NWPlayerGame)
        case vita(ShellVitaTitle)
#if NW_UNIFIED_COLLECTION
        case other(NWUnifiedGame)
#endif
    }
    let id: String
    let title: String
    let console: ShellConsole
    let source: Source
    let art: URL?
    var background: URL? = nil
    var artIsIcon = false
    var artIsPhoto = false
    var artIsCover = false
    let favorite: Bool
    let played: Date?
    let recentRank: Int?
    let file: URL?
}

struct ShellLoungeRow: Identifiable {
    let id: String
    let title: String
    let tone: ShellLoungeTone
    let items: [ShellLoungeItem]
    let signature: String
    init(id: String, title: String, tone: ShellLoungeTone, items: [ShellLoungeItem]) {
        self.id = id; self.title = title; self.tone = tone; self.items = items
        signature = id + "|" + items.map { "\($0.id)\($0.favorite ? "*" : "")\($0.art == nil ? "" : $0.artIsCover ? $0.art!.lastPathComponent : "@")" }.joined(separator: "|")
    }
}

@MainActor
enum ShellLoungeCatalog {
    static func rows(discs: [NWPlayerGame], favorites: Set<String>) -> [ShellLoungeRow] {
        let playedAt = ShellLibraryMemory.playedAt, recent = ShellLibraryMemory.recent
        let fm = FileManager.default
#if NW_UNIFIED_COLLECTION
        let unified = NWUnifiedLibrary.shell
        let byID = Dictionary(unified.games.map { ($0.id, $0) }, uniquingKeysWith: { first, _ in first })
#endif
        let artwork = ShellGameArt.shared
        var missing: [URL] = [], missingDiscs: [NWPlayerGame] = []
        let discItems: [ShellLoungeItem] = discs.map { game in
            var art: URL?, background: URL?, photo = false
            if let found = artwork.cached(game) {
                if let icon = found.icon { art = icon; background = found.background }
                else if let shot = found.photo { art = shot; background = shot; photo = true }
            } else { missingDiscs.append(game) }
#if NW_UNIFIED_COLLECTION
            if art == nil, let match = byID[game.id] {
                let url = unified.thumbnailURL(match)
                if fm.fileExists(atPath: url.path) { art = url }
            }
#endif
            let title = game.url.lastPathComponent.uppercased() == "EBOOT.PBP" ? game.url.deletingLastPathComponent().lastPathComponent : game.title
            return ShellLoungeItem(id: game.id, title: title, console: game.system.console, source: .disc(game), art: art,
                                   background: background, artIsIcon: art != nil && !photo, artIsPhoto: photo,
                                   favorite: favorites.contains(game.id), played: playedAt[game.id], recentRank: recent.firstIndex(of: game.id), file: game.url)
        }
        let vitaLibrary = ShellVitaLibrary.shared
        let vitaItems: [ShellLoungeItem] = vitaLibrary.titles.map { title in
            let key = "vita:" + title.id
            let folder = title.folder
            let pic0 = folder.appendingPathComponent("sce_sys/pic0.png")
            return ShellLoungeItem(id: key, title: title.title, console: .vita, source: .vita(title), art: title.icon,
                                   background: fm.fileExists(atPath: pic0.path) ? pic0 : nil, artIsIcon: true,
                                   favorite: favorites.contains(key), played: playedAt[key], recentRank: recent.firstIndex(of: key), file: folder)
        }
        var otherItems: [ShellLoungeItem] = []
#if NW_UNIFIED_COLLECTION
        otherItems = unified.games.filter { $0.disc == nil && !$0.isDemo && $0.system.shellListed }.map { game in
            var found: ShellGameArtwork?
            if let url = game.additional?.url { found = artwork.cached(url); if found == nil { missing.append(url) } }
            let console = ShellConsole(rawValue: game.system.rawValue) ?? .n3ds
#if NW_EMUJI_RETRO
            if let rom = game.retro {
                let preview = unified.retro.thumbnailURL(rom)
                let photo = FileManager.default.fileExists(atPath: preview.path) ? preview : nil
                return ShellLoungeItem(id: game.id, title: game.title, console: console, source: .other(game),
                                       art: photo, artIsPhoto: photo != nil, favorite: game.favorite,
                                       played: game.lastPlayed, recentRank: nil, file: NWRetroFolders.shownFile(rom.id) ?? unified.retro.romURL(rom))
            }
#endif
            let title = game.title == game.additional?.title ? (found?.title ?? game.title) : game.title
            return ShellLoungeItem(id: game.id, title: title, console: console, source: .other(game), art: found?.icon, artIsIcon: true,
                                   favorite: game.favorite, played: game.lastPlayed, recentRank: nil, file: game.additional?.url)
        }
#endif
        artwork.prepare(missing)
        artwork.prepare(games: missingDiscs)
        let archive = ShellArchive.shared, covers = ShellCovers.shared
        let titled = (discItems + vitaItems + otherItems).map { item in archive.title(for: item.id).map { item.titled($0) } ?? item }
            .map { $0.covered(covers.url($0.id)) }
#if NW_TOOLS_DEV_IMPORT
        let all = titled.map { ShellStoreMock.enabled ? ShellStoreMock.lounge($0) : $0 }
#else
        let all = titled
#endif
        var rows: [ShellLoungeRow] = []
        let recentItems = all.filter { $0.played != nil || $0.recentRank != nil }.sorted { a, b in
            switch (a.played, b.played) {
            case let (x?, y?): return x > y
            case (.some, nil): return true
            case (nil, .some): return false
            case (nil, nil): return (a.recentRank ?? .max) < (b.recentRank ?? .max)
            }
        }
        if !recentItems.isEmpty { rows.append(ShellLoungeRow(id: "recent", title: L("Recenti"), tone: .recent, items: Array(recentItems.prefix(15)))) }
        let favoriteItems = all.filter(\.favorite).sorted { $0.title.localizedStandardCompare($1.title) == .orderedAscending }
        if !favoriteItems.isEmpty { rows.append(ShellLoungeRow(id: "favorites", title: L("Preferiti"), tone: .favorites, items: favoriteItems)) }
        let byKey = Dictionary(all.map { ($0.id, $0) }, uniquingKeysWith: { first, _ in first })
        for collection in archive.collections {
            let items = collection.games.compactMap { byKey[$0] }
            if !items.isEmpty { rows.append(ShellLoungeRow(id: "collection:" + collection.id, title: collection.name, tone: .collection, items: items)) }
        }
        let byConsole = Dictionary(grouping: all, by: \.console)
        for console in ShellConsole.included {
            let items = (byConsole[console] ?? []).sorted { $0.title.localizedStandardCompare($1.title) == .orderedAscending }
            if !items.isEmpty { rows.append(ShellLoungeRow(id: console.rawValue, title: console.title, tone: .console(console), items: items)) }
        }
        return rows
    }

    nonisolated static func size(of url: URL) -> Int64 {
        if url.lastPathComponent.lowercased() == "default.xex" { return size(of: url.deletingLastPathComponent()) }
        if ShellWiiUHost.isTitleExecutable(url) { return size(of: url.deletingLastPathComponent().deletingLastPathComponent()) }
        if let folder = ShellNovelHost.gameFolder(entry: url) { return size(of: folder) }
        let keys: Set<URLResourceKey> = [.isDirectoryKey, .totalFileAllocatedSizeKey, .fileSizeKey]
        guard let values = try? url.resourceValues(forKeys: keys) else { return 0 }
        if values.isDirectory != true { return Int64(values.fileSize ?? values.totalFileAllocatedSize ?? 0) }
        var total: Int64 = 0
        if let files = FileManager.default.enumerator(at: url, includingPropertiesForKeys: Array(keys)) {
            for case let file as URL in files {
                let values = try? file.resourceValues(forKeys: keys)
                total += Int64(values?.fileSize ?? values?.totalFileAllocatedSize ?? 0)
            }
        }
        return total
    }
}

struct ShellLoungeActions {
    var launchDisc: (NWPlayerGame) -> Void
    var discSettings: (NWPlayerGame) -> Void
    var cheats: (NWPlayerGame) -> Void
    var deleteDisc: (NWPlayerGame) -> Void
    var favoritesChanged: () -> Void
    var addGame: () -> Void
    var openSettings: () -> Void
    var openControls: () -> Void
    var standardStyle: () -> Void
    var dismissSheets: () -> Bool
}

@MainActor
enum ShellLoungeChrome {
    static var immersive = false {
        didSet { if immersive != oldValue { NotificationCenter.default.post(name: ShellState.chromeChanged, object: nil) } }
    }
}

struct ShellLoungeMetrics: Equatable {
    let size: CGSize
    let safe: EdgeInsets
    let pixel: CGFloat
    func px(_ value: CGFloat) -> CGFloat { (value / pixel).rounded() * pixel }

    var landscape: Bool { size.width > size.height }
    var unit: CGFloat { min(1.5, max(1, min(size.width, size.height) / 402)) }
    let focusScale: CGFloat = 1.08
    let smallScale: CGFloat = 0.62
    var tileH: CGFloat { px(landscape ? min(350, max(126, size.height * 0.37)) : min(380, max(160, size.width * 0.38 / 0.75))) }
    var tileW: CGFloat { px(tileH * 0.75) }
    var tileSize: CGSize { CGSize(width: tileW, height: tileH) }
    var gap: CGFloat { px(tileW * 0.11) }
    var pitch: CGFloat { tileW + gap }
    var growX: CGFloat { px(tileW * (focusScale - 1)) }
    var growY: CGFloat { px(tileH * (focusScale - 1) / 2) }
    var leading: CGFloat { px(safe.leading + (landscape ? 30 : 22)) }
    var trailing: CGFloat { px(safe.trailing + (landscape ? 30 : 22)) }
    var topBarY: CGFloat { px(safe.top + (landscape ? 12 : 8)) }
    var topBarH: CGFloat { 44 }
    var headingH: CGFloat { px(26 * unit) }
    var barToHeading: CGFloat { landscape ? 16 : 28 }
    var headingToCovers: CGFloat { 12 }
    var coversToTitle: CGFloat { landscape ? 16 : 20 }
    var detailsToNext: CGFloat { landscape ? 20 : 28 }
    var smallRowGap: CGFloat { 24 }
    var headingY: CGFloat { topBarY + topBarH + barToHeading }
    var tilesTop: CGFloat { headingH + headingToCovers + growY }
    var smallTilesTop: CGFloat { headingH + 8 }
    var infoY: CGFloat { headingY + tilesTop + tileH + growY + coversToTitle }
    var infoH: CGFloat { landscape ? 60 : 136 }
    var nextY: CGFloat { infoY + infoH + detailsToNext }
    var nextPitch: CGFloat { px(smallTilesTop + tileH * smallScale + smallRowGap) }
    var focusedExtra: CGFloat { nextY - headingY - nextPitch }
    var titleSize: CGFloat { (landscape ? 25 : 24) * unit }
    var tilesRight: Int { Int(((size.width - leading) / (pitch * smallScale)).rounded(.up)) + 3 }
}

struct ShellLoungeView: View {
    let discs: [NWPlayerGame]
    let favorites: Set<String>
    let actions: ShellLoungeActions

    private enum Sheet: Identifiable {
        case psp, gc, wii, nx, x360, xbox, wiiu, vita(ShellVitaTitle)
#if NW_UNIFIED_COLLECTION
        case n3ds(String)
#if NW_EMUJI_RETRO
        case retro(LibraryGame)
#endif
#endif
        var id: String {
            switch self {
            case .psp: "psp"
            case .gc: "gc"
            case .wii: "wii"
            case .nx: "nx"
            case .x360: "x360"
            case .xbox: "xbox"
            case .wiiu: "wiiu"
            case .vita(let title): "vita:" + title.id
#if NW_UNIFIED_COLLECTION
            case .n3ds(let title): "3ds:" + title
#if NW_EMUJI_RETRO
            case .retro(let game): "retro:" + game.id
#endif
#endif
            }
        }
    }
    private enum Axis { case horizontal, vertical }

    @State private var state = ShellState.shared
    @State private var vita = ShellVitaLibrary.shared
#if NW_UNIFIED_COLLECTION
    @State private var unified = NWUnifiedLibrary.shell
    @State private var players = ShellOtherPlayers.shared
#endif
    @State private var input = ShellLoungeInput()
    @State private var rows: [ShellLoungeRow] = []
    @State private var shelf = ShellLoungeShelf()
    @State private var headings: [String: UIImage] = [:]
    @State private var settledRow = 0
    @State private var sheet: Sheet?
    @State private var toDelete: ShellLoungeItem?
    @State private var revision = 0
    @State private var consolesVisible = false
    @State private var afterPicker: (() -> Void)?
    @State private var librarySheet: ShellLibrarySheet?
    @State private var emujiBIOS = false
    @State private var metrics: ShellLoungeMetrics?
    @State private var backdropImage: UIImage?
    @State private var backdropKey: NSString?
    @State private var coverGeneration = 0
    @State private var coverTask: Task<Void, Never>?
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @Environment(\.scenePhase) private var scenePhase
    @Environment(\.displayScale) private var displayScale

    private var rowIndex: Int { min(shelf.row, max(0, rows.count - 1)) }
    private func column(_ row: ShellLoungeRow) -> Int {
        guard let index = rows.firstIndex(where: { $0.id == row.id }) else { return 0 }
        return min(shelf.column(ofRow: index), max(0, row.items.count - 1))
    }
    private var focusedRow: ShellLoungeRow? { rows.indices.contains(rowIndex) ? rows[rowIndex] : nil }
    private var focused: ShellLoungeItem? {
        guard let row = focusedRow, !row.items.isEmpty else { return nil }
        return row.items[column(row)]
    }
    private var sourceSignature: [Int] {
        var parts = [discs.count, favorites.count, vita.titles.count, revision, ShellGameArt.shared.revision, ShellArchive.shared.revision,
                     ShellGameSizes.shared.revision, ShellCovers.shared.revision]
#if NW_UNIFIED_COLLECTION
        parts.append(unified.additional.count)
#if NW_EMUJI_RETRO
        var retroSignature = Hasher()
        for game in unified.retro.games {
            retroSignature.combine(game.id)
            retroSignature.combine(game.title)
            retroSignature.combine(game.system)
            retroSignature.combine(game.favorite)
            retroSignature.combine(game.lastPlayed)
        }
        parts.append(retroSignature.finalize())
#endif
#endif
        return parts
    }

    var body: some View {
        GeometryReader { geo in
            let safe = geo.safeAreaInsets
            let m = ShellLoungeMetrics(size: CGSize(width: geo.size.width + safe.leading + safe.trailing,
                                                    height: geo.size.height + safe.top + safe.bottom), safe: safe, pixel: 1 / max(1, displayScale))
            ZStack(alignment: .topLeading) {
                backdropLayer(m)
                if rows.isEmpty { emptyState(m) } else {
                    ShellLoungeShelfView(shelf: shelf, rows: rows, headings: headings, metrics: m, coverGeneration: coverGeneration,
                                         reduceMotion: reduceMotion, launch: { launch($0) }, menu: { menuActions($0) })
                        .frame(width: m.size.width, height: m.size.height)
                }
                topBar(m)
                if !rows.isEmpty {
                    ShellLoungeDetails(shelf: shelf, rows: rows, metrics: m, controllerMode: controllerMode, input: input,
                                       launch: { launch($0) }, menu: { AnyView(menu($0)) })
                }
            }
            .frame(width: m.size.width, height: m.size.height, alignment: .topLeading)
            .offset(x: -safe.leading, y: -safe.top)
            .onChange(of: m, initial: true) { _, value in metrics = value; prepareCovers(); renderHeadings() }
        }
        .background(Color(hex: 0x07070C).ignoresSafeArea())
        .preferredColorScheme(.dark)
        .accessibilityIdentifier("nw.lounge")
        .onAppear {
            ShellLoungeChrome.immersive = true
            vita.refresh()
#if NW_UNIFIED_COLLECTION
            unified.refresh()
#endif
            rebuild()
            startInput()
#if NW_TOOLS_DEV_IMPORT
            devScript()
            devRequests()
            if ProcessInfo.processInfo.arguments.contains("--nw-lounge-console-picker") {
                consolesVisible = true
            }
#endif
        }
        .onDisappear { ShellLoungeChrome.immersive = false; input.stop(); coverTask?.cancel() }
        .onChange(of: sourceSignature) { _, _ in rebuild(); prepareCovers() }
        .task(id: "\(metrics?.tileW ?? 0)|\(rows.map(\.id).joined())") {
            guard let m = metrics else { return }
            await ShellLoungeArt.prepareGlows(Array(Set(rows.map(\.tone.glow))).compactMap { glow in rows.first { $0.tone.glow == glow }?.tone },
                                              size: m.tileSize)
        }
        .onChange(of: scenePhase) { _, phase in if phase == .active { input.start() } else { input.stop() } }
        .onReceive(NotificationCenter.default.publisher(for: UIApplication.didBecomeActiveNotification)) { _ in
            vita.refresh()
#if NW_UNIFIED_COLLECTION
            unified.refreshBetweenGames()
#endif
            revision += 1
        }
        .onChange(of: state.screen) { _, screen in if screen == .library { revision += 1 } }
#if NW_UNIFIED_COLLECTION
        .onChange(of: players.additional == nil) { _, closed in if closed { revision += 1 } }
#endif
        .task(id: shelf.settleCount) {
            settledRow = rowIndex
            await showBackdrop()
            try? await Task.sleep(for: .milliseconds(300))
            if !Task.isCancelled { prepareCovers() }
        }
#if NW_EMUJI_RETRO
        .onChange(of: players.retroIsPresented) { _, open in if !open { revision += 1 } }
        .onChange(of: unified.notice) { _, notice in if let notice { state.notify(notice); unified.notice = nil } }
        .onChange(of: unified.message) { _, message in
            if let message { state.message = message; unified.message = nil }
        }
#endif
        .sheet(isPresented: $consolesVisible, onDismiss: {
            let next = afterPicker
            afterPicker = nil
            next?()
        }) { consolePicker }
        .shellLibrarySheets($librarySheet, emujiBIOS: $emujiBIOS)
        .sheet(item: $sheet) { sheet in
            switch sheet {
            case .psp: NavigationStack { ShellPSPSettings().shellCloseButton() }.preferredColorScheme(.dark)
            case .nx: NavigationStack { ShellSwitchSettingsView().shellCloseButton() }.preferredColorScheme(.dark)
            case .x360: NavigationStack { ShellX360SettingsView(game: nil).shellCloseButton() }.preferredColorScheme(.dark)
            case .xbox: NavigationStack { ShellXboxSettingsView(game: nil).shellCloseButton() }.preferredColorScheme(.dark)
            case .wiiu: NavigationStack { ShellWiiUSettingsView(game: nil).shellCloseButton() }.preferredColorScheme(.dark)
            case .gc:
#if NW_DOLPHIN
                NavigationStack { ShellGCSettingsView().shellCloseButton() }.preferredColorScheme(.dark)
#else
                EmptyView()
#endif
            case .wii:
#if NW_DOLPHIN
                NavigationStack { ShellWiiSettingsView().shellCloseButton() }.preferredColorScheme(.dark)
#else
                EmptyView()
#endif
            case .vita(let title):
                ShellSheetFrame(title: LocalizedStringKey(title.title)) { ShellVitaSettingsView(titleID: title.id) }.preferredColorScheme(.dark)
#if NW_UNIFIED_COLLECTION
            case .n3ds(let title):
                ShellSheetFrame(title: LocalizedStringKey(title)) { ShellForm { NW3DSGraphicsOptions() } }.preferredColorScheme(.dark)
#if NW_EMUJI_RETRO
            case .retro(let game):
                ShellSheetFrame(title: LocalizedStringKey(game.system.title)) { ShellRetroOptionsView(system: game.system, game: game) }.preferredColorScheme(.dark)
#endif
#endif
            }
        }
        .confirmationDialog("Eliminare il gioco?", isPresented: Binding(get: { toDelete != nil }, set: { if !$0 { toDelete = nil } }), titleVisibility: .visible) {
            Button("Elimina il gioco installato", role: .destructive) { if let item = toDelete { remove(item) }; toDelete = nil }
            Button("Annulla", role: .cancel) {}
        } message: { ShellDecryptedOnly.vitaDeleteNote }
    }

    private func showBackdrop() async {
        guard let item = focused, let tone = focusedRow?.tone else { return }
        let key = ShellLoungeArt.backdropKey(item, tone)
        guard key != backdropKey else { return }
        let cached = ShellLoungeArt.backdrops.object(forKey: key)
        let image: UIImage?
        if let cached { image = cached } else { image = await ShellLoungeArt.backdrop(for: item, tone: tone) }
        guard !Task.isCancelled, let image else { return }
        backdropKey = key
        backdropImage = image
        prefetchBackdrops()
    }

    private func prefetchBackdrops() {
        guard let row = focusedRow else { return }
        var targets: [(ShellLoungeItem, ShellLoungeTone)] = []
        let col = column(row)
        for c in [col + 1, col - 1] where row.items.indices.contains(c) { targets.append((row.items[c], row.tone)) }
        for r in [rowIndex + 1, rowIndex - 1] where rows.indices.contains(r) {
            let other = rows[r]
            if !other.items.isEmpty { targets.append((other.items[column(other)], other.tone)) }
        }
        let missing = targets.filter { ShellLoungeArt.backdrops.object(forKey: ShellLoungeArt.backdropKey($0.0, $0.1)) == nil }
        guard !missing.isEmpty else { return }
        Task(priority: .utility) { for (item, tone) in missing { _ = await ShellLoungeArt.backdrop(for: item, tone: tone) } }
    }

    private func backdropLayer(_ m: ShellLoungeMetrics) -> some View {
        ZStack {
            ShellLoungeBackdropView(image: backdropImage, fade: reduceMotion ? 0.3 : 0.8, compassAngle: compassAngle, animated: !reduceMotion,
                                    compassCenter: CGPoint(x: m.px(m.size.width * (m.landscape ? 0.86 : 0.78)), y: m.px(m.size.height * (m.landscape ? 0.62 : 0.30))),
                                    compassSide: m.px(min(m.size.width, m.size.height) * 1.05))
            ShellLoungeInk(landscape: m.landscape).equatable()
        }
        .frame(width: m.size.width, height: m.size.height)
        .allowsHitTesting(false)
    }

    private var compassAngle: Double { Double(settledRow) * 45 - 20 }

    private func topBar(_ m: ShellLoungeMetrics) -> some View {
        ZStack(alignment: .topLeading) {
            ShellLoungeTopBar(metrics: m, controllerMode: controllerMode,
                              consoles: { consolesVisible = true }, standard: { actions.standardStyle() }, settings: { actions.openSettings() })
                .equatable()
            Image(uiImage: ShellTheme.compass).resizable().scaledToFit().frame(width: 30, height: 30)
                .offset(x: m.leading, y: m.topBarY + (m.topBarH - 30) / 2)
                .allowsHitTesting(false)
        }
    }

    private func barButton(_ symbol: String, label: String, id: String, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: symbol).font(.system(size: 15, weight: .medium)).foregroundStyle(.white)
                .frame(width: 40, height: 40)
                .loungeGlassButton()
        }
        .buttonStyle(.plain)
        .accessibilityLabel(Text(LocalizedStringKey(label)))
        .accessibilityIdentifier(id)
    }

    private var consolePicker: some View {
        ShellSheetFrame(title: "Console e strumenti") {
            ShellForm {
                Section {
                    hubButton("Aggiungi giochi", symbol: "plus", id: "nw.lounge.hub.add") { actions.addGame() }
                    hubButton("Comandi a schermo e controller", symbol: "gamecontroller", id: "nw.lounge.hub.controls") { actions.openControls() }
                    hubButton("Esporta salvataggi", symbol: "square.and.arrow.up", id: "nw.lounge.hub.export") { librarySheet = .saveExport }
                    hubButton("Importa salvataggi", symbol: "square.and.arrow.down", id: "nw.lounge.hub.import") { librarySheet = .saveImport }
                    hubButton("Impostazioni", symbol: "slider.horizontal.3", id: "nw.lounge.hub.settings") { actions.openSettings() }
                }
                ForEach(ShellConsoleFamily.present) { family in
                    Section {
                        ForEach(family.members) { console in hubRow(console) }
                    } header: { Text(verbatim: family.title) }
                }
            }
        }
        .preferredColorScheme(.dark)
    }

    private func hubButton(_ title: LocalizedStringKey, symbol: String, id: String, action: @escaping () -> Void) -> some View {
        Button {
            afterPicker = action
            consolesVisible = false
        } label: { Label { Text(title).foregroundStyle(ShellPage.text) } icon: { Image(systemName: symbol).foregroundStyle(ShellPage.accent) } }
        .accessibilityIdentifier(id)
    }

    private func hubRow(_ console: ShellConsole) -> some View {
        let row = rows.firstIndex { $0.id == console.rawValue }
        let tools = ShellConsoleTools.tools(console, open: { sheet in librarySheet = sheet }, emujiBIOS: { emujiBIOS = true })
        return HStack(spacing: 12) {
            Button {
                consolesVisible = false
                if let row { shelf.glide(row: row, col: shelf.column(ofRow: row)) } else { afterPicker = { ShellImportCenter.shared.add(console) } }
            } label: {
                HStack(spacing: 12) {
                    ShellLoungeSeal(kanji: ShellLoungeTone.console(console).kanji, size: 25)
                    VStack(alignment: .leading, spacing: 2) {
                        Text(console.title).font(.body).foregroundStyle(ShellPage.text)
                        Text(verbatim: console.missingRequirement.map { console.coreName + " · " + $0 } ?? console.coreName)
                            .font(.footnote).foregroundStyle(console.missingRequirement == nil ? ShellPage.secondary : ShellPage.accent).lineLimit(2)
                    }
                    Spacer(minLength: 4)
                    if let row, rows.indices.contains(row) {
                        Text(String(rows[row].items.count)).monospacedDigit().foregroundStyle(ShellPage.secondary)
                    } else {
                        Text("Nessun gioco").font(.footnote).foregroundStyle(ShellPage.secondary)
                    }
                }
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .accessibilityIdentifier("nw.lounge.console." + console.rawValue)
            Menu {
                ForEach(tools) { tool in
                    Button {
                        afterPicker = tool.run
                        consolesVisible = false
                    } label: { Label(tool.title, systemImage: tool.symbol) }
                }
                if let row, rows.indices.contains(row) {
                    Divider()
                    ShellBulkMenuItems(scope: console.title, items: rows[row].items) { action in
                        afterPicker = action
                        consolesVisible = false
                    }
                }
            } label: {
                Image(systemName: "ellipsis.circle").font(.system(size: 20)).foregroundStyle(ShellPage.accent).frame(width: 44, height: 44)
            }
            .accessibilityLabel(Text("Strumenti della console"))
            .accessibilityIdentifier("nw.lounge.console.tools." + console.rawValue)
        }
    }

    private var controllerMode: Bool {
#if NW_TOOLS_DEV_IMPORT
        if ProcessInfo.processInfo.arguments.contains("--nw-lounge-touch") { return false }
#endif
        return input.controllerConnected
    }

    private func emptyState(_ m: ShellLoungeMetrics) -> some View {
        VStack(spacing: 16) {
            Image(uiImage: ShellTheme.compass).resizable().scaledToFit().frame(width: 84, height: 84)
                .shadow(color: ShellTheme.gold.opacity(0.4), radius: 20)
            Text("Porta i tuoi giochi.").font(ShellLoungeType.display(32)).tracking(ShellTracking.value(ShellLoungeType.displayTracking)).foregroundStyle(.white)
            Text("Fermati su una parola. Lascia che il giapponese ti sorprenda.").font(ShellLoungeType.text(15, .regular)).foregroundStyle(.white.opacity(0.75))
                .multilineTextAlignment(.center)
            HStack(spacing: 12) {
                ShellGoldButton(title: "Aggiungi il primo gioco", symbol: "plus") { actions.addGame() }
            }
            .frame(maxWidth: 520)
        }
        .padding(.horizontal, 32)
        .frame(width: m.size.width, height: m.size.height)
    }

    private func prepareCovers() {
        guard let m = metrics, !rows.isEmpty else { return }
        let size = m.tileSize, scale = max(1, displayScale) * m.focusScale
        var wanted: [ShellLoungeItem] = []
        var seen = Set<String>()
        for r in max(0, rowIndex - 1)...min(rows.count - 1, rowIndex + 3) {
            let row = rows[r], col = column(row)
            let reach = r == rowIndex ? 60 : m.tilesRight + 3
            let range = r == rowIndex ? max(0, col - reach)...max(0, min(row.items.count - 1, col + reach))
                                      : max(0, col - 3)...max(0, min(row.items.count - 1, col + reach))
            for c in range where !row.items.isEmpty {
                let item = row.items[c]
                if seen.insert(item.id).inserted, ShellLoungeArt.covers.object(forKey: ShellLoungeArt.coverKey(item, size)) == nil { wanted.append(item) }
            }
        }
        guard !wanted.isEmpty else { return }
        if rows.indices.contains(rowIndex) {
            let active = rows[rowIndex], col = column(active)
            let distance = Dictionary(active.items.enumerated().map { ($1.id, abs($0 - col)) }, uniquingKeysWith: { a, _ in a })
            wanted.sort { (distance[$0.id] ?? 1000) < (distance[$1.id] ?? 1000) }
        }
        coverTask?.cancel()
        coverTask = Task { @MainActor in
            var rendered = 0
            for item in wanted {
                if Task.isCancelled { break }
                var art: UIImage?, background: UIImage?
                if let url = item.art { art = await ShellLoungeArt.decodedArt(url) }
                if item.artIsIcon, let url = item.background { background = await ShellLoungeArt.decodedArt(url) }
                if Task.isCancelled { break }
                _ = ShellLoungeArt.renderCover(item, art: art, background: background, size: size, scale: scale)
                rendered += 1
                if rendered % 4 == 0 { coverGeneration += 1 }
                try? await Task.sleep(for: .milliseconds(12))
            }
            if rendered % 4 != 0, !Task.isCancelled { coverGeneration += 1 }
        }
    }

    private func startInput() {
        input.handler = { command in handle(command) }
        input.hold = { command, on in
            if command == .left || command == .right { shelf.roll(command == .right ? 1 : -1, on) }
        }
        shelf.controllerTick = { [input] feedback in input.play(feedback) }
        shelf.motionStarted = { coverTask?.cancel() }
        input.enabled = {
            let app = UIApplication.shared
            guard ShellState.shared.screen == .library, app.applicationState == .active,
                  UserDefaults.standard.string(forKey: ShellLibraryStyle.key) == ShellLibraryStyle.console.rawValue else { return false }
            return app.shellTopController?.presentingViewController == nil
        }
        input.dismissOverlay = {
            if consolesVisible { consolesVisible = false; return true }
            if sheet != nil { sheet = nil; return true }
            if librarySheet != nil { librarySheet = nil; return true }
            return actions.dismissSheets()
        }
        input.start()
    }

    private func handle(_ command: ShellLoungeCommand) -> ShellLoungeFeedback {
        guard let row = focusedRow, let item = focused else {
            if command == .confirm { actions.addGame(); return .confirm }
            if command == .menu { actions.openSettings(); return .tick }
            if command == .options { actions.standardStyle(); return .tick }
            return .none
        }
        switch command {
        case .left: return moveColumn(-1)
        case .right: return moveColumn(1)
        case .pageLeft: return moveColumn(-5)
        case .pageRight: return moveColumn(5)
        case .up: return moveRow(-1)
        case .down: return moveRow(1)
        case .confirm: launch(item); return .confirm
        case .back:
            if column(row) > 0 { shelf.glide(row: rowIndex, col: 0); return .none }
            if rowIndex > 0 { shelf.glide(row: 0, col: shelf.column(ofRow: 0)); return .none }
            return .bump
        case .favorite: toggleFavorite(item); return .confirm
        case .settings: openSettings(item); return .tick
        case .menu:
            actions.openSettings()
            return .tick
        case .options: actions.standardStyle(); return .tick
        }
    }

    private func moveColumn(_ delta: Int) -> ShellLoungeFeedback { coverTask?.cancel(); return shelf.step(delta) }
    private func moveRow(_ delta: Int) -> ShellLoungeFeedback { coverTask?.cancel(); return shelf.stepRow(delta) }

    private func launch(_ item: ShellLoungeItem) {
        switch item.source {
        case .disc(let game): actions.launchDisc(game)
        case .vita(let title): vita.launch(title)
#if NW_UNIFIED_COLLECTION
        case .other(let game): ShellOtherPlayers.shared.launch(game)
#endif
        }
    }

    private func toggleFavorite(_ item: ShellLoungeItem) {
        switch item.source {
        case .disc, .vita:
            ShellLibraryMemory.toggleFavorite(item.id)
            actions.favoritesChanged()
#if NW_UNIFIED_COLLECTION
        case .other(let game): unified.favorite(game.id)
#endif
        }
        revision += 1
    }

    private func openSettings(_ item: ShellLoungeItem) {
        switch item.source {
        case .disc(let game):
            switch game.system { case .ps2: actions.discSettings(game); case .psp: sheet = .psp; case .gc: sheet = .gc; case .wii: sheet = .wii; case .nx: sheet = .nx; case .x360: sheet = .x360; case .xbox: sheet = .xbox; case .wiiu: sheet = .wiiu; case .vn: break }
        case .vita(let title): sheet = .vita(title)
#if NW_UNIFIED_COLLECTION
        case .other(let game):
#if NW_EMUJI_RETRO
            if let retro = game.retro { sheet = .retro(retro); return }
#endif
            sheet = .n3ds(game.title)
#endif
        }
    }

    private func remove(_ item: ShellLoungeItem) {
        if case .disc(let game) = item.source { actions.deleteDisc(game) } else { _ = ShellGameRemoval.remove(item, data: false) }
        revision += 1
    }

    private func menuActions(_ item: ShellLoungeItem) -> [ShellLoungeMenuAction] {
        var list = [
            ShellLoungeMenuAction(title: L("Gioca"), symbol: "play") { launch(item) },
            ShellLoungeMenuAction(title: L(item.favorite ? "Togli dai preferiti" : "Aggiungi ai preferiti"), symbol: item.favorite ? "star.slash" : "star") { toggleFavorite(item) },
        ]
        if item.console.hasPad {
            list.append(ShellLoungeMenuAction(title: L("Impostazioni del gioco"), symbol: "slider.horizontal.3") { openSettings(item) })
        }
        if case .disc(let game) = item.source, game.system == .ps2 {
            list.append(ShellLoungeMenuAction(title: L("Trucchi e patch"), symbol: "wand.and.stars") { actions.cheats(game) })
        }
        if item.console.hasPad {
            list.append(ShellLoungeMenuAction(title: L("Configura i comandi"), symbol: "gamecontroller") { librarySheet = .controls(item.console) })
        }
        list.append(ShellLoungeMenuAction(title: L("Aggiungi a una raccolta"), symbol: "square.stack") { librarySheet = .collections(item) })
        list.append(ShellLoungeMenuAction(title: L("Modifica i dati"), symbol: "pencil") { librarySheet = .editNote(item) })
        if let target = item.compressTarget, ShellCompress.shared.running == nil {
            list.append(ShellLoungeMenuAction(title: L("Comprimi"), symbol: "archivebox") { ShellCompress.shared.request(target) })
        }
        if let target = item.expandTarget, ShellCompress.shared.running == nil {
            list.append(ShellLoungeMenuAction(title: L("Decomprimi"), symbol: "archivebox.circle") { ShellCompress.shared.request(target) })
        }
#if NW_EMUJI_RETRO
        if case .other(let game) = item.source, let cartridge = game.retro, let pack = ShellRetroPack.action(cartridge), !ShellRetroPack.busy {
            list.append(ShellLoungeMenuAction(title: pack.title, symbol: pack.symbol) { ShellRetroPack.run(cartridge, pack.direction) })
        }
        if case .other(let game) = item.source, let disc = game.retro, let discs = ShellRetroPack.joinable(disc), !ShellRetroPack.busy {
            list.append(ShellLoungeMenuAction(title: L("Unisci i %ld dischi", discs.count), symbol: "opticaldisc") { ShellRetroPack.join(discs) })
        }
#endif
        list.append(ShellLoungeMenuAction(title: L("Elimina"), symbol: "trash", destructive: true) {
            if case .disc(let game) = item.source { actions.deleteDisc(game) } else { toDelete = item }
        })
        return list
    }

    @ViewBuilder private func menu(_ item: ShellLoungeItem) -> some View {
        Button { launch(item) } label: { Label("Gioca", systemImage: "play") }
#if NW_EMUJI_RETRO
        if case .other(let game) = item.source, game.retro != nil {
            Button { ShellOtherPlayers.shared.launch(game, resume: false) } label: {
                Label("Avvia dall’inizio", systemImage: "arrow.counterclockwise")
            }
        }
#endif
        Button { toggleFavorite(item) } label: {
            Label(item.favorite ? "Togli dai preferiti" : "Aggiungi ai preferiti", systemImage: item.favorite ? "star.slash" : "star")
        }
        if item.console.hasPad {
            Button { openSettings(item) } label: { Label("Impostazioni del gioco", systemImage: "slider.horizontal.3") }
        }
        if case .disc(let game) = item.source, game.system == .ps2 {
            Button { actions.cheats(game) } label: { Label("Trucchi e patch", systemImage: "wand.and.stars") }
        }
        if item.console.hasPad {
            Button { librarySheet = .controls(item.console) } label: { Label("Configura i comandi", systemImage: "gamecontroller") }
        }
        Button { librarySheet = .collections(item) } label: { Label("Aggiungi a una raccolta", systemImage: "square.stack") }
        Button { librarySheet = .editNote(item) } label: { Label("Modifica i dati", systemImage: "pencil") }
        Button { librarySheet = .cover(item) } label: { Label("Cambia copertina", systemImage: "photo") }
        if item.artIsCover {
            Button { ShellCovers.shared.remove(item.id) } label: { Label("Ripristina copertina originale", systemImage: "arrow.uturn.backward") }
        }
        if let target = item.compressTarget {
            Button { ShellCompress.shared.request(target) } label: { Label("Comprimi", systemImage: "archivebox") }
                .disabled(ShellCompress.shared.running != nil)
        }
        if let target = item.expandTarget {
            Button { ShellCompress.shared.request(target) } label: { Label("Decomprimi", systemImage: "archivebox.circle") }
                .disabled(ShellCompress.shared.running != nil)
        }
#if NW_EMUJI_RETRO
        if case .other(let game) = item.source, let cartridge = game.retro, let pack = ShellRetroPack.action(cartridge) {
            Button { ShellRetroPack.run(cartridge, pack.direction) } label: { Label(pack.title, systemImage: pack.symbol) }
                .disabled(ShellRetroPack.busy)
        }
        if case .other(let game) = item.source, let disc = game.retro, let discs = ShellRetroPack.joinable(disc) {
            Button { ShellRetroPack.join(discs) } label: { Label(L("Unisci i %ld dischi", discs.count), systemImage: "opticaldisc") }
                .disabled(ShellRetroPack.busy)
        }
#endif
        Button(role: .destructive) {
            if case .disc(let game) = item.source { actions.deleteDisc(game) } else { toDelete = item }
        } label: { Label("Elimina", systemImage: "trash") }
    }

    private func rebuild() {
        rows = ShellLoungeCatalog.rows(discs: discs, favorites: ShellLibraryMemory.favorites)
        renderHeadings()
    }

    private func renderHeadings() {
        guard let m = metrics else { return }
        var images: [String: UIImage] = [:]
        for row in rows {
            let renderer = ImageRenderer(content: ShellLoungeRowHeading(row: row).frame(height: m.headingH))
            renderer.scale = max(1, displayScale)
            if let image = renderer.uiImage { images[row.id] = image }
        }
        headings = images
    }

#if NW_TOOLS_DEV_IMPORT
    private func devScript() {
        let arguments = ProcessInfo.processInfo.arguments
        guard let index = arguments.firstIndex(of: "--nw-lounge-script"), index + 1 < arguments.count else { return }
        let steps = arguments[index + 1].split(separator: " ").map(String.init)
        let interval = arguments.firstIndex(of: "--nw-lounge-interval").flatMap { $0 + 1 < arguments.count ? Double(arguments[$0 + 1]) : nil } ?? 1.5
        let map: [String: ShellLoungeCommand] = ["r": .right, "l": .left, "u": .up, "d": .down, "a": .confirm, "b": .back, "y": .favorite, "x": .settings,
                                                 "R": .pageRight, "L": .pageLeft, "m": .menu, "o": .options]
        let probe = ShellLoungeFrameProbe()
        Task { @MainActor in
            try? await Task.sleep(for: .seconds(3))
            probe.start()
            var totals = ShellLoungeFrameProbe.Summary()
            for step in steps {
                _ = probe.summary()
                if let command = map[step] { _ = handle(command) }
                switch step {
                case "fr": shelf.fling(40)
                case "fl": shelf.fling(-40)
                case "hr", "hl":
                    let direction = step == "hr" ? 1 : -1
                    _ = moveColumn(direction)
                    try? await Task.sleep(for: .milliseconds(320))
                    shelf.roll(direction, true)
                    try? await Task.sleep(for: .milliseconds(1600))
                    shelf.roll(direction, false)
                default: break
                }
                try? await Task.sleep(for: .seconds(interval))
                let summary = probe.summary()
                totals.add(summary)
                NSLog("NWLoungeProbe step=%@ %@", step, summary.text)
            }
            probe.stop()
            NSLog("NWLoungeProbe TOTAL %@", totals.text)
        }
    }

    private func devRequests() {
        let map: [String: ShellLoungeCommand] = ["r": .right, "l": .left, "u": .up, "d": .down, "a": .confirm, "b": .back]
        ShellLoungeDevRequests.run = { step in
            let parts = step.split(separator: ":").map(String.init)
            if let command = map[step] { _ = handle(command); return 0 }
            switch parts.first {
            case "t" where parts.count == 3:
                shelf.devTap(CGPoint(x: Double(parts[1]) ?? 0, y: Double(parts[2]) ?? 0))
            case "g":
                if rows.indices.contains(shelf.row), rows[shelf.row].items.indices.contains(shelf.col) { launch(rows[shelf.row].items[shelf.col]) }
            case "f" where parts.count == 2:
                if let index = Int(parts[1]), rows.indices.contains(shelf.row), rows[shelf.row].items.indices.contains(index) {
                    toggleFavorite(rows[shelf.row].items[index])
                }
            case "w" where parts.count == 2:
                return Double(parts[1]) ?? 0
            default: break
            }
            return 0
        }
        ShellLoungeDevRequests.start()
    }
#endif
}

#if NW_TOOLS_DEV_IMPORT
@MainActor
enum ShellLoungeDevRequests {
    static var run: (String) -> Double = { _ in 0 }
    private static var timer: Timer?
    private static var queue: [String] = []
    private static var resume: CFTimeInterval = 0

    static func start() {
        guard timer == nil else { return }
        timer = Timer.scheduledTimer(withTimeInterval: 0.02, repeats: true) { _ in MainActor.assumeIsolated { poll() } }
    }
    private static func poll() {
        let request = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0].appendingPathComponent("lounge.request")
        if let text = try? String(contentsOf: request, encoding: .utf8) {
            try? FileManager.default.removeItem(at: request)
            queue += text.split(whereSeparator: \.isWhitespace).map(String.init)
        }
        while !queue.isEmpty, CACurrentMediaTime() >= resume {
            let step = queue.removeFirst()
            NSLog("NWLoungeRequest %@", step)
            resume = CACurrentMediaTime() + run(step)
        }
    }
}
#endif

#if NW_TOOLS_DEV_IMPORT
@MainActor
final class ShellLoungeFrameProbe: NSObject {
    struct Summary {
        var frames = 0, hitches = 0
        var worst: Double = 0, lost: Double = 0, seconds: Double = 0
        var cpu: Double = 0, cpuWorst: Double = 0, over4ms = 0
        mutating func add(_ other: Summary) {
            frames += other.frames; hitches += other.hitches; worst = max(worst, other.worst); lost += other.lost; seconds += other.seconds
            cpu += other.cpu; cpuWorst = max(cpuWorst, other.cpuWorst); over4ms += other.over4ms
        }
        var text: String {
            String(format: "frames=%d hitches=%d worst=%.1fms hitchRatio=%.1fms/s mainCPU avg=%.2fms max=%.2fms over4ms=%d", frames, hitches, worst * 1000,
                   seconds > 0 ? lost * 1000 / seconds : 0, frames > 0 ? cpu * 1000 / Double(frames) : 0, cpuWorst * 1000, over4ms)
        }
    }
    private var link: CADisplayLink?
    private var last: CFTimeInterval = 0
    private var lastCPU: Double = 0
    private var current = Summary()
    private static func threadCPU() -> Double {
        var t = timespec(); clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return Double(t.tv_sec) + Double(t.tv_nsec) / 1e9
    }

    func start() {
        let link = CADisplayLink(target: self, selector: #selector(tick(_:)))
        link.preferredFrameRateRange = CAFrameRateRange(minimum: 60, maximum: 120, preferred: 120)
        link.add(to: .main, forMode: .common)
        self.link = link
    }
    func stop() { link?.invalidate(); link = nil }
    func summary() -> Summary { defer { current = Summary() }; return current }

    @objc private func tick(_ link: CADisplayLink) {
        let cpuNow = Self.threadCPU()
        defer { last = link.timestamp; lastCPU = cpuNow }
        guard last > 0 else { return }
        let spent = cpuNow - lastCPU
        current.cpu += spent
        current.cpuWorst = max(current.cpuWorst, spent)
        if spent > 0.004 { current.over4ms += 1 }
        let delta = link.timestamp - last, period = max(link.duration, 1.0 / 120)
        current.frames += 1
        current.seconds += delta
        current.worst = max(current.worst, delta)
        if delta > period * 1.5 { current.hitches += 1; current.lost += delta - period }
    }
}
#endif


private struct ShellLoungeRowHeading: View {
    let row: ShellLoungeRow
    var body: some View {
        HStack(alignment: .center, spacing: 10) {
            ShellLoungeSeal(kanji: row.tone.kanji, size: 22)
            HStack(alignment: .firstTextBaseline, spacing: 10) {
                Text(verbatim: row.title).font(ShellLoungeType.display(19)).tracking(ShellTracking.value(-0.2, row.title)).foregroundStyle(.white)
                Text(verbatim: row.tone.kana).font(ShellLoungeType.mincho(11)).tracking(ShellLoungeType.kanaTracking).foregroundStyle(.white.opacity(0.6))
            }
            Text(verbatim: "\(row.items.count)").font(ShellLoungeType.text(11, .semibold).monospacedDigit())
                .foregroundStyle(.white.opacity(0.72))
                .padding(.horizontal, 7).frame(minWidth: 20, minHeight: 18)
                .background(Capsule().fill(.white.opacity(0.08)))
                .overlay(Capsule().strokeBorder(.white.opacity(0.12), lineWidth: 0.5))
        }
        .fixedSize()
    }
}

private struct ShellLoungeBadge: View {
    let console: ShellConsole
    let tone: ShellLoungeTone
    var body: some View {
        HStack(spacing: 6) {
            Circle().fill(tone.glowColor).frame(width: 5, height: 5)
            Text(verbatim: console.loungeBadge).font(ShellLoungeType.caps(9.5, .heavy)).tracking(1.4).lineLimit(1)
        }
        .fixedSize()
        .foregroundStyle(.white)
        .padding(.horizontal, 9).frame(height: 20)
        .background(Capsule().fill(tone.lightColor.opacity(0.5)))
        .overlay(Capsule().strokeBorder(LinearGradient(colors: [.white.opacity(0.4), .white.opacity(0.08)], startPoint: .top, endPoint: .bottom), lineWidth: 0.75))
    }
}

private struct ShellLoungeInk: View, @MainActor Equatable {
    let landscape: Bool
    var body: some View {
        ZStack {
            LinearGradient(stops: [.init(color: .black.opacity(0.55), location: 0), .init(color: .clear, location: 0.28)], startPoint: .top, endPoint: .bottom)
            LinearGradient(stops: [.init(color: .clear, location: 0.35), .init(color: Color(hex: 0x05050A, opacity: 0.88), location: 1)], startPoint: .top, endPoint: .bottom)
            if landscape {
                LinearGradient(stops: [.init(color: .black.opacity(0.45), location: 0), .init(color: .clear, location: 0.65)], startPoint: .leading, endPoint: .trailing)
            }
            Image(uiImage: ShellLoungeArt.grain).resizable(resizingMode: .tile).opacity(0.06)
        }
    }
}

private struct ShellLoungeTopBar: View, @MainActor Equatable {
    let metrics: ShellLoungeMetrics
    let controllerMode: Bool
    let consoles: () -> Void
    let standard: () -> Void
    let settings: () -> Void

    static func == (a: Self, b: Self) -> Bool { a.metrics == b.metrics && a.controllerMode == b.controllerMode }

    var body: some View {
        let m = metrics
        HStack(spacing: 8) {
            HStack(spacing: 10) {
                Color.clear.frame(width: 30, height: 30)
                VStack(alignment: .leading, spacing: 1) {
                    Text(verbatim: ShellAppName.family.uppercased()).font(ShellLoungeType.caps(8.5, .semibold)).tracking(m.landscape ? 2 : 1.2)
                        .foregroundStyle(.white.opacity(0.62)).lineLimit(1).minimumScaleFactor(0.8)
                    Text(verbatim: ShellAppName.product).font(ShellLoungeType.display(19)).tracking(-0.2).foregroundStyle(.white)
                }
            }
            .accessibilityElement(children: .combine)
            Spacer(minLength: 8)
            if controllerMode {
                Image(systemName: "gamecontroller.fill").font(.system(size: 14)).foregroundStyle(ShellTheme.gold)
                    .frame(width: 40, height: 40).accessibilityLabel(Text("Comandi"))
            }
            button("square.grid.2x2", label: "Console e strumenti", id: "nw.lounge.consoles", action: consoles)
            button("rectangle.grid.1x2", label: "Passa allo stile standard", id: "nw.lounge.standard", action: standard)
            button("slider.horizontal.3", label: "Impostazioni", id: "nw.lounge.settings", action: settings)
        }
        .padding(.leading, m.leading)
        .padding(.trailing, m.trailing)
        .frame(width: m.size.width, height: m.topBarH)
        .offset(y: m.topBarY)
    }

    private func button(_ symbol: String, label: String, id: String, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: symbol).font(.system(size: 15, weight: .medium)).foregroundStyle(.white)
                .frame(width: 40, height: 40)
                .loungeGlassButton()
        }
        .buttonStyle(.plain)
        .accessibilityLabel(Text(LocalizedStringKey(label)))
        .accessibilityIdentifier(id)
    }
}

private struct ShellLoungeBackdropView: UIViewRepresentable {
    let image: UIImage?
    let fade: Double
    let compassAngle: Double
    let animated: Bool
    let compassCenter: CGPoint
    let compassSide: CGFloat

    func makeUIView(context: Context) -> ShellLoungeBackdropUIView { ShellLoungeBackdropUIView() }
    func updateUIView(_ view: ShellLoungeBackdropUIView, context: Context) {
        view.show(image, fade: fade)
        view.placeCompass(center: compassCenter, side: compassSide)
        view.turnCompass(to: compassAngle, animated: animated)
    }
}

private final class ShellLoungeBackdropUIView: UIView {
    private let first = UIImageView(), second = UIImageView()
    private let compass = UIImageView(image: ShellLoungeArt.inkCompass)
    private var firstInFront = false
    private var shown: ObjectIdentifier?
    private var angle: Double?

    init() {
        super.init(frame: .zero)
        backgroundColor = UIColor(red: 7 / 255, green: 7 / 255, blue: 12 / 255, alpha: 1)
        isUserInteractionEnabled = false
        clipsToBounds = true
        for view in [first, second] {
            view.contentMode = .scaleAspectFill
            view.clipsToBounds = true
            view.alpha = 0
            view.autoresizingMask = [.flexibleWidth, .flexibleHeight]
            addSubview(view)
        }
        compass.alpha = 0.08
        addSubview(compass)
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError() }

    override func layoutSubviews() {
        super.layoutSubviews()
        first.frame = bounds
        second.frame = bounds
    }

    func show(_ image: UIImage?, fade: Double) {
        guard let image, ObjectIdentifier(image) != shown else { return }
        let firstShow = shown == nil
        shown = ObjectIdentifier(image)
        let incoming = firstInFront ? second : first, outgoing = firstInFront ? first : second
        firstInFront.toggle()
        let visible = CGFloat(outgoing.layer.presentation()?.opacity ?? Float(outgoing.alpha))
        outgoing.layer.removeAllAnimations()
        outgoing.alpha = visible > 0.5 ? 1 : visible
        incoming.layer.removeAllAnimations()
        incoming.image = image
        incoming.alpha = 0
        insertSubview(incoming, aboveSubview: outgoing)
        bringSubviewToFront(compass)
        UIView.animate(withDuration: firstShow ? 0 : fade, delay: 0, options: [.curveEaseInOut, .allowUserInteraction]) {
            incoming.alpha = 1
        } completion: { finished in
            if finished { outgoing.alpha = 0 }
        }
    }

    func placeCompass(center: CGPoint, side: CGFloat) {
        guard compass.bounds.size.width != side || compass.center != center else { return }
        compass.bounds = CGRect(x: 0, y: 0, width: side, height: side)
        compass.center = center
    }

    func turnCompass(to degrees: Double, animated: Bool) {
        guard degrees != angle else { return }
        let from = (compass.layer.presentation()?.value(forKeyPath: "transform.rotation.z") as? Double) ?? (angle ?? degrees) * .pi / 180
        let to = degrees * .pi / 180
        let first = angle == nil
        angle = degrees
        compass.layer.setValue(to, forKeyPath: "transform.rotation.z")
        guard animated, !first else { return }
        let spring = CASpringAnimation(keyPath: "transform.rotation.z")
        spring.fromValue = from
        spring.toValue = to
        spring.mass = 1
        spring.stiffness = 60
        spring.damping = 13
        spring.duration = spring.settlingDuration
        compass.layer.add(spring, forKey: "turn")
    }
}


private struct ShellLoungeDetails: View {
    let shelf: ShellLoungeShelf
    let rows: [ShellLoungeRow]
    let metrics: ShellLoungeMetrics
    let controllerMode: Bool
    let input: ShellLoungeInput
    let launch: (ShellLoungeItem) -> Void
    let menu: (ShellLoungeItem) -> AnyView
    @State private var sizes: [String: Int64] = [:]
    @State private var gameSizes = ShellGameSizes.shared
    @State private var measuredRevision = 0

    private var item: ShellLoungeItem? {
        guard rows.indices.contains(shelf.row) else { return nil }
        let row = rows[shelf.row]
        return row.items.indices.contains(shelf.col) ? row.items[shelf.col] : nil
    }

    var body: some View {
        let m = metrics
        if let item {
            let tone = ShellLoungeTone.console(item.console)
            let quiet = shelf.spinning
            let layout = m.landscape ? AnyLayout(HStackLayout(alignment: .center, spacing: 20)) : AnyLayout(VStackLayout(alignment: .leading, spacing: 14))
            layout {
                VStack(alignment: .leading, spacing: 8) {
                    Text(verbatim: item.title).font(ShellLoungeType.gameTitle(m.titleSize)).tracking(ShellTracking.value(ShellLoungeType.gameTitleTracking, item.title))
                        .foregroundStyle(.white)
                        .lineLimit(1).minimumScaleFactor(0.6)
                    HStack(spacing: 10) {
                        ShellLoungeBadge(console: item.console, tone: tone)
                        meta(playedText(item))
                        if let bytes = sizes[item.id], bytes > 0 { separator; meta(ByteCountFormatter.string(fromByteCount: bytes, countStyle: .file)) }
                        if item.favorite {
                            separator
                            Image(systemName: "star.fill").font(.system(size: 10, weight: .semibold)).foregroundStyle(ShellTheme.gold)
                                .accessibilityLabel(Text("Preferiti"))
                        }
                    }
                    .opacity(quiet ? 0 : 1)
                }
                .frame(maxWidth: m.landscape ? .infinity : nil, alignment: .leading)
                Group {
                    if controllerMode {
                        hintGrid(item)
                    } else {
                        HStack(spacing: 10) {
                            Button { launch(item) } label: {
                                HStack(spacing: 8) {
                                    Image(systemName: "play.fill").font(.system(size: 12, weight: .bold))
                                    Text("Gioca").font(ShellLoungeType.text(14, .semibold))
                                }
                                .foregroundStyle(ShellTheme.onGold)
                                .padding(.horizontal, 22).frame(height: 44)
                                .background(Capsule().fill(LinearGradient(colors: [Color(hex: 0xF3DDB0), ShellTheme.gold, Color(hex: 0xD9B97E)],
                                                                          startPoint: .top, endPoint: .bottom)))
                                .overlay(Capsule().strokeBorder(LinearGradient(colors: [.white.opacity(0.55), .clear], startPoint: .top, endPoint: .center), lineWidth: 1))
                            }
                            .buttonStyle(.plain)
                            .accessibilityIdentifier("nw.lounge.play")
                            Menu { menu(item) } label: {
                                Image(systemName: "ellipsis").font(.system(size: 15, weight: .semibold)).foregroundStyle(.white)
                                    .frame(width: 44, height: 44)
                                    .loungeGlassButton()
                            }
                            .accessibilityLabel(Text("Altre azioni"))
                            .accessibilityIdentifier("nw.lounge.more")
                        }
                    }
                }
                .opacity(quiet ? 0 : 1)
            }
            .padding(.leading, m.leading)
            .padding(.trailing, m.trailing)
            .frame(width: m.size.width, height: m.infoH, alignment: m.landscape ? .leading : .topLeading)
            .transaction { $0.animation = nil }
            .opacity(shelf.changingRow ? 0 : 1)
            .animation(.easeOut(duration: 0.18), value: shelf.changingRow)
            .animation(.easeOut(duration: 0.18), value: quiet)
            .offset(y: m.infoY)
            .task(id: "\(item.id)|\(gameSizes.revision)") {
                if measuredRevision != gameSizes.revision { sizes = [:]; measuredRevision = gameSizes.revision }
                guard sizes[item.id] == nil, let url = item.file else { return }
                try? await Task.sleep(for: .milliseconds(250))
                guard !Task.isCancelled else { return }
                let bytes = await Task.detached(priority: .utility) { ShellLoungeCatalog.size(of: url) }.value
                sizes[item.id] = bytes
            }
        }
    }

    private var separator: some View { Circle().fill(.white.opacity(0.38)).frame(width: 3, height: 3) }
    private func meta(_ text: String) -> some View {
        Text(verbatim: text).font(ShellLoungeType.text(12, .medium)).tracking(ShellTracking.value(0.1, text)).foregroundStyle(.white.opacity(0.76)).lineLimit(1)
    }

    private static let relative: RelativeDateTimeFormatter = { let f = RelativeDateTimeFormatter(); f.unitsStyle = .full; return f }()
    private func playedText(_ item: ShellLoungeItem) -> String {
        if let date = item.played { return L("Giocato %@", Self.relative.localizedString(for: date, relativeTo: Date())) }
        return item.recentRank != nil ? L("Giocato di recente") : L("Mai giocato")
    }

    private func hintGrid(_ item: ShellLoungeItem) -> some View {
        Grid(alignment: .leading, horizontalSpacing: 20, verticalSpacing: 8) {
            GridRow { hint(.confirm, "Gioca"); hint(.settings, "Impostazioni del gioco") }
            GridRow { hint(.favorite, item.favorite ? "Togli dai preferiti" : "Aggiungi ai preferiti"); hint(.back, "Indietro") }
        }
        .padding(.horizontal, 16).padding(.vertical, 10)
        .loungeGlassPanel()
        .overlay(RoundedRectangle(cornerRadius: 14, style: .continuous).strokeBorder(.white.opacity(0.08), lineWidth: 1))
        .fixedSize()
        .allowsHitTesting(false)
    }

    private func hint(_ command: ShellLoungeCommand, _ label: String) -> some View {
        HStack(spacing: 7) {
            Image(systemName: input.glyphs[command] ?? "circle").font(.system(size: 15, weight: .regular))
            Text(LocalizedStringKey(label)).font(ShellLoungeType.text(12, .medium)).lineLimit(1).fixedSize()
        }
        .foregroundStyle(.white.opacity(0.86))
    }
}

extension View {
    @ViewBuilder
    func loungeGlassButton() -> some View {
        if #available(iOS 26.0, *) {
            glassEffect(.regular.tint(Color(hex: 0x0B0B14, opacity: 0.45)).interactive(), in: .circle)
        } else {
            background {
                ZStack {
                    Circle().fill(.ultraThinMaterial).environment(\.colorScheme, .dark)
                    Circle().fill(Color(hex: 0x0B0B14, opacity: 0.45))
                    Circle().strokeBorder(LinearGradient(colors: [.white.opacity(0.34), .white.opacity(0.06)], startPoint: .top, endPoint: .bottom), lineWidth: 0.75)
                }
            }
        }
    }

    @ViewBuilder
    func loungeGlassPanel() -> some View {
        if #available(iOS 26.0, *) {
            glassEffect(.regular.tint(Color(hex: 0x0B0B14, opacity: 0.5)), in: .rect(cornerRadius: 14))
        } else {
            background {
                ZStack {
                    RoundedRectangle(cornerRadius: 14, style: .continuous).fill(.ultraThinMaterial).environment(\.colorScheme, .dark)
                    RoundedRectangle(cornerRadius: 14, style: .continuous).fill(Color(hex: 0x0B0B14, opacity: 0.5))
                }
            }
        }
    }
}
