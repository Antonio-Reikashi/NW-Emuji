// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UniformTypeIdentifiers

@MainActor
enum ShellLibraryMemory {
    private static let favoritesKey = "nw.shell.favorites", recentKey = "nw.shell.recent", playedAtKey = "nw.shell.played-at"
    static var favorites: Set<String> {
        get { Set(UserDefaults.standard.stringArray(forKey: favoritesKey) ?? []) }
        set { UserDefaults.standard.set(Array(newValue), forKey: favoritesKey) }
    }
    static func toggleFavorite(_ id: String) { var f = favorites; if f.contains(id) { f.remove(id) } else { f.insert(id) }; favorites = f }
    static var recent: [String] { UserDefaults.standard.stringArray(forKey: recentKey) ?? [] }
    static func played(_ id: String) {
        var list = recent.filter { $0 != id }; list.insert(id, at: 0)
        UserDefaults.standard.set(Array(list.prefix(20)), forKey: recentKey)
        var dates = playedAt.filter { list.prefix(20).contains($0.key) }
        dates[id] = Date()
        UserDefaults.standard.set(dates.mapValues(\.timeIntervalSince1970), forKey: playedAtKey)
    }
    static func rename(_ old: String, to new: String) {
        let list = recent.map { $0 == old ? new : $0 }
        UserDefaults.standard.set(list, forKey: recentKey)
        var dates = playedAt
        if let date = dates.removeValue(forKey: old) { dates[new] = date }
        UserDefaults.standard.set(dates.mapValues(\.timeIntervalSince1970), forKey: playedAtKey)
        ShellArchive.shared.moveGame(old, to: new)
        ShellCovers.shared.rename(old, to: new)
    }
    static var playedAt: [String: Date] {
        ((UserDefaults.standard.dictionary(forKey: playedAtKey) as? [String: Double]) ?? [:]).mapValues { Date(timeIntervalSince1970: $0) }
    }
}

enum ShellLastGame {
    case disc(NWPlayerGame)
    case vita(ShellVitaTitle)
#if NW_UNIFIED_COLLECTION
    case other(NWUnifiedGame)
#endif

    var id: String {
        switch self {
        case .disc(let game): return game.id
        case .vita(let title): return "vita:" + title.id
#if NW_UNIFIED_COLLECTION
        case .other(let game): return game.id
#endif
        }
    }

    var title: String {
        switch self {
        case .disc(let game):
            return game.url.lastPathComponent.uppercased() == "EBOOT.PBP" ? game.url.deletingLastPathComponent().lastPathComponent : game.title
        case .vita(let title): return title.title
#if NW_UNIFIED_COLLECTION
        case .other(let game): return game.title
#endif
        }
    }

    @MainActor
    static func latest(discs: [NWPlayerGame]) -> ShellLastGame? {
        let playedAt = ShellLibraryMemory.playedAt, recent = ShellLibraryMemory.recent
        var candidates: [(game: ShellLastGame, date: Date?, rank: Int?)] = []
        func add(_ game: ShellLastGame, key: String, extra: Date? = nil) {
            let dates = [playedAt[key], extra].compactMap { $0 }
            let rank = recent.firstIndex(of: key)
            if !dates.isEmpty || rank != nil { candidates.append((game, dates.max(), rank)) }
        }
        for game in discs { add(.disc(game), key: game.id) }
        for title in ShellVitaLibrary.shared.titles { add(.vita(title), key: "vita:" + title.id) }
#if NW_UNIFIED_COLLECTION
        for game in NWUnifiedLibrary.shell.games where game.disc == nil && !game.isDemo && game.system.shellListed {
            add(.other(game), key: game.id, extra: game.lastPlayed)
        }
#endif
        return candidates.min { a, b in
            switch (a.date, b.date) {
            case let (x?, y?): return x > y
            case (.some, nil): return true
            case (nil, .some): return false
            case (nil, nil): return (a.rank ?? .max) < (b.rank ?? .max)
            }
        }?.game
    }
}

enum ShellLibraryStyle: String, CaseIterable, Identifiable {
    case standard, console
    static let key = "nw.shell.library-style"
    var id: String { rawValue }
    var title: String {
        switch self { case .standard: "Standard"; case .console: "Console" }
    }
    var label: Text { Text(LocalizedStringKey(title)) }
    var symbol: String {
        switch self { case .standard: "list.bullet.rectangle"; case .console: "tv" }
    }
}

struct ShellConsoleSection<Actions: View, Lead: View, Row: View>: View {
    private let title: LocalizedStringKey
    private let key: String
    private let rows: Int
    @AppStorage private var collapsed: Bool
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    let actions: Actions
    let lead: () -> Lead
    let row: (Int) -> Row

    init(_ key: String, title: LocalizedStringKey, rows: Int, collapsedByDefault: Bool = false, @ViewBuilder actions: () -> Actions,
         @ViewBuilder lead: @escaping () -> Lead, @ViewBuilder row: @escaping (Int) -> Row) {
        self.title = title
        self.key = key
        self.rows = rows
        _collapsed = AppStorage(wrappedValue: collapsedByDefault, "nw.library.collapsed." + key)
        self.actions = actions()
        self.lead = lead
        self.row = row
    }

    var body: some View {
        header
            .padding([.horizontal, .top], 14).padding(.bottom, collapsed ? 14 : 12)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(ShellPanelSlice(top: true, bottom: collapsed))
            .padding(.top, 16)
        if !collapsed {
            VStack(alignment: .leading, spacing: 12) {
                Rectangle().fill(ShellTheme.gold.opacity(0.22)).frame(height: 1).accessibilityHidden(true)
                lead()
            }
            .padding(.horizontal, 14).padding(.bottom, rows == 0 ? 14 : 12)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(ShellPanelSlice(top: false, bottom: rows == 0))
            ForEach((0..<rows).map { (key + "/" + String($0), $0) }, id: \.0) { _, index in
                row(index)
                    .padding(.horizontal, 14).padding(.bottom, index == rows - 1 ? 14 : 12)
                    .frame(maxWidth: .infinity, alignment: .leading)
                    .background(ShellPanelSlice(top: false, bottom: index == rows - 1))
            }
        }
    }

    private var header: some View {
        HStack(alignment: .center, spacing: 8) {
            Button {
                withAnimation(reduceMotion ? nil : .easeInOut(duration: 0.16)) { collapsed.toggle() }
            } label: {
                HStack(spacing: 10) {
                    Image(systemName: "chevron.forward")
                        .font(.caption.weight(.semibold)).foregroundStyle(ShellTheme.gold)
                        .rotationEffect(.degrees(collapsed ? 0 : 90))
                    Text(title).font(ShellTheme.display(19)).foregroundStyle(ShellTheme.ink)
                        .lineLimit(2).minimumScaleFactor(0.85).multilineTextAlignment(.leading)
                    Spacer(minLength: 4)
                }.frame(minHeight: 44).contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .accessibilityIdentifier("nw.library.section." + key)
            .accessibilityValue(collapsed ? Text("Sezione chiusa") : Text("Sezione aperta"))
            actions
        }
    }
}

struct ShellPanelSlice: View {
    let top: Bool
    let bottom: Bool

    var body: some View {
        let shape = UnevenRoundedRectangle(topLeadingRadius: top ? 18 : 0, bottomLeadingRadius: bottom ? 18 : 0,
                                           bottomTrailingRadius: bottom ? 18 : 0, topTrailingRadius: top ? 18 : 0, style: .continuous)
        shape.fill(ShellTheme.panel)
            .overlay {
                shape.strokeBorder(ShellTheme.gold.opacity(0.28), lineWidth: 1)
                    .padding(.top, top ? 0 : -2).padding(.bottom, bottom ? 0 : -2)
            }
            .clipped()
    }
}

struct ShellLibraryView: View {
    enum Tab: Hashable { case library, consoles, study }
    enum Filter: Hashable { case all, favorites, console(ShellConsole) }

