// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

enum ShellStateLoad: Equatable, Sendable {
    case yes
    case after(ShellStateNote)
    case no(ShellStateNote)

    var loadable: Bool { if case .no = self { false } else { true } }
    var note: ShellStateNote? {
        switch self {
        case .yes: nil
        case .after(let note), .no(let note): note
        }
    }
}

enum ShellStateNote: Equatable, Sendable {
    case restartsWithEmujiBIOS, restartsWithConsoleBIOS
    case restartsWithOtherBIOS(String)
    case otherBIOS(String, here: Bool)
    case needsConsoleBIOS(String)
    case otherEmujiBIOS
    case olderApp, newerApp, otherApp, otherEngine
    case damaged, missing
    case otherGame(String)
    case otherEdition(String)
    case otherFile(String)
    case changedGame
    case changedGameOrBIOS
    case missingDisc(Int)
    case option(String, String, String)
    case importAgain
    case changedContents
    case unreadable
    case damagedAndRestarted
    case memoryCardBusy, notReady, noAnswer, replaced
    case text(String)

    var text: String {
        func t(_ key: String, _ arguments: CVarArg...) -> String {
            let format = NSLocalizedString(key, comment: "")
            return arguments.isEmpty ? format : String(format: format, arguments: arguments)
        }
        switch self {
        case .restartsWithEmujiBIOS: return t("Il gioco si riavvia con il BIOS di Emuji, quello con cui è stato salvato lo stato.")
        case .restartsWithConsoleBIOS: return t("Il gioco si riavvia con il BIOS della console, quello con cui è stato salvato lo stato.")
        case .restartsWithOtherBIOS(let name):
            return t("Il gioco si riavvia con il BIOS della console. Lo stato è stato salvato con un altro BIOS (%@): di solito si carica lo stesso, ma il gioco può bloccarsi o avere difetti.", name)
        case .otherBIOS(let name, here: true):
            return t("Salvato con un altro BIOS della console (%@). Di solito si carica lo stesso; se il gioco si blocca, scegli quel BIOS in Console › PlayStation 2 e riavvia il gioco.", name)
        case .otherBIOS(let name, here: false):
            return t("Salvato con un altro BIOS della console (%@). Di solito si carica lo stesso; se il gioco si blocca, importa quel BIOS in Console › PlayStation 2.", name)
        case .needsConsoleBIOS(let name):
            return t("Salvato con il BIOS della console (%@), che qui manca. Per caricarlo, importa quel BIOS in Console › PlayStation 2.", name)
        case .otherEmujiBIOS: return t("Salvato con un'altra versione del BIOS di Emuji, diversa da quella di quest'app. Riparti dal salvataggio del gioco.")
        case .olderApp: return t("Salvato con una versione precedente dell'app, che questa non sa più leggere. Riparti dal salvataggio del gioco, poi salva un nuovo stato.")
        case .newerApp: return t("Salvato con una versione più recente dell'app. Aggiorna l'app per caricarlo.")
        case .otherApp: return t("Salvato con un'altra versione dell'app. Se era più recente, aggiorna l'app; altrimenti riparti dal salvataggio del gioco.")
        case .otherEngine: return t("Salvato con un'altra app: qui non si può caricare. Aprilo con quella.")
        case .damaged: return t("Il file è incompleto o danneggiato. Se hai un'esportazione dei salvataggi importala di nuovo, altrimenti elimina lo stato.")
        case .missing: return t("Il file dello stato non c'è più.")
        case .otherGame(let name): return name.isEmpty ? t("Appartiene a un altro gioco. Avvia quello per caricarlo.") : t("Appartiene a un altro gioco (%@). Avvia quello per caricarlo.", name)
        case .otherEdition(let name): return t("Salvato con un'altra versione, regione o disco del gioco (%@). Avvia quella per caricarlo.", name)
        case .otherFile(let name): return t("Salvato giocando con un altro file dello stesso gioco, «%@». Avvia quel file per caricarlo o, se lo hai rinominato, ridagli quel nome.", name)
        case .changedGame: return t("Salvato con un altro file del gioco: un'altra versione, una traduzione o una modifica. Serve di nuovo quel file.")
        case .changedGameOrBIOS: return t("Salvato con un altro file del gioco o con un altro BIOS della console. Servono di nuovo quelli.")
        case .missingDisc(let number): return t("Salvato con il disco %ld, che non c'è nella libreria. Importa anche quel disco.", number)
        case .option(let name, let now, let needed): return t("Non si carica con «%@» su «%@». Scegli «%@» nelle impostazioni della console e riavvia il gioco.", name, now, needed)
        case .importAgain: return t("Quest'app ora può leggerlo: importa di nuovo il file dei salvataggi per usarlo.")
        case .changedContents: return t("Il gioco in memoria non è quello dello stato. Succede se dopo averlo salvato hai aggiunto o tolto un aggiornamento o un contenuto aggiuntivo: rimetti il gioco com'era.")
        case .unreadable: return t("Il file è intero, ma il suo contenuto non si può caricare: di solito viene da un'altra versione dell'app. Riparti dal salvataggio del gioco.")
        case .damagedAndRestarted: return t("Il contenuto dello stato è danneggiato e il gioco è ripartito dall'inizio. I suoi salvataggi ci sono ancora.")
        case .memoryCardBusy: return t("Il gioco sta usando la memory card. Aspetta qualche secondo e riprova.")
        case .notReady: return t("Il gioco non è ancora pronto: riprova fra poco.")
        case .noAnswer: return t("Il gioco non ha risposto in tempo. Riprova.")
        case .replaced: return t("Lo stato è appena stato sostituito da uno nuovo. Riprova.")
        case .text(let text): return text
        }
    }
}

