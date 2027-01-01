// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_UNIFIED_COLLECTION
import SwiftUI
import UIKit

#if NW_EMUJI_RETRO
extension GameSystem {
    static var shellIncluded: [GameSystem] {
        allCases.filter { ShellConsole(rawValue: $0.rawValue)?.isIncluded == true }
    }
}

private struct ShellRetroSelection: Identifiable {
    let game: LibraryGame
    let resume: Bool
    var id: String { game.id }
}
#endif

extension NWUnifiedConsole {
    var shellListed: Bool {
#if NW_EMUJI_RETRO
        self == .n3ds || retro != nil
#else
        self == .n3ds
#endif
    }
}

extension NWUnifiedLibrary {
    static let shell = NWUnifiedLibrary()
}

@MainActor @Observable
final class ShellOtherPlayers {
    static let shared = ShellOtherPlayers()
#if NW_EMUJI_RETRO
    fileprivate var retro: ShellRetroSelection?
    var activeRetroGame: LibraryGame? { retro?.game }
    var retroIsPresented: Bool { retro != nil }
#endif
    var additional: NWAdditionalGame?

    func launch(_ game: NWUnifiedGame, resume: Bool = true) {
        let state = ShellState.shared
        if let url = game.additional?.url, ShellCompress.shared.isBusy(url) { state.message = L("Il gioco è in compressione: riprova al termine."); return }
        if ShellSessionExit.shared.later({ [weak self] in self?.launch(game, resume: resume) }) { return }
        if state.runningGame != nil || state.stopping {
            state.afterEndingPS2 { [weak self] in self?.launch(game, resume: resume) }
            return
        }
        do { try NWUnifiedLibrary.shell.markPlayed(game.id) }
        catch { state.message = error.localizedDescription; return }
#if NW_EMUJI_RETRO
        if let retro = game.retro {
            ShellLibraryMemory.played(game.id)
            let selection = ShellRetroSelection(game: retro, resume: resume)
            self.retro = selection
            return
        }
#endif
        if let additional = game.additional {
#if NW_EXPERIMENTAL_ENGINE_SLICES
            if additional.system == .n3ds {
                if ShellDecryptedOnly.n3ds(additional.url) == .encrypted { state.message = ShellDecryptedOnly.message; return }
                ShellLibraryMemory.played(game.id)
                self.additional = additional
                return
            }
#endif
            state.message = L("Questa console è ancora in sviluppo.")
        }
    }
}

private struct ShellOtherPlayersHost: ViewModifier {
    @State private var players = ShellOtherPlayers.shared
    func body(content: Content) -> some View {
        content
#if NW_EMUJI_RETRO
        .fullScreenCover(item: $players.retro, onDismiss: { NWUnifiedLibrary.shell.refresh() }) { item in
            let library = NWUnifiedLibrary.shell
            NWCollectionPlayer(game: item.game, rom: library.retro.storedURL(item.game), saves: library.retro.saveFolder(item.game), resume: item.resume) { players.retro = nil }
                .ignoresSafeArea().interactiveDismissDisabled()
        }
        .onChange(of: players.retro?.id) { _, id in ShellAmbient.shared.set("retro", active: id != nil) }
#if NW_TOOLS_DEV_IMPORT && targetEnvironment(simulator)
        .task {
            let args = ProcessInfo.processInfo.arguments
            if let index = args.firstIndex(of: "--nw-retro-import-fixtures"), args.indices.contains(index + 1) {
                let folder = URL(fileURLWithPath: args[index + 1], isDirectory: true)
                let urls = (try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil)) ?? []
                await NWUnifiedLibrary.shell.importFiles(urls, destination: .retro)
            }
            if let index = args.firstIndex(of: "--nw-unified-smoke-game"), args.indices.contains(index + 1),
               let game = NWUnifiedLibrary.shell.games.first(where: { $0.id == args[index + 1] && ($0.retro != nil || $0.additional != nil) }) {
                players.launch(game, resume: args.contains("--nw-unified-smoke-resume"))
            }
        }
#endif
#endif
#if NW_EXPERIMENTAL_ENGINE_SLICES
        .fullScreenCover(item: $players.additional, onDismiss: { NWUnifiedLibrary.shell.refresh() }) { game in
            NW3DSPlayer(game: game) { players.additional = nil }
                .ignoresSafeArea().persistentSystemOverlays(.hidden).interactiveDismissDisabled()
        }
#endif
        .onChange(of: players.additional?.id) { _, id in ShellAmbient.shared.set("3ds", active: id != nil) }
    }
}

