// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation
import Observation
import UIKit

@MainActor
final class ShellPlayClock {
    static let shared = ShellPlayClock()

    private final class Run {
        weak var session: (any ShellEmulatorSession)?
        let game: String
        var key: String?
        var asking = false
        var seconds: TimeInterval = 0
        var since: TimeInterval?
        init(_ session: any ShellEmulatorSession, game: String) { self.session = session; self.game = game }
        var unsaved: TimeInterval { seconds + (since.map { max(0, ShellPlayClock.now - $0) } ?? 0) }
    }
    private var run: Run?
    private var started = false
    private var inFront = true
    private var studying = false

    private nonisolated static var now: TimeInterval { ProcessInfo.processInfo.systemUptime }

    func start() {
        guard !started else { return }
        started = true
        inFront = UIApplication.shared.applicationState == .active
        for (name, active) in [(UIApplication.willResignActiveNotification, false), (UIApplication.didBecomeActiveNotification, true)] {
            NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { _ in
                MainActor.assumeIsolated { ShellPlayClock.shared.inFront = active; ShellPlayClock.shared.update() }
            }
        }
        follow()
    }

    func study(shown: Bool) { studying = shown; update() }

    private func follow() {
        withObservationTracking { _ = playing } onChange: {
            Task { @MainActor in ShellPlayClock.shared.follow() }
        }
        update()
    }

    private var playing: (session: any ShellEmulatorSession, game: String, runs: Bool)? {
        guard let session = ShellSessionCenter.shared.current else { return nil }
        let game = session.console == .ps2 ? ShellState.shared.runningGame ?? "" : ""
        return (session, game, !session.pauseMenuVisible && !session.editingPad)
    }

    private func update() {
        let playing = playing
        if let old = run, playing.map({ $0.session !== old.session || $0.game != old.game }) ?? true {
            stop(old)
            run = nil
        }
        guard let playing else { return }
        let run = run ?? Run(playing.session, game: playing.game)
        self.run = run
        if playing.runs, inFront, !studying {
            if run.since == nil { run.since = Self.now }
        } else {
            stop(run)
        }
    }

    private func stop(_ run: Run) {
        run.seconds = run.unsaved
        run.since = nil
        store(run)
    }

    private func store(_ run: Run) {
        guard run.seconds >= 1 else { return }
        if let key = run.key {
            let whole = Int(run.seconds)
            Self.set(Self.stored(key) + whole, key)
            run.seconds -= TimeInterval(whole)
        } else if !run.asking, let session = run.session, session.capabilities.contains(.saveSlots) {
            run.asking = true
            session.manualSlots { [weak self] slots in
                run.asking = false
                guard let slots else { return }
                run.key = Self.key(slots.files)
                self?.store(run)
            }
        }
    }

    func seconds(_ files: ShellStateFiles) -> Int? {
        let key = Self.key(files)
        run?.key = key
        let total = Self.stored(key) + Int(run?.unsaved ?? 0)
        return total > 0 ? total : nil
    }

    func take(_ seconds: Int?, _ files: ShellStateFiles) {
        guard let seconds, seconds >= 0 else { return }
        let key = Self.key(files)
        Self.set(seconds, key)
        guard let run else { return }
        run.key = key
        run.seconds = 0
        if run.since != nil { run.since = Self.now }
    }

    private nonisolated static let store = "nw.playtime"
    private nonisolated static func key(_ files: ShellStateFiles) -> String {
        files.folder.pathComponents.suffix(2).joined(separator: "/") + "/" + files.prefix
    }
    private nonisolated static func stored(_ key: String) -> Int { (UserDefaults.standard.dictionary(forKey: store)?[key] as? NSNumber)?.intValue ?? 0 }
    private nonisolated static func set(_ seconds: Int?, _ key: String) {
        var times = UserDefaults.standard.dictionary(forKey: store) ?? [:]
        times[key] = seconds
        UserDefaults.standard.set(times, forKey: store)
    }
    nonisolated static func forget(_ files: ShellStateFiles) { set(nil, key(files)) }
    nonisolated static func moved(_ old: ShellStateFiles, to new: ShellStateFiles) {
        let seconds = stored(key(old))
        guard seconds > 0 else { return }
        if stored(key(new)) == 0 { set(seconds, key(new)) }
        set(nil, key(old))
    }
    nonisolated static func adopt(_ earlier: String, _ files: ShellStateFiles) {
        guard let seconds = UserDefaults.standard.object(forKey: earlier) as? Int else { return }
        if stored(key(files)) == 0 { set(seconds, key(files)) }
        UserDefaults.standard.removeObject(forKey: earlier)
    }
}