enum ShellStateCheck {
    static func stamp(_ system: String, engine: String?, format: String?) -> ShellStateNote? {
        let own = ShellSaveFormat.stamp(system)
        if let engine, engine != own.engine { return .otherEngine }
        guard let format, format != own.format else { return nil }
        switch system {
        case "ps2":
            if ShellSaveFormat.StateFormat.ps2Compatible(format) { return nil }
            let parts = format.split(separator: "-")
            guard parts.count >= 2, parts[0] == "p2s", let theirs = UInt32(parts[1], radix: 16) else { return .otherApp }
            return ps2(version: theirs) ?? .otherEmujiBIOS
        case "vita":
            if ShellSaveFormat.StateFormat.vitaCompatible(format) { return nil }
            return vita(ShellSaveFormat.StateFormat.vitaNumber(format), ours: own.format.flatMap(ShellSaveFormat.StateFormat.vitaNumber))
        case "nx": return nil
        default: return .otherApp
        }
    }
    private static func vita(_ theirs: Int?, ours: Int?) -> ShellStateNote {
        guard let theirs, let ours, theirs != ours else { return .otherApp }
        return theirs > ours ? .newerApp : .olderApp
    }

    static func shortened(size: Int64, recorded: Int64?, written: (state: Date, record: Date)) -> Bool {
        guard let recorded else { return false }
        return size < recorded && written.state <= written.record
    }

    struct PS2State: Equatable, Sendable {
        var version: UInt32
        var bios: String
        var checksum: UInt32
        var emuji: UInt64?
    }
    struct PS2Now: Sendable {
        var emuji: Bool
        var bios: String?
        var checksum: UInt32?
        var imported: [String] = []
        var ownEmuji: UInt64?
        var refusedEmuji: Set<UInt64> = []
    }
    static let ps2Converted: Set<UInt32> = [0x9A2C, 0x9A34]

