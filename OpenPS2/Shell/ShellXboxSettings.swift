// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI

struct ShellXboxPrefs {
    let game: String?
    private let store: UserDefaults

    init(game: String? = nil, store: UserDefaults = .standard) {
        self.game = game?.isEmpty == false ? game : nil
        self.store = store
    }

    static let languages = [(0, "Automatica"), (2, "Giapponese"), (1, "Inglese"), (4, "Francese"), (3, "Tedesco"),
                            (6, "Italiano"), (5, "Spagnolo"), (7, "Coreano"), (8, "Cinese tradizionale"), (9, "Portoghese")]

    private enum Field: String, CaseIterable {
        case resolutionScale, frameGen, upscale, upscaleLevel, language, widescreen, highDefinition, swapFaces

        var initial: Any {
            switch self {
            case .resolutionScale: return 1
            case .language: return 0
            case .upscaleLevel: return 1
            case .frameGen, .upscale: return 0
            case .widescreen, .highDefinition, .swapFaces: return false
            }
        }
    }

    static func globalKey(_ name: String) -> String { "xbox." + name }
    static func gameKey(_ game: String, _ name: String) -> String { "xbox.game." + game + "." + name }
    var hasProfile: Bool { game.map { store.bool(forKey: Self.gameKey($0, "profile")) } ?? false }

