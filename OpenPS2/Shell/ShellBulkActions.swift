// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation
import SwiftUI

@MainActor
enum ShellGameRemoval {
    @discardableResult
    static func remove(_ item: ShellLoungeItem, data: Bool) -> Bool {
        defer { ShellGameSizes.shared.changed() }
        let fm = FileManager.default
        switch item.source {
        case .disc(let game):
            return disc(game, data: data)
        case .vita(let title):
            let vita = ShellVitaLibrary.shared
            vita.remove(title)
            return !fm.fileExists(atPath: title.folder.path)
#if NW_UNIFIED_COLLECTION
        case .other(let game):
            let unified = NWUnifiedLibrary.shell
#if NW_EMUJI_RETRO
            if let cartridge = game.retro {
                let saves = unified.retro.saveFolder(cartridge)
                unified.remove(game.id)
                let gone = !unified.retro.games.contains { $0.id == cartridge.id }
                if gone, data, cartridge.id.count == 64, cartridge.id.allSatisfy(\.isHexDigit), saves.lastPathComponent == cartridge.id {
                    try? fm.removeItem(at: saves)
                }
                return gone
            }
#endif
            unified.remove(game.id)
            return !(game.additional.map { fm.fileExists(atPath: $0.url.path) } ?? false)
#endif
        }
    }

    @discardableResult
    static func disc(_ game: NWPlayerGame, data: Bool) -> Bool {
        defer { ShellGameSizes.shared.changed() }
        if game.system == .ps2 { return ARMSX2Bridge.deleteISO(game.relativePath, deleteGameData: data) }
        let target = files(game)
        let rest = game.system == .xbox ? ShellXboxHost.parts(target).dropFirst() : []
        do { try FileManager.default.removeItem(at: target) } catch { return false }
        for part in rest { try? FileManager.default.removeItem(at: part) }
        if game.system == .nx, data { ShellSwitchPrefs(game: game.url.lastPathComponent).useGlobal() }
        return true
    }

    static func files(_ game: NWPlayerGame) -> URL {
        let folder: URL
        switch game.system {
        case .x360: folder = game.url.deletingLastPathComponent()
        case .vn: folder = ShellNovelHost.topFolder(game) ?? game.url
        case .wiiu where ShellWiiUHost.isTitleExecutable(game.url): folder = game.url.deletingLastPathComponent().deletingLastPathComponent()
        default: return game.url
        }
        let root = game.system.folder.standardizedFileURL.path
        let path = folder.standardizedFileURL.path
        return path.hasPrefix(root + "/") && path != root ? folder : game.url
    }

    static func bytes(_ item: ShellLoungeItem) -> Int64 {
        switch item.source {
        case .disc(let game) where game.system == .xbox: return ShellXboxHost.parts(game.url).reduce(0) { $0 + ShellLoungeCatalog.size(of: $1) }
        case .disc(let game): return ShellLoungeCatalog.size(of: files(game))
        case .vita(let title): return ShellLoungeCatalog.size(of: title.folder)
#if NW_UNIFIED_COLLECTION
        case .other(let game):
#if NW_EMUJI_RETRO
            if let cartridge = game.retro {
                let library = NWUnifiedLibrary.shell.retro
                return ShellLoungeCatalog.size(of: cartridge.system == .ps1 || cartridge.system.isComputer ? library.romURL(cartridge) : library.storedURL(cartridge))
            }
#endif
            return game.additional.map { ShellLoungeCatalog.size(of: $0.url) } ?? 0
#endif
        }
    }

    static func savesID(_ item: ShellLoungeItem) -> String {
        switch item.source {
        case .disc(let game): return game.id
        case .vita(let title): return "vita:" + title.id
#if NW_UNIFIED_COLLECTION
        case .other(let game): return game.id
#endif
        }
    }
}

@MainActor @Observable
final class ShellBulk {
    static let shared = ShellBulk()

    enum Work { case compress, expand }

