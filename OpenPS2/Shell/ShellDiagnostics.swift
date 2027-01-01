// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import AVFoundation
import CryptoKit
import MachO
import MessageUI
import MetricKit
import SafariServices
import SwiftUI
import UIKit

@MainActor
final class ShellDiagnostics {
    static let shared = ShellDiagnostics()
    static let enabledKey = "nw.diagnostics.enabled"
    static let openSessionKey = "nw.diagnostics.open-session"
    static var enabled: Bool { UserDefaults.standard.object(forKey: enabledKey) as? Bool ?? true }

    let store = NWDiagStore()
    private var started = false
    private var active: Active?
    private var timer: DispatchSourceTimer?
    private var observers: [NSObjectProtocol] = []
    private var metrics: NWDiagMetricKit?

    private final class Active {
        let sid = String(format: "%08x", UInt32.random(in: 0...UInt32.max))
        let console: String
        weak var session: (any ShellEmulatorSession)?
        var headerSent = false
        var tick = 0
        var firstFrame: Int?
        var frameGen = -1
        var frameGenSwitches = 0
        var frameGenSeconds = 0
        var thermal = -1
        var pausedSeconds = 0
        var busy: NWDiagPhase?
        init(console: String, session: any ShellEmulatorSession) { self.console = console; self.session = session }
    }

    static func start() { shared.startOnce() }

    private func startOnce() {
        guard !started else { return }
        started = true
        let unclosed = UserDefaults.standard.string(forKey: Self.openSessionKey)
        UserDefaults.standard.removeObject(forKey: Self.openSessionKey)
        let stop = ShellStopReport.shared.start(recording: Self.enabled)
        if Self.enabled {
            store.launched(unclosedSession: unclosed, stop: stop)
            metrics = NWDiagMetricKit(store: store)
        }
        noteLastExit()
        let center = NotificationCenter.default
        observers.append(center.addObserver(forName: ShellSessionCenter.sessionChanged, object: nil, queue: .main) { note in
            let active = note.userInfo?["active"] as? Bool ?? false
            let source = note.userInfo?["source"] as? String
            MainActor.assumeIsolated {
                let diagnostics = ShellDiagnostics.shared
                if active, let session = ShellSessionCenter.shared.current {
                    diagnostics.begin(session)
                } else if !active, let running = diagnostics.active?.session,
                          source == nil || ShellSessionCenter.source(running.console) == source {
                    diagnostics.end()
                }
            }
        })
        observers.append(center.addObserver(forName: .init("NWEngineFailure"), object: nil, queue: .main) { note in
            guard let code = note.userInfo?["console"] as? String, let console = ShellConsole(rawValue: code),
                  let reason = note.userInfo?["reason"] as? String else { return }
            MainActor.assumeIsolated { ShellDiagnostics.noteEngineFailure(console: console, reason: reason) }
        })
        observers.append(center.addObserver(forName: UIApplication.didEnterBackgroundNotification, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated {
                let diagnostics = ShellDiagnostics.shared
                if let sid = diagnostics.active?.sid { UserDefaults.standard.set(sid + ":background", forKey: Self.openSessionKey) }
                diagnostics.store.flushSoon()
            }
        })
        observers.append(center.addObserver(forName: UIApplication.willEnterForegroundNotification, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated {
                if let sid = ShellDiagnostics.shared.active?.sid { UserDefaults.standard.set(sid, forKey: Self.openSessionKey) }
            }
        })
        observers.append(center.addObserver(forName: Notification.Name("ARMSX2iOSReturnToMenu"), object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { ShellDiagnostics.shared.event(["ev": "engine-stop"]) }
        })
        observers.append(center.addObserver(forName: NWVitaPlayHost.sessionEndedNotification, object: nil, queue: .main) { note in
            var fields: [String: Int] = [:]
            for (key, value) in note.userInfo ?? [:] {
                if let key = key as? String, let number = value as? NSNumber, let name = NWDiagSanitizer.identifier(key) { fields[name] = number.intValue }
            }
            MainActor.assumeIsolated {
                var line: [String: Any] = fields
                line["ev"] = "vita-session-end"
                ShellDiagnostics.shared.event(line)
            }
        })
        followPS2()
        if ShellState.shared.runningGame != nil { begin(ShellPS2Session.shared) }
        checkFrameMaker()
    }

    nonisolated private static let frameMakerKey = "nw.diagnostics.frame-maker"
    nonisolated private static let frameMakerBuildKey = "nw.diagnostics.frame-maker-build"

    private func checkFrameMaker() {
        let build = Bundle.main.object(forInfoDictionaryKey: "CFBundleVersion") as? String ?? ""
        guard NWFrameMakerCheck.available(), Self.enabled,
              UserDefaults.standard.string(forKey: Self.frameMakerBuildKey) != build else { return }
        DispatchQueue.main.asyncAfter(deadline: .now() + 10) {
            MainActor.assumeIsolated {
                guard ShellDiagnostics.shared.active == nil, UIApplication.shared.applicationState == .active else { return }
                DispatchQueue.global(qos: .userInitiated).async {
                    guard let numbers = NWFrameMakerCheck.run() else { return }
                    UserDefaults.standard.set(numbers, forKey: Self.frameMakerKey)
                    UserDefaults.standard.set(build, forKey: Self.frameMakerBuildKey)
                }
            }
        }
    }

    private func followPS2() {
        withObservationTracking {
            _ = ShellState.shared.runningGame
        } onChange: {
            DispatchQueue.main.async {
                MainActor.assumeIsolated {
                    let diagnostics = ShellDiagnostics.shared
                    if ShellState.shared.runningGame != nil {
                        if diagnostics.active?.console != "ps2" { diagnostics.begin(ShellPS2Session.shared) }
                    } else if diagnostics.active?.console == "ps2" {
                        diagnostics.end()
                    }
                    diagnostics.followPS2()
                }
            }
        }
    }

    func setEnabled(_ on: Bool) {
        UserDefaults.standard.set(on, forKey: Self.enabledKey)
        if on {
            if metrics == nil { metrics = NWDiagMetricKit(store: store) }
            if let session = ShellSessionCenter.shared.current, active == nil { begin(session) }
        } else {
            stopTimer()
            active = nil
            UserDefaults.standard.removeObject(forKey: Self.openSessionKey)
            metrics?.stop(); metrics = nil
            NWStopClose()
            store.deleteAll { }
        }
    }

    private func begin(_ session: any ShellEmulatorSession) {
        if active != nil { end() }
        guard Self.enabled else { return }
        let console = Self.consoleCode(session.console)
        let entry = Active(console: console, session: session)
        active = entry
        NWFrameMakerCheck.cancel()
        UserDefaults.standard.set(entry.sid, forKey: Self.openSessionKey)
        store.beginSession(sid: entry.sid, console: console, code: UInt32((ShellConsole.allCases.firstIndex(of: session.console) ?? 99) + 1))
        if let numbers = UserDefaults.standard.dictionary(forKey: Self.frameMakerKey) as? [String: Double] {
            event((numbers as [String: Any]).merging(["ev": "frame-maker"]) { $1 })
            UserDefaults.standard.removeObject(forKey: Self.frameMakerKey)
        }
        startTimer()
    }

    private func end() {
        guard let entry = active else { return }
        stopTimer()
        if !entry.headerSent { sendHeader(entry) }
        NWDiagCrumbSetPhase(NWDiagPhaseEnding)
        if entry.firstFrame == nil { event(["ev": "boot-failed", "seconds": entry.tick]) }
        store.endSession(sid: entry.sid, console: entry.console, summary: [
            "boot": entry.firstFrame != nil ? 1 : 0, "firstFrame": entry.firstFrame ?? -1, "seconds": entry.tick,
            "pausedSeconds": entry.pausedSeconds, "fgSwitches": entry.frameGenSwitches, "fgSeconds": entry.frameGenSeconds,
        ])
        active = nil
        UserDefaults.standard.removeObject(forKey: Self.openSessionKey)
        checkFrameMaker()
    }

    private func startTimer() {
        stopTimer()
        let timer = DispatchSource.makeTimerSource(queue: .main)
        timer.schedule(deadline: .now() + 1, repeating: 1, leeway: .milliseconds(200))
        timer.setEventHandler { MainActor.assumeIsolated { ShellDiagnostics.shared.sample() } }
        timer.resume()
        self.timer = timer
    }

