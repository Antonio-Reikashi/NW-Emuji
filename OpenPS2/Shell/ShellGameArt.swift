// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Compression
import CoreGraphics
import Foundation
import ImageIO
import UniformTypeIdentifiers

struct NWGameArtExtract: Sendable {
    var icon: Data?
    var background: Data?
    var title: String?
    var discID: String? = nil
    var discVersion: String? = nil
    var isEmpty: Bool { icon == nil && background == nil && title == nil }
}

enum NWGameArtParser {
    static let pspExtensions: Set<String> = ["iso", "cso", "zso", "chd", "pbp"]
    static let n3dsExtensions: Set<String> = ["3ds", "cci", "cxi", "app", "3dsx", "zcci", "zcxi", "z3dsx"]

    static func extract(_ url: URL, languages: [String] = ["en", "ja"]) -> NWGameArtExtract? {
        guard let file = try? FileHandle(forReadingFrom: url) else { return nil }
        defer { try? file.close() }
        switch url.pathExtension.lowercased() {
        case "pbp": return pbp(file)
        case "iso": return psp(Plain(file: file))
        case "cso", "zso": return Compressed(file: file).flatMap { psp($0) }
        case "chd": return CompressedImage(path: url.path).flatMap { psp($0) }
        case "3ds", "cci": return ncsd(Plain(file: file), languages: languages)
        case "cxi", "app": return ncch(Plain(file: file), at: 0, languages: languages)
        case "3dsx": return threeDSX(Plain(file: file), languages: languages)
        case "zcci": return CompressedImage(path: url.path).flatMap { ncsd($0, languages: languages) }
        case "zcxi": return CompressedImage(path: url.path).flatMap { ncch($0, at: 0, languages: languages) }
        case "z3dsx": return CompressedImage(path: url.path).flatMap { threeDSX($0, languages: languages) }
        default: return nil
        }
    }

    static func read(_ file: FileHandle, _ offset: UInt64, _ count: Int) -> Data? {
        guard count > 0, count <= 64 << 20, (try? file.seek(toOffset: offset)) != nil,
              let data = try? file.read(upToCount: count), data.count == count else { return nil }
        return data
    }
    static func u16(_ d: Data, _ o: Int) -> UInt32 { UInt32(d[d.startIndex + o]) | UInt32(d[d.startIndex + o + 1]) << 8 }
    static func u32(_ d: Data, _ o: Int) -> UInt32 { u16(d, o) | u16(d, o + 2) << 16 }
    static func u64(_ d: Data, _ o: Int) -> UInt64 { UInt64(u32(d, o)) | UInt64(u32(d, o + 4)) << 32 }
    static func isPNG(_ d: Data?) -> Bool { d.map { $0.count > 8 && $0.prefix(4) == Data([0x89, 0x50, 0x4E, 0x47]) } ?? false }

    private static func pbp(_ file: FileHandle) -> NWGameArtExtract? {
        guard let header = read(file, 0, 0x28), header.prefix(4) == Data([0, 0x50, 0x42, 0x50]) else { return nil }
        let offsets = (0..<8).map { UInt64(u32(header, 8 + $0 * 4)) }
        func section(_ index: Int) -> Data? {
            let start = offsets[index], end = offsets[index + 1]
            guard end > start, end - start < 8 << 20 else { return nil }
            let data = read(file, start, Int(end - start))
            return isPNG(data) ? data : nil
        }
        var discID: String?, discVersion: String?
        if offsets[1] > offsets[0], offsets[1] - offsets[0] < 1 << 20, let sfo = read(file, offsets[0], Int(offsets[1] - offsets[0])) {
            let values = self.sfo(sfo); discID = values["DISC_ID"]; discVersion = values["DISC_VERSION"]
        }
        return NWGameArtExtract(icon: section(1), background: section(4) ?? section(3), discID: discID, discVersion: discVersion)
    }

    protocol Image { func read(_ offset: UInt64, _ count: Int) -> Data? }

    struct Plain: Image {
        let file: FileHandle
        func read(_ offset: UInt64, _ count: Int) -> Data? { NWGameArtParser.read(file, offset, count) }
    }

    struct Compressed: Image {
        let file: FileHandle
        let blockSize: Int, align: UInt32, total: UInt64, version: UInt8, lz4: Bool
        let index: [UInt32]

