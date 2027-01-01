// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

@preconcurrency import Translation
import CoreFoundation
import Foundation
import SwiftUI
import UIKit

enum ShellTranslationAvailability: Equatable, Sendable {
    case ready
    case needsDownload
    case unsupported
    case unavailable
}

@MainActor
protocol ShellTranslationProvider: AnyObject {
    var identifier: String { get }
    var displayName: String { get }
    func prepare(target: Locale.Language) async -> ShellTranslationAvailability
    func translate(_ text: String) async throws -> String
    func translateName(_ name: String) async throws -> String
}

extension ShellTranslationProvider {
    func translateName(_ name: String) async throws -> String { try await translate(name) }
}

@MainActor
enum ShellTranslationProviders {
    static let systemIdentifier = "system"
    static let choiceKey = "nw.livetext.provider"
    private static var registered: [any ShellTranslationProvider] = [ShellSystemTranslation()]

    static var all: [any ShellTranslationProvider] { registered }

    static func register(_ provider: any ShellTranslationProvider) {
        registered.removeAll { $0.identifier == provider.identifier }
        registered.append(provider)
    }

    static var chosen: any ShellTranslationProvider {
        let id = UserDefaults.standard.string(forKey: choiceKey) ?? systemIdentifier
        return registered.first { $0.identifier == id } ?? registered[0]
    }
}

@MainActor
final class ShellSystemTranslation: ShellTranslationProvider {
    let identifier = ShellTranslationProviders.systemIdentifier
    var displayName: String { L("Traduzione di sistema") }
    private var direct: ShellTranslationLink?
    private var toEnglish: ShellTranslationLink?
    private var fromEnglish: ShellTranslationLink?
    private static let japanese = Locale.Language(identifier: "ja"), english = Locale.Language(identifier: "en")
    private(set) var status = ""
    private(set) var route = ""

    private static var carefulMissing = false

    static func download(to target: Locale.Language) -> TranslationSession.Configuration {
        if #available(iOS 26.4, *) { return .init(source: japanese, target: target, preferredStrategy: .lowLatency) }
        return .init(source: japanese, target: target)
    }

    private static func status(_ source: Locale.Language, _ target: Locale.Language) async -> LanguageAvailability.Status {
        if #available(iOS 26.4, *) {
            let fast = await LanguageAvailability(preferredStrategy: .lowLatency).status(from: source, to: target)
            if fast == .installed || carefulMissing { return fast }
            let careful = await LanguageAvailability(preferredStrategy: .highFidelity).status(from: source, to: target)
            return careful == .installed || fast == .unsupported ? careful : fast
        }
        return await LanguageAvailability().status(from: source, to: target)
    }

    private static func session(_ source: Locale.Language, _ target: Locale.Language) async -> ShellTranslationLink? {
        if #available(iOS 26.4, *) {
            let fast = await LanguageAvailability(preferredStrategy: .lowLatency).status(from: source, to: target) == .installed
            return .session(TranslationSession(installedSource: source, target: target, preferredStrategy: fast ? .lowLatency : .highFidelity))
        }
        if #available(iOS 26.0, *) {
            return .session(TranslationSession(installedSource: source, target: target))
        }
        return ShellTranslationBridge(source: source, target: target).map { .bridge($0) }
    }

    func prepare(target: Locale.Language) async -> ShellTranslationAvailability {
        direct?.close(); toEnglish?.close(); fromEnglish?.close()
        direct = nil; toEnglish = nil; fromEnglish = nil
        let status = await Self.status(Self.japanese, target)
        self.status = "\(status)"
        let isEnglish = target.languageCode == Self.english.languageCode
        if await Self.status(Self.japanese, Self.english) == .installed {
            toEnglish = await Self.session(Self.japanese, Self.english)
            if !isEnglish, await Self.status(Self.english, target) == .installed {
                fromEnglish = await Self.session(Self.english, target)
            }
        }
        switch status {
        case .installed:
            direct = await Self.session(Self.japanese, target)
        case .supported where fromEnglish == nil: return .needsDownload
        case .unsupported where fromEnglish == nil: return .unsupported
        default: break
        }
        route = fromEnglish != nil ? "ja>en>\(target.minimalIdentifier)" : direct != nil ? "ja>\(target.minimalIdentifier)" : ""
        if fromEnglish == nil, direct == nil { return .unsupported }
        return .ready
    }

    func translate(_ text: String) async throws -> String {
        do { return try await run(text) }
        catch {
            if #available(iOS 26.4, *), TranslationError.notInstalled ~= error { Self.carefulMissing = true }
            throw error
        }
    }

    private func run(_ text: String) async throws -> String {
        if let toEnglish, let fromEnglish {
            let english = try await toEnglish.translate(text)
            return try await fromEnglish.translate(english)
        }
        if let direct { return try await direct.translate(text) }
        if let toEnglish { return try await toEnglish.translate(text) }
        throw CancellationError()
    }

    func translateName(_ name: String) async throws -> String {
        if let toEnglish { return try await toEnglish.translate(name) }
        return try await translate(name)
    }
}