    private func stopTimer() { timer?.cancel(); timer = nil }

    static func noteStateLoading() { shared.busy(NWDiagPhaseLoadingState, code: NWDiagEventCode.stateLoading) }
    static func noteStateLoad(_ ok: Bool) { shared.active?.busy = nil; shared.event(stateFields("state-load", ok)) }
    static func noteStateSaving() { shared.busy(NWDiagPhaseSavingState, code: NWDiagEventCode.stateSaving) }
    static func noteStateSave(_ ok: Bool) { shared.active?.busy = nil; shared.event(stateFields("state-save", ok)) }
    static var stateResult: Int?
    private static func stateFields(_ event: String, _ ok: Bool) -> [String: Any] {
        var fields: [String: Any] = ["ev": event, "ok": ok ? 1 : 0]
        if let code = stateResult { fields["code"] = code }
        stateResult = nil
        return fields
    }

    private func busy(_ phase: NWDiagPhase, code: UInt32) {
        guard let entry = active else { return }
        entry.busy = phase
        NWDiagCrumbSetPhase(phase)
        NWDiagCrumbSetEvent(code)
    }

    func event(_ fields: [String: Any]) {
        guard let entry = active, Self.enabled else { return }
        var line = fields
        line["t"] = entry.tick
        NWDiagCrumbSetEvent(NWDiagEventCode.code(fields["ev"] as? String ?? "", ok: (fields["ok"] as? Int ?? 1) != 0))
        store.event(sid: entry.sid, line)
    }

    private func sample() {
        guard let entry = active, let session = entry.session else { end(); return }
        let cost = NWDiagThreadCPUMicros()
        defer { store.addCost(main: NWDiagThreadCPUMicros() &- cost) }
        entry.tick += 1
        if !entry.headerSent, entry.tick >= 2 { sendHeader(entry) }

        var probe = NWDiagProbe(sid: entry.sid, console: entry.console, tick: entry.tick)
        probe.paused = session.pauseMenuVisible || session.editingPad
        Self.read(session, into: &probe)
        for (key, value) in ShellBackendStatus.shared.diagnosticFields(for: session.console) {
            probe.value(key, value)
        }
        var game = 0.0, shown = 0.0
        if NWFrameGenMeter.readGameRate(&game, shownRate: &shown) {
            probe.values["fgGame"] = game
            probe.values["fgShown"] = shown
            if shown > game + 1 { entry.frameGenSeconds += 1 }
        }
        if entry.tick % 10 == 1 {
            let mode = ShellFrameGenStore.running(session)?.read().rawValue ?? 0
            if entry.frameGen >= 0, mode != entry.frameGen {
                entry.frameGenSwitches += 1
                event(["ev": "framegen", "mode": mode])
            }
            entry.frameGen = mode
        }
        probe.values["fg"] = Double(max(0, entry.frameGen))
        probe.values["up"] = Double(ShellUpscale.level(session.console))
        let thermal = ShellThermal.shared.state.rawValue
        if thermal != entry.thermal, entry.thermal >= 0 { event(["ev": "thermal", "state": thermal]) }
        entry.thermal = thermal
        probe.values["th"] = Double(thermal)
        if probe.paused { entry.pausedSeconds += 1 }
        if entry.firstFrame == nil, !probe.paused, (probe.values["fps"] ?? 0) > 0 {
            entry.firstFrame = entry.tick
            event(["ev": "boot", "ok": 1, "firstFrame": entry.tick])
        }
        if entry.firstFrame == nil, entry.tick == 30 || entry.tick == 90 { event(["ev": "no-frame-yet", "seconds": entry.tick]) }
        if session.console != .x360, entry.tick == 5 || entry.tick == 20 || entry.firstFrame == entry.tick { store.reinstallCrashHandlers() }
        let phase: NWDiagPhase = entry.busy ?? (probe.paused ? NWDiagPhasePaused : entry.firstFrame == nil ? NWDiagPhaseBooting
            : ShellFastForward.shared.active ? NWDiagPhaseFastForward : NWDiagPhaseRunning)
        NWDiagCrumbSetPhase(phase)
        store.sample(probe)
    }

    private func sendHeader(_ entry: Active) {
        entry.headerSent = true
        guard let session = entry.session else { return }
        var settings: [String: Any] = [
            "upscaleMode": ShellUpscale.mode(session.console).rawValue,
            "frameGen": max(0, entry.frameGen),
        ]
        if let target = ShellUpscale.target(session.console) { settings["resolution"] = target.target() }
        if let scale = ShellUpscale.scale(session.console) { settings["upscaleScale"] = scale }
#if !NW_NOSWITCH
        if entry.console == "nx" {
            let prefs = ShellSwitchHost.runningPrefs()
            settings["resolutionScale"] = prefs.resolutionScale
            settings["drawnScale"] = prefs.drawnScale
            settings["docked"] = prefs.docked
            settings["gpuHigh"] = prefs.gpuHigh
            settings["asyncShaders"] = prefs.asyncShaders
            settings["presentFilter"] = prefs.presentFilter
        }
#endif
        if entry.console == "ps2" {
            settings["bios"] = ARMSX2Bridge.isEmujiBIOSActive() ? "emuji" : "console"
            settings["realtimePriority"] = ARMSX2Bridge.getINIBool("EmuCore", key: "NWWorkgroupJoin", defaultValue: false)
            settings["mtvu"] = ARMSX2Bridge.getINIBool("EmuCore/Speedhacks", key: "vuThread", defaultValue: false)
        }
        store.header(sid: entry.sid, [
            "console": entry.console, "engine": "emuji-" + entry.console,
            "settings": settings, "lowPower": ProcessInfo.processInfo.isLowPowerModeEnabled ? 1 : 0,
            "thermal": ShellThermal.shared.state.rawValue,
        ])
    }

    static func noteRefusedFile(console: ShellConsole, reason: String) {
        guard enabled else { return }
        shared.store.appEvent("file-refused", ["console": consoleCode(console), "reason": scrubbed(reason)])
    }

    private func noteLastExit() {
        let url = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("Diagnostics/exit-caller.txt")
        guard let text = try? String(contentsOf: url, encoding: .utf8) else { return }
        try? FileManager.default.removeItem(at: url)
        guard Self.enabled else { return }
        var lines = text.split(separator: "\n").map(String.init)
        guard !lines.isEmpty else { return }
        let head = lines.removeFirst().split(separator: "\t").map(String.init)
        let frames = lines.prefix(24).map { $0.replacingOccurrences(of: "\t", with: " ") }
        store.appEvent("process-exit", ["at": Int(head.first ?? "") ?? 0, "thread": head.count > 1 ? head[1] : "-",
                                        "frames": frames.joined(separator: " | ")])
    }

    static func noteEngineFailure(console: ShellConsole, reason: String) {
        guard enabled else { return }
        shared.store.appEvent("engine-failed", ["console": consoleCode(console), "reason": scrubbed(reason)])
    }

    static func noteStudyPage(_ code: Int) {
        guard enabled else { return }
        shared.store.appEvent("study-page-failed", ["code": code])
    }

    static func consoleCode(_ console: ShellConsole) -> String {
        switch console {
        case .wii, .wiiNunchuk, .wiiClassic, .wiiRemote: "wii"
        default: console.rawValue
        }
    }

