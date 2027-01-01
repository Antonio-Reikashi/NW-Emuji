// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

@preconcurrency import Translation
import CoreVideo
import SwiftUI
import UIKit
import Vision

enum ShellLiveTextPlacement: String, CaseIterable { case band, picture }
enum ShellLiveTextSize: String, CaseIterable { case small, medium, large }
enum ShellLiveTextOriginal: String, CaseIterable { case hidden, plain, furigana }
enum ShellLiveTextShow: String, CaseIterable { case translation, reading }
enum ShellLiveTextScreen: String, CaseIterable { case automatic, upper, lower }

struct ShellLiveTextSubtitle: Equatable {
    var id = UUID()
    var source: String
    var translation: String?
    var speaker: String?
    var speakerTranslation: String?
    var ruby: [ShellLiveRuby.Token]
    var rect: CGRect
    var faded = false
}

@MainActor
@Observable
final class ShellLiveText {
    static let shared = ShellLiveText()
    static let layoutChanged = Notification.Name("NWLiveTextLayoutChanged")

    private static let placementKey = "nw.livetext.placement", sizeKey = "nw.livetext.size"
    private static let originalKey = "nw.livetext.original", showKey = "nw.livetext.show", targetKey = "nw.livetext.target"
    private static let screenKey = "nw.livetext.3ds.screen"

    var placement = ShellLiveTextPlacement(rawValue: UserDefaults.standard.string(forKey: placementKey) ?? "") ?? .band {
        didSet { UserDefaults.standard.set(placement.rawValue, forKey: Self.placementKey); updateReservation() }
    }
    var size = ShellLiveTextSize(rawValue: UserDefaults.standard.string(forKey: sizeKey) ?? "") ?? .medium {
        didSet { UserDefaults.standard.set(size.rawValue, forKey: Self.sizeKey); rubyWraps = false; updateReservation() }
    }
    var original = ShellLiveTextOriginal(rawValue: UserDefaults.standard.string(forKey: originalKey) ?? "") ?? .hidden {
        didSet { UserDefaults.standard.set(original.rawValue, forKey: Self.originalKey); rubyWraps = false; updateReservation(); refreshRuby() }
    }
    var show = ShellLiveTextShow(rawValue: UserDefaults.standard.string(forKey: showKey) ?? "") ?? .translation {
        didSet {
            UserDefaults.standard.set(show.rawValue, forKey: Self.showKey)
            guard oldValue != show else { return }
            rubyWraps = false
            updateReservation()
            refreshRuby()
            if show == .reading {
                revision += 1
                translating = false
            } else {
                restartTranslator()
                translateShown()
            }
        }
    }
    private var wantsRuby: Bool { show == .reading || original == .furigana }
    var targetCode = UserDefaults.standard.string(forKey: targetKey).flatMap { ShellLiveTextSheet.languages.contains($0) ? $0 : nil } ?? "" {
        didSet { UserDefaults.standard.set(targetCode, forKey: Self.targetKey); restartTranslator() }
    }
    var screen = ShellLiveTextScreen(rawValue: UserDefaults.standard.string(forKey: screenKey) ?? "") ?? .automatic {
        didSet {
            UserDefaults.standard.set(screen.rawValue, forKey: Self.screenKey)
            guard oldValue != screen else { return }
            readsLowerScreen = screen == .lower
            guard mode == .translate, let session = ShellSessionCenter.shared.current else { return }
            start(.translate, session)
            updateSource(session)
        }
    }
    var providerIdentifier = UserDefaults.standard.string(forKey: ShellTranslationProviders.choiceKey) ?? ShellTranslationProviders.systemIdentifier {
        didSet { UserDefaults.standard.set(providerIdentifier, forKey: ShellTranslationProviders.choiceKey); restartTranslator() }
    }

    private(set) var subtitle: ShellLiveTextSubtitle?
    private(set) var running = false
    private(set) var translating = false
    private(set) var smallText = false
    private(set) var rubyWraps = false
    private(set) var readArea = CGRect(x: 0, y: 0, width: 1, height: 1)
    private(set) var layoutRevision = 0
    let translator = ShellLiveTranslator()

    nonisolated(unsafe) private static var reserved: (portrait: CGFloat, landscape: CGFloat) = (0, 0)
    nonisolated(unsafe) private static var reservedOneRow: CGFloat = 0

    nonisolated static func reserve(landscape: Bool, oneRow: Bool = false) -> CGFloat {
        landscape ? reserved.landscape : oneRow ? reservedOneRow : reserved.portrait
    }

    nonisolated(unsafe) static var guardAllowed = true

    static func supports(_ console: ShellConsole) -> Bool { true }

    private static func gameKey(_ console: ShellConsole, _ title: String) -> String { "nw.livetext.game.\(console.rawValue).\(title)" }
    func enabled(_ session: any ShellEmulatorSession) -> Bool {
        Self.supports(session.console) && UserDefaults.standard.bool(forKey: Self.gameKey(session.console, session.title))
    }
    func setEnabled(_ on: Bool, for session: any ShellEmulatorSession) {
        UserDefaults.standard.set(on, forKey: Self.gameKey(session.console, session.title))
        if timer == nil { wake() } else { tick() }
    }

    private var areaKey: String { "nw.livetext.area.\(currentGame)" + (readsLowerScreen ? ".lower" : "") }
    private(set) var readsLowerScreen = false
    static func twoScreens(_ console: ShellConsole) -> Bool { console == .n3ds || console == .nds }
    @ObservationIgnored private var emptyReads = 0
    @ObservationIgnored private var peeking = false
    @ObservationIgnored private var peekWait = 4.0
    @ObservationIgnored private var nextPeek = 0.0
    @ObservationIgnored private var turns = 0
    @ObservationIgnored private var screenTexts: [Bool: String] = [:]
    private var savedArea: (rect: CGRect, settle: Double)?

    private func loadArea() -> (rect: CGRect, settle: Double)? {
        guard let v = UserDefaults.standard.array(forKey: areaKey) as? [Double], v.count == 5, v[2] > 0, v[3] > 0 else { return nil }
        return (CGRect(x: v[0], y: v[1], width: v[2], height: v[3]), v[4])
    }

    private func rememberArea(_ rect: CGRect, settle: Double) {
        guard !rect.isEmpty else { return }
        if let saved = savedArea, abs(saved.rect.minX - rect.minX) < 0.03, abs(saved.rect.minY - rect.minY) < 0.03,
           abs(saved.rect.maxX - rect.maxX) < 0.03, abs(saved.rect.maxY - rect.maxY) < 0.03, abs(saved.settle - settle) < 0.03 { return }
        savedArea = (rect, settle)
        UserDefaults.standard.set([Double(rect.minX), Double(rect.minY), Double(rect.width), Double(rect.height), settle], forKey: areaKey)
    }

    static var appLanguage: String {
        let code = Bundle.main.preferredLocalizations.first ?? "en"
        return code.hasPrefix("ja") ? "en" : code
    }
    var target: Locale.Language { Locale.Language(identifier: targetCode.isEmpty ? Self.appLanguage : targetCode) }

    private enum Mode: Equatable { case off, translate, guardText }
    private var mode = Mode.off
    private var timer: Timer?
    private var idleTicks = 0
    private var capture: NWAirPlayCapture?
    private var captureShape = (mode: Mode.off, width: 0, aspect: CGFloat(0))
    @ObservationIgnored private weak var imageSource: UIImageView?
    private var imageTimer: Timer?
    private let reader = ShellLiveTextReader()
    private let textGuard = ShellTextGuard()
    private var currentGame = ""
    @ObservationIgnored private var conventions = ShellGameConventions.empty
    @ObservationIgnored private var nameForms: [String: String] = [:]
    private var sourceWidth: CGFloat = 0
    private var widerCapture = false
    @ObservationIgnored private var smallReads = 0
    @ObservationIgnored private var clearReads = 0

    func wake() {
        guard timer == nil else { return }
        timer = ShellPulse.timer(every: 1) { ShellLiveText.shared.tick() }
#if NW_TOOLS_DEV_IMPORT
        ShellLiveTextDev.configure()
#endif
        tick()
    }

