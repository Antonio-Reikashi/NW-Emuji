// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit
import UniformTypeIdentifiers

struct ShellSavesSection: View {
    @AppStorage(ShellSaves.scansKey) private var scansOn = true
    var body: some View {
        Section {
            NavigationLink { ShellSaveExportView() } label: { Label("Esporta salvataggi", systemImage: "square.and.arrow.up") }
                .accessibilityIdentifier("nw.saves.export")
            NavigationLink { ShellSaveImportView() } label: { Label("Importa salvataggi", systemImage: "square.and.arrow.down") }
                .accessibilityIdentifier("nw.saves.import")
            NavigationLink { ShellScanHistoryView() } label: { Label("Schermate studiate", systemImage: "text.viewfinder") }
                .accessibilityIdentifier("nw.saves.scans")
            Toggle(isOn: $scansOn) { ShellSwitchLabel("Salva le schermate studiate", symbol: "photo.on.rectangle") }
                .accessibilityIdentifier("nw.saves.scans-toggle")
        } header: { Text("Salvataggi") } footer: { ShellFootnote("Le schermate che studi restano su questo dispositivo, per gioco: le ultime 30 con l'immagine intera, fino a 300 in miniatura, poi solo il testo.") }
    }
}

enum ShellSaveText {
    static func console(_ system: String) -> String {
        ShellConsole(rawValue: system)?.title ?? L("Console sconosciuta (%@)", system)
    }
    static func kind(_ kind: String) -> String {
        switch kind {
        case "battery": L("Salvataggio della cartuccia")
        case "computer-disk": L("Dischi modificati dal gioco")
        case "state": L("Stati salvati")
        case "state-image": L("Immagini degli stati")
        case "cover-image": L("Copertina")
        case "ps2-memcard": L("Memory card PS2")
        case "psp-savedata": L("Dati di salvataggio PSP")
        case "vita-savedata": L("Dati di salvataggio PS Vita")
        case "3ds-save": L("Salvataggio 3DS")
        case "3ds-extdata": L("Dati aggiuntivi 3DS")
        case "gc-gci": L("Salvataggio GameCube")
        case "gc-memcard": L("Memory card GameCube")
        case "wii-nand-title": L("Dati di salvataggio Wii")
#if !NW_NOSWITCH
        case "nx-savedata": NXL("Dati di salvataggio Nintendo Switch")
        case "nx-devicesave": NXL("Dati Nintendo Switch comuni a tutti i profili")
#endif
        default: L("File per un'altra app")
        }
    }
    static func error(_ error: Error) -> String {
        switch error as? ShellSaveError {
        case .zip(.notZip)?: return L("Il file non è un archivio ZIP.")
        case .zip(.unsupported)?: return L("Il file è protetto da password o usa una funzione ZIP che non è ammessa (più dischi o un'altra compressione).")
        case .zip?, .damaged?: return L("Il file è danneggiato: non è stato importato nulla.")
        case .otherFormat?: return L("Il file non è un'esportazione di salvataggi.")
        case .newerVersion?: return L("Il file è stato creato da un'app più recente: aggiorna l'app per importarlo.")
        case .invalid?: return L("Il file non è valido: non è stato importato nulla.")
        case .space(let bytes)?:
            return L("Spazio insufficiente: per esportare servono %@ liberi.", ByteCountFormatter.string(fromByteCount: bytes, countStyle: .file))
        case .io(let what)?: return L("Impossibile scrivere i salvataggi: %@", what)
        case nil: return L("Impossibile scrivere i salvataggi: %@", error.localizedDescription)
        }
    }
    static let busy = "Chiudi il gioco in corso per esportare o importare i salvataggi."
}

struct ShellSaveExportView: View {
    @State private var scans = ShellSaveExportScans.images
    @State private var states = true
    @State private var size: ShellSaveExportSize?
    @State private var working = false
    @State private var progress = 0.0
    @State private var note: String?
    @State private var waiting: [ShellSaveVault.Pending] = []
    private let saves = ShellSaves.shared

