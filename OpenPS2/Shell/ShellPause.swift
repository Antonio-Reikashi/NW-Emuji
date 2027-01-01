// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI

enum ShellPauseQuiet {
    static let key = "nw.pause.quietLinks"
    static var enabled: Bool { UserDefaults.standard.object(forKey: key) as? Bool ?? true }
}

struct ShellPauseView: View {
    let session: any ShellEmulatorSession
    let landscape: Bool
    @AppStorage("nw.game.fps") private var showFPS = true
    @State private var padVisible = true
    @State private var gamepadScreen = true
    @State private var analogSticks = false
    @State private var turbo = ShellTurboOptions.enabled
    @State private var confirmQuit = false
    @State private var sheet: PauseSheet?
    @State private var slotMode: ShellSlotMode?
    @State private var note: String?
    @State private var working = false
    private enum PauseSheet: Identifiable {
        case session(ShellSessionSheet), airplay, liveText, frameGen, upscale
        var id: String {
            switch self {
            case .session(let kind): kind.rawValue
            case .airplay: "airplay"
            case .liveText: "livetext"
            case .frameGen: "framegen"
            case .upscale: "upscale"
            }
        }
    }
    private var caps: ShellSessionCapabilities { session.capabilities }

    private struct Tile: Identifiable {
        let title: String, symbol: String
        var identifier: String? = nil
        let action: () -> Void
        var id: String { title }
    }
    private var tiles: [Tile] {
        var list: [Tile] = []
        if caps.contains(.saveSlots) { list.append(Tile(title: "Salvataggi", symbol: "tray.full") { slotMode = .load }) }
        if caps.contains(.cheats) { list.append(Tile(title: "Trucchi e patch", symbol: "wand.and.stars") { sheet = .session(.cheats) }) }
        if caps.contains(.controllerSettings) { list.append(Tile(title: "Comandi", symbol: "gamecontroller") { sheet = .session(.controls) }) }
        if caps.contains(.wiiAttachment) { list.append(Tile(title: "Accessorio Wii", symbol: "av.remote") { sheet = .session(.wiiAttachment) }) }
        if caps.contains(.arrangePad) { list.append(Tile(title: "Disponi i comandi", symbol: "hand.draw") { session.editingPad = true }) }
        if caps.contains(.consoleSettings) { list.append(Tile(title: "Impostazioni", symbol: "slider.horizontal.3") { sheet = .session(.settings) }) }
        if caps.contains(.discChange) {
            list.append(Tile(title: session.console == .psp ? "Cambia UMD" : "Cambia disco", symbol: "opticaldisc") { sheet = .session(.disc) })
        }
        if caps.contains(.keyboard) {
            list.append(Tile(title: "Tastiera", symbol: "keyboard", identifier: "nw.pause.keyboard") { session.showKeyboard() })
        }
        if ShellFrameGenStore.supports(session.console) {
            list.append(Tile(title: "Emuji-FrameGen", symbol: ShellFrameGenIcon.symbol, identifier: "nw.pause.framegen") { sheet = .frameGen })
        }
        if ShellUpscale.supports(session.console) || session.drawsUpscale {
            list.append(Tile(title: "Emuji-Upscale", symbol: "arrow.up.left.and.arrow.down.right", identifier: "nw.pause.upscale") { sheet = .upscale })
        }
        if ShellLiveText.supports(session.console) {
            list.append(Tile(title: "Traduzione dal vivo", symbol: "captions.bubble", identifier: "nw.pause.livetext") { sheet = .liveText })
        }
        if ShellSongMatchOptions.enabled {
            list.append(Tile(title: "Riconosci brano", symbol: "shazam.logo", identifier: "nw.pause.songmatch") { ShellSongMatch.shared.start(session) })
        }
        list.append(Tile(title: "AirPlay", symbol: "airplayvideo", identifier: "nw.pause.airplay") { sheet = .airplay })
        list.append(Tile(title: "Account Wayfinder", symbol: "person.crop.circle") {
            if let host = UIApplication.shared.shellTopController { ShellStudy.openAccount(from: host) }
        })
        if caps.contains(.restart) { list.append(Tile(title: "Riavvia", symbol: "arrow.counterclockwise") { session.restart() }) }
        return list
    }

