// SPDX-License-Identifier: GPL-3.0-or-later
import CryptoKit
import Foundation

enum NWPS1Disc {
    static let maxBytes = 100 * 60 * 75 * 2352
    struct Track {
        let number: Int
        let audio: Bool
        let part: Int
        var index0: Int?
        var index1: Int?
    }
    struct Cue {
        let names: [String]
        let tracks: [Track]
    }
    struct Prepared {
        let folder: URL
        let id: String
        let bytes: Int
    }
    static let invalid = "Il disco PlayStation o il file CUE non è leggibile."

    static func parseCue(_ url: URL) throws -> Cue {
        let byteCount = try url.resourceValues(forKeys: [.fileSizeKey]).fileSize ?? 0
        guard (1...65536).contains(byteCount) else { throw LibraryFailure(invalid) }
        let bytes = try Data(contentsOf: url)
        guard let input = String(data: bytes, encoding: .utf8) ?? String(data: bytes, encoding: .isoLatin1) else {
            throw LibraryFailure(invalid)
        }
        let pattern = try NSRegularExpression(pattern: #"^FILE\s+(?:"([^"]+)"|(\S+))\s+BINARY$"#, options: .caseInsensitive)
        var names: [String] = []
        var tracks: [Track] = []
        for raw in input.replacingOccurrences(of: "\u{feff}", with: "").split(whereSeparator: \.isNewline) {
            let line = raw.trimmingCharacters(in: .whitespaces)
            let fields = line.uppercased().split(whereSeparator: \.isWhitespace)
            switch fields.first {
            case "FILE":
                guard let match = pattern.firstMatch(in: line, range: NSRange(line.startIndex..., in: line)),
                      let range = Range(match.range(at: 1), in: line) ?? Range(match.range(at: 2), in: line) else {
                    throw LibraryFailure(invalid)
                }
                let name = String(line[range])
                guard names.count < 99, !name.contains("/"), !name.contains("\\"), !name.contains(":"),
                      name != ".", name != "..", !names.contains(where: { $0.caseInsensitiveCompare(name) == .orderedSame }) else {
                    throw LibraryFailure(invalid)
                }
                names.append(name)
            case "TRACK":
                guard !names.isEmpty, fields.count == 3, let number = Int(fields[1]), (1...99).contains(number),
                      number > (tracks.last?.number ?? 0), ["AUDIO", "MODE1/2352", "MODE2/2352"].contains(fields[2]) else {
                    throw LibraryFailure(invalid)
                }
                tracks.append(Track(number: number, audio: fields[2] == "AUDIO", part: names.count - 1))
            case "INDEX":
                guard let last = tracks.indices.last, tracks[last].part == names.count - 1, fields.count == 3,
                      fields[1] == "00" || fields[1] == "01" else { throw LibraryFailure(invalid) }
                let time = fields[2].split(separator: ":").compactMap { Int($0) }
                guard time.count == 3, (0...99).contains(time[0]), (0...59).contains(time[1]),
                      (0...74).contains(time[2]) else { throw LibraryFailure(invalid) }
                let lba = (time[0] * 60 + time[1]) * 75 + time[2]
                if fields[1] == "00" { tracks[last].index0 = lba } else { tracks[last].index1 = lba }
            case "PREGAP", "POSTGAP":
                throw LibraryFailure("Il file CUE contiene un intervallo senza dati. Usa un CUE con gli intervalli inclusi nei BIN.")
            default:
                break
            }
        }
        guard !tracks.isEmpty, tracks.first?.audio == false,
              tracks.allSatisfy({ $0.index1 != nil }), Set(tracks.map(\.part)).count == names.count else {
            throw LibraryFailure(invalid)
        }
        return Cue(names: names, tracks: tracks)
    }

    static func parts(for cueURL: URL, in selection: [URL]) throws -> [URL] {
        let scoped = cueURL.startAccessingSecurityScopedResource()
        defer { if scoped { cueURL.stopAccessingSecurityScopedResource() } }
        return try parseCue(cueURL).names.map { name in
            let matches = selection.filter {
                $0.deletingLastPathComponent().standardizedFileURL == cueURL.deletingLastPathComponent().standardizedFileURL
                && $0.lastPathComponent.caseInsensitiveCompare(name) == .orderedSame
            }
            guard matches.count == 1, let match = matches.first else {
                throw LibraryFailure(String(format: NSLocalizedString("Seleziona insieme il CUE e il file «%@».", comment: ""), name))
            }
            return match
        }
    }

    static func looksLikeRawDisc(_ url: URL) -> Bool {
        guard url.pathExtension.lowercased() == "bin" else { return false }
        let scoped = url.startAccessingSecurityScopedResource()
        defer { if scoped { url.stopAccessingSecurityScopedResource() } }
        return (try? checkVolume(url, sector: 2352)) != nil
    }

    private static func checkVolume(_ url: URL, sector: Int) throws {
        let input = try FileHandle(forReadingFrom: url)
        defer { try? input.close() }
        for start in sector == 2048 ? [0] : [16, 24] {
            try input.seek(toOffset: UInt64(16 * sector + start + 1))
            if try input.read(upToCount: 5) == Data("CD001".utf8) { return }
        }
        throw LibraryFailure("Il file non contiene un disco PlayStation leggibile.")
    }

    static func prepare(_ entry: URL, parts: [URL], parent: URL) throws -> Prepared {
        let input = Array(Set([entry] + parts))
        let scoped = input.filter { $0.startAccessingSecurityScopedResource() }
        defer { scoped.forEach { $0.stopAccessingSecurityScopedResource() } }
        let fm = FileManager.default
        let cue = entry.pathExtension.lowercased() == "cue" ? try parseCue(entry) : nil
        let sector = entry.pathExtension.lowercased() == "iso" ? 2048 : 2352
        let sizes = try parts.map { part in
            let info = try part.resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey, .fileSizeKey])
            guard info.isRegularFile == true, info.isSymbolicLink != true, let size = info.fileSize,
                  size > 0, size % sector == 0 else { throw LibraryFailure(invalid) }
            return size
        }
        let bytes = sizes.reduce(0, +)
        guard bytes > 0, bytes <= maxBytes else { throw LibraryFailure("Il disco supera la capacità massima di un CD (99 minuti, circa 1 GB).") }
        guard let first = parts.first else { throw LibraryFailure(invalid) }
        try checkVolume(first, sector: sector)
        var layout = "\(sector) \(parts.count) \(cue?.tracks.count ?? 0)\n"
        if let cue {
            guard cue.names.count == parts.count else { throw LibraryFailure(invalid) }
            let starts = sizes.dropLast().reduce(into: [0]) { $0.append($0.last! + $1 / sector) }
            var previous = -1
            for track in cue.tracks {
                guard let index1 = track.index1 else { throw LibraryFailure(invalid) }
                let index0 = track.index0 ?? index1
                guard index0 <= index1, index1 < sizes[track.part] / sector,
                      starts[track.part] + index0 > previous,
                      previous != -1 || index1 == 0 else { throw LibraryFailure(invalid) }
                previous = starts[track.part] + index1
                layout += "\(track.number) \(track.audio ? 1 : 0) \(starts[track.part] + index0) \(previous)\n"
            }
        }
        let folder = parent.appendingPathComponent(".ps1-" + UUID().uuidString, isDirectory: true)
        try fm.createDirectory(at: folder, withIntermediateDirectories: false)
        do {
            let layoutData = Data(layout.utf8)
            var digest = SHA256()
            digest.update(data: Data("nwf-ps1-disc-v1\n".utf8))
            digest.update(data: layoutData)
            for (index, part) in parts.enumerated() {
                let target = folder.appendingPathComponent("part\(index)")
                try fm.copyItem(at: part, to: target)
                let file = try FileHandle(forReadingFrom: target)
                defer { try? file.close() }
                var count = 0
                while let data = try file.read(upToCount: 2 * 1024 * 1024), !data.isEmpty {
                    count += data.count
                    digest.update(data: data)
                }
                guard count == sizes[index] else { throw LibraryFailure(invalid) }
            }
            try layoutData.write(to: folder.appendingPathComponent("layout.txt"), options: .atomic)
            let id = digest.finalize().map { String(format: "%02x", $0) }.joined()
            return Prepared(folder: folder, id: id, bytes: bytes)
        } catch {
            try? fm.removeItem(at: folder)
            throw error
        }
    }

    static func storedBytes(_ folder: URL) -> Int? {
        let fm = FileManager.default
#if NW_EMUJI_RETRO
        if fm.fileExists(atPath: folder.appendingPathComponent("disc.chd").path)
            || fm.fileExists(atPath: folder.appendingPathComponent(NWPS1Set.fileName).path) {
            let bytes = NWPS1DiscBytes(folder.path)
            return bytes > 0 ? Int(bytes) : nil
        }
#endif
        let manifest = folder.appendingPathComponent("layout.txt")
        guard let data = try? String(contentsOf: manifest, encoding: .utf8),
              let first = data.split(separator: "\n").first else { return nil }
        let fields = first.split(separator: " ").compactMap { Int($0) }
        guard fields.count == 3, (1...99).contains(fields[1]) else { return nil }
        var bytes = 0
        for index in 0..<fields[1] {
            guard let values = try? folder.appendingPathComponent("part\(index)")
                .resourceValues(forKeys: [.isRegularFileKey, .isSymbolicLinkKey, .fileSizeKey]),
                  values.isRegularFile == true, values.isSymbolicLink != true,
                  let size = values.fileSize, size > 0, size <= maxBytes - bytes else { return nil }
            bytes += size
        }
        return fm.fileExists(atPath: manifest.path) ? bytes : nil
    }
}
