// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CoreGraphics
import CryptoKit
import Foundation
import ImageIO

enum ShellScanImages {
    static let webpType = "org.webmproject.webp"
    static var webpAvailable: Bool { (CGImageDestinationCopyTypeIdentifiers() as? [String] ?? []).contains(webpType) }

    struct Encoded { let data: Data; let mime: String; let ext: String }

    static func decode(_ data: Data) -> CGImage? {
        guard let source = CGImageSourceCreateWithData(data as CFData, nil) else { return nil }
        return CGImageSourceCreateImageAtIndex(source, 0, nil)
    }

    static func scaled(_ image: CGImage, maxSide side: Int) -> CGImage? {
        let w = image.width, h = image.height
        guard w > 0, h > 0 else { return nil }
        let longest = max(w, h)
        if longest <= side { return image }
        let scale = Double(side) / Double(longest)
        let tw = max(1, Int((Double(w) * scale).rounded())), th = max(1, Int((Double(h) * scale).rounded()))
        guard let context = CGContext(data: nil, width: tw, height: th, bitsPerComponent: 8, bytesPerRow: 0, space: CGColorSpaceCreateDeviceRGB(),
                                      bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue) else { return nil }
        context.interpolationQuality = .high
        context.draw(image, in: CGRect(x: 0, y: 0, width: tw, height: th))
        return context.makeImage()
    }

    private static func encode(_ image: CGImage, type: String, quality: Double?) -> Data? {
        let data = NSMutableData()
        guard let destination = CGImageDestinationCreateWithData(data, type as CFString, 1, nil) else { return nil }
        var options: [CFString: Any] = [:]
        if let quality { options[kCGImageDestinationLossyCompressionQuality] = quality }
        CGImageDestinationAddImage(destination, image, options as CFDictionary)
        return CGImageDestinationFinalize(destination) ? data as Data : nil
    }

    static func full(_ image: CGImage) -> Encoded? { picture(image, side: 960, lossyQuality: 0.9) }
    static func thumbnail(_ image: CGImage) -> Encoded? { picture(image, side: 320, lossyQuality: 0.8) }

    private static func picture(_ image: CGImage, side: Int, lossyQuality: Double) -> Encoded? {
        guard let small = scaled(image, maxSide: side) else { return nil }
        var options: [Encoded] = []
        if webpAvailable {
            if let d = encode(small, type: webpType, quality: 1.0) { options.append(Encoded(data: d, mime: "image/webp", ext: "webp")) }
            if let d = encode(small, type: webpType, quality: lossyQuality) { options.append(Encoded(data: d, mime: "image/webp", ext: "webp")) }
        }
        if options.isEmpty {
            if let d = encode(small, type: "public.png", quality: nil) { options.append(Encoded(data: d, mime: "image/png", ext: "png")) }
            if let d = encode(small, type: "public.jpeg", quality: lossyQuality) { options.append(Encoded(data: d, mime: "image/jpeg", ext: "jpg")) }
        }
        return options.min { $0.data.count < $1.data.count }
    }

    static func averageHash(_ image: CGImage) -> String? {
        var pixels = [UInt8](repeating: 0, count: 8 * 8 * 4)
        let ok = pixels.withUnsafeMutableBytes { raw -> Bool in
            guard let context = CGContext(data: raw.baseAddress, width: 8, height: 8, bitsPerComponent: 8, bytesPerRow: 32,
                                          space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue) else { return false }
            context.interpolationQuality = .high
            context.draw(image, in: CGRect(x: 0, y: 0, width: 8, height: 8))
            return true
        }
        guard ok else { return nil }
        let grey = (0..<64).map { i in 0.299 * Double(pixels[i * 4]) + 0.587 * Double(pixels[i * 4 + 1]) + 0.114 * Double(pixels[i * 4 + 2]) }
        let mean = grey.reduce(0, +) / 64
        var bits: UInt64 = 0
        for (i, g) in grey.enumerated() where g > mean { bits |= 1 << UInt64(63 - i) }
        return String(format: "%016llx", bits)
    }
}

struct ShellScanEntry: Codable, Equatable {
    var id: String
    var at: Int64
    var image: String
    var ext: String?
    var recordBytes: Int
    var imageBytes: Int
    var norm: String
    var hash: String?
    var recordSHA: String
    var bytes: Int { recordBytes + imageBytes }
}