    func tick() {
        let session = ShellSessionCenter.shared.current
        if session == nil { idleTicks += 1 } else { idleTicks = 0 }
#if NW_TOOLS_DEV_IMPORT
        if let session { ShellLiveTextDev.sessionSeen(session) }
#endif
        var wanted = Mode.off
        if let session, UIApplication.shared.applicationState == .active {
            if enabled(session) { wanted = .translate } else if Self.guardAllowed, Self.frameGenOn(session) { wanted = .guardText }
        }
        if let session, wanted != .off {
            let game = session.console.rawValue + "/" + session.title
            if game != currentGame {
                currentGame = game
                clear(animated: false)
                rubyWraps = false
                if mode != .off { stop() }
            }
            if wanted != mode { start(wanted, session) }
            updateSource(session)
            if running, show == .translation, translator.wantsAnotherTry { restartTranslator(quietly: true) }
            peekIfIdle()
        } else if mode != .off {
            stop()
        }
        updateReservation()
        if session == nil, idleTicks > 5 { timer?.invalidate(); timer = nil; idleTicks = 0 }
#if NW_TOOLS_DEV_IMPORT
        ShellLiveTextDev.tick(session)
#endif
    }

    private static func frameGenOn(_ session: any ShellEmulatorSession) -> Bool {
        guard ShellFrameGenStore.supports(session.console), let mode = ShellFrameGenStore.runningMode(session) else { return false }
        return mode != .off
    }

    private func start(_ wanted: Mode, _ session: any ShellEmulatorSession) {
        NWAirPlayCapture.installHooks()
        capture?.stop(); capture = nil
        imageTimer?.invalidate(); imageTimer = nil
        NWFrameProtection.clear()
        mode = wanted
        running = wanted == .translate
        reader.reset(); textGuard.reset()
        widerCapture = false; smallReads = 0; clearReads = 0; smallText = false
        guard running else { return }
        if !Self.twoScreens(session.console) || screen == .upper { readsLowerScreen = false }
        if Self.twoScreens(session.console), screen == .lower { readsLowerScreen = true }
        emptyReads = 0; peeking = false; screenTexts = [:]; peekWait = 4; nextPeek = CACurrentMediaTime() + 4
        conventions = ShellGameConventions.load(scope: session.conventionsScope)
        nameForms = ShellNameForms.stored(game: currentGame)
        savedArea = loadArea()
        if let savedArea { reader.seed(savedArea.rect, settle: savedArea.settle) }
        restartTranslator()
    }

    private func stop() {
        mode = .off
        running = false
        capture?.stop(); capture = nil
        imageTimer?.invalidate(); imageTimer = nil
        NWFrameProtection.clear()
        reader.reset(); textGuard.reset()
        translating = false; smallText = false
        clear(animated: true)
    }

    private func restartTranslator(quietly: Bool = false) {
        guard running, show == .translation else { return }
        let target = self.target
        Task {
            await translator.prepare(target: target, quietly: quietly)
            translateShown()
        }
        if !quietly { lastSource = "" }
    }

    func languagesDownloaded() async {
        await translator.downloaded()
        translateShown()
    }

    private var followsText: Bool {
        guard running, screen == .automatic, let session = ShellSessionCenter.shared.current else { return false }
        return Self.twoScreens(session.console)
    }

    private func turnScreen(after wait: Double) {
        guard let session = ShellSessionCenter.shared.current else { return }
        readsLowerScreen.toggle()
        savedArea = nil
        turns += 1
        reader.turn(turns, after: wait)
        updateSource(session)
    }

    private func peekIfIdle() {
        guard followsText, !peeking, lastSource != "", CACurrentMediaTime() >= nextPeek else { return }
        peeking = true
        turnScreen(after: 0.3)
    }

    private func settlePeek(_ text: String?) -> Bool {
        guard peeking else { return true }
        peeking = false
        if let text, !ShellLiveRuby.similar(text, screenTexts[readsLowerScreen] ?? "") {
            if let session = ShellSessionCenter.shared.current { updateSource(session) }
            return true
        }
        if text == nil { screenTexts[readsLowerScreen] = nil }
        peekWait = min(12, peekWait * 1.5)
        nextPeek = CACurrentMediaTime() + peekWait
        turnScreen(after: 0.3)
        return false
    }

    private func readOtherScreen() {
        guard followsText else { return }
        screenTexts[readsLowerScreen] = nil
        emptyReads += 1
        turnScreen(after: emptyReads > 4 ? 2.4 : 0.6)
    }

    private func updateSource(_ session: any ShellEmulatorSession) {
        let (found, image) = ShellAirPlayStream.findGameSource()
        let one = mode == .translate && Self.twoScreens(session.console) ? session.screenArea(lower: readsLowerScreen) : nil
        let layer = one?.view.layer as? CAMetalLayer ?? found
        var crop = CGRect(x: 0, y: 0, width: 1, height: 1), area = crop
        let aspect: CGFloat
        if let layer, layer.bounds.width > 0, layer.bounds.height > 0 {
            let b = layer.bounds
            func inLayer(_ place: (view: UIView, rect: CGRect)?) -> CGRect? { place.map { layer.convert($0.rect, from: $0.view.layer) } }
            let picture = inLayer(session.streamPicture) ?? b
            var part = picture
            if let one = inLayer(one) { part = one }
            crop = CGRect(x: part.minX / b.width, y: part.minY / b.height, width: part.width / b.width, height: part.height / b.height)
            area = CGRect(x: (part.minX - picture.minX) / picture.width, y: (part.minY - picture.minY) / picture.height,
                          width: part.width / picture.width, height: part.height / picture.height)
            aspect = part.width / max(1, part.height)
            sourceWidth = layer.drawableSize.width * crop.width
        } else if let image, let picture = image.image, picture.size.width > 0, picture.size.height > 0 {
            if image.contentMode == .scaleAspectFit, image.bounds.width > 0, image.bounds.height > 0 {
                let scale = min(image.bounds.width / picture.size.width, image.bounds.height / picture.size.height)
                let w = picture.size.width * scale / image.bounds.width, h = picture.size.height * scale / image.bounds.height
                area = CGRect(x: (1 - w) / 2, y: (1 - h) / 2, width: w, height: h)
            }
            aspect = picture.size.width / picture.size.height
            sourceWidth = picture.size.width * picture.scale
        } else {
            capture?.metalSource = nil
            return
        }
        let width = mode == .guardText ? ShellTextGuard.captureWidth : widerCapture ? Int(min(1600, max(960, sourceWidth))) / 2 * 2 : 960
        if capture == nil || captureShape.mode != mode || captureShape.width != width || abs(aspect - captureShape.aspect) > 0.02 {
            capture?.stop()
            let height = max(2, Int((CGFloat(width) / aspect / 2).rounded()) * 2)
            let made = NWAirPlayCapture(width: Int32(width), height: Int32(height), fps: mode == .guardText ? ShellTextGuard.captureRate : 10)
            if mode == .guardText {
                let textGuard = self.textGuard
                made.onFrame = { @Sendable buffer, time, _, _ in textGuard.consume(buffer, time: time) }
            } else {
                let reader = self.reader
                made.onFrame = { @Sendable buffer, time, _, gpu in reader.consume(buffer, time: time, gpu: gpu) }
            }
            capture = made
            captureShape = (mode, width, aspect)
        }
        guard let capture else { return }
        if let layer {
            if capture.metalSource !== layer { capture.metalSource = layer }
            imageTimer?.invalidate(); imageTimer = nil
        } else {
            if capture.metalSource != nil { capture.metalSource = nil }
            imageSource = image
            if imageTimer == nil {
                imageTimer = Timer.scheduledTimer(withTimeInterval: 0.1, repeats: true) { _ in MainActor.assumeIsolated { ShellLiveText.shared.submitImage() } }
            }
        }
        if capture.sourceRect != crop { capture.sourceRect = crop }
        NWFrameProtection.setCrop(crop)
        if readArea != area, !peeking { readArea = area }
    }

    private func submitImage() {
        guard mode != .off, let capture, let image = imageSource?.image?.cgImage else { return }
        capture.submitImage(image, time: CACurrentMediaTime())
    }

    private var lastSource = ""
    private var revision = 0
    private var fadeWork: DispatchWorkItem?
    private(set) var metrics = ShellLiveTextMetrics()

