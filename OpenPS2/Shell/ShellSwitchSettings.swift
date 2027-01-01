// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI

private func T(_ key: String) -> Text { Text(LocalizedStringKey(key), tableName: "Switch") }

struct ShellSwitchPrefs {
    let game: String?

    private static let names = ["resolutionScale", "docked", "asyncShaders", "gpuHigh", "audioStretch", "padMapping",
                                "frameGen", "upscale", "presentFilter", "restInWaits", "screenFit", "directPresent", "copyLoops",
                                "language"]
    private static var store: UserDefaults { .standard }

    static func globalKey(_ name: String) -> String { "nx." + name }
    static func gameKey(_ game: String, _ name: String) -> String { "nx.game." + game + "." + name }
    private static func profileKey(_ game: String) -> String { "nx.game." + game + ".profile" }

    var hasProfile: Bool { game.map { Self.store.bool(forKey: Self.profileKey($0)) } ?? false }

    private func object(_ name: String) -> Any? {
        if let game, hasProfile, let value = Self.store.object(forKey: Self.gameKey(game, name)) { return value }
        return Self.store.object(forKey: Self.globalKey(name))
    }
    private func set(_ name: String, _ value: Any) {
        guard let game else { Self.store.set(value, forKey: Self.globalKey(name)); return }
        if !hasProfile {
            for other in Self.names {
                if let global = Self.store.object(forKey: Self.globalKey(other)) { Self.store.set(global, forKey: Self.gameKey(game, other)) }
            }
            Self.store.set(true, forKey: Self.profileKey(game))
        }
        Self.store.set(value, forKey: Self.gameKey(game, name))
    }

    static func moveProfile(from old: String, to new: String) {
        guard old != new, store.bool(forKey: profileKey(old)) else { return }
        for name in names {
            if let value = store.object(forKey: gameKey(old, name)) { store.set(value, forKey: gameKey(new, name)) }
            store.removeObject(forKey: gameKey(old, name))
        }
        store.set(true, forKey: profileKey(new))
        store.removeObject(forKey: profileKey(old))
    }

    func useGlobal() {
        guard let game else { return }
        for name in Self.names { Self.store.removeObject(forKey: Self.gameKey(game, name)) }
        Self.store.removeObject(forKey: Self.profileKey(game))
    }

