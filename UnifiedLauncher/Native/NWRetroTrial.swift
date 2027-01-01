// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EMUJI_RETRO
import Foundation

enum NWRetroTrial {
    struct Outcome {
        var resolved: [(URL, String)] = []
        var undecided: [URL] = []
    }

    struct Budget {
        var frames = 120
        var candidateSeconds = 0.6
        var fileSeconds = 1.5
        var importSeconds = 4.0
    }

    static var enabled: Bool { UserDefaults.standard.object(forKey: "nw.import.trialBoot") as? Bool ?? true }

    static func resolve(_ items: [(URL, [ShellImportProbe.Target])], budget: Budget = Budget()) async -> Outcome {
        let computers = items.filter { !choices($0.1).isEmpty }, items = items.filter { choices($0.1).isEmpty }
        var out = Outcome()
        var asked: Set<URL> = []
        for group in ShellComputerProbe.sets(computers.map(\.0)) + computers.map({ [$0.0] }) where !group.contains(where: asked.contains) {
            asked.formUnion(group)
            let common = group.map { url in Set(computers.first { $0.0 == url }.map { choices($0.1) } ?? []) }.reduce(Set(GameSystem.computers)) { $0.intersection($1) }
            let systems = GameSystem.computers.filter(common.contains)
            guard !systems.isEmpty, let chosen = await ShellComputerChoice.shared.ask(ShellComputerProbe.title(group), systems) else { out.undecided += group; continue }
            out.resolved += group.map { ($0, chosen.rawValue) }
        }
        guard !items.isEmpty else { return out }
        guard enabled else { out.undecided += items.map(\.0); return out }
        let booted = await Task.detached(priority: .utility) { run(items, budget: budget) }.value
        out.resolved += booted.resolved
        out.undecided += booted.undecided
        return out
    }

    private static func choices(_ candidates: [ShellImportProbe.Target]) -> [GameSystem] {
        candidates.compactMap { if case .cartridge(let raw) = $0 { GameSystem(rawValue: raw) } else { nil } }.filter { $0.isComputer && NWComputers.available($0) }
    }

    static func allowed() -> Bool {
        let info = ProcessInfo.processInfo
        return !info.isLowPowerModeEnabled && info.thermalState != .serious && info.thermalState != .critical
    }

    private static func seconds(since start: UInt64) -> Double { Double(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - start) / 1e9 }

    static func run(_ items: [(URL, [ShellImportProbe.Target])], budget: Budget) -> Outcome {
        var out = Outcome()
        let start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW)
        for (url, candidates) in items {
            let fileStart = clock_gettime_nsec_np(CLOCK_UPTIME_RAW)
            var passed: [String] = []
            var complete = true
            for case .cartridge(let raw) in candidates {
                guard let system = GameSystem(rawValue: raw), let kind = system.classicKind else { continue }
                let left = min(budget.candidateSeconds, budget.fileSeconds - seconds(since: fileStart), budget.importSeconds - seconds(since: start))
                guard left > 0.05, allowed() else { complete = false; break }
                switch boots(url, kind: kind, frames: budget.frames, seconds: left) {
                case .yes: passed.append(raw)
                case .no: break
                case .unknown: complete = false
                }
            }
            if complete, passed.count == 1 { out.resolved.append((url, passed[0])) } else { out.undecided.append(url) }
        }
        return out
    }

    enum Answer { case yes, no, unknown }

    static func boots(_ url: URL, kind: Int32, frames: Int, seconds: Double) -> Answer {
        let start = clock_gettime_nsec_np(CLOCK_UPTIME_RAW)
        guard let core = NWClassicCreate(url.path, kind) else { return .no }
        defer { NWClassicDestroy(core) }
        var pictures = Set<UInt64>()
        var colors = 0
        for frame in 0..<frames {
            if Double(clock_gettime_nsec_np(CLOCK_UPTIME_RAW) - start) / 1e9 > seconds { return .unknown }
            NWClassicFrame(core)
            guard frame % 10 == 9, let pixels = NWClassicPixels(core) else { continue }
            let count = Int(NWClassicWidth(core)) * Int(NWClassicHeight(core))
            guard count > 0 else { continue }
            var hash: UInt64 = 1469598103934665603
            var seen = Set<UInt32>()
            for index in stride(from: 0, to: count, by: 3) {
                let pixel = pixels[index]
                hash = (hash ^ UInt64(pixel)) &* 1099511628211
                if seen.count <= 64 { seen.insert(pixel) }
            }
            pictures.insert(hash)
            colors = max(colors, seen.count)
        }
        return NWClassicVideoCount(core) >= UInt64(frames) && colors >= 3 && pictures.count >= 2 ? .yes : .no
    }
}
#endif