    @State private var state = ShellState.shared
    @State private var vita = ShellVitaLibrary.shared
    @State private var importer = ShellImportCenter.shared
    @State private var archive = ShellArchive.shared
#if NW_UNIFIED_COLLECTION
    @State private var unified = NWUnifiedLibrary.shell
#endif
    @Environment(\.verticalSizeClass) private var verticalSize
    @State private var tab: Tab = {
#if NW_TOOLS_DEV_IMPORT
        if ProcessInfo.processInfo.arguments.contains("--nw-tab-study") { return .study }
        if ProcessInfo.processInfo.arguments.contains("--nw-tab-consoles") { return .consoles }
#endif
        return .library
    }()
    @State private var games: [NWPlayerGame] = []
    @State private var items: [ShellLoungeItem] = []
    @State private var revision = 0
    @State private var gridWidth: CGFloat = 0
    @State private var filter: Filter = {
#if NW_TOOLS_DEV_IMPORT
        let arguments = ProcessInfo.processInfo.arguments
        if let index = arguments.firstIndex(of: "--nw-library-filter"), index + 1 < arguments.count {
            let value = arguments[index + 1]
            if let system = NWPlayerSystem(rawValue: value) { return .console(system.console) }
            if let console = ShellConsole.parse(value) { return .console(console) }
        }
#endif
        return .all
    }()
    @State private var query = ""
    @State private var showSettings = false
    @State private var showControls = false
    @State private var gameToDelete: NWPlayerGame?
    @State private var installedToDelete: ShellLoungeItem?
    @State private var perGame: NWPlayerGame?
    @State private var cheatsGame: NWPlayerGame?
    @State private var librarySheet: ShellLibrarySheet?
    @State private var emujiBIOS = false
    @State private var favorites = ShellLibraryMemory.favorites
    @StateObject private var incoming = NWPlayerIncoming.shared
    @AppStorage(ShellLibraryStyle.key) private var style = ShellLibraryStyle.standard

    private var lastPlayed: ShellLastGame? { ShellLastGame.latest(discs: games) }

    private func resume(_ last: ShellLastGame) {
        switch last {
        case .disc(let game): launch(game)
        case .vita(let title): ShellVitaLibrary.shared.launch(title)
#if NW_UNIFIED_COLLECTION
        case .other(let game): ShellOtherPlayers.shared.launch(game)
#endif
        }
    }

    private var sourceSignature: [Int] {
        var parts = [games.count, favorites.count, vita.titles.count, revision, ShellGameArt.shared.revision, archive.revision, ShellGameSizes.shared.revision, ShellCovers.shared.revision]
#if NW_UNIFIED_COLLECTION
        var hasher = Hasher()
        for game in unified.additional { hasher.combine(game.id) }
#if NW_EMUJI_RETRO
        for game in unified.retro.games {
            hasher.combine(game.id); hasher.combine(game.title); hasher.combine(game.system); hasher.combine(game.favorite); hasher.combine(game.lastPlayed)
        }
#endif
        parts.append(hasher.finalize())
#endif
        return parts
    }

    private var actions: ShellLoungeActions {
        ShellLoungeActions(
            launchDisc: launch,
            discSettings: { perGame = $0 },
            cheats: { cheatsGame = $0 },
            deleteDisc: { gameToDelete = $0 },
            favoritesChanged: { favorites = ShellLibraryMemory.favorites; revision += 1 },
            addGame: { importer.add(nil) },
            openSettings: { showSettings = true },
            openControls: { showControls = true },
            standardStyle: { style = .standard },
            dismissSheets: {
                guard showSettings || showControls || perGame != nil || cheatsGame != nil || librarySheet != nil else { return false }
                showSettings = false; showControls = false; perGame = nil; cheatsGame = nil; librarySheet = nil
                return true
            })
    }

    var body: some View {
        Group {
            switch style {
            case .console: lounge
            case .standard: standardLayout
            }
        }
        .preferredColorScheme(ShellTheme.isLight ? .light : .dark)
        .tint(ShellTheme.gold)
        .shellImportCenter()
        .sheet(isPresented: $showSettings) { ShellSettingsView().preferredColorScheme(.dark) }
        .sheet(isPresented: $showControls) { NavigationStack { ShellControlsSettings().shellCloseButton() }.preferredColorScheme(.dark) }
        .sheet(item: $perGame) { game in ShellGameSettingsView(game: game).preferredColorScheme(.dark) }
        .sheet(item: $cheatsGame) { game in NavigationStack { ShellCheatsView(iso: game.relativePath, title: game.title) }.preferredColorScheme(.dark) }
        .shellLibrarySheets($librarySheet, emujiBIOS: $emujiBIOS)
        .onReceive(NotificationCenter.default.publisher(for: ShellCompress.finished)) { _ in refresh() }
        .onReceive(NotificationCenter.default.publisher(for: ShellTransfer.moved)) { _ in
            refresh()
#if NW_UNIFIED_COLLECTION
            unified.refresh()
#endif
        }
        .confirmationDialog("Eliminare il gioco?", isPresented: Binding(get: { gameToDelete != nil }, set: { if !$0 { gameToDelete = nil } }), titleVisibility: .visible) {
            Button("Elimina il file del gioco", role: .destructive) { delete(gameToDelete) }
            Button("Annulla", role: .cancel) {}
        } message: { Text("Salvataggi e memory card restano.") }
        .confirmationDialog("Eliminare il gioco?", isPresented: Binding(get: { installedToDelete != nil }, set: { if !$0 { installedToDelete = nil } }),
                            titleVisibility: .visible) {
            Button("Elimina il gioco", role: .destructive) {
                if let item = installedToDelete { actions.removeConfirmed(item) }
                installedToDelete = nil
            }
            Button("Annulla", role: .cancel) {}
        } message: { Text("I salvataggi restano.") }
        .onAppear {
            refresh()
            ShellTransfer.announceArrival()
            vita.refresh()
#if NW_UNIFIED_COLLECTION
            unified.refresh()
#endif
            Task { await incoming.process(); refresh() }
#if NW_TOOLS_DEV_IMPORT
            ShellDevTap.scheduleFromArguments()
#endif
        }
        .onReceive(NotificationCenter.default.publisher(for: UIApplication.didBecomeActiveNotification)) { _ in
            vita.refresh()
#if NW_UNIFIED_COLLECTION
            unified.refreshBetweenGames()
#endif
            Task { await incoming.process(); refresh() }
        }
        .onChange(of: sourceSignature) { _, _ in rebuildItems() }
        .onChange(of: importer.finished) { _, _ in
            vita.refresh()
#if NW_UNIFIED_COLLECTION
            unified.refresh()
#endif
            refresh()
        }
        .onChange(of: state.screen) { _, screen in
            guard screen == .library else { return }
            revision += 1
#if NW_UNIFIED_COLLECTION
            unified.resumeRefresh()
#endif
        }
#if NW_UNIFIED_COLLECTION
        .onChange(of: unified.message) { _, message in if let message { state.message = message; unified.message = nil } }
        .onChange(of: unified.notice) { _, notice in if let notice { state.notify(notice); unified.notice = nil } }
        .onChange(of: ShellOtherPlayers.shared.additional == nil) { _, closed in if closed { revision += 1 } }
        .shellOtherPlayers()
#endif
    }

    private var standardLayout: some View {
        NavigationStack {
            ScrollView {
                VStack(alignment: .leading, spacing: 18) {
                    header
                    HStack(spacing: 10) {
                        ShellSegments(items: [(Tab.library, "Libreria"), (Tab.consoles, "Console"), (Tab.study, "Studio")], selection: $tab)
                        styleMenu
                    }
                    switch tab {
                    case .library: libraryTab
                    case .consoles: ShellConsolesTab(counts: consoleCounts, open: { librarySheet = $0 }, emujiBIOS: { emujiBIOS = true })
                    case .study: ShellStudyTab()
                    }
                }
                .padding(.horizontal, 18)
                .padding(.top, 8)
                .padding(.bottom, 32)
                .frame(maxWidth: 900)
                .frame(maxWidth: .infinity)
            }
            .scrollIndicators(.hidden)
            .background(ShellTheme.paper.ignoresSafeArea())
            .toolbar(.hidden, for: .navigationBar)
            .refreshable { refresh() }
        }
    }

    private var lounge: some View {
        ShellLoungeView(discs: games, favorites: favorites, actions: actions)
    }

    private var header: some View {
        HStack(alignment: .center, spacing: 10) {
            ShellBrand(slogan: ShellBrandIdentity.slogan)
                .accessibilityIdentifier("nw.player.brand")
            Spacer(minLength: 8)
            ShellCircleButton(symbol: "gamecontroller", label: "Comandi") { showControls = true }
                .accessibilityIdentifier("nw.player.controls")
            ShellCircleButton(symbol: "slider.horizontal.3", label: "Impostazioni") { showSettings = true }
                .accessibilityIdentifier("nw.player.settings")
            ShellCircleButton(symbol: "arrow.clockwise", label: "Aggiorna la libreria", size: 0.1) { refresh() }
                .opacity(0.001).frame(width: 1, height: 1)
                .accessibilityIdentifier("nw.player.refresh")
        }
        .padding(.top, 4)
    }

