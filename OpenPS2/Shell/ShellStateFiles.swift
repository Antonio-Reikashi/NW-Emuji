// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

struct ShellStateFiles: Sendable {
    static let numbers = 1...999_999

    let folder: URL
    let prefix: String
    let suffix: String
    var digits = 1
    var resumeName: String?

    init?(first: String, ending: String, digits: Int = 1) {
        let name = (first as NSString).lastPathComponent
        guard name.hasSuffix(ending) else { return nil }
        self.init(folder: URL(fileURLWithPath: first).deletingLastPathComponent(), prefix: String(name.dropLast(ending.count)),
                  suffix: String(ending.drop { $0.isNumber }), digits: digits)
    }
    init(folder: URL, prefix: String, suffix: String, digits: Int = 1, resumeName: String? = nil) {
        self.folder = folder; self.prefix = prefix; self.suffix = suffix; self.digits = digits; self.resumeName = resumeName
    }

    func name(_ number: Int) -> String {
        if number == 0, let resumeName { return resumeName }
        let text = String(number)
        return prefix + String(repeating: "0", count: max(0, digits - text.count)) + text + suffix
    }
    func url(_ number: Int) -> URL { folder.appendingPathComponent(name(number)) }

    func number(_ name: String) -> Int? {
        if let resumeName, name == resumeName { return 0 }
        guard name.hasPrefix(prefix), name.hasSuffix(suffix), name.count > prefix.count + suffix.count,
              let number = Int(name.dropFirst(prefix.count).dropLast(suffix.count)),
              number == 0 ? resumeName == nil : Self.numbers.contains(number), self.name(number) == name else { return nil }
        return number
    }

    func scan(recordSuffix: String) -> (saved: [Int], pending: [Int]) {
        let names = (try? FileManager.default.contentsOfDirectory(atPath: folder.path)) ?? []
        let saved = Set(names.compactMap(number))
        let recorded = names.compactMap { $0.hasSuffix(recordSuffix) ? number(String($0.dropLast(recordSuffix.count))) : nil }
        return (saved.sorted(), recorded.filter { !saved.contains($0) }.sorted())
    }
    var saved: [Int] { scan(recordSuffix: ".").saved }

    static func next(after used: [Int]) -> Int? {
        let highest = used.max() ?? 0
        if highest < numbers.upperBound { return max(highest, 0) + 1 }
        let taken = Set(used)
        return numbers.first { !taken.contains($0) }
    }
}

enum ShellStateRoom {
    static let reserve: Int64 = 500 << 20

    static func needed(largest: Int64, usual: Int64) -> Int64 { (largest > 0 ? largest + largest / 4 : usual) + reserve }
    static func free(_ folder: URL) -> Int64? {
        var place = folder
        while !FileManager.default.fileExists(atPath: place.path), place.pathComponents.count > 1 { place.deleteLastPathComponent() }
        let values = try? place.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey, .volumeAvailableCapacityKey])
        if let important = values?.volumeAvailableCapacityForImportantUsage, important > 0 { return important }
        return values?.volumeAvailableCapacity.map(Int64.init)
    }
    static func missing(_ folder: URL, largest: Int64, usual: Int64) -> Int64? {
        let needed = needed(largest: largest, usual: usual)
        guard let free = free(folder), free < needed else { return nil }
        return needed
    }
}