    static func scrubbed(_ reason: String) -> String {
        let patterns = [#"[0-9A-Fa-f]{8,}"#, #"\b[A-Z]{4}[-_ ]?\d{3}\.?\d{2}\b"#, #"\b[A-Z]{4}\d{5}\b"#, #"\b[A-Z0-9]{6}\b(?=\W|$)"#, #"[^\s/\\]+\.[A-Za-z0-9]{2,5}\b"#]
        var text = String(reason.prefix(240))
        for pattern in patterns { text = text.replacingOccurrences(of: pattern, with: "…", options: .regularExpression) }
        return text
    }

    private static func read(_ session: any ShellEmulatorSession, into probe: inout NWDiagProbe) {
        switch session.console {
        case .ps2:
            let sample = NWPS2ReadVideoFPS()
            guard sample.valid.boolValue else { return }
            probe.value("fps", sample.gameFPSValid.boolValue ? sample.gameFPS : sample.videoFPS)
            probe.value("vps", sample.videoFPS)
            if sample.speedValid.boolValue { probe.value("spd", sample.speedPercent) }
        case .psp:
            let values = NWPSPReadSpeed() ?? [:]
            probe.value("fps", values["fps"]?.doubleValue)
            probe.value("vps", values["vps"]?.doubleValue)
            probe.value("spd", values["speed"]?.doubleValue)
            for (key, value) in NWPSPReadDiagnostics() ?? [:] { probe.total("psp." + key, value.doubleValue) }
        case .vita:
            let values = NWVitaPlayHost.shared().metrics()
            probe.value("fps", values["fps"]?.doubleValue)
            probe.value("hostFPS", values["hostFPS"]?.doubleValue)
            probe.value("spd", values["speed"]?.doubleValue)
            probe.value("cpuCores", values["cpuCores"]?.doubleValue)
            for key in ["frames", "presents", "pipelineSkips", "paceShown", "paceEven", "paceUneven", "paceLate", "guestFrames", "guestOnTime", "guestVblanks",
                        "paceHold1", "paceHold2", "paceHold3", "paceHold4", "paceHold5", "paceHold6", "paceHold7", "paceHold8"] { probe.total("vita." + key, values[key]?.doubleValue) }
            probe.value("vita.paceLocked", values["paceLocked"]?.doubleValue)
            probe.total("vita.audioUnderruns", values["audioUnderruns"]?.doubleValue)
            probe.total("vita.audioFailures", values["audioFailures"]?.doubleValue)
            if let status = values["audioStatus"]?.intValue, status != 0 { probe.value("vita.audioStatus", Double(status)) }
            for key in ["audioQueueFrames", "audioSessionActive", "audioCategory"] {
                if let number = values[key]?.intValue, number >= 0 { probe.value("vita." + key, Double(number)) }
            }
        case .wiiu:
            var stats = wiiuc_stats()
            guard wiiuc_get_stats(&stats) == 0 else { return }
            probe.value("fps", Double(stats.fps))
            probe.value("wiiu.cpuCores", Double(stats.cpu_cores))
            var audio = wiiuc_audio_stats()
            guard wiiuc_get_audio_stats(&audio) == 0, audio.frames_played > 0 else { return }
            probe.total("wiiu.audioPlayed", Double(audio.frames_played))
            probe.total("wiiu.audioMissing", Double(audio.frames_missing))
            probe.total("wiiu.audioProduced", Double(audio.frames_produced))
            probe.total("wiiu.audioGaps", Double(audio.gaps))
            probe.total("wiiu.audioDrops", Double(audio.blocks_dropped))
            probe.total("wiiu.audioLate", Double(audio.late_slots))
            probe.total("wiiu.audioResets", Double(audio.slot_resets))
            probe.value("wiiu.audioMinMs", Double(audio.level_min_ms))
            probe.value("wiiu.audioAvgMs", Double(audio.level_avg_ms))
            probe.value("wiiu.audioTargetMs", Double(audio.target_ms))
            probe.value("wiiu.audioCallGapMs", Double(audio.update_gap_max_ms))
            probe.value("wiiu.audioPull", Double(audio.max_pull))
            probe.value("wiiu.audioRate", Double(audio.output_rate))
            let audioSession = AVAudioSession.sharedInstance()
            probe.value("wiiu.audioIOMs", audioSession.ioBufferDuration * 1000)
            probe.value("wiiu.audioSessionRate", audioSession.sampleRate)
            let port = audioSession.currentRoute.outputs.first?.portType
            probe.value("wiiu.audioRoute", port == .builtInSpeaker ? 1 : port == .headphones ? 2 : port == .bluetoothA2DP ? 3 : port == .bluetoothLE ? 4 : port == .airPlay ? 5 : port == .builtInReceiver ? 6 : port == nil ? 0 : 9)
        case .xbox:
            var stats = xboxc_stats()
            guard xboxc_get_stats(&stats) == 0 else { return }
            probe.value("fps", Double(stats.fps))
            probe.total("xbox.generated", Double(stats.generated_frames))
        case .x360:
            var stats = x360c_stats()
            guard x360c_get_stats(&stats) == 0 else { return }
            probe.value("fps", Double(stats.fps))
            probe.value("x360.cpuCores", Double(stats.cpu_cores))
        case .nx:
#if !NW_NOSWITCH
            var stats = nxc_stats()
            guard nxc_get_stats(&stats) == Int32(NXC_OK) else { return }
            probe.value("fps", stats.fps)
            probe.value("spd", stats.speed * 100)
            probe.value("nx.frameMs", stats.frame_ms)
            probe.value("nx.residentMB", Double(stats.resident_bytes) / 1_048_576)
#else
            return
#endif
#if NW_DOLPHIN
        case .gc, .wii, .wiiNunchuk, .wiiClassic, .wiiRemote:
            let stats = ShellGCHost.stats()
            guard stats.running != 0 else { return }
            probe.value("fps", stats.fps)
            probe.value("vps", stats.vps)
            probe.value("spd", stats.speed)
            var shaders = nwd_shader_stats()
            nwd_get_shader_stats(&shaders)
            probe.total("gc.shaderStalls", Double(shaders.stalls))
            probe.total("gc.shaderStallMs", shaders.stall_ms_total)
            probe.value("gc.shaderStallMaxMs", shaders.stall_ms_max)
#endif
        default:
            probe.value("fps", session.readFPS().fps)
        }
    }
}

struct NWDiagProbe: Sendable {
    let sid: String
    let console: String
    let tick: Int
    var paused = false
    var values: [String: Double] = [:]
    var counters: [String: Double] = [:]

    mutating func value(_ name: String, _ number: Double?) { if let number, number.isFinite { values[name] = number } }
    mutating func total(_ name: String, _ number: Double?) { if let number, number.isFinite { counters[name] = number } }
}

final class NWDiagStore: @unchecked Sendable {
    let queue = DispatchQueue(label: "nw.diagnostics", qos: .utility)
    static let chunkBytes = 1 << 20
    static let totalBytes = 8 << 20
    static let maxAge: TimeInterval = 7 * 86_400
    static let systemReportWait = 20.0

    private var key: NWDiagFormat.Key?
    private var chunk: (url: URL, fd: Int32, header: Data, bytes: Int)?
    private var viewFD: Int32 = -1
    private var viewKey: SymmetricKey?
    private var marker: Data?
    private var previousCounters: [String: Double] = [:]
    private var logMarks: [String: UInt64] = [:]
    private var namesSeen: [String: Int] = [:]
    private var sessionSid: String?
    private var sessionConsole = ""
    private var costMain: UInt64 = 0
    private var costQueue: UInt64 = 0
    private var seals = 0
    private var sealNanos: UInt64 = 0
    private var sealBytes = 0
    private var pendingCrash: [String: Any]?

    var folder: URL {
        FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
            .appendingPathComponent("Diagnostics/Sealed", isDirectory: true)
    }

    init() {
        if let url = Bundle.main.url(forResource: "NWDiagnosticsKey", withExtension: "json") { key = NWDiagFormat.Key(resource: url) }
    }

    private func crumbURL(_ sid: String) -> URL { folder.appendingPathComponent("crumb-\(sid).nwbc") }

    func launched(unclosedSession: String?, stop: [String: Any]?) {
        let stopLine = stop.flatMap { try? ShellJSON.data($0) }
        queue.async { [self] in
            let stop = stopLine.flatMap { try? JSONSerialization.jsonObject(with: $0) }
            prune()
            var crumbs = ((try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil)) ?? [])
                .filter { $0.pathExtension == "nwbc" }
            if let mark = unclosedSession {
                let parts = mark.split(separator: ":")
                let sid = String(parts[0])
                var crash: [String: Any] = ["k": "app", "ev": "crash", "sid": sid, "where": parts.count > 1 ? "background" : "foreground"]
                let url = crumbURL(sid)
                var bytes = [UInt8](repeating: 0, count: Int(NWDiagCrumbBytes))
                if NWDiagReadCrumbFile(url.path, &bytes) != 0 { crash["crumb"] = bytes.map { String(format: "%02x", $0) }.joined() }
                if let stop { crash["stop"] = stop }
                pendingCrash = crash
            } else if let stop {
                pendingCrash = ["k": "app", "ev": "crash", "sid": "-", "where": "launcher", "stop": stop]
            }
            if stop != nil { writePendingCrash(system: nil) }
            if pendingCrash != nil { queue.asyncAfter(deadline: .now() + Self.systemReportWait) { [self] in writePendingCrash(system: nil) } }
            for url in crumbs { try? FileManager.default.removeItem(at: url) }
            crumbs.removeAll()
        }
    }