    static func ps2(version theirs: UInt32) -> ShellStateNote? {
        let ours = UInt32(ShellSaveFormat.StateFormat.ps2.dropFirst(4), radix: 16) ?? 0
        if theirs >> 16 == ours >> 16, theirs <= ours { return nil }
        if ps2Converted.contains(theirs >> 16) { return nil }
        return theirs > ours ? .newerApp : .olderApp
    }
    static func ps2(_ state: PS2State?, now: PS2Now) -> ShellStateLoad {
        guard let state else { return .no(.damaged) }
        if let note = ps2(version: state.version) { return .no(note) }
        if let emuji = state.emuji {
            if now.refusedEmuji.contains(emuji) || now.ownEmuji.map({ $0 != emuji }) ?? false { return .no(.otherEmujiBIOS) }
            return now.emuji ? .yes : .after(.restartsWithEmujiBIOS)
        }
        let name = biosName(state.bios)
        guard let bios = now.bios else { return .no(.needsConsoleBIOS(name)) }
        if now.emuji { return same(bios, state.bios) ? .after(.restartsWithConsoleBIOS) : .after(.restartsWithOtherBIOS(name)) }
        if now.checksum.map({ $0 == state.checksum }) ?? same(bios, state.bios) { return .yes }
        return .after(.otherBIOS(name, here: now.imported.contains { same($0, state.bios) }))
    }
    private static func same(_ a: String, _ b: String) -> Bool { a.split(separator: " ") == b.split(separator: " ") }
    static func biosName(_ description: String) -> String {
        let words = description.split(separator: " ").map(String.init)
        guard words.count >= 2, words[1].hasPrefix("v"), let bracket = words[1].firstIndex(of: "(") else { return words.joined(separator: " ") }
        let date = words[1][bracket...].trimmingCharacters(in: CharacterSet(charactersIn: "()"))
        return words[0] + " " + words[1][..<bracket] + ", " + date
    }
    static func ps2(problem: String) -> ShellStateNote {
        switch problem {
        case "busy": return .memoryCardBusy
        case "changed": return .replaced
        case "missing": return .missing
        case "no-game", "": return .notReady
        default: break
        }
        if problem.contains("memory card is busy") { return .memoryCardBusy }
        if problem.contains("another version of the Emuji BIOS") { return .otherEmujiBIOS }
        if problem.contains("created with ARMSX2 version") { return .otherApp }
        if problem.contains("corruption in") { return .damagedAndRestarted }
        return problem.contains("zip error") || problem.contains("components") || problem.contains("version indicator") ? .damaged : .unreadable
    }

    private final class Failed: @unchecked Sendable {
        private let lock = NSLock()
        private var notes: [String: ShellStateLoad] = [:]
        subscript(key: String) -> ShellStateLoad? {
            get { lock.withLock { notes[key] } }
            set { lock.withLock { notes[key] = newValue } }
        }
    }
    private static let failed = Failed()
    private static func key(_ url: URL) -> String? {
        guard let values = try? FileManager.default.attributesOfItem(atPath: url.path) else { return nil }
        return "\(url.path)|\((values[.modificationDate] as? Date)?.timeIntervalSince1970 ?? 0)|\(values[.size] as? Int64 ?? 0)"
    }
    static func remember(_ url: URL, _ note: ShellStateNote?) {
        let lasting: ShellStateLoad
        switch note {
        case .damagedAndRestarted, .damaged: lasting = .no(.damaged)
        case .otherApp: lasting = .no(.otherApp)
        case .unreadable: lasting = .after(.unreadable)
        default: return
        }
        if let key = key(url) { failed[key] = lasting }
    }
    static func remembered(_ url: URL) -> ShellStateLoad? { key(url).flatMap { failed[$0] } }