    struct Progress: Equatable {
        let work: Work
        let scope: String
        var index = 0
        let total: Int
        var title = ""
        var paused = false
        var stopping = false
    }

    struct Deletion: Identifiable {
        let id = UUID()
        let scope: String
        let items: [ShellLoungeItem]
        let bytes: Int64
        var alsoData = false
    }

    private(set) var running: Progress?
    var deletion: Deletion?
    var lastConfirmation: Deletion?
    private(set) var deleting = false
    private var stop = false

    static var gameOnScreen: Bool {
        if ShellSessionCenter.shared.current != nil || ShellState.shared.screen == .playing { return true }
#if NW_UNIFIED_COLLECTION
        if ShellOtherPlayers.shared.additional != nil { return true }
#if NW_EMUJI_RETRO
        if ShellOtherPlayers.shared.retroIsPresented { return true }
#endif
#endif
        return false
    }

    private var otherWork: Bool { running != nil || deleting || ShellCompress.shared.running != nil }

    func start(_ work: Work, scope: String, items: [ShellLoungeItem]) {
        guard !otherWork else { ShellState.shared.message = L("Un'altra operazione sui giochi è in corso: riprova al termine."); return }
        var steps: [(title: String, target: ShellCompressTarget)] = [], skipped: [(String, String)] = []
        for item in items {
            switch plan(item, work) {
            case .success(let step): steps.append((item.title, step))
            case .failure(let reason): skipped.append((item.title, reason.text))
            }
        }
        guard !steps.isEmpty else {
            ShellState.shared.message = summary(work, scope: scope, done: 0, bytes: 0, skipped: skipped, failures: [], stopped: false)
            return
        }
        stop = false
        running = Progress(work: work, scope: scope, total: steps.count)
        Task { await run(work, scope: scope, steps: steps, skipped: skipped) }
    }

    func cancel() {
        guard running != nil else { return }
        stop = true
        running?.stopping = true
        ShellCompress.shared.cancel()
    }

    private struct Reason: Error, Sendable { let text: String }

    private func plan(_ item: ShellLoungeItem, _ work: Work) -> Result<ShellCompressTarget, Reason> {
#if NW_EMUJI_RETRO
        if case .other(let game) = item.source, let cartridge = game.retro {
            let direction: NWRetroCompress.Direction = work == .compress ? .pack : .unpack
            if let reason = NWRetroCompress.skipReason(cartridge, direction, library: NWUnifiedLibrary.shell.retro) { return .failure(Reason(text: reason)) }
            guard let target = ShellRetroPack.target(cartridge, direction) else { return .failure(Reason(text: L("non è compresso"))) }
            return .success(target)
        }
#endif
        if work == .compress {
            if let target = item.compressTarget { return .success(target) }
            return .failure(Reason(text: item.isCompressed ? L("è già compresso") : L("questo formato non si può comprimere")))
        }
        if let target = item.expandTarget { return .success(target) }
        return .failure(Reason(text: item.isCompressed ? L("non si può riportare al file originale identico") : L("non è compresso")))
    }

