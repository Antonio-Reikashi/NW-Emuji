// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EMUJI_RETRO
import SwiftUI
import UniformTypeIdentifiers

@MainActor @Observable
final class ShellComputerChoice {
    struct Question: Identifiable {
        let id = UUID()
        let name: String
        let systems: [GameSystem]
        fileprivate let answer: CheckedContinuation<GameSystem?, Never>
    }

    static let shared = ShellComputerChoice()
    private(set) var questions: [Question] = []
    private var hosts = 0
    var current: Question? { questions.first }

    func ask(_ name: String, _ systems: [GameSystem]) async -> GameSystem? {
        if systems.count < 2 { return systems.first }
        guard hosts > 0 else { return nil }
        return await withCheckedContinuation { questions.append(Question(name: name, systems: systems, answer: $0)) }
    }

    func answer(_ system: GameSystem?) {
        guard !questions.isEmpty else { return }
        questions.removeFirst().answer.resume(returning: system)
    }

    func attach() { hosts += 1 }
    func detach() {
        hosts = max(0, hosts - 1)
        if hosts == 0 { while !questions.isEmpty { answer(nil) } }
    }
}

struct ShellComputerChoiceHost: ViewModifier {
    @State private var choice = ShellComputerChoice.shared
    @State private var shown = false

    func body(content: Content) -> some View {
        content
            .onAppear { choice.attach(); shown = choice.current != nil }
            .onDisappear { choice.detach() }
            .onChange(of: choice.current?.id) { _, id in shown = id != nil }
            .confirmationDialog("Di quale computer è?", isPresented: Binding(get: { shown }, set: { if !$0, shown { shown = false; choice.answer(nil) } }),
                                titleVisibility: .visible, presenting: choice.current) { question in
                ForEach(question.systems) { system in
                    Button(system.title) { shown = false; choice.answer(system) }
                }
                Button("Annulla", role: .cancel) { shown = false; choice.answer(nil) }
            } message: { question in
                Text(verbatim: L("Il contenuto di «%@» va bene per più di un computer.", question.name))
            }
    }
}

@MainActor @Observable
final class ShellComputerStore {
    let system: GameSystem
    let game: LibraryGame?
    private(set) var own: Bool
    private(set) var options: NWComputerOptions

    init(system: GameSystem, game: LibraryGame? = nil) {
        self.system = system
        self.game = game
        let special = game.flatMap { NWComputerOptions.game($0.id) }
        own = special != nil
        options = (special ?? NWComputerOptions.computer(system)).fitting(system)
    }

    func binding<Value>(_ path: WritableKeyPath<NWComputerOptions, Value>) -> Binding<Value> {
        Binding(get: { self.options[keyPath: path] }, set: { self.options[keyPath: path] = $0; self.save() })
    }

    func separate(_ on: Bool) {
        guard let game else { return }
        own = on
        if !on { options = .computer(system) }
        NWComputerOptions.setGame(on ? options : nil, game.id)
    }

    func action(_ slot: NWComputerSlot, _ map: NWComputerKeymap) -> Binding<String> {
        Binding(get: { ShellComputerPad.canonical(ShellComputerPad.action(slot, self.system, self.options), map) }, set: { self.options.pad[slot.rawValue] = $0; self.save() })
    }

    func standardButtons() { options.pad = [:]; save() }

    private func save() {
        if own, let game { NWComputerOptions.setGame(options, game.id) } else { NWComputerOptions.setComputer(options, system) }
    }
}

enum ShellComputerPad {
    static func action(_ slot: NWComputerSlot, _ system: GameSystem, _ options: NWComputerOptions) -> String {
        options.pad[slot.rawValue] ?? NWComputerSlot.standard(system)[slot] ?? "none"
    }

    static func canonical(_ action: String, _ map: NWComputerKeymap) -> String {
        guard action.hasPrefix("key:") else { return action }
        let found = map.find(String(action.dropFirst(4)))
        return found.count == 1 ? "key:" + found[0] : action
    }

    static func raw(_ slot: NWComputerSlot) -> Int {
        let button: ARMSX2PadButton = switch slot {
        case .a: .circle
        case .b: .cross
        case .x: .triangle
        case .y: .square
        case .l: .L1
        case .r: .R1
        case .select: .select
        case .start: .start
        }
        return button.rawValue
    }

    static func labels(_ system: GameSystem, _ options: NWComputerOptions) -> [Int: String] {
        let map = NWComputerKeymap(system)
        return Dictionary(uniqueKeysWithValues: NWComputerSlot.allCases.map { (raw($0), short(action($0, system, options), map)) })
    }