    var guardStats: ShellTextGuard.Stats { textGuard.snapshot() }
    var guarding: Bool { mode == .guardText }
    var recognitionStats: (count: Int, milliseconds: Double) { reader.recognitionStats }

    func receive(_ read: ShellLiveTextRead) {
        guard running, read.turn == nil || read.turn == turns, settlePeek(read.text) else { return }
        metrics.ocr.append(read.ocrMilliseconds); metrics.skippedFrames = read.skipped
        if read.sinceChange > 0 { metrics.changeToRead.append(read.sinceChange) }
        if read.settled > 0 { metrics.settleToRead.append(read.settled) }
        if read.typing > 0 { metrics.typing.append(read.typing) }
        metrics.settle = read.settle
        metrics.signature = read.signatureMilliseconds
        metrics.captureGPU = reader.captureGPU
        metrics.lineHeight = read.lineHeight
        let rect = read.rect
        guard let text = read.text else {
            lastSource = ""
            readOtherScreen()
            schedule(after: 0.6) { live in
                guard var current = live.subtitle, !current.faded else { return }
                current.faded = true
                withAnimation(.easeInOut(duration: 0.35)) { live.subtitle = current }
                live.schedule(after: 5) { $0.clear(animated: true) }
            }
            return
        }
        fadeWork?.cancel(); fadeWork = nil
        emptyReads = 0
        noteSize(read)
        rememberArea(read.rect, settle: read.settle)
        if ShellLiveRuby.similar(text, lastSource) {
            if var current = subtitle, current.rect != rect || current.faded {
                current.rect = rect; current.faded = false
                withAnimation(.easeInOut(duration: 0.2)) { subtitle = current }
            }
            metrics.unchanged += 1
            return
        }
        lastSource = text
        screenTexts[readsLowerScreen] = text
        peekWait = 4; nextPeek = CACurrentMediaTime() + peekWait
        revision += 1
        present(text, speaker: read.speaker, rect: rect)
    }

    private func present(_ text: String, speaker: String?, rect: CGRect) {
        let request = revision
        let ruby = wantsRuby ? ShellLiveRuby.tokens(text) : []
        guard show == .translation else {
            translating = false
            withAnimation(.easeInOut(duration: 0.28)) {
                subtitle = ShellLiveTextSubtitle(source: text, speaker: speaker, ruby: ruby, rect: rect)
            }
            return
        }
        let prepared = ShellNameForms.withNames(ShellNameForms.plainSpoken(text), forms: knownNames())
        translating = true
        if original != .hidden, translator.state == .ready {
            Task {
                try? await Task.sleep(for: .milliseconds(500))
                guard request == revision, running, show == .translation, translating else { return }
                withAnimation(.easeInOut(duration: 0.28)) {
                    subtitle = ShellLiveTextSubtitle(source: text, speaker: speaker, ruby: ruby, rect: rect)
                }
            }
        }
        Task {
            let started = CACurrentMediaTime()
            let translated = await translator.translate(prepared)
            let name = speaker == nil ? nil : await speakerName(speaker!)
            guard request == revision, running, show == .translation else { return }
            translating = false
            if translated.fresh { metrics.translation.append((CACurrentMediaTime() - started) * 1000) }
            withAnimation(.easeInOut(duration: 0.28)) {
                subtitle = ShellLiveTextSubtitle(source: text, translation: translated.text, speaker: speaker, speakerTranslation: name,
                                                 ruby: ruby, rect: rect)
            }
        }
    }

    private func translateShown() {
        guard running, let current = subtitle, current.translation == nil else { return }
        revision += 1
        present(current.source, speaker: current.speaker, rect: current.rect)
    }

    private func knownNames() -> [String: String] {
        var forms = nameForms
        let language = target.minimalIdentifier
        for entry in conventions.entries {
            if let name = conventions.name(entry.surface, language: language) { forms[entry.surface] = name }
        }
        return forms
    }

    private func speakerName(_ surface: String) async -> String {
        if let known = knownNames()[surface] { return known }
        guard ShellNameForms.looksLikeName(surface) else { return await translator.translate(ShellNameForms.plainSpoken(surface)).text ?? surface }
        var form: String?
        if let translated = await translator.translateName(surface) { form = ShellNameForms.cleanedName(translated) }
        let chosen = form ?? ShellNameForms.romanized(surface)
        nameForms[surface] = chosen
        ShellNameForms.store(nameForms, game: currentGame)
        return chosen
    }

    private func schedule(after seconds: Double, _ work: @escaping @Sendable @MainActor (ShellLiveText) -> Void) {
        let item = DispatchWorkItem { MainActor.assumeIsolated { work(ShellLiveText.shared) } }
        fadeWork?.cancel(); fadeWork = item
        DispatchQueue.main.asyncAfter(deadline: .now() + seconds, execute: item)
    }

    private func noteSize(_ read: ShellLiveTextRead) {
        let small = read.lineHeight > 0 && (read.lineHeight < 15 || read.confidence < 0.4)
        if small { smallReads += 1; clearReads = 0 } else { clearReads += 1; smallReads = 0 }
        if smallReads >= 3 {
            smallReads = 0
            if !widerCapture, sourceWidth > 1100 {
                widerCapture = true
                if let session = ShellSessionCenter.shared.current { updateSource(session) }
            } else if !smallText {
                withAnimation(.easeInOut(duration: 0.3)) { smallText = true }
            }
        }
        if clearReads >= 5, smallText { withAnimation(.easeInOut(duration: 0.3)) { smallText = false } }
    }

    private func clear(animated: Bool) {
        fadeWork?.cancel(); fadeWork = nil
        guard subtitle != nil else { return }
        if animated { withAnimation(.easeInOut(duration: 0.35)) { subtitle = nil } } else { subtitle = nil }
    }

    private func refreshRuby() {
        guard var current = subtitle, wantsRuby == current.ruby.isEmpty else { return }
        current.ruby = wantsRuby ? ShellLiveRuby.tokens(current.source) : []
        subtitle = current
    }

    func noteRubyWraps() {
        guard !rubyWraps, show == .translation, original == .furigana, placement == .band else { return }
        rubyWraps = true
        updateReservation()
    }

    static func bandHeight(size: ShellLiveTextSize, original: ShellLiveTextOriginal, show: ShellLiveTextShow = .translation,
                           wraps: Bool = false) -> CGFloat {
        let font = fontSize(size)
        if show == .reading { return ceil(14 + 2 * font * (1.3 + 0.55) + 1) }
        var height = 14 + 2 * font * 1.3
        if original != .hidden { height += 4 + font * 0.85 * 1.3 }
        if original == .furigana { height += font * 0.85 * 0.55 }
        if original == .furigana, wraps { height += 1 + font * 0.85 * (1.3 + 0.55) }
        return ceil(height)
    }
    static func fontSize(_ size: ShellLiveTextSize) -> CGFloat {
        switch size { case .small: 14; case .medium: 17; case .large: 21 }
    }

    static func rubyWidth(_ tokens: [ShellLiveRuby.Token], size: CGFloat) -> CGFloat {
        let surface = UIFont(name: "HiraMinProN-W6", size: size) ?? .systemFont(ofSize: size, weight: .semibold)
        let reading = UIFont(name: "HiraMinProN-W3", size: size * 0.55) ?? .systemFont(ofSize: size * 0.55)
        return tokens.reduce(0) { total, token in
            let s = (token.surface as NSString).size(withAttributes: [.font: surface]).width
            let r = token.reading.map { ($0 as NSString).size(withAttributes: [.font: reading]).width } ?? 0
            return total + ceil(max(s, r))
        }
    }

    private func updateReservation() {
        let band = running && placement == .band ? Self.bandHeight(size: size, original: original, show: show, wraps: rubyWraps) : 0
        let landscape = band > 0 && show == .translation && original != .hidden ? band - Self.fontSize(size) * 1.3 : band
        let oneRow = running && placement == .band ? Self.bandHeight(size: size, original: original, show: show) : 0
        guard Self.reserved != (band, landscape) || Self.reservedOneRow != oneRow else { return }
        Self.reserved = (band, landscape)
        Self.reservedOneRow = oneRow
        layoutRevision += 1
        NotificationCenter.default.post(name: Self.layoutChanged, object: nil)
    }
}

