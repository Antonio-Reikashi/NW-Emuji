// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Darwin
import Foundation
import SwiftUI

enum ShellCompressFormat: String, Sendable {
#if NW_NOSWITCH
    case chd = "CHD", z3ds = "Z3DS", rvz = "RVZ", nwpk = "NWPK", znup = "PACK", zip = "ZIP", wua = "WUA", zar = "ZAR"
#else
    case chd = "CHD", z3ds = "Z3DS", rvz = "RVZ", nwpk = "NWPK", znup = "ZNUP", zip = "ZIP", wua = "WUA", zar = "ZAR"
#endif
}

struct ShellCompressTarget: Identifiable, Sendable, Equatable {
    enum Kind: Sendable, Equatable { case disc, threeDS, dolphin, vita, nx, retro, wii, wiiu, x360 }
    let kind: Kind
    let format: ShellCompressFormat
    let source: URL
    let destination: URL
    let title: String
    let libraryID: String
    let newLibraryID: String
    var magic: String = ""
    var expand = false
    var expandedBytes: Int64 = 0
    var parts: [String] = []
    var id: String { source.path }
}

extension ShellCompressTarget {
    static let tempSuffix = ".nwtmp"

    static func disc(_ game: NWPlayerGame) -> ShellCompressTarget? {
        let url = game.url, ext = url.pathExtension.lowercased()
        let format: ShellCompressFormat, newExt: String, kind: Kind
        switch game.system {
        case .ps2, .psp, .xbox:
            guard ext == "iso" || ext == "xiso", let size = fileSize(url), size > 0, size % 2048 == 0 else { return nil }
            format = .chd; newExt = "chd"; kind = .disc
        case .gc:
#if NW_DOLPHIN_RVZ
            guard ["iso", "gcm", "ciso", "gcz", "wia"].contains(ext) else { return nil }
            format = .rvz; newExt = "rvz"; kind = .dolphin
#else
            return nil
#endif
        case .wii:
            guard ext == "rvz", NWCRvzState(url.path, nil) == 0 else { return nil }
            return ShellCompressTarget(kind: .wii, format: .rvz, source: url, destination: url, title: game.title, libraryID: game.id, newLibraryID: game.id)
        case .wiiu:
            guard ShellWiiUHost.isTitleExecutable(url) else { return nil }
            let folder = url.deletingLastPathComponent().deletingLastPathComponent()
            guard contains(game.system.folder, folder) else { return nil }
            let destination = folder.deletingLastPathComponent().appendingPathComponent(folder.lastPathComponent + ".wua")
            guard !FileManager.default.fileExists(atPath: destination.path), let relative = NWPlayerPaths.gameRelativePath(folder, in: game.system.folder) else { return nil }
            return ShellCompressTarget(kind: .wiiu, format: .wua, source: folder, destination: destination, title: game.title,
                                       libraryID: game.id, newLibraryID: game.system.rawValue + "/" + relative + ".wua")
        case .x360:
            let folder = url.deletingLastPathComponent()
            guard contains(game.system.folder, folder), !FileManager.default.fileExists(atPath: x360Pack(in: folder).path) else { return nil }
            return ShellCompressTarget(kind: .x360, format: .zar, source: folder, destination: folder, title: game.title, libraryID: game.id, newLibraryID: game.id)
        case .vn:
            return nil
        case .nx:
#if NW_NOSWITCH
            return nil
#else
            guard ext == "nup", let size = fileSize(url), size > 0 else { return nil }
            format = .znup; newExt = "znup"; kind = .nx
#endif
        }
        let tag: String
        switch game.system { case .ps2: tag = "ps2"; case .psp: tag = "psp"; case .gc: tag = "gc"; case .wii: tag = "wii"; case .nx: tag = "nx"; case .x360: tag = "x360"; case .xbox: tag = "xbox"; case .wiiu: tag = "wiiu"; case .vn: tag = "vn" }
        let destination = tagged(url, tag: tag, ext: newExt)
        guard !FileManager.default.fileExists(atPath: destination.path) else { return nil }
        let newRelative = ((game.relativePath as NSString).deletingLastPathComponent as NSString).appendingPathComponent(destination.lastPathComponent)
        return ShellCompressTarget(kind: kind, format: format, source: url, destination: destination, title: game.title,
                                   libraryID: game.id, newLibraryID: game.system.rawValue + "/" + newRelative)
    }

    static func threeDS(_ url: URL, title: String) -> ShellCompressTarget? {
        let ext = url.pathExtension.lowercased()
        let mapping: [String: (String, String)] = ["cci": ("zcci", "NCSD"), "3ds": ("zcci", "NCSD"), "cxi": ("zcxi", "NCCH"),
                                                    "app": ("zcxi", "NCCH"), "3dsx": ("z3dsx", "3DSX")]
        guard let (newExt, magic) = mapping[ext], let size = fileSize(url), size > 0 else { return nil }
        guard ShellDecryptedOnly.n3ds(url) == .decrypted else { return nil }
        let destination = tagged(url, tag: "3ds", ext: newExt)
        guard !FileManager.default.fileExists(atPath: destination.path) else { return nil }
        var target = ShellCompressTarget(kind: .threeDS, format: .z3ds, source: url, destination: destination, title: title,
                                         libraryID: "additional/3ds/" + url.lastPathComponent,
                                         newLibraryID: "additional/3ds/" + destination.lastPathComponent)
        target.magic = magic
        return target
    }

    static func vita(folder: URL, titleID: String, title: String) -> ShellCompressTarget? {
        let pack = vitaPack(in: folder)
        guard !FileManager.default.fileExists(atPath: pack.path),
              FileManager.default.fileExists(atPath: folder.appendingPathComponent("eboot.bin").path) else { return nil }
        return ShellCompressTarget(kind: .vita, format: .nwpk, source: folder, destination: pack, title: title,
                                   libraryID: "vita:" + titleID, newLibraryID: "vita:" + titleID)
    }

    static func compressedFormat(of url: URL) -> ShellCompressFormat? {
        var isDirectory: ObjCBool = false
        if FileManager.default.fileExists(atPath: url.path, isDirectory: &isDirectory), isDirectory.boolValue {
            return FileManager.default.fileExists(atPath: vitaPack(in: url).path) ? .nwpk : nil
        }
        switch url.pathExtension.lowercased() {
        case "chd": return .chd
        case "zcci", "zcxi", "z3dsx": return .z3ds
        case "rvz": return .rvz
        case "znup": return .znup
        default: return nil
        }
    }

    static func tagged(_ url: URL, tag: String, ext: String) -> URL {
        url.deletingLastPathComponent().appendingPathComponent(url.gameTitle + "." + tag + "." + ext)
    }

    static func x360Pack(in folder: URL) -> URL { folder.appendingPathComponent("content.zar") }

    static func contains(_ root: URL, _ folder: URL) -> Bool {
        folder.standardizedFileURL.path.hasPrefix(root.standardizedFileURL.path + "/")
    }

    private struct Facts { var stamp: String; var bytes: Int64; var root: String; var executable: String }
    private static let factsLock = NSLock()
    nonisolated(unsafe) private static var known: [String: Facts] = [:]

    private static func facts(_ url: URL, read: () -> Facts?) -> Facts? {
        guard let info = try? FileManager.default.attributesOfItem(atPath: url.path) else { return nil }
        let stamp = "\(info[.size] ?? 0) \((info[.modificationDate] as? Date)?.timeIntervalSince1970 ?? 0)"
        if let found = factsLock.withLock({ known[url.path] }), found.stamp == stamp { return found }
        guard var made = read() else { return nil }
        made.stamp = stamp
        factsLock.withLock { known[url.path] = made }
        return made
    }