    var resolutionScale: Double {
        get { let v = object("resolutionScale") as? Double ?? 0; return v > 0 ? v : 1.0 }
        nonmutating set { set("resolutionScale", newValue) }
    }
    var docked: Bool {
        get { object("docked") as? Bool ?? false }
        nonmutating set { set("docked", newValue) }
    }
    var asyncShaders: Bool {
        get { false }
        nonmutating set { set("asyncShaders", newValue) }
    }
    var gpuHigh: Bool {
        get { object("gpuHigh") as? Bool ?? false }
        nonmutating set { set("gpuHigh", newValue) }
    }
    var audioStretch: Bool {
        get { object("audioStretch") as? Bool ?? true }
        nonmutating set { set("audioStretch", newValue) }
    }
    var restInWaits: Bool {
        get { object("restInWaits") as? Bool ?? true }
        nonmutating set { set("restInWaits", newValue) }
    }
    var directPresent: Bool {
        get { object("directPresent") as? Bool ?? true }
        nonmutating set { set("directPresent", newValue) }
    }
    var copyLoops: Bool {
        get { object("copyLoops") as? Bool ?? true }
        nonmutating set { set("copyLoops", newValue) }
    }
    static let languages = [(-1, "Automatica"), (0, "Giapponese"), (1, "Inglese"), (2, "Francese"), (3, "Tedesco"),
                            (4, "Italiano"), (5, "Spagnolo"), (7, "Coreano"), (16, "Cinese tradizionale"),
                            (15, "Cinese semplificato"), (9, "Portoghese"), (8, "Olandese"), (10, "Russo")]
    var language: Int {
        get {
            let value = object("language") as? Int ?? -1
            return Self.languages.contains { $0.0 == value } ? value : -1
        }
        nonmutating set { set("language", newValue) }
    }
    var consoleLanguage: Int32 { language >= 0 ? Int32(language) : ShellSwitchHost.guestLanguage }
    var fusedPairs: Bool {
        let own = game.flatMap { Self.store.object(forKey: Self.gameKey($0, "fusedPairs")) as? Bool }
        return own ?? (Self.store.object(forKey: Self.globalKey("fusedPairs")) as? Bool) ?? true
    }
    var pacedWaits: Bool {
        let own = game.flatMap { Self.store.object(forKey: Self.gameKey($0, "pacedWaits")) as? Bool }
        return own ?? (Self.store.object(forKey: Self.globalKey("pacedWaits")) as? Bool) ?? true
    }
    var timedWaitStores: Bool {
        let own = game.flatMap { Self.store.object(forKey: Self.gameKey($0, "timedWaitStores")) as? Bool }
        return own ?? (Self.store.object(forKey: Self.globalKey("timedWaitStores")) as? Bool) ?? true
    }
    var waitTurnsChained: Bool {
        let own = game.flatMap { Self.store.object(forKey: Self.gameKey($0, "waitTurnsChained")) as? Bool }
        return own ?? (Self.store.object(forKey: Self.globalKey("waitTurnsChained")) as? Bool) ?? true
    }
    var waitSnapshotsExact: Bool {
        let own = game.flatMap { Self.store.object(forKey: Self.gameKey($0, "waitSnapshotsExact")) as? Bool }
        return own ?? (Self.store.object(forKey: Self.globalKey("waitSnapshotsExact")) as? Bool) ?? true
    }
    var watchedReadsDirect: Bool {
        let own = game.flatMap { Self.store.object(forKey: Self.gameKey($0, "watchedReadsDirect")) as? Bool }
        return own ?? (Self.store.object(forKey: Self.globalKey("watchedReadsDirect")) as? Bool) ?? true
    }
    var floatLoops: Bool {
        let own = game.flatMap { Self.store.object(forKey: Self.gameKey($0, "floatLoops")) as? Bool }
        return own ?? (Self.store.object(forKey: Self.globalKey("floatLoops")) as? Bool) ?? true
    }
    var versionedUploads: Bool {
        let own = game.flatMap { Self.store.object(forKey: Self.gameKey($0, "versionedUploads")) as? Bool }
        return own ?? (Self.store.object(forKey: Self.globalKey("versionedUploads")) as? Bool) ?? true
    }
    var deferredFlushes: Bool {
        let own = game.flatMap { Self.store.object(forKey: Self.gameKey($0, "deferredFlushes")) as? Bool }
        return own ?? (Self.store.object(forKey: Self.globalKey("deferredFlushes")) as? Bool) ?? true
    }
    var shortSleeps: Bool {
        let own = game.flatMap { Self.store.object(forKey: Self.gameKey($0, "shortSleeps")) as? Bool }
        return own ?? (Self.store.object(forKey: Self.globalKey("shortSleeps")) as? Bool) ?? true
    }
    var blockSamples: Bool {
        let own = game.flatMap { Self.store.object(forKey: Self.gameKey($0, "blockSamples")) as? Bool }
        return own ?? (Self.store.object(forKey: Self.globalKey("blockSamples")) as? Bool) ?? false
    }
    var presentFilter: Int {
        get { object("presentFilter") as? Int ?? Int(NXC_FILTER_SMOOTH) }
        nonmutating set { set("presentFilter", newValue) }
    }
    var frameGen: Int {
        get { object("frameGen") as? Int ?? 0 }
        nonmutating set { set("frameGen", newValue) }
    }
    var upscale: Int {
        get { object("upscale") as? Int ?? 0 }
        nonmutating set { set("upscale", newValue) }
    }
    var drawnScale: Double {
        let chosen = resolutionScale
        switch ShellUpscaleMode(rawValue: upscale) ?? .off {
        case .off: return chosen
        default: return max(min(chosen, 0.75), [1.5, 1.0, 0.75, 0.5].first { $0 < chosen } ?? 0.5)
        }
    }
    var screenFit: Bool {
        get { object("screenFit") as? Bool ?? false }
        nonmutating set { set("screenFit", newValue) }
    }
    var fitShare: Float { screenFit ? (upscale == 0 ? 1 : 0.8) : 0 }
    var appliedFilter: Int { upscale == 0 ? presentFilter : Int(NXC_FILTER_SMOOTH) }
    var upscaleKey: String {
        if let game, hasProfile { return Self.gameKey(game, "upscale") }
        return Self.globalKey("upscale")
    }

    var padMapping: String {
        get { object("padMapping") as? String ?? "positions" }
        nonmutating set { set("padMapping", newValue) }
    }
}

struct ShellSwitchSettingsView: View {
    var game: String? = nil
    var gameTitle: String = ""
    var inGame = false
    @State private var gameScope = false
    @State private var revision = 0
    @State private var reading = ""
    private let timer = Timer.publish(every: 1, on: .main, in: .common).autoconnect()

