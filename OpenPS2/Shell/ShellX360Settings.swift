// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI

struct ShellX360Prefs {
    let game: String?
    private let store: UserDefaults

    init(game: String? = nil, store: UserDefaults = .standard) {
        self.game = game?.isEmpty == false ? game : nil
        self.store = store
    }

    static let languages = [(0, "Automatica"), (2, "Giapponese"), (1, "Inglese"), (4, "Francese"), (3, "Tedesco"),
                            (6, "Italiano"), (5, "Spagnolo"), (7, "Coreano"), (8, "Cinese tradizionale"),
                            (10, "Cinese semplificato"), (9, "Portoghese"), (11, "Polacco"), (12, "Russo")]

    private enum Field: String, CaseIterable {
        case resolutionScale, frameGen, upscale, upscaleLevel, presentFilter, screenFit, language, profileName, swapFaces

        var initial: Any {
            switch self {
            case .resolutionScale: return 1
            case .language: return 0
            case .upscaleLevel: return 1
            case .frameGen, .upscale, .presentFilter: return 0
            case .screenFit, .swapFaces: return false
            case .profileName: return "Player"
            }
        }
    }

    enum ScaleUpgrade { case resetOnce, clampPhone }
    static let scaleUpgrade: ScaleUpgrade = .resetOnce
    static let scaleUpgradeKey = "x360.drawScaleApplied"
    static let scaleUpgradeDone: Bool = {
        let store = UserDefaults.standard
        guard scaleUpgrade == .resetOnce, !store.bool(forKey: scaleUpgradeKey) else { return true }
        for key in store.dictionaryRepresentation().keys
        where key.hasPrefix("x360.") && key.hasSuffix(".resolutionScale") {
            store.set(1, forKey: key)
        }
        store.set(true, forKey: scaleUpgradeKey)
        return true
    }()

    static func globalKey(_ name: String) -> String { "x360." + name }
    static func gameKey(_ game: String, _ name: String) -> String { "x360.game." + game + "." + name }
    var hasProfile: Bool { game.map { store.bool(forKey: Self.gameKey($0, "profile")) } ?? false }

    private func read(_ field: Field) -> Any {
        let folder = hasProfile ? game : nil
        func value(_ name: String) -> Any? {
            let key = folder.map { Self.gameKey($0, name) } ?? Self.globalKey(name)
            return store.object(forKey: key)
        }
        if field == .swapFaces {
            return value("swapFaces") ?? value("swapButtons") ?? field.initial
        }
        if field == .upscale || field == .upscaleLevel {
            let raw = value("upscale") as? Int ?? 0
            if field == .upscale { return raw == 1 || raw == 3 ? 1 : 0 }
            if raw == 3 { return 3 }
        }
        return value(field.rawValue) ?? field.initial
    }

    private func write(_ field: Field, _ value: Any) {
        guard let game else {
            store.set(value, forKey: Self.globalKey(field.rawValue))
            return
        }
        if !hasProfile {
            for other in Field.allCases where other != field {
                store.set(read(other), forKey: Self.gameKey(game, other.rawValue))
            }
        }
        store.set(value, forKey: Self.gameKey(game, field.rawValue))
        if !hasProfile { store.set(true, forKey: Self.gameKey(game, "profile")) }
    }

    func useGlobal() {
        guard let game else { return }
        store.removeObject(forKey: Self.gameKey(game, "profile"))
        store.removeObject(forKey: Self.gameKey(game, "swapButtons"))
        for field in Field.allCases { store.removeObject(forKey: Self.gameKey(game, field.rawValue)) }
    }

    private func number(_ field: Field, _ allowed: [Int]) -> Int {
        guard let n = read(field) as? Int, allowed.contains(n) else { return field.initial as? Int ?? 0 }
        return n
    }

    var resolutionScale: Int {
        get { _ = Self.scaleUpgradeDone; return number(.resolutionScale, [1, 2, 3]) }
        nonmutating set { if (1...3).contains(newValue) { write(.resolutionScale, newValue) } }
    }
    var frameGen: Int {
        get { number(.frameGen, [0, 1, 2, 3]) }
        nonmutating set { if (0...3).contains(newValue) { write(.frameGen, newValue) } }
    }
    var activeFrameGen: Int { frameGen == 3 ? 0 : frameGen }

