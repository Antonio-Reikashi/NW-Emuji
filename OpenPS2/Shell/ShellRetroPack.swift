// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EMUJI_RETRO
import Foundation
import SwiftUI

@MainActor enum ShellRetroPack {
    static var busy: Bool { ShellCompress.shared.running != nil }

    static func action(_ game: LibraryGame) -> (title: String, symbol: String, direction: NWRetroCompress.Direction)? {
        let library = NWUnifiedLibrary.shell.retro
        if NWRetroCompress.skipReason(game, .unpack, library: library) == nil { return (L("Decomprimi"), "archivebox.circle", .unpack) }
        if NWRetroCompress.canPack(game, library: library) { return (L("Comprimi"), "archivebox", .pack) }
        return nil
    }

    static func target(_ game: LibraryGame, _ direction: NWRetroCompress.Direction) -> ShellCompressTarget? {
        let library = NWUnifiedLibrary.shell.retro
        guard NWRetroCompress.skipReason(game, direction, library: library) == nil else { return nil }
        let disc = game.system == .ps1
        let source = disc ? library.romURL(game) : library.storedURL(game)
        let destination = disc ? source : direction == .pack ? library.packedURL(game) : library.romURL(game)
        var target = ShellCompressTarget(kind: .retro, format: disc ? .chd : .zip, source: source, destination: destination,
                                         title: game.title, libraryID: game.id, newLibraryID: game.id)
        target.expand = direction == .unpack
        target.expandedBytes = Int64(game.bytes)
        return target
    }

    static func execute(_ target: ShellCompressTarget, job: ShellCompressJob) async -> ShellCompressWorker.Outcome {
        let library = NWUnifiedLibrary.shell.retro
        let progress = NWRetroPack.Progress { done, total in job.step(done: done, total: total) }
        let stop = { job.stopReason != nil }
        job.begin(.compressing)
        let outcome: NWRetroCompress.Outcome
        if !target.parts.isEmpty {
            let discs = target.parts.compactMap { id in library.games.first { $0.id == id } }
            guard discs.count == target.parts.count else { return .refused(L("«%@»: %@", target.title, L("i dischi non sono tutti nella libreria"))) }
            outcome = await NWRetroCompress.joinDiscs(discs, library: library)
        } else {
            guard let game = library.games.first(where: { $0.id == target.libraryID }) else { return .failed }
            outcome = await NWRetroCompress.run(game, target.expand ? .unpack : .pack, library: library, stop: stop, progress: progress)
        }
        switch outcome {
        case .done(let before, let after): return .done(saved: Int64(before - after))
        case .cancelled: return job.stopReason == .noSpace ? .noSpace : .cancelled
        case .skipped(let reason): return .refused(L("«%@»: %@", target.title, reason))
        case .failed(let reason): return job.stopReason == .noSpace ? .noSpace : .refused(reason)
        }
    }

    static func joinable(_ game: LibraryGame) -> [LibraryGame]? {
        NWRetroCompress.discSiblings(game, library: NWUnifiedLibrary.shell.retro)
    }

    static func join(_ discs: [LibraryGame]) {
        guard let first = discs.first, let base = NWRetroCompress.discNumber(first.title)?.base else { return }
        let library = NWUnifiedLibrary.shell.retro
        var target = ShellCompressTarget(kind: .retro, format: .chd, source: library.romURL(first), destination: library.romURL(first),
                                         title: base, libraryID: first.id, newLibraryID: first.id)
        target.parts = discs.map(\.id)
        target.expandedBytes = Int64(discs.reduce(0) { $0 + $1.bytes })
        if let refusal = ShellCompress.shared.startQueued(target, done: nil) { ShellState.shared.message = refusal }
    }

    static func run(_ game: LibraryGame, _ direction: NWRetroCompress.Direction) {
        guard let target = target(game, direction) else {
            let reason = NWRetroCompress.skipReason(game, direction, library: NWUnifiedLibrary.shell.retro) ?? L("non è compresso")
            ShellState.shared.message = L("«%@»: %@", game.title, reason)
            return
        }
        ShellCompress.shared.request(target)
    }

    static func packable() -> (count: Int, bytes: Int) {
        let library = NWUnifiedLibrary.shell.retro
        let games = library.games.filter { NWRetroCompress.canPack($0, library: library) }
        return (games.count, games.reduce(0) { $0 + $1.bytes })
    }