    var body: some View {
        ShellForm {
            Section {
                Picker(selection: $scans) {
                    Text("Con le immagini").tag(ShellSaveExportScans.images)
                    Text("Solo il testo").tag(ShellSaveExportScans.text)
                    Text("Nessuna").tag(ShellSaveExportScans.none)
                } label: { EmptyView() }
                .pickerStyle(.inline)
                .accessibilityIdentifier("nw.saves.export-scans")
            } header: { Text("Schermate studiate") } footer: { ShellFootnote("Con le immagini il file contiene anche le schermate del gioco che hai studiato; solo il testo occupa molto meno spazio.") }
            Section {
                Toggle(isOn: $states) {
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Comprendi gli stati")
                        Text(verbatim: size.map { ByteCountFormatter.string(fromByteCount: $0.states, countStyle: .file) } ?? "…")
                            .font(.footnote).foregroundStyle(ShellPage.secondary)
                    }
                }
                .disabled(working)
                .accessibilityIdentifier("nw.saves.export-states")
            } header: { Text("Stati salvati") } footer: { ShellFootnote("Su alcune console uno stato occupa centinaia di megabyte. Se li escludi, il file contiene solo i salvataggi dei giochi.") }
            Section {
                Button { start() } label: { Label("Esporta salvataggi", systemImage: "square.and.arrow.up") }
                    .disabled(working)
                    .accessibilityIdentifier("nw.saves.export-start")
                if working { ProgressView(value: progress) }
                if let note { Text(note).font(.footnote).foregroundStyle(ShellPage.secondary) }
            } footer: { ShellFootnote("Un file ZIP con i salvataggi di ogni gioco, nel formato condiviso con Nihon-go Games Wayfinder. Non contiene giochi, BIOS né firmware.") }
#if !NW_NOSWITCH
            if ShellSwitchStates.offered, ShellOptionalConsole.nx.isOn { ShellSaveCopiesSection() }
#endif
            if !waiting.isEmpty {
                Section {
                    ForEach(waiting, id: \.id) { game in
                        VStack(alignment: .leading, spacing: 2) {
                            Text(verbatim: game.game.title.isEmpty ? L("Gioco senza titolo") : game.game.title)
                            Text(verbatim: ShellSaveText.console(game.game.system)).font(.footnote).foregroundStyle(ShellPage.secondary)
                        }
                    }
                } header: { Text("In attesa") } footer: { ShellFootnote("Salvataggi importati per giochi che non sono nella libreria: si collegano al gioco quando lo aggiungi e restano in ogni esportazione.") }
            }
        }
        .navigationTitle("Esporta salvataggi")
        .onAppear { waiting = saves.vault.pending(); measure() }
    }

    private func measure() {
        guard !saves.gameRunning else { return }
        let library = saves.library(), vault = saves.vault, staging = saves.staging
        saves.queue.async {
            let found = ShellSaveExporter.size(library: library, vault: vault, staging: staging)
            DispatchQueue.main.async { size = found }
        }
    }

    private func start() {
        guard !saves.gameRunning else { note = L(ShellSaveText.busy); return }
        working = true; progress = 0; note = nil
        let library = saves.library(), vault = saves.vault, store = saves.scans, staging = saves.staging, option = scans, states = states
        let folder = FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask)[0].appendingPathComponent("NWSaves/Export", isDirectory: true)
        try? FileManager.default.removeItem(at: folder)
        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        let url = folder.appendingPathComponent(ShellSaves.exportName())
        saves.queue.async {
            let result = Result {
                let size = ShellSaveExporter.size(library: library, vault: vault, staging: staging)
                let needed = size.other + (states ? size.states : 0) + ShellStateRoom.reserve
                if let free = ShellStateRoom.free(folder), free < needed { throw ShellSaveError.space(needed) }
                return try ShellSaveExporter.export(to: url, scans: option, states: states, library: library, vault: vault, store: store, appName: ShellAppName.value, staging: staging) { done, total in
                    DispatchQueue.main.async { progress = total > 0 ? Double(done) / Double(total) : 1 }
                }
            }
            DispatchQueue.main.async {
                working = false
                switch result {
                case .success(let summary):
                    note = L("Giochi: %ld · file: %ld · schermate: %ld", summary.games, summary.files, summary.scans)
                    ShellSaveExportPicker.show(url)
                case .failure(let error): note = ShellSaveText.error(error)
                }
            }
        }
    }
}

@MainActor
private final class ShellSaveExportPicker: NSObject, UIDocumentPickerDelegate {
    private static var open: ShellSaveExportPicker?
    private let file: URL
    private init(_ file: URL) { self.file = file }

    static func show(_ file: URL) {
        guard let top = UIApplication.shared.shellTopController else { return }
        let owner = ShellSaveExportPicker(file), picker = UIDocumentPickerViewController(forExporting: [file], asCopy: true)
        picker.delegate = owner
        open = owner
        top.present(picker, animated: true)
    }
    func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
        defer { Self.open = nil }
        guard let copy = urls.first else { return }
        func size(_ url: URL) -> Int? { (try? url.resourceValues(forKeys: [.fileSizeKey]))?.fileSize }
        let scoped = copy.startAccessingSecurityScopedResource()
        defer { if scoped { copy.stopAccessingSecurityScopedResource() } }
        if copy.standardizedFileURL != file.standardizedFileURL, let there = size(copy), there == size(file) { try? FileManager.default.removeItem(at: file) }
    }
    func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) {
        Self.open = nil
        try? FileManager.default.removeItem(at: file)
    }
}

