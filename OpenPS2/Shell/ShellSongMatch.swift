// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import AVFoundation
import ShazamKit
import StoreKit
import SwiftUI
import UIKit

struct ShellSong: Sendable, Identifiable {
    let id: String
    let title: String
    let artist: String?
    let subtitle: String?
    let artwork: URL?
    let storeID: String?
    let web: URL?
}

enum ShellSongOutcome: Sendable {
    case found(ShellSong)
    case failed(detail: String, network: Bool)
}

enum ShellSongMatchOptions {
    static let key = "nw.songMatch"
    static var enabled: Bool { UserDefaults.standard.object(forKey: key) as? Bool ?? true }
}

@MainActor
final class ShellSongMatch {
    static let shared = ShellSongMatch()
    private static let listenSeconds = 15.0
    private static let silenceSeconds = 4.0
    private let worker = ShellSongWorker()
    private var timer: Timer?
    private var started = 0.0
    private weak var game: (any ShellEmulatorSession)?
    private(set) var listening = false

    static func prepare() {
        if ShellSongMatchOptions.enabled { NWListenAudioInstallHooks() }
    }

    func start(_ session: any ShellEmulatorSession) {
        guard ShellSongMatchOptions.enabled, !listening else { return }
        NWListenAudioInstallHooks()
        listening = true
        game = session
        started = CACurrentMediaTime()
        NWListenAudioSetActive(true)
        NWAirPlayCapture.refreshEngineTaps()
        worker.begin { [weak self] outcome in
            DispatchQueue.main.async { MainActor.assumeIsolated { self?.finish(outcome) } }
        }
        session.pauseMenuVisible = false
        ShellState.shared.notify("In ascolto del brano…")
        timer = Timer.scheduledTimer(withTimeInterval: 0.25, repeats: true) { [weak self] _ in
            MainActor.assumeIsolated { self?.tick() }
        }
    }

    private func tick() {
        guard listening else { return }
        guard let game, ShellSessionCenter.shared.current === game, !game.pauseMenuVisible else { stop(); return }
        worker.feed()
        let elapsed = CACurrentMediaTime() - started
        if elapsed > Self.silenceSeconds, NWListenAudioPushedFrames() == 0 {
            record("silent", detail: nil)
            stop()
            ShellState.shared.notify("Nessun suono dal gioco da riconoscere.")
        } else if elapsed > Self.listenSeconds {
            record("none", detail: worker.lastError)
            stop()
            ShellState.shared.notify("Nessun brano riconosciuto. Riprova quando la musica si sente bene, senza dialoghi sopra.")
        }
    }

    private func stop() {
        timer?.invalidate()
        timer = nil
        listening = false
        NWListenAudioSetActive(false)
        NWAirPlayCapture.refreshEngineTaps()
        worker.end()
    }

    private func record(_ result: String, detail: String?) {
        guard ShellDiagnostics.enabled else { return }
        var fields: [String: Any] = ["result": result, "frames": Int(NWListenAudioPushedFrames()),
                                     "sources": Int(NWListenAudioSources()), "seconds": Int(CACurrentMediaTime() - started)]
        if let console = game?.console { fields["console"] = ShellDiagnostics.consoleCode(console) }
        if let detail { fields["detail"] = detail }
        ShellDiagnostics.shared.store.appEvent("song-match", fields)
    }

    private func finish(_ outcome: ShellSongOutcome) {
        guard listening else { return }
        let session = game
        stop()
        switch outcome {
        case .found(let song):
            record("found", detail: nil)
            session?.pauseMenuVisible = true
            present(song)
        case .failed(let detail, let network):
            record("failed", detail: detail)
            ShellState.shared.notify(network ? "Riconoscimento non disponibile. Controlla la connessione e riprova."
                                             : "Riconoscimento non disponibile in questo momento. Riprova più tardi.")
        }
    }

    private func present(_ song: ShellSong) {
        guard let host = UIApplication.shared.shellTopController else { return }
        let card = UIHostingController(rootView: ShellSongCard(song: song))
        card.modalPresentationStyle = .pageSheet
        if let sheet = card.sheetPresentationController {
            sheet.detents = [.medium(), .large()]
            sheet.prefersGrabberVisible = true
        }
        host.present(card, animated: true)
    }
}