final class ShellScanStore: @unchecked Sendable {
    struct Limits {
        var full = 30, thumbnails = 300, kept = 2000
        var totalBytes = 150_000_000
        var minimumFreeBytes: Int64 = 1_000_000_000
        static let standard = Limits()
    }
    let root: URL
    var limits: Limits
    private let fm = FileManager.default

    init(root: URL, limits: Limits = .standard) {
        self.root = root
        self.limits = limits
        try? fm.createDirectory(at: root, withIntermediateDirectories: true)
    }

    func folder(_ key: String) -> URL { root.appendingPathComponent(key, isDirectory: true) }
    private func indexURL(_ key: String) -> URL { folder(key).appendingPathComponent("index.json") }
    private func metaURL(_ key: String) -> URL { folder(key).appendingPathComponent("game.json") }
    func recordURL(_ key: String, _ id: String) -> URL { folder(key).appendingPathComponent(id + ".json") }
    func imageURL(_ key: String, _ entry: ShellScanEntry) -> URL? { entry.ext.map { folder(key).appendingPathComponent(entry.id + "." + $0) } }

    func keys() -> [String] {
        ((try? fm.contentsOfDirectory(atPath: root.path)) ?? []).filter { fm.fileExists(atPath: indexURL($0).path) }.sorted()
    }

    func entries(_ key: String) -> [ShellScanEntry] {
        guard let data = try? Data(contentsOf: indexURL(key)), let list = try? JSONDecoder().decode([ShellScanEntry].self, from: data) else { return [] }
        return list.sorted { $0.at > $1.at }
    }
    private func save(_ key: String, _ list: [ShellScanEntry]) {
        if list.isEmpty { try? fm.removeItem(at: folder(key)); return }
        try? fm.createDirectory(at: folder(key), withIntermediateDirectories: true)
        if let data = try? JSONEncoder().encode(list.sorted { $0.at > $1.at }) { try? data.write(to: indexURL(key), options: .atomic) }
    }

    func meta(_ key: String) -> [String: Any]? {
        (try? Data(contentsOf: metaURL(key))).flatMap { try? JSONSerialization.jsonObject(with: $0) as? [String: Any] }
    }
    func setMeta(_ key: String, _ meta: [String: Any]) {
        var copy = meta
        copy.removeValue(forKey: "folder")
        try? fm.createDirectory(at: folder(key), withIntermediateDirectories: true)
        if let data = try? ShellJSON.data(copy, options: [.sortedKeys]) { try? data.write(to: metaURL(key), options: .atomic) }
    }

    func record(_ key: String, _ id: String) -> Data? { try? Data(contentsOf: recordURL(key, id)) }
    func recordJSON(_ key: String, _ id: String) -> [String: Any]? { record(key, id).flatMap { try? JSONSerialization.jsonObject(with: $0) as? [String: Any] } }

    var totalBytes: Int { keys().reduce(0) { $0 + entries($1).reduce(0) { $0 + $1.bytes } } }

    static func newID(at ms: Int64) -> String {
        let alphabet = Array("abcdefghijklmnopqrstuvwxyz0123456789")
        let time = String(UInt64(max(0, ms)), radix: 36)
        return "scan-" + String(time.suffix(16)) + "-" + String((0..<10).map { _ in alphabet.randomElement()! })
    }

    static func freeBytes(at url: URL) -> Int64? {
        let values = try? url.resourceValues(forKeys: [.volumeAvailableCapacityForImportantUsageKey, .volumeAvailableCapacityKey])
        if let important = values?.volumeAvailableCapacityForImportantUsage, important > 0 { return important }
        return values?.volumeAvailableCapacity.map(Int64.init)
    }

    enum Added: Equatable { case new(String), duplicate(String) }

