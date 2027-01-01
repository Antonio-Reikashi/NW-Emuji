// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EMUJI_RETRO
import CryptoKit
import Foundation

enum NWPS1Pack {
    struct Layout {
        let text: String
        let sector: Int
        let parts: Int
        let tracks: [(Int, Bool, Int, Int)]

        init?(_ text: String) {
            let lines = text.split(separator: "\n").map { $0.split(separator: " ").compactMap { Int($0) } }
            guard let head = lines.first, head.count == 3, [2048, 2352].contains(head[0]), (0...99).contains(head[1]),
                  lines.count - 1 >= head[2] else { return nil }
            let tracks = lines.dropFirst().prefix(head[2]).compactMap { $0.count == 4 ? ($0[0], $0[1] == 1, $0[2], $0[3]) : nil }
            guard tracks.count == head[2] else { return nil }
            self.text = text
            sector = head[0]
            parts = head[1]
            self.tracks = tracks
        }
    }

    static func layout(_ folder: URL) -> Layout? {
        (try? String(contentsOf: folder.appendingPathComponent("layout.txt"), encoding: .utf8)).flatMap(Layout.init)
    }

    struct Window: Sendable {
        var offset: UInt64 = 0
        var size: UInt64 = 0
        static let whole = Window()
    }

    nonisolated static func layout(of disc: OpaquePointer) -> String {
        let sector = Int(NWPS1ChdSectorBytes(disc))
        var lines: [String] = []
        for index in 0..<NWPS1ChdTrackCount(disc) {
            var track = NWPS1ChdTrack()
            guard NWPS1ChdTrackAt(disc, index, &track) == 0 else { break }
            lines.append("\(track.number) \(track.audio) \(track.firstSector) \(track.firstSector + UInt64(track.pregap))")
        }
        if sector == 2048 && lines.count == 1 { lines = [] }
        return "\(sector) 1 \(lines.count)\n" + lines.map { $0 + "\n" }.joined()
    }

    nonisolated static func identity(_ chd: URL, layout: String, window: Window = .whole) -> String? {
        guard let disc = NWPS1ChdOpenAt(chd.path, window.offset, window.size) else { return nil }
        defer { NWPS1ChdClose(disc) }
        var digest = SHA256()
        digest.update(data: Data("nwf-ps1-disc-v1\n".utf8))
        digest.update(data: Data(layout.utf8))
        let sector = Int(NWPS1ChdSectorBytes(disc)), total = NWPS1ChdSectors(disc)
        var buffer = [UInt8](repeating: 0, count: sector * 256)
        var first: UInt64 = 0
        while first < total {
            let count = UInt32(min(UInt64(256), total - first))
            guard NWPS1ChdRead(disc, first, count, &buffer) == 0 else { return nil }
            digest.update(data: Data(buffer[0..<(Int(count) * sector)]))
            first += UInt64(count)
        }
        return digest.finalize().map { String(format: "%02x", $0) }.joined()
    }

    nonisolated static func note(_ chd: URL, window: Window = .whole) -> (id: String, sizes: [Int], layout: String)? {
        var text = [CChar](repeating: 0, count: 8192)
        guard NWPS1ChdNoteAt(chd.path, window.offset, window.size, &text, UInt32(text.count)) > 0 else { return nil }
        let lines = String(cString: text).components(separatedBy: "\n")
        guard lines.count > 3, lines[0] == "NW-Emuji disc 1", lines[1].hasPrefix("id="), lines[2].hasPrefix("parts=") else { return nil }
        let id = String(lines[1].dropFirst(3))
        let sizes = lines[2].dropFirst(6).split(separator: ",").compactMap { Int($0) }
        let layout = lines.dropFirst(3).joined(separator: "\n")
        guard id.count == 64, !sizes.isEmpty, Layout(layout) != nil else { return nil }
        return (id, sizes, layout)
    }

    nonisolated static func pack(_ folder: URL, id: String, to target: URL, progress: NWRetroPack.Progress? = nil) -> Bool {
        guard let layout = layout(folder) else { return false }
        let parts = (0..<layout.parts).map { folder.appendingPathComponent("part\($0)") }
        let sizes = parts.compactMap { try? $0.resourceValues(forKeys: [.fileSizeKey]).fileSize }
        guard sizes.count == parts.count, !sizes.isEmpty else { return false }
        let total = sizes.reduce(0, +) / layout.sector
        var tracks: [NWCCDTrack] = []
        if layout.tracks.isEmpty {
            tracks.append(NWCCDTrack(number: 1, audio: 0, sectors: UInt32(total), pregap: 0))
        } else {
            for (index, track) in layout.tracks.enumerated() {
                let start = index == 0 ? 0 : track.2
                let end = index + 1 < layout.tracks.count ? layout.tracks[index + 1].2 : total
                tracks.append(NWCCDTrack(number: UInt32(track.0), audio: track.1 ? 1 : 0, sectors: UInt32(end - start),
                                         pregap: UInt32(index == 0 ? 0 : track.3 - track.2)))
            }
        }
        let note = "NW-Emuji disc 1\nid=\(id)\nparts=" + sizes.map(String.init).joined(separator: ",") + "\n" + layout.text
        var options = NWCOptions(level: 19, threads: 4, qosClass: Int32(QOS_CLASS_UTILITY.rawValue), blockBytes: 0)
        var result = NWCResult()
        let paths = parts.map { strdup($0.path) }
        defer { paths.forEach { free($0) } }
        let status = withExtendedLifetime(progress) {
            paths.map { UnsafePointer($0) }.withUnsafeBufferPointer { pointers in
                NWCCompressCDCHD(pointers.baseAddress, UInt32(parts.count), UInt32(layout.sector), tracks, UInt32(tracks.count),
                                 note, target.path, &options, progress == nil ? nil : NWRetroPack.Progress.callback,
                                 progress.map { Unmanaged.passUnretained($0).toOpaque() }, &result)
            }
        }
        return status == NWC_OK.rawValue && identity(target, layout: layout.text) == id
    }