    private var prefs: ShellSwitchPrefs { ShellSwitchPrefs(game: gameScope ? game : nil) }
    private func binding<V>(_ path: ReferenceWritableKeyPath<ShellSwitchPrefsBox, V>) -> Binding<V> {
        let box = ShellSwitchPrefsBox(prefs: prefs)
        return Binding(get: { _ = revision; return box[keyPath: path] }, set: {
            box[keyPath: path] = $0
            revision += 1
            ShellSwitchHost.applyLiveSettings()
        })
    }

    var body: some View {
        ShellForm {
            if let game {
                Section {
                    Picker(selection: $gameScope) {
                        T("Globale").tag(false)
                        Text(verbatim: gameTitle.isEmpty ? game : gameTitle).tag(true)
                    } label: { T("Ambito") }
                    .pickerStyle(.segmented)
                    (gameScope ? T("Le modifiche creano un profilo completo per questo gioco.")
                               : T("Le impostazioni globali valgono per i giochi senza un profilo dedicato."))
                        .font(.caption).foregroundStyle(ShellPage.secondary)
                    if gameScope, ShellSwitchPrefs(game: game).hasProfile {
                        Button(role: .destructive) {
                            ShellSwitchPrefs(game: game).useGlobal(); revision += 1; ShellSwitchHost.applyLiveSettings()
                        } label: { T("Usa impostazioni globali") }
                    }
                }
                .id(revision)
            }
            Section {
                ShellPicker(selection: binding(\.resolutionScale)) {
                    T("Ridotta (0,5×)").tag(0.5); T("Bilanciata (0,75×)").tag(0.75); Text("Originale (1×)").tag(1.0)
                    T("Alta (1,5×)").tag(1.5); T("Molto alta (2×)").tag(2.0)
                } label: { Text("Risoluzione del gioco") }
                let _ = revision
                if ShellSwitchPrefsBox(prefs: prefs).resolutionScale > 1.0 {
                    ShellNote(.caution, text: Text("Sopra 1× il dispositivo scalda di più, la batteria dura meno e un gioco pesante può rallentare."))
                }
                if inGame { ShellSwitchResolutionNotice(revision: revision) }
                if ShellSwitchHost.setScreenFit != nil {
                    ShellToggleRow("Disegna solo ciò che si vede", caption: "Quando l’immagine sullo schermo è piccola, per esempio in verticale, il gioco disegna meno pixel, perché gli altri non si vedrebbero. Il dispositivo lavora e scalda meno. Quando ruoti lo schermo il gioco può fermarsi per un attimo. Se noti difetti nell’immagine, spegnilo.", isOn: binding(\.screenFit))
                }
                Toggle(isOn: binding(\.docked)) { T("Modalità TV") }
                ShellPicker(selection: binding(\.gpuHigh)) {
                    T("Normale").tag(false); T("Alta").tag(true)
                } label: { T("Precisione grafica") }
                ShellPicker(selection: binding(\.presentFilter)) {
                    T("Morbido").tag(Int(NXC_FILTER_SMOOTH)); T("Nitido").tag(Int(NXC_FILTER_SHARP))
                    T("Molto nitido").tag(Int(NXC_FILTER_SHARPEST))
                } label: { T("Filtro schermo") }
                .disabled(ShellSwitchPrefsBox(prefs: prefs).upscaling)
            } header: { T("Grafica") } footer: { ShellFootnote(text: NXL("Più la risoluzione è alta, più l’immagine è nitida, ma il dispositivo lavora, scalda e consuma di più. 1× è l’immagine della console originale. Sotto 1× un gioco pesante può andare più veloce. In modalità TV il gioco disegna più dettagli, come sulla console collegata alla TV, e il dispositivo scalda di più. La precisione alta mostra meglio alcuni effetti, ma fa lavorare di più il dispositivo.") + "\n" + L("Il filtro schermo decide se l’immagine appare più morbida o più netta, senza cambiare la velocità del gioco. Provali e tieni quello che ti piace di più. Quando Emuji-Upscale è attivo, il filtro non viene usato.")) }
            Section {
                ShellSwitchUpscaleRows(prefs: prefs) { revision += 1 }
                ShellFrameGenRows(store: ShellSwitchHost.frameGenStore(prefs: prefs))
            } header: { Text("Immagine e fluidità") } footer: { ShellFootnote(text: NXL("Emuji-FrameGen ed Emuji-Upscale si applicano subito.")) }
            .id("emuji-\(gameScope)-\(revision)")
            Section {
                Toggle(isOn: binding(\.restInWaits)) { T("Riposo durante le attese") }
            } header: { T("Calore e batteria") } footer: { ShellFootnote(text: NXL("Quando un gioco aspetta il fotogramma successivo, il processore riposa e il telefono scalda meno. Di rado un fotogramma può arrivare un attimo in ritardo. Vale dal prossimo avvio del gioco.")) }
            Section {
                Toggle(isOn: binding(\.directPresent)) { T("Immagine diretta allo schermo") }
            } footer: { ShellFootnote(text: NXL("Ogni fotogramma arriva allo schermo con meno copie: l’immagine è la stessa e la GPU lavora meno. Vale subito. Se l’immagine scatta, disattivala.")) }
            Section {
                Toggle(isOn: binding(\.copyLoops)) { T("Copie di memoria più rapide") }
            } footer: { ShellFootnote(text: NXL("Nelle scene in cui il gioco sposta molti dati il processore lavora meno. Vale dal prossimo avvio del gioco. Se un gioco si comporta in modo insolito, disattivala.")) }
            Section {
                Toggle(isOn: binding(\.audioStretch)) { T("Rallenta l'audio invece di interromperlo") }
            } header: { T("Audio") } footer: { ShellFootnote(text: NXL("Quando il gioco non tiene il passo, l'audio rallenta senza cambiare tono invece di spezzarsi.")) }
            if !reading.isEmpty {
                Section {
                    ShellInfoRow { Text(verbatim: reading).monospacedDigit().foregroundStyle(ShellPage.secondary) } label: { Text("Velocità del gioco adesso") }
                } header: { T("Velocità") } footer: { ShellFootnote(text: NXL("Le modifiche valgono subito anche per il gioco in corso.")) }
            }
            Section {
                ShellPicker(selection: binding(\.language)) {
                    ForEach(ShellSwitchPrefs.languages, id: \.0) { item in T(item.1).tag(item.0) }
                } label: { T("Lingua della console") }
            } header: { T("Console") } footer: { ShellFootnote(text: NXL("Lingua che la console comunica al gioco. Automatica usa la lingua dell’app. Se il gioco non ha la lingua scelta, ne mostra un’altra. Vale dal prossimo avvio del gioco.")) }
            Section {
                NavigationLink { ShellConsoleControllerSettings(console: .nx) } label: {
                    Label { T("Comandi a schermo") } icon: { Image(systemName: "gamecontroller") }
                }
                ShellPicker(selection: binding(\.padMapping)) {
                    T("Per posizione (B in basso)").tag("positions"); T("Per lettere (A=A, B=B…)").tag("letters")
                } label: { T("Controller fisico") }
            } header: { T("Comandi") } footer: { ShellFootnote(text: NXL("Il tasto Menu del controller è +, il tasto Opzioni è −.")) }
            if !inGame {
                Section {
                    NavigationLink { ShellSaveExportView() } label: { Label("Esporta salvataggi", systemImage: "square.and.arrow.up") }
                        .accessibilityIdentifier("nw.nx.saves-export")
                    NavigationLink { ShellSaveImportView() } label: { Label("Importa salvataggi", systemImage: "square.and.arrow.down") }
                        .accessibilityIdentifier("nw.nx.saves-import")
                } header: { T("Salvataggi") } footer: { ShellFootnote(text: NXL("Il backup raccoglie in un unico file i salvataggi di tutte le console. All'importazione i salvataggi della Switch vanno al profilo di questo dispositivo.")) }
                Section {
                    ShellInfoRow { Text(verbatim: "Games/Switch") } label: { T("Cartella dei giochi") }
                } footer: { ShellFootnote(text: NXL("Soltanto software non cifrato, in un unico file .nup per gioco (aggiornamenti inclusi). I salvataggi restano nei dati dell'app.")) }
            }
        }
        .shellForm()
        .navigationTitle("Nintendo Switch")
        .onReceive(timer) { _ in refreshReading() }
        .onAppear {
            if let game { gameScope = ShellSwitchPrefs(game: game).hasProfile }
            refreshReading()
        }
    }