        init?(file: FileHandle) {
            guard let header = NWGameArtParser.read(file, 0, 0x18) else { return nil }
            let magic = header.prefix(4)
            guard magic == Data("CISO".utf8) || magic == Data("ZISO".utf8) else { return nil }
            self.file = file
            lz4 = magic == Data("ZISO".utf8)
            total = NWGameArtParser.u64(header, 8)
            blockSize = Int(NWGameArtParser.u32(header, 16))
            version = header[header.startIndex + 20]
            align = UInt32(header[header.startIndex + 21])
            guard blockSize >= 2048, blockSize <= 1 << 20, total > 0, total <= 1 << 40 else { return nil }
            let blocks = Int((total + UInt64(blockSize) - 1) / UInt64(blockSize))
            guard blocks < 4 << 20, let raw = NWGameArtParser.read(file, 0x18, (blocks + 1) * 4) else { return nil }
            index = (0...blocks).map { NWGameArtParser.u32(raw, $0 * 4) }
        }

        private func block(_ number: Int) -> Data? {
            guard number + 1 < index.count else { return nil }
            let entry = index[number], next = index[number + 1]
            let start = UInt64(entry & 0x7FFF_FFFF) << align, end = UInt64(next & 0x7FFF_FFFF) << align
            guard end > start, end - start <= UInt64(blockSize) * 2, let stored = NWGameArtParser.read(file, start, Int(end - start)) else { return nil }
            let flag = entry & 0x8000_0000 != 0
            let isStored = version >= 2 ? stored.count >= blockSize : flag
            if isStored { return stored.prefix(blockSize) }
            let algorithm = lz4 || (version >= 2 && flag) ? COMPRESSION_LZ4_RAW : COMPRESSION_ZLIB
            var out = Data(count: blockSize)
            let written = out.withUnsafeMutableBytes { dst in
                stored.withUnsafeBytes { src in
                    compression_decode_buffer(dst.bindMemory(to: UInt8.self).baseAddress!, blockSize,
                                              src.bindMemory(to: UInt8.self).baseAddress!, stored.count, nil, algorithm)
                }
            }
            return written > 0 ? out.prefix(written) : nil
        }

        func read(_ offset: UInt64, _ count: Int) -> Data? {
            guard count > 0, UInt64(count) <= total, offset <= total - UInt64(count) else { return nil }
            var out = Data(capacity: count)
            var position = offset
            while out.count < count {
                let number = Int(position / UInt64(blockSize)), inside = Int(position % UInt64(blockSize))
                guard let data = block(number), data.count > inside else { return nil }
                let take = min(count - out.count, data.count - inside)
                out.append(data[data.startIndex + inside ..< data.startIndex + inside + take])
                position += UInt64(take)
            }
            return out
        }
    }

    final class CompressedImage: Image {
        private let handle: OpaquePointer
        private let lock = NSLock()
        init?(path: String) {
            guard let handle = NWCImageOpen(path) else { return nil }
            self.handle = handle
        }
        deinit { NWCImageClose(handle) }
        func read(_ offset: UInt64, _ count: Int) -> Data? {
            guard count > 0, count <= 64 << 20, UInt64(count) <= NWCImageSize(handle), offset <= NWCImageSize(handle) - UInt64(count) else { return nil }
            var out = Data(count: count)
            lock.lock(); defer { lock.unlock() }
            let got = out.withUnsafeMutableBytes { NWCImageRead(handle, offset, $0.baseAddress, count) }
            return got == Int64(count) ? out : nil
        }
    }

    private struct Entry { let lba: UInt32; let size: UInt32; let directory: Bool }

    private static func directory(_ image: any Image, _ dir: Entry) -> [String: Entry] {
        guard dir.size <= 1 << 20, let data = image.read(UInt64(dir.lba) * 2048, Int(dir.size)) else { return [:] }
        var entries: [String: Entry] = [:]
        var p = 0
        while p < data.count {
            let length = Int(data[data.startIndex + p])
            if length == 0 { p = (p / 2048 + 1) * 2048; continue }
            guard p + length <= data.count, length >= 34 else { break }
            let nameLength = Int(data[data.startIndex + p + 32])
            if p + 33 + nameLength <= data.count {
                let name = String(decoding: data[data.startIndex + p + 33 ..< data.startIndex + p + 33 + nameLength], as: UTF8.self)
                    .split(separator: ";").first.map(String.init)?.uppercased() ?? ""
                entries[name] = Entry(lba: u32(data, p + 2), size: u32(data, p + 10), directory: data[data.startIndex + p + 25] & 2 != 0)
            }
            p += length
        }
        return entries
    }