    private var styleMenu: some View {
        Menu {
            Picker(selection: $style) {
                ForEach(ShellLibraryStyle.allCases) { style in
                    Label { style.label } icon: { Image(systemName: style.symbol) }.tag(style)
                }
            } label: { Text("Stile della libreria") }
        } label: {
            Image(systemName: "rectangle.on.rectangle")
                .font(.system(size: 48 * 0.38, weight: .medium))
                .foregroundStyle(ShellTheme.ink)
                .frame(width: 48, height: 48)
                .background(Circle().fill(ShellTheme.control))
                .overlay(Circle().strokeBorder(ShellTheme.rim, lineWidth: 1))
        }
        .accessibilityLabel(Text("Stile della libreria"))
        .accessibilityIdentifier("nw.player.library-style")
    }

    private var byConsole: [ShellConsole: [ShellLoungeItem]] { Dictionary(grouping: visible, by: \.console) }
    private var consoleCounts: [ShellConsole: Int] { Dictionary(grouping: items, by: \.console).mapValues(\.count) }

    private var visible: [ShellLoungeItem] {
        items.filter { item in
            let passes: Bool
            switch filter {
            case .all: passes = true
            case .favorites: passes = item.favorite
            case .console(let console): passes = item.console == console
            }
            return passes && (query.isEmpty || item.title.localizedCaseInsensitiveContains(query))
        }
    }

    private var recentItems: [ShellLoungeItem] {
        items.filter { $0.played != nil || $0.recentRank != nil }.sorted { a, b in
            switch (a.played, b.played) {
            case let (x?, y?): return x > y
            case (.some, nil): return true
            case (nil, .some): return false
            case (nil, nil): return (a.recentRank ?? .max) < (b.recentRank ?? .max)
            }
        }
    }

    @ViewBuilder private var libraryTab: some View {
#if NW_TOOLS_DEV_IMPORT
        if !ProcessInfo.processInfo.arguments.contains("--nw-library-no-hero") { hero }
#else
        hero
#endif
        let recent = recentItems
        if recent.count > 1, filter == .all, query.isEmpty { recentShelf(Array(recent.prefix(12))) }
        VStack(alignment: .leading, spacing: 12) {
            HStack(alignment: .firstTextBaseline) {
                Text("La tua libreria").font(ShellTheme.display(22, .bold)).foregroundStyle(ShellTheme.ink)
                Spacer()
                Text(items.count == 1 ? L("1 gioco") : L("%ld giochi", items.count))
                    .font(.subheadline.monospacedDigit()).foregroundStyle(ShellTheme.muted)
            }
            if !items.isEmpty { searchField }
            filters
        }
        .padding(.top, 4)
        let groups = byConsole
        let blocks = ShellConsoleFamily.present.compactMap { familyBlock($0, groups: groups) }
        if let first = blocks.first?.id {
            LazyVStack(alignment: .leading, spacing: 0) {
                ForEach(blocks) { block in familyRows(block, first: block.id == first, groups: groups) }
            }
            .onGeometryChange(for: CGFloat.self) { $0.size.width } action: { gridWidth = $0 }
        }
        if visible.isEmpty, !query.isEmpty {
            Text("Nessun gioco corrisponde.").font(.subheadline).foregroundStyle(ShellTheme.muted).frame(maxWidth: .infinity).padding(.vertical, 20)
        }
    }

    private struct FamilyBlock: Identifiable {
        let family: ShellConsoleFamily
        let count: Int
        let full: [ShellConsole]
        let empty: [ShellConsole]
        var id: ShellConsoleFamily { family }
    }

    private func familyBlock(_ family: ShellConsoleFamily, groups: [ShellConsole: [ShellLoungeItem]]) -> FamilyBlock? {
        let consoles: [ShellConsole] = {
            if case .console(let only) = filter { return family.members.filter { $0 == only } }
            return family.members
        }()
        let filtered = filter != .all || !query.isEmpty
        let full = consoles.filter { !(groups[$0] ?? []).isEmpty || (!filtered && $0.isPrimary) || filter == .console($0) }
        let empty = filtered ? [] : consoles.filter { (groups[$0] ?? []).isEmpty && !$0.isPrimary }
        guard !full.isEmpty || !empty.isEmpty else { return nil }
        return FamilyBlock(family: family, count: consoles.reduce(0) { $0 + (groups[$1]?.count ?? 0) }, full: full, empty: empty)
    }

    @ViewBuilder private func familyRows(_ block: FamilyBlock, first: Bool, groups: [ShellConsole: [ShellLoungeItem]]) -> some View {
        familyHeader(block.family, count: block.count).padding(.top, first ? 8 : 26)
        ForEach(block.full) { console in consoleSection(console, list: groups[console] ?? []) }
        if !block.empty.isEmpty { ShellEmptyConsoles(family: block.family, consoles: block.empty).padding(.top, 16) }
    }

    private func familyHeader(_ family: ShellConsoleFamily, count: Int) -> some View {
        HStack(spacing: 10) {
            Text(verbatim: family.title)
                .font(.system(size: 12, weight: .semibold)).tracking(ShellTracking.value(1.4, family.title))
                .foregroundStyle(ShellTheme.gold)
            Rectangle().fill(ShellTheme.rim).frame(height: 1)
            if count > 0 {
                Text(verbatim: "\(count)").font(.system(size: 12, weight: .medium).monospacedDigit()).foregroundStyle(ShellTheme.muted)
            }
        }
        .accessibilityElement(children: .combine)
        .accessibilityAddTraits(.isHeader)
    }

    private func consoleSection(_ console: ShellConsole, list: [ShellLoungeItem]) -> some View {
        let minimum: CGFloat = verticalSize == .compact ? 220 : 300
        let columns = max(1, Int((gridWidth - 28 + 12) / (minimum + 12)))
        return ShellConsoleSection(console.rawValue, title: LocalizedStringKey(console.title), rows: (list.count + columns - 1) / columns) {
            if !list.isEmpty {
                Text(verbatim: "\(list.count)").font(.system(size: 12).monospacedDigit()).foregroundStyle(ShellTheme.muted)
            }
            Button { importer.add(console) } label: {
                Label("Aggiungi", systemImage: "plus").font(.system(size: 14, weight: .semibold))
            }
            .tint(ShellTheme.gold)
            .accessibilityIdentifier(Self.importIdentifier(console))
            let all = items.filter { $0.console == console }
            if !all.isEmpty {
                Menu {
                    ShellBulkMenuItems(scope: console.title, items: all)
                } label: {
                    Image(systemName: "ellipsis.circle").font(.system(size: 19, weight: .regular))
                        .foregroundStyle(ShellTheme.gold).frame(width: 40, height: 44).contentShape(Rectangle())
                }
                .accessibilityLabel(Text("Azioni su tutti i giochi"))
                .accessibilityIdentifier("nw.library.bulk." + console.rawValue)
            }
        } lead: {
            if console == .vita { ShellVitaFirmwareLine() }
#if NW_UNIFIED_COLLECTION
            if unified.loading, console.discSystem == nil, console != .vita {
                HStack(spacing: 10) { ProgressView(); Text(unified.importStatus).font(.footnote).foregroundStyle(ShellTheme.muted) }
            }
#endif
            if list.isEmpty { ShellEmptyConsoleLine(console: console) }
        } row: { index in
            let start = min(list.count, index * columns), end = min(list.count, start + columns)
            HStack(alignment: .center, spacing: 12) {
                ForEach(list[start..<end]) { item in card(item).frame(maxWidth: .infinity) }
                ForEach(end..<(start + columns), id: \.self) { _ in Color.clear.frame(maxWidth: .infinity, maxHeight: 0) }
            }
        }
    }

    static func importIdentifier(_ console: ShellConsole) -> String {
        switch console {
        case .vita: "nw.player.vita.import"
        case .n3ds: "nw.player.other.import"
        default: "nw.player.import." + console.rawValue
        }
    }