    func systemCrash(_ fields: [String: Any]) {
        guard let data = try? ShellJSON.data(fields) else { return }
        queue.async { [self] in
            let system = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any] ?? [:]
            if pendingCrash != nil { writePendingCrash(system: system) } else { append(["k": "app", "ev": "crash-report", "system": system]) }
        }
    }

    private func writePendingCrash(system: [String: Any]?) {
        guard var crash = pendingCrash else { return }
        pendingCrash = nil
        crash["system"] = system ?? "none-yet"
        append(crash)
    }

    func beginSession(sid: String, console: String, code: UInt32) {
        queue.async { [self] in
            NWDiagBeginSession()
            var totals = 0.0
            var rows = [NWDiagThreadTime](repeating: NWDiagThreadTime(), count: 1)
            _ = NWDiagReadThreads(&rows, 1, &totals)
            if console == "ps2" { var ps2 = NWDiagPS2Sample(); NWDiagReadPS2(&ps2) }
            previousCounters = [:]
            namesSeen = [:]
            sessionSid = sid
            sessionConsole = console
            costMain = 0
            costQueue = 0
            seals = 0
            sealNanos = 0
            sealBytes = 0
            logMarks = [:]
            for log in Self.engineLogs(console) { logMarks[log.path] = Self.size(log) }
            guard let key else { return }
            if chunk == nil { try? openChunk(key) }
            var pad = [UInt8](repeating: 0, count: Int(NWDiagCrumbBytes))
            NWDiagCrumbBegin(UInt32(sid, radix: 16) ?? 0, code, crumbURL(sid).path, &pad)
            append(["k": "pad", "sid": sid, "pad": pad.map { String(format: "%02x", $0) }.joined()])
            if let header = chunk?.header,
               let text = Self.encode(["k": "app", "ev": "crash-marker", "sid": sid]),
               let record = try? NWDiagFormat.sealRecord(text + Data([0x0a]), key: key, header: header) {
                marker = record
                armCrashTarget()
            }
            NWDiagInstallCrashHandlers()
            NWStopReadImages()
        }
    }

    func reinstallCrashHandlers() { queue.async { NWDiagInstallCrashHandlers(); NWStopReadImages() } }

    private func armCrashTarget() {
        guard let marker, let fd = chunk?.fd, sessionSid != nil else { NWDiagCrashTarget(-1, nil, 0); return }
        marker.withUnsafeBytes { NWDiagCrashTarget(fd, $0.baseAddress, $0.count) }
    }

    func header(sid: String, _ fields: [String: Any]) {
        let info = Bundle.main.infoDictionary ?? [:]
        var line = fields
        line["k"] = "session"
        line["sid"] = sid
        line["app"] = info["CFBundleShortVersionString"] as? String ?? "?"
        line["build"] = info["CFBundleVersion"] as? String ?? "?"
        line["profile"] = NWDiagSanitizer.identifier(info["NWEngineProfile"] as? String) ?? "?"
        line["decryptedOnly"] = (info["NWDecryptedOnly"] as? Bool) == true ? 1 : 0
        line["device"] = NWDiagSanitizer.model(Self.deviceModel()) ?? "?"
        let os = ProcessInfo.processInfo.operatingSystemVersion
        line["os"] = "\(os.majorVersion).\(os.minorVersion).\(os.patchVersion)"
        line["cores"] = ProcessInfo.processInfo.activeProcessorCount
        line["memoryGB"] = (Double(ProcessInfo.processInfo.physicalMemory) / 1_073_741_824).rounded()
        let formatter = ISO8601DateFormatter()
        formatter.formatOptions = [.withFullDate, .withTime, .withColonSeparatorInTime]
        line["hour"] = String(formatter.string(from: Date()).prefix(13)) + "Z"
        guard let data = Self.encode(line) else { return }
        queue.async { [self] in append(data) }
    }

    func event(sid: String, _ fields: [String: Any]) {
        var line = fields
        line["k"] = "e"
        line["sid"] = sid
        guard let data = Self.encode(line) else { return }
        queue.async { [self] in append(data) }
    }

    func addCost(main micros: UInt64) { queue.async { [self] in costMain &+= micros } }

    func sample(_ probe: NWDiagProbe) {
        queue.async { [self] in
            let cost = NWDiagThreadCPUMicros()
            defer { costQueue &+= NWDiagThreadCPUMicros() &- cost }
            var line: [String: Any] = ["k": "s", "sid": probe.sid, "t": probe.tick]
            if probe.paused { line["paused"] = 1 }
            for (name, value) in probe.values { line[name] = Self.round(value) }
            for (name, value) in probe.counters {
                if let previous = previousCounters[name] { line[name] = Self.round(value - previous) }
                previousCounters[name] = value
            }
            var rows = [NWDiagThreadTime](repeating: NWDiagThreadTime(), count: 10)
            var total = 0.0
            let n = Int(NWDiagReadThreads(&rows, 10, &total))
            var threads: [[Any]] = []
            for row in rows.prefix(n) {
                var name = withUnsafeBytes(of: row.name) { String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self) }
                if probe.console == "vita", !Self.hostThreadPrefixes.contains(where: { name.hasPrefix($0) }) { name = "guest" }
                var entry: [Any] = [NWDiagSanitizer.identifier(name.replacingOccurrences(of: " ", with: "_"), maxLength: 31) ?? "other", Self.round(row.cpuMs)]
                if row.performanceMs >= 0 { entry.append(Self.round(row.performanceMs)) }
                threads.append(entry)
            }
            line["cpu"] = Self.round(total)
            let clock = NWDiagPerformanceGHz()
            if clock > 0 { line["ghz"] = (clock * 100).rounded() / 100 }
            line["thr"] = threads
            line["mem"] = Self.round(NWDiagFootprintMB())
            let load = NWLastSystemLoad()
            if load.graphics >= 0 { line["gpu"] = Self.round(load.graphics) }
            if load.temperature >= 0 { line["deg"] = Self.round(load.temperature) }
            if ProcessInfo.processInfo.isLowPowerModeEnabled { line["lpm"] = 1 }
            var p50: Float = 0, p95: Float = 0, longest: Float = 0
            var frames = NWDiagFrameCount()
            if probe.console == "ps2" {
                var ps2 = NWDiagPS2Sample()
                NWDiagReadPS2(&ps2)
                if ps2.valid.boolValue {
                    line["ps2"] = [Self.round(Double(ps2.eeUsage)), Self.round(Double(ps2.gsUsage)), Self.round(Double(ps2.vuUsage)),
                                   Self.round(Double(ps2.iopUsage)), Self.round(Double(ps2.gpuUsage)), Self.round(Double(ps2.eeMs)),
                                   Self.round(Double(ps2.gsMs)), Self.round(Double(ps2.gpuMs)), Self.round(Double(ps2.internalFPS))]
                }
                if ps2.frames > 0 { line["ft"] = [Self.round(Double(ps2.p50)), Self.round(Double(ps2.p95)), Self.round(Double(ps2.maxMs))] }
                if ps2.frameNumber > 0 { frames = ps2.frameNumber; line["frame"] = ps2.frameNumber }
            } else if let total = probe.counters["psp.flips"] ?? probe.counters["vita.frames"] {
                frames = UInt64(max(0, total))
            }
            NWDiagCrumbSetFrames(frames)
            if line["ft"] == nil, NWDiagReadFrameTimes(&p50, &p95, &longest) > 0 {
                line["ft"] = [Self.round(Double(p50)), Self.round(Double(p95)), Self.round(Double(longest))]
            }
            var counters = [Int64](repeating: 0, count: Int(NWDiagCounterCount.rawValue))
            NWDiagReadCounters(&counters, Int32(counters.count))
            for (index, value) in counters.enumerated() where value != 0 {
                let name = "c\(index)"
                let previous = previousCounters[name] ?? 0
                if Double(value) != previous { line[name] = Double(value) - previous }
                previousCounters[name] = Double(value)
            }
            append(line)
            NWDiagCrumbTick(UInt32(max(0, probe.tick)))
            for (kind, name) in tailEngineLogs() + newPushedNames() { noteName(kind, name, sid: probe.sid, t: probe.tick) }
        }
    }

    func endSession(sid: String, console: String, summary: [String: Int]) {
        queue.async { [self] in
            for (kind, name) in tailEngineLogs() + newPushedNames() { noteName(kind, name, sid: sid, t: summary["seconds"] ?? 0) }
            var line: [String: Any] = summary
            line["k"] = "end"
            line["sid"] = sid
            let names = namesSeen.sorted { $0.key < $1.key }.map { key, count -> [Any] in
                let parts = key.split(separator: "\t")
                return [String(parts[0]), String(parts[1]), count]
            }
            if !names.isEmpty { line["names"] = Array(names.prefix(200)) }
            line["costMainUs"] = costMain
            line["costQueueUs"] = costQueue
            line["seals"] = seals
            line["sealUs"] = sealNanos / 1000
            line["sealBytes"] = sealBytes
            NWDiagCrashTarget(-1, nil, 0)
            NWDiagCrumbEnd()
            sessionSid = nil
            marker = nil
            append(line)
        }
    }

    private func noteName(_ kind: String, _ name: String, sid: String, t: Int) {
        guard let kind = NWDiagSanitizer.identifier(kind), let name = NWDiagSanitizer.identifier(name, maxLength: 63) else { return }
        let key = kind + "\t" + name
        namesSeen[key, default: 0] += 1
        guard namesSeen[key] == 1 else { return }
        NWDiagCrumbSetEvent(NWDiagEventCode.engineName)
        append(["k": "e", "sid": sid, "t": t, "ev": "engine", "kind": kind, "name": name])
    }

    private var pushedCounts: [String: Int] = [:]
    private func newPushedNames() -> [(String, String)] {
        var buffer = [CChar](repeating: 0, count: 16 << 10)
        guard NWDiagCopyNames(&buffer, Int32(buffer.count)) > 0 else { return [] }
        var out: [(String, String)] = []
        for row in String(cString: buffer).split(separator: "\n") {
            let parts = row.split(separator: "\t", omittingEmptySubsequences: false)
            guard parts.count == 3, let count = Int(parts[2]) else { continue }
            let key = String(parts[0]) + "\t" + String(parts[1])
            let fresh = count - pushedCounts[key, default: 0]
            pushedCounts[key] = count
            for _ in 0..<min(max(0, fresh), 50) { out.append((String(parts[0]), String(parts[1]))) }
        }
        return out
    }

    static func encode(_ object: [String: Any]) -> Data? {
        try? ShellJSON.data(object, options: [.sortedKeys])
    }

    private func append(_ object: [String: Any]) {
        if let data = Self.encode(object) { append(data) }
    }

    private func append(_ data: Data) {
        guard let key else { return }
        let cost = NWDiagThreadCPUMicros()
        defer { costQueue &+= NWDiagThreadCPUMicros() &- cost }
        if chunk == nil { try? openChunk(key) }
        guard let open = chunk else { return }
        let started = DispatchTime.now().uptimeNanoseconds
        guard let record = try? NWDiagFormat.sealRecord(data + Data([0x0a]), key: key, header: open.header) else { return }
        sealNanos &+= DispatchTime.now().uptimeNanoseconds &- started
        seals += 1
        sealBytes += record.count
        let written = record.withUnsafeBytes { Darwin.write(open.fd, $0.baseAddress, $0.count) }
        guard written == record.count else { closeChunk(); return }
        if viewFD >= 0, let viewKey, let copy = try? NWDiagFormat.viewRecord(data + Data([0x0a]), key: viewKey) {
            _ = copy.withUnsafeBytes { Darwin.write(viewFD, $0.baseAddress, $0.count) }
        }
        chunk?.bytes += record.count
        if (chunk?.bytes ?? 0) >= Self.chunkBytes {
            closeChunk()
            prune()
            try? openChunk(key)
            armCrashTarget()
        }
    }

    func flushSoon() {}

    private func openChunk(_ key: NWDiagFormat.Key) throws {
        var directory = folder
        try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
        var values = URLResourceValues()
        values.isExcludedFromBackup = true
        try? directory.setResourceValues(values)
        let name = String(format: "d-%010d-%04x.%@", Int(Date().timeIntervalSince1970), UInt16.random(in: 0...0xffff), NWDiagFormat.chunkExtension)
        let url = directory.appendingPathComponent(name)
        let header = NWDiagFormat.chunkHeader(key)
        let fd = open(url.path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0o600)
        guard fd >= 0 else { throw CocoaError(.fileWriteUnknown) }
        guard header.withUnsafeBytes({ Darwin.write(fd, $0.baseAddress, $0.count) }) == header.count else {
            close(fd)
            throw CocoaError(.fileWriteUnknown)
        }
        try? FileManager.default.setAttributes([.protectionKey: FileProtectionType.completeUntilFirstUserAuthentication], ofItemAtPath: url.path)
        chunk = (url, fd, header, header.count)
        if viewKey == nil { viewKey = NWDiagViewKey.load(create: true) }
        if viewKey != nil {
            let view = Self.viewURL(url)
            viewFD = Darwin.open(view.path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0o600)
            if viewFD >= 0 {
                try? FileManager.default.setAttributes([.protectionKey: FileProtectionType.completeUntilFirstUserAuthentication], ofItemAtPath: view.path)
            }
        }
    }

    private func closeChunk() {
        NWDiagCrashTarget(-1, nil, 0)
        if let fd = chunk?.fd { close(fd) }
        if viewFD >= 0 { close(viewFD) }
        viewFD = -1
        chunk = nil
    }

    private static func viewURL(_ chunk: URL) -> URL {
        chunk.deletingPathExtension().appendingPathExtension(NWDiagFormat.viewExtension)
    }

    private func removeChunk(_ url: URL) {
        try? FileManager.default.removeItem(at: url)
        try? FileManager.default.removeItem(at: Self.viewURL(url))
    }

    private func chunks() -> [(url: URL, time: TimeInterval, bytes: Int)] {
        let urls = (try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.fileSizeKey])) ?? []
        return urls.compactMap { url -> (URL, TimeInterval, Int)? in
            guard url.pathExtension == NWDiagFormat.chunkExtension else { return nil }
            let parts = url.deletingPathExtension().lastPathComponent.split(separator: "-")
            guard parts.count == 3, let time = TimeInterval(parts[1]) else { return nil }
            return (url, time, (try? url.resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0)
        }.sorted { $0.1 < $1.1 }
    }

    private func prune() {
        var list = chunks().filter { $0.url != chunk?.url }
        let now = Date().timeIntervalSince1970
        for item in list where now - item.time > Self.maxAge { removeChunk(item.url) }
        list.removeAll { now - $0.time > Self.maxAge }
        var total = list.reduce(chunk?.bytes ?? 0) { $0 + $1.bytes }
        for item in list where total > Self.totalBytes {
            removeChunk(item.url)
            total -= item.bytes
        }
    }

    func storedBytes(_ done: @escaping @Sendable (Int) -> Void) {
        queue.async { [self] in
            let bytes = chunks().reduce(0) { total, item in
                total + item.bytes + ((try? Self.viewURL(item.url).resourceValues(forKeys: [.fileSizeKey]).fileSize) ?? 0)
            }
            DispatchQueue.main.async { done(bytes) }
        }
    }

    func readable(_ done: @escaping @Sendable ([String], Int) -> Void) {
        queue.async { [self] in
            let key = viewKey ?? NWDiagViewKey.load(create: false)
            var lines: [String] = []
            var hidden = 0
            for item in chunks() {
                guard let key, let data = try? Data(contentsOf: Self.viewURL(item.url)) else { hidden += 1; continue }
                lines += NWDiagFormat.viewLines(data, key: key)
            }
            DispatchQueue.main.async { done(lines, hidden) }
        }
    }

    func export(_ done: @escaping @Sendable (URL?) -> Void) {
        queue.async { [self] in
            let list = chunks()
            guard !list.isEmpty else { DispatchQueue.main.async { done(nil) }; return }
            let parts = list.compactMap { item in (try? Data(contentsOf: item.url)).map { (name: item.url.lastPathComponent, data: $0) } }
            let folder = FileManager.default.temporaryDirectory.appendingPathComponent("NWDiagnostics", isDirectory: true)
            try? FileManager.default.removeItem(at: folder)
            try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
            let formatter = DateFormatter()
            formatter.locale = Locale(identifier: "en_US_POSIX")
            formatter.dateFormat = "yyyy-MM-dd"
            let url = folder.appendingPathComponent("NW-Emuji-diagnostics-\(formatter.string(from: Date())).\(NWDiagFormat.bundleExtension)")
            let ok = (try? NWDiagFormat.bundle(parts).write(to: url, options: .atomic)) != nil
            DispatchQueue.main.async { done(ok ? url : nil) }
        }
    }

    func deleteAll(_ done: @escaping @Sendable () -> Void) {
        queue.async { [self] in
            closeChunk()
            NWDiagCrumbEnd()
            sessionSid = nil
            marker = nil
            pendingCrash = nil
            try? FileManager.default.removeItem(at: folder)
            NWDiagViewKey.remove()
            viewKey = nil
            try? FileManager.default.removeItem(at: FileManager.default.temporaryDirectory.appendingPathComponent("NWDiagnostics", isDirectory: true))
            DispatchQueue.main.async { done() }
        }
    }

    private static func engineLogs(_ console: String) -> [URL] {
        let engines = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("Engines", isDirectory: true)
        switch console {
        case "ps2": return [engines.appendingPathComponent("PCSX2/logs/emulog.txt")]
        case "vita":
            let folder = engines.appendingPathComponent("Vita/logs", isDirectory: true)
            return ((try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: nil)) ?? []).filter { $0.pathExtension == "log" }
        default: return []
        }
    }

    private static func size(_ url: URL) -> UInt64 {
        ((try? FileManager.default.attributesOfItem(atPath: url.path))?[.size] as? NSNumber)?.uint64Value ?? 0
    }

    private func tailEngineLogs() -> [(String, String)] {
        var out: [(String, String)] = []
        for url in Self.engineLogs(sessionConsole) {
            let size = Self.size(url)
            let from = logMarks[url.path] ?? 0
            guard size > from || size < from else { continue }
            let start = size < from ? 0 : from
            logMarks[url.path] = size
            guard let handle = try? FileHandle(forReadingFrom: url) else { continue }
            defer { try? handle.close() }
            let length = min(size - start, 1 << 20)
            try? handle.seek(toOffset: size - length)
            guard let data = try? handle.read(upToCount: Int(length)) else { continue }
            for line in String(decoding: data, as: UTF8.self).split(separator: "\n") {
                out += NWDiagLogPatterns.match(String(line))
            }
        }
        return out
    }

    private static func round(_ value: Double) -> Double { (value * 10).rounded() / 10 }
    private static let hostThreadPrefixes = ["main", "unnamed", "gcd:", "com.apple.", "AURemoteIO", "SDL", "Metal", "NW", "Vulkan", "SceGxmDisplayQueue"]

    private static func deviceModel() -> String {
        if let simulated = ProcessInfo.processInfo.environment["SIMULATOR_MODEL_IDENTIFIER"] { return simulated }
        var size = 0
        sysctlbyname("hw.machine", nil, &size, nil, 0)
        var bytes = [CChar](repeating: 0, count: max(size, 1))
        sysctlbyname("hw.machine", &bytes, &size, nil, 0)
        return String(cString: bytes)
    }

    func appEvent(_ event: String, _ fields: [String: Any]) {
        var line = fields
        line["k"] = "app"
        line["ev"] = event
        guard let data = Self.encode(line) else { return }
        queue.async { [self] in append(data) }
    }
}