    private static func psp(_ image: any Image) -> NWGameArtExtract? {
        guard let pvd = image.read(16 * 2048, 2048), pvd[pvd.startIndex + 1 ..< pvd.startIndex + 6] == Data("CD001".utf8) else { return nil }
        let root = Entry(lba: u32(pvd, 156 + 2), size: u32(pvd, 156 + 10), directory: true)
        guard let game = directory(image, root)["PSP_GAME"], game.directory else { return nil }
        let files = directory(image, game)
        func png(_ name: String) -> Data? {
            guard let entry = files[name], !entry.directory, entry.size > 8, entry.size < 8 << 20,
                  let data = image.read(UInt64(entry.lba) * 2048, Int(entry.size)), isPNG(data) else { return nil }
            return data
        }
        var discID: String?, discVersion: String?
        if let entry = files["PARAM.SFO"], entry.size < 1 << 16, let data = image.read(UInt64(entry.lba) * 2048, Int(entry.size)) {
            let values = sfo(data); discID = values["DISC_ID"]; discVersion = values["DISC_VERSION"]
        }
        let result = NWGameArtExtract(icon: png("ICON0.PNG"), background: png("PIC1.PNG") ?? png("PIC0.PNG"), discID: discID, discVersion: discVersion)
        return result.isEmpty && discID == nil ? nil : result
    }

    static func sfo(_ data: Data) -> [String: String] {
        guard data.count >= 20, u32(data, 0) == 0x4653_5000 else { return [:] }
        let keys = Int(u32(data, 8)), values = Int(u32(data, 12)), count = Int(u32(data, 16))
        guard count < 256, 20 + count * 16 <= data.count else { return [:] }
        var out: [String: String] = [:]
        for index in 0..<count {
            let entry = 20 + index * 16
            let keyStart = keys + Int(u16(data, entry)), format = u16(data, entry + 2), length = Int(u32(data, entry + 4)), offset = Int(u32(data, entry + 12))
            guard format == 0x0204, keyStart < data.count, values + offset + length <= data.count,
                  let keyEnd = data[(data.startIndex + keyStart)...].firstIndex(of: 0) else { continue }
            let key = String(decoding: data[(data.startIndex + keyStart)..<keyEnd], as: UTF8.self)
            let raw = data[(data.startIndex + values + offset)..<(data.startIndex + values + offset + length)]
            out[key] = String(decoding: raw.prefix { $0 != 0 }, as: UTF8.self)
        }
        return out
    }

    static func zipEntry(_ url: URL, named name: String, maxSize: Int = 8 << 20) -> Data? {
        guard let file = try? FileHandle(forReadingFrom: url) else { return nil }
        defer { try? file.close() }
        guard let end = try? file.seekToEnd(), end >= 22 else { return nil }
        let tailStart = end > 66_000 ? end - 66_000 : 0
        guard let tail = read(file, tailStart, Int(end - tailStart)) else { return nil }
        var eocd = -1
        var i = tail.count - 22
        while i >= 0 { if u32(tail, i) == 0x0605_4B50 { eocd = i; break }; i -= 1 }
        guard eocd >= 0 else { return nil }
        let entries = Int(u16(tail, eocd + 10)), cdSize = Int(u32(tail, eocd + 12)), cdOffset = UInt64(u32(tail, eocd + 16))
        guard cdSize < 1 << 20, let directory = read(file, cdOffset, cdSize) else { return nil }
        var p = 0
        for _ in 0..<entries {
            guard p + 46 <= directory.count, u32(directory, p) == 0x0201_4B50 else { return nil }
            let method = u16(directory, p + 10), compressed = Int(u32(directory, p + 20)), size = Int(u32(directory, p + 24))
            let nameLength = Int(u16(directory, p + 28)), extra = Int(u16(directory, p + 30)), comment = Int(u16(directory, p + 32))
            let local = UInt64(u32(directory, p + 42))
            guard p + 46 + nameLength <= directory.count else { return nil }
            let entryName = String(decoding: directory[(directory.startIndex + p + 46)..<(directory.startIndex + p + 46 + nameLength)], as: UTF8.self)
            if entryName == name {
                guard size > 0, size <= maxSize, compressed <= maxSize, let header = read(file, local, 30), u32(header, 0) == 0x0403_4B50 else { return nil }
                let start = local + 30 + UInt64(u16(header, 26)) + UInt64(u16(header, 28))
                guard let stored = read(file, start, compressed) else { return nil }
                if method == 0 { return stored }
                guard method == 8 else { return nil }
                var out = Data(count: size)
                let written = out.withUnsafeMutableBytes { dst in
                    stored.withUnsafeBytes { src in
                        compression_decode_buffer(dst.bindMemory(to: UInt8.self).baseAddress!, size, src.bindMemory(to: UInt8.self).baseAddress!, compressed, nil, COMPRESSION_ZLIB)
                    }
                }
                return written == size ? out : nil
            }
            p += 46 + nameLength + extra + comment
        }
        return nil
    }