    private static let tileFont = UIFont.systemFont(ofSize: 14, weight: .medium)
    static func fits(_ text: String, font: UIFont, room: CGFloat, lines: Int, scale: CGFloat = 0.85) -> Bool {
        func measure(_ s: String) -> CGFloat { ceil((s as NSString).size(withAttributes: [.font: font]).width) }
        let limit = (room - 4) / scale, space = measure(" ")
        var used = 0, line: CGFloat = 0
        for unit in units(text) {
            let w = measure(unit.text), gap = unit.spaced ? space : 0
            if w > limit { return false }
            if line > 0, line + gap + w <= limit { line += gap + w } else { used += 1; line = w }
        }
        return used <= lines
    }
    static func lineLimit(_ text: String) -> Int { units(text).count > 1 ? 2 : 1 }
    static func units(_ text: String) -> [(text: String, spaced: Bool)] {
        var out: [(text: String, spaced: Bool)] = []
        for word in text.split(whereSeparator: \.isWhitespace) {
            let pieces: [String]
            if word.unicodeScalars.contains(where: isCJK) {
                pieces = word.map(String.init)
            } else {
                let parts = word.split(separator: "-", omittingEmptySubsequences: false).map(String.init)
                pieces = parts.enumerated().map { $0.offset < parts.count - 1 ? $0.element + "-" : $0.element }.filter { !$0.isEmpty }
            }
            for (index, piece) in pieces.enumerated() { out.append((piece, index == 0 && !out.isEmpty)) }
        }
        return out
    }
    static func isCJK(_ scalar: Unicode.Scalar) -> Bool {
        switch scalar.value {
        case 0x3040...0x30FF, 0x3400...0x4DBF, 0x4E00...0x9FFF, 0xF900...0xFAFF, 0xFF66...0xFF9F: true
        default: false
        }
    }
    private static let toggleFont = UIFont.systemFont(ofSize: 14, weight: .medium)
    private var switches: [(title: String, value: Binding<Bool>)] {
        var list: [(title: String, value: Binding<Bool>)] = []
        if caps.contains(.padToggle) {
            list.append((padToggleTitle, Binding(get: { padVisible }, set: {
                padVisible = $0; session.padVisible = $0
                if macKeyboardOnly { ShellPhysicalPads.setMacPadShown($0) }
            })))
        }
        if caps.contains(.gamepadScreen) {
            list.append(("Schermo del GamePad", Binding(get: { gamepadScreen }, set: { gamepadScreen = $0; session.gamepadScreenShown = $0 })))
        }
        if caps.contains(.analogSticks) {
            list.append(("Levette analogiche", Binding(get: { analogSticks }, set: { analogSticks = $0; session.analogSticks = $0 })))
        }
        list.append(("Mostra FPS e batteria", $showFPS))
        list.append(("Pulsanti turbo", Binding(get: { turbo }, set: { turbo = $0; ShellTurboOptions.enabled = $0 })))
        return list
    }
    private static func switchWidth(_ label: String) -> CGFloat {
        let widest = (label as NSString).size(withAttributes: [.font: toggleFont]).width + 5
        let room = stride(from: 40, to: widest, by: 3).first { fits(label, font: toggleFont, room: $0, lines: lineLimit(label), scale: 1) }
        return (room ?? widest) + 63 + 12
    }
    private func switchRows(width: CGFloat) -> [[(index: Int, width: CGFloat)]] {
        let spacing: CGFloat = 18
        let needs = switches.map { Self.switchWidth(L($0.title)) }
        var rows: [[Int]] = []
        for index in needs.indices {
            let row = (rows.last ?? []) + [index]
            if row.count > 1, row.count <= (landscape ? 3 : 2), row.reduce(0, { $0 + needs[$1] }) + spacing * CGFloat(row.count - 1) <= width {
                rows[rows.count - 1] = row
            } else {
                rows.append([index])
            }
        }
        return rows.map { row in
            let room = width - spacing * CGFloat(row.count - 1), share = room / CGFloat(row.count)
            let spare = (room - row.reduce(0) { $0 + needs[$1] }) / CGFloat(row.count)
            let even = row.allSatisfy { needs[$0] <= share }
            return row.map { ($0, even ? share : needs[$0] + spare) }
        }
    }
    private var padToggleTitle: String { session.controllerConnected && !macKeyboardOnly ? "Comandi a schermo (controller collegato)" : "Comandi a schermo" }
    private var macKeyboardOnly: Bool { ShellPlatform.isMac && !ShellPhysicalPads.controllerConnected }

