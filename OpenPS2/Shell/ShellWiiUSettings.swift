// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI

struct ShellWiiUPrefs {
    let game: String?
    private let store: UserDefaults

    init(game: String? = nil, store: UserDefaults = .standard) {
        self.game = game?.isEmpty == false ? game : nil
        self.store = store
    }

    static let languages = [(-1, "Automatica"), (0, "Giapponese"), (1, "Inglese"), (2, "Francese"), (3, "Tedesco"),
                            (4, "Italiano"), (5, "Spagnolo"), (6, "Cinese semplificato"), (7, "Coreano"), (8, "Olandese"),
                            (9, "Portoghese"), (10, "Russo"), (11, "Cinese tradizionale")]

    private enum Field: String, CaseIterable {
        case screens, presentFilter, screenFit, language, accountName, swapFaces

        var initial: Any {
            switch self {
            case .screens, .presentFilter: return 0
            case .language: return -1
            case .screenFit, .swapFaces: return false
            case .accountName: return "Player"
            }
        }
    }

    static func globalKey(_ name: String) -> String { "wiiu." + name }
    static func gameKey(_ game: String, _ name: String) -> String { "wiiu.game." + game + "." + name }
    var hasProfile: Bool { game.map { store.bool(forKey: Self.gameKey($0, "profile")) } ?? false }

    private func read(_ field: Field) -> Any {
        let key = (hasProfile ? game : nil).map { Self.gameKey($0, field.rawValue) } ?? Self.globalKey(field.rawValue)
        return store.object(forKey: key) ?? field.initial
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

    var screens: ShellWiiUScreens.Layout {
        get { ShellWiiUScreens.Layout(rawValue: number(.screens, ShellWiiUScreens.Layout.allCases.map(\.rawValue))) ?? .both }
        nonmutating set { write(.screens, newValue.rawValue) }
    }
    var presentFilter: Int {
        get { number(.presentFilter, [0, 1]) }
        nonmutating set { if (0...1).contains(newValue) { write(.presentFilter, newValue) } }
    }
    var screenFit: Bool {
        get { read(.screenFit) as? Bool ?? false }
        nonmutating set { write(.screenFit, newValue) }
    }
    var language: Int {
        get { number(.language, Self.languages.map { $0.0 }) }
        nonmutating set { if Self.languages.contains(where: { $0.0 == newValue }) { write(.language, newValue) } }
    }
    var swapFaces: Bool {
        get { read(.swapFaces) as? Bool ?? false }
        nonmutating set { write(.swapFaces, newValue) }
    }

    static func editableName(_ value: String) -> String {
        String(value.filter { !$0.isNewline }.prefix(10))
    }
    private static func savedName(_ value: String) -> String {
        let name = editableName(value).trimmingCharacters(in: .whitespaces)
        return name.isEmpty ? "Player" : name
    }
    var accountName: String {
        get { Self.savedName(read(.accountName) as? String ?? "") }
        nonmutating set { write(.accountName, Self.savedName(newValue)) }
    }
}

private func wiiuText(_ key: String) -> Text { Text(LocalizedStringKey(key), tableName: "WiiU") }

struct ShellWiiUSettingsView: View {
    var game: String? = nil
    var gameTitle = ""
    @State private var gameScope = false
    @State private var revision = 0
    @State private var draft: String?
    @FocusState private var editingName: Bool

    private var prefs: ShellWiiUPrefs { ShellWiiUPrefs(game: gameScope ? game : nil) }

    private func binding<Value>(_ path: WritableKeyPath<ShellWiiUPrefs, Value>) -> Binding<Value> {
        var target = prefs
        return Binding(get: { _ = revision; return target[keyPath: path] }, set: {
            target[keyPath: path] = $0
            revision += 1
        })
    }