    @discardableResult
    func addCapture(_ key: String, game: [String: Any], record: [String: Any], frame: CGImage?, now: Date = Date(), freeBytes: Int64? = nil) -> Added? {
        let ms = Int64((now.timeIntervalSince1970 * 1000).rounded())
        let text = record["text"] as? String ?? ""
        let norm = ShellScanText.normalized(text)
        guard !norm.isEmpty else { return nil }
        let hash = record["hash"] as? String
        var list = entries(key)
        if let latest = list.first, latest.norm == norm, let d = ShellScanText.distance(latest.hash, hash), d <= 5 {
            touch(key, latest.id, at: ms, in: &list)
            save(key, list)
            return .duplicate(latest.id)
        }
        var id = Self.newID(at: ms)
        while list.contains(where: { $0.id == id }) { id = Self.newID(at: ms) }
        var json = record
        json["id"] = id
        json["at"] = NSNumber(value: ms)
        json["text"] = ShellScanText.prefixUTF16(text, 4000)
        var entry = ShellScanEntry(id: id, at: ms, image: "none", ext: nil, recordBytes: 0, imageBytes: 0, norm: norm, hash: hash, recordSHA: "")
        try? fm.createDirectory(at: folder(key), withIntermediateDirectories: true)
        let room = freeBytes ?? Self.freeBytes(at: root) ?? Int64.max
        if let frame, room >= limits.minimumFreeBytes, let picture = ShellScanImages.full(frame) {
            let url = folder(key).appendingPathComponent(id + "." + picture.ext)
            if (try? picture.data.write(to: url, options: .atomic)) != nil {
                entry.image = "full"; entry.ext = picture.ext; entry.imageBytes = picture.data.count
                json["type"] = picture.mime
            }
        }
        json["image"] = entry.image
        if entry.image == "none" { json.removeValue(forKey: "type") }
        guard let data = try? ShellJSON.data(json, options: [.sortedKeys, .withoutEscapingSlashes]),
              (try? data.write(to: recordURL(key, id), options: .atomic)) != nil else { return nil }
        entry.recordBytes = data.count
        entry.recordSHA = SHA256.hash(data: data).shellHex
        list.insert(entry, at: 0)
        if !game.isEmpty || meta(key) == nil { setMeta(key, game) }
        save(key, list)
        enforce(key)
        enforceTotal()
        return .new(id)
    }

    func setFocus(_ key: String, _ id: String, _ focus: Int) {
        guard var json = recordJSON(key, id) else { return }
        json["focus"] = focus
        rewrite(key, id, json)
    }

    private func touch(_ key: String, _ id: String, at ms: Int64, in list: inout [ShellScanEntry]) {
        guard let index = list.firstIndex(where: { $0.id == id }), var json = recordJSON(key, id) else { return }
        json["at"] = NSNumber(value: ms)
        list[index].at = ms
        if let (bytes, sha) = rewrite(key, id, json) { list[index].recordBytes = bytes; list[index].recordSHA = sha }
    }

    @discardableResult
    private func rewrite(_ key: String, _ id: String, _ json: [String: Any]) -> (Int, String)? {
        guard let data = try? ShellJSON.data(json, options: [.sortedKeys, .withoutEscapingSlashes]),
              (try? data.write(to: recordURL(key, id), options: .atomic)) != nil else { return nil }
        var list = entries(key)
        if let index = list.firstIndex(where: { $0.id == id }) {
            list[index].recordBytes = data.count
            list[index].recordSHA = SHA256.hash(data: data).shellHex
            save(key, list)
        }
        return (data.count, SHA256.hash(data: data).shellHex)
    }

    @discardableResult
    func addImported(_ key: String, game: [String: Any]?, record data: Data, picture: URL?, pictureExt: String?) -> String? {
        guard var json = (try? JSONSerialization.jsonObject(with: data)) as? [String: Any], let originalID = json["id"] as? String,
              ShellSaveManifest.isScanID(originalID) else { return nil }
        var list = entries(key)
        let sha = SHA256.hash(data: data).shellHex
        if list.contains(where: { $0.id == originalID && $0.recordSHA == sha }) { return originalID }
        var id = originalID
        var bytes = data
        if list.contains(where: { $0.id == id }) {
            let at = (json["at"] as? NSNumber)?.int64Value ?? 0
            repeat { id = Self.newID(at: at) } while list.contains(where: { $0.id == id })
            json["id"] = id
            guard let renamed = try? ShellJSON.data(json, options: [.sortedKeys, .withoutEscapingSlashes]) else { return nil }
            bytes = renamed
        }
        try? fm.createDirectory(at: folder(key), withIntermediateDirectories: true)
        guard (try? bytes.write(to: recordURL(key, id), options: .atomic)) != nil else { return nil }
        var entry = ShellScanEntry(id: id, at: (json["at"] as? NSNumber)?.int64Value ?? 0, image: "none", ext: nil, recordBytes: bytes.count, imageBytes: 0,
                                   norm: ShellScanText.normalized(json["text"] as? String ?? ""), hash: json["hash"] as? String,
                                   recordSHA: SHA256.hash(data: bytes).shellHex)
        let image = json["image"] as? String ?? "none"
        if image != "none", let picture, let ext = pictureExt {
            let target = folder(key).appendingPathComponent(id + "." + ext)
            try? fm.removeItem(at: target)
            if (try? fm.copyItem(at: picture, to: target)) != nil {
                entry.image = image == "thumb" ? "thumb" : "full"
                entry.ext = ext
                entry.imageBytes = ((try? target.resourceValues(forKeys: [.fileSizeKey]))?.fileSize) ?? 0
            }
        }
        list.append(entry)
        if let game, meta(key) == nil { setMeta(key, game) }
        save(key, list)
        enforce(key)
        enforceTotal()
        return id
    }