    private var hero: some View {
        let last = lastPlayed
        return ZStack(alignment: .bottomLeading) {
            GeometryReader { geo in
                Group {
                    if let art = ShellTheme.gardenTwilight { Image(uiImage: art).resizable().scaledToFill() } else { ShellTheme.panelHigh }
                }
                .frame(width: geo.size.width, height: geo.size.height, alignment: .trailing)
                .clipped()
            }
            if let veil = ShellTheme.heroVeil { LinearGradient(colors: veil, startPoint: .topLeading, endPoint: .bottomTrailing) }
            LinearGradient(colors: [.black.opacity(0.0), .black.opacity(0.22), Color(hex: 0x0E0A1C, opacity: 0.9)], startPoint: .top, endPoint: .bottom)
            VStack(alignment: .leading, spacing: 0) {
                Spacer(minLength: verticalSize == .compact ? 56 : 132)
                Text(last == nil ? "UN'AVVENTURA TI ASPETTA" : "RIPRENDI IL VIAGGIO")
                    .font(ShellTheme.serif(13)).tracking(ShellTracking.value(2.4)).foregroundStyle(ShellTheme.heroAccent)
                Text(last?.title ?? L("Porta i tuoi giochi."))
                    .font(ShellTheme.serif(last == nil ? 36 : 30)).foregroundStyle(.white).lineLimit(2).minimumScaleFactor(0.7)
                    .shadow(color: Color(hex: 0x08041A, opacity: 0.65), radius: 12, y: 2)
                    .padding(.top, 8)
                Text(last == nil ? "Fermati su una parola. Lascia che il giapponese ti sorprenda." : "Riprendi da dove eri rimasto, con lo studio a un tocco.")
                    .font(.system(size: 16)).foregroundStyle(.white.opacity(0.88)).padding(.top, 10)
                    .fixedSize(horizontal: false, vertical: true)
                (verticalSize == .compact ? AnyLayout(HStackLayout(spacing: 10)) : AnyLayout(VStackLayout(spacing: 10))) {
                    if let last {
                        ShellGoldButton(title: "Gioca", symbol: "play.fill") { resume(last) }
                        ShellOutlineButton(title: "Aggiungi un gioco", symbol: "plus") { importer.add(nil) }
                    } else {
                        ShellGoldButton(title: items.isEmpty ? "Aggiungi il primo gioco" : "Aggiungi un gioco", symbol: "plus") { importer.add(nil) }
                    }
                }
                .frame(maxWidth: 520)
                .padding(.top, 18)
            }
            .padding(22)
        }
        .frame(minHeight: verticalSize == .compact ? 240 : (last == nil ? 440 : 380))
        .overlay(alignment: .topTrailing) {
            if let item = last.flatMap({ game in items.first { $0.id == game.id } }), item.artIsCover {
                ShellStandardArt(item: item, pixels: 320)
                    .frame(width: verticalSize == .compact ? 60 : 84, height: verticalSize == .compact ? 80 : 112)
                    .shadow(color: .black.opacity(0.45), radius: 10, y: 5)
                    .padding(20)
            }
        }
        .clipShape(RoundedRectangle(cornerRadius: 22, style: .continuous))
        .overlay(RoundedRectangle(cornerRadius: 22, style: .continuous).strokeBorder(Color.white.opacity(0.18), lineWidth: 1))
        .shadow(color: .black.opacity(0.3), radius: 16, y: 8)
    }

    private func recentShelf(_ list: [ShellLoungeItem]) -> some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack(alignment: .firstTextBaseline) {
                Text("Giocati di recente").font(ShellTheme.display(19)).foregroundStyle(ShellTheme.ink)
                Spacer()
            }
            ScrollView(.horizontal, showsIndicators: false) {
                LazyHStack(alignment: .top, spacing: 12) {
                    ForEach(list) { item in
                        Button { actions.launch(item) } label: {
                            VStack(alignment: .leading, spacing: 6) {
                                ShellStandardArt(item: item, pixels: 320).frame(width: 96, height: 128)
                                Text(verbatim: item.title).font(.system(size: 13, weight: .semibold)).foregroundStyle(ShellTheme.ink)
                                    .lineLimit(2).multilineTextAlignment(.leading).frame(width: 96, alignment: .leading)
                                Text(verbatim: item.console.shortLabel + " · " + ShellLoungeCatalog.playedText(item))
                                    .font(.caption2).foregroundStyle(ShellTheme.muted).lineLimit(1).frame(width: 96, alignment: .leading)
                            }
                        }
                        .buttonStyle(ShellPressStyle())
                        .contextMenu { itemMenu(item) }
                        .accessibilityIdentifier("nw.player.recent." + item.id)
                    }
                }
                .padding(.vertical, 2)
            }
            .scrollClipDisabled()
        }
    }

    private var searchField: some View {
        HStack(spacing: 8) {
            Image(systemName: "magnifyingglass").foregroundStyle(ShellTheme.muted)
            TextField(text: $query) { Text("Cerca un gioco").foregroundStyle(ShellTheme.muted) }.foregroundStyle(ShellTheme.ink).textInputAutocapitalization(.never).autocorrectionDisabled()
            if !query.isEmpty {
                Button { query = "" } label: { Image(systemName: "xmark.circle.fill").foregroundStyle(ShellTheme.muted) }
                    .accessibilityLabel(Text("Cancella"))
            }
        }
        .padding(.horizontal, 14).frame(minHeight: 44)
        .background(Capsule().fill(ShellTheme.control))
        .overlay(Capsule().strokeBorder(ShellTheme.rim, lineWidth: 1))
    }

    private var filters: some View {
        let present = Set(items.map(\.console))
        return ScrollView(.horizontal, showsIndicators: false) {
            HStack(spacing: 8) {
                chip(Text("Tutti"), .all)
                if items.contains(where: \.favorite) { chip(Text("Preferiti"), .favorites, symbol: "star.fill") }
                ForEach(ShellConsole.shelf.filter { present.contains($0) || $0.isPrimary }) { console in chip(Text(verbatim: console.shortLabel), .console(console)) }
            }
        }
        .accessibilityIdentifier("nw.player.console-filter")
    }

    private func chip(_ title: Text, _ value: Filter, symbol: String? = nil) -> some View {
        let selected = filter == value
        return Button { filter = selected && value != .all ? .all : value } label: {
            HStack(spacing: 6) {
                if let symbol { Image(systemName: symbol).font(.system(size: 11)) }
                title
            }
            .font(.system(size: 14, weight: .semibold))
            .foregroundStyle(selected ? ShellTheme.onGold : ShellTheme.ink.opacity(0.85))
            .padding(.horizontal, 14).frame(minHeight: 34)
            .background(Capsule().fill(selected ? ShellTheme.gold : ShellTheme.control))
            .overlay(Capsule().strokeBorder(selected ? .clear : ShellTheme.rim, lineWidth: 1))
        }
        .buttonStyle(.plain)
        .accessibilityAddTraits(selected ? .isSelected : [])
    }

    private func card(_ item: ShellLoungeItem) -> some View {
        let compact = verticalSize == .compact
        return HStack(spacing: compact ? 8 : 12) {
            Button { actions.launch(item) } label: {
                HStack(spacing: compact ? 10 : 14) {
                    ShellStandardArt(item: item, pixels: 240).frame(width: compact ? 46 : 62, height: compact ? 61 : 82)
                    VStack(alignment: .leading, spacing: 4) {
                        Text(verbatim: item.title).font(.system(size: 16, weight: .semibold)).foregroundStyle(ShellTheme.ink)
                            .lineLimit(2).multilineTextAlignment(.leading)
                        ShellGameSubtitle(console: compact ? item.console.shortLabel : item.console.title, url: item.file)
                        HStack(spacing: 5) {
                            Image(systemName: item.played == nil && item.recentRank == nil ? "circle.dashed" : "clock")
                            Text(verbatim: ShellLoungeCatalog.playedText(item))
                        }
                        .font(.caption2).foregroundStyle(ShellTheme.muted.opacity(0.85)).lineLimit(1)
                    }
                    Spacer(minLength: 0)
                }
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .accessibilityIdentifier(Self.cardIdentifier(item))
            VStack(spacing: 6) {
                Button { actions.toggleFavorite(item) } label: {
                    Image(systemName: item.favorite ? "star.fill" : "star").foregroundStyle(item.favorite ? ShellTheme.gold : ShellTheme.muted)
                        .frame(width: 36, height: 36)
                }
                .buttonStyle(.plain).accessibilityLabel(item.favorite ? Text("Togli dai preferiti") : Text("Aggiungi ai preferiti"))
                Menu { itemMenu(item) } label: {
                    Image(systemName: "ellipsis").font(.system(size: 16, weight: .semibold)).foregroundStyle(ShellTheme.muted).frame(width: 36, height: 36)
                }
                .accessibilityLabel(Text("Altre azioni"))
            }
        }
        .padding(compact ? 10 : 12)
        .background(RoundedRectangle(cornerRadius: 16, style: .continuous).fill(ShellTheme.panel))
        .overlay(RoundedRectangle(cornerRadius: 16, style: .continuous).strokeBorder(ShellTheme.rim, lineWidth: 1))
        .contextMenu { itemMenu(item) }
    }

    static func cardIdentifier(_ item: ShellLoungeItem) -> String {
        switch item.source {
        case .disc(let game): "nw.player.game." + game.id
        case .vita(let title): "nw.player.vita." + title.id
#if NW_UNIFIED_COLLECTION
        case .other(let game): "nw.player.other." + game.id
#endif
        }
    }

    @ViewBuilder private func itemMenu(_ item: ShellLoungeItem) -> some View {
        Button { actions.launch(item) } label: { Label("Gioca", systemImage: "play") }
        if item.isRetro {
            Button { actions.launch(item, fromStart: true) } label: { Label("Avvia dall’inizio", systemImage: "arrow.counterclockwise") }
        }
        if item.console.hasPad {
            Button { actions.openSettings(item) { librarySheet = $0 } } label: { Label("Impostazioni del gioco", systemImage: "slider.horizontal.3") }
        }
        if case .disc(let game) = item.source, game.system == .ps2 {
            Button { cheatsGame = game } label: { Label("Trucchi e patch", systemImage: "wand.and.stars") }
        }
        if item.console.hasPad {
            Button { librarySheet = .controls(item.console) } label: { Label("Configura i comandi", systemImage: "gamecontroller") }
        }
        Button { actions.toggleFavorite(item) } label: {
            Label(item.favorite ? "Togli dai preferiti" : "Aggiungi ai preferiti", systemImage: item.favorite ? "star.slash" : "star")
        }
        Button { librarySheet = .collections(item) } label: { Label("Aggiungi a una raccolta", systemImage: "square.stack") }
        Button { librarySheet = .editNote(item) } label: { Label("Modifica i dati", systemImage: "pencil") }
        Button { librarySheet = .cover(item) } label: { Label("Cambia copertina", systemImage: "photo") }
        if item.artIsCover {
            Button { ShellCovers.shared.remove(item.id) } label: { Label("Ripristina copertina originale", systemImage: "arrow.uturn.backward") }
        }
        if let folder = item.visibleFolder {
            Button { ShellFilesApp.open(folder) } label: { Label("Mostra nella cartella", systemImage: "folder") }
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
            if case .disc(let game) = item.source { gameToDelete = game } else { installedToDelete = item }
        } label: { Label("Elimina", systemImage: "trash") }
    }

    private func refresh() {
        ShellDiscProbe.moveMisplacedDiscs()
        games = NWPlayerLibrary.games(); favorites = ShellLibraryMemory.favorites
        rebuildItems()
        ShellSaves.shared.attachWaiting()
        ShellBackupChoice.apply()
    }

    private func rebuildItems() {
        items = ShellLoungeCatalog.items(discs: games, favorites: ShellLibraryMemory.favorites)
    }

    private func launch(_ game: NWPlayerGame) {
        guard !ShellCompress.shared.isBusy(game.url) else { state.message = L("Il gioco è in compressione: riprova al termine."); return }
        guard FileManager.default.isReadableFile(atPath: game.url.path) else {
            state.message = "Il file del gioco non è più disponibile."
            refresh(); return
        }
        ShellLibraryMemory.played(game.id)
#if NW_TOOLS_DEV_IMPORT
        NSLog("NWLibraryLaunch %@", game.id)
#endif
        launchNow(game)
    }

    private func launchNow(_ game: NWPlayerGame) {
        switch game.system {
        case .psp: state.startPSP(path: game.url.path)
        case .nx:
            guard ShellOptionalConsole.nx.isOn else { state.message = ShellOptionalConsole.nx.offMessage; return }
            ShellSwitchSession.launch(game: game)
        case .x360:
            guard ShellOptionalConsole.x360.isOn else { state.message = ShellOptionalConsole.x360.offMessage; return }
            ShellX360Session.launch(game: game)
        case .xbox:
            guard ShellOptionalConsole.xbox.isOn else { state.message = ShellOptionalConsole.xbox.offMessage; return }
            ShellXboxSession.launch(game: game)
        case .wiiu:
            guard ShellOptionalConsole.wiiu.isOn else { state.message = ShellOptionalConsole.wiiu.offMessage; return }
            ShellWiiUSession.launch(game: game)
        case .gc, .wii:
#if NW_DOLPHIN
            ShellGCSession.launch(game: game)
#endif
        case .vn: ShellNovelPlayer.launch(game)
        case .ps2: state.boot(iso: game.relativePath)
        }
    }

    private func delete(_ game: NWPlayerGame?) {
        guard let game else { return }
        _ = ShellGameRemoval.disc(game, data: false)
        refresh()
    }
}