    private func run(_ work: Work, scope: String, steps: [(title: String, target: ShellCompressTarget)], skipped initial: [(String, String)]) async {
        var skipped = initial, failures: [String] = [], done = 0, saved: Int64 = 0
        for (index, entry) in steps.enumerated() {
            guard !stop else { break }
            running?.index = index + 1
            running?.title = entry.title
            while Self.gameOnScreen && !stop {
                running?.paused = true
                try? await Task.sleep(for: .seconds(1))
            }
            running?.paused = false
            guard !stop else { break }
            do {
                let target = entry.target
                if let free = ShellCompressSpace.available(at: target.source.deletingLastPathComponent()),
                   free < ShellCompressSpace.required(for: target.workBytes) {
                    skipped.append((entry.title, L("spazio libero insufficiente")))
                    continue
                }
                let result: Result<ShellCompressWorker.Outcome, Reason> = await withCheckedContinuation { continuation in
                    if let refusal = ShellCompress.shared.startQueued(target, done: { continuation.resume(returning: .success($0)) }) {
                        continuation.resume(returning: .failure(Reason(text: refusal)))
                    }
                }
                switch result {
                case .failure(let reason): skipped.append((entry.title, reason.text))
                case .success(.done(let bytes)): done += 1; saved += bytes
                case .success(.cancelled): stop = true
                case .success(.noSpace): skipped.append((entry.title, L("spazio libero insufficiente")))
                case .success(.notWorth): skipped.append((entry.title, L("è già compresso al suo interno")))
                case .success(.otherFiles): skipped.append((entry.title, L("la cartella contiene file aggiunti dopo la compressione")))
                case .success(.failed), .success(.verifyFailed): failures.append(entry.title)
                case .success(.refused(let reason)): skipped.append((entry.title, reason))
                }
            }
        }
        let stopped = stop
        running = nil
        stop = false
        ShellVitaLibrary.shared.refresh()
#if NW_UNIFIED_COLLECTION
        NWUnifiedLibrary.shell.refresh()
#endif
        NotificationCenter.default.post(name: ShellCompress.finished, object: nil)
        ShellState.shared.message = summary(work, scope: scope, done: done, bytes: saved, skipped: skipped, failures: failures, stopped: stopped)
    }

    private func summary(_ work: Work, scope: String, done: Int, bytes: Int64, skipped: [(String, String)], failures: [String], stopped: Bool) -> String {
        var lines = [work == .compress ? L("Comprimi tutti · %@", scope) : L("Decomprimi tutti · %@", scope)]
        lines.append(work == .compress ? L("Giochi compressi: %ld", done) : L("Giochi decompressi: %ld", done))
        if done > 0 {
            lines.append(work == .compress ? L("Spazio recuperato: %@", ShellCompressSpace.text(max(bytes, 0)))
                                           : L("Spazio occupato in più: %@", ShellCompressSpace.text(max(-bytes, 0))))
        }
        if !skipped.isEmpty {
            lines.append(L("Giochi saltati: %ld", skipped.count))
            var counts: [(String, Int)] = []
            for (_, reason) in skipped {
                if let i = counts.firstIndex(where: { $0.0 == reason }) { counts[i].1 += 1 } else { counts.append((reason, 1)) }
            }
            for (reason, count) in counts { lines.append("• " + reason + " · " + String(count)) }
        }
        if !failures.isEmpty {
            lines.append(L("Non riusciti, rimasti come prima: %@", failures.prefix(6).joined(separator: ", ") + (failures.count > 6 ? "…" : "")))
        }
        if stopped { lines.append(L("Interrotto: i giochi non ancora elaborati sono rimasti come prima.")) }
        return lines.joined(separator: "\n")
    }

    func requestDelete(scope: String, items: [ShellLoungeItem]) {
        guard !items.isEmpty else { return }
        guard !otherWork else { ShellState.shared.message = L("Un'altra operazione sui giochi è in corso: riprova al termine."); return }
        guard !ShellSaves.shared.gameRunning else { ShellState.shared.message = L("Chiudi il gioco in corso, poi riprova."); return }
        deletion = Deletion(scope: scope, items: items, bytes: items.reduce(0) { $0 + ShellGameRemoval.bytes($1) })
    }

    func askLastConfirmation(_ request: Deletion) {
        deletion = nil
        Task { @MainActor in
            try? await Task.sleep(for: .milliseconds(450))
            lastConfirmation = request
        }
    }