struct ShellSaveImportView: View {
    private enum Phase: Equatable { case idle, checking, preview, writing, done(String), failed(String) }
    @State private var phase = Phase.idle
    @State private var plan: ShellSaveImportPlan?
    @State private var choosing = false
    @State private var progress = 0.0
    @State private var access: URL?
    private let saves = ShellSaves.shared

    var body: some View {
        ShellForm {
            switch phase {
            case .idle, .failed:
                Section {
                    Button { choosing = true } label: { Label("Scegli un file di salvataggi", systemImage: "doc.zipper") }
                        .accessibilityIdentifier("nw.saves.import-choose")
                    if case .failed(let message) = phase { Text(message).foregroundStyle(ShellPage.warning) }
                } footer: { ShellFootnote("Un file esportato da NW-Emuji o da Nihon-go Games Wayfinder. Prima di scrivere qualcosa, l'app controlla tutto il file e ti mostra cosa contiene.") }
            case .checking, .writing:
                Section {
                    ProgressView(value: progress) { Text(phase == .checking ? LocalizedStringKey("Controllo del file…") : LocalizedStringKey("Importazione…")) }
                }
            case .preview:
                if let plan { preview(plan) }
            case .done(let summary):
                Section {
                    Label(summary, systemImage: "checkmark.circle")
                    Button("Importa un altro file") { reset() }
                }
            }
        }
        .navigationTitle("Importa salvataggi")
        .fileImporter(isPresented: $choosing, allowedContentTypes: [.zip, .data]) { result in
            if case .success(let url) = result { check(url) }
        }
        .onDisappear { access?.stopAccessingSecurityScopedResource(); access = nil }
#if NW_TOOLS_DEV_IMPORT
        .onAppear {
            let arguments = ProcessInfo.processInfo.arguments
            if phase == .idle, let i = arguments.firstIndex(of: "--nw-saves-import"), i + 1 < arguments.count {
                check(NWStorage.documents.appendingPathComponent(arguments[i + 1]))
            }
        }
#endif
    }

    @ViewBuilder private func preview(_ plan: ShellSaveImportPlan) -> some View {
        Section {
            Text(verbatim: plan.appName.isEmpty ? L("Esportazione di salvataggi") : plan.appName).font(.headline)
            Text(L("Giochi: %ld · file: %ld · schermate: %ld", plan.games.count, plan.games.reduce(0) { $0 + $1.files.count }, plan.games.reduce(0) { $0 + $1.scans.count }))
                .font(.footnote).foregroundStyle(ShellPage.secondary)
        } header: { Text("Contenuto del file") }
        ForEach(plan.games.indices, id: \.self) { index in
            gameSection(plan.games[index], index: index)
        }
        Section {
            Button { apply() } label: { Label("Importa", systemImage: "square.and.arrow.down") }
                .accessibilityIdentifier("nw.saves.import-apply")
            Button("Annulla", role: .cancel) { reset() }
        } footer: { ShellFootnote("Le schermate studiate si aggiungono a quelle che hai già. Gli stati di un altro motore o di un'altra versione restano conservati e non vengono mai caricati.") }
    }