extension ShellConsole {
    var isPrimary: Bool { [.ps2, .psp, .vita, .n3ds, .gc, .wii, .nx, .wiiu, .x360, .xbox, .vn].contains(self) }
}

enum ShellFilesApp {
    @MainActor static func open(_ folder: URL) {
        let path = folder.standardizedFileURL.path
        guard let encoded = path.addingPercentEncoding(withAllowedCharacters: .urlPathAllowed),
              let url = URL(string: "shareddocuments://" + encoded) else { return }
        UIApplication.shared.open(url)
    }
}

struct ShellEmptyConsoleLine: View {
    let console: ShellConsole
    var body: some View {
        HStack(alignment: .firstTextBaseline, spacing: 8) {
            Text("Nessun gioco").font(.subheadline).foregroundStyle(ShellTheme.muted)
            Text(verbatim: console.formats.prefix(5).joined(separator: " · "))
                .font(.caption.monospaced()).foregroundStyle(ShellTheme.muted.opacity(0.7)).lineLimit(1)
        }
        .padding(.vertical, 4)
    }
}

struct ShellEmptyConsoles: View {
    let family: ShellConsoleFamily
    let consoles: [ShellConsole]
    @State private var importer = ShellImportCenter.shared
    @AppStorage private var open: Bool
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    init(family: ShellConsoleFamily, consoles: [ShellConsole]) {
        self.family = family
        self.consoles = consoles
        _open = AppStorage(wrappedValue: false, "nw.library.empty-open." + family.rawValue)
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            Button { withAnimation(reduceMotion ? nil : .easeInOut(duration: 0.16)) { open.toggle() } } label: {
                HStack(spacing: 10) {
                    Image(systemName: "chevron.forward").font(.caption.weight(.semibold)).foregroundStyle(ShellTheme.muted)
                        .rotationEffect(.degrees(open ? 90 : 0))
                    VStack(alignment: .leading, spacing: 2) {
                        Text(consoles.count == 1 ? L("1 console senza giochi") : L("%ld console senza giochi", consoles.count))
                            .font(.subheadline.weight(.semibold)).foregroundStyle(ShellTheme.ink.opacity(0.85))
                        Text(verbatim: consoles.map(\.shortLabel).joined(separator: " · "))
                            .font(.caption).foregroundStyle(ShellTheme.muted).lineLimit(2)
                    }
                    Spacer(minLength: 0)
                }
                .padding(.vertical, 12).padding(.horizontal, 14)
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .accessibilityIdentifier("nw.library.empty." + family.rawValue)
            if open {
                ForEach(consoles) { console in
                    Divider().overlay(ShellTheme.rim)
                    HStack(spacing: 10) {
                        VStack(alignment: .leading, spacing: 2) {
                            Text(console.title).font(.system(size: 15, weight: .semibold)).foregroundStyle(ShellTheme.ink)
                            Text(verbatim: console.formats.joined(separator: " · ")).font(.caption2.monospaced()).foregroundStyle(ShellTheme.muted).lineLimit(1)
                        }
                        Spacer(minLength: 8)
                        Button { importer.add(console) } label: {
                            Label("Aggiungi", systemImage: "plus").font(.system(size: 14, weight: .semibold))
                        }
                        .tint(ShellTheme.gold)
                        .accessibilityIdentifier(ShellLibraryView.importIdentifier(console))
                    }
                    .padding(.vertical, 10).padding(.horizontal, 14)
                }
            }
        }
        .background(RoundedRectangle(cornerRadius: 18, style: .continuous).fill(ShellTheme.panel.opacity(0.6)))
        .overlay(RoundedRectangle(cornerRadius: 18, style: .continuous).strokeBorder(ShellTheme.rim, style: StrokeStyle(lineWidth: 1, dash: [4, 3])))
    }
}