    static func usableScreenshot(_ data: Data) -> Bool {
        guard let source = CGImageSourceCreateWithData(data as CFData, nil),
              let thumb = CGImageSourceCreateThumbnailAtIndex(source, 0, [kCGImageSourceCreateThumbnailFromImageAlways: true,
                                                                           kCGImageSourceThumbnailMaxPixelSize: 24] as CFDictionary) else { return false }
        let w = thumb.width, h = thumb.height
        var pixels = [UInt8](repeating: 0, count: w * h * 4)
        guard let context = CGContext(data: &pixels, width: w, height: h, bitsPerComponent: 8, bytesPerRow: w * 4,
                                      space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return false }
        context.draw(thumb, in: CGRect(x: 0, y: 0, width: w, height: h))
        var magenta = 0, luma = 0
        for at in stride(from: 0, to: pixels.count, by: 4) {
            let r = Int(pixels[at]), g = Int(pixels[at + 1]), b = Int(pixels[at + 2])
            if r > 170, b > 170, g < 90 { magenta += 1 }
            luma += (r * 3 + g * 6 + b) / 10
        }
        let count = max(1, w * h)
        return magenta * 2 < count && luma / count > 10
    }

    private static func ncsd(_ file: any Image, languages: [String]) -> NWGameArtExtract? {
        guard let header = file.read(0, 0x200), header[header.startIndex + 0x100 ..< header.startIndex + 0x104] == Data("NCSD".utf8) else { return nil }
        let partition = UInt64(u32(header, 0x120)) * 0x200
        return ncch(file, at: partition, languages: languages)
    }

    private static func ncch(_ file: any Image, at base: UInt64, languages: [String]) -> NWGameArtExtract? {
        guard let header = file.read(base, 0x200), header[header.startIndex + 0x100 ..< header.startIndex + 0x104] == Data("NCCH".utf8) else { return nil }
        guard header[header.startIndex + 0x188 + 7] & 0x4 != 0 else { return nil }
        let exefs = base + UInt64(u32(header, 0x1A0)) * 0x200
        guard u32(header, 0x1A0) > 0, let table = file.read(exefs, 0x200) else { return nil }
        for slot in 0..<10 {
            let name = String(decoding: table[table.startIndex + slot * 16 ..< table.startIndex + slot * 16 + 8], as: UTF8.self)
                .trimmingCharacters(in: CharacterSet(charactersIn: "\0"))
            guard name == "icon" else { continue }
            let offset = UInt64(u32(table, slot * 16 + 8)), size = Int(u32(table, slot * 16 + 12))
            guard let smdh = file.read(exefs + 0x200 + offset, min(size, 0x36C0)) else { return nil }
            return self.smdh(smdh, languages: languages)
        }
        return nil
    }

    private static func threeDSX(_ file: any Image, languages: [String]) -> NWGameArtExtract? {
        guard let header = file.read(0, 0x2C), header.prefix(4) == Data("3DSX".utf8), u16(header, 4) > 0x20 else { return nil }
        let offset = UInt64(u32(header, 0x20)), size = Int(u32(header, 0x24))
        guard size >= 0x36C0, let smdh = file.read(offset, 0x36C0) else { return nil }
        return self.smdh(smdh, languages: languages)
    }

    static func smdh(_ data: Data, languages: [String]) -> NWGameArtExtract? {
        guard data.count >= 0x36C0, data.prefix(4) == Data("SMDH".utf8) else { return nil }
        let codes = ["ja", "en", "fr", "de", "it", "es", "zh", "ko", "nl", "pt", "ru", "zh-Hant"]
        func title(_ slot: Int) -> String? {
            let start = 0x8 + slot * 0x200 + 0x80
            let units = (0..<0x80).map { UInt16(u16(data, start + $0 * 2)) }.prefix { $0 != 0 }
            let text = String(decoding: units, as: UTF16.self).replacingOccurrences(of: "\n", with: " ").trimmingCharacters(in: .whitespaces)
            return text.isEmpty ? nil : text
        }
        let preferred = (languages + ["en", "ja"]).compactMap { language in codes.firstIndex { language.hasPrefix($0) } }
        let name = preferred.lazy.compactMap(title).first
        var pixels = [UInt8](repeating: 0, count: 48 * 48 * 4)
        var source = 0x24C0
        for tileY in stride(from: 0, to: 48, by: 8) {
            for tileX in stride(from: 0, to: 48, by: 8) {
                for k in 0..<64 {
                    let x = tileX + ((k & 1) | ((k >> 1) & 2) | ((k >> 2) & 4))
                    let y = tileY + (((k >> 1) & 1) | ((k >> 2) & 2) | ((k >> 3) & 4))
                    let value = u16(data, source); source += 2
                    let r = (value >> 11) & 0x1F, g = (value >> 5) & 0x3F, b = value & 0x1F
                    let at = (y * 48 + x) * 4
                    pixels[at] = UInt8(r * 255 / 31); pixels[at + 1] = UInt8(g * 255 / 63); pixels[at + 2] = UInt8(b * 255 / 31); pixels[at + 3] = 255
                }
            }
        }
        return NWGameArtExtract(icon: png(rgba: pixels, width: 48, height: 48), background: nil, title: name)
    }