enum NWDiagEventCode {
    static let boot: UInt32 = 1, stateLoaded: UInt32 = 2, stateLoadFailed: UInt32 = 3, frameGen: UInt32 = 4, thermal: UInt32 = 5
    static let engineStop: UInt32 = 6, engineName: UInt32 = 7, stateSaved: UInt32 = 8, stateSaveFailed: UInt32 = 9
    static let noFrameYet: UInt32 = 10, bootFailed: UInt32 = 11, vitaSessionEnd: UInt32 = 12, stateLoading: UInt32 = 13
    static let stateSaving: UInt32 = 14

    static func code(_ event: String, ok: Bool) -> UInt32 {
        switch event {
        case "boot": boot
        case "state-load": ok ? stateLoaded : stateLoadFailed
        case "state-save": ok ? stateSaved : stateSaveFailed
        case "framegen": frameGen
        case "thermal": thermal
        case "engine-stop": engineStop
        case "no-frame-yet": noFrameYet
        case "boot-failed": bootFailed
        case "vita-session-end": vitaSessionEnd
        default: 0
        }
    }
}

fileprivate final class NWDiagMetricKit: NSObject, MXMetricManagerSubscriber, @unchecked Sendable {
    private let store: NWDiagStore

    init(store: NWDiagStore) {
        self.store = store
        super.init()
        MXMetricManager.shared.add(self)
    }

    func stop() { MXMetricManager.shared.remove(self) }

    func didReceive(_ payloads: [MXDiagnosticPayload]) {
        for payload in payloads {
            for crash in payload.crashDiagnostics ?? [] {
                let (frames, images) = Self.frames(crash.callStackTree.jsonRepresentation())
                var fields: [String: Any] = ["frames": frames]
                if !images.isEmpty { fields["images"] = images }
                if let signal = crash.signal { fields["signal"] = signal.intValue }
                if let type = crash.exceptionType { fields["exceptionType"] = type.intValue }
                if let code = crash.exceptionCode { fields["exceptionCode"] = code.intValue }
                if let reason = crash.terminationReason, let kept = Self.reason(reason) { fields["reason"] = kept }
                fields["app"] = NWDiagSanitizer.identifier(crash.applicationVersion) ?? "?"
                store.systemCrash(fields)
            }
            let hangs = payload.hangDiagnostics?.count ?? 0, cpu = payload.cpuExceptionDiagnostics?.count ?? 0
            if hangs + cpu > 0 { store.appEvent("hang", ["hangs": hangs, "cpuExceptions": cpu]) }
        }
    }

    private static func reason(_ text: String) -> String? {
        let words = text.split { !$0.isLetter && !$0.isNumber }.map(String.init).filter { NWDiagSanitizer.identifier($0) != nil }
        return words.isEmpty ? nil : words.prefix(12).joined(separator: " ")
    }

    private static func frames(_ json: Data) -> ([String], [String: String]) {
        guard let tree = try? JSONSerialization.jsonObject(with: json) as? [String: Any],
              let stacks = tree["callStacks"] as? [[String: Any]] else { return ([], [:]) }
        let crashed = stacks.first { ($0["threadAttributed"] as? Bool) == true } ?? stacks.first
        var frame = (crashed?["callStackRootFrames"] as? [[String: Any]])?.first
        var out: [String] = []
        var images: [String: String] = [:]
        while let current = frame, out.count < 12 {
            let image = NWDiagSanitizer.identifier(current["binaryName"] as? String, maxLength: 40) ?? "?"
            let offset = (current["offsetIntoBinaryTextSegment"] as? NSNumber)?.uint64Value ?? 0
            let uuid = current["binaryUUID"] as? String
            if NWDiagSymbols.isOurs(uuid: uuid), let uuid {
                out.append(image + String(format: " +%llx", offset))
                images[image] = uuid.uppercased()
            } else {
                out.append(image)
            }
            frame = (current["subFrames"] as? [[String: Any]])?.first
        }
        return (out, images)
    }
}