struct ShellLiveTextRead: Sendable {
    var speaker: String?
    var text: String?
    var rect: CGRect
    var ocrMilliseconds: Double
    var sinceChange: Double
    var settled: Double
    var typing: Double
    var settle: Double
    var signatureMilliseconds: Double
    var skipped: Int
    var lineHeight: Double
    var confidence: Double
    var turn: Int?
}

struct ShellLiveTextMetrics {
    var ocr: [Double] = []
    var changeToRead: [Double] = []
    var settleToRead: [Double] = []
    var typing: [Double] = []
    var settle: Double = 0
    var signature: Double = 0
    var captureGPU: Double = 0
    var translation: [Double] = []
    var unchanged = 0
    var skippedFrames = 0
    var lineHeight: Double = 0
}

final class ShellLiveTextReader: @unchecked Sendable {
    private let queue = DispatchQueue(label: "nw.livetext.reader", qos: .background)
    private let lock = NSLock()
    private var busy = false
    private var gpuTotal = 0.0, gpuCount = 0.0
    var captureGPU: Double { lock.lock(); defer { lock.unlock() }; return gpuCount > 0 ? gpuTotal / gpuCount : 0 }
    private var recognitions = 0, recognitionMilliseconds = 0.0
    var recognitionStats: (count: Int, milliseconds: Double) { lock.lock(); defer { lock.unlock() }; return (recognitions, recognitionMilliseconds) }

    static let defaultSettle = 0.18

    private var region: CGRect?
    private var lastSignature: [UInt8] = []
    private var readSignature: [UInt8] = []
    private var changedSince: Double = 0
    private var lastChange: Double = 0
    private var gaps: [Double] = []
    private var settle = ShellLiveTextReader.defaultSettle
    private var movingWait = ShellLiveTextReader.movingStart
    private var lastText = ""
    static let movingStart = 1.2, movingLongest = 4.8
    private var emptyWait = ShellLiveTextReader.movingStart
    private var lastRead: Double = 0
    private var lastScan: Double = 0
    private var misses = 0
    private var skipped = 0
    private var turnNumber = 0
    nonisolated(unsafe) private static var recognizerWarm = false
    private var signatureTime = 0.0, signatureCount = 0.0

    func reset() {
        queue.async { [self] in
            region = nil; lastSignature = []; readSignature = []; changedSince = 0; lastChange = 0; gaps = []
            settle = Self.defaultSettle; movingWait = Self.movingStart; emptyWait = Self.movingStart; lastText = ""; lastRead = 0; lastScan = 0; misses = 0; skipped = 0
            signatureTime = 0; signatureCount = 0
        }
    }

    func turn(_ number: Int, after wait: Double) {
        reset()
        queue.async { [self] in turnNumber = number; emptyWait = wait; lastRead = CACurrentMediaTime() }
    }

    func seed(_ area: CGRect, settle learnt: Double) {
        queue.async { [self] in
            region = area
            settle = min(max(learnt, 0.15), 0.45)
        }
    }

    func consume(_ buffer: CVPixelBuffer, time: Double, gpu: Double) {
        lock.lock()
        gpuTotal += gpu; gpuCount += 1
        if busy { skipped += 1; lock.unlock(); return }
        busy = true
        lock.unlock()
        let box = PixelBox(buffer: buffer)
        let first = !Self.recognizerWarm
        queue.async(qos: first ? .userInitiated : .unspecified, flags: first ? .enforceQoS : []) { [self] in
            process(box.buffer, now: time)
            lock.lock(); busy = false; lock.unlock()
        }
    }

    private struct PixelBox: @unchecked Sendable { let buffer: CVPixelBuffer }

    static func settle(for gaps: [Double]) -> Double {
        guard gaps.count >= 4 else { return defaultSettle }
        let sorted = gaps.sorted()
        return min(max(sorted[min(sorted.count - 1, sorted.count * 9 / 10)] + 0.05, 0.15), 0.45)
    }

    private func process(_ buffer: CVPixelBuffer, now: Double) {
        guard let region else {
            guard now - lastRead >= emptyWait else { return }
            read(buffer, roi: nil, now: now)
            return
        }
        let clock = CACurrentMediaTime()
        let signature = Self.signature(buffer, region: region)
        signatureTime += CACurrentMediaTime() - clock; signatureCount += 1
        if !Self.same(signature, lastSignature) {
            if lastChange > 0, now - lastChange < 0.6 {
                gaps.append(now - lastChange)
                if gaps.count > 40 { gaps.removeFirst(gaps.count - 40) }
                settle = Self.settle(for: gaps)
            }
            lastChange = now
        }
        lastSignature = signature
        if Self.same(signature, readSignature) {
            changedSince = 0
            if now - lastScan > 6, now - lastRead > 1 { lastScan = now; read(buffer, roi: nil, now: now) }
            return
        }
        if changedSince == 0 { changedSince = now }
        guard now - lastRead >= 0.3 else { return }
        guard now - lastChange >= settle || now - changedSince > movingWait else { return }
        read(buffer, roi: region, now: now)
    }

    private func read(_ buffer: CVPixelBuffer, roi: CGRect?, now: Double) {
        let started = CACurrentMediaTime()
        lastRead = now
        if roi == nil { lastScan = now }
        let block = Self.recognize(buffer, roi: roi.map(Self.expanded))
        let spent = (CACurrentMediaTime() - started) * 1000
        lock.lock(); recognitions += 1; recognitionMilliseconds += spent; lock.unlock()
        if roi == nil { emptyWait = block == nil ? min(emptyWait * 2, Self.movingLongest) : Self.movingStart }
        let end = CACurrentMediaTime()
        let elapsed = (end - started) * 1000
        let sinceChange = roi != nil && changedSince > 0 ? (end - changedSince) * 1000 : 0
        let settled = roi != nil && changedSince > 0 && lastChange > 0 ? (end - lastChange) * 1000 : 0
        let typing = roi != nil && changedSince > 0 && lastChange >= changedSince ? (lastChange - changedSince) * 1000 : 0
        changedSince = 0
        if let block {
            misses = 0
            if roi != nil {
                movingWait = ShellLiveRuby.similar(block.text, lastText) ? min(movingWait * 2, Self.movingLongest) : Self.movingStart
                lastText = block.text
            }
            region = block.rect
            readSignature = Self.signature(buffer, region: block.rect)
            lastSignature = readSignature
        } else {
            misses += 1
            if let region { readSignature = Self.signature(buffer, region: region) }
            guard misses >= 2 || region == nil else { return }
            region = nil
        }
        if roi == nil, block == nil, misses > 2 { return }
        let read = ShellLiveTextRead(speaker: block?.speaker, text: block?.text, rect: block?.rect ?? .zero, ocrMilliseconds: elapsed,
                                     sinceChange: sinceChange, settled: settled, typing: typing, settle: settle,
                                     signatureMilliseconds: signatureCount > 0 ? signatureTime / signatureCount * 1000 : 0,
                                     skipped: skipped, lineHeight: (block?.lineHeight ?? 0) * Double(CVPixelBufferGetHeight(buffer)),
                                     confidence: block?.confidence ?? 0, turn: turnNumber)
        DispatchQueue.main.async { MainActor.assumeIsolated { ShellLiveText.shared.receive(read) } }
    }

    static func expanded(_ r: CGRect) -> CGRect {
        r.insetBy(dx: -max(0.03, r.width * 0.06), dy: -max(0.025, r.height * 0.35)).intersection(CGRect(x: 0, y: 0, width: 1, height: 1))
    }