extension View {
    func shellOtherPlayers() -> some View { modifier(ShellOtherPlayersHost()) }
}

#endif


#if NW_EMUJI_RETRO
struct ShellRetroOptionsView: View {
    let system: GameSystem
    @State private var store: ShellRetroLookStore
    @State private var picture: UIImage?

    init(system: GameSystem, game: LibraryGame? = nil, picture: UIImage? = nil) {
        self.system = system
        _store = State(initialValue: ShellRetroLookStore(system: system, game: game))
        _picture = State(initialValue: picture)
    }
    var body: some View {
        ShellForm {
            ShellRetroImageSections(store: store, picture: picture)
            if system == .nds { ShellNDSScreensSection() }
            if system.isComputer { ShellComputerLinks(system: system, game: store.game) }
            if let console = ShellConsole(rawValue: system.rawValue) {
                Section("Comandi") {
                    NavigationLink { ShellConsoleControllerSettings(console: console, game: store.game) } label: {
                        Label("Comandi sullo schermo e controller", systemImage: "gamecontroller")
                    }
                    .accessibilityIdentifier("nw.retro.controls")
                }
            }
        }
        .onAppear { if picture == nil { picture = ShellRetroLookStore.lastPicture(system, game: store.game) } }
    }
}

struct ShellRetroMappingSection: View {
    let system: GameSystem
    @State private var profile: PlayHardwareProfile

    init(system: GameSystem) {
        self.system = system
        _profile = State(initialValue: PlayHardwareProfile.load(system))
    }
    var body: some View {
        Section {
            ForEach(PlayHardwareAction.actions(for: system)) { action in
                ShellPicker(selection: Binding(get: { profile.button(for: action) }, set: { profile.bindings[action.id] = $0.rawValue; save() })) {
                    ForEach(PlayHardwareButton.allCases) { Text(LocalizedStringKey($0.title)).tag($0) }
                } label: { Text(LocalizedStringKey(action.title)) }
                .accessibilityIdentifier("play.hardware.map." + action.id)
            }
            Toggle("Stick sinistro come pad", isOn: Binding(get: { profile.stickAsDpad }, set: { profile.stickAsDpad = $0; save() }))
            ShellSliderRow("Zona morta", value: "\(Int((profile.deadzone * 100).rounded()))%",
                           position: Binding(get: { Double(profile.deadzone) }, set: { profile.deadzone = Float($0); save() }), in: 0.15...0.8, step: 0.05)
            Button("Ripristina la mappatura predefinita", role: .destructive) { profile = PlayHardwareProfile(); save() }
                .accessibilityIdentifier("play.hardware.reset")
        } header: { Text("Controller fisico") } footer: {
            ShellFootnote("Con un controller collegato i comandi a schermo si nascondono da soli.")
        }
    }
    private func save() {
        profile.save(system)
        NotificationCenter.default.post(name: .playHardwareMappingChanged, object: nil)
    }
}

struct ShellNDSScreensSection: View {
    @AppStorage("nw.play.nds.layout") private var layout = "auto"
    @AppStorage("nw.play.nds.swap") private var swap = false
    var body: some View {
        Section {
            ShellPicker("Disposizione", selection: $layout) {
                Text("Automatica").tag("auto"); Text("Sovrapposti").tag("stacked"); Text("Affiancati").tag("side")
            }
            Toggle("Scambia gli schermi", isOn: $swap)
        } header: { Text("Disposizione degli schermi") } footer: {
            ShellFootnote("Il touch segue sempre lo schermo inferiore della console, anche quando lo sposti. In orizzontale la disposizione automatica ingrandisce uno dei due schermi e tiene l'altro accanto, con i comandi trasparenti sopra l'immagine. Affiancati: due schermi uguali con i comandi sotto.")
        }
    }
}
#endif