enum NWDiagSymbols {
    nonisolated(unsafe) private static let images: [String: (header: UnsafePointer<mach_header>, ours: Bool)] = {
        var out: [String: (UnsafePointer<mach_header>, Bool)] = [:]
        let bundle = Bundle.main.bundlePath
        for index in 0..<_dyld_image_count() {
            guard let header = _dyld_get_image_header(index), let uuid = uuid(of: header) else { continue }
            let path = String(cString: _dyld_get_image_name(index))
            out[uuid] = (header, path.hasPrefix(bundle))
        }
        return out
    }()

    static func isOurs(uuid: String?) -> Bool { uuid.flatMap { images[$0.uppercased()]?.ours } ?? false }

    private static func uuid(of header: UnsafePointer<mach_header>) -> String? {
        var command = UnsafeRawPointer(header).advanced(by: MemoryLayout<mach_header_64>.size)
        for _ in 0..<header.pointee.ncmds {
            let load = command.assumingMemoryBound(to: load_command.self).pointee
            if load.cmd == UInt32(LC_UUID) {
                let bytes = command.assumingMemoryBound(to: uuid_command.self).pointee.uuid
                return UUID(uuid: bytes).uuidString
            }
            command = command.advanced(by: Int(load.cmdsize))
        }
        return nil
    }
}