    static func archiveFacts(_ url: URL) -> (bytes: Int64, root: String, executable: String)? {
        let found = facts(url) {
            var root = [CChar](repeating: 0, count: 256), executable = [CChar](repeating: 0, count: 512), bytes: UInt64 = 0
            let roots = NWCArchiveInfo(url.path, &root, root.count, &executable, executable.count, &bytes)
            guard roots >= 0 else { return nil }
            return Facts(stamp: "", bytes: Int64(clamping: bytes), root: roots == 1 ? String(cString: root) : "", executable: String(cString: executable))
        }
        return found.map { ($0.bytes, $0.root, $0.executable) }
    }

    static func vitaPack(in folder: URL) -> URL {
        folder.appendingPathComponent(folder.lastPathComponent + ".psv.nwpk")
    }

    static func fileSize(_ url: URL) -> Int64? {
        (try? FileManager.default.attributesOfItem(atPath: url.path)[.size] as? NSNumber)?.int64Value
    }

    static func expand(_ game: NWPlayerGame) -> ShellCompressTarget? {
        let url = game.url, ext = url.pathExtension.lowercased()
        let newExt: String, kind: Kind
        switch game.system {
        case .ps2, .psp, .xbox:
            guard ext == "chd" else { return nil }
            newExt = "iso"; kind = .disc
        case .nx:
#if NW_NOSWITCH
            return nil
#else
            guard ext == "znup" else { return nil }
            newExt = "nup"; kind = .nx
#endif
        case .gc:
#if NW_DOLPHIN_RVZ
            guard ["rvz", "gcz", "wia"].contains(ext) else { return nil }
            newExt = "iso"; kind = .dolphin
#else
            return nil
#endif
        case .wii:
            var bytes: UInt64 = 0
            guard ext == "rvz", NWCRvzState(url.path, &bytes) == 1 else { return nil }
            var target = ShellCompressTarget(kind: .wii, format: .rvz, source: url, destination: url, title: game.title, libraryID: game.id, newLibraryID: game.id)
            target.expand = true
            target.expandedBytes = Int64(clamping: bytes)
            return target
        case .wiiu:
            guard ext == "wua", let facts = archiveFacts(url), !facts.root.isEmpty, !facts.executable.isEmpty, facts.bytes > 0 else { return nil }
            let folder = url.deletingPathExtension()
            guard !FileManager.default.fileExists(atPath: folder.path) else { return nil }
            let relative = (game.relativePath as NSString).deletingPathExtension
            var target = ShellCompressTarget(kind: .wiiu, format: .wua, source: url, destination: folder, title: game.title,
                                             libraryID: game.id, newLibraryID: game.system.rawValue + "/" + relative + "/" + facts.executable)
            target.magic = facts.root
            target.expand = true
            target.expandedBytes = facts.bytes
            return target
        case .x360:
            let folder = url.deletingLastPathComponent(), pack = x360Pack(in: folder)
            guard contains(game.system.folder, folder), FileManager.default.fileExists(atPath: pack.path), let facts = archiveFacts(pack), facts.bytes > 0 else { return nil }
            var target = ShellCompressTarget(kind: .x360, format: .zar, source: folder, destination: folder, title: game.title, libraryID: game.id, newLibraryID: game.id)
            target.expand = true
            target.expandedBytes = facts.bytes
            return target
        case .vn: return nil
        }
#if NW_DOLPHIN_RVZ
        let size = kind == .dolphin ? facts(url) { Facts(stamp: "", bytes: nwd_plain_size(url.path), root: "", executable: "") }?.bytes ?? 0 : Int64(clamping: NWCExpandedSize(url.path))
#else
        let size = Int64(clamping: NWCExpandedSize(url.path))
#endif
        guard size > 0 else { return nil }
        let destination = url.deletingLastPathComponent().appendingPathComponent(url.gameTitle + "." + newExt)
        guard !FileManager.default.fileExists(atPath: destination.path) else { return nil }
        let newRelative = ((game.relativePath as NSString).deletingLastPathComponent as NSString).appendingPathComponent(destination.lastPathComponent)
        var target = ShellCompressTarget(kind: kind, format: kind == .nx ? .znup : kind == .dolphin ? .rvz : .chd, source: url, destination: destination, title: game.title,
                                         libraryID: game.id, newLibraryID: game.system.rawValue + "/" + newRelative)
        target.expand = true
        target.expandedBytes = size
        return target
    }

    static func expandThreeDS(_ url: URL, title: String) -> ShellCompressTarget? {
        let mapping = ["zcci": "3ds", "zcxi": "cxi", "z3dsx": "3dsx"]
        guard let newExt = mapping[url.pathExtension.lowercased()] else { return nil }
        let size = Int64(clamping: NWCExpandedSize(url.path))
        guard size > 0 else { return nil }
        let destination = url.deletingLastPathComponent().appendingPathComponent(url.gameTitle + "." + newExt)
        guard !FileManager.default.fileExists(atPath: destination.path) else { return nil }
        var target = ShellCompressTarget(kind: .threeDS, format: .z3ds, source: url, destination: destination, title: title,
                                         libraryID: "additional/3ds/" + url.lastPathComponent,
                                         newLibraryID: "additional/3ds/" + destination.lastPathComponent)
        target.expand = true
        target.expandedBytes = size
        return target
    }

    static func expandVita(folder: URL, titleID: String, title: String) -> ShellCompressTarget? {
        let pack = vitaPack(in: folder)
        guard FileManager.default.fileExists(atPath: pack.path) else { return nil }
        let size = Int64(clamping: NWCExpandedSize(pack.path))
        guard size > 0 else { return nil }
        var target = ShellCompressTarget(kind: .vita, format: .nwpk, source: folder, destination: folder, title: title,
                                         libraryID: "vita:" + titleID, newLibraryID: "vita:" + titleID)
        target.expand = true
        target.expandedBytes = size
        return target
    }

    var workBytes: Int64 { expand || kind == .retro ? expandedBytes : sourceBytes }

    var sourceBytes: Int64 {
        guard kind == .vita || kind == .wiiu && !expand || kind == .x360 else { return Self.fileSize(source) ?? 0 }
        var total: Int64 = 0
        if let items = FileManager.default.enumerator(at: source, includingPropertiesForKeys: [.fileSizeKey, .isRegularFileKey]) {
            for case let item as URL in items {
                if let values = try? item.resourceValues(forKeys: [.fileSizeKey, .isRegularFileKey]), values.isRegularFile == true {
                    total += Int64(values.fileSize ?? 0)
                }
            }
        }
        return total
    }
}

enum ShellCompressSpace {
    static func margin(for bytes: Int64) -> Int64 { max(1 << 30, bytes / 10) }
    static func required(for bytes: Int64) -> Int64 { bytes + margin(for: bytes) }
    static func available(at url: URL) -> Int64? {
        let probe = FileManager.default.fileExists(atPath: url.path) ? url : url.deletingLastPathComponent()
        return (try? probe.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey]))?.volumeAvailableCapacityForImportantUsage
    }
    static func text(_ bytes: Int64) -> String { ByteCountFormatter.string(fromByteCount: bytes, countStyle: .file) }
}

final class ShellCompressJob: @unchecked Sendable {
    enum Stop: Sendable { case cancelled, noSpace }
    enum Phase: Sendable { case compressing, verifying, replacing }

    let target: ShellCompressTarget
    let bytes: Int64
    let margin: Int64
    private let lock = NSLock()
    private var cancelled = false
    private var pausedFlag = false
    private var stop: Stop?
    private var checkedAt: UInt64 = 0
    private var reportedAt: CFAbsoluteTime = 0
    private var phase = Phase.compressing
    private let report: @Sendable (Double, Phase, Bool) -> Void
#if NW_TOOLS_DEV_IMPORT
    let skipSpaceChecks = ProcessInfo.processInfo.arguments.contains("--nw-compress-no-space-check")
#else
    let skipSpaceChecks = false
#endif