    private func columns(width: CGFloat) -> Int {
        let spacing: CGFloat = landscape ? 8 : 10
        let labels = tiles.map { L($0.title) }
        for count in stride(from: landscape ? 4 : 2, to: 1, by: -1) {
            let room = (width - spacing * CGFloat(count - 1)) / CGFloat(count) - 24 - 22 - 10
            if labels.allSatisfy({ Self.fits($0, font: Self.tileFont, room: room, lines: Self.lineLimit($0)) }) { return count }
        }
        return 1
    }

    var body: some View {
        GeometryReader { geo in
            if let slotMode {
                ShellManualSlotSheet(session: session, mode: slotMode, close: { self.slotMode = nil })
            } else {
                content(gridWidth: min(landscape ? 700 : 420, geo.size.width - 28) - 2 * (landscape ? 12 : 20))
                    .frame(width: geo.size.width, height: geo.size.height)
            }
        }
        .onAppear {
            if let requested = ShellSessionCenter.shared.requestedSlotMode {
                ShellSessionCenter.shared.requestedSlotMode = nil
                slotMode = requested
            }
        }
        .onChange(of: slotMode, initial: true) { _, mode in
            let slots = $slotMode
            ShellKeyboardPad.shared.back = mode == nil ? nil : { slots.wrappedValue = nil; return true }
        }
        .onDisappear { ShellKeyboardPad.shared.back = nil }
    }

    private func content(gridWidth: CGFloat) -> some View {
        ScrollView {
            VStack(alignment: .leading, spacing: landscape ? 8 : 14) {
                header
                if !landscape { ShellGoldButton(title: "Riprendi", symbol: "play.fill") { session.pauseMenuVisible = false } }
                if !chips.isEmpty { quickRow }
                LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: landscape ? 8 : 10), count: columns(width: gridWidth)),
                          spacing: landscape ? 6 : 10) {
                    ForEach(tiles) { item in
                        tile(item.title, item.symbol, action: item.action)
                            .accessibilityIdentifier(item.identifier ?? "")
                            .shellTourTarget(item.identifier == "nw.pause.livetext" ? .liveText : nil)
                    }
                }
                let switches = self.switches, rows = switchRows(width: gridWidth)
                VStack(spacing: 8) {
                    ForEach(rows.indices, id: \.self) { number in
                        HStack(spacing: 18) {
                            ForEach(rows[number], id: \.index) { item in
                                toggle(switches[item.index].title, switches[item.index].value).frame(width: item.width)
                            }
                        }
                    }
                }
                if landscape {
                    HStack(alignment: .center, spacing: 14) {
                        ShellThermalRow().frame(maxWidth: .infinity, alignment: .leading)
                        quit.frame(minWidth: confirmQuit ? 400 : 230).fixedSize()
                    }
                } else {
                    ShellThermalRow()
                    quit
                }
            }
            .padding(landscape ? 12 : 20)
            .background(RoundedRectangle(cornerRadius: 28, style: .continuous).fill(ShellTheme.paper.opacity(0.97))
                .shadow(color: .black.opacity(0.5), radius: 30, y: 10))
            .overlay(RoundedRectangle(cornerRadius: 28, style: .continuous).strokeBorder(ShellTheme.gold.opacity(0.22), lineWidth: 1))
            .frame(maxWidth: landscape ? 700 : 420)
            .padding(.horizontal, 14)
            .padding(.vertical, landscape ? 4 : 20)
            .frame(maxWidth: .infinity)
        }
        .scrollBounceBehavior(.basedOnSize)
        .defaultScrollAnchor(landscape ? .top : .center, for: .alignment)
        .defaultScrollAnchor(.top, for: .initialOffset)
        .id(landscape)
        .onAppear {
            padVisible = session.padVisible && (!macKeyboardOnly || ShellPhysicalPads.macPadShown)
            gamepadScreen = session.gamepadScreenShown
            analogSticks = session.analogSticks
        }
        .onChange(of: sheet == nil) { _, closed in if closed { gamepadScreen = session.gamepadScreenShown } }
#if NW_TOOLS_DEV_IMPORT
        .onReceive(NotificationCenter.default.publisher(for: ShellAirPlayLoopback.openSheet)) { _ in sheet = .airplay }