    static func png(rgba: [UInt8], width: Int, height: Int) -> Data? {
        guard let provider = CGDataProvider(data: Data(rgba) as CFData),
              let image = CGImage(width: width, height: height, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: width * 4,
                                  space: CGColorSpace(name: CGColorSpace.sRGB)!, bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedLast.rawValue),
                                  provider: provider, decode: nil, shouldInterpolate: false, intent: .defaultIntent) else { return nil }
        return encode(image)
    }

    static func downsampled(_ data: Data, maxPixels: Int) -> Data? {
        guard let source = CGImageSourceCreateWithData(data as CFData, nil) else { return nil }
        let options: [CFString: Any] = [kCGImageSourceCreateThumbnailFromImageAlways: true, kCGImageSourceThumbnailMaxPixelSize: maxPixels,
                                        kCGImageSourceCreateThumbnailWithTransform: true]
        guard let image = CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary) else { return nil }
        return encode(image)
    }

    private static func encode(_ image: CGImage) -> Data? {
        let out = NSMutableData()
        guard let destination = CGImageDestinationCreateWithData(out, UTType.png.identifier as CFString, 1, nil) else { return nil }
        CGImageDestinationAddImage(destination, image, nil)
        return CGImageDestinationFinalize(destination) ? out as Data : nil
    }
}

#if canImport(UIKit)
import CryptoKit
import SwiftUI
import UIKit

struct ShellGameArtwork: Equatable, Sendable {
    var icon: URL?
    var background: URL?
    var title: String?
    var photo: URL? = nil
    var isEmpty: Bool { icon == nil && background == nil && title == nil && photo == nil }
}

actor ShellGameArtExtractor {
    static let shared = ShellGameArtExtractor()
    func extract(_ file: URL, to base: URL, languages: [String], psp: URL) -> ShellGameArtwork {
        let found = NWGameArtParser.extract(file, languages: languages)
        var artwork = ShellGameArtwork(title: found?.title)
        if found?.icon == nil, let id = found?.discID, !id.isEmpty {
            let states = ShellGameArt.newestFirst(in: psp.appendingPathComponent("PPSSPP_STATE")) { $0.hasPrefix(id + "_") && $0.lowercased().hasSuffix(".jpg") }
            if let photo = Self.firstUsable(states) { artwork.photo = write(photo, base.appendingPathExtension("photo.png"), 512) }
        }
        if let icon = found?.icon.flatMap({ NWGameArtParser.downsampled($0, maxPixels: 256) }) {
            let url = base.appendingPathExtension("icon.png")
            if (try? icon.write(to: url, options: .atomic)) != nil { artwork.icon = url }
        }
        if let background = found?.background.flatMap({ NWGameArtParser.downsampled($0, maxPixels: 512) }) {
            let url = base.appendingPathExtension("bg.png")
            if (try? background.write(to: url, options: .atomic)) != nil { artwork.background = url }
        }
        record(artwork, base)
        return artwork
    }

    func extractPS2(iso: String, title: String, documents: URL, identity: (String, String)?, to base: URL) -> (ShellGameArtwork, (String, String)?) {
        var id = identity
        var deferred = false
        if id == nil {
            if ARMSX2Bridge.isVMRunning() {
                deferred = true
            } else {
                let metadata = ARMSX2Bridge.gameMetadata(forISO: iso)
                if let serial = metadata["serial"], let crc = metadata["crc"], !serial.isEmpty { id = (serial, crc) }
            }
        }
        var artwork = ShellGameArtwork()
        if let photo = Self.firstUsable(ShellGameArt.ps2Candidates(identity: id, title: title, documents: documents)) {
            artwork.photo = write(photo, base.appendingPathExtension("photo.png"), 512)
        }
        if !(deferred && artwork.photo == nil) { record(artwork, base) }
        return (artwork, id)
    }

    static func firstUsable(_ candidates: [URL]) -> Data? {
        for url in candidates.prefix(8) {
            let data = url.pathExtension.lowercased() == "p2s" ? NWGameArtParser.zipEntry(url, named: "Screenshot.png") : try? Data(contentsOf: url)
            if let data, NWGameArtParser.usableScreenshot(data) { return data }
        }
        return nil
    }

    private func write(_ data: Data, _ url: URL, _ pixels: Int) -> URL? {
        guard let small = NWGameArtParser.downsampled(data, maxPixels: pixels), (try? small.write(to: url, options: .atomic)) != nil else { return nil }
        return url
    }

    private func record(_ artwork: ShellGameArtwork, _ base: URL) {
        var json: [String: Any] = ["icon": artwork.icon != nil, "background": artwork.background != nil, "photo": artwork.photo != nil]
        if let title = artwork.title { json["title"] = title }
        if let data = try? ShellJSON.data(json) { try? data.write(to: base.appendingPathExtension("json"), options: .atomic) }
    }
}

