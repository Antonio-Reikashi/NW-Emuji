// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

@preconcurrency import Translation
import CoreFoundation
import Foundation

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
    private var direct: TranslationSession?
    private var toEnglish: TranslationSession?
    private var fromEnglish: TranslationSession?
    private static let japanese = Locale.Language(identifier: "ja"), english = Locale.Language(identifier: "en")
    private(set) var status = ""
    private(set) var route = ""

    private static func session(_ source: Locale.Language, _ target: Locale.Language) -> TranslationSession {
        if #available(iOS 26.4, *) {
            return TranslationSession(installedSource: source, target: target, preferredStrategy: .lowLatency)
        }
        return TranslationSession(installedSource: source, target: target)
    }

    func prepare(target: Locale.Language) async -> ShellTranslationAvailability {
        direct = nil; toEnglish = nil; fromEnglish = nil
        let availability = LanguageAvailability()
        let status = await availability.status(from: Self.japanese, to: target)
        self.status = "\(status)"
        let isEnglish = target.languageCode == Self.english.languageCode
        if await availability.status(from: Self.japanese, to: Self.english) == .installed {
            toEnglish = Self.session(Self.japanese, Self.english)
            if !isEnglish, await availability.status(from: Self.english, to: target) == .installed {
                fromEnglish = Self.session(Self.english, target)
            }
        }
        switch status {
        case .installed:
            direct = Self.session(Self.japanese, target)
        case .supported where fromEnglish == nil: return .needsDownload
        case .unsupported where fromEnglish == nil: return .unsupported
        default: break
        }
        route = fromEnglish != nil ? "ja>en>\(target.minimalIdentifier)" : direct != nil ? "ja>\(target.minimalIdentifier)" : ""
        if fromEnglish == nil, direct == nil { return .unsupported }
        return .ready
    }

    func translate(_ text: String) async throws -> String {
        if let toEnglish, let fromEnglish {
            let english = try await toEnglish.translate(text).targetText
            return try await fromEnglish.translate(english).targetText
        }
        if let direct { return try await direct.translate(text).targetText }
        if let toEnglish { return try await toEnglish.translate(text).targetText }
        throw CancellationError()
    }

    func translateName(_ name: String) async throws -> String {
        if let toEnglish { return try await toEnglish.translate(name).targetText }
        return try await translate(name)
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

    func prepare(target: Locale.Language) async {
        let chosen = ShellTranslationProviders.chosen
        if target != self.target || chosen.identifier != providerIdentifier { cache = [:]; order = [] }
        self.target = target
        provider = chosen
        providerIdentifier = chosen.identifier
        generation += 1
        let mine = generation
        if Self.stubForced { state = .stub; return }
        state = .checking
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
            do { result = try await provider.translate(text) }
            catch {
                if Self.stubAllowed { state = .stub; result = Self.stub(text) } else { state = .unavailable }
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
