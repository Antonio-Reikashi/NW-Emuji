// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI

extension ShellSaveCopies {
    static func places(_ game: Game) -> [String: URL]? {
        switch ShellConsole(rawValue: game.console) {
        case .nx:
            guard let profile = ShellSwitchSaves.folder(kind: ShellSwitchSaves.profileKind, titleID: game.id),
                  let device = ShellSwitchSaves.folder(kind: ShellSwitchSaves.deviceKind, titleID: game.id) else { return nil }
            return ["profile": profile, "device": device]
        default: return nil
        }
    }
}

struct ShellSaveCopiesSection: View {
    @State private var copies: [ShellSaveCopies.Copy] = []
    @State private var chosen: ShellSaveCopies.Copy?
    @State private var note: String?
    private let saves = ShellSaves.shared

    var body: some View {
        Section {
            ForEach(copies) { copy in
                HStack {
                    VStack(alignment: .leading, spacing: 2) {
                        Text(verbatim: copy.game.title)
                        Text(verbatim: copy.date.formatted(date: .abbreviated, time: .shortened) + " · " + ByteCountFormatter.string(fromByteCount: Int64(copy.bytes), countStyle: .file))
                            .font(.footnote).foregroundStyle(ShellPage.secondary)
                    }
                    Spacer()
                    Button(NXL("Ripristina")) { chosen = copy }.buttonStyle(.borderless)
                }
            }
            if let note { Text(verbatim: note).font(.footnote).foregroundStyle(ShellPage.secondary) }
        } header: { if !copies.isEmpty { Text(verbatim: NXL("Copie dei salvataggi")) } }
        footer: { if !copies.isEmpty { Text(verbatim: NXL("Fatte prima di caricare uno stato. Per ogni gioco restano le ultime tre e non entrano nelle esportazioni.")) } }
        .onAppear(perform: reload)
        .alert(NXL("Ripristinare questi salvataggi?"), isPresented: Binding(get: { chosen != nil }, set: { if !$0 { chosen = nil } }), presenting: chosen) { copy in
            Button(NXL("Ripristina"), role: .destructive) { restore(copy) }
            Button(L("Annulla"), role: .cancel) {}
        } message: { _ in Text(verbatim: NXL("Prendono il posto di quelli attuali, di cui resta una copia.")) }
    }

    private func reload() {
        let store = ShellSaveCopies(vault: saves.vault.root)
        saves.queue.async {
            let found = store.all()
            DispatchQueue.main.async { copies = found }
        }
    }
    private func restore(_ copy: ShellSaveCopies.Copy) {
        guard !saves.gameRunning else { note = L(ShellSaveText.busy); return }
        let store = ShellSaveCopies(vault: saves.vault.root)
        saves.queue.async {
            let result = Result {
                guard let places = ShellSaveCopies.places(copy.game) else { throw ShellSaveError.io(copy.game.title) }
                try store.restore(copy, to: places)
            }
            DispatchQueue.main.async {
                switch result {
                case .success: note = NXL("Salvataggi ripristinati.")
                case .failure(let problem): note = problem.localizedDescription
                }
                reload()
            }
        }
    }
}