    private var scope: some View {
        Section {
            Picker(selection: $gameScope) {
                wiiuText("Globale").tag(false)
                wiiuText("Questo gioco").tag(true)
            } label: { wiiuText("Ambito") }
            .pickerStyle(.segmented)
            if gameScope && prefs.hasProfile {
                Button(role: .destructive) {
                    prefs.useGlobal()
                    gameScope = false
                    revision += 1
                } label: { wiiuText("Usa impostazioni globali") }
            }
        } header: {
            if !gameTitle.isEmpty { Text(verbatim: gameTitle).textCase(nil) }
        } footer: {
            wiiuText(gameScope ? "Le modifiche creano un profilo completo per questo gioco." :
                        "Le impostazioni globali valgono per i giochi senza un profilo dedicato.")
                .shellFootnote()
        }
    }

    private var screens: some View {
        Section {
            ShellPicker(selection: binding(\.screens)) {
                wiiuText("TV e GamePad").tag(ShellWiiUScreens.Layout.both)
                wiiuText("GamePad grande e TV").tag(ShellWiiUScreens.Layout.gamepadLarge)
                wiiuText("Solo TV").tag(ShellWiiUScreens.Layout.tvOnly)
                wiiuText("Solo GamePad").tag(ShellWiiUScreens.Layout.gamepadOnly)
            } label: { wiiuText("Schermi") }
            ShellPicker(selection: binding(\.presentFilter)) {
                wiiuText("Morbido").tag(0)
                wiiuText("Nitido").tag(1)
            } label: { wiiuText("Filtro dell’immagine") }
            Toggle(isOn: binding(\.screenFit)) { wiiuText("Adatta allo schermo") }
            ShellFastForwardRow(game: game.map(ShellWiiUSession.fastForwardKey))
        } header: { wiiuText("Immagine") } footer: {
            wiiuText("Tocca l’immagine del GamePad per interagire con il gioco.").shellFootnote()
        }
    }

    @ViewBuilder private var console: some View {
        Section {
            ShellPicker(selection: binding(\.language)) {
                ForEach(ShellWiiUPrefs.languages, id: \.0) { item in
                    wiiuText(item.1).tag(item.0)
                }
            } label: { wiiuText("Lingua della console") }
            VStack(alignment: .leading, spacing: 3) {
                ShellFieldRow(wiiuText("Nome utente")) {
                    TextField(String("Player"), text: Binding(get: { draft ?? prefs.accountName }, set: {
                        let clean = ShellWiiUPrefs.editableName($0)
                        draft = clean
                        prefs.accountName = clean
                        revision += 1
                    }))
                    .focused($editingName)
                    .autocorrectionDisabled()
                    .accessibilityIdentifier("nw.wiiu.accountName")
                }
                ShellCaption(wiiuText("Fino a 10 caratteri. I salvataggi appartengono a questo utente."))
            }
        } header: { wiiuText("Console") } footer: {
            wiiuText("Se scegli Automatica, il gioco usa la lingua dell’app quando è disponibile.").shellFootnote()
        }
        Section {
            Toggle(isOn: physicalSwap) { wiiuText("Inverti A/B e X/Y") }
        } header: { Text("Controller fisico") }
    }

    private var physicalSwap: Binding<Bool> {
        let faces = binding(\.swapFaces)
        return Binding(get: { faces.wrappedValue }, set: {
            ShellConsoleOptions(console: .wiiu).keepConfirmSwap()
            faces.wrappedValue = $0
        })
    }

    var body: some View {
        let _ = revision
        ShellForm {
            if game?.isEmpty == false { scope }
            screens
            console
        }
        .navigationTitle(Text(verbatim: "Wii U"))
        .onChange(of: game, initial: true) { _, file in
            gameScope = ShellWiiUPrefs(game: file).hasProfile
            draft = nil
        }
        .onChange(of: gameScope) { _, _ in
            editingName = false
            draft = nil
        }
        .onChange(of: editingName) { _, focused in if !focused { draft = nil } }
    }
}