@MainActor
enum ShellTranslationLink {
    case session(TranslationSession)
    case bridge(ShellTranslationBridge)

    func translate(_ text: String) async throws -> String {
        switch self {
        case .session(let session): return try await session.translate(text).targetText
        case .bridge(let bridge): return try await bridge.translate(text)
        }
    }

    func close() {
        if case .bridge(let bridge) = self { bridge.close() }
    }
}

@MainActor
final class ShellTranslationBridge {
    private var pending: [Int: CheckedContinuation<String, Error>] = [:]
    private var next = 0
    private var closed = false
    private var started = false
    private let feed: AsyncStream<(Int, String)>.Continuation
    private var host: UIHostingController<ShellTranslationBridgeView>?

    init?(source: Locale.Language, target: Locale.Language) {
        let (jobs, feed) = AsyncStream.makeStream(of: (Int, String).self)
        self.feed = feed
        let window = UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }
            .flatMap(\.windows).first { $0.isKeyWindow } ?? UIApplication.shared.connectedScenes
            .compactMap { $0 as? UIWindowScene }.flatMap(\.windows).first
        guard let window else { feed.finish(); return nil }
        let view = ShellTranslationBridgeView(configuration: .init(source: source, target: target), jobs: jobs, bridge: self)
        let host = UIHostingController(rootView: view)
        host.view.frame = CGRect(x: 0, y: 0, width: 1, height: 1)
        host.view.backgroundColor = .clear
        host.view.isUserInteractionEnabled = false
        host.view.isAccessibilityElement = false
        host.view.accessibilityElementsHidden = true
        window.addSubview(host.view)
        window.sendSubviewToBack(host.view)
        self.host = host
        Task { [weak self] in
            try? await Task.sleep(for: .seconds(5))
            if let self, !self.started { self.ended() }
        }
    }

    func translate(_ text: String) async throws -> String {
        guard !closed else { throw CancellationError() }
        return try await withCheckedThrowingContinuation { reply in
            let id = next; next += 1
            pending[id] = reply
            if case .terminated = feed.yield((id, text)) { finish(id, nil) }
        }
    }

    fileprivate func begin() { started = true }

    fileprivate func finish(_ id: Int, _ text: String?) {
        guard let reply = pending.removeValue(forKey: id) else { return }
        if let text { reply.resume(returning: text) } else { reply.resume(throwing: CancellationError()) }
    }

    fileprivate func ended() {
        closed = true
        let waiting = pending; pending = [:]
        waiting.values.forEach { $0.resume(throwing: CancellationError()) }
    }

    func close() {
        feed.finish()
        ended()
        host?.view.removeFromSuperview()
        host = nil
    }
}

struct ShellTranslationBridgeView: View {
    let configuration: TranslationSession.Configuration
    let jobs: AsyncStream<(Int, String)>
    weak var bridge: ShellTranslationBridge?

    var body: some View {
        Color.clear.frame(width: 1, height: 1)
            .translationTask(configuration) { session in
                await MainActor.run { bridge?.begin() }
                for await (id, text) in jobs {
                    let result = try? await session.translate(text).targetText
                    await MainActor.run { bridge?.finish(id, result) }
                }
                await MainActor.run { bridge?.ended() }
            }
    }
}