    private func refreshReading() {
        guard ShellSwitchSession.current != nil else { reading = ""; return }
        var stats = nxc_stats()
        guard nxc_get_stats(&stats) == Int32(NXC_OK), stats.fps.isFinite, stats.fps > 0 else { reading = ""; return }
        reading = "\(Int(stats.fps.rounded())) FPS · \(Int((stats.speed * 100).rounded()))%"
    }
}

final class ShellSwitchPrefsBox {
    let prefs: ShellSwitchPrefs
    init(prefs: ShellSwitchPrefs) { self.prefs = prefs }
    var resolutionScale: Double { get { prefs.resolutionScale } set { prefs.resolutionScale = newValue } }
    var docked: Bool { get { prefs.docked } set { prefs.docked = newValue } }
    var asyncShaders: Bool { get { prefs.asyncShaders } set { prefs.asyncShaders = newValue } }
    var gpuHigh: Bool { get { prefs.gpuHigh } set { prefs.gpuHigh = newValue } }
    var audioStretch: Bool { get { prefs.audioStretch } set { prefs.audioStretch = newValue } }
    var restInWaits: Bool { get { prefs.restInWaits } set { prefs.restInWaits = newValue } }
    var directPresent: Bool { get { prefs.directPresent } set { prefs.directPresent = newValue } }
    var copyLoops: Bool { get { prefs.copyLoops } set { prefs.copyLoops = newValue } }
    var screenFit: Bool { get { prefs.screenFit } set { prefs.screenFit = newValue } }
    var upscaling: Bool { prefs.upscale != 0 }
    var presentFilter: Int { get { prefs.presentFilter } set { prefs.presentFilter = newValue } }
    var padMapping: String { get { prefs.padMapping } set { prefs.padMapping = newValue } }
    var language: Int { get { prefs.language } set { prefs.language = newValue } }
}

