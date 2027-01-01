// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit

@MainActor
@Observable
final class ShellStopReport {
    static let shared = ShellStopReport()
    static let askKey = "nw.diagnostics.ask-after-stop"
    static var asks: Bool {
        get { UserDefaults.standard.object(forKey: askKey) as? Bool ?? true }
        set { UserDefaults.standard.set(newValue, forKey: askKey) }
    }

    private(set) var waiting = false
    @ObservationIgnored private var observers: [NSObjectProtocol] = []

    func start(recording: Bool) -> [String: Any]? {
        var record = NWStopRecord()
        let known = NWStopReadPrevious(&record)
        guard recording else { NWStopClose(); return nil }
        follow()
        guard known, let kind = ShellStopFacts.Kind(rawValue: record.kind), let state = ShellStopFacts.State(rawValue: record.state) else { return nil }
        let build = UInt32(Bundle.main.object(forInfoDictionaryKey: "CFBundleVersion") as? String ?? "") ?? 0
#if NW_TOOLS_DEV_IMPORT
        let asksWithoutSignal = ProcessInfo.processInfo.arguments.contains("--nw-stop-question")
#else
        let asksWithoutSignal = true
#endif
        let verdict = ShellStopVerdict.of(ShellStopFacts(kind: kind, state: state, build: record.build, boot: record.bootSeconds),
                                          build: build, boot: NWStopBootSeconds(), asksWithoutSignal: asksWithoutSignal)
        waiting = verdict.ask && Self.asks
        return verdict.report ? Self.fields(&record, kind) : nil
    }

    func answered() { waiting = false }

    private func follow() {
        guard observers.isEmpty else { return }
        let center = NotificationCenter.default
        for (name, state) in [(UIApplication.didBecomeActiveNotification, NWStopStateActive), (UIApplication.willResignActiveNotification, NWStopStateAway),
                              (UIApplication.didEnterBackgroundNotification, NWStopStateAway), (UIApplication.willTerminateNotification, NWStopStateClosed)] {
            observers.append(center.addObserver(forName: name, object: nil, queue: nil) { _ in NWStopSetState(state) })
        }
        if UIApplication.shared.applicationState == .active { NWStopSetState(NWStopStateActive) }
    }

    private static func fields(_ record: inout NWStopRecord, _ kind: ShellStopFacts.Kind) -> [String: Any] {
        struct Image { let base, end: UInt64; let uuid, name: String }
        let imageCount = min(Int(record.imageCount), Int(NWStopImages)), frameCount = min(Int(record.frameCount), Int(NWStopFrames))
        let images = withUnsafeBytes(of: &record.images) { bytes in
            bytes.bindMemory(to: NWStopImage.self).prefix(imageCount).map { image in
                var name = image.name
                let text = withUnsafeBytes(of: &name) { String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self) }
                return Image(base: image.base, end: image.end, uuid: UUID(uuid: image.uuid).uuidString, name: NWDiagSanitizer.identifier(text, maxLength: 40) ?? "?")
            }
        }
        let addresses = withUnsafeBytes(of: &record.frames) { Array($0.bindMemory(to: UInt64.self).prefix(frameCount)) }
        var used: [String: String] = [:]
        let frames = addresses.map { address -> String in
            guard let image = images.first(where: { $0.base <= address && address < $0.end }) else { return "?" }
            used[image.name] = image.uuid
            return image.name + String(format: " +%llx", address - image.base)
        }
        var out: [String: Any] = ["kind": ["none", "signal", "exception", "exit"][Int(kind.rawValue)], "state": Int(record.state), "build": Int(record.build),
                                  "main": Int(record.mainThread), "frames": frames]
        if record.stopSeconds > record.startSeconds { out["seconds"] = Int(clamping: record.stopSeconds - record.startSeconds) }
        if !used.isEmpty { out["images"] = used }
        if kind == .signal { out["signal"] = Int(record.signal) }
        if kind == .exception {
            let name = withUnsafeBytes(of: &record.exception) { String(decoding: $0.prefix { $0 != 0 }, as: UTF8.self) }
            out["exception"] = NWDiagSanitizer.identifier(name, maxLength: 48) ?? "?"
        }
        return out
    }
}

struct ShellStopQuestion: ViewModifier {
    @State private var report = ShellStopReport.shared
    @State private var state = ShellState.shared
    @State private var asking = false
    @State private var noMail = false
    @State private var file: URL?

    private var free: Bool { state.screen != .playing && state.message == nil && ShellSessionCenter.shared.hosted == nil }

    func body(content: Content) -> some View {
        content
            .task(id: report.waiting) {
                guard report.waiting else { return }
                repeat { try? await Task.sleep(for: .seconds(1.5)) } while !Task.isCancelled && report.waiting && !(free && UIApplication.shared.shellTopController?.presentingViewController == nil)
                guard !Task.isCancelled, report.waiting else { return }
                report.answered()
#if NW_TOOLS_DEV_IMPORT
                if ProcessInfo.processInfo.arguments.contains("--nw-stop-send") { send(); return }
#endif
                asking = true
            }
            .alert("Arresto imprevisto", isPresented: $asking) {
                Button("Invia dati diagnostici") { send() }
                Button("Non ora", role: .cancel) {}
                Button("Non chiedere più") { ShellStopReport.asks = false }
            } message: {
                Text("Si è verificato un errore che ha causato l’arresto dell’app. Vuoi inviarci i dati diagnostici? Contengono solo dati tecnici: nessun dato personale e nessun nome di gioco.")
            }
            .alert("Mail non è configurata", isPresented: $noMail) {
                Button("Copia l’indirizzo e continua") {
                    UIPasteboard.general.string = NWDiagSupport.address
                    if let file { NWDiagSupport.share(file) }
                }
                Button("Annulla", role: .cancel) {}
            } message: { Text("Scegli tu come inviare il file, all’indirizzo \(NWDiagSupport.address).") }
    }

    private func send() {
        ShellDiagnostics.shared.store.export { url in
            MainActor.assumeIsolated {
                guard let url else { state.message = "Per ora non ci sono dati da inviare."; return }
                Task {
                    try? await Task.sleep(for: .seconds(0.6))
                    if !NWDiagSupport.mail(url, body: L("Che cosa stavi facendo quando l’app si è arrestata?") + "\n\n") { file = url; noMail = true }
                }
            }
        }
    }
}