    private func read(_ field: Field) -> Any {
        let folder = hasProfile ? game : nil
        func value(_ name: String) -> Any? {
            let key = folder.map { Self.gameKey($0, name) } ?? Self.globalKey(name)
            return store.object(forKey: key)
        }
        if field == .swapFaces {
            return value("swapFaces") ?? field.initial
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
        for field in Field.allCases { store.removeObject(forKey: Self.gameKey(game, field.rawValue)) }
    }

    private func number(_ field: Field, _ allowed: [Int]) -> Int {
        guard let n = read(field) as? Int, allowed.contains(n) else { return field.initial as? Int ?? 0 }
        return n
    }

    var resolutionScale: Int {
        get { number(.resolutionScale, [1, 2, 3]) }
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
    var language: Int {
        get { number(.language, Self.languages.map { $0.0 }) }
        nonmutating set { if Self.languages.contains(where: { $0.0 == newValue }) { write(.language, newValue) } }
    }
    var consoleLanguage: Int32 { Int32(language) }
    var widescreen: Bool {
        get { read(.widescreen) as? Bool ?? false }
        nonmutating set { write(.widescreen, newValue) }
    }
    var highDefinition: Bool {
        get { read(.highDefinition) as? Bool ?? false }
        nonmutating set { write(.highDefinition, newValue) }
    }
    var swapFaces: Bool {
        get { read(.swapFaces) as? Bool ?? false }
        nonmutating set { write(.swapFaces, newValue) }
    }
}

private func xboxText(_ key: String) -> Text { Text(LocalizedStringKey(key), tableName: "X360") }

struct ShellXboxSettingsView: View {
    var game: String? = nil
    var gameTitle = ""
    var runningScale: Int32 = 0
    var applyUpscale: ((Int) -> Int32)? = nil
    @State private var gameScope = false
    @State private var revision = 0

    private var prefs: ShellXboxPrefs { ShellXboxPrefs(game: gameScope ? game : nil) }

    private func binding<Value>(_ path: WritableKeyPath<ShellXboxPrefs, Value>) -> Binding<Value> {
        var target = prefs
        return Binding(get: { _ = revision; return target[keyPath: path] }, set: {
            target[keyPath: path] = $0
            revision += 1
        })
    }

    private var scope: some View {
        Section {
            Picker(selection: $gameScope) {
                xboxText("Globale").tag(false)
                xboxText("Questo gioco").tag(true)
            } label: { xboxText("Ambito") }
            .pickerStyle(.segmented)
            if gameScope && prefs.hasProfile {
                Button(role: .destructive) {
                    prefs.useGlobal()
                    gameScope = false
                    revision += 1
                } label: { xboxText("Usa impostazioni globali") }
            }
        } header: {
            if !gameTitle.isEmpty { Text(verbatim: gameTitle).textCase(nil) }
        } footer: {
            xboxText(gameScope ? "Le modifiche creano un profilo completo per questo gioco." :
                        "Le impostazioni globali valgono per i giochi senza un profilo dedicato.")
                .shellFootnote()
        }
    }

    private var graphics: some View {
        Section {
            ShellPicker(selection: binding(\.resolutionScale)) {
                Text(verbatim: "1× (480p)").tag(1)
                Text(verbatim: "2×").tag(2)
                Text(verbatim: "3×").tag(3)
            } label: { xboxText("Risoluzione interna") } note: {
                if runningScale > 0, ShellXboxHost.drawnScale(ShellXboxPrefs(game: game)) != runningScale {
                    ShellCaption(xboxText("La nuova risoluzione si vedrà dal prossimo avvio del gioco."))
                }
            }
        } header: { xboxText("Grafica") } footer: {
            xboxText("Risoluzione con cui il gioco viene disegnato: più alta è più nitida, ma scalda di più.").shellFootnote()
        }
    }

    private var motion: some View {
        let target = prefs
        let live = gameScope || !ShellXboxPrefs(game: game).hasProfile
        return Section {
            ShellXboxUpscaleRows(prefs: target, apply: live ? applyUpscale : nil) { revision += 1 }
                .id(gameScope ? game : nil)
            ShellFrameGenRows(store: ShellFrameGenStore(
                read: { ShellFrameGenMode(rawValue: target.activeFrameGen) ?? .off },
                write: { target.frameGen = $0.rawValue; revision += 1 },
                offersSaver: false))
                .id(gameScope ? game : nil)
        } header: { xboxText("Immagine e fluidità") }
    }

    @ViewBuilder private var console: some View {
        Section {
            ShellPicker(selection: binding(\.language)) {
                ForEach(ShellXboxPrefs.languages, id: \.0) { item in
                    xboxText(item.1).tag(item.0)
                }
            } label: { xboxText("Lingua della console") }
            Toggle(isOn: binding(\.widescreen)) { xboxText("Schermo 16:9") }
            Toggle(isOn: binding(\.highDefinition)) { xboxText("Alta definizione (720p)") }
        } header: { xboxText("Console") } footer: {
            xboxText("Automatica usa la lingua del paese per cui è fatto il disco. 16:9 e alta definizione funzionano solo nei giochi che li prevedono e valgono dal prossimo avvio.").shellFootnote()
        }
        Section {
            Toggle(isOn: physicalSwap) { xboxText("Inverti A/B e X/Y") }
        } header: { Text("Controller fisico") }
    }

    private var physicalSwap: Binding<Bool> {
        let faces = binding(\.swapFaces)
        return Binding(get: { faces.wrappedValue }, set: {
            ShellConsoleOptions(console: .xbox).keepConfirmSwap()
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
        .navigationTitle(Text(verbatim: "Xbox"))
        .onChange(of: game, initial: true) { _, file in
            gameScope = ShellXboxPrefs(game: file).hasProfile
        }
    }
}

struct ShellXboxUpscaleRows: View {
    let prefs: ShellXboxPrefs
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
            xboxText("Spento").tag(0).selectionDisabled(unavailable.contains(0))
            if scale == 3 {
                xboxText("Qualità").tag(1).selectionDisabled(unavailable.contains(1))
                xboxText("Prestazioni").tag(3).selectionDisabled(unavailable.contains(3))
            } else {
                xboxText("Attivo").tag(level).selectionDisabled(unavailable.contains(level))
            }
        } label: {
            Label { Text(verbatim: "Emuji-Upscale") } icon: { Image(systemName: "arrow.up.left.and.arrow.down.right") }
        } note: {
            if !unavailable.isEmpty { ShellCaption(xboxText("Questa modalità non è disponibile.")) }
            switch scale {
            case 1: ShellCaption(xboxText("A 1× il gioco mantiene la risoluzione originale. Emuji-Upscale può ingrandire l’immagine per lo schermo."))
            case 2: ShellCaption(xboxText("Se attivi Emuji-Upscale, al prossimo avvio il gioco verrà disegnato a 1× e l’immagine verrà ingrandita."))
            default: ShellCaption(xboxText("Al prossimo avvio il gioco verrà disegnato a 2× con Qualità e a 1× con Prestazioni."))
            }
        }
        .accessibilityIdentifier("nw.upscale.mode")
    }
}

struct ShellXboxUpscaleSheet: View {
    var body: some View {
        ShellSheetFrame(title: "Emuji-Upscale") {
            ShellForm {
                Section {
                    ShellXboxUpscaleRows(prefs: ShellXboxHost.runningPrefs(), apply: { xboxc_set_upscale(Int32($0)) })
                } footer: { ShellFootnote(text: XL("La modalità di Emuji-Upscale si applica subito. La risoluzione interna cambia dal prossimo avvio del gioco.")) }
            }
        }
    }
}