    init(target: ShellCompressTarget, bytes: Int64, report: @escaping @Sendable (Double, Phase, Bool) -> Void) {
        self.target = target
        self.bytes = bytes
        self.margin = ShellCompressSpace.margin(for: bytes)
        self.report = report
    }

    func cancel() { lock.lock(); cancelled = true; lock.unlock() }
    func setPaused(_ value: Bool) { lock.lock(); pausedFlag = value; lock.unlock() }
    var stopReason: Stop? { lock.lock(); defer { lock.unlock() }; return stop }
    func begin(_ newPhase: Phase) {
        lock.lock(); phase = newPhase; checkedAt = 0; lock.unlock()
        report(0, newPhase, false)
    }

    func step(done: UInt64, total: UInt64) -> Bool {
        while true {
            lock.lock()
            let isCancelled = cancelled, isPaused = pausedFlag
            lock.unlock()
            if isCancelled { lock.lock(); stop = stop ?? .cancelled; lock.unlock(); return false }
            guard isPaused else { break }
            report(total > 0 ? Double(done) / Double(total) : 0, currentPhase, true)
            Thread.sleep(forTimeInterval: 0.25)
        }
        lock.lock()
        let due = done >= checkedAt + (64 << 20)
        if due { checkedAt = done }
        lock.unlock()
        if due, !skipSpaceChecks, let free = ShellCompressSpace.available(at: target.source.deletingLastPathComponent()), free < margin {
            lock.lock(); stop = .noSpace; lock.unlock()
            return false
        }
        let now = CFAbsoluteTimeGetCurrent()
        lock.lock()
        let send = now - reportedAt > 0.2
        if send { reportedAt = now }
        lock.unlock()
        if send { report(total > 0 ? Double(done) / Double(total) : 0, currentPhase, false) }
        return true
    }

    private var currentPhase: Phase { lock.lock(); defer { lock.unlock() }; return phase }
}

private let compressProgress: NWCProgress = { user, done, total in
    guard let user else { return 1 }
    return Unmanaged<ShellCompressJob>.fromOpaque(user).takeUnretainedValue().step(done: done, total: total) ? 1 : 0
}

#if NW_DOLPHIN_RVZ
private let dolphinProgress: nwd_progress_fn = { user, fraction in
    guard let user else { return 1 }
    let job = Unmanaged<ShellCompressJob>.fromOpaque(user).takeUnretainedValue()
    let total = UInt64(max(job.bytes, 1))
    return job.step(done: UInt64(Double(total) * Double(min(max(fraction, 0), 1))), total: total) ? 1 : 0
}
#endif

@MainActor
@Observable
final class ShellCompress {
    static let shared = ShellCompress()
    static let finished = Notification.Name("WayfinderShellCompressFinished")

    struct Running {
        var target: ShellCompressTarget
        var fraction: Double
        var phase: ShellCompressJob.Phase
        var paused: Bool
    }
    private(set) var running: Running?
    var pending: ShellCompressTarget?
    private(set) var pendingNeed: Int64 = 0
    private var job: ShellCompressJob?
    private var pauseTimer: Timer?
    private var completion: ((ShellCompressWorker.Outcome) -> Void)?

    func isBusy(_ url: URL) -> Bool {
        guard let source = running?.target.source else { return false }
        return url.standardizedFileURL.path.hasPrefix(source.standardizedFileURL.path)
    }

    func request(_ target: ShellCompressTarget) {
        if let refusal = refusal(target) { ShellState.shared.message = refusal; return }
        pendingNeed = ShellCompressSpace.required(for: target.workBytes)
        pending = target
    }

    func refusal(_ target: ShellCompressTarget) -> String? {
        guard running == nil else { return L("Una compressione è già in corso.") }
        if target.kind == .vita, NWVitaPlayHost.shared().runningTitleID == target.source.lastPathComponent {
            return target.expand ? L("Chiudi il gioco, poi decomprimilo.") : L("Chiudi il gioco, poi comprimilo.")
        }
        let need = ShellCompressSpace.required(for: target.workBytes)
#if NW_TOOLS_DEV_IMPORT
        let checkSpace = !ProcessInfo.processInfo.arguments.contains("--nw-compress-no-space-check")
#else
        let checkSpace = true
#endif
        if checkSpace, let free = ShellCompressSpace.available(at: target.source.deletingLastPathComponent()), free < need {
            return target.expand ? L("Spazio insufficiente: per decomprimere questo gioco servono %@ liberi.", ShellCompressSpace.text(need))
                                 : L("Spazio insufficiente: per comprimere questo gioco servono %@ liberi.", ShellCompressSpace.text(need))
        }
        return nil
    }

    func startQueued(_ target: ShellCompressTarget, done: ((ShellCompressWorker.Outcome) -> Void)?) -> String? {
        if let refusal = refusal(target) { return refusal }
        completion = done
        start(target)
        return nil
    }

    func confirm(_ target: ShellCompressTarget) {
        pending = nil
        start(target)
    }

    func cancel() { job?.cancel() }

    private func start(_ target: ShellCompressTarget) {
        guard running == nil else { return }
        let bytes = target.workBytes
        let job = ShellCompressJob(target: target, bytes: bytes) { fraction, phase, paused in
            Task { @MainActor in
                guard let current = ShellCompress.shared.running, current.target == target else { return }
                ShellCompress.shared.running = Running(target: target, fraction: fraction, phase: phase, paused: paused)
            }
        }
        self.job = job
        running = Running(target: target, fraction: 0, phase: .compressing, paused: false)
        pauseTimer = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { _ in
            Task { @MainActor in
                let playing = ShellSessionCenter.shared.current != nil || ShellState.shared.screen == .playing
                ShellCompress.shared.job?.setPaused(playing)
            }
        }
        if target.kind == .retro {
#if NW_EMUJI_RETRO
            Task { @MainActor in ShellCompress.shared.finish(job, await ShellRetroPack.execute(target, job: job)) }
#else
            finish(job, .failed)
#endif
            return
        }
        let thread = Thread {
            let outcome = ShellCompressWorker.run(job)
            Task { @MainActor in ShellCompress.shared.finish(job, outcome) }
        }
        thread.qualityOfService = .utility
        thread.name = target.expand ? "Decomprimi" : "Comprimi"
        thread.start()
    }

    private func finish(_ job: ShellCompressJob, _ outcome: ShellCompressWorker.Outcome) {
        pauseTimer?.invalidate()
        pauseTimer = nil
        self.job = nil
        running = nil
        let target = job.target
        if case .done = outcome, target.libraryID != target.newLibraryID { Self.moveLibraryIdentity(from: target.libraryID, to: target.newLibraryID) }
        if case .done = outcome, target.kind == .threeDS { Self.moveStates(in: NWStorage.states(.n3ds), from: target.source, to: target.destination) }
        if let completion {
            self.completion = nil
            completion(outcome)
        } else {
            let text = Self.describe(outcome, target)
            switch outcome {
            case .done, .cancelled: ShellState.shared.notify(text)
            default: ShellState.shared.message = text
            }
        }
        if target.kind == .vita { ShellVitaLibrary.shared.refresh() }
#if NW_UNIFIED_COLLECTION
        if target.kind == .threeDS || target.kind == .retro { NWUnifiedLibrary.shell.refresh() }
#endif
        NotificationCenter.default.post(name: Self.finished, object: nil)
    }

