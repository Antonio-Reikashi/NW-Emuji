// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EMUJI_RETRO
import Foundation

@MainActor enum NWRetroCompress {
    enum Direction: String, Codable { case pack, unpack }

    struct Journal: Codable, Equatable {
        enum Phase: String, Codable {
            case writing
            case stored
            case shown
        }
        var direction: Direction
        var phase: Phase
        var id: String
        var temp: String
        var stored: String
        var oldStored: String
        var shown: String?
        var oldShown: String?
        var shownFiles: [String]?
        var oldShownFiles: [String]?
        var oldStoredFiles: [String]?
        var scratch: [String]?
    }

    enum Outcome: Equatable {
        case done(before: Int, after: Int)
        case skipped(String)
        case failed(String)
        case cancelled
    }

    static func skipReason(_ game: LibraryGame, _ direction: Direction, library: GameLibrary) -> String? {
        if game.system.isComputer { return L("dischi e cassette dei computer restano nel loro formato") }
        if isDiscSet(game, library: library) { return L("i dischi uniti restano in un solo file") }
        let packed = game.system == .ps1 ? isPackedDisc(game, library: library) : library.isPacked(game)
        if direction == .unpack {
            guard packed else { return L("non è compresso") }
            if game.system == .ps1, NWPS1Pack.note(library.romURL(game).appendingPathComponent("disc.chd")) == nil {
                return L("compresso da un altro programma: i file originali non si possono ricostruire")
            }
            return nil
        }
        if packed { return L("è già compresso") }
        if game.isDemo || bundledSamples.contains(game.id) { return L("gioco di esempio dell'app") }
        if game.system != .ps1, game.bytes > NWRetroPack.memoryLimit(game.system) { return L("troppo grande per restare compresso") }
        return nil
    }

    private static var journalURL: URL { NWStorage.layoutState.appendingPathComponent("retro-compress-journal.json") }

    static func readJournal() -> Journal? { try? JSONDecoder().decode(Journal.self, from: Data(contentsOf: journalURL)) }

    private static func write(_ journal: Journal) -> Bool {
        (try? JSONEncoder().encode(journal).write(to: journalURL, options: .atomic)) != nil
    }

    private static func clearJournal() { try? FileManager.default.removeItem(at: journalURL) }