    var upscale: Int {
        get { number(.upscale, [0, 1]) }
        nonmutating set { if (0...1).contains(newValue) { write(.upscale, newValue) } }
    }
    var upscaleLevel: Int { number(.upscaleLevel, [1, 3]) }
    var upscaleMode: Int {
        get { upscale == 0 ? 0 : upscaleLevel }
        nonmutating set {
            guard [0, 1, 3].contains(newValue) else { return }
            if newValue != 0 { write(.upscaleLevel, newValue) }
            upscale = newValue == 0 ? 0 : 1
        }
    }
    var presentFilter: Int {
        get { number(.presentFilter, [0, 1, 2]) }
        nonmutating set { if (0...2).contains(newValue) { write(.presentFilter, newValue) } }
    }
    var screenFit: Bool {
        get { read(.screenFit) as? Bool ?? false }
        nonmutating set { write(.screenFit, newValue) }
    }
    var language: Int {
        get { number(.language, Self.languages.map { $0.0 }) }
        nonmutating set { if Self.languages.contains(where: { $0.0 == newValue }) { write(.language, newValue) } }
    }
    var consoleLanguage: Int32 {
        let code = language
        return code == 0 ? ShellX360Host.appLanguage : Int32(code)
    }
    var swapFaces: Bool {
        get { read(.swapFaces) as? Bool ?? false }
        nonmutating set { write(.swapFaces, newValue) }
    }
    var frameHold: Bool {
        let own = game.flatMap { store.object(forKey: Self.gameKey($0, "frameHold")) as? Bool }
        return own ?? (store.object(forKey: Self.globalKey("frameHold")) as? Bool) ?? true
    }
    var quickPollWaits: Bool {
        let own = game.flatMap { store.object(forKey: Self.gameKey($0, "quickPollWaits")) as? Bool }
        return own ?? (store.object(forKey: Self.globalKey("quickPollWaits")) as? Bool) ?? true
    }
    var saveStates: Bool { (store.object(forKey: Self.globalKey("saveStates")) as? Bool) ?? true }

    static func editableName(_ value: String) -> String {
        String(value.lazy.filter { character in
            guard let byte = character.asciiValue else { return false }
            return (32...126).contains(byte)
        }.prefix(15))
    }

    private static func savedName(_ value: String) -> String {
        let name = editableName(value).trimmingCharacters(in: .whitespaces)
        return name.isEmpty ? "Player" : name
    }

    var profileName: String {
        get { Self.savedName(read(.profileName) as? String ?? "") }
        nonmutating set { write(.profileName, Self.savedName(newValue)) }
    }
}

private func x360Text(_ key: String) -> Text { Text(LocalizedStringKey(key), tableName: "X360") }

struct ShellX360SettingsView: View {
    var game: String? = nil
    var gameTitle = ""
    var runningScale: Int32 = 0
    var applyUpscale: ((Int) -> Int32)? = nil
    @State private var gameScope = false
    @State private var revision = 0
    @State private var draft: String?
    @FocusState private var editingName: Bool

    private var prefs: ShellX360Prefs { ShellX360Prefs(game: gameScope ? game : nil) }

    private func binding<Value>(_ path: WritableKeyPath<ShellX360Prefs, Value>) -> Binding<Value> {
        var target = prefs
        return Binding(get: { _ = revision; return target[keyPath: path] }, set: {
            target[keyPath: path] = $0
            revision += 1
        })
    }

    private var scope: some View {
        Section {
            Picker(selection: $gameScope) {
                x360Text("Globale").tag(false)
                x360Text("Questo gioco").tag(true)
            } label: { x360Text("Ambito") }
            .pickerStyle(.segmented)
            if gameScope && prefs.hasProfile {
                Button(role: .destructive) {
                    prefs.useGlobal()
                    gameScope = false
                    revision += 1
                } label: { x360Text("Usa impostazioni globali") }
            }
        } header: {
            if !gameTitle.isEmpty { Text(verbatim: gameTitle).textCase(nil) }
        } footer: {
            x360Text(gameScope ? "Le modifiche creano un profilo completo per questo gioco." :
                        "Le impostazioni globali valgono per i giochi senza un profilo dedicato.")
                .shellFootnote()
        }
    }

    private var graphics: some View {
        Section {
            ShellPicker(selection: binding(\.resolutionScale)) {
                Text(verbatim: "1× (720p)").tag(1)
                Text(verbatim: "2×").tag(2)
                Text(verbatim: "3×").tag(3)
            } label: { x360Text("Risoluzione interna") } note: {
                if runningScale > 0, ShellX360Host.drawnScale(ShellX360Prefs(game: game)) != runningScale {
                    ShellCaption(x360Text("La nuova risoluzione si vedrà dal prossimo avvio del gioco."))
                }
            }
        } header: { x360Text("Grafica") } footer: {
            x360Text("Risoluzione con cui il gioco viene disegnato: più alta è più nitida, ma scalda di più.").shellFootnote()
        }
    }

    private var motion: some View {
        let target = prefs
        let live = gameScope || !ShellX360Prefs(game: game).hasProfile
        return Section {
            ShellX360UpscaleRows(prefs: target, apply: live ? applyUpscale : nil) { revision += 1 }
                .id(gameScope ? game : nil)
            if ShellX360Host.frameGenAvailable {
                ShellFrameGenRows(store: ShellFrameGenStore(
                    read: { ShellFrameGenMode(rawValue: target.activeFrameGen) ?? .off },
                    write: { target.frameGen = $0.rawValue; revision += 1 },
                    offersSaver: false))
                    .id(gameScope ? game : nil)
            }
            ShellFastForwardRow(game: game.map(ShellX360Session.fastForwardKey))
        } header: { x360Text("Immagine e fluidità") }
    }