    static func recognize(_ buffer: CVPixelBuffer, roi: CGRect?) -> (speaker: String?, text: String, rect: CGRect, lineHeight: Double, confidence: Double)? {
        let request = VNRecognizeTextRequest()
        request.recognitionLevel = .accurate
        request.recognitionLanguages = ["ja-JP"]
        request.usesLanguageCorrection = true
        request.preferBackgroundProcessing = recognizerWarm
        defer { recognizerWarm = true }
        if let roi { request.regionOfInterest = CGRect(x: roi.minX, y: 1 - roi.maxY, width: roi.width, height: roi.height) }
        guard (try? VNImageRequestHandler(cvPixelBuffer: buffer, options: [:]).perform([request])) != nil else { return nil }
        let area = roi ?? CGRect(x: 0, y: 0, width: 1, height: 1)
        var boxes: [Float] = []
        for observation in request.results ?? [] {
            let b = observation.boundingBox
            boxes += [Float(area.minX + b.minX * area.width), Float(area.minY + (1 - b.maxY) * area.height),
                      Float(b.width * area.width), Float(b.height * area.height)]
        }
        NWFrameProtection.replaceRects(boxes, count: boxes.count / 4, within: area)
        var lines: [(text: String, rect: CGRect, confidence: Float)] = []
        for observation in request.results ?? [] {
            guard let best = observation.topCandidates(1).first, best.confidence >= 0.3,
                  NWJapaneseStudyText.containsJapanese(best.string) else { continue }
            let b = observation.boundingBox
            let rect = CGRect(x: area.minX + b.minX * area.width, y: area.minY + (1 - b.maxY) * area.height,
                              width: b.width * area.width, height: b.height * area.height)
            lines.append((best.string.trimmingCharacters(in: .whitespaces), rect, best.confidence))
        }
        guard !lines.isEmpty else { return nil }
        lines.sort { $0.rect.minY < $1.rect.minY }
        var blocks: [[(text: String, rect: CGRect, confidence: Float)]] = []
        for line in lines {
            if let last = blocks.last?.last, line.rect.minY - last.rect.maxY < max(line.rect.height, last.rect.height) * 1.2,
               line.rect.minX < last.rect.maxX + last.rect.height * 2, line.rect.maxX > last.rect.minX - last.rect.height * 2 {
                blocks[blocks.count - 1].append(line)
            } else {
                blocks.append([line])
            }
        }
        func weight(_ block: [(text: String, rect: CGRect, confidence: Float)]) -> Int {
            block.reduce(0) { $0 + $1.text.unicodeScalars.filter { NWJapaneseStudyText.containsJapanese(String($0)) }.count }
        }
        guard let chosen = blocks.max(by: { weight($0) < weight($1) }), weight(chosen) >= 2 else { return nil }
        let rect = chosen.reduce(CGRect.null) { $0.union($1.rect) }
        let heights = chosen.map(\.rect.height).sorted()
        let lineHeight = Double(heights[heights.count / 2])
        let confidence = Double(chosen.reduce(0) { $0 + $1.confidence }) / Double(chosen.count)
        if chosen.count >= 2, let first = chosen.first, first.text.count <= 10,
           !first.text.contains(where: { "、。！？!?…「」『』・".contains($0) }), !continues(first.text) {
            return (first.text, chosen.dropFirst().map(\.text).joined(), rect, lineHeight, confidence)
        }
        return (nil, chosen.map(\.text).joined(), rect, lineHeight, confidence)
    }

    private static let connectives = ["から", "まで", "しか", "には", "では", "とは", "ても", "でも", "って", "のに", "けど", "ので", "として", "ながら",
                                      "だけ", "ほど", "より", "たら", "れば", "という", "ような", "ように", "ている", "を"]
    static func continues(_ line: String) -> Bool {
        if connectives.contains(where: { line.count > $0.count + 1 && line.hasSuffix($0) }) { return true }
        return line.count > 4 && (line.hasSuffix("は") || line.hasSuffix("が") || line.hasSuffix("に") || line.hasSuffix("で") || line.hasSuffix("と"))
    }

    static func signature(_ buffer: CVPixelBuffer, region: CGRect) -> [UInt8] {
        CVPixelBufferLockBaseAddress(buffer, .readOnly)
        defer { CVPixelBufferUnlockBaseAddress(buffer, .readOnly) }
        guard let base = CVPixelBufferGetBaseAddressOfPlane(buffer, 0) else { return [] }
        let width = CVPixelBufferGetWidthOfPlane(buffer, 0), height = CVPixelBufferGetHeightOfPlane(buffer, 0)
        let stride = CVPixelBufferGetBytesPerRowOfPlane(buffer, 0)
        let pixels = base.assumingMemoryBound(to: UInt8.self)
        let x0 = max(0, Int(region.minX * CGFloat(width))), x1 = min(width, Int(region.maxX * CGFloat(width)))
        let y0 = max(0, Int(region.minY * CGFloat(height))), y1 = min(height, Int(region.maxY * CGFloat(height)))
        guard x1 - x0 >= 32, y1 - y0 >= 8 else { return [] }
        let columns = 32, rows = 8
        var cells = [UInt8](repeating: 0, count: columns * rows)
        for row in 0..<rows {
            let top = y0 + (y1 - y0) * row / rows, bottom = y0 + (y1 - y0) * (row + 1) / rows
            for column in 0..<columns {
                let left = x0 + (x1 - x0) * column / columns, right = x0 + (x1 - x0) * (column + 1) / columns
                var sum = 0, count = 0
                var y = top
                while y < bottom {
                    var x = left
                    let line = pixels + y * stride
                    while x < right { sum += Int(line[x]); count += 1; x += 4 }
                    y += 4
                }
                cells[row * columns + column] = UInt8(count > 0 ? sum / count : 0)
            }
        }
        return cells
    }

    static func same(_ a: [UInt8], _ b: [UInt8]) -> Bool {
        guard a.count == b.count, !a.isEmpty else { return false }
        var differing = 0
        for i in a.indices where abs(Int(a[i]) - Int(b[i])) > 6 {
            differing += 1
            if differing >= 2 { return false }
        }
        return true
    }
}


enum ShellLiveRuby {
    struct Token: Equatable, Hashable { var surface: String; var reading: String? }

    static func tokens(_ text: String) -> [Token] {
        let string = text as NSString
        let tokenizer = CFStringTokenizerCreate(nil, string as CFString, CFRangeMake(0, string.length), kCFStringTokenizerUnitWord, Locale(identifier: "ja") as CFLocale)
        var out: [Token] = []
        var cursor = 0
        while !CFStringTokenizerAdvanceToNextToken(tokenizer).isEmpty {
            let range = CFStringTokenizerGetCurrentTokenRange(tokenizer)
            if range.location > cursor { out.append(Token(surface: string.substring(with: NSRange(location: cursor, length: range.location - cursor)))) }
            let surface = string.substring(with: NSRange(location: range.location, length: range.length))
            cursor = range.location + range.length
            guard surface.unicodeScalars.contains(where: isKanji),
                  let latin = CFStringTokenizerCopyCurrentTokenAttribute(tokenizer, kCFStringTokenizerAttributeLatinTranscription) as? String else {
                out.append(Token(surface: surface)); continue
            }
            let reading = NSMutableString(string: latin)
            CFStringTransform(reading as CFMutableString, nil, kCFStringTransformLatinHiragana, false)
            out.append(contentsOf: split(surface: surface, reading: reading as String))
        }
        if cursor < string.length { out.append(Token(surface: string.substring(from: cursor))) }
        return out
    }

    private static func split(surface: String, reading: String) -> [Token] {
        var s = Array(surface), r = Array(reading)
        var tail = ""
        while let a = s.last, let b = r.last, a == b, s.count > 1, isKana(a) { tail = String(a) + tail; s.removeLast(); r.removeLast() }
        var head = ""
        while let a = s.first, let b = r.first, a == b, s.count > 1, isKana(a) { head += String(a); s.removeFirst(); r.removeFirst() }
        var out: [Token] = []
        if !head.isEmpty { out.append(Token(surface: head)) }
        out.append(Token(surface: String(s), reading: r.isEmpty || r.contains(where: { $0.isASCII }) ? nil : String(r)))
        if !tail.isEmpty { out.append(Token(surface: tail)) }
        return out
    }

    static func isKanji(_ scalar: Unicode.Scalar) -> Bool { (0x4E00...0x9FFF).contains(scalar.value) || (0x3400...0x4DBF).contains(scalar.value) || scalar.value == 0x3005 }
    private static func isKana(_ character: Character) -> Bool {
        character.unicodeScalars.allSatisfy { (0x3041...0x309F).contains($0.value) }
    }

