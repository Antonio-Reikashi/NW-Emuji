// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EMUJI_RETRO
import CryptoKit
import Foundation

enum NWComputerSet {
    static let list = "disks.m3u"
    static let most = 32

    struct Prepared: Sendable {
        let folder: URL
        let id: String
        let bytes: Int
        let count: Int
    }

    static func size(_ url: URL) -> Int? {
        guard let values = try? url.resourceValues(forKeys: [.isRegularFileKey, .fileSizeKey]), values.isRegularFile == true else { return nil }
        return values.fileSize
    }

    static func prepare(_ files: [URL], parent: URL) throws -> Prepared {
        guard (1...most).contains(files.count) else { throw LibraryFailure("Un gioco può avere al massimo %lld dischi.", Int64(most)) }
        let fm = FileManager.default
        let folder = parent.appendingPathComponent(".computer-" + UUID().uuidString, isDirectory: true)
        try fm.createDirectory(at: folder, withIntermediateDirectories: true)
        do {
            var names: [String] = [], total = 0
            for file in files {
                let ext = file.pathExtension.lowercased()
                guard let bytes = size(file), bytes > 0, UInt64(bytes) <= ShellComputerProbe.largest(ext) else { throw LibraryFailure("«%@» è vuoto o troppo grande.", file.lastPathComponent) }
                let name = unique(clean(file.deletingPathExtension().lastPathComponent), ext, names)
                try fm.copyItem(at: file, to: folder.appendingPathComponent(name))
                names.append(name)
                total += bytes
            }
            guard let id = identity(folder.appendingPathComponent(names[0])) else { throw LibraryFailure("«%@» non è leggibile.", files[0].lastPathComponent) }
            try Data((names.joined(separator: "\n") + "\n").utf8).write(to: folder.appendingPathComponent(list), options: .atomic)
            return Prepared(folder: folder, id: id, bytes: total, count: names.count)
        } catch {
            try? fm.removeItem(at: folder)
            throw error
        }
    }

    static func identity(_ url: URL) -> String? {
        guard let handle = try? FileHandle(forReadingFrom: url) else { return nil }
        defer { try? handle.close() }
        var hash = SHA256()
        while let part = try? handle.read(upToCount: 4 << 20), !part.isEmpty { hash.update(data: part) }
        return hash.finalize().map { String(format: "%02x", $0) }.joined()
    }

    static func disks(_ folder: URL) -> [URL] {
        guard let text = try? String(contentsOf: folder.appendingPathComponent(list), encoding: .utf8) else { return [] }
        let names = text.split(separator: "\n").map(String.init).filter { !$0.isEmpty && !$0.contains("/") && $0 != ".." && $0 != "." }
        return names.prefix(most).map { folder.appendingPathComponent($0) }
    }

    static func media(_ folder: URL) -> URL? {
        let disks = disks(folder)
        return disks.count > 1 ? folder.appendingPathComponent(list) : disks.first
    }

    static func bytes(_ folder: URL) -> Int? {
        let disks = disks(folder), sizes = disks.compactMap(size)
        return disks.isEmpty || sizes.count != disks.count ? nil : sizes.reduce(0, +)
    }

    static func same(_ a: URL, _ b: URL) -> Bool {
        let first = disks(a), second = disks(b)
        guard !first.isEmpty, first.map(\.lastPathComponent) == second.map(\.lastPathComponent) else { return false }
        return zip(first, second).allSatisfy { identity($0) != nil && identity($0) == identity($1) }
    }

    static func alternatives(_ folder: URL) -> [GameSystem] {
        let disks = disks(folder)
        guard !disks.isEmpty else { return [] }
        return GameSystem.computers.filter { system in disks.allSatisfy { ShellComputerProbe.fits($0.pathExtension, system.rawValue) } }
    }

    static func clean(_ name: String) -> String {
        let text = name.components(separatedBy: CharacterSet(charactersIn: "/:\\|\0").union(.newlines).union(.controlCharacters)).joined(separator: "-")
            .trimmingCharacters(in: .whitespaces)
        return text.isEmpty || text.hasPrefix(".") || text.hasPrefix("#") ? "disk" : String(text.prefix(100))
    }

    private static func unique(_ stem: String, _ ext: String, _ used: [String]) -> String {
        for number in 1...most {
            let name = (number == 1 ? stem : "\(stem) \(number)") + "." + ext
            if !used.contains(where: { $0.caseInsensitiveCompare(name) == .orderedSame }) { return name }
        }
        return UUID().uuidString + "." + ext
    }
}
#endif