    static func describe(_ outcome: ShellCompressWorker.Outcome, _ target: ShellCompressTarget) -> String {
        if target.expand {
            switch outcome {
            case .done where target.kind == .wii: return L("Decompressione completata: il gioco resta in formato RVZ, senza compressione.")
            case .done where target.kind == .wiiu || target.kind == .x360: return L("Decompressione completata: il gioco è di nuovo nella sua cartella, con i file originali.")
            case .done: return L("Decompressione completata: il gioco è di nuovo nel file originale.")
            case .cancelled: return L("Decompressione annullata: il gioco compresso è intatto.")
            case .noSpace: return L("Spazio esaurito: decompressione annullata, il gioco compresso è intatto.")
            case .verifyFailed: return L("Verifica non riuscita: decompressione annullata, il gioco compresso è intatto.")
            case .otherFiles: return L("Nella cartella del gioco ci sono file aggiunti dopo la compressione: il gioco resta compresso.")
            case .refused(let reason): return reason
            case .failed, .notWorth: return L("Decompressione non riuscita: il gioco compresso è intatto.")
            }
        }
        switch outcome {
        case .done(let saved): return L("Compressione completata. Spazio risparmiato: %@", ShellCompressSpace.text(max(saved, 0)))
        case .cancelled: return L("Compressione annullata: il gioco originale è intatto.")
        case .noSpace: return L("Spazio esaurito: compressione annullata, il gioco originale è intatto.")
        case .verifyFailed: return L("Verifica non riuscita: compressione annullata, il gioco originale è intatto.")
        case .notWorth: return NXL("Il gioco è già compresso al suo interno: comprimerlo farebbe risparmiare troppo poco spazio, quindi resta com'è.")
        case .failed, .otherFiles: return L("Compressione non riuscita: il gioco originale è intatto.")
        case .refused(let reason): return reason
        }
    }

    private static func moveLibraryIdentity(from old: String, to new: String) {
        if old.hasPrefix("WiiU/"), new.hasPrefix("WiiU/") {
            let names = [old, new].map { ShellWiiUHost.profileName(NWPlayerGame(system: .wiiu, relativePath: String($0.dropFirst(5)))) }
            ShellWiiUPrefs.moveProfile(from: names[0], to: names[1])
            ShellFastForwardOptions.rename(ShellWiiUSession.fastForwardKey(names[0]), to: ShellWiiUSession.fastForwardKey(names[1]))
        }
        var favorites = ShellLibraryMemory.favorites
        if favorites.remove(old) != nil { favorites.insert(new); ShellLibraryMemory.favorites = favorites }
        ShellLibraryMemory.rename(old, to: new)
        if old.hasPrefix("ps2/"), new.hasPrefix("ps2/") {
            ShellFastForwardOptions.rename(ShellPS2Session.fastForwardKey(String(old.dropFirst(4))), to: ShellPS2Session.fastForwardKey(String(new.dropFirst(4))))
        }
#if NW_UNIFIED_COLLECTION
        NWUnifiedLibrary.shell.moveDetails(from: old, to: new)
#endif
    }

    static func moveStates(in root: URL, from source: URL, to destination: URL) {
        let fm = FileManager.default
        let old = root.appendingPathComponent(source.deletingPathExtension().lastPathComponent, isDirectory: true)
        let new = root.appendingPathComponent(destination.deletingPathExtension().lastPathComponent, isDirectory: true)
        guard old != new, fm.fileExists(atPath: old.path), !fm.fileExists(atPath: new.path) else { return }
        guard (try? fm.moveItem(at: old, to: new)) != nil else { return }
        ShellPlayClock.moved(ShellStateFiles(folder: old, prefix: "slot-", suffix: ".cst"), to: ShellStateFiles(folder: new, prefix: "slot-", suffix: ".cst"))
    }

    nonisolated private static let recovering = NSLock()
    nonisolated static func recoverStates(of files: [URL], library: [URL]) {
        let root = NWStorage.states(.n3ds), names = library.map(\.lastPathComponent)
        recovering.withLock {
            for file in files {
                let old = ShellStateFolders.recover(file.lastPathComponent, in: root, library: names, title: { title3DS(file) }) { NSLog("NWStates: %@", $0) }
                guard let old else { continue }
                let folder = file.deletingPathExtension().lastPathComponent
                ShellPlayClock.moved(ShellStateFiles(folder: root.appendingPathComponent(old, isDirectory: true), prefix: "slot-", suffix: ".cst"),
                                     to: ShellStateFiles(folder: root.appendingPathComponent(folder, isDirectory: true), prefix: "slot-", suffix: ".cst"))
            }
        }
    }
    nonisolated private static func title3DS(_ url: URL) -> String? {
        if let title = ShellSaveHeaders.titleID(url) { return title }
        guard let image = NWCImageOpen(url.path) else { return nil }
        defer { NWCImageClose(image) }
        var head = [UInt8](repeating: 0, count: 0x200)
        guard NWCImageRead(image, 0, &head, head.count) == Int64(head.count) else { return nil }
        let magic = String(decoding: head[0x100..<0x104], as: UTF8.self)
        guard let field = magic == "NCSD" ? 0x108 : magic == "NCCH" ? 0x118 : nil else { return nil }
        let title = head[field..<field + 8].reversed().reduce(UInt64(0)) { $0 << 8 | UInt64($1) }
        return title == 0 ? nil : String(format: "%016llX", title)
    }

    nonisolated private static var discarded: URL {
        FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask)[0].appendingPathComponent("compress-discarded", isDirectory: true)
    }
    nonisolated private static func discard(_ item: URL) {
        let fm = FileManager.default
        guard fm.fileExists(atPath: item.path) else { return }
        try? fm.createDirectory(at: discarded, withIntermediateDirectories: true)
        do { try fm.moveItem(at: item, to: discarded.appendingPathComponent(UUID().uuidString)) } catch { try? fm.removeItem(at: item) }
    }
    nonisolated private static func emptyDiscarded() {
        let folder = discarded
        guard FileManager.default.fileExists(atPath: folder.path) else { return }
        DispatchQueue.global(qos: .utility).async { try? FileManager.default.removeItem(at: folder) }
    }

    nonisolated static func recoverInterrupted(folders: [URL]) {
        let fm = FileManager.default
        if let journal = ShellCompressJournal.read() {
            switch journal.phase {
            case .writing:
                if let temp = journal.temp { discard(temp) }
                if let staging = journal.staging { discard(staging) }
            case .replaced:
                if let source = journal.source, let destination = journal.destination,
                   fm.fileExists(atPath: destination.path), source != destination { discard(source) }
                if let temp = journal.temp { discard(temp) }
            case .swapped:
                if let staging = journal.staging { discard(staging) }
            }
            ShellCompressJournal.clear()
        }
        defer { emptyDiscarded() }
        for folder in folders {
            guard let items = fm.enumerator(at: folder, includingPropertiesForKeys: nil) else { continue }
            for case let item as URL in items {
                if items.level >= 2 { items.skipDescendants() }
                if item.lastPathComponent.hasPrefix("."), item.lastPathComponent.hasSuffix(ShellCompressTarget.tempSuffix) { discard(item) }
            }
        }
    }

    static func gameFolders() -> [URL] {
        var folders = NWPlayerSystem.allCases.map(\.folder)
#if NW_UNIFIED_COLLECTION
        folders.append(NWAdditionalSystem.n3ds.folder)
#endif
        return folders
    }

    static func recoverAtLaunch() {
        recoverInterrupted(folders: gameFolders())
        ShellVitaLibrary.shared.clearInterrupted()
        discard(ShellCompressWorker.vitaStaging)
        emptyDiscarded()
    }
}

struct ShellCompressJournal: Codable {
    enum Phase: String, Codable { case writing, replaced, swapped }
    var phase: Phase
    var source: URL?
    var destination: URL?
    var temp: URL?
    var staging: URL?