    nonisolated static func unpack(_ chd: URL, into folder: URL, id: String, progress: NWRetroPack.Progress? = nil) -> [URL]? {
        guard let note = note(chd), note.id == id, let layout = Layout(note.layout), let disc = NWPS1ChdOpen(chd.path) else { return nil }
        defer { NWPS1ChdClose(disc) }
        let sector = Int(NWPS1ChdSectorBytes(disc))
        guard sector == layout.sector, note.sizes.reduce(0, +) == Int(NWPS1ChdSectors(disc)) * sector else { return nil }
        var digest = SHA256()
        digest.update(data: Data("nwf-ps1-disc-v1\n".utf8))
        digest.update(data: Data(layout.text.utf8))
        var written: [URL] = []
        var first: UInt64 = 0
        var buffer = [UInt8](repeating: 0, count: sector * 256)
        let total = UInt64(note.sizes.reduce(0, +))
        for size in note.sizes {
            let file = folder.appendingPathComponent(".part-" + UUID().uuidString)
            guard FileManager.default.createFile(atPath: file.path, contents: nil), let handle = try? FileHandle(forWritingTo: file) else { break }
            written.append(file)
            var left = size / sector
            while left > 0 {
                let count = min(256, left)
                guard NWPS1ChdRead(disc, first, UInt32(count), &buffer) == 0 else { try? handle.close(); return cleanup(written) }
                let data = Data(buffer[0..<(count * sector)])
                digest.update(data: data)
                do { try handle.write(contentsOf: data) } catch { try? handle.close(); return cleanup(written) }
                first += UInt64(count)
                left -= count
                if let progress, !progress.step(first * UInt64(sector), total) { try? handle.close(); return cleanup(written) }
            }
            do { try handle.synchronize(); try handle.close() } catch { return cleanup(written) }
        }
        guard written.count == note.sizes.count, digest.finalize().map({ String(format: "%02x", $0) }).joined() == id else { return cleanup(written) }
        return written
    }

    private nonisolated static func cleanup(_ files: [URL]) -> [URL]? {
        files.forEach { try? FileManager.default.removeItem(at: $0) }
        return nil
    }
}
enum NWPS1Set {
    static let fileName = "discs.nwdiscs"
    static let comment = "NW-Emuji discs 1"

    struct Disc: Sendable {
        let number: Int
        let window: NWPS1Pack.Window
        let id: String
        let layout: String
        let bytes: Int
    }

    nonisolated static func discs(_ set: URL) -> [Disc]? {
        var found: [Disc] = []
        for number in 1...9 {
            var window = NWPS1Pack.Window()
            guard NWPS1SetDisc(set.path, UInt32(number), &window.offset, &window.size) == 0 else { break }
            guard let disc = NWPS1ChdOpenAt(set.path, window.offset, window.size) else { return nil }
            let bytes = Int(NWPS1ChdSectors(disc)) * Int(NWPS1ChdSectorBytes(disc))
            let note = NWPS1Pack.note(set, window: window)
            let layout = note?.layout ?? NWPS1Pack.layout(of: disc)
            NWPS1ChdClose(disc)
            guard bytes <= NWPS1Disc.maxBytes, let id = NWPS1Pack.identity(set, layout: layout, window: window),
                  note.map({ $0.id == id }) ?? true else { return nil }
            found.append(Disc(number: number, window: window, id: id, layout: layout, bytes: bytes))
        }
        return found.isEmpty ? nil : found
    }

    static func layoutName(_ number: Int) -> String { number == 1 ? "layout.txt" : "layout\(number).txt" }

    static func layouts(_ folder: URL) -> [URL] {
        let fm = FileManager.default
        guard fm.fileExists(atPath: folder.appendingPathComponent(fileName).path) else { return [folder.appendingPathComponent("layout.txt")] }
        return (1...9).map { folder.appendingPathComponent(layoutName($0)) }.prefix { fm.fileExists(atPath: $0.path) }
    }

    nonisolated static func write(_ discs: [URL], ids: [String], to target: URL) -> Bool {
        let paths = discs.map { strdup($0.path) }
        defer { paths.forEach { free($0) } }
        let status = paths.map { UnsafePointer($0) }.withUnsafeBufferPointer {
            NWPS1WriteSet($0.baseAddress, UInt32(discs.count), comment, target.path)
        }
        guard status == 0 else { return false }
        guard let written = self.discs(target), written.map(\.id) == ids else {
            try? FileManager.default.removeItem(at: target)
            return false
        }
        return true
    }
}
#endif