#endif
        .accessibilityIdentifier("nw.pause.menu")
        .sheet(item: $sheet) { which in
            Group {
                switch which {
                case .session(let kind): session.sheet(kind) ?? AnyView(EmptyView())
                case .airplay: ShellAirPlaySheet()
                case .liveText: ShellLiveTextSheet(session: session)
                case .frameGen:
                    if let store = ShellFrameGenStore.running(session) { ShellFrameGenSheet(store: store) }
                case .upscale:
                    switch session.console {
                    case .nx: ShellSwitchUpscaleSheet()
                    case .x360: ShellX360UpscaleSheet()
                    case .xbox: ShellXboxUpscaleSheet()
                    default: session.upscaleSheet() ?? AnyView(ShellUpscaleSheet(console: session.console))
                    }
                }
            }
            .preferredColorScheme(.dark)
        }
    }

    private var header: some View {
        HStack(spacing: 12) {
            Image(uiImage: ShellTheme.compass).resizable().scaledToFit().frame(width: 40, height: 40)
                .shadow(color: ShellTheme.gold.opacity(0.35), radius: 8)
            VStack(alignment: .leading, spacing: 2) {
                Text("In pausa").font(.system(size: 13, weight: .semibold)).foregroundStyle(ShellTheme.gold)
                ShellMarqueeText(text: session.title.isEmpty ? ShellAppName.value : session.title, verbatim: true, font: ShellTheme.display(20),
                                 passes: 2, frameRate: 30)
                ShellBackendLabel(console: session.console)
#if NW_SIDELOAD_JIT
                ShellJITPauseLine(console: session.console)
#endif
                ShellShaderLine()
                HStack(spacing: 6) {
                    if let symbol = session.console.symbol { ShellSymbol(symbol).foregroundStyle(ShellTheme.gold).accessibilityHidden(true) }
                    Text(verbatim: session.pauseDetail.map { session.console.title + " · " + L($0) } ?? session.console.title)
                }
                .font(.system(size: 12, weight: .medium)).foregroundStyle(ShellTheme.muted)
                .accessibilityElement(children: .combine)
                .accessibilityIdentifier("nw.pause.console")
                if let note { Text(LocalizedStringKey(note)).font(.system(size: 12, weight: .medium)).foregroundStyle(ShellTheme.mint) }
            }
            .onAppear { ShellShaderActivity.shared.watch() }
            Spacer(minLength: 10)
            if landscape { ShellGoldButton(title: "Riprendi", symbol: "play.fill") { session.pauseMenuVisible = false }.frame(maxWidth: 200) }
        }
    }

    private var chips: [ShellSessionCapabilities] {
        [.quickSave, .quickLoad, .fastForward, .snapshot].filter { caps.contains($0) }
    }

    private var quickRow: some View {
        HStack(spacing: 8) {
            if caps.contains(.quickSave) {
                chip("Salva stato", "bookmark.fill") {
                    slotMode = .save
                }
                .shellTourTarget(.saveChip)
            }
            if caps.contains(.quickLoad) {
                chip("Carica stato", "bookmark.circle") {
                    slotMode = .load
                }
            }
            if caps.contains(.fastForward) {
                ShellFastForwardChip(session: session, landscape: landscape)
            }
            if caps.contains(.snapshot) {
                chip("Istantanea", "camera") {
                    working = true
                    session.snapshot { image in
                        working = false
                        note = ShellSnapshots.save(image, title: session.title) ? "Istantanea salvata in File › Screenshots." : "Istantanea non riuscita."
                    }
                }
            }
        }
        .disabled(working)
    }

    private var quit: some View {
        Group {
            if confirmQuit {
                HStack(spacing: 10) {
                    ShellOutlineButton(title: "Annulla", symbol: "arrow.uturn.backward") { confirmQuit = false }
                    ShellOutlineButton(title: "Esci senza salvare", symbol: "xmark", tint: ShellTheme.rose) { session.quit() }
                        .accessibilityIdentifier("nw.pause.quit.confirm")
                }
            } else {
                ShellOutlineButton(title: "Esci dal gioco", symbol: "xmark", tint: ShellTheme.rose) { confirmQuit = true }
                    .accessibilityIdentifier("nw.pause.quit")
            }
        }
    }

    private func chip(_ title: String, _ symbol: String, action: @escaping () -> Void) -> some View {
        Button(action: action) { ShellPauseChip(title: L(title), symbol: symbol, active: false, landscape: landscape) }.buttonStyle(.plain)
    }

    private func tile(_ title: String, _ symbol: String, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            HStack(spacing: 10) {
                Group {
                    if symbol == ShellFrameGenIcon.symbol { ShellFrameGenIcon() } else { Image(systemName: symbol) }
                }
                .foregroundStyle(ShellTheme.gold).frame(width: 22)
                Text(LocalizedStringKey(title)).lineLimit(Self.lineLimit(L(title))).minimumScaleFactor(0.85)
                    .fixedSize(horizontal: false, vertical: true)
                    .frame(maxWidth: .infinity, alignment: .leading)
            }
            .font(.system(size: 14, weight: .medium))
            .foregroundStyle(ShellTheme.ink)
            .frame(maxWidth: .infinity, minHeight: landscape ? 36 : 46, alignment: .leading)
            .padding(.horizontal, 12)
            .background(RoundedRectangle(cornerRadius: 16, style: .continuous).fill(ShellTheme.panel))
            .overlay(RoundedRectangle(cornerRadius: 16, style: .continuous).strokeBorder(ShellTheme.rim, lineWidth: 1))
        }
        .buttonStyle(.plain)
    }

    private func toggle(_ title: String, _ value: Binding<Bool>) -> some View {
        Toggle(isOn: value) {
            Text(LocalizedStringKey(title)).font(.system(size: 14, weight: .medium)).foregroundStyle(ShellTheme.muted)
                .lineLimit(Self.lineLimit(L(title))).minimumScaleFactor(0.7).fixedSize(horizontal: false, vertical: true)
        }
        .tint(ShellTheme.gold)
    }
}