    private struct Stored: Codable {
        var phase: Phase
        var source: String?, destination: String?, temp: String?, staging: String?
    }
    private static var documents: String {
        URL(fileURLWithPath: NSHomeDirectory(), isDirectory: true).standardizedFileURL.resolvingSymlinksInPath().path + "/"
    }
    private static func relative(_ url: URL?) -> String? {
        guard let url else { return nil }
        let path = url.deletingLastPathComponent().standardizedFileURL.resolvingSymlinksInPath()
            .appendingPathComponent(url.lastPathComponent).path
        return path.hasPrefix(documents) ? String(path.dropFirst(documents.count)) : path
    }
    private static func absolute(_ path: String?) -> URL? {
        guard let path else { return nil }
        return URL(fileURLWithPath: path.hasPrefix("/") ? path : documents + path)
    }

    private static var url: URL? {
        guard let support = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first else { return nil }
        try? FileManager.default.createDirectory(at: support, withIntermediateDirectories: true)
        return support.appendingPathComponent("compress-job.json")
    }
    static func read() -> ShellCompressJournal? {
        guard let url, let data = try? Data(contentsOf: url), let stored = try? JSONDecoder().decode(Stored.self, from: data) else { return nil }
        return ShellCompressJournal(phase: stored.phase, source: absolute(stored.source), destination: absolute(stored.destination),
                                    temp: absolute(stored.temp), staging: absolute(stored.staging))
    }
    func write() -> Bool {
        let stored = Stored(phase: phase, source: Self.relative(source), destination: Self.relative(destination),
                            temp: Self.relative(temp), staging: Self.relative(staging))
        guard let url = Self.url, let data = try? JSONEncoder().encode(stored) else { return false }
        do { try data.write(to: url, options: .atomic) } catch { return false }
        return true
    }
    static func clear() { if let url { try? FileManager.default.removeItem(at: url) } }
}

enum ShellCompressWorker {
    enum Outcome: Sendable { case done(saved: Int64), cancelled, noSpace, failed, verifyFailed, notWorth, otherFiles, refused(String) }
    static var vitaStaging: URL { NWVitaGames.engineFolder.deletingLastPathComponent().appendingPathComponent(".emuji-compress", isDirectory: true) }

    static func run(_ job: ShellCompressJob) -> Outcome {
        let target = job.target
        switch target.kind {
        case .vita: return target.expand ? runFolderExpand(job) : runFolder(job)
        case .x360: return runX360(job)
        default: return target.expand ? runFileExpand(job) : runFile(job)
        }
    }

    private static func options() -> NWCOptions {
        var options = NWCOptions()
        options.threads = Int32(max(1, min(2, ProcessInfo.processInfo.activeProcessorCount - 1)))
        options.qosClass = Int32(QOS_CLASS_UTILITY.rawValue)
        return options
    }

    private static func failure(_ job: ShellCompressJob, _ status: Int32) -> Outcome {
        if let stop = job.stopReason { return stop == .noSpace ? .noSpace : .cancelled }
        switch status {
        case Int32(NWC_NO_SPACE.rawValue): return .noSpace
        case Int32(NWC_CANCELED.rawValue): return .cancelled
        case Int32(NWC_VERIFY_FAILED.rawValue): return .verifyFailed
        default: return .failed
        }
    }

    private static func syncDirectory(_ url: URL) {
        let fd = open(url.path, O_RDONLY)
        if fd >= 0 { _ = fsync(fd); close(fd) }
    }

    private static func runFile(_ job: ShellCompressJob) -> Outcome {
        let target = job.target, fm = FileManager.default
        let folder = target.source.deletingLastPathComponent()
        let temp = folder.appendingPathComponent("." + target.destination.lastPathComponent + ShellCompressTarget.tempSuffix)
        try? fm.removeItem(at: temp)
        guard ShellCompressJournal(phase: .writing, source: target.source, destination: target.destination, temp: temp).write() else { return .failed }
        let user = Unmanaged.passUnretained(job).toOpaque()
        var result = NWCResult()
        var options = options()
        let cleanup = { (outcome: Outcome) -> Outcome in
            try? fm.removeItem(at: temp)
            ShellCompressJournal.clear()
            return outcome
        }
        job.begin(.compressing)
        switch target.format {
        case .chd:
            let status = NWCCompressCHD(target.source.path, temp.path, &options, compressProgress, user, &result)
            guard status == 0 else { return cleanup(failure(job, status)) }
            job.begin(.verifying)
            let verified = NWCVerifyCHD(temp.path, &result, compressProgress, user)
            guard verified == 0 else { return cleanup(failure(job, verified == Int32(NWC_CANCELED.rawValue) ? verified : Int32(NWC_VERIFY_FAILED.rawValue))) }
        case .z3ds:
            let status = NWCCompressZ3DS(target.source.path, temp.path, target.magic, &options, compressProgress, user, &result)
            guard status == 0 else { return cleanup(failure(job, status)) }
            job.begin(.verifying)
            let verified = NWCVerifyZ3DS(temp.path, &result, compressProgress, user)
            guard verified == 0 else { return cleanup(failure(job, verified == Int32(NWC_CANCELED.rawValue) ? verified : Int32(NWC_VERIFY_FAILED.rawValue))) }
        case .rvz where target.kind == .wii:
            let status = NWCRepackRvz(target.source.path, temp.path, 1, &options, compressProgress, user, &result)
            guard status == 0 else { return cleanup(failure(job, status)) }
            job.begin(.verifying)
            let verified = NWCVerifyRvz(temp.path, &result, compressProgress, user)
            guard verified == 0 else { return cleanup(failure(job, verified == Int32(NWC_CANCELED.rawValue) ? verified : Int32(NWC_VERIFY_FAILED.rawValue))) }
        case .wua:
            guard NWCFolderRatio(target.source.path) < worthwhile else { return cleanup(.notWorth) }
            var info = wiiuc_title()
            guard wiiuc_probe(target.source.path, &info, nil, 0) == 0 else { return cleanup(.failed) }
            let root = String(format: "%016llx_v%u", info.title_id, UInt32(info.version))
            let status = NWCArchiveFolder(target.source.path, root, temp.path, &options, compressProgress, user, &result)
            guard status == 0 else { return cleanup(failure(job, status)) }
            job.begin(.verifying)
            let verified = NWCVerifyArchive(temp.path, target.source.path, root, &result, compressProgress, user)
            guard verified == 0 else { return cleanup(failure(job, verified == Int32(NWC_CANCELED.rawValue) ? verified : Int32(NWC_VERIFY_FAILED.rawValue))) }
        case .rvz:
#if NW_DOLPHIN_RVZ
            guard nwd_can_convert_rvz(target.source.path) == 1 else { return cleanup(.failed) }
            var original = [UInt8](repeating: 0, count: 20), converted = [UInt8](repeating: 0, count: 20)
            job.begin(.compressing)
            let status = nwd_convert_rvz(target.source.path, temp.path, 5, 0, dolphinProgress, user)
            guard status == NWD_CONVERT_OK else {
                if job.stopReason == nil, let free = ShellCompressSpace.available(at: folder), free < job.margin { return cleanup(.noSpace) }
                return cleanup(failure(job, status == NWD_CONVERT_CANCELED ? Int32(NWC_CANCELED.rawValue) : Int32(NWC_WRITE_FAILED.rawValue)))
            }
            let fd = open(temp.path, O_RDONLY)
            if fd >= 0 { _ = fcntl(fd, F_FULLFSYNC); close(fd) }
            job.begin(.verifying)
            var length: UInt64 = 0
            guard nwd_hash_disc(temp.path, 0, &converted, &length, dolphinProgress, user) == NWD_CONVERT_OK, length > 0,
                  nwd_hash_disc(target.source.path, length, &original, nil, dolphinProgress, user) == NWD_CONVERT_OK else {
                return cleanup(failure(job, Int32(NWC_VERIFY_FAILED.rawValue)))
            }
            guard original == converted else { return cleanup(.verifyFailed) }
            result.outputBytes = UInt64(ShellCompressTarget.fileSize(temp) ?? 0)
#else
            return cleanup(.failed)
#endif
        case .znup:
#if NW_NOSWITCH
            return cleanup(.failed)
#else
            guard ShellSwitchCompress.worthCompressing(target.source, size: job.bytes) else { return cleanup(.notWorth) }
            var packed = nxc_pack_result()
            let status = nxc_compress(target.source.path, temp.path, 0, options.threads, compressProgress, user, &packed)
            guard status == 0 else { return cleanup(failure(job, status)) }
            job.begin(.verifying)
            let verified = nxc_compress_verify(temp.path, &packed, compressProgress, user)
            guard verified == 0 else { return cleanup(failure(job, verified == Int32(NWC_CANCELED.rawValue) ? verified : Int32(NWC_VERIFY_FAILED.rawValue))) }
            result.inputBytes = packed.input_bytes
            result.outputBytes = packed.output_bytes
#endif
        case .nwpk, .zip, .zar:
            return cleanup(.failed)
        }
        job.begin(.replacing)
        if target.source == target.destination {
            guard exchange(temp, with: target.destination) else { return cleanup(.failed) }
            ShellCompressJournal.clear()
            return .done(saved: job.bytes - Int64(result.outputBytes))
        }
        guard renamex_np(temp.path, target.destination.path, UInt32(RENAME_EXCL)) == 0 else { return cleanup(.failed) }
        syncDirectory(folder)
        if target.format == .znup { ShellSwitchCompress.carryOver(from: target.source, to: target.destination) }
        _ = ShellCompressJournal(phase: .replaced, source: target.source, destination: target.destination, temp: temp).write()
        let saved = job.bytes - Int64(result.outputBytes)
        try? fm.removeItem(at: target.source)
        ShellCompressJournal.clear()
        return .done(saved: saved)
    }