struct ShellHelpSection: View {
    @State private var tourAsked = false
    @State private var askAttach = false
    @State private var noMail = false
    @State private var pending: URL?

    var body: some View {
        Section {
            Button { NWDiagSupport.openHelp() } label: { Label("Pagina di assistenza", systemImage: "questionmark.circle") }
                .accessibilityIdentifier("nw.settings.help")
            Button { start() } label: { Label("Scrivi al supporto", systemImage: "envelope") }
                .accessibilityIdentifier("nw.settings.write")
            NavigationLink { ShellDiagnosticsView() } label: { Label("Dati diagnostici", systemImage: "waveform.path.ecg") }
                .accessibilityIdentifier("nw.settings.diagnostics")
            Button { ShellTour.replay(); tourAsked = true } label: {
                Label {
                    VStack(alignment: .leading, spacing: 2) {
                        Text("Rivedi il tour")
                        if tourAsked {
                            Text(ShellSessionCenter.shared.current == nil ? "Parte quando avvii un gioco." : "Parte appena torni al gioco.")
                                .font(.footnote).foregroundStyle(.secondary)
                        }
                    }
                } icon: { Image(systemName: "map") }
            }
            .accessibilityIdentifier("nw.settings.tour")
        } header: { Text("Assistenza") } footer: {
            Text("Nella pagina di assistenza trovi le risposte alle domande più frequenti. Nell’email aggiungiamo solo la versione dell’app, il modello del dispositivo e la versione del sistema: niente dati personali, nomi di file o di giochi.")
                .shellFootnote()
        }
        .confirmationDialog("Allegare i dati diagnostici?", isPresented: $askAttach, titleVisibility: .visible) {
            Button("Allega i dati diagnostici") { attachAndWrite() }
            Button("Scrivi senza allegati") { write(nil) }
            Button("Annulla", role: .cancel) {}
        } message: { Text("Ci aiutano a capire il problema. Puoi vederne il contenuto in Dati diagnostici › Mostra il contenuto.") }
        .alert("Mail non è configurata", isPresented: $noMail) {
            Button("Copia l’indirizzo") {
                UIPasteboard.general.string = NWDiagSupport.address
                if let pending { NWDiagSupport.share(pending) }
                pending = nil
            }
            Button("Annulla", role: .cancel) { pending = nil }
        } message: { Text("Scrivici all’indirizzo \(NWDiagSupport.address).") }
    }

    private func start() {
        ShellDiagnostics.shared.store.storedBytes { bytes in
            MainActor.assumeIsolated {
                if bytes > 0 { askAttach = true } else { write(nil) }
            }
        }
    }

    private func attachAndWrite() {
        ShellDiagnostics.shared.store.export { url in
            MainActor.assumeIsolated { write(url) }
        }
    }

    private func write(_ attachment: URL?) {
        NWDiagSupport.writeToSupport(attachment: attachment) {
            pending = attachment
            noMail = true
        }
    }
}

struct ShellDiagnosticsContentView: View {
    @State private var lines: [String]?
    @State private var hidden = 0

    var body: some View {
        ShellForm {
            if let lines {
                Section {
                    if lines.isEmpty {
                        Text("Per ora non ci sono dati da mostrare.")
                    } else {
                        ForEach(lines.indices, id: \.self) { index in
                            Text(verbatim: lines[index])
                                .font(.system(.caption, design: .monospaced))
                                .textSelection(.enabled)
                        }
                    }
                } header: {
                    Text("Questo è esattamente ciò che contiene il file da inviare, riga per riga.")
                        .textCase(nil)
                } footer: {
                    if hidden > 0 {
                        Text("Una parte dei dati è stata registrata prima di questo aggiornamento: è cifrata solo per noi e qui non si può mostrare. Si cancella da sola entro 7 giorni.")
                            .shellFootnote()
                    }
                }
            } else {
                Section { ProgressView().frame(maxWidth: .infinity) }
            }
        }
        .navigationTitle("Contenuto")
        .onAppear {
            ShellDiagnostics.shared.store.readable { found, missing in
                MainActor.assumeIsolated { lines = found; hidden = missing }
            }
        }
    }
}

struct ShellDiagnosticsView: View {
    @State private var enabled = ShellDiagnostics.enabled
    @State private var asks = ShellStopReport.asks
    @State private var bytes = 0
    @State private var working = false
    @State private var confirmDelete = false
    @State private var note: LocalizedStringKey?
    @State private var noMail = false
    @State private var pending: URL?

    var body: some View {
        ShellForm {
            Section {
                Toggle(isOn: Binding(get: { enabled }, set: { enabled = $0; ShellDiagnostics.shared.setEnabled($0); refresh() })) {
                    ShellSwitchLabel("Registra i dati diagnostici", symbol: "waveform.path.ecg")
                }
                .accessibilityIdentifier("nw.diagnostics.toggle")
                Toggle(isOn: Binding(get: { asks }, set: { asks = $0; ShellStopReport.asks = $0 })) {
                    ShellSwitchLabel("Chiedi dopo un arresto imprevisto", symbol: "exclamationmark.bubble")
                }
                .disabled(!enabled)
                .accessibilityIdentifier("nw.diagnostics.ask")
            } footer: {
                Text("Mentre giochi, l’app annota solo dati tecnici: fluidità, velocità, temperatura, memoria ed eventuali errori. Il gioco non viene mai indicato: né il nome del file né il codice del disco o della cartuccia. Nessun dato personale: tutto resta cifrato su questo dispositivo e ci arriva solo se lo invii tu.")
                    .shellFootnote()
            }
            Section {
                NavigationLink { ShellDiagnosticsContentView() } label: { Label("Mostra il contenuto", systemImage: "doc.text.magnifyingglass") }
                    .disabled(working || bytes == 0)
                    .accessibilityIdentifier("nw.diagnostics.show")
                Button { send() } label: { Label("Invia dati diagnostici", systemImage: "envelope") }
                    .disabled(working || bytes == 0)
                    .accessibilityIdentifier("nw.diagnostics.send")
                Button(role: .destructive) { confirmDelete = true } label: { Label { Text("Elimina dati diagnostici") } icon: { Image(systemName: "trash").foregroundStyle(.red) } }
                    .disabled(working || bytes == 0)
                    .accessibilityIdentifier("nw.diagnostics.delete")
            } footer: {
                VStack(alignment: .leading, spacing: 6) {
                    if bytes == 0 {
                        Text("Per ora non ci sono dati da inviare.")
                    } else {
                        Text("Dati conservati: \(ByteCountFormatter.string(fromByteCount: Int64(bytes), countStyle: .file)). Si cancellano da soli dopo 7 giorni.")
                    }
                    Text("Si apre Mail con il file già allegato: decidi tu se inviarlo. Se spegni la registrazione, i dati conservati vengono eliminati.")
                    if let note { Text(note) }
                }
                .shellFootnote()
            }
            ShellBackendReport()
            Section {
                Button { NWDiagSupport.openPrivacy() } label: { Label("Informativa sulla privacy", systemImage: "hand.raised") }
                    .accessibilityIdentifier("nw.diagnostics.privacy")
            }
        }
        .navigationTitle("Dati diagnostici")
        .confirmationDialog("Eliminare i dati diagnostici?", isPresented: $confirmDelete, titleVisibility: .visible) {
            Button("Elimina dati diagnostici", role: .destructive) {
                working = true
                ShellDiagnostics.shared.store.deleteAll { MainActor.assumeIsolated { working = false; note = "Dati diagnostici eliminati."; refresh() } }
            }
        }
        .alert("Mail non è configurata", isPresented: $noMail) {
            Button("Copia l’indirizzo e continua") {
                UIPasteboard.general.string = NWDiagSupport.address
                if let pending { NWDiagSupport.share(pending) }
            }
            Button("Annulla", role: .cancel) {}
        } message: { Text("Scegli tu come inviare il file, all’indirizzo \(NWDiagSupport.address).") }
        .onAppear { refresh() }
#if NW_TOOLS_DEV_IMPORT
        .task {
            guard ProcessInfo.processInfo.arguments.contains("--nw-diag-send") else { return }
            try? await Task.sleep(for: .seconds(3))
            send()
        }
#endif
    }