struct ShellSwitchUpscaleRows: View {
    let prefs: ShellSwitchPrefs
    var changed: () -> Void = {}
    @State private var mode: ShellUpscaleMode = .off

    private static let modes: [ShellUpscaleMode] = [.off, .quality]

    private func label(_ mode: ShellUpscaleMode) -> LocalizedStringKey {
        switch mode {
        case .quality: "Qualità"
        default: "Spento"
        }
    }

    var body: some View {
        ShellPicker(selection: Binding(get: { mode }, set: {
            mode = $0
            ShellSwitchHost.setUpscale($0, for: prefs)
            changed()
        })) {
            ForEach(Self.modes) { Text(label($0)).tag($0) }
        } label: {
            Label { Text(verbatim: "Emuji-Upscale") } icon: { Image(systemName: "arrow.up.left.and.arrow.down.right") }
        } note: {
            let share = ShellUpscaleSaving.share(drawn: prefs.drawnScale, chosen: prefs.resolutionScale)
            if mode == .off || share >= 0.01 { ShellCaption(ShellUpscaleRows.caption(mode)) }
            if mode != .off {
                if share < 0.01, prefs.resolutionScale > 0.5 {
                    ShellCaption("Con questa risoluzione Qualità rende solo più nitida l’immagine.")
                } else {
                    ShellCaption(ShellUpscaleSaving.text(low: share, high: share).fontWeight(.medium))
                }
            }
        }
        .accessibilityIdentifier("nw.upscale.mode")
        .padding(.vertical, 2)
        .onAppear {
            let stored = ShellUpscaleMode(rawValue: prefs.upscale) ?? .off
            mode = Self.modes.contains(stored) ? stored : .quality
        }
    }
}

struct ShellSwitchResolutionNotice: View {
    let revision: Int

    var body: some View {
        if ShellSwitchHost.resolutionPending {
            VStack(alignment: .leading, spacing: 8) {
                Label { T("La nuova risoluzione vale dal prossimo avvio del gioco.") } icon: { Image(systemName: "clock.arrow.circlepath") }
                    .font(.footnote).foregroundStyle(ShellPage.secondary)
                Button { ShellSwitchHost.restartRunningGame() } label: {
                    Label { T("Riavvia ora") } icon: { Image(systemName: "arrow.counterclockwise") }
                }
                .accessibilityIdentifier("nw.nx.restart-now")
            }
            .padding(.vertical, 2)
        }
    }
}

struct ShellSwitchUpscaleSheet: View {
    @State private var revision = 0

    var body: some View {
        ShellSheetFrame(title: "Emuji-Upscale") {
            ShellForm {
                Section {
                    ShellSwitchUpscaleRows(prefs: ShellSwitchHost.runningPrefs(scope: true)) {
                        revision += 1
                    }
                    ShellSwitchResolutionNotice(revision: revision)
                } footer: { ShellFootnote(text: NXL("Emuji-FrameGen ed Emuji-Upscale si applicano subito.")) }
            }
        }
    }
}