    @ViewBuilder private func gameSection(_ game: ShellSaveImportGame, index: Int) -> some View {
        Section {
            VStack(alignment: .leading, spacing: 3) {
                Text(verbatim: game.match?.title ?? (game.record.title.isEmpty ? L("Gioco senza titolo") : game.record.title)).font(.headline)
                Text(verbatim: ShellSaveText.console(game.record.system)).font(.footnote).foregroundStyle(ShellPage.secondary)
                Label(status(game), systemImage: game.match == nil ? "clock" : "checkmark.seal")
                    .font(.footnote).foregroundStyle(game.match == nil ? ShellPage.secondary : ShellPage.accent)
            }
            let kinds = Dictionary(grouping: game.files.filter { $0.use != .incompatible }, by: { ShellSaveText.kind($0.record.kind) })
            ForEach(kinds.keys.sorted(), id: \.self) { name in
                ShellInfoRow { Text(L("File: %ld", kinds[name]!.count)) } label: { Text(verbatim: name) }
            }
            let refused = game.refusedStates
            ForEach(refused.indices, id: \.self) { index in
                VStack(alignment: .leading, spacing: 2) {
                    Text(L("Stati che qui non si caricano: %ld", refused[index].count)).font(.subheadline)
                    ShellStateReason(load: .no(refused[index].note))
                }
            }
            if biosMissing(game) {
                VStack(alignment: .leading, spacing: 2) {
                    Text(verbatim: ShellSaveText.kind("state")).font(.subheadline)
                    ShellStateReason(load: .no(.text(L("Alcuni sono stati salvati con il BIOS della console, che qui manca. Importalo in Console › PlayStation 2 per caricarli."))))
                }
            }
            if !game.scans.isEmpty {
                ShellInfoRow { Text(L("Aggiunte: %ld", game.scans.count)) } label: { Text("Schermate studiate") }
            }
            if game.hasExisting {
                Picker("Salvataggi già presenti", selection: Binding(get: { self.plan?.games[index].choice ?? .keep }, set: { self.plan?.games[index].choice = $0 })) {
                    Text("Tieni").tag(ShellSaveImportGame.Choice.keep)
                    Text("Sostituisci").tag(ShellSaveImportGame.Choice.replace)
                }
                .pickerStyle(.segmented)
                .accessibilityIdentifier("nw.saves.import-choice-\(index)")
            }
        } footer: {
            Group {
                if game.hasExisting {
                    Text((plan?.games[index].choice ?? .keep) == .keep
                         ? LocalizedStringKey("Questo gioco ha già dei salvataggi qui: restano come sono.")
                         : LocalizedStringKey("Tutti i salvataggi e i punti di ripresa del gioco su questo dispositivo vengono sostituiti da quelli del file."))
                } else if game.match == nil {
                    Text(ShellSaveFormat.ownSystems.contains(game.record.system)
                         ? LocalizedStringKey("Il gioco non è nella libreria: i salvataggi restano in attesa e si collegano quando lo aggiungi.")
                         : LocalizedStringKey("Questa console non è in questa app: i file restano conservati e tornano in ogni esportazione."))
                }
            }
            .shellFootnote()
        }
    }

    private func biosMissing(_ game: ShellSaveImportGame) -> Bool {
        game.record.system == "ps2" && !ShellState.shared.biosAvailable
            && game.files.contains { $0.use == .load && $0.record.kind == "state" && $0.record.stateFormat == ShellSaveFormat.StateFormat.ps2 }
    }

    private func status(_ game: ShellSaveImportGame) -> String {
        guard game.match != nil else { return L("in attesa") }
        return game.matchKind == "serial" ? L("Riconosciuto dal codice del gioco") : L("Riconosciuto dal file del gioco")
    }

    private func reset() {
        plan = nil; phase = .idle
        access?.stopAccessingSecurityScopedResource(); access = nil
    }

    private func check(_ url: URL) {
        guard !saves.gameRunning else { phase = .failed(L(ShellSaveText.busy)); return }
        access?.stopAccessingSecurityScopedResource()
        access = url.startAccessingSecurityScopedResource() ? url : nil
        phase = .checking; progress = 0
        let library = saves.library(), vault = saves.vault, staging = saves.staging
        saves.queue.async {
            let result = Result { () -> ShellSaveImportPlan in
                let verified = try ShellSaveVerified.verify(url) { done, total in
                    DispatchQueue.main.async { progress = total > 0 ? Double(done) / Double(total) : 1 }
                }
                return ShellSaveImporter.plan(verified, library: library, vault: vault, staging: staging)
            }
            try? FileManager.default.removeItem(at: staging)
            DispatchQueue.main.async {
                switch result {
                case .success(let value): plan = value; phase = .preview
                case .failure(let error): phase = .failed(ShellSaveText.error(error))
                }
            }
        }
    }

    private func apply() {
        guard let plan else { return }
        guard !saves.gameRunning else { phase = .failed(L(ShellSaveText.busy)); return }
        phase = .writing; progress = 0
        let library = saves.library(), vault = saves.vault, scans = saves.scans, staging = saves.staging
        saves.queue.async {
            let result = Result {
                try ShellSaveImporter.apply(plan, library: library, vault: vault, scans: scans, staging: staging) { done, total in
                    DispatchQueue.main.async { progress = total > 0 ? Double(done) / Double(total) : 1 }
                }
            }
            try? FileManager.default.removeItem(at: staging)
            DispatchQueue.main.async {
                ShellSaves.shared.changed()
                switch result {
                case .success(let s):
                    phase = .done(L("Importati: giochi %ld · in attesa %ld · schermate %ld", s.installedGames, s.waitingGames, s.scans))
                case .failure(let error): phase = .failed(ShellSaveText.error(error))
                }
            }
        }
    }
}