    nonisolated static func hasRoom(for bytes: Int, at url: URL) -> Bool {
        guard let free = try? url.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey]).volumeAvailableCapacityForImportantUsage else { return false }
        return free > Int64(bytes) + max(Int64(1) << 30, Int64(bytes) / 10)
    }

    static func canPack(_ game: LibraryGame, library: GameLibrary) -> Bool { skipReason(game, .pack, library: library) == nil }

    static let bundledSamples: Set<String> = {
        guard let root = Bundle.main.url(forResource: "Demos", withExtension: nil) else { return [] }
        var ids = Set<String>()
        for folder in ["Other", "Guides"] {
            let files = (try? FileManager.default.contentsOfDirectory(at: root.appendingPathComponent(folder, isDirectory: true), includingPropertiesForKeys: [.fileSizeKey])) ?? []
            for file in files where ((try? file.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? .max) <= 32 << 20 {
                if let data = try? Data(contentsOf: file) { ids.insert(NWRetroPack.sha256(data)) }
            }
        }
        return ids
    }()

    static func isDiscSet(_ game: LibraryGame, library: GameLibrary) -> Bool {
        game.system == .ps1 && FileManager.default.fileExists(atPath: library.romURL(game).appendingPathComponent(NWPS1Set.fileName).path)
    }

    static func isPackedDisc(_ game: LibraryGame, library: GameLibrary) -> Bool {
        game.system == .ps1 && FileManager.default.fileExists(atPath: library.romURL(game).appendingPathComponent("disc.chd").path)
    }

    static func run(_ game: LibraryGame, _ direction: Direction, library: GameLibrary, stop: (() -> Bool)? = nil,
                    progress: NWRetroPack.Progress? = nil) async -> Outcome {
        guard readJournal() == nil else { return .failed(L("Un'operazione precedente non è ancora conclusa: riapri l'app per completarla.")) }
        if let reason = skipReason(game, direction, library: library) { return .skipped(reason) }
        if game.system == .ps1 { return await runDisc(game, direction, library: library, stop: stop, progress: progress) }
        let fm = FileManager.default
        let oldStored = library.storedURL(game)
        let stored = direction == .pack ? library.packedURL(game) : library.romURL(game)
        let temp = stored.deletingLastPathComponent().appendingPathComponent(".retro-" + UUID().uuidString)
        guard hasRoom(for: game.bytes, at: stored.deletingLastPathComponent()) else {
            return .failed(direction == .pack ? L("Spazio insufficiente per comprimere «%@».", game.title) : L("Spazio insufficiente per decomprimere «%@».", game.title))
        }
        var journal = Journal(direction: direction, phase: .writing, id: game.id, temp: temp.path, stored: stored.path, oldStored: oldStored.path)
        guard write(journal) else { return .failed(L("Non riesco a scrivere il registro delle operazioni.")) }

        let member = game.title.components(separatedBy: CharacterSet(charactersIn: "/:\\\0")).joined(separator: "-") + "." + game.system.romExtension
        let written: Bool = await Task.detached(priority: .utility) {
            guard let data = direction == .pack ? (try? Data(contentsOf: oldStored, options: .alwaysMapped))
                                                : NWRetroPack.load(oldStored, limit: 512 * 1024 * 1024)?.0,
                  data.count == game.bytes, NWRetroPack.sha256(data) == game.id else { return false }
            do {
                if direction == .pack { try NWRetroPack.write(data, to: temp, member: member, ext: game.system.romExtension, progress: progress) }
                else { try data.write(to: temp, options: .withoutOverwriting) }
            } catch { return false }
            guard let back = direction == .pack ? NWRetroPack.load(temp, limit: 512 * 1024 * 1024)?.0
                                                : try? Data(contentsOf: temp, options: .uncached) else { return false }
            return back.count == game.bytes && NWRetroPack.sha256(back) == game.id
        }.value
        if stop?() == true {
            try? fm.removeItem(at: temp)
            clearJournal()
            return .cancelled
        }
        guard written, rename(temp.path, stored.path) == 0 else {
            try? fm.removeItem(at: temp)
            clearJournal()
            return .failed(L("«%@» non è stato modificato: il controllo del nuovo file non è riuscito.", game.title))
        }
        journal.phase = .stored
        _ = write(journal)

        if let shown = NWRetroFolders.visibleURL(game.id), shown.pathExtension.lowercased() != "cue" {
            var name = shown.lastPathComponent + ".zip"
            if direction == .unpack {
                let base = shown.pathExtension.lowercased() == "zip" ? shown.deletingPathExtension() : shown
                name = GameSystem.cartridgeExtensions.contains(base.pathExtension.lowercased())
                    ? base.lastPathComponent : base.lastPathComponent + "." + game.system.romExtension
            }
            var target = shown.deletingLastPathComponent().appendingPathComponent(name)
            if fm.fileExists(atPath: target.path) { target = NWStorageLinks.freeName(target) }
            journal.shown = target.path
            journal.oldShown = shown.path
            _ = write(journal)
            do { try fm.copyItem(at: stored, to: target) } catch {
                journal.shown = nil
                journal.oldShown = nil
            }
            if journal.shown != nil { NWRetroFolders.replaceVisible(game.id, with: target) }
        }
        journal.phase = .shown
        _ = write(journal)

        let before = fileBytes(oldStored, or: game.bytes), after = fileBytes(stored, or: game.bytes)
        finish(journal)
        return .done(before: before, after: after)
    }

    private static func fileBytes(_ url: URL, or fallback: Int) -> Int {
        (try? url.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? fallback
    }

    private static func runDisc(_ game: LibraryGame, _ direction: Direction, library: GameLibrary, stop: (() -> Bool)?,
                                progress: NWRetroPack.Progress?) async -> Outcome {
        let fm = FileManager.default
        let folder = library.romURL(game)
        guard let layout = NWPS1Pack.layout(folder) else { return .failed(L("«%@» non è stato modificato: il controllo del nuovo file non è riuscito.", game.title)) }
        let chd = folder.appendingPathComponent("disc.chd")
        let parts = (0..<layout.parts).map { folder.appendingPathComponent("part\($0)") }
        guard hasRoom(for: game.bytes, at: folder) else {
            return .failed(direction == .pack ? L("Spazio insufficiente per comprimere «%@».", game.title) : L("Spazio insufficiente per decomprimere «%@».", game.title))
        }
        let temp = folder.appendingPathComponent(".retro-" + UUID().uuidString)
        var journal = Journal(direction: direction, phase: .writing, id: game.id, temp: temp.path,
                              stored: direction == .pack ? chd.path : folder.path, oldStored: direction == .pack ? folder.path : chd.path)
        journal.oldStoredFiles = direction == .pack ? parts.map(\.path) : [chd.path]
        guard write(journal) else { return .failed(L("Non riesco a scrivere il registro delle operazioni.")) }
        let before = direction == .pack ? game.bytes : fileBytes(chd, or: game.bytes)

        let id = game.id
        let made: [URL]? = await Task.detached(priority: .utility) {
            if direction == .pack { return NWPS1Pack.pack(folder, id: id, to: temp, progress: progress) ? [temp] : nil }
            return NWPS1Pack.unpack(chd, into: folder, id: id, progress: progress)
        }.value
        if stop?() == true {
            try? fm.removeItem(at: temp)
            if direction == .unpack { made?.forEach { try? fm.removeItem(at: $0) } }
            clearJournal()
            return .cancelled
        }
        guard let made else {
            try? fm.removeItem(at: temp)
            clearJournal()
            return .failed(L("«%@» non è stato modificato: il controllo del nuovo file non è riuscito.", game.title))
        }
        if direction == .pack {
            guard Darwin.rename(temp.path, chd.path) == 0 else { try? fm.removeItem(at: temp); clearJournal(); return .failed(L("Non riesco a scrivere il registro delle operazioni.")) }
        } else {
            for (index, file) in made.enumerated() where Darwin.rename(file.path, parts[index].path) != 0 {
                made.forEach { try? fm.removeItem(at: $0) }
                clearJournal()
                return .failed(L("«%@» non è stato modificato: il controllo del nuovo file non è riuscito.", game.title))
            }
        }
        journal.phase = .stored
        _ = write(journal)

        let old = NWRetroFolders.visibleFiles(game.id)
        if let shown = old.first, let consoles = NWStorage.retroGames("ps1") {
            let title = NWRetroFolders.safeName(game.title)
            var created: [URL]?
            if direction == .pack {
                var target = consoles.appendingPathComponent(title + ".chd")
                if fm.fileExists(atPath: target.path) { target = NWStorageLinks.freeName(target) }
                created = (try? fm.copyItem(at: chd, to: target)) != nil ? [target] : nil
            } else {
                created = NWRetroFolders.ps1Files(folder, title: title, folder: consoles)
            }
            if let created {
                journal.shownFiles = created.map(\.path)
                journal.oldShownFiles = old.map(\.path)
                journal.shown = created[0].path
                journal.oldShown = shown.path
                NWRetroFolders.replaceVisible(game.id, with: created)
            }
        }
        journal.phase = .shown
        _ = write(journal)

        let after = direction == .pack ? fileBytes(chd, or: game.bytes) : game.bytes
        finish(journal)
        return .done(before: before, after: after)
    }

    nonisolated static func discNumber(_ title: String) -> (base: String, number: Int)? {
        guard let match = title.range(of: #"\s*\((?:Disc|CD)\s*([1-9])(?:\s+of\s+[1-9])?\)"#, options: [.regularExpression, .caseInsensitive]),
              let digit = title[match].first(where: \.isNumber), let number = Int(String(digit)) else { return nil }
        let base = (title[..<match.lowerBound] + title[match.upperBound...]).trimmingCharacters(in: .whitespaces)
        return base.isEmpty ? nil : (base, number)
    }

    static func discSiblings(_ game: LibraryGame, library: GameLibrary) -> [LibraryGame]? {
        guard game.system == .ps1, let own = discNumber(game.title) else { return nil }
        var byNumber: [Int: LibraryGame] = [:]
        for other in library.games where other.system == .ps1 && !other.isDemo && !isDiscSet(other, library: library) {
            guard let found = discNumber(other.title), found.base == own.base else { continue }
            if byNumber[found.number] != nil { return nil }
            byNumber[found.number] = other
        }
        let ordered = (1...9).prefix { byNumber[$0] != nil }.compactMap { byNumber[$0] }
        return ordered.count >= 2 && ordered.count == byNumber.count ? ordered : nil
    }

    static func joinDiscs(_ discs: [LibraryGame], library: GameLibrary) async -> Outcome {
        let fm = FileManager.default
        guard discs.count >= 2, let first = discs.first, let base = discNumber(first.title)?.base else { return .skipped(L("i dischi non sono tutti nella libreria")) }
        guard readJournal() == nil else { return .failed(L("Un'operazione precedente non è ancora conclusa: riapri l'app per completarla.")) }
        for disc in discs.dropFirst() {
            let saves = (try? fm.contentsOfDirectory(atPath: library.saveFolder(disc).path)) ?? []
            if saves.contains(where: { $0 == "battery.sav" || $0.hasSuffix(".state") }) {
                return .failed(L("«%@» ha salvataggi propri, che andrebbero persi unendo i dischi. Continua a giocarlo così com'è.", disc.title))
            }
        }
        let total = discs.reduce(0) { $0 + $1.bytes }
        let folder = library.romURL(first)
        guard hasRoom(for: total, at: folder) else { return .failed(L("Spazio insufficiente per comprimere «%@».", base)) }
        let set = folder.appendingPathComponent(NWPS1Set.fileName)
        let temp = folder.appendingPathComponent(".retro-" + UUID().uuidString)
        var chds: [URL] = [], scratch: [URL] = []
        for disc in discs {
            let packed = library.romURL(disc).appendingPathComponent("disc.chd")
            if fm.fileExists(atPath: packed.path) { chds.append(packed) }
            else {
                let made = folder.appendingPathComponent(".join-" + UUID().uuidString)
                chds.append(made); scratch.append(made)
            }
        }
        var journal = Journal(direction: .pack, phase: .writing, id: first.id, temp: temp.path, stored: set.path, oldStored: folder.path)
        journal.scratch = scratch.map(\.path)
        journal.oldStoredFiles = []
        guard write(journal) else { return .failed(L("Non riesco a scrivere il registro delle operazioni.")) }
        let before = discs.reduce(0) { $0 + discBytes(library.romURL($1), or: $1.bytes) }

        let pairs = zip(discs, chds).map { (library.romURL($0.0), $0.0.id, $0.1) }
        let ids = discs.map(\.id), sources = chds
        let written = await Task.detached(priority: .utility) { () -> Bool in
            for (source, id, chd) in pairs where !FileManager.default.fileExists(atPath: chd.path) {
                guard NWPS1Pack.pack(source, id: id, to: chd) else { return false }
            }
            return NWPS1Set.write(sources, ids: ids, to: temp)
        }.value
        scratch.forEach { try? fm.removeItem(at: $0) }
        guard written else {
            try? fm.removeItem(at: temp)
            clearJournal()
            return .failed(L("«%@» non è stato modificato: il controllo del nuovo file non è riuscito.", base))
        }
        for (index, disc) in discs.enumerated() where index > 0 {
            guard let text = NWPS1Pack.layout(library.romURL(disc))?.text,
                  (try? Data(text.utf8).write(to: folder.appendingPathComponent(NWPS1Set.layoutName(index + 1)), options: .atomic)) != nil else {
                try? fm.removeItem(at: temp); clearJournal()
                return .failed(L("Non riesco a scrivere il registro delle operazioni."))
            }
        }
        guard Darwin.rename(temp.path, set.path) == 0 else { try? fm.removeItem(at: temp); clearJournal(); return .failed(L("Non riesco a scrivere il registro delle operazioni.")) }
        journal.oldStoredFiles = ((try? fm.contentsOfDirectory(atPath: folder.path)) ?? [])
            .filter { $0 == "disc.chd" || $0.hasPrefix("part") }.map { folder.appendingPathComponent($0).path }
        journal.phase = .stored
        _ = write(journal)

        let old = discs.flatMap { NWRetroFolders.visibleFiles($0.id) }
        if let consoles = NWStorage.retroGames("ps1") {
            var target = consoles.appendingPathComponent(NWRetroFolders.safeName(base) + ".nwdiscs")
            if fm.fileExists(atPath: target.path) { target = NWStorageLinks.freeName(target) }
            if (try? fm.copyItem(at: set, to: target)) != nil {
                journal.shownFiles = [target.path]
                journal.oldShownFiles = old.map(\.path)
                journal.shown = target.path
                NWRetroFolders.replaceVisible(first.id, with: [target])
            }
        }
        journal.phase = .shown
        _ = write(journal)
        library.rename(first.id, to: base)
        for disc in discs.dropFirst() {
            NWRetroFolders.forget(disc.id)
            library.remove(disc.id)
        }
        finish(journal)
        return .done(before: before, after: fileBytes(set, or: total))
    }

    private static func discBytes(_ folder: URL, or fallback: Int) -> Int {
        let chd = folder.appendingPathComponent("disc.chd")
        return FileManager.default.fileExists(atPath: chd.path) ? fileBytes(chd, or: fallback) : fallback
    }

    private static func finish(_ journal: Journal) {
        let fm = FileManager.default
        if let oldFiles = journal.oldStoredFiles {
            let newThere = journal.direction == .pack ? fm.fileExists(atPath: journal.stored)
                                                      : fm.fileExists(atPath: URL(fileURLWithPath: journal.stored).appendingPathComponent("part0").path)
            if newThere { oldFiles.forEach { try? fm.removeItem(atPath: $0) } }
            if let newShown = journal.shownFiles, let oldShown = journal.oldShownFiles, newShown.allSatisfy({ fm.fileExists(atPath: $0) }) {
                for path in oldShown where !newShown.contains(path) { try? fm.removeItem(atPath: path) }
                for parent in Set(oldShown.map { URL(fileURLWithPath: $0).deletingLastPathComponent().path })
                where URL(fileURLWithPath: parent).lastPathComponent != NWStorage.retroFolders["ps1"] { rmdir(parent) }
            }
            clearJournal()
            return
        }
        if journal.oldStored != journal.stored, fm.fileExists(atPath: journal.stored) { try? fm.removeItem(atPath: journal.oldStored) }
        if let old = journal.oldShown, let new = journal.shown, old != new, fm.fileExists(atPath: new) { try? fm.removeItem(atPath: old) }
        clearJournal()
    }

    static func recoverAtLaunch() {
        guard let journal = readJournal() else { return }
        let fm = FileManager.default
        switch journal.phase {
        case .writing:
            try? fm.removeItem(atPath: journal.temp)
            journal.scratch?.forEach { try? fm.removeItem(atPath: $0) }
            if journal.scratch != nil {
                let folder = URL(fileURLWithPath: journal.oldStored)
                try? fm.removeItem(atPath: journal.stored)
                for number in 2...9 { try? fm.removeItem(at: folder.appendingPathComponent(NWPS1Set.layoutName(number))) }
            }
            if journal.oldStoredFiles != nil, let folder = journal.direction == .pack ? URL(fileURLWithPath: journal.oldStored) as URL? : URL(fileURLWithPath: journal.stored) {
                for name in (try? fm.contentsOfDirectory(atPath: folder.path)) ?? [] where name.hasPrefix(".part-") {
                    try? fm.removeItem(at: folder.appendingPathComponent(name))
                }
            }
            clearJournal()
        case .stored where journal.oldStoredFiles != nil, .shown where journal.oldStoredFiles != nil:
            finish(journal)
        case .stored, .shown:
            if let new = journal.shown, journal.phase == .stored {
                try? fm.removeItem(atPath: new)
                var fixed = journal
                if (try? fm.copyItem(atPath: journal.stored, toPath: new)) != nil {
                    NWRetroFolders.replaceVisible(journal.id, with: URL(fileURLWithPath: new))
                } else {
                    fixed.shown = nil
                    fixed.oldShown = nil
                }
                finish(fixed)
            } else {
                finish(journal)
            }
        }
    }
}
#endif