    static let worthwhile = 0.95

    private static func exchange(_ temp: URL, with destination: URL) -> Bool {
        guard renamex_np(temp.path, destination.path, UInt32(RENAME_SWAP)) == 0 else { return false }
        syncDirectory(destination.deletingLastPathComponent())
        try? FileManager.default.removeItem(at: temp)
        return true
    }

    private static func runX360(_ job: ShellCompressJob) -> Outcome {
        let target = job.target, fm = FileManager.default, folder = target.source, name = ShellX360Host.executable
        let staging = folder.deletingLastPathComponent().appendingPathComponent("." + folder.lastPathComponent + ShellCompressTarget.tempSuffix, isDirectory: true)
        try? fm.removeItem(at: staging)
        let cleanup = { (outcome: Outcome) -> Outcome in
            try? fm.removeItem(at: staging)
            ShellCompressJournal.clear()
            return outcome
        }
        guard ShellCompressJournal(phase: .writing, source: folder, destination: folder, staging: staging).write() else { return .failed }
        let user = Unmanaged.passUnretained(job).toOpaque()
        var result = NWCResult()
        job.begin(.compressing)
        let before: Int64
        if target.expand {
            let pack = ShellCompressTarget.x360Pack(in: folder)
            let extra = (try? fm.contentsOfDirectory(atPath: folder.path))?.filter { !$0.hasPrefix(".") && $0 != name && $0 != pack.lastPathComponent } ?? []
            guard extra.isEmpty else { return cleanup(.otherFiles) }
            before = ShellCompressTarget.fileSize(pack) ?? 0
            let status = NWCExpandArchive(pack.path, "", staging.path, compressProgress, user, &result)
            guard status == 0 else { return cleanup(failure(job, status)) }
            job.begin(.verifying)
            let verified = NWCVerifyExpandedArchive(pack.path, "", staging.path, compressProgress, user)
            guard verified == 0 else { return cleanup(failure(job, verified == Int32(NWC_CANCELED.rawValue) ? verified : Int32(NWC_VERIFY_FAILED.rawValue))) }
        } else {
            guard NWCFolderRatio(folder.path) < worthwhile else { return cleanup(.notWorth) }
            before = job.bytes
            var options = options()
            guard (try? fm.createDirectory(at: staging, withIntermediateDirectories: true)) != nil else { return cleanup(.failed) }
            let pack = ShellCompressTarget.x360Pack(in: staging)
            let status = NWCArchiveFolder(folder.path, "", pack.path, &options, compressProgress, user, &result)
            guard status == 0 else { return cleanup(failure(job, status)) }
            job.begin(.verifying)
            let verified = NWCVerifyArchive(pack.path, folder.path, "", &result, compressProgress, user)
            guard verified == 0 else { return cleanup(failure(job, verified == Int32(NWC_CANCELED.rawValue) ? verified : Int32(NWC_VERIFY_FAILED.rawValue))) }
            guard (try? fm.copyItem(at: folder.appendingPathComponent(name), to: staging.appendingPathComponent(name))) != nil else { return cleanup(.failed) }
        }
        job.begin(.replacing)
        guard exchange(staging, with: folder) else { return cleanup(.failed) }
        ShellCompressJournal.clear()
        return .done(saved: before - Int64(result.outputBytes))
    }

    private static func runFileExpand(_ job: ShellCompressJob) -> Outcome {
        let target = job.target, fm = FileManager.default
        let folder = target.source.deletingLastPathComponent()
        let temp = folder.appendingPathComponent("." + target.destination.lastPathComponent + ShellCompressTarget.tempSuffix)
        try? fm.removeItem(at: temp)
        guard ShellCompressJournal(phase: .writing, source: target.source, destination: target.destination, temp: temp).write() else { return .failed }
        let user = Unmanaged.passUnretained(job).toOpaque()
        let cleanup = { (outcome: Outcome) -> Outcome in
            try? fm.removeItem(at: temp)
            ShellCompressJournal.clear()
            return outcome
        }
        var result = NWCResult()
        job.begin(.compressing)
        let status = switch target.kind {
        case .wii: NWCRepackRvz(target.source.path, temp.path, 0, nil, compressProgress, user, &result)
        case .wiiu: NWCExpandArchive(target.source.path, target.magic, temp.path, compressProgress, user, &result)
        case .dolphin: plainDisc(job, temp: temp)
        default: NWCExpandImage(target.source.path, temp.path, compressProgress, user, &result)
        }
        guard status == 0 else { return cleanup(failure(job, status)) }
        job.begin(.verifying)
        let verified = switch target.kind {
        case .wii: NWCVerifyRvz(temp.path, &result, compressProgress, user)
        case .wiiu: NWCVerifyExpandedArchive(target.source.path, target.magic, temp.path, compressProgress, user)
        case .dolphin: samePlainDisc(job, temp: temp, &result)
        default: NWCVerifyExpanded(temp.path, &result, target.format == .chd ? 1 : 0, compressProgress, user)
        }
        guard verified == 0 else { return cleanup(failure(job, verified == Int32(NWC_CANCELED.rawValue) ? verified : Int32(NWC_VERIFY_FAILED.rawValue))) }
        job.begin(.replacing)
        if target.source == target.destination {
            let copy = ShellCompressTarget.fileSize(target.source) ?? 0
            guard exchange(temp, with: target.destination) else { return cleanup(.failed) }
            ShellCompressJournal.clear()
            return .done(saved: copy - Int64(result.outputBytes))
        }
        guard renamex_np(temp.path, target.destination.path, UInt32(RENAME_EXCL)) == 0 else { return cleanup(.failed) }
        syncDirectory(folder)
        if target.format == .znup { ShellSwitchCompress.carryOver(from: target.source, to: target.destination) }
        _ = ShellCompressJournal(phase: .replaced, source: target.source, destination: target.destination, temp: temp).write()
        let copy = ShellCompressTarget.fileSize(target.source) ?? 0
        try? fm.removeItem(at: target.source)
        ShellCompressJournal.clear()
        return .done(saved: copy - Int64(result.inputBytes))
    }