    static func similar(_ a: String, _ b: String) -> Bool {
        let x = Array(a.filter { !$0.isWhitespace }), y = Array(b.filter { !$0.isWhitespace })
        if x == y { return true }
        guard !x.isEmpty, !y.isEmpty, x.count <= 200, y.count <= 200 else { return false }
        var previous = Array(0...y.count), current = [Int](repeating: 0, count: y.count + 1)
        for i in 1...x.count {
            current[0] = i
            for j in 1...y.count { current[j] = min(previous[j] + 1, current[j - 1] + 1, previous[j - 1] + (x[i - 1] == y[j - 1] ? 0 : 1)) }
            swap(&previous, &current)
        }
        return Double(previous[y.count]) <= Double(max(x.count, y.count)) * 0.15
    }
}

struct ShellLiveTextLayer: View {
    let frames: ShellChromeFrames
    @State private var live = ShellLiveText.shared

    var body: some View {
        ZStack(alignment: .topLeading) {
            if live.running {
                if live.placement == .band, !frames.liveBand.isEmpty {
                    ShellLiveTextCard(subtitle: live.subtitle, landscape: frames.landscape, overPicture: false, height: frames.liveBand.height)
                        .frame(width: frames.liveBand.width, height: frames.liveBand.height)
                        .offset(x: frames.liveBand.minX, y: frames.liveBand.minY)
                } else if let subtitle = live.subtitle {
                    let rect = overlayRect(subtitle.rect)
                    ShellLiveTextCard(subtitle: subtitle, landscape: frames.landscape, overPicture: true, height: rect.height)
                        .frame(width: rect.width, height: rect.height)
                        .position(x: rect.midX, y: rect.midY)
                        .allowsHitTesting(false)
                }
            }
        }
        .frame(width: frames.size.width, height: frames.size.height, alignment: .topLeading)
        .onAppear { live.wake() }
        .onChange(of: live.subtitle?.id) { _, _ in checkRubyWidth() }
    }

    private func checkRubyWidth() {
        guard live.placement == .band, live.show == .translation, live.original == .furigana, !frames.liveBand.isEmpty,
              let ruby = live.subtitle?.ruby, !ruby.isEmpty else { return }
        if ShellLiveText.rubyWidth(ruby, size: ShellLiveText.fontSize(live.size) * 0.85) > frames.liveBand.width - 28 { live.noteRubyWraps() }
    }

    private func overlayRect(_ normalized: CGRect) -> CGRect {
        let picture = frames.picture, a = live.readArea
        let read = CGRect(x: picture.minX + a.minX * picture.width, y: picture.minY + a.minY * picture.height,
                          width: a.width * picture.width, height: a.height * picture.height)
        let p = frames.landscape ? picture.insetBy(dx: ShellSessionLayout.padEdgeBand(picture.width), dy: 0) : picture
        let rows = live.show == .reading ? ShellLiveText.bandHeight(size: live.size, original: live.original, show: .reading) : 0
        guard !normalized.isEmpty else {
            let x0 = max(p.minX, read.minX) + 6, x1 = min(p.maxX, read.maxX) - 6
            let height = min(p.height - 12, max(read.height * 0.18, rows))
            let y = max(p.minY + 6, read.maxY - read.height * 0.04 - height)
            return CGRect(x: x0, y: y, width: max(40, x1 - x0), height: height)
        }
        let r = CGRect(x: read.minX + normalized.minX * read.width, y: read.minY + normalized.minY * read.height,
                       width: normalized.width * read.width, height: normalized.height * read.height)
        let width = min(p.width - 12, max(r.width + 24, picture.width * 0.7))
        let x = min(max(r.midX, p.minX + width / 2 + 6), p.maxX - width / 2 - 6)
        let height = min(p.height - 12, max(r.height, 64, rows))
        let y = min(max(r.midY, p.minY + height / 2 + 6), p.maxY - height / 2 - 6)
        return CGRect(x: x - width / 2, y: y - height / 2, width: width, height: height)
    }
}

struct ShellLiveTextCard: View {
    let subtitle: ShellLiveTextSubtitle?
    let landscape: Bool
    let overPicture: Bool
    var height: CGFloat = .infinity
    @State private var live = ShellLiveText.shared
    @State private var scrollPlace = ScrollPlace()

    struct ScrollPlace: Equatable { var offset: CGFloat = 0, content: CGFloat = 0, visible: CGFloat = 0 }

    @ViewBuilder private var scrollMark: some View {
        let p = scrollPlace
        if p.content > p.visible + 1, p.visible > 16 {
            let track = p.visible - 12
            let length = max(14, track * p.visible / p.content)
            let progress = min(1, max(0, p.offset / (p.content - p.visible)))
            Capsule().fill(ShellTheme.gold.opacity(0.6))
                .frame(width: 2.5, height: length)
                .offset(x: -4, y: 6 + (track - length) * progress)
                .allowsHitTesting(false)
                .accessibilityHidden(true)
        }
    }

    private func line(_ subtitle: ShellLiveTextSubtitle, font: CGFloat) -> AttributedString {
        var text = AttributedString(subtitle.translation ?? subtitle.source)
        text.font = .system(size: font, weight: .medium, design: .serif)
        text.foregroundColor = ShellTheme.ink
        guard let speaker = subtitle.speakerTranslation ?? subtitle.speaker, !speaker.isEmpty else { return text }
        var name = AttributedString(speaker + "  ")
        name.font = .system(size: font * 0.78, weight: .semibold, design: .serif)
        name.foregroundColor = ShellTheme.gold.opacity(0.85)
        return name + text
    }

    private func rubyFits(_ font: CGFloat) -> Bool {
        guard live.show == .translation, live.rubyWraps, !overPicture else { return true }
        let needed = ShellLiveText.bandHeight(size: live.size, original: live.original, wraps: true) - (landscape ? font * 1.3 : 0)
        return height >= needed - 0.5
    }

    private func lines(_ subtitle: ShellLiveTextSubtitle, font: CGFloat) -> some View {
        VStack(spacing: 3) {
            if live.show == .reading {
                ShellRubyLine(tokens: subtitle.ruby.isEmpty ? ShellLiveRuby.tokens(subtitle.source) : subtitle.ruby, size: font,
                              speaker: subtitle.speaker, ink: ShellTheme.ink)
                    .shadow(color: .black.opacity(0.6), radius: 2, y: 1)
            } else {
                translated(subtitle, font: font)
            }
        }
        .multilineTextAlignment(.center)
        .frame(maxWidth: .infinity)
        .padding(.horizontal, 14).padding(.vertical, 7)
    }

    @ViewBuilder private func translated(_ subtitle: ShellLiveTextSubtitle, font: CGFloat) -> some View {
        if live.original == .furigana, !subtitle.ruby.isEmpty, rubyFits(font) {
            ShellRubyLine(tokens: subtitle.ruby, size: font * 0.85)
        } else if live.original != .hidden {
            Text(verbatim: subtitle.source)
                .font(ShellLiveTextFonts.japanese(font * 0.85))
                .foregroundStyle(ShellTheme.gold.opacity(0.92))
                .fixedSize(horizontal: false, vertical: true)
        }
        if live.original == .hidden || !(live.translating && subtitle.translation == nil) {
            Text(line(subtitle, font: font))
                .lineSpacing(font * 0.12)
                .fixedSize(horizontal: false, vertical: true)
                .shadow(color: .black.opacity(0.6), radius: 2, y: 1)
        }
    }

    var body: some View {
        let font = ShellLiveText.fontSize(live.size)
        let shape = RoundedRectangle(cornerRadius: overPicture ? 12 : 14, style: .continuous)
        ZStack {
            shape.fill(Color(hex: 0x0E0D12, opacity: overPicture ? 0.88 : 0.72))
            shape.strokeBorder(ShellTheme.gold.opacity(0.22), lineWidth: 1)
            if let subtitle {
                GeometryReader { card in
                    ScrollView(.vertical) {
                        lines(subtitle, font: font)
                            .frame(minHeight: card.size.height)
                    }
                    .scrollIndicators(.visible)
                    .scrollIndicatorsFlash(onAppear: true)
                    .scrollBounceBehavior(.basedOnSize)
                    .onScrollGeometryChange(for: ScrollPlace.self) { geometry in
                        ScrollPlace(offset: geometry.contentOffset.y, content: geometry.contentSize.height, visible: geometry.containerSize.height)
                    } action: { _, place in scrollPlace = place }
                }
                .clipShape(shape)
                .overlay(alignment: .topTrailing) { scrollMark }
                .opacity(subtitle.faded ? 0.45 : 1)
                .id(subtitle.id)
                .transition(.opacity)
                .accessibilityElement(children: .combine)
                .accessibilityIdentifier("nw.livetext.subtitle")
                ShellLiveTextMarks(pending: live.translating)
            } else {
                ShellLiveTextStatus()
            }
        }
        .animation(.easeInOut(duration: 0.28), value: subtitle?.id)
    }
}

