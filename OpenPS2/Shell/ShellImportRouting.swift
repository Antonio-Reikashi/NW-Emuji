// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation

extension ShellImportProbe.Target {
    init?(_ console: ShellConsole) {
        switch console {
        case .ps2: self = .ps2
        case .psp: self = .psp
        case .vita: self = .vita
        case .n3ds: self = .n3ds
        case .gc: self = .gc
        case .wii, .wiiNunchuk, .wiiClassic, .wiiRemote: self = .wii
        case .nx: self = .nx
        case .x360: self = .x360
        case .xbox: self = .xbox
        case .wiiu: self = .wiiu
        case .ps1: self = .ps1
        case .vn: return nil
        default: self = .cartridge(console.rawValue)
        }
    }

    var discSystem: NWPlayerSystem? {
        switch self {
        case .ps2: return .ps2
        case .psp: return .psp
        case .gc: return .gc
        case .wii: return .wii
        case .nx: return .nx
        case .x360: return .x360
        case .xbox: return .xbox
        case .wiiu: return .wiiu
        default: return nil
        }
    }
}

enum ShellImportRouting {
    static var available: Set<ShellImportProbe.Target> {
        var out: Set<ShellImportProbe.Target> = [.vita]
        for system in NWPlayerSystem.allCases where system != .vn {
            switch system {
            case .ps2: out.insert(.ps2)
            case .psp: out.insert(.psp)
            case .gc: out.insert(.gc)
            case .wii: out.insert(.wii)
            case .nx: out.insert(.nx)
            case .x360: out.insert(.x360)
            case .xbox: out.insert(.xbox)
            case .wiiu: out.insert(.wiiu)
            case .vn: break
            }
        }
#if NW_UNIFIED_COLLECTION
        if NWStorage.built(.n3ds) { out.insert(.n3ds) }
#if NW_EMUJI_RETRO
        out.insert(.ps1)
        for system in GameSystem.allCases where system != .ps1 && NWStorage.retroGames(system.rawValue) != nil {
#if !NW_NATIVE_N64
            if system == .n64 { continue }
#endif
            if system.isComputer, !NWComputers.available(system) { continue }
            out.insert(.cartridge(system.rawValue))
        }
#endif
#endif
        return out
    }

    static func verdict(_ url: URL) -> ShellImportProbe.Verdict {
        ShellImportVerdicts.shared.verdict(url, probe: probe)
    }

    static func probe(_ url: URL) -> ShellImportProbe.Verdict {
        var verdict: ShellImportProbe.Verdict
        if url.pathExtension.lowercased() == "chd", let image = NWCImageOpen(url.path) {
            defer { NWCImageClose(image) }
            let source = ShellImportProbe.Source(size: NWCImageSize(image)) { offset, count in
                var out = [UInt8](repeating: 0, count: count)
                return NWCImageRead(image, offset, &out, count) == Int64(count) ? out : nil
            }
            verdict = ShellImportProbe.probeImage(source)
            verdict.tier = 2
        } else {
            verdict = ShellImportProbe.probe(url)
        }
        guard verdict.target == nil, verdict.problem == nil else { return verdict }
        if Set(verdict.candidates) == [.gc, .wii] {
            verdict.tier = 3
            switch ShellHomebrew.console(url) {
            case .gameCube: verdict.target = .gc
            case .wii: verdict.target = .wii
            case nil: verdict.problem = .unknown
            }
        } else if verdict.candidates == [.n3ds] {
            verdict.tier = 3
            verdict.target = .n3ds
            switch ShellDecryptedOnly.n3ds(url) {
            case .decrypted: break
            case .encrypted: verdict.problem = .encrypted
            case .unknown: verdict.problem = .damaged
            }
        }
        return verdict
    }

    static func message(_ problem: ShellImportProbe.Problem, url: URL, target: ShellImportProbe.Target?) -> String {
        let file = url.lastPathComponent
        if problem == .encrypted, target == .wiiu {
            return file + ": " + WL("WUD e WUX sono immagini cifrate del disco: NW-Emuji avvia soltanto software non cifrato (WUA o cartella del titolo).")
        }
        if problem == .encrypted, target != .wii { return file + ": " + ShellDecryptedOnly.message }
        if case .otherConsole = problem, let target, let off = ShellImportRouting.optional(target), !off.isOn { return file + ": " + off.offMessage }
        return ShellImportProbe.message(problem, file: file, console: target)
    }

    static func optional(_ target: ShellImportProbe.Target) -> ShellOptionalConsole? {
        switch target {
        case .nx: return .nx
        case .x360: return .x360
        case .xbox: return .xbox
        case .wiiu: return .wiiu
        default: return nil
        }
    }

    static func titleFolders(_ urls: [URL]) -> (files: [URL], vita: [URL], psp: [URL]) {
        var files: [URL] = [], vita: [URL] = [], psp: [URL] = []
        let fm = FileManager.default
        for url in urls {
            guard (try? url.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true else { files.append(url); continue }
            switch ShellImportProbe.folder(url) {
            case .vita: vita.append(url); continue
            case .pspExtracted: psp.append(url); continue
            case .none: break
            }
            var found: [URL] = []
            let walker = fm.enumerator(at: url, includingPropertiesForKeys: [.isRegularFileKey, .isDirectoryKey], options: [.skipsHiddenFiles])
            while let item = walker?.nextObject() as? URL {
                if (try? item.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true {
                    switch ShellImportProbe.folder(item) {
                    case .vita: vita.append(item); walker?.skipDescendants()
                    case .pspExtracted: psp.append(item); walker?.skipDescendants()
                    case .none: break
                    }
                    continue
                }
                if (try? item.resourceValues(forKeys: [.isRegularFileKey]).isRegularFile) == true { found.append(item) }
            }
            files += found.sorted { $0.path < $1.path }
        }
        return (files, vita, psp)
    }
}
