// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import UIKit

@MainActor
enum ShellWiiUStates {
    static let capabilities: ShellSessionCapabilities = [.quickSave, .quickLoad, .saveSlots]
    nonisolated static let quickSlot = 0
    private static let usualSize: Int64 = 230 << 20
    private static var busy = false

    nonisolated static func files(titleID: UInt64) -> ShellStateFiles {
        ShellStateFiles(folder: ShellWiiUHost.dataRoot.appendingPathComponent("states", isDirectory: true)
                            .appendingPathComponent(String(format: "%016llX", titleID), isDirectory: true),
                        prefix: "slot", suffix: ".wiiustate", resumeName: "quick.wiiustate")
    }

    nonisolated static func check(_ url: URL, titleID: UInt64) -> ShellStateLoad {
        var info = wiiuc_state_summary()
        guard wiiuc_state_info(url.path, &info) == 0 else { return .no(.damaged) }
        if info.title_id != titleID { return .no(.text(WL("Questo stato appartiene a un altro gioco."))) }
        if info.loadable == 0 {
            return .no(.text(WL("Questo stato è stato creato da un'altra versione di NW-Emuji e non può essere caricato.")))
        }
        return .yes
    }

    static func slots(_ session: ShellWiiUSession) -> ShellManualSlots? {
        let titleID = session.titleID
        guard titleID != 0 else { return nil }
        let files = files(titleID: titleID)
        removeUnfinished(files)
        var bank = ShellManualSlots(files: files,
                                    save: { [weak session] slot, done in save(session, slot: slot, done) },
                                    load: { [weak session] slot, done in load(session, slot: slot, done) })
        bank.usualSize = usualSize
        bank.patience = 60
        bank.check = { check(files.url($0), titleID: titleID) }
        bank.failure = { _ in nil }
        return bank
    }

    private static func removeUnfinished(_ files: ShellStateFiles) {
        guard !busy else { return }
        let names = (try? FileManager.default.contentsOfDirectory(at: files.folder, includingPropertiesForKeys: nil)) ?? []
        for file in names where file.pathExtension == "part" || file.pathExtension == "tmp" { try? FileManager.default.removeItem(at: file) }
    }

    static func save(_ session: ShellWiiUSession?, slot: Int, _ done: @escaping @MainActor (Bool) -> Void) {
        guard let session, session.titleID != 0, !busy else { done(false); return }
        let files = files(titleID: session.titleID)
        busy = true
        let url = files.url(slot)
        let task = UIApplication.shared.beginBackgroundTask(withName: "nw.wiiu.state")
        ShellWiiUHost.coreQueue.async {
            try? FileManager.default.createDirectory(at: url.deletingLastPathComponent(), withIntermediateDirectories: true)
            let result = wiiuc_save_state(url.path)
            Task { @MainActor in
                let finish: @MainActor (Bool) -> Void = { ok in
                    busy = false
                    done(ok)
                    if task != .invalid { UIApplication.shared.endBackgroundTask(task) }
                }
                guard result == 0 else { finish(false); explain(result, saving: true); return }
                keepPicture(url, session) { finish(true) }
            }
        }
    }

    static func load(_ session: ShellWiiUSession?, slot: Int, _ done: @escaping @MainActor (Bool) -> Void) {
        guard let session, session.titleID != 0, !busy else { done(false); return }
        let url = files(titleID: session.titleID).url(slot)
        guard FileManager.default.fileExists(atPath: url.path) else { done(false); return }
        busy = true
        ShellWiiUHost.coreQueue.async {
            let result = wiiuc_load_state(url.path)
            Task { @MainActor in
                busy = false
                done(result == 0)
                if result != 0 { explain(result, saving: false) }
            }
        }
    }

    private static func explain(_ result: Int32, saving: Bool) {
        let text: String
        switch result {
        case Int32(WIIUC_E_NOT_NOW): text = WL("Il gioco non può essere fermato in questo momento. Riprova tra qualche secondo.")
        case Int32(WIIUC_E_STATE_BUILD): text = WL("Questo stato è stato creato da un'altra versione di NW-Emuji e non può essere caricato.")
        case Int32(WIIUC_E_STATE_TITLE): text = WL("Questo stato appartiene a un altro gioco.")
        default: text = saving ? WL("Lo stato non è stato salvato.") : L("Lo stato non è stato caricato.")
        }
        ShellState.shared.notify(text)
    }

    private static func keepPicture(_ url: URL, _ session: ShellWiiUSession, _ done: @escaping @MainActor () -> Void) {
        session.snapshot { image in
            defer { done() }
            let small = ShellSlotMetadata.picture(url)
            guard let image, image.size.width > 0, image.size.height > 0 else {
                try? FileManager.default.removeItem(at: small)
                return
            }
            let width = min(320, image.size.width)
            let size = CGSize(width: width, height: width * image.size.height / image.size.width)
            let format = UIGraphicsImageRendererFormat()
            format.scale = 1
            format.opaque = true
            let jpeg = UIGraphicsImageRenderer(size: size, format: format).jpegData(withCompressionQuality: 0.8) { _ in
                image.draw(in: CGRect(origin: .zero, size: size))
            }
            try? jpeg.write(to: small, options: .atomic)
        }
    }
}