    private static func plainDisc(_ job: ShellCompressJob, temp: URL) -> Int32 {
#if NW_DOLPHIN_RVZ
        let status = nwd_convert_plain(job.target.source.path, temp.path, dolphinProgress, Unmanaged.passUnretained(job).toOpaque())
        guard status == NWD_CONVERT_OK else {
            if job.stopReason == nil, let free = ShellCompressSpace.available(at: temp.deletingLastPathComponent()), free < job.margin { return Int32(NWC_NO_SPACE.rawValue) }
            return status == NWD_CONVERT_CANCELED ? Int32(NWC_CANCELED.rawValue) : Int32(NWC_WRITE_FAILED.rawValue)
        }
        let fd = open(temp.path, O_RDONLY)
        if fd >= 0 { _ = fcntl(fd, F_FULLFSYNC); close(fd) }
        return 0
#else
        return Int32(NWC_UNSUPPORTED.rawValue)
#endif
    }

    private static func samePlainDisc(_ job: ShellCompressJob, temp: URL, _ result: inout NWCResult) -> Int32 {
#if NW_DOLPHIN_RVZ
        let user = Unmanaged.passUnretained(job).toOpaque()
        var original = [UInt8](repeating: 0, count: 20), made = [UInt8](repeating: 0, count: 20), length: UInt64 = 0
        guard nwd_hash_disc(job.target.source.path, 0, &original, &length, dolphinProgress, user) == NWD_CONVERT_OK, length > 0,
              ShellCompressTarget.fileSize(temp) == Int64(length),
              nwd_hash_disc(temp.path, length, &made, nil, dolphinProgress, user) == NWD_CONVERT_OK, original == made else { return Int32(NWC_VERIFY_FAILED.rawValue) }
        result.inputBytes = length
        result.outputBytes = length
        return 0
#else
        return Int32(NWC_UNSUPPORTED.rawValue)
#endif
    }

    private static func runFolderExpand(_ job: ShellCompressJob) -> Outcome {
        let target = job.target, fm = FileManager.default
        let folder = target.source
        let pack = ShellCompressTarget.vitaPack(in: folder)
        var expected = Set(vitaMirrors.map { folder.appendingPathComponent($0).standardizedFileURL.path })
        expected.insert(pack.standardizedFileURL.path)
        if let items = fm.enumerator(at: folder, includingPropertiesForKeys: [.isDirectoryKey]) {
            for case let item as URL in items where (try? item.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) != true {
                if !expected.contains(item.standardizedFileURL.path) { return .otherFiles }
            }
        }
        let staging = vitaStaging.appendingPathComponent(folder.lastPathComponent, isDirectory: true)
        try? fm.removeItem(at: staging)
        let cleanup = { (outcome: Outcome) -> Outcome in
            try? fm.removeItem(at: staging)
            ShellCompressJournal.clear()
            return outcome
        }
        guard (try? fm.createDirectory(at: staging.deletingLastPathComponent(), withIntermediateDirectories: true)) != nil,
              ShellCompressJournal(phase: .writing, source: folder, destination: folder, staging: staging).write() else { return cleanup(.failed) }
        let user = Unmanaged.passUnretained(job).toOpaque()
        var result = NWCResult()
        job.begin(.compressing)
        let status = NWCExpandFolderPack(pack.path, staging.path, compressProgress, user, &result)
        guard status == 0 else { return cleanup(failure(job, status)) }
        job.begin(.verifying)
        let verified = NWCVerifyExpandedFolder(pack.path, staging.path, compressProgress, user)
        guard verified == 0 else { return cleanup(failure(job, verified == Int32(NWC_CANCELED.rawValue) ? verified : Int32(NWC_VERIFY_FAILED.rawValue))) }
        job.begin(.replacing)
        let copy = ShellCompressTarget.fileSize(pack) ?? 0
        guard renamex_np(staging.path, folder.path, UInt32(RENAME_SWAP)) == 0 else { return cleanup(.failed) }
        syncDirectory(folder.deletingLastPathComponent())
        _ = ShellCompressJournal(phase: .swapped, source: folder, destination: folder, staging: staging).write()
        try? fm.removeItem(at: staging)
        ShellCompressJournal.clear()
        return .done(saved: copy - Int64(result.inputBytes))
    }

    static let vitaMirrors = ["sce_sys/param.sfo", "sce_sys/icon0.png", "sce_sys/pic0.png"]

    private static func runFolder(_ job: ShellCompressJob) -> Outcome {
        let target = job.target, fm = FileManager.default
        let folder = target.source
        let staging = vitaStaging.appendingPathComponent(folder.lastPathComponent, isDirectory: true)
        try? fm.removeItem(at: staging)
        let cleanup = { (outcome: Outcome) -> Outcome in
            try? fm.removeItem(at: staging)
            ShellCompressJournal.clear()
            return outcome
        }
        guard (try? fm.createDirectory(at: staging, withIntermediateDirectories: true)) != nil,
              ShellCompressJournal(phase: .writing, source: folder, destination: target.destination, staging: staging).write() else { return cleanup(.failed) }
        let user = Unmanaged.passUnretained(job).toOpaque()
        let pack = ShellCompressTarget.vitaPack(in: staging)
        var result = NWCResult()
        var options = options()
        job.begin(.compressing)
        let status = NWCCompressFolder(folder.path, pack.path, &options, compressProgress, user, &result)
        guard status == 0 else { return cleanup(failure(job, status)) }
        job.begin(.verifying)
        let verified = NWCVerifyFolderPack(pack.path, folder.path, &result, compressProgress, user)
        guard verified == 0 else { return cleanup(failure(job, verified == Int32(NWC_CANCELED.rawValue) ? verified : Int32(NWC_VERIFY_FAILED.rawValue))) }
        job.begin(.replacing)
        for relative in vitaMirrors {
            let from = folder.appendingPathComponent(relative), to = staging.appendingPathComponent(relative)
            guard fm.fileExists(atPath: from.path) else { continue }
            do {
                try fm.createDirectory(at: to.deletingLastPathComponent(), withIntermediateDirectories: true)
                try fm.copyItem(at: from, to: to)
            } catch {
                return cleanup(job.stopReason == .noSpace || (error as NSError).code == NSFileWriteOutOfSpaceError ? .noSpace : .failed)
            }
        }
        guard renamex_np(staging.path, folder.path, UInt32(RENAME_SWAP)) == 0 else { return cleanup(.failed) }
        syncDirectory(folder.deletingLastPathComponent())
        _ = ShellCompressJournal(phase: .swapped, source: folder, destination: target.destination, staging: staging).write()
        try? fm.removeItem(at: staging)
        ShellCompressJournal.clear()
        return .done(saved: job.bytes - Int64(result.outputBytes))
    }
}

