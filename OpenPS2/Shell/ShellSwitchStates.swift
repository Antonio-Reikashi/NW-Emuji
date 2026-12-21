// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import UIKit

@MainActor
enum ShellSwitchStates {
    static let offered = true
    private static let writesWhenLeft = false
    static let capabilities: ShellSessionCapabilities = offered ? [.quickSave, .quickLoad, .saveSlots] : []

    nonisolated static let resume = 0
    private static let manualReserve: Int64 = 1 << 30, automaticReserve: Int64 = 3 << 30
    private static let usualSize: Int64 = 900 << 20
    private static let automaticInterval: TimeInterval = 120

    private static let queue = DispatchQueue(label: "nw.switch.states", qos: .userInitiated)
    private static var lastAutomatic = Date.distantPast
    private static var busy = false

    nonisolated static func files(titleID: String) -> ShellStateFiles {
        ShellStateFiles(folder: ShellSwitchHost.userRoot.appendingPathComponent("states", isDirectory: true).appendingPathComponent(titleID, isDirectory: true),
                        prefix: "slot", suffix: ".nxstate", resumeName: "resume.nxstate")
    }
    static func files(programID: UInt64) -> ShellStateFiles { files(titleID: ShellSwitchSaves.titleID(programID)) }
    static func file(programID: UInt64, slot: Int) -> URL { files(programID: programID).url(slot) }
    private static func size(_ url: URL) -> Int64 {
        Int64((try? url.resourceValues(forKeys: [.fileSizeKey]))?.fileSize ?? 0)
    }
    private static func hasRoom(programID: UInt64, reserve: Int64) -> Bool {
        let files = files(programID: programID)
        let largest = files.saved.map { size(files.url($0)) }.max() ?? 0
        let needed = (largest > 0 ? largest + largest / 4 : usualSize) + reserve
        let values = try? ShellSwitchHost.userRoot.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey])
        guard let free = values?.volumeAvailableCapacityForImportantUsage else { return true }
        return free >= needed
    }

    private static func removeUnfinished(_ programID: UInt64) {
        let files = (try? FileManager.default.contentsOfDirectory(at: files(programID: programID).folder, includingPropertiesForKeys: nil)) ?? []
        for file in files where file.pathExtension == "part" { try? FileManager.default.removeItem(at: file) }
    }

    private static func playTime(programID: UInt64) -> Int? {
        let files = files(programID: programID)
        ShellPlayClock.adopt("nw.switch.playtime." + ShellSwitchSaves.titleID(programID), files)
        return ShellPlayClock.shared.seconds(files)
    }

    static func slots(programID: UInt64, over controller: UIViewController?) -> ShellManualSlots? {
        guard offered, programID != 0 else { return nil }
        if !busy { removeUnfinished(programID) }
        let files = files(programID: programID)
        ShellPlayClock.adopt("nw.switch.playtime." + ShellSwitchSaves.titleID(programID), files)
        var bank = ShellManualSlots(files: files,
                                    save: { [weak controller] slot, done in save(programID: programID, slot: slot, over: controller, done) },
                                    load: { [weak controller] slot, done in load(programID: programID, slot: slot, over: controller, done) })
        bank.resumeTitle = NXL("Continua da dove eri")
        bank.checksRoom = true
        bank.patience = 600
        bank.check = { slot in
            switch nxc_check_state_version(files.url(slot).path) {
            case Int32(NXC_E_STATE_VERSION): .no(.otherApp)
            case Int32(NXC_E_STATE_DAMAGED), Int32(NXC_E_STATE_STORAGE): .no(.damaged)
            default: .yes
            }
        }
        bank.failure = { _ in nil }
        bank.companions = { [view(files.url($0))] }
        return bank
    }

    static func save(programID: UInt64, slot: Int, over controller: UIViewController?, _ done: @escaping @MainActor (Bool) -> Void) {
        guard offered, programID != 0, !busy else { done(false); return }
        guard hasRoom(programID: programID, reserve: manualReserve) else {
            done(false); explain(Int32(NXC_E_STATE_NO_SPACE), saving: true, over: controller); return
        }
        busy = true
        write(programID: programID, slot: slot) { result in
            busy = false
            if result == Int32(NXC_OK), slot == resume { lastAutomatic = Date() }
            done(result == Int32(NXC_OK))
            if result != Int32(NXC_OK) { explain(result, saving: true, over: controller) }
        }
    }

    private static func write(programID: UInt64, slot: Int, _ finished: @escaping @MainActor (Int32) -> Void) {
        let url = file(programID: programID, slot: slot)
        let seconds = playTime(programID: programID)
        let task = UIApplication.shared.beginBackgroundTask(withName: "nw.switch.state")
        let finished: @MainActor (Int32) -> Void = { result in
            finished(result)
            if task != .invalid { UIApplication.shared.endBackgroundTask(task) }
        }
        queue.async {
            try? FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
            var result = nxc_save_state(url.path)
            if result == Int32(NXC_OK) { result = checkFirst(url, programID: programID) }
            Task { @MainActor [result] in
                report(saving: true)
                guard result == Int32(NXC_OK) else { finished(result); return }
                keepPictures(url, describes: slot == resume, playTime: seconds) { finished(result) }
            }
        }
    }

    nonisolated private static func checkFirst(_ url: URL, programID: UInt64) -> Int32 {
        let build = Bundle.main.infoDictionary?["CFBundleVersion"] as? String ?? ""
        let key = "nw.switch.states.checked." + ShellSwitchSaves.titleID(programID)
        guard UserDefaults.standard.string(forKey: key) != build else { return Int32(NXC_OK) }
        let found = nxc_check_state(url.path, nil)
        let usable: Set<Int32> = [Int32(NXC_OK), Int32(NXC_E_STATE_SAVE_DATA), Int32(NXC_E_STATE)]
        guard usable.contains(found) else {
            nxc_note("state not usable after saving: \(found), \(String(cString: nxc_last_error()))")
            try? FileManager.default.removeItem(at: url)
            return Int32(NXC_E_UNSUPPORTED)
        }
        if found == Int32(NXC_OK) { UserDefaults.standard.set(build, forKey: key) }
        return Int32(NXC_OK)
    }

    nonisolated static func view(_ state: URL) -> URL { state.appendingPathExtension("view.jpg") }
    private static func keepPictures(_ url: URL, describes: Bool, playTime: Int?, _ done: @escaping @MainActor () -> Void) {
        if describes {
            let stamp = ShellSlotMetadata.stamp(.nx)
            try? ShellSlotMetadata(label: nil, savedAt: ShellSlotMetadata.timestamp(Date()), gameTitle: ShellSwitchSession.current?.title,
                                   playTime: playTime, engine: stamp.0, stateFormat: stamp.1).write(url)
        }
        guard let session = ShellSwitchSession.current else { done(); return }
        session.snapshot { image in
            defer { done() }
            let small = ShellSlotMetadata.picture(url)
            guard let image, image.size.width > 0, image.size.height > 0 else {
                for old in describes ? [small, view(url)] : [view(url)] { try? FileManager.default.removeItem(at: old) }
                return
            }
            try? image.jpegData(compressionQuality: 0.85)?.write(to: view(url), options: .atomic)
            guard describes else { return }
            let width = min(320, image.size.width)
            let size = CGSize(width: width, height: width * image.size.height / image.size.width)
            let format = UIGraphicsImageRendererFormat(); format.scale = 1; format.opaque = true
            let jpeg = UIGraphicsImageRenderer(size: size, format: format).jpegData(withCompressionQuality: 0.8) { _ in image.draw(in: CGRect(origin: .zero, size: size)) }
            try? jpeg.write(to: small, options: .atomic)
        }
    }

    static func saveAutomatically(programID: UInt64) {
        guard offered, writesWhenLeft, programID != 0, !busy, Date().timeIntervalSince(lastAutomatic) > automaticInterval,
              ProcessInfo.processInfo.thermalState != .critical,
              hasRoom(programID: programID, reserve: automaticReserve) else { return }
        busy = true
        write(programID: programID, slot: resume) { result in
            busy = false
            switch result {
            case Int32(NXC_OK): lastAutomatic = Date()
            case Int32(NXC_E_STATE_VIDEO), Int32(NXC_E_STATE_GAME_SAVING): tryLater(programID: programID)
            default: break
            }
        }
    }

    private static var later: Task<Void, Never>?
    private static func tryLater(programID: UInt64) {
        later?.cancel()
        later = Task {
            while !Task.isCancelled {
                try? await Task.sleep(for: .seconds(5))
                guard !Task.isCancelled, let session = ShellSwitchSession.current, session.programID == programID else { return }
                guard UIApplication.shared.applicationState == .active, !session.pauseMenuVisible, !busy else { continue }
                saveAutomatically(programID: programID)
                return
            }
        }
    }

    static func load(programID: UInt64, slot: Int, over controller: UIViewController?, _ done: @escaping @MainActor (Bool) -> Void) {
        let url = file(programID: programID, slot: slot)
        guard offered, programID != 0, !busy, FileManager.default.fileExists(atPath: url.path) else { done(false); return }
        busy = true
        queue.async {
            var info = nxc_state_info()
            let result = nxc_check_state(url.path, &info)
            Task { @MainActor in
                let finish: @MainActor (Bool) -> Void = { ok in busy = false; done(ok) }
                guard result == Int32(NXC_OK) else { finish(false); explain(result, saving: false, over: controller); return }
                var notes: [String] = []
                if info.other_language != 0 {
                    notes.append(NXL("Il gioco resterà nella lingua che aveva quando hai salvato lo stato, finché non lo riavvii."))
                }
                if info.changed_saves > 0 {
                    notes.append(NXL("I salvataggi del gioco sono cambiati dopo questo stato. Caricandolo restano come sono, ma il prossimo salvataggio del gioco li sostituirà. Prima di caricare ne conservo una copia in Salvataggi."))
                }
                notes.insert(slot == resume ? NXL("Quello che hai fatto dopo questo stato o dopo l'ultimo salvataggio del gioco andrà perso.")
                                            : NXL("Il momento attuale prende il posto di «Continua da dove eri», così puoi tornarci."), at: 0)
                let go: @MainActor () -> Void = {
                    keepPresent(programID: programID, unless: slot == resume, over: controller) { ready in
                        guard ready else { finish(false); return }
                        guard info.changed_saves > 0 else { start(url, programID: programID, over: controller, finish); return }
                        keepSaves(programID: programID) { kept in
                            if kept { start(url, programID: programID, over: controller, finish) } else {
                                finish(false)
                                show(NXL("Non sono riuscito a conservare una copia dei salvataggi, quindi lo stato non è stato caricato."), saving: false, over: controller)
                            }
                        }
                    }
                }
                guard let top = top(over: controller) else { finish(false); return }
                let alert = UIAlertController(title: L("Carica stato"), message: notes.joined(separator: "\n\n"), preferredStyle: .alert)
                alert.addAction(UIAlertAction(title: L("Annulla"), style: .cancel) { _ in finish(false) })
                alert.addAction(UIAlertAction(title: L("Carica stato"), style: slot == resume ? .destructive : .default) { _ in go() })
                top.present(alert, animated: true)
            }
        }
    }

    private static func keepPresent(programID: UInt64, unless loadsIt: Bool, over controller: UIViewController?, _ done: @escaping @MainActor (Bool) -> Void) {
        guard !loadsIt else { done(true); return }
        let ask: @MainActor (Int32) -> Void = { result in
            nxc_note("present moment not saved before a load: \(result)")
            guard let top = top(over: controller) else { done(false); return }
            let message = reason(result, saving: true) + "\n\n" + NXL("Se carichi lo stato adesso, quello che hai fatto dopo l'ultimo salvataggio andrà perso.")
            let alert = UIAlertController(title: L("Carica stato"), message: message, preferredStyle: .alert)
            alert.addAction(UIAlertAction(title: L("Annulla"), style: .cancel) { _ in done(false) })
            alert.addAction(UIAlertAction(title: L("Carica stato"), style: .destructive) { _ in done(true) })
            top.present(alert, animated: true)
        }
        guard hasRoom(programID: programID, reserve: manualReserve) else { ask(Int32(NXC_E_STATE_NO_SPACE)); return }
        write(programID: programID, slot: resume) { result in
            if result == Int32(NXC_OK) { done(true) } else { ask(result) }
        }
    }

    private static func keepSaves(programID: UInt64, _ done: @escaping @MainActor (Bool) -> Void) {
        let saves = ShellSaves.shared
        guard let locator = saves.currentLocator() else { done(false); return }
        let library = ShellSaveConsoleLibrary(cache: saves.identities, backups: saves.backups, only: [locator]), vault = saves.vault
        let id = ShellSwitchSaves.titleID(programID), title = ShellSwitchSession.current?.title ?? locator.title
        saves.queue.async {
            let kept = library.game(for: locator).map { found in
                let game = ShellSaveCopies.Game(key: found.key, console: ShellConsole.nx.rawValue, id: id, title: title)
                guard let places = ShellSaveCopies.places(game) else { return false }
                return (try? ShellSaveCopies(vault: vault.root).make(game, parts: places)) != nil
            } ?? false
            DispatchQueue.main.async { saves.changed(); done(kept) }
        }
    }

    private static func start(_ url: URL, programID: UInt64, over controller: UIViewController?, _ done: @escaping @MainActor (Bool) -> Void) {
        let rate = ShellSwitchSession.current?.readFPS().fps ?? 30
        queue.async {
            let result = nxc_load_state(url.path)
            if result == Int32(NXC_OK) { ShellSwitchHost.forgetProgress() }
            Task { @MainActor in
                if result == Int32(NXC_OK) {
                    ShellSwitchSession.current?.holdPicture(UIImage(contentsOfFile: view(url).path) ?? ShellSlotMetadata.thumbnail(ShellSlotMetadata.picture(url)), rate: rate)
                }
                if result == Int32(NXC_OK) { ShellPlayClock.shared.take(ShellSlotMetadata.read(url).playTime, files(programID: programID)) }
                done(result == Int32(NXC_OK))
                if result != Int32(NXC_OK) { explain(result, saving: false, over: controller) } else { tellIfFailed(programID: programID, over: controller) }
            }
        }
    }

    private static func tellIfFailed(programID: UInt64, over controller: UIViewController?) {
        Task {
            var settled = 0
            var waited = 0
            while waited < 60 {
                try? await Task.sleep(for: .seconds(1))
                guard let session = ShellSwitchSession.current, session.programID == programID else { return }
                if !session.pauseMenuVisible { waited += 1 }
                if nxc_state_load_failed() != 0 {
                    report(saving: false)
                    show(NXL("Lo stato non ha potuto riprendere, quindi il gioco è ripartito dall'inizio. I suoi salvataggi ci sono ancora."), saving: false, over: controller)
                    return
                }
                if ShellSwitchHost.readProgress().stage == Int32(NXC_STAGE_RUNNING) { settled += 1 }
                if settled >= 2 { report(saving: false); return }
            }
        }
    }

    private static func report(saving: Bool) {
        var figures = nxc_state_report()
        guard nxc_get_state_report(&figures) == Int32(NXC_OK) else { return }
        ShellDiagnostics.stateResult = Int(figures.result)
    }

    private static func top(over controller: UIViewController?) -> UIViewController? {
        guard var top = controller else { return nil }
        while let next = top.presentedViewController, !next.isBeingDismissed { top = next }
        return top
    }

    static func reason(_ result: Int32, saving: Bool) -> String {
        switch result {
        case Int32(NXC_E_STATE_BUSY):
            return L("Non è stato possibile salvare lo stato in questo momento. Riprova tra qualche istante.")
        case Int32(NXC_E_STATE_VIDEO): return NXL("Non si può salvare lo stato durante un filmato. Riprova quando è finito.")
        case Int32(NXC_E_STATE_APPLET): return NXL("Chiudi prima la schermata della console aperta nel gioco.")
        case Int32(NXC_E_STATE_NETWORK): return NXL("Non si può salvare lo stato mentre il gioco usa la rete.")
        case Int32(NXC_E_STATE_GAME_SAVING): return NXL("Il gioco sta salvando i suoi dati. Riprova tra qualche istante.")
        case Int32(NXC_E_STATE_NO_SPACE): return NXL("Non c'è abbastanza spazio libero per lo stato. Elimina qualche stato o libera spazio sul dispositivo.")
        case Int32(NXC_E_STATE_MEMORY) where saving: return NXL("In questo momento la memoria libera non basta per salvare lo stato. Riprova più tardi.")
        case Int32(NXC_E_STATE_SAVE_DATA): return NXL("I salvataggi che il gioco usava non ci sono più: questo stato non può essere caricato.")
        case Int32(NXC_E_STATE_GAME_VERSION): return NXL("Questo stato è stato creato con un'altra versione del gioco e non può essere caricato.")
        case Int32(NXC_E_STATE_VERSION): return NXL("Questo stato è stato creato con un'altra versione dell'app e non può essere caricato.")
        case Int32(NXC_E_STATE_WRONG_GAME):
            return L("Questo stato appartiene a un'altra versione dell'app o a un altro gioco e non può essere caricato.")
        case Int32(NXC_E_STATE_DAMAGED), Int32(NXC_E_STATE_STORAGE):
            return saving ? L("Non è stato possibile scrivere il file dello stato.") : L("Non è stato possibile leggere il file dello stato.")
        case Int32(NXC_E_UNSUPPORTED):
            return L("Per questo gioco gli stati non sono ancora disponibili. Usa il salvataggio del gioco.")
        default: return saving ? L("Salvataggio non riuscito.") : L("Caricamento non riuscito.")
        }
    }

    private static func explain(_ result: Int32, saving: Bool, over controller: UIViewController?) {
        let detail = result == Int32(NXC_E_STATE_NO_SPACE) ? "storage is short" : String(cString: nxc_last_error())
        nxc_note("state \(saving ? "not saved" : "not loaded"): \(result), \(detail)")
        show(reason(result, saving: saving), saving: saving, over: controller)
    }

    private static func show(_ message: String, saving: Bool, over controller: UIViewController?) {
        guard let top = top(over: controller) else { return }
        let alert = UIAlertController(title: L(saving ? "Salva stato" : "Carica stato"), message: message, preferredStyle: .alert)
        alert.addAction(UIAlertAction(title: L("OK"), style: .default))
        top.present(alert, animated: true)
    }
}
