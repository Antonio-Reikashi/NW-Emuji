// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI

enum ShellTransfer {
    static let moved = Notification.Name("WayfinderTransferMoved")

    static var offered: Bool {
        Bundle.main.bundleIdentifier != NWTransfer.storeBundle && NWTransfer.Places.current != nil
    }

    static func stays(_ url: URL, _ path: String) -> String? {
        let parts = path.split(separator: "/")
        if path.hasPrefix("Documents/Games/" + NWStorage.vitaGamesFolder + "/"), parts.count == 4, NWVitaGames.validID(String(parts[3])) {
            return ShellDecryptedOnly.vitaTitle(url) ? nil : encrypted
        }
        if path.hasPrefix("Documents/Games/"), parts.count == 4 {
            if ShellDecryptedOnly.refusesOpened(url) || ShellDecryptedOnly.refuses(url, name: url.lastPathComponent, root: url.deletingLastPathComponent()) {
                return encrypted
            }
        }
        if path.hasPrefix("Library/Application Support/Engines/Vita/vita/ux0/app/"), parts.count == 9 {
            return ShellDecryptedOnly.vitaTitle(url) ? nil : encrypted
        }
        return nil
    }
    static let encrypted = "encrypted"

    @MainActor static var gameRunning: Bool { ShellSaves.shared.gameRunning }

    @MainActor static func announceArrival() {
        guard let journal = NWTransfer.arrived else { return }
        NWTransfer.arrived = nil
        let games = journal.items.filter { $0.path.hasPrefix("Documents/Games/") && ($0.result ?? "").hasPrefix("adopted") }.count
        ShellState.shared.message = L("Trasferimento completato: %ld giochi e i loro salvataggi sono arrivati dall'altra app NW-Emuji.", games)
    }
}

struct ShellTransferSection: View {
    var body: some View {
        if ShellTransfer.offered {
            Section {
                NavigationLink { ShellTransferView() } label: {
                    Label("Sposta nella versione Store", systemImage: "arrow.right.doc.on.clipboard")
                }
                .accessibilityIdentifier("nw.settings.transfer")
            } header: { Text("Trasferimento") }
        }
    }
}

struct ShellTransferView: View {
    private struct Line: Identifiable {
        let id: String
        let title: String
        let detail: String
    }
    private enum Phase: Equatable { case reading, ready, moving, sent, waiting, failed(String) }

    @State private var phase: Phase = .reading
    @State private var lines: [Line] = []
    @State private var kept: [String] = []
    @State private var resuming = false
    @State private var confirm = false

    var body: some View {
        ShellForm {
            Section {
                Text("Giochi, salvataggi, stati, file delle console e impostazioni passano nella versione Store di NW-Emuji. Non vengono copiati ma spostati: non serve spazio libero e sul telefono restano una volta sola.")
                    .font(.footnote).foregroundStyle(ShellPage.secondary).fixedSize(horizontal: false, vertical: true)
            }
            switch phase {
            case .reading:
                Section { HStack { ProgressView(); Text("Calcolo di cosa spostare…").foregroundStyle(ShellPage.secondary) } }
            case .moving:
                Section { HStack { ProgressView(); Text("Spostamento…").foregroundStyle(ShellPage.secondary) } }
            case .sent, .waiting:
                Section {
                    ShellNote(.ready, phase == .sent ? "Fatto. Apri la versione Store di NW-Emuji: all'avvio ritroverà giochi e salvataggi."
                                                     : "Lo spostamento è pronto: apri la versione Store di NW-Emuji per completarlo.")
                }
            case .failed(let text):
                Section { ShellNote(.caution, text: Text(verbatim: text)) }
            case .ready:
                EmptyView()
            }
            if !lines.isEmpty {
                Section("Da spostare") {
                    ForEach(lines) { line in
                        ShellInfoRow { Text(verbatim: line.detail).monospacedDigit().foregroundStyle(ShellPage.secondary) } label: { Text(verbatim: line.title) }
                    }
                }
            }
            if !kept.isEmpty {
                Section {
                    ForEach(kept, id: \.self) { Text(verbatim: $0).font(.subheadline) }
                } header: { Text("Restano qui") } footer: {
                    ShellFootnote("Questi giochi sono cifrati e restano qui: l’app apre soltanto software non cifrato.")
                }
            }
            if phase == .ready || phase == .sent || phase == .waiting {
                Section {
                    if phase == .ready {
                        Button { confirm = true } label: {
                            Label(resuming ? "Completa lo spostamento" : "Sposta", systemImage: "arrow.right.circle")
                        }
                        .accessibilityIdentifier("nw.transfer.move")
                    }
                } footer: {
                    ShellFootnote("Prima di spostare, installa la versione Store. Non eliminare questa app finché la versione Store non ha completato lo spostamento: fino ad allora i file restano nello spazio che le due app condividono.")
                }
            }
        }
        .navigationTitle("Trasferimento")
        .task { await read() }
        .alert(Text("Spostare tutto nella versione Store?"), isPresented: $confirm) {
            Button("Sposta") { Task { await move() } }
            Button("Annulla", role: .cancel) {}
        } message: {
            Text("Questa app resterà vuota, tranne i giochi elencati sotto «Restano qui».")
        }
    }