    static func short(_ action: String, _ map: NWComputerKeymap) -> String {
        switch action {
        case "fire1": return "FIRE"
        case "fire2": return "FIRE 2"
        case "fire3": return "FIRE 3"
        case "fire4": return "FIRE 4"
        case "up": return "↑"
        case "down": return "↓"
        case "left": return "←"
        case "right": return "→"
        case "mouse1": return "M1"
        case "mouse2": return "M2"
        case let key where key.hasPrefix("key:"):
            let role = String(key.dropFirst(4)), found = map.find(role)
            if found == map.find("space") { return "␣" }
            if found == map.find("return") { return "⏎" }
            let title = map.title(role), text = title.split(separator: "/").last.map { $0.trimmingCharacters(in: .whitespaces) } ?? title
            return text.isEmpty ? String(role.uppercased().prefix(4)) : text.count > 5 ? String(text.prefix(4)) : text
        default: return "—"
        }
    }

    static func actions(_ system: GameSystem) -> [String] {
        var out = ["none", "fire1"]
        if system != .zx { out.append("fire2") }
        if system == .amiga { out.append("fire3") }
        out += ["up", "down", "left", "right"]
        if NWComputers.hasMouse(system) { out += ["mouse1", "mouse2"] }
        return out
    }

    @MainActor static func title(_ action: String, _ map: NWComputerKeymap) -> String {
        switch action {
        case "none": L("Nessuna funzione")
        case "fire1": L("Fuoco")
        case "fire2": L("Fuoco %@", "2")
        case "fire3": L("Fuoco %@", "3")
        case "fire4": L("Fuoco %@", "4")
        case "up": L("Joystick su")
        case "down": L("Joystick giù")
        case "left": L("Joystick a sinistra")
        case "right": L("Joystick a destra")
        case "mouse1": L("Tasto sinistro del mouse")
        case "mouse2": L("Tasto destro del mouse")
        default: L("Tasto %@", name(String(action.dropFirst(4)), map))
        }
    }

    static func name(_ role: String, _ map: NWComputerKeymap) -> String {
        let text = map.title(role)
        return text.trimmingCharacters(in: .whitespaces).isEmpty ? role.uppercased() : text
    }
}

struct ShellComputerOwnSection: View {
    let store: ShellComputerStore
    var body: some View {
        if store.game != nil {
            Section {
                Toggle("Solo per questo gioco", isOn: Binding(get: { store.own }, set: { store.separate($0) }))
                    .accessibilityIdentifier("nw.computer.own")
            } footer: { ShellFootnote("Acceso, modello, caricamento e comandi di questo gioco restano separati da quelli del computer.") }
        }
    }
}

struct ShellComputerMachineView: View {
    @State private var store: ShellComputerStore

    init(system: GameSystem, game: LibraryGame? = nil) { _store = State(initialValue: ShellComputerStore(system: system, game: game)) }

    private var models: [NWComputerModelInfo] { NWComputers.models(store.system).filter { !$0.id.isEmpty && $0.id != "auto" } }
    private var model: Binding<String> {
        Binding(get: { store.options.model == "auto" ? "" : store.options.model }, set: { store.binding(\.model).wrappedValue = $0 })
    }

    var body: some View {
        ShellForm {
            ShellComputerOwnSection(store: store)
            Section {
                if !models.isEmpty {
                    ShellPicker(selection: model) {
                        Text("Automatico").tag("")
                        ForEach(models) { Text(verbatim: $0.title).tag($0.id) }
                    } label: { Text("Modello") }
                    .accessibilityIdentifier("nw.computer.model")
                }
                if NWComputers.broadcasts(store.system) {
                    ShellPicker("Televisione", selection: store.binding(\.ntsc)) {
                        Text("PAL · 50 Hz").tag(false)
                        Text("NTSC · 60 Hz").tag(true)
                    }
                    .accessibilityIdentifier("nw.computer.video")
                }
                Toggle("Caricamento veloce", isOn: store.binding(\.fastLoad)).accessibilityIdentifier("nw.computer.fast")
            } header: { Text("Computer") } footer: {
                if NWComputers.broadcasts(store.system) {
                    ShellFootnote("Queste scelte valgono dal prossimo avvio del gioco.",
                                  "Il caricamento veloce accorcia l'attesa di dischi e cassette. Se un gioco non parte, spegnilo: i tempi tornano quelli del computer.",
                                  "I giochi europei vanno quasi sempre in PAL; quelli americani in NTSC.")
                } else {
                    ShellFootnote("Queste scelte valgono dal prossimo avvio del gioco.",
                                  "Il caricamento veloce accorcia l'attesa di dischi e cassette. Se un gioco non parte, spegnilo: i tempi tornano quelli del computer.")
                }
            }
        }
        .navigationTitle(store.system.title)
        .navigationBarTitleDisplayMode(.inline)
    }
}