@MainActor @Observable
final class ShellGameArt {
    static let shared = ShellGameArt()
    private(set) var revision = 0
    @ObservationIgnored private var known: [String: ShellGameArtwork] = [:]
    @ObservationIgnored private var pending: Set<String> = []
    @ObservationIgnored private let folder: URL = {
        let url = FileManager.default.urls(for: .cachesDirectory, in: .userDomainMask)[0].appendingPathComponent("NWGameArt", isDirectory: true)
        try? FileManager.default.createDirectory(at: url, withIntermediateDirectories: true)
        return url
    }()

    static func supports(_ file: URL) -> Bool {
        let ext = file.pathExtension.lowercased()
        return NWGameArtParser.pspExtensions.contains(ext) || NWGameArtParser.n3dsExtensions.contains(ext)
    }

    private func key(_ file: URL) -> String? {
        guard let values = try? file.resourceValues(forKeys: [.fileSizeKey, .contentModificationDateKey]) else { return nil }
        let path = file.path.replacingOccurrences(of: NSHomeDirectory(), with: "~")
        let text = "\(path)|\(values.fileSize ?? 0)|\(values.contentModificationDate?.timeIntervalSince1970 ?? 0)"
        return SHA256.hash(data: Data(text.utf8)).prefix(16).map { String(format: "%02x", $0) }.joined()
    }

