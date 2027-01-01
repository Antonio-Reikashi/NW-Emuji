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

struct ShellRetroPreview: UIViewRepresentable {
    let system: GameSystem
    let look: NWRetroLook
    let image: UIImage

    func makeUIView(context: Context) -> NWRetroScreen {
        let screen = NWRetroScreen()
        screen.isUserInteractionEnabled = false
        updateUIView(screen, context: context)
        return screen
    }
    func updateUIView(_ screen: NWRetroScreen, context: Context) {
        screen.system = system
        screen.look = look
        if screen.image !== image { screen.image = image }
    }
}

@MainActor @Observable
final class ShellRetroLookStore {
    let system: GameSystem
    let game: LibraryGame?
    private(set) var look: NWRetroLook
    private(set) var own: Bool

    init(system: GameSystem, game: LibraryGame?) {
        self.system = system
        self.game = game
        let special = game.flatMap { NWRetroLook.game($0.id) }
        own = special != nil
        look = special ?? NWRetroLook.console(system)
    }

    func binding<Value>(_ path: WritableKeyPath<NWRetroLook, Value>) -> Binding<Value> {
        Binding(get: { self.look[keyPath: path] }, set: { self.look[keyPath: path] = $0; self.save() })
    }
    func reset() { look = .standard(system); save() }
    func separate(_ on: Bool) {
        guard let game else { return }
        own = on
        if !on { look = .console(system) }
        NWRetroLook.setGame(on ? look : nil, game.id)
    }
    private func save() {
        if own, let game { NWRetroLook.setGame(look, game.id) } else { NWRetroLook.setConsole(look, system) }
    }

    static func lastPicture(_ system: GameSystem, game: LibraryGame?) -> UIImage? {
        let library = NWUnifiedLibrary.shell.retro
        let games = game.map { [$0] } ?? library.games.filter { $0.system == system }
        func date(_ url: URL) -> Date? { (try? url.resourceValues(forKeys: [.contentModificationDateKey]))?.contentModificationDate }
        let newest = games.compactMap { item in date(library.thumbnailURL(item)).map { (library.thumbnailURL(item), $0) } }.max { $0.1 < $1.1 }
        return newest.flatMap { UIImage(contentsOfFile: $0.0.path) }
    }
}

struct ShellRetroUpscaleRow: View {
    let store: ShellRetroLookStore

    var body: some View {
        ShellPicker(selection: store.binding(\.upscale)) {
            Text("Spento").tag(NWRetroLook.Upscale.off)
            Text("Leggero").tag(NWRetroLook.Upscale.light)
            Text("Completo").tag(NWRetroLook.Upscale.full)
        } label: {
            Label { Text(verbatim: "Emuji-Upscale") } icon: { Image(systemName: "arrow.up.left.and.arrow.down.right") }
        } note: { ShellCaption(caption) }
        .accessibilityIdentifier("nw.retro.upscale")
    }

    private var caption: LocalizedStringKey {
        let models = NWRetroLook.polygons(store.system)
        return switch store.look.upscale {
        case .off: models
            ? "Emuji-Upscale ingrandisce l’immagine seguendo i contorni e la rende più nitida a tutto schermo."
            : "Emuji-Upscale ridisegna i contorni dei pixel: linee e curve diventano lisce, senza sfocare l’immagine."
        case .light: models
            ? "Ingrandisce l’immagine seguendo i contorni, con poca nitidezza aggiunta."
            : "Liscia solo le diagonali più evidenti: l’immagine resta vicina ai pixel originali."
        case .full: models
            ? "Ingrandisce l’immagine seguendo i contorni e aggiunge più nitidezza."
            : "Liscia tutti i contorni, anche quelli poco inclinati: i disegni sembrano fatti per lo schermo del dispositivo."
        }
    }
}

struct ShellRetroUpscaleSheet: View {
    let picture: UIImage?
    @State private var store: ShellRetroLookStore

    init(system: GameSystem, game: LibraryGame?, picture: UIImage?) {
        self.picture = picture
        _store = State(initialValue: ShellRetroLookStore(system: system, game: game))
    }
    var body: some View {
        ShellSheetFrame(title: "Emuji-Upscale") {
            ShellForm {
                if let picture { ShellRetroPreviewSection(store: store, picture: picture) }
                Section { ShellRetroUpscaleRow(store: store) }
            }
        }
    }
}

struct ShellRetroPreviewSection: View {
    let store: ShellRetroLookStore
    let picture: UIImage

    var body: some View {
        Section {
            ShellRetroPreview(system: store.system, look: store.look, image: picture)
                .aspectRatio(NWRetroLook.aspect(store.system, picture.size, television: store.look.televisionShape), contentMode: .fit)
                .frame(maxWidth: .infinity, maxHeight: 320)
                .listRowInsets(EdgeInsets())
                .listRowBackground(Color.black)
                .accessibilityLabel(Text("Anteprima"))
                .accessibilityIdentifier("nw.retro.preview")
        }
    }
}

struct ShellRetroImageSections: View {
    let store: ShellRetroLookStore
    let picture: UIImage?

    private var system: GameSystem { store.system }
    private var handheld: Bool { NWRetroLook.handheld(system) }
    private var models: Bool { NWRetroLook.polygons(system) }
    private var surfaces: [NWRetroLook.Surface] {
        let fitting: [NWRetroLook.Surface] = handheld ? [.plain, .lcd] : [.plain, .crt, .tube]
        return fitting.contains(store.look.surface) ? fitting : fitting + [store.look.surface]
    }
    private func title(_ surface: NWRetroLook.Surface) -> LocalizedStringKey {
        switch surface {
        case .plain: "Nessun effetto"
        case .lcd: "Griglia dello schermo LCD"
        case .crt: "Righe del televisore"
        case .tube: "Televisore a tubo"
        }
    }