struct ShellVitaFirmwareLine: View {
    @State private var library = ShellVitaLibrary.shared
    var body: some View {
        if let error = library.engineError {
            Label(error, systemImage: "exclamationmark.triangle.fill").font(.footnote).foregroundStyle(ShellTheme.rose)
        } else if let need = library.firmwareNeed {
            HStack(spacing: 10) {
                Label(need, systemImage: "exclamationmark.triangle.fill").font(.footnote.weight(.semibold)).foregroundStyle(ShellTheme.gold)
                Spacer()
                Button("Importa") { ShellImportCenter.shared.importVita(.firmware) }.font(.footnote.weight(.semibold)).tint(ShellTheme.gold)
            }
            .accessibilityIdentifier("nw.player.vita.firmware.missing")
        }
        if let busy = library.busy {
            HStack(spacing: 10) {
                if let progress = library.progress { ProgressView(value: progress).frame(width: 120) } else { ProgressView() }
                Text(busy).font(.footnote).foregroundStyle(ShellTheme.muted)
            }
        }
    }
}

struct ShellStandardArt: View {
    let item: ShellLoungeItem
    let pixels: Int
    @State private var art: ShellItemArt?
    @State private var source: String?

    init(item: ShellLoungeItem, pixels: Int) {
        self.item = item
        self.pixels = pixels
        let cached = ShellItemArt.cached(art: item.art, background: item.background, icon: item.artIsIcon, pixels: pixels)
        _art = State(initialValue: cached)
        _source = State(initialValue: cached == nil ? nil : Self.key(item))
    }
    private static func key(_ item: ShellLoungeItem) -> String { (item.art?.path ?? "") + "|" + (item.background?.path ?? "") }

    var body: some View {
        GeometryReader { geo in
            ZStack {
                if item.artIsCover, let cover = art?.photo {
                    ShellCoverPicture(image: cover)
                } else if let photo = art?.photo {
                    Image(uiImage: photo).resizable().scaledToFill().frame(width: geo.size.width, height: geo.size.height).clipped()
                } else if let icon = art?.icon {
                    Image(uiImage: art?.background ?? icon).resizable().scaledToFill().frame(width: geo.size.width, height: geo.size.height)
                        .blur(radius: art?.background == nil ? 10 : 2).overlay(Color.black.opacity(0.25)).clipped()
                    Image(uiImage: icon).resizable().interpolation(.medium).scaledToFit()
                        .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                        .shadow(color: .black.opacity(0.4), radius: 4, y: 2)
                        .padding(geo.size.width * 0.1)
                } else {
                    ShellStandardCover(console: item.console, title: item.title)
                }
            }
        }
        .clipShape(RoundedRectangle(cornerRadius: 10, style: .continuous))
        .contentShape(RoundedRectangle(cornerRadius: 10, style: .continuous))
        .overlay(RoundedRectangle(cornerRadius: 10, style: .continuous).strokeBorder(Color.white.opacity(0.16), lineWidth: 1))
        .task(id: Self.key(item)) {
            guard source != Self.key(item) else { return }
            guard item.art != nil else { art = nil; source = Self.key(item); return }
            let loaded = await ShellItemArt.load(art: item.art, background: item.background, icon: item.artIsIcon, pixels: pixels)
            if !Task.isCancelled { art = loaded; source = Self.key(item) }
        }
        .accessibilityHidden(true)
    }
}

struct ShellStandardCover: View {
    let console: ShellConsole
    let title: String
    var body: some View {
        let tone = ShellLoungeTone.console(console)
        ZStack {
            LinearGradient(colors: [Color(hex: tone.light), Color(hex: tone.deep)], startPoint: .topLeading, endPoint: .bottomTrailing)
            Image(uiImage: ShellTheme.compass).resizable().scaledToFit().opacity(0.14).padding(6).offset(x: 14, y: 18)
            VStack(spacing: 2) {
                Text(String(title.prefix(1)).uppercased()).font(ShellTheme.display(28, .bold)).foregroundStyle(.white)
                Text(verbatim: console.shortLabel).font(.system(size: 9, weight: .bold)).tracking(ShellTracking.value(1.2)).foregroundStyle(.white.opacity(0.75))
                    .lineLimit(1).minimumScaleFactor(0.6).padding(.horizontal, 4)
            }
        }
    }
}

struct ShellConsolesTab: View {
    let counts: [ShellConsole: Int]
    let open: (ShellLibrarySheet) -> Void
    let emujiBIOS: () -> Void
    @State private var state = ShellState.shared
    @State private var vita = ShellVitaLibrary.shared

    var body: some View {
        VStack(alignment: .leading, spacing: 22) {
            ForEach(ShellConsoleFamily.present) { family in
                VStack(alignment: .leading, spacing: 10) {
                    HStack(spacing: 10) {
                        Text(verbatim: family.title)
                            .font(.system(size: 12, weight: .semibold)).tracking(ShellTracking.value(1.4, family.title)).foregroundStyle(ShellTheme.gold)
                        Rectangle().fill(ShellTheme.rim).frame(height: 1)
                    }
                    .accessibilityAddTraits(.isHeader)
                    VStack(spacing: 0) {
                        ForEach(Array(family.members.enumerated()), id: \.element) { index, console in
                            if index > 0 { Divider().overlay(ShellTheme.rim) }
                            row(console)
                        }
                    }
                    .background(RoundedRectangle(cornerRadius: 18, style: .continuous).fill(ShellTheme.panel))
                    .overlay(RoundedRectangle(cornerRadius: 18, style: .continuous).strokeBorder(ShellTheme.rim, lineWidth: 1))
                }
            }
        }
        .onAppear { vita.refresh() }
    }

    private func row(_ console: ShellConsole) -> some View {
        let missing = console.missingRequirement
        let tools = ShellConsoleTools.tools(console, open: open, emujiBIOS: emujiBIOS)
        let main = tools.filter { ["add", "settings", "controls"].contains($0.id) }
        let extra = tools.filter { !["add", "settings", "controls"].contains($0.id) }
        return VStack(alignment: .leading, spacing: 10) {
            HStack(alignment: .center, spacing: 10) {
                VStack(alignment: .leading, spacing: 3) {
                    HStack(alignment: .firstTextBaseline, spacing: 8) {
                        Text(console.title).font(ShellTheme.display(18)).foregroundStyle(ShellTheme.ink)
                        if let count = counts[console], count > 0 {
                            Text(verbatim: "\(count)").font(.caption.monospacedDigit()).foregroundStyle(ShellTheme.muted)
                        }
                    }
                    Text(verbatim: console.coreName).font(.caption.monospaced()).foregroundStyle(ShellTheme.muted)
                    if let missing {
                        Label(missing, systemImage: "exclamationmark.triangle.fill")
                            .font(.caption.weight(.semibold)).foregroundStyle(ShellTheme.gold)
                    }
                }
                Spacer(minLength: 6)
                ForEach(main) { tool in
                    Button(action: tool.run) {
                        Image(systemName: tool.symbol).font(.system(size: 15, weight: .medium))
                            .foregroundStyle(tool.prominent ? ShellTheme.onGold : ShellTheme.ink)
                            .frame(width: 40, height: 40)
                            .background(Circle().fill(tool.prominent ? ShellTheme.gold : ShellTheme.control))
                            .overlay(Circle().strokeBorder(tool.prominent ? .clear : ShellTheme.rim, lineWidth: 1))
                    }
                    .buttonStyle(.plain)
                    .accessibilityLabel(Text(verbatim: tool.title))
                    .accessibilityIdentifier("nw.consoles." + console.rawValue + "." + tool.id)
                }
            }
            if !extra.isEmpty {
                ShellFlowLayout(spacing: 8) {
                    ForEach(extra) { tool in
                        Button(action: tool.run) {
                            Label(tool.title, systemImage: tool.symbol).font(.system(size: 14, weight: .semibold))
                                .foregroundStyle(ShellTheme.ink)
                                .padding(.horizontal, 12).frame(minHeight: 36)
                                .background(Capsule().fill(Color.white.opacity(0.06)))
                                .overlay(Capsule().strokeBorder(ShellTheme.rim, lineWidth: 1))
                        }
                        .buttonStyle(.plain)
                        .accessibilityIdentifier(Self.legacyIdentifier(tool.id) ?? ("nw.consoles." + console.rawValue + "." + tool.id))
                    }
                }
            }
        }
        .padding(.horizontal, 16).padding(.vertical, 14)
    }