    func cached(_ file: URL) -> ShellGameArtwork? {
#if NW_TOOLS_DEV_IMPORT
        if let mock = ShellStoreMock.artwork(file.deletingPathExtension().lastPathComponent) { return mock }
#endif
        guard Self.supports(file), let key = key(file) else { return nil }
        if let artwork = known[key] { return artwork }
        let base = folder.appendingPathComponent(key)
        guard let data = try? Data(contentsOf: base.appendingPathExtension("json")),
              let json = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return nil }
        let artwork = ShellGameArtwork(icon: json["icon"] as? Bool == true ? base.appendingPathExtension("icon.png") : nil,
                                       background: json["background"] as? Bool == true ? base.appendingPathExtension("bg.png") : nil,
                                       title: json["title"] as? String,
                                       photo: json["photo"] as? Bool == true ? base.appendingPathExtension("photo.png") : nil)
        known[key] = artwork
        return artwork
    }

    func artwork(_ file: URL) async -> ShellGameArtwork? {
#if NW_TOOLS_DEV_IMPORT
        if let mock = ShellStoreMock.artwork(file.deletingPathExtension().lastPathComponent) { return mock }
#endif
        if let artwork = cached(file) { return artwork }
        guard Self.supports(file), let key = key(file), !pending.contains(key) else { return nil }
        pending.insert(key)
        defer { pending.remove(key) }
        let languages = Locale.preferredLanguages.map { String($0.prefix(2)) }
        let psp = NWStorage.pspMemoryStick
        let artwork = await ShellGameArtExtractor.shared.extract(file, to: folder.appendingPathComponent(key), languages: languages, psp: psp)
        known[key] = artwork
        if !artwork.isEmpty { revision += 1 }
        return artwork
    }

    @ObservationIgnored private let documents = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
    @ObservationIgnored private lazy var identities: [String: [String]] = {
        (try? Data(contentsOf: folder.appendingPathComponent("ps2-identities.json"))).flatMap { try? JSONSerialization.jsonObject(with: $0) as? [String: [String]] } ?? [:]
    }()

    nonisolated static func ps2Candidates(identity: (String, String)?, title: String, documents: URL) -> [URL] {
        var urls: [URL] = []
        if let (serial, crc) = identity {
            let prefix = "\(serial) (\(crc))."
            urls += newestFirst(in: NWStorage.states(.ps2)) { $0.hasPrefix(prefix) && $0.lowercased().hasSuffix(".p2s") }
        }
        urls += newestFirst(in: documents.appendingPathComponent("Screenshots")) { $0.hasPrefix(title + " ") && $0.lowercased().hasSuffix(".png") }
        return urls
    }

    nonisolated static func newestFirst(in folder: URL, where match: (String) -> Bool) -> [URL] {
        let files = (try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.contentModificationDateKey], options: .skipsHiddenFiles)) ?? []
        return files.filter { match($0.lastPathComponent) }
            .map { ($0, (try? $0.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate) ?? .distantPast) }
            .sorted { $0.1 > $1.1 }.map(\.0)
    }

    private func ps2Key(_ game: NWPlayerGame) -> (key: String, identity: (String, String)?)? {
        guard let disc = key(game.url) else { return nil }
        let stored = identities[disc]
        let identity = stored.flatMap { $0.count == 2 ? ($0[0], $0[1]) : nil }
        let newest = Self.ps2Candidates(identity: identity, title: game.title, documents: documents).first
        let stamp = newest.map { "\($0.lastPathComponent)|\((try? $0.resourceValues(forKeys: [.contentModificationDateKey]).contentModificationDate?.timeIntervalSince1970) ?? 0)" } ?? "none"
        let text = disc + "|" + (stored == nil ? "?" : "id") + "|" + stamp
        return (SHA256.hash(data: Data(text.utf8)).prefix(16).map { String(format: "%02x", $0) }.joined(), identity)
    }

    func cachedPS2(_ game: NWPlayerGame) -> ShellGameArtwork? {
        guard let (key, _) = ps2Key(game) else { return nil }
        if let artwork = known[key] { return artwork }
        let base = folder.appendingPathComponent(key)
        guard let data = try? Data(contentsOf: base.appendingPathExtension("json")),
              let json = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return nil }
        let artwork = ShellGameArtwork(photo: json["photo"] as? Bool == true ? base.appendingPathExtension("photo.png") : nil)
        known[key] = artwork
        return artwork
    }

    func artworkPS2(_ game: NWPlayerGame) async -> ShellGameArtwork? {
        if let artwork = cachedPS2(game) { return artwork }
        guard let (key, identity) = ps2Key(game), let disc = self.key(game.url), !pending.contains(key) else { return nil }
        pending.insert(key)
        defer { pending.remove(key) }
        let (artwork, found) = await ShellGameArtExtractor.shared.extractPS2(iso: game.relativePath, title: game.title, documents: documents,
                                                                              identity: identity, to: folder.appendingPathComponent(key))
        if identity == nil, let found {
            identities[disc] = [found.0, found.1]
            if let data = try? ShellJSON.data(identities) { try? data.write(to: folder.appendingPathComponent("ps2-identities.json"), options: .atomic) }
            return await artworkPS2(game)
        }
        known[key] = artwork
        if !artwork.isEmpty { revision += 1 }
        return artwork
    }

    func cached(_ game: NWPlayerGame) -> ShellGameArtwork? {
#if NW_TOOLS_DEV_IMPORT
        if let mock = ShellStoreMock.artwork(game.title) { return mock }
#endif
        switch game.system { case .ps2: return cachedPS2(game); case .gc: return cachedGC(game.url); case .wii: return cachedGC(game.url, prefix: Self.wiiPrefix); case .psp: return cached(game.url); case .nx: return ShellSwitchHost.cachedArtwork(game.url); case .x360, .xbox, .wiiu, .vn: return nil }
    }
    func artwork(_ game: NWPlayerGame) async -> ShellGameArtwork? {
#if NW_TOOLS_DEV_IMPORT
        if let mock = ShellStoreMock.artwork(game.title) { return mock }
#endif
        switch game.system { case .ps2: return await artworkPS2(game); case .gc: return await artworkGC(game.url); case .wii: return await artworkGC(game.url, prefix: Self.wiiPrefix); case .psp: return await artwork(game.url); case .nx: return await ShellSwitchHost.artwork(game.url); case .x360, .xbox, .wiiu, .vn: return nil }
    }
    private static var wiiPrefix: String {
#if NW_DOLPHIN_WII
        "wii-"
#else
        "wii-stub-"
#endif
    }

    private func cachedGC(_ file: URL, prefix: String = "gc-") -> ShellGameArtwork? {
        guard let key = key(file) else { return nil }
        let id = prefix + key
        if let artwork = known[id] { return artwork }
        let base = folder.appendingPathComponent(id)
        guard let data = try? Data(contentsOf: base.appendingPathExtension("json")),
              let json = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return nil }
        let artwork = ShellGameArtwork(icon: json["icon"] as? Bool == true ? base.appendingPathExtension("icon.png") : nil,
                                       background: nil, title: json["title"] as? String)
        known[id] = artwork
        return artwork
    }

    private func artworkGC(_ file: URL, prefix: String = "gc-") async -> ShellGameArtwork? {
        if let artwork = cachedGC(file, prefix: prefix) { return artwork }
#if NW_DOLPHIN
        guard let key = key(file), !pending.contains(prefix + key) else { return nil }
        let id = prefix + key
        pending.insert(id)
        defer { pending.remove(id) }
        let base = folder.appendingPathComponent(id)
        let artwork = await Task.detached(priority: .utility) { () -> ShellGameArtwork in
            ShellGCHost.prepareCore()
            guard let banner = ShellGCHost.probe(file) else { return ShellGameArtwork() }
            if banner.encrypted { return ShellGameArtwork() }
            var json: [String: Any] = [:]
            var result = ShellGameArtwork()
            if !banner.title.isEmpty { json["title"] = banner.title; result.title = banner.title }
            if let image = banner.image, let png = image.pngData(), (try? png.write(to: base.appendingPathExtension("icon.png"), options: .atomic)) != nil {
                json["icon"] = true; result.icon = base.appendingPathExtension("icon.png")
            }
            if let data = try? ShellJSON.data(json) { try? data.write(to: base.appendingPathExtension("json"), options: .atomic) }
            return result
        }.value
        known[id] = artwork
        if !artwork.isEmpty { revision += 1 }
        return artwork
#else
        return nil
#endif
    }
    func prepare(games: [NWPlayerGame]) {
        let missing = games.filter { cached($0) == nil }
        guard !missing.isEmpty else { return }
        Task(priority: .utility) { for game in missing { _ = await artwork(game) } }
    }

    func prepare(_ files: [URL]) {
        let missing = files.filter { Self.supports($0) && cached($0) == nil }
        guard !missing.isEmpty else { return }
        Task(priority: .utility) { for file in missing { _ = await artwork(file) } }
    }
}