    var body: some View {
        if let picture { ShellRetroPreviewSection(store: store, picture: picture) }
        if store.game != nil {
            Section {
                Toggle("Solo per questo gioco", isOn: Binding(get: { store.own }, set: { store.separate($0) }))
                    .accessibilityIdentifier("nw.retro.own")
            } footer: { ShellFootnote("Acceso, le scelte di questa pagina valgono solo per questo gioco. Spento, valgono per tutti i giochi della console.") }
        }
        Section {
            if models {
                ShellPicker(selection: store.binding(\.resolution)) {
                    ForEach(NWRetroLook.resolutions(system), id: \.self) { scale in
                        if scale == 1 { Text("Originale (1×)").tag(scale) } else { Text(verbatim: "\(scale)×").tag(scale) }
                    }
                } label: { Text("Risoluzione del gioco") } note: {
                    if system == .n64 { ShellCaption("La risoluzione cambia dal prossimo avvio del gioco.") }
                }
                .accessibilityIdentifier("nw.retro.resolution")
            } else {
                ShellValueRow { Text("Risoluzione del gioco") } value: {
                    Text(verbatim: "\(NWRetroLook.drawnSize(system).width) × \(NWRetroLook.drawnSize(system).height)").monospacedDigit()
                }
            }
            ShellRetroUpscaleRow(store: store)
            ShellFrameGenRows(store: .retro(store.binding(\.frameGen), system: system))
                .id(store.look.frameGen)
        } header: { Text("Immagine") } footer: {
            if models {
                ShellFootnote("Più il numero è alto, più l’immagine è nitida, ma il dispositivo lavora, scalda e consuma di più. 1× è l’immagine della console originale, 2× è due volte più larga e più alta. Se il gioco rallenta, abbassa il numero.",
                              "La risoluzione migliora i modelli 3D. Disegni, sfondi e filmati restano quelli del gioco: per quelli usa Emuji-Upscale.")
            } else {
                ShellFootnote("I giochi di questa console sono fatti di pixel disegnati uno a uno: una versione più definita non esiste, quindi la risoluzione non si può aumentare. Per un’immagine più pulita usa Emuji-Upscale.")
            }
        }
        Section {
            ShellPicker(selection: store.binding(\.sharpness)) {
                Text("Nitido").tag(NWRetroLook.Sharpness.sharp)
                Text("Pixel esatti").tag(NWRetroLook.Sharpness.exact)
                Text("Bordi morbidi").tag(NWRetroLook.Sharpness.smoothEdges)
                Text("Sfumato").tag(NWRetroLook.Sharpness.soft)
            } label: { Text("Filtro schermo") } note: {
                if store.look.upscale != .off { ShellCaption("Quando Emuji-Upscale è attivo, il filtro non viene usato.") }
            }
            .disabled(store.look.upscale != .off)
            ShellPicker(selection: store.binding(\.surface)) {
                ForEach(surfaces, id: \.self) { Text(title($0)).tag($0) }
            } label: { Text("Effetto schermo") }
            if store.look.surface != .plain {
                ShellSliderRow("Intensità", value: "\(Int((store.look.strength * 100).rounded()))%", position: store.binding(\.strength), in: 0.1...1, step: 0.1)
            }
            if system == .gb {
                ShellPicker(selection: store.binding(\.shades)) {
                    Text("Grigio").tag(NWRetroLook.Shades.grey)
                    Text("Verde").tag(NWRetroLook.Shades.green)
                    Text("Grigio caldo").tag(NWRetroLook.Shades.pocket)
                } label: { Text("Colori dello schermo") }
            } else if handheld {
                Toggle("Colori dello schermo originale", isOn: store.binding(\.screenColours))
            }
            if handheld { Toggle("Unisci i fotogrammi", isOn: store.binding(\.blendFrames)) }
        } header: { Text("Filtri") } footer: {
            ShellFootnote(handheld
                ? L("Nitido ingrandisce i pixel tenendoli uguali tra loro; Bordi morbidi arrotonda le scalette in diagonale. I colori originali imitano lo schermo della console portatile; unire i fotogrammi rende come voluto le trasparenze che alcuni giochi ottengono alternando le immagini.")
                : L("Nitido ingrandisce i pixel tenendoli uguali tra loro; Bordi morbidi arrotonda le scalette in diagonale. Il televisore a tubo aggiunge righe, trama dei colori, alone e una leggera curvatura."))
        }
        if system != .nds {
            Section {
                if NWRetroLook.stretchable(system) { Toggle("Forma del televisore", isOn: store.binding(\.televisionShape)) }
                Toggle("Scala intera", isOn: store.binding(\.wholeSteps))
            } header: { Text("Formato") } footer: {
                if NWRetroLook.stretchable(system) {
                    ShellFootnote("La forma del televisore mostra l'immagine in 4:3, come sugli schermi per cui i giochi sono stati disegnati.",
                                  "Scala intera ingrandisce i pixel di un numero intero di volte: sono tutti uguali, ma intorno all’immagine può restare un bordo nero.")
                } else {
                    ShellFootnote("Scala intera ingrandisce i pixel di un numero intero di volte: sono tutti uguali, ma intorno all’immagine può restare un bordo nero.")
                }
            }
        }
        if store.look != .standard(system) {
            Section { Button("Ripristina l'immagine predefinita") { store.reset() } }
        }
    }
}
#endif