fileprivate final class ShellSongWorker: NSObject, SHSessionDelegate, @unchecked Sendable {
    private let queue = DispatchQueue(label: "nw.song.match", qos: .userInitiated)
    private let format = AVAudioFormat(standardFormatWithSampleRate: 48000, channels: 1)
    private var session: SHSession?
    private var report: (@Sendable (ShellSongOutcome) -> Void)?
    private var scratch = [Float](repeating: 0, count: 48000)
    private var failures = 0
    private let errorLock = NSLock()
    private var lastErrorText: String?
    var lastError: String? { errorLock.withLock { lastErrorText } }

    func begin(_ report: @escaping @Sendable (ShellSongOutcome) -> Void) {
        queue.async {
            self.report = report
            self.failures = 0
            self.errorLock.withLock { self.lastErrorText = nil }
            let session = SHSession()
            session.delegate = self
            self.session = session
        }
    }

    func feed() {
        queue.async {
            guard let session = self.session, let format = self.format else { return }
            let frames = self.scratch.withUnsafeMutableBufferPointer { NWListenAudioRead($0.baseAddress!, UInt32($0.count)) }
            guard frames > 0, let buffer = AVAudioPCMBuffer(pcmFormat: format, frameCapacity: frames),
                  let channel = buffer.floatChannelData?[0] else { return }
            buffer.frameLength = frames
            self.scratch.withUnsafeBufferPointer { channel.update(from: $0.baseAddress!, count: Int(frames)) }
            session.matchStreamingBuffer(buffer, at: nil)
        }
    }

    func end() {
        queue.async {
            self.session?.delegate = nil
            self.session = nil
            self.report = nil
        }
    }

    func session(_ session: SHSession, didFind match: SHMatch) {
        guard let item = match.mediaItems.first else { return }
        let song = ShellSong(id: item.shazamID ?? item.isrc ?? UUID().uuidString, title: item.title ?? "", artist: item.artist,
                             subtitle: item.subtitle, artwork: item.artworkURL, storeID: item.appleMusicID, web: item.webURL)
        queue.async { self.deliver(.found(song)) }
    }

    func session(_ session: SHSession, didNotFindMatchFor signature: SHSignature, error: Error?) {
        guard let error else { return }
        let (detail, network) = Self.describe(error)
        errorLock.withLock { lastErrorText = detail }
        guard let shazam = error as? SHError, [.matchAttemptFailed, .internalError].contains(shazam.code) else { return }
        queue.async {
            self.failures += 1
            if self.failures >= 2 { self.deliver(.failed(detail: detail, network: network)) }
        }
    }

    private static func describe(_ error: Error) -> (String, Bool) {
        let top = error as NSError
        var text = "\(top.domain):\(top.code)"
        var network = top.domain == NSURLErrorDomain
        var next = top.userInfo[NSUnderlyingErrorKey] as? NSError
        var depth = 0
        while let inner = next, depth < 3 {
            text += " < \(inner.domain):\(inner.code)"
            if inner.domain == NSURLErrorDomain { network = true }
            next = inner.userInfo[NSUnderlyingErrorKey] as? NSError
            depth += 1
        }
        return (text, network)
    }

    private func deliver(_ outcome: ShellSongOutcome) {
        let report = self.report
        self.report = nil
        report?(outcome)
    }
}

@MainActor
fileprivate final class ShellSongStore: NSObject, SKStoreProductViewControllerDelegate {
    static let shared = ShellSongStore()

    func open(_ song: ShellSong) {
        guard let host = UIApplication.shared.shellTopController else { return }
        guard let id = song.storeID, let number = Int(id) else {
            if let web = song.web { UIApplication.shared.open(web) }
            return
        }
        let store = SKStoreProductViewController()
        store.delegate = self
        host.present(store, animated: true)
        Task { @MainActor in
            do {
                try await store.loadProduct(withParameters: [SKStoreProductParameterITunesItemIdentifier: NSNumber(value: number)])
            } catch {
                store.dismiss(animated: true)
                if let url = URL(string: "https://music.apple.com/song/\(id)?app=itunes") { _ = await UIApplication.shared.open(url) }
            }
        }
    }

    nonisolated func productViewControllerDidFinish(_ viewController: SKStoreProductViewController) {
        DispatchQueue.main.async { MainActor.assumeIsolated { viewController.dismiss(animated: true) } }
    }
}

struct ShellSongCard: View {
    let song: ShellSong
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        ScrollView {
            VStack(spacing: 16) {
                AsyncImage(url: song.artwork) { image in
                    image.resizable().scaledToFill()
                } placeholder: {
                    ShellPage.raised.overlay(Image(systemName: "music.note").font(.largeTitle).foregroundStyle(ShellPage.secondary))
                }
                .frame(width: 180, height: 180)
                .clipShape(RoundedRectangle(cornerRadius: 14, style: .continuous))
                .accessibilityHidden(true)
                VStack(spacing: 4) {
                    Text(verbatim: song.title).font(.title3.weight(.semibold)).foregroundStyle(ShellPage.text)
                    if let artist = song.artist { Text(verbatim: artist).font(.body).foregroundStyle(ShellPage.secondary) }
                    if let subtitle = song.subtitle, subtitle != song.artist {
                        Text(verbatim: subtitle).font(.subheadline).foregroundStyle(ShellPage.secondary)
                    }
                }
                .multilineTextAlignment(.center)
                VStack(spacing: 10) {
                    if song.storeID != nil {
                        ShellGoldButton(title: "Acquista su iTunes Store", symbol: "bag") { ShellSongStore.shared.open(song) }
                    } else if song.web != nil {
                        ShellOutlineButton(title: "Apri su Shazam", symbol: "shazam.logo") { ShellSongStore.shared.open(song) }
                    }
                    ShellOutlineButton(title: "Chiudi", symbol: "xmark") { dismiss() }
                }
                .frame(maxWidth: 360)
                Label("Riconosciuto con Shazam", systemImage: "shazam.logo.fill")
                    .font(.caption).foregroundStyle(ShellPage.secondary)
            }
            .padding(24)
            .frame(maxWidth: .infinity)
        }
        .background(ShellPage.background.ignoresSafeArea())
        .accessibilityElement(children: .contain)
    }
}