    private static func legacyIdentifier(_ tool: String) -> String? {
        switch tool { case "emujiBIOS": "nw.consoles.emujiBIOS"; case "consoleBIOS": "nw.consoles.consoleBIOS"; default: nil }
    }
}

struct ShellFlowLayout: Layout {
    var spacing: CGFloat = 8

    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
        let width = proposal.width ?? .infinity
        var x: CGFloat = 0, y: CGFloat = 0, line: CGFloat = 0, widest: CGFloat = 0
        for view in subviews {
            let size = view.sizeThatFits(.unspecified)
            let fitted = CGSize(width: min(size.width, width), height: size.height)
            if x > 0, x + fitted.width > width { y += line + spacing; x = 0; line = 0 }
            x += fitted.width + spacing
            line = max(line, fitted.height)
            widest = max(widest, x - spacing)
        }
        return CGSize(width: proposal.width ?? widest, height: y + line)
    }

    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {
        var x: CGFloat = 0, y: CGFloat = 0, line: CGFloat = 0
        for view in subviews {
            let size = view.sizeThatFits(.unspecified)
            let fitted = CGSize(width: min(size.width, bounds.width), height: size.height)
            if x > 0, x + fitted.width > bounds.width { y += line + spacing; x = 0; line = 0 }
            view.place(at: CGPoint(x: bounds.minX + x, y: bounds.minY + y), proposal: ProposedViewSize(fitted))
            x += fitted.width + spacing
            line = max(line, fitted.height)
        }
    }
}

struct ShellCover: View {
    let system: NWPlayerSystem
    let title: String
    var body: some View {
        let colors: [Color] = system == .ps2 ? [Color(hex: 0x49315F), Color(hex: 0x285C62)] : system == .gc ? [Color(hex: 0x5A3410), Color(hex: 0x2E2A5C)]
            : system == .wii ? [Color(hex: 0x4A5163), Color(hex: 0x23324A)] : [Color(hex: 0x1F4E5A), Color(hex: 0x3B2F63)]
        ZStack {
            LinearGradient(colors: colors, startPoint: .topLeading, endPoint: .bottomTrailing)
            Image(uiImage: ShellTheme.compass).resizable().scaledToFit().opacity(0.16).padding(6).offset(x: 14, y: 18)
            VStack(spacing: 2) {
                Text(String(title.prefix(1)).uppercased()).font(ShellTheme.display(28, .bold)).foregroundStyle(.white)
                Text(system.rawValue).font(.system(size: 9, weight: .bold)).tracking(1.5).foregroundStyle(.white.opacity(0.75))
            }
        }
        .clipShape(RoundedRectangle(cornerRadius: 12, style: .continuous))
        .overlay(RoundedRectangle(cornerRadius: 12, style: .continuous).strokeBorder(Color.white.opacity(0.18), lineWidth: 1))
    }
}

struct ShellStudyTab: View {
    @AppStorage("nw.study.targetFilter") private var targetFilter = "japanese"
    @State private var account = ShellStudyAccount.shared
    @State private var confirmSignOut = false
    @State private var showOpening = false
    @AppStorage(ShellOpeningStyle.preferenceKey) private var openingRaw = ShellOpeningStyle.defaultStyle.rawValue

    var body: some View {
        VStack(spacing: 14) {
            accountCard
            ShellPanel(padding: 18) {
                VStack(alignment: .leading, spacing: 12) {
                    HStack(spacing: 12) {
                        Image(uiImage: ShellTheme.compass).resizable().scaledToFit().frame(width: 40, height: 40)
                        Text("Studia mentre giochi").font(ShellTheme.display(21, .bold)).foregroundStyle(ShellTheme.ink)
                    }
                    Text("Durante la partita tocca la bussola: il gioco si ferma, il testo giapponese sullo schermo viene riconosciuto sul telefono e Nihon-go Wayfinder ti mostra parole, letture e grammatica.")
                        .font(.subheadline).foregroundStyle(ShellTheme.muted)
                    ShellSegments(items: [("japanese", "Solo giapponese"), ("unfiltered", "Tutto il testo")], selection: $targetFilter)
                    Text("Il testo della schermata viene riconosciuto su questo dispositivo. Se nella pagina di studio di Nihon-go Wayfinder usi EmujiRec, l'immagine della schermata in pausa viene passata a quella pagina e letta sul dispositivo, senza essere inviata. Se invece attivi Google Cloud Vision, Claude o ChatGPT, l'immagine viene inviata rispettivamente a Google, Anthropic o OpenAI con il tuo codice di accesso personale, che resta nella pagina: l'app non lo vede né lo salva. Per il resto, nulla lascia il dispositivo oltre al testo riconosciuto.")
                        .font(.footnote).foregroundStyle(ShellTheme.muted)
                }
            }
        }
        .onAppear { ShellStudy.prewarm() }
        .sheet(isPresented: $showOpening) {
            NavigationStack {
                ShellForm { ShellOpeningSettings() }
                    .navigationTitle("Animazione di apertura")
                    .navigationBarTitleDisplayMode(.inline)
                    .shellCloseButton { showOpening = false }
            }
        }
    }

    @ViewBuilder private var accountCard: some View {
        ShellPanel(padding: 18) {
            VStack(alignment: .leading, spacing: 14) {
                HStack(spacing: 14) {
                    ZStack {
                        Circle().fill(account.premium ? ShellTheme.gold : ShellTheme.control)
                        if account.status == .signedIn, let initial = account.name?.first {
                            Text(String(initial).uppercased()).font(ShellTheme.display(22))
                                .foregroundStyle(account.premium ? ShellTheme.onGold : ShellTheme.ink)
                        } else {
                            Image(systemName: "person.crop.circle").font(.system(size: 24)).foregroundStyle(ShellTheme.muted)
                        }
                    }
                    .frame(width: 52, height: 52)
                    VStack(alignment: .leading, spacing: 3) {
                        Text("ACCOUNT NIHON-GO WAYFINDER").font(.system(size: 10, weight: .semibold)).tracking(ShellTracking.value(2)).foregroundStyle(ShellTheme.gold)
                        switch account.status {
                        case .signedIn:
                            ShellMarqueeText(text: account.name ?? L("Account collegato"), verbatim: true, font: ShellTheme.display(19))
                            Text(account.premium ? "Premium" : (account.plan == "checking" ? L("Verifica del piano…") : L("Piano gratuito")))
                                .font(.system(size: 13, weight: .semibold)).foregroundStyle(account.premium ? ShellTheme.gold : ShellTheme.muted)
                        case .signedOut:
                            Text("Non hai effettuato l'accesso").font(ShellTheme.display(17)).foregroundStyle(ShellTheme.ink)
                            Text("Accedi per ritrovare ripasso, parole salvate e Premium.").font(.system(size: 13)).foregroundStyle(ShellTheme.muted)
                        case .unknown:
                            Text("Verifica dell'account…").font(ShellTheme.display(17)).foregroundStyle(ShellTheme.ink)
                            ProgressView().controlSize(.small).tint(ShellTheme.gold)
                        }
                    }
                    Spacer(minLength: 0)
                }
                switch account.status {
                case .signedIn:
                    HStack(spacing: 10) {
                        ShellGoldButton(title: "Il tuo account", symbol: "person.text.rectangle") { openAccount() }
                        if confirmSignOut {
                            ShellOutlineButton(title: "Conferma", symbol: "rectangle.portrait.and.arrow.right", tint: ShellTheme.rose) {
                                confirmSignOut = false; ShellStudy.signOut()
                            }
                        } else {
                            ShellOutlineButton(title: "Esci", symbol: "rectangle.portrait.and.arrow.right") { confirmSignOut = true }
                        }
                    }
                case .signedOut:
                    ShellGoldButton(title: "Accedi", symbol: "person.crop.circle.badge.checkmark") { openAccount() }
                case .unknown:
                    ShellOutlineButton(title: "Apri l'account", symbol: "person.crop.circle") { openAccount() }
                }
                Button { showOpening = true } label: {
                    HStack(spacing: 10) {
                        Image(systemName: "sparkles").foregroundStyle(ShellTheme.gold)
                        Text("Animazione di apertura").font(.system(size: 15, weight: .semibold)).foregroundStyle(ShellTheme.ink)
                            .lineLimit(1).minimumScaleFactor(0.85).layoutPriority(1)
                        Spacer(minLength: 8)
                        Text(LocalizedStringKey((ShellOpeningStyle(rawValue: openingRaw) ?? .defaultStyle).title))
                            .font(.system(size: 13)).foregroundStyle(ShellTheme.muted).lineLimit(1).truncationMode(.tail)
                        Image(systemName: "chevron.right").font(.system(size: 12, weight: .semibold)).foregroundStyle(ShellTheme.muted)
                    }
                    .padding(.top, 4)
                    .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .accessibilityIdentifier("nw.study.opening")
            }
        }
    }

    private func openAccount() {
        if let host = UIApplication.shared.shellTopController { ShellStudy.openAccount(from: host) }
    }
}


@MainActor @Observable
final class ShellGameSizes {
    static let shared = ShellGameSizes()
    private(set) var revision = 0
    @ObservationIgnored private var observer: NSObjectProtocol?