    @ViewBuilder private var console: some View {
        Section {
            ShellPicker(selection: binding(\.language)) {
                ForEach(ShellX360Prefs.languages, id: \.0) { item in
                    x360Text(item.1).tag(item.0)
                }
            } label: { x360Text("Lingua della console") }
            VStack(alignment: .leading, spacing: 3) {
                ShellFieldRow(x360Text("Nome del profilo della console")) {
                    TextField(String("Player"), text: Binding(get: { draft ?? prefs.profileName }, set: {
                        let clean = ShellX360Prefs.editableName($0)
                        draft = clean
                        prefs.profileName = clean
                        revision += 1
                    }))
                    .focused($editingName)
                    .textInputAutocapitalization(.never)
                    .autocorrectionDisabled()
                    .keyboardType(.asciiCapable)
                    .accessibilityIdentifier("nw.x360.profileName")
                }
                ShellCaption(x360Text("Usa fino a 15 caratteri tra lettere non accentate, numeri, spazi e simboli della tastiera inglese."))
            }
        } header: { x360Text("Console") } footer: {
            x360Text("Automatica usa la lingua dell’app quando il gioco la prevede, altrimenti la lingua del paese per cui è fatto il disco.").shellFootnote()
        }
        Section {
            Toggle(isOn: physicalSwap) { x360Text("Inverti A/B e X/Y") }
        } header: { Text("Controller fisico") }
    }

    private var physicalSwap: Binding<Bool> {
        let faces = binding(\.swapFaces)
        return Binding(get: { faces.wrappedValue }, set: {
            ShellConsoleOptions(console: .x360).keepConfirmSwap()
            faces.wrappedValue = $0
        })
    }

    var body: some View {
        let _ = revision
        ShellForm {
            if game?.isEmpty == false { scope }
            graphics
            motion
            console
        }
        .navigationTitle(Text(verbatim: "Xbox 360"))
        .onChange(of: game, initial: true) { _, file in
            gameScope = ShellX360Prefs(game: file).hasProfile
            draft = nil
        }
        .onChange(of: gameScope) { _, _ in
            editingName = false
            draft = nil
        }
        .onChange(of: editingName) { _, focused in if !focused { draft = nil } }
    }
}

struct ShellX360UpscaleRows: View {
    let prefs: ShellX360Prefs
    var apply: ((Int) -> Int32)? = nil
    var changed: () -> Void = {}
    @State private var unavailable: Set<Int> = []
    @State private var revision = 0

    var body: some View {
        let _ = revision
        let scale = prefs.resolutionScale
        let level = prefs.upscaleLevel
        ShellPicker(selection: Binding(get: { prefs.upscaleMode }, set: { choice in
            if let apply, apply(choice) < 0 {
                unavailable.insert(choice)
                return
            }
            prefs.upscaleMode = choice
            revision += 1
            changed()
        })) {
            x360Text("Spento").tag(0).selectionDisabled(unavailable.contains(0))
            if scale == 3 {
                x360Text("Qualità").tag(1).selectionDisabled(unavailable.contains(1))
                x360Text("Prestazioni").tag(3).selectionDisabled(unavailable.contains(3))
            } else {
                x360Text("Attivo").tag(level).selectionDisabled(unavailable.contains(level))
            }
        } label: {
            Label { Text(verbatim: "Emuji-Upscale") } icon: { Image(systemName: "arrow.up.left.and.arrow.down.right") }
        } note: {
            if !unavailable.isEmpty { ShellCaption(x360Text("Questa modalità non è disponibile.")) }
            switch scale {
            case 1: ShellCaption(x360Text("A 1× il gioco mantiene la risoluzione originale. Emuji-Upscale può ingrandire l’immagine per lo schermo."))
            case 2: ShellCaption(x360Text("Se attivi Emuji-Upscale, al prossimo avvio il gioco verrà disegnato a 1× e l’immagine verrà ingrandita."))
            default: ShellCaption(x360Text("Al prossimo avvio il gioco verrà disegnato a 2× con Qualità e a 1× con Prestazioni."))
            }
        }
        .accessibilityIdentifier("nw.upscale.mode")
    }
}

struct ShellX360UpscaleSheet: View {
    var body: some View {
        ShellSheetFrame(title: "Emuji-Upscale") {
            ShellForm {
                Section {
                    ShellX360UpscaleRows(prefs: ShellX360Host.runningPrefs(), apply: { x360c_set_upscale(Int32($0)) })
                } footer: { ShellFootnote(text: XL("La modalità di Emuji-Upscale si applica subito. La risoluzione interna cambia dal prossimo avvio del gioco.")) }
            }
        }
    }
}