private struct ShellLiveTextMarks: View {
    let pending: Bool
    @State private var live = ShellLiveText.shared
    var body: some View {
        HStack(spacing: 5) {
            if live.smallText {
                Image(systemName: "textformat.size.smaller")
                    .accessibilityLabel(Text("Testo del gioco molto piccolo"))
            }
            if pending {
                ProgressView().controlSize(.mini).tint(ShellTheme.gold.opacity(0.7))
                    .accessibilityLabel(Text("Traduzione in corso"))
            }
        }
        .font(.system(size: 10, weight: .semibold))
        .foregroundStyle(ShellTheme.gold.opacity(0.6))
        .padding(.top, 5).padding(.trailing, 7)
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topTrailing)
        .allowsHitTesting(false)
    }
}

private struct ShellLiveTextStatus: View {
    @State private var live = ShellLiveText.shared
    private var note: String? {
        if live.show == .translation {
            switch live.translator.state {
            case .needsDownload: return "Per tradurre sul dispositivo bisogna scaricare le lingue una volta sola."
            case .unsupported: return "Questa coppia di lingue non si può tradurre sul dispositivo."
            case .unavailable: return "La traduzione sul dispositivo non è disponibile in questo momento."
            default: break
            }
        }
        return live.smallText ? "Il testo del gioco è molto piccolo: la lettura potrebbe sbagliare." : nil
    }
    var body: some View {
        if let note {
            Text(LocalizedStringKey(note)).font(.system(size: 12, weight: .medium)).foregroundStyle(ShellTheme.muted)
                .multilineTextAlignment(.center).padding(.horizontal, 12).lineLimit(2).minimumScaleFactor(0.7)
        } else {
            Image(systemName: "captions.bubble").font(.system(size: 15)).foregroundStyle(ShellTheme.gold.opacity(0.35))
                .accessibilityLabel(Text("Traduzione dal vivo"))
        }
    }
}

enum ShellLiveTextFonts {
    static func japanese(_ size: CGFloat) -> Font {
        UIFont(name: "HiraMinProN-W6", size: size) != nil ? .custom("HiraMinProN-W6", size: size) : .system(size: size, weight: .semibold, design: .serif)
    }
    static func reading(_ size: CGFloat) -> Font {
        UIFont(name: "HiraMinProN-W3", size: size) != nil ? .custom("HiraMinProN-W3", size: size) : .system(size: size, design: .serif)
    }
}

struct ShellRubyLine: View {
    let tokens: [ShellLiveRuby.Token]
    let size: CGFloat
    var speaker: String? = nil
    var ink: Color? = nil
    var body: some View {
        ShellRubyFlow(spacing: 0, lineSpacing: 1) {
            if let speaker, !speaker.isEmpty {
                Text(verbatim: speaker).font(ShellLiveTextFonts.japanese(size * 0.78)).foregroundStyle(ShellTheme.gold.opacity(0.85))
                    .lineLimit(1).fixedSize()
                    .padding(.trailing, size * 0.6)
            }
            ForEach(Array(Self.groups(tokens).enumerated()), id: \.offset) { _, group in
                HStack(alignment: .bottom, spacing: 0) {
                    ForEach(Array(group.enumerated()), id: \.offset) { _, token in word(token) }
                }
            }
        }
    }

    private func word(_ token: ShellLiveRuby.Token) -> some View {
        VStack(spacing: -1) {
            Text(verbatim: token.reading ?? " ").font(ShellLiveTextFonts.reading(size * 0.55))
                .foregroundStyle(ShellTheme.gold.opacity(token.reading == nil ? 0 : 0.8))
                .lineLimit(1).fixedSize()
            Text(verbatim: token.surface).font(ShellLiveTextFonts.japanese(size)).foregroundStyle(ink ?? ShellTheme.gold.opacity(0.92))
                .lineLimit(1).fixedSize()
        }
    }

    private static let closing = Set("、。，．・：；？！?!…‥ー）〕］｝〉》」』】〙〗ぁぃぅぇぉっゃゅょゎァィゥェォッャュョヮヵヶ")

    static func groups(_ tokens: [ShellLiveRuby.Token]) -> [[ShellLiveRuby.Token]] {
        var out: [[ShellLiveRuby.Token]] = []
        for token in tokens {
            if !out.isEmpty, token.reading == nil, let first = token.surface.first, closing.contains(first) {
                out[out.count - 1].append(token)
            } else {
                out.append([token])
            }
        }
        return out
    }
}

struct ShellRubyFlow: Layout {
    var spacing: CGFloat
    var lineSpacing: CGFloat
    func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) -> CGSize {
        let lines = arrange(width: proposal.width ?? .infinity, subviews: subviews)
        let width = lines.map(\.width).max() ?? 0
        let height = lines.map(\.height).reduce(0, +) + lineSpacing * CGFloat(max(0, lines.count - 1))
        return CGSize(width: min(width, proposal.width ?? width), height: height)
    }
    func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout ()) {
        var y = bounds.minY
        for line in arrange(width: bounds.width, subviews: subviews) {
            var x = bounds.midX - line.width / 2
            for index in line.items {
                let size = subviews[index].sizeThatFits(.unspecified)
                subviews[index].place(at: CGPoint(x: x, y: y + line.height - size.height), proposal: .unspecified)
                x += size.width + spacing
            }
            y += line.height + lineSpacing
        }
    }
    private func arrange(width: CGFloat, subviews: Subviews) -> [(items: [Int], width: CGFloat, height: CGFloat)] {
        var lines: [(items: [Int], width: CGFloat, height: CGFloat)] = []
        var current: (items: [Int], width: CGFloat, height: CGFloat) = ([], 0, 0)
        for index in subviews.indices {
            let size = subviews[index].sizeThatFits(.unspecified)
            let needed = current.items.isEmpty ? size.width : current.width + spacing + size.width
            if !current.items.isEmpty, needed > width { lines.append(current); current = ([], 0, 0) }
            current.width = current.items.isEmpty ? size.width : current.width + spacing + size.width
            current.height = max(current.height, size.height)
            current.items.append(index)
        }
        if !current.items.isEmpty { lines.append(current) }
        return lines
    }
}

struct ShellLiveTextSheet: View {
    let session: any ShellEmulatorSession
    @State private var live = ShellLiveText.shared
    @State private var on = false
    @State private var download: TranslationSession.Configuration?