    func merge(_ from: String, into to: String, game: [String: Any]?) {
        guard from != to else { return }
        for entry in entries(from).reversed() {
            guard let data = record(from, entry.id) else { continue }
            addImported(to, game: game, record: data, picture: imageURL(from, entry), pictureExt: entry.ext)
        }
        try? fm.removeItem(at: folder(from))
        if let game { setMeta(to, game) }
    }

    func delete(_ key: String, _ id: String) {
        var list = entries(key)
        guard let index = list.firstIndex(where: { $0.id == id }) else { return }
        remove(key, list[index])
        list.remove(at: index)
        save(key, list)
    }
    func clear(_ key: String) { try? fm.removeItem(at: folder(key)) }
    private func remove(_ key: String, _ entry: ShellScanEntry) {
        try? fm.removeItem(at: recordURL(key, entry.id))
        if let url = imageURL(key, entry) { try? fm.removeItem(at: url) }
    }

    private static func rank(_ image: String) -> Int { image == "full" ? 2 : image == "thumb" ? 1 : 0 }

    func enforce(_ key: String) {
        var list = entries(key)
        var changed = false
        var keep: [ShellScanEntry] = []
        for (index, var entry) in list.enumerated() {
            if index >= limits.kept { remove(key, entry); changed = true; continue }
            let allowed = index < limits.full ? 2 : index < limits.thumbnails ? 1 : 0
            if Self.rank(entry.image) > allowed { demote(key, &entry, to: allowed); changed = true }
            keep.append(entry)
        }
        list = keep
        if changed { save(key, list) }
    }

    func enforceTotal() {
        var all = keys().flatMap { key in entries(key).map { (key, $0) } }
        var total = all.reduce(0) { $0 + $1.1.bytes }
        guard total > limits.totalBytes else { return }
        all.sort { $0.1.at < $1.1.at }
        var touched: [String: [ShellScanEntry]] = [:]
        func current(_ key: String) -> [ShellScanEntry] { touched[key] ?? entries(key) }
        for (key, entry) in all where entry.image != "none" && total > limits.totalBytes {
            var list = current(key)
            guard let index = list.firstIndex(where: { $0.id == entry.id }) else { continue }
            let before = list[index].bytes
            demote(key, &list[index], to: 0)
            total -= before - list[index].bytes
            touched[key] = list
        }
        for (key, entry) in all where total > limits.totalBytes {
            var list = current(key)
            guard let index = list.firstIndex(where: { $0.id == entry.id }) else { continue }
            total -= list[index].bytes
            remove(key, list[index])
            list.remove(at: index)
            touched[key] = list
        }
        for (key, list) in touched { save(key, list) }
    }

    private func demote(_ key: String, _ entry: inout ShellScanEntry, to rank: Int) {
        guard var json = recordJSON(key, entry.id) else { return }
        let old = imageURL(key, entry)
        var newPicture: ShellScanImages.Encoded?
        if rank == 1, let old, let data = try? Data(contentsOf: old), let image = ShellScanImages.decode(data) {
            newPicture = ShellScanImages.thumbnail(image)
        }
        if let old { try? fm.removeItem(at: old) }
        if let newPicture, (try? newPicture.data.write(to: folder(key).appendingPathComponent(entry.id + "." + newPicture.ext), options: .atomic)) != nil {
            entry.image = "thumb"; entry.ext = newPicture.ext; entry.imageBytes = newPicture.data.count
            json["image"] = "thumb"; json["type"] = newPicture.mime
        } else {
            entry.image = "none"; entry.ext = nil; entry.imageBytes = 0
            json["image"] = "none"; json.removeValue(forKey: "type")
        }
        if let data = try? ShellJSON.data(json, options: [.sortedKeys, .withoutEscapingSlashes]),
           (try? data.write(to: recordURL(key, entry.id), options: .atomic)) != nil {
            entry.recordBytes = data.count
            entry.recordSHA = SHA256.hash(data: data).shellHex
        }
    }
}