struct ShellArtworkCover<Fallback: View>: View {
    let id: String
    let load: @MainActor () async -> ShellGameArtwork?
    @ViewBuilder let fallback: () -> Fallback
    @State private var art: ShellGameArt = .shared
    @State private var photo: UIImage?
    @State private var icon: UIImage?
    @State private var background: UIImage?

    var body: some View {
        ZStack {
            if let photo {
                GeometryReader { geo in
                    Image(uiImage: photo).resizable().scaledToFill().frame(width: geo.size.width, height: geo.size.height).clipped()
                }
                .clipShape(RoundedRectangle(cornerRadius: 12, style: .continuous))
                .contentShape(RoundedRectangle(cornerRadius: 12, style: .continuous))
                .overlay(RoundedRectangle(cornerRadius: 12, style: .continuous).strokeBorder(Color.white.opacity(0.18), lineWidth: 1))
            } else if let icon {
                GeometryReader { geo in
                    ZStack {
                        Image(uiImage: background ?? icon).resizable().scaledToFill().frame(width: geo.size.width, height: geo.size.height)
                            .blur(radius: background == nil ? 10 : 2).overlay(Color.black.opacity(0.25)).clipped()
                        Image(uiImage: icon).resizable().interpolation(.medium).scaledToFit()
                            .clipShape(RoundedRectangle(cornerRadius: 6, style: .continuous))
                            .shadow(color: .black.opacity(0.4), radius: 4, y: 2)
                            .padding(geo.size.width * 0.1)
                    }
                }
                .clipShape(RoundedRectangle(cornerRadius: 12, style: .continuous))
                .contentShape(RoundedRectangle(cornerRadius: 12, style: .continuous))
                .overlay(RoundedRectangle(cornerRadius: 12, style: .continuous).strokeBorder(Color.white.opacity(0.18), lineWidth: 1))
            } else {
                fallback()
            }
        }
        .task(id: "\(id)|\(art.revision)") {
            guard let artwork = await load() else { return }
            let paths = (artwork.photo?.path, artwork.icon?.path, artwork.background?.path)
            let loaded = await Task.detached(priority: .utility) { () -> (UIImage?, UIImage?, UIImage?) in
                (paths.0.flatMap(UIImage.init(contentsOfFile:)), paths.1.flatMap(UIImage.init(contentsOfFile:)), paths.2.flatMap(UIImage.init(contentsOfFile:)))
            }.value
            guard !Task.isCancelled else { return }
            photo = loaded.0; icon = loaded.1; background = loaded.2
        }
    }
}
#endif