struct ShellComputerControlSections: View {
    @State private var store: ShellComputerStore
    private let map: NWComputerKeymap

    init(system: GameSystem, game: LibraryGame? = nil) {
        _store = State(initialValue: ShellComputerStore(system: system, game: game))
        map = NWComputerKeymap(system)
    }

    private var system: GameSystem { store.system }

    private func title(_ stick: NWComputerOptions.Stick) -> String {
        switch stick {
        case .native: system == .zx ? "Kempston" : L("Joystick")
        case .sinclair1: "Sinclair 1 · 6 7 8 9 0"
        case .sinclair2: "Sinclair 2 · 1 2 3 4 5"
        case .cursor: "Cursor · 5 6 7 8 0"
        case .qaop: "Q A O P + Space"
        case .arrows: L("Tasti freccia e spazio")
        }
    }

    private func title(_ slot: NWComputerSlot) -> String {
        switch slot {
        case .a: "A"
        case .b: "B"
        case .x: "X"
        case .y: "Y"
        case .l: "L"
        case .r: "R"
        case .select: "SELECT"
        case .start: "START"
        }
    }

    var body: some View {
        ShellComputerOwnSection(store: store)
        Section {
            ShellPicker(selection: store.binding(\.stick)) {
                ForEach(NWComputerOptions.sticks(system), id: \.self) { Text(verbatim: title($0)).tag($0) }
            } label: { Text("Tipo di joystick") }
            .accessibilityIdentifier("nw.computer.stick")
            if NWComputerOptions.ports(system).count > 1 {
                ShellPicker(selection: store.binding(\.port)) {
                    ForEach(NWComputerOptions.ports(system), id: \.self) { Text(verbatim: "\($0 + 1)").tag($0) }
                } label: { Text("Porta del joystick") }
                .accessibilityIdentifier("nw.computer.port")
            }
            if NWComputers.hasMouse(system) {
                ShellSliderRow("Velocità del mouse", value: "\(Int((store.options.pointer * 100).rounded()))%", position: store.binding(\.pointer), in: 0.3...3, step: 0.1)
            }
        } header: { Text("Joystick") } footer: {
            if system == .zx { ShellFootnote("Se il gioco non risponde, scegli qui lo stesso joystick indicato nel suo menu.") }
            else if system == .c64 { ShellFootnote("Quasi tutti i giochi usano la porta 2. Se il joystick non risponde, prova la porta 1.") }
            else if system == .amiga { ShellFootnote("La porta 1 è quella del mouse, la porta 2 quella del joystick.") }
        }
        Section {
            ForEach(NWComputerSlot.allCases) { slot in
                ShellPicker(selection: store.action(slot, map)) {
                    ForEach(ShellComputerPad.actions(system), id: \.self) { Text(verbatim: ShellComputerPad.title($0, map)).tag($0) }
                    ForEach(map.keys) { key in Text(verbatim: ShellComputerPad.title("key:" + key.id, map)).tag("key:" + key.id) }
                } label: { Text(verbatim: title(slot)) }
                .accessibilityIdentifier("nw.computer.button." + slot.rawValue)
            }
            Button("Ripristina i pulsanti", role: .destructive) { store.standardButtons() }
                .accessibilityIdentifier("nw.computer.buttons.reset")
        } header: { Text("Funzione dei pulsanti") } footer: {
            ShellFootnote("Vale per i pulsanti sullo schermo e per il controller fisico. Ogni pulsante può anche premere un tasto del computer.")
        }
        Section {
            ShellPicker(selection: store.binding(\.typing)) {
                Text("Joystick con le frecce, il resto scrive").tag(NWComputerOptions.Typing.mixed)
                Text("Tutti i tasti scrivono").tag(NWComputerOptions.Typing.keys)
                Text("Solo joystick").tag(NWComputerOptions.Typing.stick)
            } label: { Text("Uso della tastiera") }
            .accessibilityIdentifier("nw.computer.typing")
        } header: { Text("Tastiera fisica") } footer: {
            ShellFootnote("Con le frecce muovi il joystick e con Ctrl destro spari. F11 e F12 premono Tab ed Esc del computer, perché quei tasti sono usati dall'app.",
                          "La tastiera sullo schermo si apre dal pulsante con la tastiera o dal menu di pausa.")
        }
    }
}

struct ShellComputerFilesView: View {
    let system: GameSystem
    @State private var revision = 0
    @State private var target: NWComputerFirmware.Item?
    @State private var importing = false
    @State private var toDelete: NWComputerFirmware.Item?
    @State private var message: String?

    private func size(_ item: NWComputerFirmware.Item) -> String {
        item.sizes.map { ByteCountFormatter.string(fromByteCount: Int64($0), countStyle: .binary) }.joined(separator: " / ")
    }