    var body: some View {
        NavigationStack {
            ShellForm {
                Section {
                    Toggle("Traduci questo gioco mentre giochi", isOn: $on)
                        .accessibilityIdentifier("nw.livetext.toggle")
                    if on, live.show == .translation { statusRow }
                } footer: { ShellFootnote("Il testo giapponese sullo schermo viene riconosciuto e tradotto sul dispositivo, senza inviare nulla in rete. La lettura avviene poche volte al secondo e solo quando il riquadro del testo cambia.") }
                if ShellLiveText.twoScreens(session.console) {
                    Section {
                        ShellPicker("Schermo da leggere", selection: $live.screen) {
                            Text("Automatico").tag(ShellLiveTextScreen.automatic)
                            Text("Superiore").tag(ShellLiveTextScreen.upper)
                            Text("Inferiore").tag(ShellLiveTextScreen.lower)
                        }
                        .accessibilityIdentifier("nw.livetext.screen")
                    } footer: { ShellFootnote("Si legge uno schermo alla volta. Con Automatico, se su uno non c'è testo giapponese si passa all'altro.") }
                }
                Section {
                    ShellPicker("Posizione", selection: $live.placement) {
                        Text("Fuori dall'immagine").tag(ShellLiveTextPlacement.band)
                        Text("Sull'immagine").tag(ShellLiveTextPlacement.picture)
                    }
                    ShellPicker("Dimensione del testo", selection: $live.size) {
                        Text("Piccolo").tag(ShellLiveTextSize.small)
                        Text("Medio").tag(ShellLiveTextSize.medium)
                        Text("Grande").tag(ShellLiveTextSize.large)
                    }
                    ShellPicker("Mostra", selection: $live.show) {
                        Text("Traduzione").tag(ShellLiveTextShow.translation)
                        Text("Giapponese con furigana").tag(ShellLiveTextShow.reading)
                    }
                    .accessibilityIdentifier("nw.livetext.show")
                    if live.show == .translation {
                        ShellPicker("Testo originale", selection: $live.original) {
                            Text("Nascosto").tag(ShellLiveTextOriginal.hidden)
                            Text("Visibile").tag(ShellLiveTextOriginal.plain)
                            Text("Con furigana").tag(ShellLiveTextOriginal.furigana)
                        }
                        ShellPicker("Traduci in", selection: $live.targetCode) {
                            Text("Lingua dell'app").tag("")
                            ForEach(Self.languages, id: \.self) { code in
                                Text(verbatim: Locale.current.localizedString(forIdentifier: code) ?? code).tag(code)
                            }
                        }
                        if ShellTranslationProviders.all.count > 1 {
                            ShellPicker("Traduttore", selection: $live.providerIdentifier) {
                                ForEach(ShellTranslationProviders.all, id: \.identifier) { provider in
                                    Text(verbatim: provider.displayName).tag(provider.identifier)
                                }
                            }
                            .accessibilityIdentifier("nw.livetext.provider")
                        }
                    }
                } footer: { ShellFootnote("Fuori dall'immagine: i sottotitoli hanno una fascia propria sotto l'immagine; in orizzontale l'immagine si riduce un poco per farle posto. Sull'immagine: i sottotitoli coprono il riquadro del testo del gioco.", "Giapponese con furigana: niente traduzione, solo il testo del gioco con la lettura sopra i kanji, per esercitarsi a leggere.") }
            }
            .navigationTitle("Traduzione dal vivo")
            .navigationBarTitleDisplayMode(.inline)
            .shellCloseButton()
        }
        .onAppear { on = live.enabled(session) }
        .onChange(of: on) { _, value in live.setEnabled(value, for: session) }
        .translationTask(download) { session in
            try? await session.prepareTranslation()
            await ShellLiveText.shared.languagesDownloaded()
        }
    }

    static let languages = ["it", "en", "de", "es", "fr", "ko", "pt", "zh-Hans"]

    @ViewBuilder private var statusRow: some View {
        switch live.translator.state {
        case .needsDownload:
            VStack(alignment: .leading, spacing: 8) {
                Text("Per tradurre sul dispositivo bisogna scaricare le lingue una volta sola.").font(.footnote).foregroundStyle(.secondary)
                Button("Scarica le lingue") {
                    var wanted = ShellSystemTranslation.download(to: live.target)
                    if wanted == download { wanted.invalidate() }
                    download = wanted
                }
            }
        case .unsupported: Text("Questa coppia di lingue non si può tradurre sul dispositivo.").font(.footnote).foregroundStyle(.secondary)
        case .unavailable: Text("La traduzione sul dispositivo non è disponibile in questo momento.").font(.footnote).foregroundStyle(.secondary)
        case .checking, .idle: Text("Preparo la traduzione…").font(.footnote).foregroundStyle(.secondary)
        case .ready, .stub: Label("Traduzione sul dispositivo pronta", systemImage: "checkmark.circle").font(.footnote).foregroundStyle(ShellPage.positive)
        }
    }
}

#if NW_TOOLS_DEV_IMPORT
@MainActor
enum ShellLiveTextDev {
    private static var configured = false
    private static var forced: String?
    private static var line: ShellLiveTextRead?
    private static var metrics = false
    private static var fps: [String] = []
    private static var ticks = 0
    private static var started = CACurrentMediaTime()

    static func value(_ flag: String) -> String? {
        let arguments = ProcessInfo.processInfo.arguments
        guard let index = arguments.firstIndex(of: flag), index + 1 < arguments.count else { return nil }
        return arguments[index + 1]
    }

    static func configure() {
        guard !configured else { return }
        configured = true
        let live = ShellLiveText.shared
        forced = value("--nw-livetext")
        metrics = ProcessInfo.processInfo.arguments.contains("--nw-livetext-metrics")
        ShellLiveTranslator.stubAllowed = true
        ShellLiveTranslator.stubForced = ProcessInfo.processInfo.arguments.contains("--nw-livetext-stub")
        if let p = value("--nw-livetext-placement").flatMap({ ShellLiveTextPlacement(rawValue: $0) }) { live.placement = p }
        if let o = value("--nw-livetext-original").flatMap({ ShellLiveTextOriginal(rawValue: $0) }) { live.original = o }
        if let s = value("--nw-livetext-show").flatMap({ ShellLiveTextShow(rawValue: $0) }) { live.show = s }
        if let text = value("--nw-livetext-line") {
            let parts = text.split(separator: "|", maxSplits: 1).map(String.init)
            line = ShellLiveTextRead(speaker: parts.count == 2 ? parts[0] : nil, text: parts.last ?? text, rect: .zero, ocrMilliseconds: 0,
                                     sinceChange: 0, settled: 0, typing: 0, settle: 0, signatureMilliseconds: 0, skipped: 0,
                                     lineHeight: 0, confidence: 1)
        }
        if let s = value("--nw-livetext-size").flatMap({ ShellLiveTextSize(rawValue: $0) }) { live.size = s }
        if let s = value("--nw-livetext-screen").flatMap({ ShellLiveTextScreen(rawValue: $0) }) { live.screen = s }
        if let t = value("--nw-livetext-target") { live.targetCode = t }
        if value("--nw-textguard") == "off" { ShellLiveText.guardAllowed = false }
    }

    static func sessionSeen(_ session: any ShellEmulatorSession) {
        guard let forced, ShellLiveText.supports(session.console), ShellLiveText.shared.enabled(session) != (forced == "on") else { return }
        ShellLiveText.shared.setEnabled(forced == "on", for: session)
    }

    static func tick(_ session: (any ShellEmulatorSession)?) {
        if let line, ShellLiveText.shared.running { ShellLiveText.shared.receive(line) }
        guard metrics, let session else { return }
        fps.append(session.readFPS().long)
        ticks += 1
        guard ticks % 2 == 0, let folder = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask).first else { return }
        let live = ShellLiveText.shared, m = live.metrics, g = live.guardStats
        let area = live.readArea
        let report: [String: Any] = ["t": CACurrentMediaTime() - started, "running": live.running, "guarding": live.guarding,
                                     "translator": "\(live.translator.state)", "systemAvailability": live.translator.systemStatus,
                                     "provider": live.translator.providerIdentifier, "route": live.translator.route, "placement": live.placement.rawValue, "fps": fps,
                                     "ocrMs": m.ocr, "translationMs": m.translation, "unchanged": m.unchanged, "skippedFrames": m.skippedFrames,
                                     "changeToReadMs": m.changeToRead, "settleToReadMs": m.settleToRead, "typingMs": m.typing,
                                     "settleS": m.settle, "lineHeightPx": m.lineHeight, "smallText": live.smallText,
                                     "signatureMs": m.signature, "captureGpuMs": m.captureGPU, "speaker": live.subtitle?.speaker ?? "",
                                     "source": live.subtitle?.source ?? "", "translation": live.subtitle?.translation ?? "",
                                     "faded": live.subtitle?.faded ?? false, "rubyWraps": live.rubyWraps,
                                     "readArea": [area.minX, area.minY, area.width, area.height].map(Double.init),
                                     "band": ShellLiveText.reserve(landscape: false), "bandLandscape": ShellLiveText.reserve(landscape: true),
                                     "recognitions": live.recognitionStats.count, "recognitionMs": live.recognitionStats.milliseconds, "guardSearches": g.searches, "guardConfirms": g.confirms, "guardReused": g.reused,
                                     "guardDropped": g.dropped, "guardMs": g.milliseconds, "guardRects": g.lastRects]
        if let data = try? ShellJSON.data(report, options: [.prettyPrinted, .sortedKeys]) {
            try? data.write(to: folder.appendingPathComponent("LiveTextMetrics.json"), options: .atomic)
        }
    }
}
#endif
