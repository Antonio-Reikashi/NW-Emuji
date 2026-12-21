// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CoreFoundation
import Foundation

struct ShellGameConventions: Sendable {
    struct Entry: Sendable, Equatable {
        var surface: String
        var it: String?
        var en: String?
        var category: String?
    }

    let entries: [Entry]

    static let empty = ShellGameConventions(entries: [])

    static var defaultURL: URL? {
        FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask).first?
            .appendingPathComponent("NWTranslation/game-conventions-v1.json")
    }

    static func load(scope: String?, from url: URL? = defaultURL) -> ShellGameConventions {
        guard let scope = scope.map(normalizedScope), let url, let data = try? Data(contentsOf: url) else { return .empty }
        return parse(data, scope: scope)
    }

    static func parse(_ data: Data, scope: String) -> ShellGameConventions {
        guard let root = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
              root["format"] as? String == "nihongo-wayfinder-game-conventions", (root["version"] as? Int ?? 0) == 1,
              let profiles = root["profiles"] as? [[String: Any]] else { return .empty }
        let wanted = normalizedScope(scope)
        var entries: [Entry] = []
        for profile in profiles {
            let scopes = (profile["scopes"] as? [String] ?? []).map(normalizedScope)
            guard scopes.contains(wanted) else { continue }
            for raw in profile["entries"] as? [[String: Any]] ?? [] {
                guard let surface = raw["surface"] as? String, !surface.isEmpty else { continue }
                if let status = raw["status"] as? String, status != "ready" { continue }
                let name = raw["name"] as? [String: Any]
                entries.append(Entry(surface: surface, it: (name?["it"] as? String).flatMap(nonEmpty),
                                     en: (name?["en"] as? String).flatMap(nonEmpty), category: raw["category"] as? String))
            }
        }
        entries.sort { $0.surface.count > $1.surface.count }
        return ShellGameConventions(entries: entries)
    }

    static func normalizedScope(_ scope: String) -> String {
        scope.lowercased().filter { $0 != "-" && $0 != " " && $0 != "_" }
    }

    func entry(_ surface: String) -> Entry? { entries.first { $0.surface == surface } }

    func name(_ surface: String, language: String) -> String? {
        guard let entry = entry(surface) else { return nil }
        return language.hasPrefix("it") ? (entry.it ?? entry.en) : (entry.en ?? entry.it)
    }

    private static func nonEmpty(_ s: String) -> String? {
        let t = s.trimmingCharacters(in: .whitespaces)
        return t.isEmpty ? nil : t
    }
}

enum ShellNameForms {
    static func looksLikeName(_ text: String) -> Bool {
        let scalars = text.unicodeScalars
        guard scalars.count >= 2, scalars.count <= 16 else { return false }
        return scalars.allSatisfy { (0x30A1...0x30FA).contains($0.value) || $0 == "ー" || $0 == "・" || $0 == "＝" || $0 == "=" }
    }

    static func romanized(_ text: String) -> String {
        let latin = NSMutableString(string: text)
        CFStringTransform(latin, nil, kCFStringTransformToLatin, false)
        CFStringTransform(latin, nil, kCFStringTransformStripCombiningMarks, false)
        let cleaned = (latin as String).replacingOccurrences(of: "'", with: "").replacingOccurrences(of: "・", with: " ")
            .replacingOccurrences(of: "＝", with: "-").replacingOccurrences(of: "~", with: "")
        return cleaned.split(separator: " ").map { $0.prefix(1).uppercased() + $0.dropFirst() }.joined(separator: " ")
    }

    private static let articles: Set<String> = ["a", "an", "the", "un", "uno", "una", "il", "lo", "la", "i", "gli", "le", "l", "el", "los",
                                                "las", "o", "os", "as", "um", "uma", "der", "die", "das", "ein", "eine", "les", "une", "des"]

    static func cleanedName(_ translated: String) -> String? {
        var text = translated.trimmingCharacters(in: .whitespacesAndNewlines.union(CharacterSet(charactersIn: ".。!！?？…")))
        if let apostrophe = text.firstIndex(where: { $0 == "'" || $0 == "’" }), articles.contains(String(text[..<apostrophe]).lowercased()) {
            text = String(text[text.index(after: apostrophe)...])
        }
        var words = text.split(separator: " ").map(String.init)
        if words.count > 1, articles.contains(words[0].lowercased()) { words.removeFirst() }
        guard !words.isEmpty, words.count <= 3, !text.contains(where: { ",;:、。".contains($0) }) else { return nil }
        return words.map { $0.prefix(1).uppercased() + $0.dropFirst() }.joined(separator: " ")
    }

    static func plainSpoken(_ text: String) -> String {
        var out = text
        for (spoken, plain) in [("じゃねーか", "じゃないか"), ("じゃねえか", "じゃないか"), ("ありゃあ", "あれは"), ("っていやあ", "といえば")] {
            out = out.replacingOccurrences(of: spoken, with: plain)
        }
        if let pattern = try? NSRegularExpression(pattern: "([あかさたなまらわがざだばぱ])ね[えー]") {
            out = pattern.stringByReplacingMatches(in: out, range: NSRange(out.startIndex..., in: out), withTemplate: "$1ない")
        }
        return out
    }

    static func withNames(_ text: String, forms: [String: String]) -> String {
        guard !forms.isEmpty else { return text }
        var out = text
        for surface in forms.keys.sorted(by: { $0.count > $1.count }) where out.contains(surface) {
            guard let form = forms[surface] else { continue }
            out = out.replacingOccurrences(of: surface, with: " \(form) ")
        }
        return out.replacingOccurrences(of: "  ", with: " ").trimmingCharacters(in: .whitespaces)
    }

    private static func key(_ game: String) -> String { "nw.livetext.names.\(game)" }

    static func stored(game: String) -> [String: String] {
        UserDefaults.standard.dictionary(forKey: key(game)) as? [String: String] ?? [:]
    }

    static func store(_ forms: [String: String], game: String) {
        UserDefaults.standard.set(forms, forKey: key(game))
    }
}