struct ShellCompressBanner: View {
    @State private var compress = ShellCompress.shared
    @State private var bulk = ShellBulk.shared
    var body: some View {
        if let progress = bulk.running {
            ShellBulkBanner(progress: progress)
        } else if let running = compress.running {
            VStack(alignment: .leading, spacing: 8) {
                HStack {
                    Image(systemName: "archivebox").foregroundStyle(ShellTheme.gold)
                    Text(running.target.title).font(.system(size: 15, weight: .semibold)).foregroundStyle(ShellTheme.ink).lineLimit(1)
                    Spacer()
                    Button("Annulla") { compress.cancel() }.font(.system(size: 14, weight: .semibold)).tint(ShellTheme.rose)
                }
                ProgressView(value: running.fraction).tint(ShellTheme.gold)
                Text(status(running)).font(.caption).foregroundStyle(ShellTheme.muted)
            }
            .padding(14)
            .background(RoundedRectangle(cornerRadius: 18, style: .continuous).fill(ShellTheme.panel))
            .overlay(RoundedRectangle(cornerRadius: 18, style: .continuous).strokeBorder(ShellTheme.rim, lineWidth: 1))
            .padding(.horizontal, 16)
            .padding(.bottom, 12)
            .accessibilityIdentifier("nw.compress.banner")
        }
    }

    private func status(_ running: ShellCompress.Running) -> String {
        let percent = Int((running.fraction * 100).rounded())
        if running.paused { return running.target.expand ? L("Decompressione in pausa mentre giochi") : L("Compressione in pausa mentre giochi") }
        switch running.phase {
        case .compressing where running.target.expand: return L("Decompressione in corso · %ld%%", percent)
        case .compressing: return L("Compressione in corso (%@) · %ld%%", running.target.format.rawValue, percent)
        case .verifying: return L("Verifica · %ld%%", percent)
        case .replacing: return L("Quasi fatto…")
        }
    }
}

struct ShellCompressConfirmation: ViewModifier {
    @State private var compress = ShellCompress.shared
    func body(content: Content) -> some View {
        content.alert(compress.pending?.expand == true ? "Decomprimere il gioco?" : "Comprimere il gioco?",
                      isPresented: Binding(get: { compress.pending != nil }, set: { if !$0 { compress.pending = nil } }),
                      presenting: compress.pending) { target in
            Button("Annulla", role: .cancel) { compress.pending = nil }
                .accessibilityIdentifier("nw.compress.cancel")
            Button(target.expand ? "Decomprimi" : "Comprimi") { compress.confirm(target) }
        } message: { target in
            if target.expand, target.kind == .wii {
                Text(L("Il gioco resta in formato RVZ, senza compressione, e occuperà al massimo %@. Durante la decompressione servono %@ liberi.",
                       ShellCompressSpace.text(target.expandedBytes), ShellCompressSpace.text(compress.pendingNeed)))
            } else if target.expand, target.kind == .wiiu || target.kind == .x360 {
                Text(L("Il gioco torna alla sua cartella, con i file identici byte per byte, e occuperà %@. Durante la decompressione servono %@ liberi.",
                       ShellCompressSpace.text(target.expandedBytes), ShellCompressSpace.text(compress.pendingNeed)))
            } else if target.expand {
                Text(L("Il gioco torna al file originale, identico byte per byte, e occuperà %@. Durante la decompressione servono %@ liberi.",
                       ShellCompressSpace.text(target.expandedBytes), ShellCompressSpace.text(compress.pendingNeed)))
            } else {
                Text(L("Il gioco resta giocabile senza decomprimerlo (%@). Durante la compressione servono %@ liberi.",
                       target.format.rawValue, ShellCompressSpace.text(compress.pendingNeed)))
            }
        }
    }
}

extension View {
    func shellCompressConfirmation() -> some View { modifier(ShellCompressConfirmation()) }
}

struct ShellCompressSection: View {
    let target: ShellCompressTarget?
    let current: ShellCompressFormat?
    var expand: ShellCompressTarget? = nil
    @State private var compress = ShellCompress.shared
    var body: some View {
        if target != nil || current != nil {
            Section {
                if let current {
                    ShellInfoRow("Formato del file", value: current.rawValue)
                    if let expand {
                        Button {
                            compress.request(expand)
                        } label: {
                            Label("Decomprimi", systemImage: "archivebox.circle")
                        }
                        .disabled(compress.running != nil)
                    } else {
                        ShellCaption("Il gioco è già compresso.")
                    }
                } else if let target {
                    Button {
                        compress.request(target)
                    } label: {
                        Label("Comprimi", systemImage: "archivebox")
                    }
                    .disabled(compress.running != nil)
                    ShellInfoRow("Formato del file", value: target.format.rawValue)
                }
            } header: { Text("Archiviazione") }
        }
    }
}

#if NW_TOOLS_DEV_IMPORT
enum ShellCompressDev {
    @MainActor static func fpsLogIfRequested() {
        guard ProcessInfo.processInfo.arguments.contains("--nw-fps-log") else { return }
        let documents = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
        let file = documents.appendingPathComponent("fps-log.txt")
        try? Data().write(to: file)
        let started = Date()
        Timer.scheduledTimer(withTimeInterval: 0.5, repeats: true) { _ in
            Task { @MainActor in
                let reading = ShellSessionCenter.shared.current?.readFPS().long ?? "-"
                let line = String(format: "%.1f\t%@\n", Date().timeIntervalSince(started), reading)
                if let handle = try? FileHandle(forWritingTo: file) { _ = try? handle.seekToEnd(); try? handle.write(contentsOf: Data(line.utf8)); try? handle.close() }
            }
        }
    }

    @MainActor static func startIfRequested() {
        fpsLogIfRequested()
#if NW_UNIFIED_COLLECTION
        if let index = ProcessInfo.processInfo.arguments.firstIndex(of: "--nw-3ds-boot"), index + 1 < ProcessInfo.processInfo.arguments.count {
            let name = ProcessInfo.processInfo.arguments[index + 1]
            DispatchQueue.main.asyncAfter(deadline: .now() + 3) {
                NWUnifiedLibrary.shell.refresh()
                if let game = NWUnifiedLibrary.shell.games.first(where: { $0.additional?.url.lastPathComponent == name }) {
                    ShellOtherPlayers.shared.launch(game)
                }
            }
        }
#endif
        let arguments = ProcessInfo.processInfo.arguments
        guard let index = arguments.firstIndex(of: "--nw-compress"), index + 1 < arguments.count else { return }
        let value = arguments[index + 1]
        let documents = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
        let target: ShellCompressTarget?
        if value.hasPrefix("vita:") {
            let id = String(value.dropFirst(5))
            target = ShellCompressTarget.vita(folder: NWVitaGames.location(id), titleID: id, title: id)
        } else {
            let url = documents.appendingPathComponent(value)
            if let game = NWPlayerLibrary.games().first(where: { $0.url.standardizedFileURL == url.standardizedFileURL }) {
                target = arguments.contains("--nw-compress-expand") ? ShellCompressTarget.expand(game) : ShellCompressTarget.disc(game)
            } else {
                target = ShellCompressTarget.threeDS(url, title: url.deletingPathExtension().lastPathComponent)
            }
        }
        guard let target else { write(["error": "no target for " + value]); return }
        let started = Date()
        _ = NotificationCenter.default.addObserver(forName: ShellCompress.finished, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated {
                write(["target": value, "message": ShellState.shared.message ?? "", "seconds": Date().timeIntervalSince(started),
                       "sourceExists": FileManager.default.fileExists(atPath: target.source.path),
                       "destinationExists": FileManager.default.fileExists(atPath: target.destination.path)])
            }
        }
        ShellCompress.shared.request(target)
        if ShellCompress.shared.pending != nil, arguments.contains("--nw-compress-ask") { return }
        if let pending = ShellCompress.shared.pending {
            ShellCompress.shared.confirm(pending)
        } else {
            write(["target": value, "message": ShellState.shared.message ?? "", "refused": true])
        }
    }

    @MainActor private static func write(_ values: [String: Any]) {
        let documents = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
        if let data = try? ShellJSON.data(values, options: [.prettyPrinted, .sortedKeys]) {
            try? data.write(to: documents.appendingPathComponent("ShellCompressResult.json"))
        }
    }
}
#endif