    static func libraryItems() -> [ShellLoungeItem] {
        ShellLoungeCatalog.items(discs: [], favorites: ShellLibraryMemory.favorites).filter(\.isRetro)
    }

    static func size(_ bytes: Int) -> String { ByteCountFormatter.string(fromByteCount: Int64(bytes), countStyle: .file) }

    static var keepPackedOnImport: Bool {
        get { UserDefaults.standard.bool(forKey: "nw.retro.keep-packed") }
        set { UserDefaults.standard.set(newValue, forKey: "nw.retro.keep-packed") }
    }
}

struct ShellRetroSpaceSection: View {
    @State private var packable = ShellRetroPack.packable()
    @State private var bulk = ShellBulk.shared
    @State private var keepPacked = ShellRetroPack.keepPackedOnImport

    var body: some View {
        let progress = bulk.running
        Section {
            Button {
                bulk.start(.compress, scope: L("Console retro"), items: ShellRetroPack.libraryItems())
            } label: {
                ShellValueRow { Label("Comprimi tutti i giochi", systemImage: "archivebox") } value: {
                    if let progress { Text(verbatim: "\(progress.index) / \(progress.total)").monospacedDigit() }
                }
            }
            .disabled(progress != nil || packable.count == 0)
            .onChange(of: progress == nil) { _, idle in if idle { packable = ShellRetroPack.packable() } }
            if progress != nil {
                Button("Annulla", role: .destructive) { bulk.cancel() }
            }
            Toggle("Mantieni compressi i giochi importati", isOn: $keepPacked)
                .onChange(of: keepPacked) { _, value in ShellRetroPack.keepPackedOnImport = value }
        } header: { Text("Spazio") } footer: {
            ShellFootnote(packable.count == 0
                ? L("Tutti i giochi che possono restare compressi lo sono già.")
                : L("%ld giochi occupano %@. Compressi occupano di solito tra metà e due terzi, si avviano come prima e mantengono salvataggi e stati. Ogni file viene controllato prima di sostituire l'originale.", packable.count, ShellRetroPack.size(packable.bytes)))
        }
    }
}

struct ShellRetroLookSection: View {
    let system: GameSystem
    @State private var look: NWRetroLook

    init(system: GameSystem) {
        self.system = system
        _look = State(initialValue: NWRetroLook.console(system))
    }

    var body: some View {
        Section {
            ShellPicker(selection: binding(\.sharpness)) {
                Text("Nitido").tag(NWRetroLook.Sharpness.sharp)
                Text("Pixel esatti").tag(NWRetroLook.Sharpness.exact)
                Text("Bordi morbidi").tag(NWRetroLook.Sharpness.smoothEdges)
            } label: { Text("Nitidezza") }
            ShellPicker(selection: binding(\.surface)) {
                Text("Nessun effetto").tag(NWRetroLook.Surface.plain)
                Text("Griglia dello schermo LCD").tag(NWRetroLook.Surface.lcd)
                Text("Righe del televisore").tag(NWRetroLook.Surface.crt)
            } label: { Text("Effetto schermo") }
            if NWRetroLook.handheld(system) {
                Toggle("Colori dello schermo originale", isOn: binding(\.screenColours))
                Toggle("Unisci i fotogrammi", isOn: binding(\.blendFrames))
            } else {
                Toggle("Forma del televisore", isOn: binding(\.televisionShape))
            }
            if look != NWRetroLook.standard(system) {
                Button("Ripristina l'immagine predefinita") { look = NWRetroLook.standard(system); NWRetroLook.setConsole(look, system) }
            }
        } header: { Text("Immagine") } footer: {
            ShellFootnote(NWRetroLook.handheld(system)
                ? L("Nitido ingrandisce i pixel tenendoli uguali tra loro; Bordi morbidi arrotonda le scalette in diagonale. I colori originali imitano lo schermo della console portatile; unire i fotogrammi rende come voluto le trasparenze che alcuni giochi ottengono alternando le immagini.")
                : L("Nitido ingrandisce i pixel tenendoli uguali tra loro; Bordi morbidi arrotonda le scalette in diagonale. La forma del televisore mostra l'immagine in 4:3, come sugli schermi per cui i giochi sono stati disegnati."))
        }
    }

    private func binding<Value>(_ path: WritableKeyPath<NWRetroLook, Value>) -> Binding<Value> {
        Binding(get: { look[keyPath: path] }, set: { look[keyPath: path] = $0; NWRetroLook.setConsole(look, system) })
    }
}
#endif
