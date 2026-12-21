// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

struct ShellSaveCopies: Sendable {
    static let limit = 3

    struct Game: Codable, Equatable, Sendable {
        var key: String
        var console: String
        var id: String
        var title: String
    }
    struct Copy: Identifiable, Sendable {
        let game: Game
        let name: String
        let date: Date
        let bytes: UInt64
        var id: String { game.key + "/" + name }
    }
    private struct Info: Codable { var game: Game; var date: Date; var bytes: UInt64 }
    private static let infoName = "copy.json", partsName = "parts"

    let root: URL
    init(vault: URL) { root = vault.appendingPathComponent("copies", isDirectory: true) }
    private var fm: FileManager { .default }
    private func folder(_ key: String) -> URL { root.appendingPathComponent(key, isDirectory: true) }

    private static func size(_ url: URL) -> UInt64 {
        let keys: Set<URLResourceKey> = [.isRegularFileKey, .fileSizeKey]
        func one(_ file: URL) -> UInt64 {
            guard let values = try? file.resourceValues(forKeys: keys), values.isRegularFile == true else { return 0 }
            return UInt64(values.fileSize ?? 0)
        }
        guard let all = FileManager.default.enumerator(at: url, includingPropertiesForKeys: Array(keys)) else { return one(url) }
        return all.reduce(one(url)) { $0 + (($1 as? URL).map(one) ?? 0) }
    }

    @discardableResult
    func make(_ game: Game, parts: [String: URL], at date: Date = Date()) throws -> Bool {
        let present = parts.filter { fm.fileExists(atPath: $0.value.path) }
        guard !present.isEmpty else { return false }
        let home = folder(game.key)
        try fm.createDirectory(at: home, withIntermediateDirectories: true)
        let started = home.appendingPathComponent(".new", isDirectory: true)
        try? fm.removeItem(at: started)
        defer { try? fm.removeItem(at: started) }
        let files = started.appendingPathComponent(Self.partsName, isDirectory: true)
        try fm.createDirectory(at: files, withIntermediateDirectories: true)
        for (name, url) in present { try fm.copyItem(at: url, to: files.appendingPathComponent(name)) }
        let info = Info(game: game, date: date, bytes: Self.size(files))
        try JSONEncoder().encode(info).write(to: started.appendingPathComponent(Self.infoName), options: .atomic)

        let format = ISO8601DateFormatter(); format.formatOptions = [.withFullDate, .withTime, .withTimeZone]
        let stamp = format.string(from: date)
        var name = stamp, number = 2
        while fm.fileExists(atPath: home.appendingPathComponent(name).path) { name = stamp + "-\(number)"; number += 1 }
        try fm.moveItem(at: started, to: home.appendingPathComponent(name, isDirectory: true))
        for old in list(game.key).dropFirst(Self.limit) { try? fm.removeItem(at: home.appendingPathComponent(old.name)) }
        return true
    }

    func list(_ key: String) -> [Copy] {
        ((try? fm.contentsOfDirectory(atPath: folder(key).path)) ?? []).filter { !$0.hasPrefix(".") }.compactMap { name in
            guard let data = try? Data(contentsOf: folder(key).appendingPathComponent(name).appendingPathComponent(Self.infoName)),
                  let info = try? JSONDecoder().decode(Info.self, from: data), info.game.key == key else { return nil }
            return Copy(game: info.game, name: name, date: info.date, bytes: info.bytes)
        }.sorted { ($0.date, $0.name) > ($1.date, $1.name) }
    }
    func all() -> [Copy] {
        ((try? fm.contentsOfDirectory(atPath: root.path)) ?? []).filter { !$0.hasPrefix(".") }.flatMap(list)
            .sorted { ($0.game.title, $1.date) < ($1.game.title, $0.date) }
    }

    func restore(_ copy: Copy, to places: [String: URL]) throws {
        let staged = folder(copy.game.key).appendingPathComponent(".back", isDirectory: true)
        try? fm.removeItem(at: staged)
        defer { try? fm.removeItem(at: staged) }
        try fm.copyItem(at: folder(copy.game.key).appendingPathComponent(copy.name).appendingPathComponent(Self.partsName), to: staged)
        let names = try fm.contentsOfDirectory(atPath: staged.path)
        guard !names.isEmpty, names.allSatisfy({ places[$0] != nil }) else { throw CocoaError(.fileNoSuchFile) }
        try make(copy.game, parts: places)
        for (name, target) in places {
            let source = staged.appendingPathComponent(name)
            let exists = fm.fileExists(atPath: target.path)
            if !names.contains(name) {
                if exists { try fm.removeItem(at: target) }
            } else if exists {
                _ = try fm.replaceItemAt(target, withItemAt: source)
            } else {
                try fm.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
                try fm.moveItem(at: source, to: target)
            }
        }
    }
}