    private func read() async {
        guard let places = NWTransfer.Places.current else { phase = .failed(L("Il trasferimento non è disponibile in questa versione.")); return }
        let transfer = NWTransfer(places)
        if let journal = transfer.journal() {
            if journal.state == .sending, journal.from == places.bundle {
                resuming = true
            } else {
                phase = .waiting; return
            }
        }
        let (items, stayed) = await Task.detached(priority: .userInitiated) { transfer.plan(keep: ShellTransfer.stays) }.value
        lines = Self.summary(items)
        kept = stayed.map { ($0.path as NSString).lastPathComponent }
        phase = items.isEmpty && !resuming ? .failed(L("Non c'è niente da spostare.")) : .ready
    }

    private func move() async {
        guard !ShellTransfer.gameRunning else { phase = .failed(L("Chiudi il gioco aperto prima di spostare.")); return }
        guard let places = NWTransfer.Places.current else { return }
        phase = .moving
        let preferences = NWTransfer.exportedPreferences(bundle: places.bundle)
        let result = await Task.detached(priority: .userInitiated) { () -> Result<NWTransfer.Journal, Error> in
            Result { try NWTransfer(places).send(to: NWTransfer.storeBundle, keep: ShellTransfer.stays, preferences: preferences) }
        }.value
        switch result {
        case .success:
            phase = .sent
            NotificationCenter.default.post(name: ShellTransfer.moved, object: nil)
        case .failure(let error as NWTransfer.Failure):
            switch error {
            case .noSpace: phase = .failed(L("Serve almeno 200 MB di spazio libero."))
            case .busy: phase = .waiting
            case .nothingToMove: phase = .failed(L("Non c'è niente da spostare."))
            default: phase = .failed(L("Lo spostamento non è riuscito. Niente è andato perso: riprova."))
            }
        case .failure:
            phase = .failed(L("Lo spostamento non è riuscito. Niente è andato perso: riprova."))
        }
    }

    private static func summary(_ items: [NWTransfer.Item]) -> [Line] {
        func size(_ list: [NWTransfer.Item]) -> String { ByteCountFormatter.string(fromByteCount: list.reduce(0) { $0 + $1.bytes }, countStyle: .file) }
        var lines: [Line] = []
        let games = Dictionary(grouping: items.filter { $0.path.hasPrefix("Documents/Games/") }) { $0.path.split(separator: "/")[2] }
        for (console, list) in games.sorted(by: { $0.key < $1.key }) {
            lines.append(Line(id: "games-" + console, title: String(console), detail: (list.count == 1 ? L("1 gioco") : L("%ld giochi", list.count)) + " · " + size(list)))
        }
        let saves = items.filter { $0.path == "Documents/Saves" || $0.path == "Documents/States" }
        if !saves.isEmpty { lines.append(Line(id: "saves", title: L("Salvataggi e stati"), detail: size(saves))) }
        let other = items.filter { !$0.path.hasPrefix("Documents/Games/") && $0.path != "Documents/Saves" && $0.path != "Documents/States" }
        if !other.isEmpty { lines.append(Line(id: "other", title: L("File delle console e impostazioni"), detail: size(other))) }
        return lines
    }
}