@MainActor
@Observable
final class ShellLiveTranslator {
    enum State: Equatable { case idle, checking, ready, needsDownload, unsupported, unavailable, stub }
    private(set) var state = State.idle
    private(set) var target: Locale.Language?
    private(set) var providerIdentifier = ShellTranslationProviders.systemIdentifier
    var systemStatus: String { (provider as? ShellSystemTranslation)?.status ?? "" }
    @ObservationIgnored private var provider: (any ShellTranslationProvider)?
    @ObservationIgnored private var cache: [String: String] = [:]
    @ObservationIgnored private var order: [String] = []
    @ObservationIgnored private var generation = 0
    nonisolated(unsafe) static var stubAllowed = false
    nonisolated(unsafe) static var stubForced = false

    @ObservationIgnored private var failures = 0
    @ObservationIgnored private var nextTry = 0.0

    var wantsAnotherTry: Bool {
        (state == .unavailable || state == .needsDownload) && CACurrentMediaTime() >= nextTry
    }

    func prepare(target: Locale.Language, quietly: Bool = false) async {
        nextTry = CACurrentMediaTime() + min(60, 5 * pow(2, Double(min(failures, 4))))
        let chosen = ShellTranslationProviders.chosen
        if target != self.target || chosen.identifier != providerIdentifier { cache = [:]; order = [] }
        self.target = target
        provider = chosen
        providerIdentifier = chosen.identifier
        generation += 1
        let mine = generation
        if Self.stubForced { state = .stub; return }
        if !quietly { state = .checking }
        let availability = await chosen.prepare(target: target)
        guard mine == generation else { return }
        state = switch availability {
        case .ready: .ready
        case .needsDownload: .needsDownload
        case .unsupported: .unsupported
        case .unavailable: .unavailable
        }
#if targetEnvironment(simulator)
        if Self.stubAllowed, state != .ready { state = .stub }
#endif
    }

    func downloaded() async {
        if let target { await prepare(target: target) }
    }

    var route: String { (provider as? ShellSystemTranslation)?.route ?? "" }

    @MainActor private final class Answer {
        private var reply: CheckedContinuation<String, any Error>?
        init(_ reply: CheckedContinuation<String, any Error>) { self.reply = reply }
        func give(_ result: Result<String, any Error>) { reply?.resume(with: result); reply = nil }
    }
    private static let longestWait = Duration.seconds(12)

    private static func answer(_ provider: any ShellTranslationProvider, _ text: String) async throws -> String {
        try await withCheckedThrowingContinuation { reply in
            let answer = Answer(reply)
            let work = Task { @MainActor in
                do { answer.give(.success(try await provider.translate(text))) } catch { answer.give(.failure(error)) }
            }
            Task { @MainActor in
                try? await Task.sleep(for: longestWait)
                answer.give(.failure(CancellationError()))
                work.cancel()
            }
        }
    }

    func translateName(_ name: String) async -> String? {
        guard let provider, state == .ready else { return nil }
        return try? await provider.translateName(name)
    }

    func translate(_ text: String) async -> (text: String?, fresh: Bool) {
        if let hit = cache[text] { return (hit, false) }
        var result: String?
        if state == .stub {
            result = Self.stub(text)
        } else if let provider, state == .ready {
            do { result = try await Self.answer(provider, text); failures = 0 }
            catch {
                if TranslationError.nothingToTranslate ~= error { return (nil, false) }
                let mine = generation
                if let target { await prepare(target: target, quietly: true) }
                if generation == mine + 1, state == .ready { result = try? await Self.answer(provider, text) }
                if result != nil { failures = 0 }
                else if Self.stubAllowed { state = .stub; result = Self.stub(text) }
                else if state == .ready {
                    failures += 1
                    nextTry = CACurrentMediaTime() + min(60, 5 * pow(2, Double(min(failures, 4))))
                    state = .unavailable
                }
            }
        }
        guard let result else { return (nil, false) }
        cache[text] = result; order.append(text)
        if order.count > 256 { cache[order.removeFirst()] = nil }
        return (result, true)
    }

    private static func stub(_ text: String) -> String {
        let string = text as NSString
        let tokenizer = CFStringTokenizerCreate(nil, string as CFString, CFRangeMake(0, string.length), kCFStringTokenizerUnitWord, Locale(identifier: "ja") as CFLocale)
        var words: [String] = []
        while !CFStringTokenizerAdvanceToNextToken(tokenizer).isEmpty {
            if let latin = CFStringTokenizerCopyCurrentTokenAttribute(tokenizer, kCFStringTokenizerAttributeLatinTranscription) as? String { words.append(latin) }
        }
        return "[stub] " + words.joined(separator: " ")
    }
}