    private func status(_ item: NWComputerFirmware.Item) -> (LocalizedStringKey, Color) {
        switch NWComputerFirmware.status(item) {
        case .own: ("Aggiunto", ShellTheme.mint)
        case .included: ("Incluso", ShellTheme.mint)
        case .absent: ("Manca", ShellTheme.gold)
        }
    }

    var body: some View {
        ShellForm {
            Section {
                ForEach(NWComputerFirmware.items(system)) { item in
                    Button { target = item; importing = true } label: {
                        HStack {
                            VStack(alignment: .leading, spacing: 3) {
                                Text(verbatim: item.title)
                                Text(verbatim: item.use + " · " + item.file + " · " + size(item)).font(.caption).foregroundStyle(ShellPage.secondary)
                            }
                            Spacer()
                            Text(status(item).0).font(.footnote).foregroundStyle(status(item).1)
                        }
                        .contentShape(Rectangle())
                    }
                    .foregroundStyle(.primary)
                    .accessibilityIdentifier("nw.computer.file." + item.file)
                    .swipeActions { if NWComputerFirmware.status(item) == .own { Button("Elimina", role: .destructive) { toDelete = item } } }
                    .contextMenu { if NWComputerFirmware.status(item) == .own { Button("Elimina", systemImage: "trash", role: .destructive) { toDelete = item } } }
                }
                .id(revision)
                Button("Aggiungi file di sistema…") { target = nil; importing = true }
                    .accessibilityIdentifier("nw.computer.files.add")
            } header: { Text(verbatim: system.title) } footer: {
                ShellFootnote("I file di sistema sono i programmi che il computer aveva dentro. Dove leggi «Incluso» non devi aggiungere nulla; se un gioco non funziona, prova con il file del tuo computer. Gli altri vanno copiati dal tuo computer.",
                              "Tocca una riga per scegliere il suo file, oppure aggiungine più insieme: l'app li riconosce dal contenuto. Per toglierne uno, tieni premuta la riga.")
            }
            if let message { Section { Text(verbatim: message).font(.footnote) } }
        }
        .navigationTitle("File di sistema")
        .navigationBarTitleDisplayMode(.inline)
        .onReceive(NotificationCenter.default.publisher(for: NWComputerFirmware.changed)) { _ in revision += 1 }
        .fileImporter(isPresented: $importing, allowedContentTypes: [.data], allowsMultipleSelection: target == nil) { result in
            switch result {
            case .success(let urls): install(urls)
            case .failure(let error): message = error.localizedDescription
            }
        }
        .confirmationDialog("Eliminare il file di sistema?", isPresented: Binding(get: { toDelete != nil }, set: { if !$0 { toDelete = nil } }), titleVisibility: .visible) {
            Button("Elimina", role: .destructive) { if let item = toDelete { remove(item) }; toDelete = nil }
        } message: { Text("Giochi e salvataggi restano. I giochi che usano questo file non partono finché non lo aggiungi di nuovo.") }
    }

    private func install(_ urls: [URL]) {
        var added: [String] = [], problems: [String] = []
        for url in urls {
            do {
                if let target { try NWComputerFirmware.install(url, as: target); added.append(target.title); continue }
                let scoped = url.startAccessingSecurityScopedResource()
                defer { if scoped { url.stopAccessingSecurityScopedResource() } }
                guard let item = try NWComputerFirmware.adopt(url) else { problems.append(L("Non riconosciuto: %@. Tocca la riga giusta e scegli di nuovo il file.", url.lastPathComponent)); continue }
                added.append(item.title)
            } catch { problems.append(url.lastPathComponent + ": " + error.localizedDescription) }
        }
        target = nil
        if !added.isEmpty { problems.insert(L("File di sistema aggiunti: %@", added.joined(separator: ", ")), at: 0) }
        message = problems.isEmpty ? nil : problems.joined(separator: "\n")
        revision += 1
    }

    private func remove(_ item: NWComputerFirmware.Item) {
        do { try NWComputerFirmware.remove(item); message = nil } catch { message = error.localizedDescription }
        revision += 1
    }
}

struct ShellComputerLinks: View {
    let system: GameSystem
    let game: LibraryGame?
    var body: some View {
        Section("Computer") {
            NavigationLink { ShellComputerMachineView(system: system, game: game) } label: { Label("Modello e caricamento", systemImage: "desktopcomputer") }
                .accessibilityIdentifier("nw.computer.machine")
            NavigationLink { ShellComputerFilesView(system: system) } label: { Label("File di sistema", systemImage: "cpu") }
                .accessibilityIdentifier("nw.computer.files")
        }
    }
}
#endif