    func delete(_ request: Deletion) {
        lastConfirmation = nil
        guard !otherWork, !ShellSaves.shared.gameRunning else { ShellState.shared.message = L("Chiudi il gioco in corso, poi riprova."); return }
        deleting = true
        Task { @MainActor in
            var dataFailures = 0
            if request.alsoData {
                let saves = ShellSaves.shared, library = saves.library(), ids = Set(request.items.map { ShellGameRemoval.savesID($0) })
                dataFailures = await withCheckedContinuation { continuation in
                    saves.queue.async {
                        var failed = 0
                        for game in library.games() {
                            guard let id = library.libraryID(of: game), ids.contains(id) else { continue }
                            do { try library.removeSaves(of: game, slots: true) } catch { failed += 1 }
                        }
                        continuation.resume(returning: failed)
                    }
                }
                saves.changed()
            }
            var removed = 0, failures: [String] = []
            for item in request.items {
                if ShellGameRemoval.remove(item, data: request.alsoData) {
                    removed += 1
                    if request.alsoData { ShellCovers.shared.remove(item.id) }
                } else { failures.append(item.title) }
#if NW_UNIFIED_COLLECTION
                NWUnifiedLibrary.shell.message = nil
#endif
            }
            deleting = false
            ShellVitaLibrary.shared.refresh()
#if NW_UNIFIED_COLLECTION
            NWUnifiedLibrary.shell.refresh()
#endif
            NotificationCenter.default.post(name: ShellCompress.finished, object: nil)
            var lines = [L("Elimina tutti · %@", request.scope), L("Giochi eliminati: %ld di %ld", removed, request.items.count),
                         L("Spazio liberato: %@", ShellCompressSpace.text(request.bytes))]
            lines.append(request.alsoData ? L("Eliminati anche salvataggi, stati e impostazioni dei giochi.")
                                          : L("Salvataggi, stati e impostazioni dei giochi sono stati conservati."))
            if dataFailures > 0 { lines.append(L("Alcuni salvataggi non si sono potuti eliminare: %ld", dataFailures)) }
            if !failures.isEmpty { lines.append(L("Non eliminati: %@", failures.prefix(6).joined(separator: ", ") + (failures.count > 6 ? "…" : ""))) }
            ShellState.shared.message = lines.joined(separator: "\n")
        }
    }
}

struct ShellBulkMenuItems: View {
    let scope: String
    let items: [ShellLoungeItem]
    var perform: (@escaping () -> Void) -> Void = { $0() }

    var body: some View {
        Button { perform { [scope, items] in ShellBulk.shared.start(.compress, scope: scope, items: items) } } label: {
            Label("Comprimi tutti", systemImage: "archivebox")
        }
        .accessibilityIdentifier("nw.bulk.compress")
        Button { perform { [scope, items] in ShellBulk.shared.start(.expand, scope: scope, items: items) } } label: {
            Label("Decomprimi tutti", systemImage: "archivebox.circle")
        }
        .accessibilityIdentifier("nw.bulk.expand")
        Button(role: .destructive) { perform { [scope, items] in ShellBulk.shared.requestDelete(scope: scope, items: items) } } label: {
            Label("Elimina tutti", systemImage: "trash")
        }
        .accessibilityIdentifier("nw.bulk.delete")
    }
}

struct ShellBulkDeleteSheet: View {
    @State var request: ShellBulk.Deletion
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            ShellForm {
                Section {
                    Text(L("Verranno eliminati i file di %ld giochi di %@, in tutto %@.", request.items.count, request.scope,
                           ShellCompressSpace.text(request.bytes)))
                        .fixedSize(horizontal: false, vertical: true)
                }
                Section {
                    Toggle("Elimina anche salvataggi, stati e impostazioni", isOn: $request.alsoData)
                        .accessibilityIdentifier("nw.bulk.delete.data")
                } footer: {
                    Text(request.alsoData ? LocalizedStringKey("Salvataggi, stati e impostazioni di questi giochi verranno eliminati e non si potranno recuperare.")
                                          : LocalizedStringKey("Salvataggi, stati e impostazioni restano: tornano utilizzabili se aggiungi di nuovo i giochi."))
                        .shellFootnote()
                }
                Section {
                    Button(role: .destructive) {
                        ShellBulk.shared.askLastConfirmation(request)
                    } label: {
                        Label(L("Elimina %ld giochi", request.items.count), systemImage: "trash").foregroundStyle(ShellPage.warning)
                    }
                    .accessibilityIdentifier("nw.bulk.delete.continue")
                    Button("Annulla") { dismiss() }
                        .accessibilityIdentifier("nw.bulk.delete.cancel")
                }
            }
            .navigationTitle(Text(L("Elimina tutti · %@", request.scope)))
            .navigationBarTitleDisplayMode(.inline)
            .shellCloseButton()
        }
        .presentationDetents([.medium, .large])
        .preferredColorScheme(.dark)
    }
}