    private struct Head {
        let handle: FileHandle
        let size: UInt64
        init?(_ url: URL) {
            guard let handle = try? FileHandle(forReadingFrom: url), let size = try? handle.seekToEnd() else { return nil }
            self.handle = handle; self.size = size
        }
        func bytes(_ offset: UInt64, _ count: Int) -> [UInt8]? {
            guard offset <= size, UInt64(count) <= size - offset, (try? handle.seek(toOffset: offset)) != nil,
                  let data = try? handle.read(upToCount: count), data.count == count else { return nil }
            return [UInt8](data)
        }
        func number(_ offset: UInt64, _ count: Int) -> UInt64? { bytes(offset, count)?.reversed().reduce(0) { $0 << 8 | UInt64($1) } }
        func text(_ offset: UInt64, _ count: Int) -> String? { bytes(offset, count).map { String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self) } }
        func close() { try? handle.close() }
    }

    static let pspOldest = 4
    static func psp(_ url: URL) -> ShellStateLoad {
        guard let head = Head(url) else { return .no(.missing) }
        defer { head.close() }
        guard let revision = head.number(0, 4), let expected = head.number(8, 4), head.size >= 48 else { return .no(.damaged) }
        if revision < UInt64(pspOldest) { return .no(revision == 0 ? .damaged : .olderApp) }
        let start: UInt64 = revision >= 5 ? 48 + 128 : 48
        return head.size >= start && head.size - start == expected ? .yes : .no(.damaged)
    }

    static let dolphinVersion: UInt32 = 192, dolphinHead = 1
    static func dolphin(_ url: URL, gameID: String?) -> ShellStateLoad {
        guard let head = Head(url) else { return .no(.missing) }
        defer { head.close() }
        guard let game = head.text(0, 6), !game.isEmpty, let packed = head.number(8, 4) else { return .no(.damaged) }
        if let gameID, game != gameID.prefix(6) { return .no(game.prefix(3) == gameID.prefix(3) ? .otherEdition(game) : .otherGame(game)) }
        if packed != 0 { return .no(.olderApp) }
        guard let cookie = head.number(24, 4), let length = head.number(28, 4), length < 4096 else { return .no(.damaged) }
        let version = UInt32(truncatingIfNeeded: cookie) &- 0xBAAD_BABE
        guard version < 100_000 else { return .no(.damaged) }
        if version != dolphinVersion { return .no(version > dolphinVersion ? .newerApp : .olderApp) }
        var offset = 32 + length
        guard head.number(offset, 2) == UInt64(dolphinHead), let compression = head.number(offset + 2, 2) else { return .no(.damaged) }
        offset += 16
        guard compression == 1 else { return compression == 0 && head.size > offset ? .yes : .no(.damaged) }
        guard head.size > offset else { return .no(.damaged) }
        while offset < head.size {
            guard let block = head.number(offset, 4), block > 0, block < 1 << 31, block <= head.size - offset - 4 else { return .no(.damaged) }
            offset += 4 + block
        }
        return .yes
    }

    static func title3DS(_ url: URL) -> String? {
        guard let head = Head(url) else { return nil }
        defer { head.close() }
        return head.text(0, 3) == "CST" ? head.number(4, 8).map { String(format: "%016llx", $0) } : nil
    }

    static let vitaFormats = 2...3, vitaBase = "vita3k-b90e7630-"
    static func vita(_ url: URL, titleID: String) -> ShellStateLoad {
        guard let head = Head(url) else { return .no(.missing) }
        defer { head.close() }
        guard head.text(0, 8) == "NWVSTATE", let format = head.number(8, 4) else { return .no(.damaged) }
        if format < UInt64(vitaFormats.lowerBound) { return .no(.olderApp) }
        if format > UInt64(vitaFormats.upperBound) { return .no(.newerApp) }
        if format >= 3, head.size < 36 || head.text(head.size - 24, 4) != "CHEK" || head.number(head.size - 16, 8) != 8 { return .no(.damaged) }
        guard head.text(12, 4) == "HEAD", let length = head.number(28, 4), length <= 4096, let revision = head.text(32, Int(length)),
              let count = head.number(32 + length, 4), count <= 4096, let title = head.text(36 + length, Int(count)) else { return .no(.damaged) }
        if !revision.hasPrefix(vitaBase) { return .no(.otherApp) }
        return title == titleID ? .yes : .no(.otherGame(title))
    }
    static func vita(problem: String) -> ShellStateNote? {
        if problem.contains("belongs to") { return .otherGame("") }
        if problem.contains("older version") { return .olderApp }
        if problem.contains("newer version") { return .newerApp }
        if problem.contains("comes from engine") || problem.contains("doesn't know") || problem.contains("this version") { return .otherApp }
        if problem.contains("damaged") || problem.contains("could not be read") || problem.contains("not a PS Vita state") { return .damaged }
        if problem.contains("code loaded since") || problem.contains("allocated") { return .changedContents }
        return nil
    }

    static func code(_ status: Int, otherGame: ShellStateNote) -> ShellStateLoad {
        switch status {
        case 0: .yes
        case 1: .no(.missing)
        case 2: .no(.damaged)
        case 3: .no(otherGame)
        case 4: .no(.otherApp)
        case 5: .no(.changedGame)
        default: .yes
        }
    }
}
