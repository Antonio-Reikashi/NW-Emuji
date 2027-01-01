// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import AVFoundation
import SwiftUI
import UIKit

@MainActor
final class ShellAmbient {
    static let shared = ShellAmbient()
    static let enabledKey = "nw.ambient.enabled"
    static let volumeKey = "nw.ambient.level"
    static let defaultVolume: Double = 0.3

    struct Track: Identifiable {
        let id: String; let title: String; let resource: String; let ext: String
        var url: URL? { Bundle.main.url(forResource: resource, withExtension: ext) }
    }
    static let tracks: [Track] = [
        Track(id: "alpha-waves", title: "Alpha Wave Sanctuary", resource: "AlphaWaves", ext: "mp3"),
        Track(id: "blue-horizon-drift", title: "Blue Horizon Drift", resource: "Blue_Horizon_Drift", ext: "caf"),
        Track(id: "alpha-horizon", title: "Alpha Horizon", resource: "Alpha_Horizon", ext: "caf"),
        Track(id: "memories-of-the-past", title: "Memories of the Past", resource: "Memories_of_the_Past", ext: "caf"),
        Track(id: "cyan-stillness", title: "Cyan Stillness", resource: "Cyan_Stillness", ext: "caf"),
        Track(id: "quiet-digital-horizon", title: "Quiet Digital Horizon", resource: "Quiet_Digital_Horizon", ext: "caf"),
    ].filter { $0.url != nil }
    static var hasMusic: Bool { !tracks.isEmpty }
    static let trackKey = "nw.ambient.track"
    static let defaultTrack = "memories-of-the-past"
    static let randomTrack = "random"
    static func legacy(_ id: String?) -> String? { id == "cyan-drift" ? "memories-of-the-past" : id }
    static var chosenTrack: String { legacy(UserDefaults.standard.string(forKey: trackKey)) ?? defaultTrack }
    private lazy var launchRandom: Track? = Self.tracks.randomElement()
    private var currentTrack: Track? {
        Self.chosenTrack == Self.randomTrack ? launchRandom : (Self.tracks.first { $0.id == Self.chosenTrack } ?? Self.tracks.first)
    }
    private var playingTrack: String?

    private var player: AVAudioPlayer?
    private var sources = Set<String>()
    private var foreground = true
    private var observers: [NSObjectProtocol] = []

    static var enabled: Bool { UserDefaults.standard.object(forKey: enabledKey) as? Bool ?? true }
    static var level: Double {
        let value = UserDefaults.standard.object(forKey: volumeKey) as? Double ?? defaultVolume
        return value.isFinite ? min(1, max(0.01, value)) : defaultVolume
    }
    static var volume: Double { 0.015 + 0.285 * pow(level, 1.6) }

    private init() {
        if let saved = UserDefaults.standard.string(forKey: Self.trackKey), let renamed = Self.legacy(saved), renamed != saved {
            UserDefaults.standard.set(renamed, forKey: Self.trackKey)
        }
        let center = NotificationCenter.default
        observers.append(center.addObserver(forName: AVAudioSession.interruptionNotification, object: nil, queue: .main) { note in
            let type = (note.userInfo?[AVAudioSessionInterruptionTypeKey] as? UInt) ?? 99
            MainActor.assumeIsolated { ShellAmbient.log("interruption type=\(type)"); ShellAmbient.shared.refresh() }
        })
        observers.append(center.addObserver(forName: AVAudioSession.mediaServicesWereResetNotification, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { ShellAmbient.shared.player = nil; ShellAmbient.shared.refresh() }
        })
        observers.append(center.addObserver(forName: UIApplication.didBecomeActiveNotification, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { ShellAmbient.shared.foreground = true; ShellAmbient.shared.refresh() }
        })
        observers.append(center.addObserver(forName: UIApplication.didEnterBackgroundNotification, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { ShellAmbient.shared.foreground = false; ShellAmbient.shared.player?.pause() }
        })
    }

    func set(_ source: String, active: Bool) {
        if active { sources.insert(source) } else { sources.remove(source) }
        refresh()
    }

    func setForeground(_ value: Bool) {
        foreground = value
        if value { refresh() } else { fadeTimer?.invalidate(); player?.pause() }
    }

    func refresh() {
        guard Self.enabled, Self.hasMusic, sources.isEmpty, foreground else {
            Self.log("skip enabled=\(Self.enabled) sources=\(sources.sorted()) foreground=\(foreground) state=\(UIApplication.shared.applicationState.rawValue)")
            fadeOut(); return
        }
        prepareSession()
        if let player, playingTrack != currentTrack?.id { player.stop(); self.player = nil }
        if player == nil {
            guard let track = currentTrack, let url = track.url else { Self.log("no lounge music in this build"); return }
            playingTrack = track.id
            let made: AVAudioPlayer
            do { made = try AVAudioPlayer(contentsOf: url) } catch { Self.log("player error \(error.localizedDescription)"); retry(); return }
            made.numberOfLoops = -1
            made.volume = 0
            made.prepareToPlay()
            player = made
        }
        guard let player else { return }
        if !player.isPlaying, !player.play() { retry() }
        Self.log("refresh playing=\(player.isPlaying) volume=\(player.volume) target=\(Self.volume)")
        watch()
        fade(to: Float(Self.volume), over: 1.5)
    }