    private init() {
        observer = NotificationCenter.default.addObserver(forName: ShellCompress.finished, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { ShellGameSizes.shared.changed() }
        }
    }

    func changed() { revision += 1 }
}

struct ShellGameSubtitle: View {
    let console: String
    let url: URL?
    @State private var size: String?
    @State private var sizes = ShellGameSizes.shared
    private static var cache: [String: String] = [:]

    var body: some View {
        Text(verbatim: size.map { console + " · " + $0 } ?? console)
            .font(.caption).foregroundStyle(ShellTheme.muted).lineLimit(1).minimumScaleFactor(0.85)
            .task(id: "\(url?.path ?? "")|\(sizes.revision)") { await measure() }
    }

    private func measure() async {
        guard let url else { return }
        let modified = (try? url.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate?.timeIntervalSince1970 ?? 0
        let key = url.path + "|\(modified)|\(sizes.revision)"
        if let cached = Self.cache[key] { size = cached; return }
        let bytes = await Task.detached(priority: .utility) { ShellLoungeCatalog.size(of: url) }.value
        guard bytes > 0 else { return }
        let text = ByteCountFormatter.string(fromByteCount: bytes, countStyle: .file)
        Self.cache[key] = text
        size = text
    }
}

#if NW_TOOLS_DEV_IMPORT
@MainActor
enum ShellDevTap {
    private static var scheduled = false

    static func scheduleFromArguments() {
        let arguments = ProcessInfo.processInfo.arguments
        func numbers(_ name: String, _ count: Int) -> [Double]? {
            guard let index = arguments.firstIndex(of: name), index + 1 < arguments.count else { return nil }
            let parts = arguments[index + 1].split(separator: ",").compactMap { Double($0.trimmingCharacters(in: .whitespaces)) }
            return parts.count == count ? parts : nil
        }
        let tapAt = numbers("--nw-tap", 2), drag = numbers("--nw-drag", 4)
        guard !scheduled, tapAt != nil || drag != nil else { return }
        let delay = numbers("--nw-tap-delay", 1)?.first ?? 5
        scheduled = true
        DispatchQueue.main.asyncAfter(deadline: .now() + delay) {
            if let drag { self.drag(from: CGPoint(x: drag[0], y: drag[1]), to: CGPoint(x: drag[2], y: drag[3])) }
            if let tapAt {
                DispatchQueue.main.asyncAfter(deadline: .now() + (drag == nil ? 0 : 2.5)) { tap(CGPoint(x: tapAt[0], y: tapAt[1])) }
            }
        }
    }

    private typealias CreateHand = @convention(c) (CFAllocator?, UInt64, UInt32, UInt32, UInt32, UInt32, UInt32, Double, Double, Double,
                                                   Double, Double, UInt8, UInt8, UInt32) -> UnsafeMutableRawPointer?
    private typealias CreateFinger = @convention(c) (CFAllocator?, UInt64, UInt32, UInt32, UInt32, Double, Double, Double, Double, Double,
                                                     Double, Double, Double, Double, Double, UInt8, UInt8, UInt32) -> UnsafeMutableRawPointer?
    private typealias Append = @convention(c) (UnsafeMutableRawPointer, UnsafeMutableRawPointer, UInt32) -> Void
    private typealias SetInteger = @convention(c) (UnsafeMutableRawPointer, UInt32, Int32) -> Void
    private typealias SetSender = @convention(c) (UnsafeMutableRawPointer, UInt64) -> Void
    private typealias SetDigitizerInfo = @convention(c) (UnsafeMutableRawPointer, UInt32, UInt8, UInt8, CFString?, Double, Float) -> Void

    private static let backBoard = dlopen("/System/Library/PrivateFrameworks/BackBoardServices.framework/BackBoardServices", RTLD_NOW)

    private static func symbol<T>(_ name: String, as type: T.Type) -> T? {
        guard let pointer = dlsym(UnsafeMutableRawPointer(bitPattern: -2), name) ?? backBoard.flatMap({ dlsym($0, name) }) else { return nil }
        return unsafeBitCast(pointer, to: type)
    }

    private enum Phase { case down, move, up }

    private static func hidEvent(_ point: CGPoint, _ phase: Phase) -> UnsafeMutableRawPointer? {
        guard let hand = symbol("IOHIDEventCreateDigitizerEvent", as: CreateHand.self),
              let finger = symbol("IOHIDEventCreateDigitizerFingerEventWithQuality", as: CreateFinger.self),
              let append = symbol("IOHIDEventAppendEvent", as: Append.self),
              let setInteger = symbol("IOHIDEventSetIntegerValue", as: SetInteger.self),
              let setSender = symbol("IOHIDEventSetSenderID", as: SetSender.self) else { return nil }
        let mask: UInt32 = switch phase { case .down: 0x23; case .move: 0x4; case .up: 0x3 }
        let touching: UInt8 = phase == .up ? 0 : 1
        let displayIntegrated: UInt32 = (11 << 16) | 25
        let now = mach_absolute_time()
        guard let handEvent = hand(nil, now, 3, 0, 0, mask, 0, 0, 0, 0, 0, 0, 0, touching, 0),
              let fingerEvent = finger(nil, now, 2, 2, mask, Double(point.x), Double(point.y), 0, 0, 0, 5, 5, 1, 1, 1,
                                       touching, touching, 0) else { return nil }
        setInteger(handEvent, displayIntegrated, 1)
        setInteger(fingerEvent, displayIntegrated, 1)
        append(handEvent, fingerEvent, 0)
        setSender(handEvent, 0x0000_0001_2345_6789)
        return handEvent
    }

    private static func post(_ point: CGPoint, _ phase: Phase) {
        guard let event = hidEvent(point, phase) else { NSLog("NWDevTap no IOHIDEvent"); return }
        let app = UIApplication.shared
        let window = app.connectedScenes.compactMap { $0 as? UIWindowScene }.flatMap(\.windows).first(where: \.isKeyWindow)
        let contextSelector = NSSelectorFromString("_contextId")
        if let window, window.responds(to: contextSelector), let method = class_getInstanceMethod(type(of: window), contextSelector),
           let setInfo = symbol("BKSHIDEventSetDigitizerInfo", as: SetDigitizerInfo.self) {
            let contextId = unsafeBitCast(method_getImplementation(method), to: (@convention(c) (AnyObject, Selector) -> UInt32).self)(window, contextSelector)
            setInfo(event, contextId, 0, 0, nil, 0, 0)
        }
        let enqueue = NSSelectorFromString("_enqueueHIDEvent:")
        guard app.responds(to: enqueue), let method = class_getInstanceMethod(type(of: app), enqueue) else { NSLog("NWDevTap no event queue"); return }
        unsafeBitCast(method_getImplementation(method), to: (@convention(c) (AnyObject, Selector, UnsafeMutableRawPointer) -> Void).self)(app, enqueue, event)
    }

    static func tap(_ point: CGPoint) {
        NSLog("NWDevTap %.1f,%.1f", point.x, point.y)
        post(point, .down)
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.08) { post(point, .up) }
    }

    static func hold(_ point: CGPoint, _ seconds: Double) {
        post(point, .down)
        DispatchQueue.main.asyncAfter(deadline: .now() + seconds) { post(point, .up) }
    }

    static func drag(from start: CGPoint, to end: CGPoint) {
        NSLog("NWDevDrag %.1f,%.1f -> %.1f,%.1f", start.x, start.y, end.x, end.y)
        post(start, .down)
        let steps = 20
        for step in 1...steps {
            DispatchQueue.main.asyncAfter(deadline: .now() + 0.0175 * Double(step)) {
                let t = CGFloat(step) / CGFloat(steps)
                post(CGPoint(x: start.x + (end.x - start.x) * t, y: start.y + (end.y - start.y) * t), .move)
            }
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.0175 * Double(steps) + 0.4) { post(end, .up) }
    }
}
#endif