    private func refresh() {
        ShellDiagnostics.shared.store.storedBytes { value in MainActor.assumeIsolated { bytes = value } }
    }

    private func send() {
        working = true
        note = nil
        ShellDiagnostics.shared.store.export { url in
            MainActor.assumeIsolated {
                working = false
                guard let url else { note = "Per ora non ci sono dati da inviare."; return }
                if !NWDiagSupport.mail(url) { pending = url; noMail = true }
                refresh()
            }
        }
    }
}

@MainActor
enum NWDiagSupport {
    static let address = "support@nihongowayfinder.com"
    private static let delegate = MailDelegate()

    private final class MailDelegate: NSObject, MFMailComposeViewControllerDelegate {
        func mailComposeController(_ controller: MFMailComposeViewController, didFinishWith result: MFMailComposeResult, error: Error?) {
            MainActor.assumeIsolated { controller.dismiss(animated: true) }
        }
    }

    static func mail(_ url: URL, body: String? = nil) -> Bool {
        guard MFMailComposeViewController.canSendMail(), let data = try? Data(contentsOf: url),
              let top = UIApplication.shared.shellTopController else { return false }
        let info = Bundle.main.infoDictionary ?? [:]
        let version = info["CFBundleShortVersionString"] as? String ?? "?"
        let build = info["CFBundleVersion"] as? String ?? "?"
        let mail = MFMailComposeViewController()
        mail.mailComposeDelegate = delegate
        mail.setToRecipients([address])
        mail.setSubject(L("NW-Emuji – dati diagnostici %@ (%@)", version, build))
        if let body { mail.setMessageBody(body, isHTML: false) }
        mail.addAttachmentData(data, mimeType: "application/octet-stream", fileName: url.lastPathComponent)
        top.present(mail, animated: true)
        return true
    }

    static func share(_ url: URL) {
        let sheet = UIActivityViewController(activityItems: [url], applicationActivities: nil)
        guard let top = UIApplication.shared.shellTopController else { return }
        sheet.popoverPresentationController?.sourceView = top.view
        sheet.popoverPresentationController?.sourceRect = CGRect(x: top.view.bounds.midX, y: top.view.bounds.midY, width: 1, height: 1)
        top.present(sheet, animated: true)
    }

    static var privacyURL: URL {
        let language = Bundle.main.preferredLocalizations.first ?? "en"
        let page: String = switch String(language.prefix(2)) {
        case "it", "de", "fr", "es", "ja", "ko": String(language.prefix(2))
        case "pt": "pt-BR"
        case "zh": "zh-Hans"
        default: "en"
        }
        return URL(string: "https://www.nihongowayfinder.com/emuji/privacy#" + page)!
    }

    static let helpURL = URL(string: "https://www.nihongowayfinder.com/emuji/support")!

    static func openHelp() {
        guard let top = UIApplication.shared.shellTopController else { return }
        top.present(SFSafariViewController(url: helpURL), animated: true)
    }

    static var helpSubject: String {
        let info = Bundle.main.infoDictionary ?? [:]
        return L("%@ – assistenza %@ (%@)", ShellAppName.value, info["CFBundleShortVersionString"] as? String ?? "?", info["CFBundleVersion"] as? String ?? "?")
    }

    static var helpBody: String {
        let info = Bundle.main.infoDictionary ?? [:]
        var system = utsname()
        uname(&system)
        let model = withUnsafeBytes(of: &system.machine) { String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self) }
        let device = UIDevice.current
        let lines = [
            "\(ShellAppName.value) \(info["CFBundleShortVersionString"] as? String ?? "?") (\(info["CFBundleVersion"] as? String ?? "?"))",
            "\(model) · \(device.systemName) \(device.systemVersion)",
        ]
        return L("Scrivi qui la tua domanda o il problema.") + "\n\n\n— \n" + lines.joined(separator: "\n")
    }

    static func writeToSupport(attachment: URL?, failed: @escaping @MainActor () -> Void) {
        if MFMailComposeViewController.canSendMail(), let top = UIApplication.shared.shellTopController {
            let mail = MFMailComposeViewController()
            mail.mailComposeDelegate = delegate
            mail.setToRecipients([address])
            mail.setSubject(helpSubject)
            mail.setMessageBody(helpBody, isHTML: false)
            if let attachment, let data = try? Data(contentsOf: attachment) {
                mail.addAttachmentData(data, mimeType: "application/octet-stream", fileName: attachment.lastPathComponent)
            }
            top.present(mail, animated: true)
            return
        }
        guard attachment == nil else { failed(); return }
        var parts = URLComponents()
        parts.scheme = "mailto"
        parts.path = address
        parts.queryItems = [URLQueryItem(name: "subject", value: helpSubject), URLQueryItem(name: "body", value: helpBody)]
        guard let url = parts.url else { failed(); return }
        UIApplication.shared.open(url) { opened in
            if !opened { MainActor.assumeIsolated { failed() } }
        }
    }

    static func openPrivacy() {
        guard let top = UIApplication.shared.shellTopController else { return }
        top.present(SFSafariViewController(url: privacyURL), animated: true)
    }
}

#if NW_TOOLS_DEV_IMPORT
@MainActor
enum ShellDiagnosticsDev {
    private static var timer: Timer?
    static func start() {
        guard timer == nil else { return }
        timer = Timer.scheduledTimer(withTimeInterval: 1, repeats: true) { _ in MainActor.assumeIsolated { poll() } }
    }
    private static func poll() {
        let documents = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
        let request = documents.appendingPathComponent("nw-diag.request")
        guard let command = try? String(contentsOf: request, encoding: .utf8) else { return }
        try? FileManager.default.removeItem(at: request)
        let store = ShellDiagnostics.shared.store
        switch command.trimmingCharacters(in: .whitespacesAndNewlines) {
        case "export":
            store.export { url in
                let target = documents.appendingPathComponent("diagnostics.nwdiag")
                try? FileManager.default.removeItem(at: target)
                if let url { try? FileManager.default.copyItem(at: url, to: target) }
                let exported = url != nil ? 1 : 0
                DispatchQueue.main.async { MainActor.assumeIsolated { report(["export": exported]) } }
            }
        case "flush": store.flushSoon(); store.storedBytes { bytes in MainActor.assumeIsolated { report(["bytes": bytes]) } }
        case "delete": store.deleteAll { MainActor.assumeIsolated { report(["deleted": 1]) } }
        case "send":
            store.export { url in
                MainActor.assumeIsolated {
                    guard let url else { report(["send": 0]); return }
                    if NWDiagSupport.mail(url) { report(["send": 1, "mail": 1]) } else { NWDiagSupport.share(url); report(["send": 1, "mail": 0]) }
                }
            }
        case "privacy": NWDiagSupport.openPrivacy(); report(["privacy": 1])
        case "crash": NWDiagDevCrash(1)
        case "abort": NWDiagDevCrash(2)
        case "exception": NSException(name: .rangeException, reason: "test", userInfo: nil).raise()
        case "exit": exit(1)
        case "on": ShellDiagnostics.shared.setEnabled(true); report(["enabled": 1])
        case "off": ShellDiagnostics.shared.setEnabled(false); report(["enabled": 0])
        default: break
        }
    }
    private static func report(_ fields: [String: Int]) {
        let documents = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
        if let data = try? ShellJSON.data(fields, options: [.sortedKeys]) {
            try? data.write(to: documents.appendingPathComponent("nw-diag.json"), options: .atomic)
        }
    }
}
#endif