    private var fadeTimer: Timer?
    private func fade(to target: Float, over seconds: Double, then done: (@MainActor () -> Void)? = nil) {
        fadeTimer?.invalidate()
        guard let player else { return }
        let start = player.volume, steps = max(1, Int(seconds * 20))
        var step = 0
        fadeTimer = Timer.scheduledTimer(withTimeInterval: seconds / Double(steps), repeats: true) { _ in
            MainActor.assumeIsolated {
                step += 1
                let t = Float(step) / Float(steps)
                ShellAmbient.shared.player?.volume = start + (target - start) * t
                if step >= steps {
                    ShellAmbient.shared.fadeTimer?.invalidate()
                    done?()
                }
            }
        }
    }

    private var watchStarted = false
    private func watch() {
        guard !watchStarted else { return }
        watchStarted = true
        let started = player?.currentTime ?? 0
        DispatchQueue.main.asyncAfter(deadline: .now() + 2.5) {
            MainActor.assumeIsolated {
                let ambient = ShellAmbient.shared
                ambient.watchStarted = false
                guard Self.enabled, ambient.sources.isEmpty, ambient.foreground, let player = ambient.player else { return }
                let moved = player.currentTime != started
                let session = AVAudioSession.sharedInstance()
                Self.log("watch playing=\(player.isPlaying) moved=\(moved) t=\(player.currentTime) volume=\(player.volume) category=\(session.category.rawValue) options=\(session.categoryOptions.rawValue) outputVolume=\(session.outputVolume) route=\(session.currentRoute.outputs.map(\.portType.rawValue))")
                if !player.isPlaying || !moved {
                    ambient.player?.stop()
                    ambient.player = nil
                    ambient.refresh()
                }
            }
        }
    }

    static func log(_ line: String) {
        let dir = NWStorage.logs
        try? FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        let url = dir.appendingPathComponent("ambient.txt")
        if let size = (try? FileManager.default.attributesOfItem(atPath: url.path))?[.size] as? Int, size > 64_000 { try? FileManager.default.removeItem(at: url) }
        let text = "[\(String(format: "%.2f", CACurrentMediaTime()))] \(line)\n"
        if let handle = try? FileHandle(forWritingTo: url) { _ = try? handle.seekToEnd(); try? handle.write(contentsOf: Data(text.utf8)); try? handle.close() }
        else { try? Data(text.utf8).write(to: url) }
    }

    private func prepareSession() {
        let session = AVAudioSession.sharedInstance()
        do {
            if session.category != .playback || !session.categoryOptions.contains(.mixWithOthers) {
                try session.setCategory(.playback, mode: .default, options: [.mixWithOthers])
            }
            try session.setActive(true)
        } catch {
            Self.log("session error \(error.localizedDescription)")
            retry()
        }
    }

    private var retries = 0
    private func retry() {
        guard retries < 5 else { return }
        retries += 1
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.6) {
            MainActor.assumeIsolated {
                let ambient = ShellAmbient.shared
                if ambient.player?.isPlaying != true { ambient.refresh() } else { ambient.retries = 0 }
            }
        }
    }

    private func fadeOut() {
        guard let player, player.isPlaying else { return }
        let current = player
        fade(to: 0, over: 0.8) { [weak self] in
            guard let self, !self.sources.isEmpty || !Self.enabled || !self.foreground, self.player === current else { return }
            current.pause()
        }
    }
}

struct ShellAmbientRows: View {
    @AppStorage(ShellAmbient.enabledKey) private var enabled = true
    @AppStorage(ShellAmbient.trackKey) private var track = ShellAmbient.defaultTrack
    @AppStorage(ShellAmbient.volumeKey) private var volume = ShellAmbient.defaultVolume

    var body: some View {
        if ShellAmbient.hasMusic {
            Toggle(isOn: $enabled) { ShellSwitchLabel("Musica nella home", symbol: "music.note") }
                .onChange(of: enabled) { _, _ in ShellAmbient.shared.refresh() }
            if enabled {
                ShellPicker(selection: $track) {
                    ForEach(ShellAmbient.tracks) { Text(verbatim: $0.title).tag($0.id) }
                    Text("Casuale a ogni avvio").tag(ShellAmbient.randomTrack)
                } label: { Label("Brano", systemImage: "music.note.list") }
                .onChange(of: track) { _, _ in ShellAmbient.shared.refresh() }
                ShellSliderRow("Volume della musica", value: L("%ld%%", Int((volume * 100).rounded())), position: $volume, in: 0.01...1, step: 0.01)
                    .onChange(of: volume) { _, _ in ShellAmbient.shared.refresh() }
            }
        }
    }
}