private struct ShellPauseChip: View {
    let title: String, symbol: String
    let active: Bool, landscape: Bool
    var body: some View {
        VStack(spacing: 5) {
            Image(systemName: symbol).font(.system(size: 17, weight: .semibold))
            Text(verbatim: title).font(.system(size: 11, weight: .semibold)).lineLimit(ShellPauseView.lineLimit(title)).minimumScaleFactor(0.6)
                .multilineTextAlignment(.center).fixedSize(horizontal: false, vertical: true)
                .padding(.horizontal, 4)
        }
        .foregroundStyle(active ? ShellTheme.onGold : ShellTheme.ink)
        .frame(maxWidth: .infinity, minHeight: landscape ? 46 : 58)
        .background(RoundedRectangle(cornerRadius: 16, style: .continuous).fill(active ? ShellTheme.gold : ShellTheme.control))
        .overlay(RoundedRectangle(cornerRadius: 16, style: .continuous).strokeBorder(ShellTheme.rim, lineWidth: 1))
        .contentShape(Rectangle())
    }
}

private struct ShellFastForwardChip: View {
    let session: any ShellEmulatorSession
    let landscape: Bool
    @State private var fast = ShellFastForward.shared
    @GestureState private var pressing = false

    var body: some View {
        let chip = ShellPauseChip(title: L("Veloce ×%ld", ShellFastForward.speed(session)), symbol: "forward.fill", active: fast.armed || fast.peeking, landscape: landscape)
        Group {
            if ShellFastForwardOptions.pause == .toggle {
                Button { fast.toggleFromPause() } label: { chip }.buttonStyle(.plain).accessibilityAddTraits(fast.armed ? .isSelected : [])
            } else {
                chip
                    .gesture(DragGesture(minimumDistance: 0).updating($pressing) { _, state, _ in state = true })
                    .onChange(of: pressing) { _, now in now ? fast.peek(session) : fast.lift() }
                    .accessibilityElement(children: .combine)
                    .accessibilityAddTraits(.isButton)
                    .accessibilityHint("Tieni premuto per far correre il gioco; rilascia per tornare alla velocità normale.")
            }
        }
        .accessibilityIdentifier("nw.pause.fast")
    }
}

struct ShellDiscPicker: View {
    @Environment(\.dismiss) private var dismiss
    @State private var working = false
    private var discs: [NWPlayerGame] { NWPlayerLibrary.games().filter { $0.system == .ps2 } }

    var body: some View {
        NavigationStack {
            ShellForm { ForEach(discs) { disc in
                Button {
                    working = true
                    ARMSX2Bridge.changeDisc(toISO: disc.relativePath) { _ in DispatchQueue.main.async { working = false; dismiss() } }
                } label: { Text(disc.title) }
                .disabled(working)
            } }
            .navigationTitle("Cambia disco")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar { ToolbarItem(placement: .cancellationAction) { Button("Annulla") { dismiss() } } }
        }
    }
}