struct ShellScanHistoryView: View {
    private struct Game: Identifiable { let id: String; let title: String; let system: String; let count: Int; let latest: Int64 }
    @State private var games: [Game] = []
    private let saves = ShellSaves.shared

    var body: some View {
        ShellForm {
            if games.isEmpty {
                Section { Text("Nessuna schermata studiata.").foregroundStyle(ShellPage.secondary) } footer: { ShellFootnote("Quando studi una schermata durante il gioco, il testo e l'immagine del gioco restano qui.") }
            } else {
                Section {
                    ForEach(games) { game in
                        NavigationLink { ShellScanGameView(key: game.id, title: game.title) } label: {
                            VStack(alignment: .leading, spacing: 2) {
                                Text(verbatim: game.title)
                                Text(verbatim: ShellSaveText.console(game.system) + " · " + L("Schermate: %ld", game.count)).font(.footnote).foregroundStyle(ShellPage.secondary)
                            }
                        }
                    }
                } footer: { ShellFootnote("Al massimo 150 MB in tutto: oltre, le immagini più vecchie lasciano il posto al solo testo.") }
            }
        }
        .navigationTitle("Schermate studiate")
        .onAppear(perform: reload)
        .onChange(of: saves.revision) { _, _ in reload() }
    }

    private func reload() {
        let store = saves.scans
        let pending = Dictionary(saves.vault.pending().map { ($0.scanKey, $0.game.raw) }, uniquingKeysWith: { first, _ in first })
        games = store.keys().compactMap { key in
            let list = store.entries(key)
            guard !list.isEmpty else { return nil }
            let meta = store.meta(key) ?? pending[key] ?? [:]
            let title = (meta["title"] as? String).flatMap { $0.isEmpty ? nil : $0 } ?? L("Gioco senza titolo")
            return Game(id: key, title: title, system: meta["system"] as? String ?? "", count: list.count, latest: list[0].at)
        }.sorted { $0.latest > $1.latest }
    }
}

struct ShellScanGameView: View {
    let key: String
    let title: String
    @State private var entries: [ShellScanEntry] = []
    @State private var confirmClear = false
    private let saves = ShellSaves.shared

    var body: some View {
        ShellForm {
            Section {
                ForEach(entries, id: \.id) { entry in row(entry) }
                    .onDelete { offsets in
                        let ids = offsets.map { entries[$0].id }
                        let store = saves.scans
                        saves.queue.sync { for id in ids { store.delete(key, id) } }
                        reload(); saves.changed()
                    }
            } footer: { ShellFootnote("Scorri una schermata verso sinistra per eliminarla.") }
        }
        .navigationTitle(Text(verbatim: title))
        .navigationBarTitleDisplayMode(.inline)
        .toolbar {
            ToolbarItem(placement: .topBarTrailing) {
                Button(role: .destructive) { confirmClear = true } label: { Text("Cancella tutto") }
                    .disabled(entries.isEmpty)
                    .accessibilityIdentifier("nw.saves.scans-clear")
            }
        }
        .confirmationDialog("Cancellare tutte le schermate di questo gioco?", isPresented: $confirmClear, titleVisibility: .visible) {
            Button("Cancella tutto", role: .destructive) {
                let store = saves.scans
                saves.queue.sync { store.clear(key) }
                reload(); saves.changed()
            }
            Button("Annulla", role: .cancel) {}
        }
        .onAppear(perform: reload)
    }

    private func row(_ entry: ShellScanEntry) -> some View {
        let json = saves.scans.recordJSON(key, entry.id)
        let text = (json?["text"] as? String) ?? entry.norm
        let image = saves.scans.imageURL(key, entry).flatMap { UIImage(contentsOfFile: $0.path) }
        return HStack(alignment: .top, spacing: 12) {
            Group {
                if let image { Image(uiImage: image).resizable().scaledToFill() }
                else { Image(systemName: "text.alignleft").foregroundStyle(ShellPage.secondary) }
            }
            .frame(width: 72, height: 54)
            .background(Color.black.opacity(0.25))
            .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
            .contentShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
            VStack(alignment: .leading, spacing: 3) {
                Text(verbatim: text).lineLimit(3)
                Text(Date(timeIntervalSince1970: Double(entry.at) / 1000), format: .dateTime.day().month().year().hour().minute())
                    .font(.caption).foregroundStyle(ShellPage.secondary)
            }
        }
    }

    private func reload() { entries = saves.scans.entries(key) }
}