struct ShellBulkDialogs: ViewModifier {
    @State private var bulk = ShellBulk.shared
    func body(content: Content) -> some View {
        content
            .sheet(item: $bulk.deletion) { ShellBulkDeleteSheet(request: $0) }
            .alert("Eliminare definitivamente?", isPresented: Binding(get: { bulk.lastConfirmation != nil }, set: { if !$0 { bulk.lastConfirmation = nil } }),
                   presenting: bulk.lastConfirmation) { request in
                Button("Annulla", role: .cancel) { bulk.lastConfirmation = nil }
                Button(L("Elimina %ld giochi", request.items.count), role: .destructive) { bulk.delete(request) }
            } message: { request in
                Text(L("%ld giochi di %@ (%@) verranno eliminati. L'operazione non si può annullare.", request.items.count, request.scope,
                       ShellCompressSpace.text(request.bytes)) + "\n"
                     + (request.alsoData ? L("Anche salvataggi, stati e impostazioni verranno eliminati.") : L("Salvataggi, stati e impostazioni restano.")))
                    .accessibilityIdentifier("nw.bulk.delete.final")
            }
    }
}

extension View {
    func shellBulkDialogs() -> some View { modifier(ShellBulkDialogs()) }
}

struct ShellBulkBanner: View {
    let progress: ShellBulk.Progress
    @State private var compress = ShellCompress.shared

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack {
                Image(systemName: progress.work == .compress ? "archivebox" : "archivebox.circle").foregroundStyle(ShellTheme.gold)
                Text(progress.work == .compress ? L("Comprimi tutti · %@", progress.scope) : L("Decomprimi tutti · %@", progress.scope))
                    .font(.system(size: 15, weight: .semibold)).foregroundStyle(ShellTheme.ink).lineLimit(1)
                Spacer()
                Button("Annulla") { ShellBulk.shared.cancel() }
                    .font(.system(size: 14, weight: .semibold)).tint(ShellTheme.rose)
                    .disabled(progress.stopping)
                    .accessibilityIdentifier("nw.bulk.cancel")
            }
            ProgressView(value: fraction).tint(ShellTheme.gold)
            Text(status).font(.caption).foregroundStyle(ShellTheme.muted).lineLimit(2)
        }
        .padding(14)
        .background(RoundedRectangle(cornerRadius: 18, style: .continuous).fill(ShellTheme.panel))
        .overlay(RoundedRectangle(cornerRadius: 18, style: .continuous).strokeBorder(ShellTheme.rim, lineWidth: 1))
        .padding(.horizontal, 16)
        .padding(.bottom, 12)
        .accessibilityElement(children: .contain)
        .accessibilityIdentifier("nw.bulk.banner")
    }

    private var fraction: Double {
        guard progress.total > 0 else { return 0 }
        let current = compress.running?.fraction ?? 0
        return min(1, (Double(max(progress.index - 1, 0)) + current) / Double(progress.total))
    }

    private var status: String {
        if progress.stopping { return L("Annullamento in corso: il gioco attuale resta com'era.") }
        if progress.paused { return L("In pausa mentre giochi") }
        return L("%ld di %ld · %@", progress.index, progress.total, progress.title)
    }
}
