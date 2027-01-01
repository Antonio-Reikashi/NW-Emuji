// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit
import WebKit
import CryptoKit

enum ShellNovelHost {
    static var gamesFolder: URL {
        NWStorage.documents.appendingPathComponent("Games", isDirectory: true).appendingPathComponent("Visual Novel", isDirectory: true)
    }
    static let entry = "index.html"
    static let scheme = "nwvn"
    static let searchDepth = 5
    nonisolated(unsafe) private static let titles = NSCache<NSString, NSString>()

    nonisolated static func isDirectory(_ url: URL) -> Bool {
        (try? url.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true
    }

    nonisolated static func isGameRoot(_ url: URL) -> Bool {
        var folder: ObjCBool = false
        let fm = FileManager.default
        return fm.fileExists(atPath: url.appendingPathComponent(entry).path)
            && fm.fileExists(atPath: url.appendingPathComponent("tyrano", isDirectory: true).path, isDirectory: &folder) && folder.boolValue
    }

    nonisolated static func gameRoots(in folder: URL, depth: Int) -> [URL] {
        if isGameRoot(folder) { return [folder] }
        guard depth > 0, let items = try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.isDirectoryKey], options: [.skipsHiddenFiles]) else { return [] }
        return items.filter(isDirectory).sorted { $0.lastPathComponent < $1.lastPathComponent }.flatMap { gameRoots(in: $0, depth: depth - 1) }
    }

    nonisolated static func isGameFolder(_ url: URL) -> Bool {
        isDirectory(url) && !gameRoots(in: url, depth: searchDepth).isEmpty
    }

    nonisolated static func isGameArchive(_ url: URL, any: Bool) -> Bool {
        let ext = url.pathExtension.lowercased()
        guard NWPS2Files.archives.contains(ext), !isDirectory(url) else { return false }
        if any { return true }
        guard ext == "zip", let names = zipNames(url) else { return false }
        let set = Set(names.map { $0.replacingOccurrences(of: "\\", with: "/") })
        return set.contains { name in
            guard let range = name.range(of: "tyrano/", options: .backwards), range.lowerBound == name.startIndex || name[name.index(before: range.lowerBound)] == "/" else { return false }
            return set.contains(String(name[..<range.lowerBound]) + entry)
        }
    }

    nonisolated static func zipNames(_ url: URL) -> [String]? {
        guard let handle = try? FileHandle(forReadingFrom: url) else { return nil }
        defer { try? handle.close() }
        guard let size = try? handle.seekToEnd(), size >= 22 else { return nil }
        let tail = min(size, 65_557)
        guard (try? handle.seek(toOffset: size - tail)) != nil, let end = try? handle.read(upToCount: Int(tail)) else { return nil }
        let bytes = [UInt8](end)
        func u16(_ b: [UInt8], _ o: Int) -> UInt64 { UInt64(b[o]) | UInt64(b[o + 1]) << 8 }
        func u32(_ b: [UInt8], _ o: Int) -> UInt64 { u16(b, o) | u16(b, o + 2) << 16 }
        func u64(_ b: [UInt8], _ o: Int) -> UInt64 { u32(b, o) | u32(b, o + 4) << 32 }
        var at = bytes.count - 22
        while at >= 0, !(bytes[at] == 0x50 && bytes[at + 1] == 0x4B && bytes[at + 2] == 5 && bytes[at + 3] == 6) { at -= 1 }
        guard at >= 0 else { return nil }
        var count = u16(bytes, at + 10), length = u32(bytes, at + 12), offset = u32(bytes, at + 16)
        if offset == 0xFFFF_FFFF || count == 0xFFFF, at >= 20, u32(bytes, at - 20) == 0x0706_4B50 {
            let locator = u64(bytes, at - 12)
            guard (try? handle.seek(toOffset: locator)) != nil, let record = try? handle.read(upToCount: 56), record.count == 56 else { return nil }
            let big = [UInt8](record)
            guard u32(big, 0) == 0x0606_4B50 else { return nil }
            count = u64(big, 32); length = u64(big, 40); offset = u64(big, 48)
        }
        guard length > 0, length < 64 << 20, count < 500_000, (try? handle.seek(toOffset: offset)) != nil,
              let directory = try? handle.read(upToCount: Int(length)) else { return nil }
        let table = [UInt8](directory)
        var names: [String] = [], cursor = 0
        while cursor + 46 <= table.count, u32(table, cursor) == 0x0201_4B50 {
            let nameLength = Int(u16(table, cursor + 28)), extra = Int(u16(table, cursor + 30)), note = Int(u16(table, cursor + 32))
            guard cursor + 46 + nameLength <= table.count else { break }
            names.append(String(decoding: table[(cursor + 46)..<(cursor + 46 + nameLength)].map { $0 < 0x80 ? $0 : 0x3F }, as: UTF8.self))
            cursor += 46 + nameLength + extra + note
        }
        return names
    }

    nonisolated static func library() -> [String] {
        let folder = gamesFolder
        return gameRoots(in: folder, depth: searchDepth).compactMap { NWPlayerPaths.gameRelativePath($0.appendingPathComponent(entry), in: folder) }
    }

    nonisolated static func configValue(_ root: URL, _ key: String) -> String? {
        let file = root.appendingPathComponent("data/system/Config.tjs")
        guard let data = try? Data(contentsOf: file), data.count < 2_000_000,
              let text = String(data: data, encoding: .utf8) ?? String(data: data, encoding: .shiftJIS) else { return nil }
        for raw in text.split(whereSeparator: \.isNewline) {
            let line = raw.trimmingCharacters(in: .whitespaces)
            guard line.hasPrefix(";"), let equals = line.firstIndex(of: "=") else { continue }
            guard line[line.index(after: line.startIndex)..<equals].trimmingCharacters(in: .whitespaces) == key else { continue }
            var value = line[line.index(after: equals)...].trimmingCharacters(in: .whitespaces)
            if value.hasSuffix(";") { value.removeLast() }
            value = value.trimmingCharacters(in: .whitespaces).trimmingCharacters(in: CharacterSet(charactersIn: "\"'"))
            return value.isEmpty ? nil : value
        }
        return nil
    }

    nonisolated static func title(of entryFile: URL) -> String {
        let root = entryFile.deletingLastPathComponent()
        let key = root.standardizedFileURL.path as NSString
        if let known = titles.object(forKey: key) { return known as String }
        let placeholders: Set<String> = ["ティラノスクリプト", "TyranoScript", "tyranoscript"]
        let named = configValue(root, "System.title").map { String($0.prefix(120)) }.flatMap { placeholders.contains($0) ? nil : $0 }
        let found = named ?? folderName(root)
        titles.setObject(found as NSString, forKey: key)
        return found
    }

    nonisolated static func folderName(_ root: URL) -> String {
        let base = gamesFolder.standardizedFileURL.resolvingSymlinksInPath().path + "/"
        let path = root.standardizedFileURL.resolvingSymlinksInPath().path
        guard path.hasPrefix(base), let first = path.dropFirst(base.count).split(separator: "/").first else { return root.lastPathComponent }
        return String(first)
    }

    nonisolated static func aspect(_ root: URL) -> CGFloat {
        guard let width = configValue(root, "scWidth").flatMap(Double.init), let height = configValue(root, "scHeight").flatMap(Double.init),
              width > 0, height > 0 else { return 16.0 / 9.0 }
        return CGFloat(min(4, max(0.25, width / height)))
    }

    static func origin(_ game: NWPlayerGame) -> String {
        SHA256.hash(data: Data(game.relativePath.utf8)).prefix(8).map { String(format: "%02x", $0) }.joined()
    }

    static func topFolder(_ game: NWPlayerGame) -> URL? {
        guard let first = game.relativePath.split(separator: "/").first, game.relativePath.contains("/") else { return nil }
        return gamesFolder.appendingPathComponent(String(first), isDirectory: true)
    }

    nonisolated static func gameFolder(entry url: URL) -> URL? {
        guard url.lastPathComponent == entry else { return nil }
        let base = gamesFolder.standardizedFileURL.resolvingSymlinksInPath().path + "/"
        let path = url.standardizedFileURL.resolvingSymlinksInPath().path
        guard path.hasPrefix(base), let first = path.dropFirst(base.count).split(separator: "/").first, path.dropFirst(base.count).contains("/") else { return nil }
        return gamesFolder.appendingPathComponent(String(first), isDirectory: true)
    }

    @MainActor static let dataStore: WKWebsiteDataStore = WKWebsiteDataStore(forIdentifier: UUID(uuidString: "6E57D1A4-3F0B-4C1E-9A57-2B8E0C4D7F31")!)

    static func importItems(_ items: [URL]) async -> (added: Int, notes: [String]) {
        let target = gamesFolder
        let staging = FileManager.default.temporaryDirectory.appendingPathComponent("NWNovelImport", isDirectory: true)
        return await Task.detached(priority: .userInitiated) { () -> (added: Int, notes: [String]) in
            let fm = FileManager.default
            var added = 0, notes: [String] = []
            try? fm.createDirectory(at: target, withIntermediateDirectories: true)
            for item in items {
                let folder = isDirectory(item)
                let base = folder ? item.lastPathComponent : item.deletingPathExtension().lastPathComponent
                var source = item, work: URL?
                defer { if let work { try? fm.removeItem(at: work) } }
                if !folder {
                    let scratch = staging.appendingPathComponent(UUID().uuidString, isDirectory: true)
                    work = scratch
                    source = scratch.appendingPathComponent(base, isDirectory: true)
                    do {
                        try fm.createDirectory(at: source, withIntermediateDirectories: true)
                        try NWArchiveReader.extractTree(item, into: source)
                    } catch {
                        notes.append(item.lastPathComponent + ": " + error.localizedDescription)
                        continue
                    }
                }
                let roots = gameRoots(in: source, depth: searchDepth)
                if roots.isEmpty {
                    notes.append(L("%@: nessuna visual novel HTML5 trovata (index.html e cartella tyrano).", item.lastPathComponent))
                    continue
                }
                let prefix = source.standardizedFileURL.path + "/"
                for root in roots {
                    let path = root.standardizedFileURL.path
                    let inner = path.hasPrefix(prefix) ? path.dropFirst(prefix.count).split(separator: "/").first.map(String.init) : nil
                    let name = roots.count == 1 ? base : inner ?? base
                    let destination = target.appendingPathComponent(name, isDirectory: true)
                    if fm.fileExists(atPath: destination.path) {
                        notes.append(L("%@ è già nella libreria.", name))
                        continue
                    }
                    do {
                        try NWPS2Files.place(root, at: destination)
                        added += 1
                    } catch {
                        try? fm.removeItem(at: destination)
                        notes.append(name + ": " + error.localizedDescription)
                    }
                }
            }
            return (added, notes)
        }.value
    }
}

private final class ShellNovelPipe: @unchecked Sendable {
    private let lock = NSLock()
    private var live = true
    let turn = DispatchSemaphore(value: 0)
    var open: Bool { lock.lock(); defer { lock.unlock() }; return live }
    func close() { lock.lock(); live = false; lock.unlock(); turn.signal() }
}

@MainActor
private final class ShellNovelFiles: NSObject, WKURLSchemeHandler {
    let root: URL
    let host: String
    private var tasks: [Int: any WKURLSchemeTask] = [:]
    private var pipes: [Int: ShellNovelPipe] = [:]
    private var next = 0
    private let queue = DispatchQueue(label: "nw.novel.files", qos: .userInitiated, attributes: .concurrent)

    init(root: URL, host: String) {
        self.root = root.standardizedFileURL.resolvingSymlinksInPath()
        self.host = host
    }

    static let types: [String: String] = [
        "html": "text/html", "htm": "text/html", "js": "text/javascript", "mjs": "text/javascript", "css": "text/css", "json": "application/json",
        "ks": "text/plain", "tjs": "text/plain", "txt": "text/plain", "csv": "text/csv", "xml": "application/xml", "svg": "image/svg+xml",
        "png": "image/png", "jpg": "image/jpeg", "jpeg": "image/jpeg", "gif": "image/gif", "webp": "image/webp", "bmp": "image/bmp", "ico": "image/x-icon",
        "apng": "image/apng", "avif": "image/avif",
        "mp3": "audio/mpeg", "ogg": "audio/ogg", "oga": "audio/ogg", "opus": "audio/ogg", "m4a": "audio/mp4", "aac": "audio/aac", "wav": "audio/wav", "flac": "audio/flac",
        "mp4": "video/mp4", "m4v": "video/mp4", "webm": "video/webm", "ogv": "video/ogg", "mov": "video/quicktime",
        "woff": "font/woff", "woff2": "font/woff2", "ttf": "font/ttf", "otf": "font/otf", "wasm": "application/wasm",
    ]

    func webView(_ webView: WKWebView, start urlSchemeTask: any WKURLSchemeTask) {
        let id = next
        next += 1
        tasks[id] = urlSchemeTask
        guard let url = urlSchemeTask.request.url, url.host?.lowercased() == host else { reply(id, status: 403); return }
        let path = url.path
        if path == "/__nw/wait" {
            if let held = waiting { reply(held, status: 204) }
            waiting = id
            if !queued.isEmpty { send(queued.removeFirst()) }
            return
        }
        if path.hasPrefix("/__nw/") {
            let body = URLComponents(url: url, resolvingAgainstBaseURL: false)?.queryItems?.first { $0.name == "b" }?.value
            onPost?(String(path.dropFirst(6)), body.flatMap { try? JSONSerialization.jsonObject(with: Data($0.utf8), options: .fragmentsAllowed) } ?? NSNull())
            reply(id, status: 204)
            return
        }
        guard let file = resolve(path.isEmpty || path == "/" ? "/" + ShellNovelHost.entry : path) else { reply(id, status: 404); return }
        let ext = file.pathExtension.lowercased()
        let type = Self.types[ext] ?? "application/octet-stream"
        if file.deletingLastPathComponent().path == root.path, file.lastPathComponent.lowercased() == ShellNovelHost.entry {
            guard let page = try? Data(contentsOf: file) else { reply(id, status: 500); return }
            let data = Self.inject(bridge, into: page)
            respond(id, url: url, status: 200, headers: ["Content-Type": "text/html", "Content-Length": String(data.count), "Cache-Control": "no-store"])
            deliver(id, data, last: true)
            return
        }
        let size = ((try? FileManager.default.attributesOfItem(atPath: file.path))?[.size] as? NSNumber)?.uint64Value ?? 0
        var headers = ["Content-Type": type, "Accept-Ranges": "bytes", "Cache-Control": "no-cache"]
        var start: UInt64 = 0, length = size, status = 200
        if let range = urlSchemeTask.request.value(forHTTPHeaderField: "Range"), let part = Self.range(range, size: size) {
            start = part.lowerBound
            length = part.upperBound - part.lowerBound + 1
            status = 206
            headers["Content-Range"] = "bytes \(part.lowerBound)-\(part.upperBound)/\(size)"
        } else if urlSchemeTask.request.value(forHTTPHeaderField: "Range") != nil, size > 0 {
            reply(id, status: 416, headers: ["Content-Range": "bytes */\(size)"])
            return
        }
        headers["Content-Length"] = String(length)
        respond(id, url: url, status: status, headers: headers)
        guard length > 0 else { finish(id); return }
        stream(id, file: file, offset: start, length: length)
    }

    func webView(_ webView: WKWebView, stop urlSchemeTask: any WKURLSchemeTask) {
        guard let id = tasks.first(where: { $0.value === urlSchemeTask })?.key else { return }
        tasks[id] = nil
        if waiting == id { waiting = nil }
        pipes.removeValue(forKey: id)?.close()
    }

    var bridge = ""
    var onPost: ((String, Any) -> Void)?
    private var waiting: Int?
    private var queued: [[String: String]] = []

    func send(_ command: [String: String]) {
        guard let id = waiting, let task = tasks[id], let url = task.request.url, let data = try? JSONSerialization.data(withJSONObject: command) else {
            if let kind = command["c"], kind == "pause" || kind == "resume" { queued.removeAll { $0["c"] == "pause" || $0["c"] == "resume" } }
            queued.append(command)
            return
        }
        waiting = nil
        respond(id, url: url, status: 200, headers: ["Content-Type": "application/json", "Content-Length": String(data.count), "Cache-Control": "no-store"])
        deliver(id, data, last: true)
    }

    func cancelAll() {
        for pipe in pipes.values { pipe.close() }
        pipes.removeAll()
        tasks.removeAll()
        waiting = nil
        queued.removeAll()
    }

    private func resolve(_ path: String) -> URL? {
        let parts = path.split(separator: "/").map(String.init)
        guard !parts.isEmpty, !parts.contains(".."), !parts.contains(".") else { return nil }
        var current = root
        let fm = FileManager.default
        for part in parts {
            let direct = current.appendingPathComponent(part)
            if fm.fileExists(atPath: direct.path) { current = direct; continue }
            guard let names = try? fm.contentsOfDirectory(atPath: current.path),
                  let match = names.first(where: { $0.caseInsensitiveCompare(part) == .orderedSame }) else { return nil }
            current = current.appendingPathComponent(match)
        }
        let resolved = current.standardizedFileURL.resolvingSymlinksInPath()
        guard resolved.path.hasPrefix(root.path + "/"), !ShellNovelHost.isDirectory(resolved) else { return nil }
        return resolved
    }

    static func range(_ header: String, size: UInt64) -> ClosedRange<UInt64>? {
        guard size > 0, header.lowercased().hasPrefix("bytes="), !header.contains(",") else { return nil }
        let spec = header.dropFirst(6).trimmingCharacters(in: .whitespaces)
        let pieces = spec.split(separator: "-", maxSplits: 1, omittingEmptySubsequences: false).map { $0.trimmingCharacters(in: .whitespaces) }
        guard pieces.count == 2 else { return nil }
        if pieces[0].isEmpty {
            guard let tail = UInt64(pieces[1]), tail > 0 else { return nil }
            return (size - min(tail, size))...(size - 1)
        }
        guard let first = UInt64(pieces[0]), first < size else { return nil }
        let last = pieces[1].isEmpty ? size - 1 : min(UInt64(pieces[1]) ?? (size - 1), size - 1)
        return first <= last ? first...last : nil
    }

    static func inject(_ script: String, into page: Data) -> Data {
        let tag = Data(("<script>" + script + "</script>").utf8)
        let lower = Data(page.prefix(65_536).map { $0 >= 0x41 && $0 <= 0x5A ? $0 + 32 : $0 })
        guard let open = lower.range(of: Data("<head".utf8)), let close = lower[open.upperBound...].firstIndex(of: UInt8(ascii: ">")) else { return tag + page }
        var out = page
        out.insert(contentsOf: tag, at: close + 1)
        return out
    }

    private func respond(_ id: Int, url: URL, status: Int, headers: [String: String]) {
        guard let task = tasks[id], let response = HTTPURLResponse(url: url, statusCode: status, httpVersion: "HTTP/1.1", headerFields: headers) else { return }
        task.didReceive(response)
    }

    private func reply(_ id: Int, status: Int, headers: [String: String] = [:]) {
        guard let task = tasks[id], let url = task.request.url else { tasks[id] = nil; return }
        respond(id, url: url, status: status, headers: headers.merging(["Content-Length": "0"]) { a, _ in a })
        finish(id)
    }

    private func deliver(_ id: Int, _ data: Data, last: Bool) {
        guard let task = tasks[id] else { return }
        if !data.isEmpty { task.didReceive(data) }
        if last { finish(id) }
    }

    private func finish(_ id: Int) {
        pipes[id] = nil
        guard let task = tasks.removeValue(forKey: id) else { return }
        task.didFinish()
    }

    private func stream(_ id: Int, file: URL, offset: UInt64, length: UInt64) {
        let pipe = ShellNovelPipe()
        pipes[id] = pipe
        queue.async { [weak self] in
            let handle = try? FileHandle(forReadingFrom: file)
            defer { try? handle?.close() }
            var left = length
            if let handle, (try? handle.seek(toOffset: offset)) != nil {
                while left > 0, pipe.open {
                    guard let data = try? handle.read(upToCount: Int(min(left, 1 << 20))), !data.isEmpty else { break }
                    left -= UInt64(data.count)
                    let last = left == 0
                    DispatchQueue.main.async {
                        MainActor.assumeIsolated {
                            if pipe.open { self?.deliver(id, data, last: last) }
                            pipe.turn.signal()
                        }
                    }
                    pipe.turn.wait()
                }
            }
            guard left > 0 else { return }
            DispatchQueue.main.async {
                MainActor.assumeIsolated {
                    guard pipe.open, let self, let task = self.tasks.removeValue(forKey: id) else { return }
                    self.pipes[id] = nil
                    task.didFailWithError(URLError(.cannotOpenFile))
                }
            }
        }
    }
}

struct ShellNovelReading {
    var rows: [(text: String, boxes: [CGRect])] = []
    var area: CGRect?
    var stage: CGRect?

    init(_ value: Any?) {
        guard let body = value as? [String: Any] else { return }
        area = Self.rect(body["box"])
        stage = Self.rect(body["stage"])
        for row in body["rows"] as? [Any] ?? [] {
            guard let row = row as? [String: Any], let text = row["t"] as? String, let list = row["b"] as? [Any] else { continue }
            let boxes = list.compactMap(Self.rect)
            if boxes.count == (text as NSString).length, !boxes.isEmpty { rows.append((text, boxes)) }
        }
    }

    func framed(_ image: UIImage) -> (image: UIImage, reading: ShellNovelReading) {
        guard let stage, stage.width * stage.height < 0.97, let cg = image.cgImage else { return (image, self) }
        let pixels = CGRect(x: stage.minX * CGFloat(cg.width), y: stage.minY * CGFloat(cg.height),
                            width: stage.width * CGFloat(cg.width), height: stage.height * CGFloat(cg.height)).integral
        guard pixels.width >= 16, pixels.height >= 16, let cut = cg.cropping(to: pixels) else { return (image, self) }
        let unit = CGRect(x: 0, y: 0, width: 1, height: 1)
        func map(_ rect: CGRect) -> CGRect {
            CGRect(x: (rect.minX - stage.minX) / stage.width, y: (rect.minY - stage.minY) / stage.height,
                   width: rect.width / stage.width, height: rect.height / stage.height).intersection(unit)
        }
        var out = self
        out.stage = nil
        out.area = area.map(map).flatMap { $0.isNull || $0.isEmpty ? nil : $0 }
        out.rows = rows.map { ($0.text, $0.boxes.map(map)) }
        return (UIImage(cgImage: cut, scale: image.scale, orientation: image.imageOrientation), out)
    }

    static func rect(_ value: Any?) -> CGRect? {
        guard let list = value as? [Any], list.count == 4 else { return nil }
        let n = list.compactMap { ($0 as? NSNumber)?.doubleValue }
        guard n.count == 4, n.allSatisfy(\.isFinite) else { return nil }
        let rect = CGRect(x: n[0], y: n[1], width: n[2], height: n[3]).intersection(CGRect(x: 0, y: 0, width: 1, height: 1))
        return rect.isNull || rect.isEmpty ? nil : rect
    }
}

@MainActor
enum ShellNovelPlayer {
    static func launch(_ game: NWPlayerGame) { ShellNovelController.launch(game) }
    static var running: Bool { ShellNovelController.current != nil }
#if NW_TOOLS_DEV_IMPORT
    static func study() { ShellNovelController.current?.study() }
    static func close() { ShellNovelController.current?.close() }
    static func script(_ source: String) { ShellNovelController.current?.devScript(source) }
#endif
}

@MainActor
private final class ShellNovelController: UIViewController, WKNavigationDelegate, WKUIDelegate {
    static weak var current: ShellNovelController?

    static func launch(_ game: NWPlayerGame) {
        let state = ShellState.shared
        guard current == nil else { return }
        guard state.runningGame == nil, !state.stopping else {
            state.afterEndingPS2 { launch(game) }
            return
        }
        guard ShellNovelHost.isGameRoot(game.url.deletingLastPathComponent()) else {
            state.message = L("La cartella del gioco non contiene più index.html e la cartella tyrano.")
            return
        }
        guard let host = UIApplication.shared.shellTopController else { return }
        let controller = ShellNovelController(game: game)
        current = controller
        host.present(controller, animated: true)
    }

    let game: NWPlayerGame
    let gameTitle: String
    private let files: ShellNovelFiles
    private let aspect: CGFloat
    private var web: WKWebView?
    private var closeHost: UIHostingController<ShellGameIconButton>?
    private var studyHost: UIHostingController<ShellWayfinderButton>?
    private var observers: [NSObjectProtocol] = []
    private var studying = false
    private var inBackground = false
    private var closing = false
    private var pendingRead: (@MainActor (ShellNovelReading) -> Void)?
    private var readCount = 0
    private var page: URL { URL(string: "\(ShellNovelHost.scheme)://\(files.host)/\(ShellNovelHost.entry)")! }

    init(game: NWPlayerGame) {
        self.game = game
        let root = game.url.deletingLastPathComponent()
        gameTitle = game.title
        files = ShellNovelFiles(root: root, host: ShellNovelHost.origin(game))
        aspect = ShellNovelHost.aspect(root)
        super.init(nibName: nil, bundle: nil)
        modalPresentationStyle = .fullScreen
        files.bridge = Self.bridge
        files.onPost = { [weak self] kind, body in self?.received(kind, body) }
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    override var supportedInterfaceOrientations: UIInterfaceOrientationMask { .allButUpsideDown }
    override var prefersStatusBarHidden: Bool { true }
    override var prefersHomeIndicatorAutoHidden: Bool { true }

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = .black
        let config = WKWebViewConfiguration()
        config.websiteDataStore = ShellNovelHost.dataStore
        config.setURLSchemeHandler(files, forURLScheme: ShellNovelHost.scheme)
        config.allowsInlineMediaPlayback = true
        config.mediaTypesRequiringUserActionForPlayback = []
        config.preferences.javaScriptCanOpenWindowsAutomatically = false
        let web = WKWebView(frame: view.bounds, configuration: config)
        web.isOpaque = false
        web.backgroundColor = .black
        web.scrollView.backgroundColor = .black
        web.scrollView.isScrollEnabled = false
        web.scrollView.bounces = false
        web.scrollView.contentInsetAdjustmentBehavior = .never
        web.allowsLinkPreview = false
        web.allowsBackForwardNavigationGestures = false
        web.navigationDelegate = self
        web.uiDelegate = self
#if NW_TOOLS_DEV_IMPORT
        web.isInspectable = true
#endif
        view.addSubview(web)
        self.web = web

        let close = UIHostingController(rootView: ShellGameIconButton(symbol: "xmark", label: "Esci dal gioco", size: 40) { [weak self] in self?.confirmClose() })
        let study = UIHostingController(rootView: ShellWayfinderButton(size: 40) { [weak self] in self?.study() })
        for host in [close as UIViewController, study] {
            host.view.backgroundColor = .clear
            addChild(host)
            view.addSubview(host.view)
            host.didMove(toParent: self)
        }
        closeHost = close
        studyHost = study

        let center = NotificationCenter.default
        observers.append(center.addObserver(forName: UIApplication.willResignActiveNotification, object: nil, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated { self?.inBackground = true; self?.applyPause() }
        })
        observers.append(center.addObserver(forName: UIApplication.didBecomeActiveNotification, object: nil, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated { self?.inBackground = false; self?.applyPause() }
        })

        Task { [weak self] in
            let rules = try? await WKContentRuleListStore.default().compileContentRuleList(forIdentifier: "nw.novel.offline", encodedContentRuleList: Self.offline)
            guard let self, !self.closing, let web = self.web else { return }
            if let rules { web.configuration.userContentController.add(rules) }
            web.load(URLRequest(url: self.page))
        }
    }

    override func viewDidLayoutSubviews() {
        super.viewDidLayoutSubviews()
        let safe = view.bounds.inset(by: view.safeAreaInsets)
        guard safe.width > 0, safe.height > 0 else { return }
        let band: CGFloat = 56, button: CGFloat = 44
        let fitted = fit(aspect: aspect, in: safe)
        var area = safe
        let closeCenter: CGPoint, studyCenter: CGPoint
        if safe.width > safe.height {
            if fitted.minX - safe.minX < band { area = safe.insetBy(dx: band, dy: 0) }
            closeCenter = CGPoint(x: safe.minX + band / 2, y: safe.minY + band / 2)
            studyCenter = CGPoint(x: safe.maxX - band / 2, y: safe.minY + band / 2)
        } else {
            if fitted.minY - safe.minY < band { area = CGRect(x: safe.minX, y: safe.minY + band, width: safe.width, height: safe.height - band) }
            closeCenter = CGPoint(x: safe.minX + band / 2, y: safe.minY + band / 2)
            studyCenter = CGPoint(x: safe.maxX - band / 2, y: safe.minY + band / 2)
        }
        web?.frame = area
        closeHost?.view.frame = CGRect(x: closeCenter.x - button / 2, y: closeCenter.y - button / 2, width: button, height: button)
        studyHost?.view.frame = CGRect(x: studyCenter.x - button / 2, y: studyCenter.y - button / 2, width: button, height: button)
    }

    private func fit(aspect: CGFloat, in rect: CGRect) -> CGRect {
        let width = min(rect.width, rect.height * aspect), height = width / aspect
        return CGRect(x: rect.midX - width / 2, y: rect.midY - height / 2, width: width, height: height)
    }

    private func received(_ kind: String, _ body: Any) {
        switch kind {
        case "text":
            let done = pendingRead
            pendingRead = nil
            done?(ShellNovelReading(body))
#if NW_TOOLS_DEV_IMPORT
        case "js":
            try? String(describing: body).write(to: NWStorage.documents.appendingPathComponent("nw-vn-js.txt"), atomically: true, encoding: .utf8)
#endif
        default: break
        }
    }

    private func applyPause() {
        guard let web, !closing else { return }
        let paused = studying || inBackground
        web.setAllMediaPlaybackSuspended(paused)
        files.send(["c": paused ? "pause" : "resume"])
    }

    func study() {
        guard let web, !studying, !closing, presentedViewController == nil else { return }
        studying = true
        applyPause()
        let shot = WKSnapshotConfiguration()
        shot.afterScreenUpdates = false
        web.takeSnapshot(with: shot) { [weak self] image, _ in
            guard let self else { return }
            self.read { reading in
                guard !self.closing else { self.studying = false; return }
                guard let image else {
                    self.studying = false
                    self.applyPause()
                    ShellState.shared.message = L("Non riesco a catturare l'immagine del gioco.")
                    return
                }
                let framed = reading.framed(image)
                ShellStudy.open(image: framed.image, gameText: framed.reading.rows, area: framed.reading.area, from: self) { self.studyClosed() }
            }
        }
    }

    private func read(_ done: @escaping @MainActor (ShellNovelReading) -> Void) {
        pendingRead?(ShellNovelReading(nil))
        pendingRead = done
        readCount += 1
        let count = readCount
        files.send(["c": "read"])
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.6) { [weak self] in
            MainActor.assumeIsolated {
                guard let self, self.readCount == count, self.pendingRead != nil else { return }
                self.files.send(["c": "read"])
            }
        }
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.5) { [weak self] in
            MainActor.assumeIsolated {
                guard let self, self.readCount == count, let late = self.pendingRead else { return }
                self.pendingRead = nil
                late(ShellNovelReading(nil))
            }
        }
    }

#if NW_TOOLS_DEV_IMPORT
    func devScript(_ source: String) { files.send(["c": "js", "s": source]) }
#endif

    private func studyClosed() {
        guard studying else { return }
        studying = false
        applyPause()
    }

    private func confirmClose() {
        guard !closing, presentedViewController == nil else { return }
        let alert = UIAlertController(title: L("Esci dal gioco"), message: L("Il gioco aperto verrà chiuso. I progressi non salvati andranno persi."), preferredStyle: .alert)
        alert.addAction(UIAlertAction(title: L("Annulla"), style: .cancel))
        alert.addAction(UIAlertAction(title: L("Esci"), style: .destructive) { [weak self] _ in self?.close() })
        present(alert, animated: true)
    }

    func close() {
        guard !closing else { return }
        closing = true
        for observer in observers { NotificationCenter.default.removeObserver(observer) }
        observers.removeAll()
        if let web {
            web.stopLoading()
            web.setAllMediaPlaybackSuspended(true)
        }
        files.cancelAll()
        let finish = { [weak self] in
            self?.web?.removeFromSuperview()
            self?.web = nil
            if Self.current === self { Self.current = nil }
        }
        if let presenter = presentingViewController { presenter.dismiss(animated: true, completion: finish) } else { finish() }
    }

    override func viewDidDisappear(_ animated: Bool) {
        super.viewDidDisappear(animated)
        if presentingViewController == nil, !closing { close() }
    }

    func webView(_ webView: WKWebView, decidePolicyFor action: WKNavigationAction, decisionHandler: @escaping @MainActor (WKNavigationActionPolicy) -> Void) {
        guard let url = action.request.url else { decisionHandler(.cancel); return }
        let scheme = url.scheme?.lowercased() ?? ""
        let own = scheme == ShellNovelHost.scheme && url.host?.lowercased() == files.host
        decisionHandler(own || ["about", "data", "blob"].contains(scheme) ? .allow : .cancel)
    }

    func webViewWebContentProcessDidTerminate(_ webView: WKWebView) {
        guard !closing else { return }
        webView.load(URLRequest(url: page))
    }

    func webView(_ webView: WKWebView, createWebViewWith configuration: WKWebViewConfiguration, for navigationAction: WKNavigationAction, windowFeatures: WKWindowFeatures) -> WKWebView? { nil }

    func webView(_ webView: WKWebView, runJavaScriptAlertPanelWithMessage message: String, initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping @MainActor () -> Void) {
        let alert = UIAlertController(title: gameTitle, message: message, preferredStyle: .alert)
        alert.addAction(UIAlertAction(title: L("OK"), style: .default) { _ in completionHandler() })
        guard presentedViewController == nil, !closing else { completionHandler(); return }
        present(alert, animated: true)
    }

    func webView(_ webView: WKWebView, runJavaScriptConfirmPanelWithMessage message: String, initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping @MainActor (Bool) -> Void) {
        let alert = UIAlertController(title: gameTitle, message: message, preferredStyle: .alert)
        alert.addAction(UIAlertAction(title: L("Annulla"), style: .cancel) { _ in completionHandler(false) })
        alert.addAction(UIAlertAction(title: L("OK"), style: .default) { _ in completionHandler(true) })
        guard presentedViewController == nil, !closing else { completionHandler(false); return }
        present(alert, animated: true)
    }

    func webView(_ webView: WKWebView, runJavaScriptTextInputPanelWithPrompt prompt: String, defaultText: String?, initiatedByFrame frame: WKFrameInfo, completionHandler: @escaping @MainActor (String?) -> Void) {
        let alert = UIAlertController(title: gameTitle, message: prompt, preferredStyle: .alert)
        alert.addTextField { $0.text = defaultText }
        alert.addAction(UIAlertAction(title: L("Annulla"), style: .cancel) { _ in completionHandler(nil) })
        alert.addAction(UIAlertAction(title: L("OK"), style: .default) { [weak alert] _ in completionHandler(alert?.textFields?.first?.text ?? "") })
        guard presentedViewController == nil, !closing else { completionHandler(nil); return }
        present(alert, animated: true)
    }

    static let offline = """
    [{"trigger":{"url-filter":".*"},"action":{"type":"block"}},
     {"trigger":{"url-filter":"^nwvn:"},"action":{"type":"ignore-previous-rules"}},
     {"trigger":{"url-filter":"^data:"},"action":{"type":"ignore-previous-rules"}},
     {"trigger":{"url-filter":"^blob:"},"action":{"type":"ignore-previous-rules"}},
     {"trigger":{"url-filter":"^about:"},"action":{"type":"ignore-previous-rules"}}]
    """

    static var bridge: String {
#if NW_TOOLS_DEV_IMPORT
        core.replacingOccurrences(of: "NW_DEV_HOOK", with: "else if(m.c==='js'){var v;try{v=String((0,eval)(m.s));}catch(e){v='error: '+e;}send('js',v);}")
#else
        core.replacingOccurrences(of: "NW_DEV_HOOK", with: "")
#endif
    }

    private static let core = #"""
    (function(){
    if(window.__nwNovel)return;
    var N={},held=[];
    function send(kind,body){try{var x=new XMLHttpRequest();x.open('GET','/__nw/'+kind+'?b='+encodeURIComponent(JSON.stringify(body)),true);x.send();}catch(e){}}
    function shown(e){
    if(!e||!e.getClientRects||!e.getClientRects().length)return false;
    for(var n=e;n&&n.nodeType===1;n=n.parentElement){var s=getComputedStyle(n);if(s.display==='none'||s.visibility==='hidden'||parseFloat(s.opacity)<0.05)return false;}
    return true;
    }
    function q(v){return Math.round(v*100000)/100000;}
    function rows(el){
    var out=[],cur=null,W=window.innerWidth||1,H=window.innerHeight||1;
    var vertical=(getComputedStyle(el).writingMode||'').indexOf('vertical')>=0||!!el.querySelector('.vertical_text');
    var range=document.createRange(),walk=document.createTreeWalker(el,NodeFilter.SHOW_TEXT,null),node,seen=null,ok=true;
    while((node=walk.nextNode())){
    var p=node.parentElement;
    if(p&&p.closest&&p.closest('rt,rp,script,style'))continue;
    if(p!==seen){seen=p;ok=shown(p);}
    if(!ok)continue;
    var s=node.nodeValue||'';
    for(var i=0;i<s.length;){
    var c=s.charCodeAt(i),n=(c>=0xD800&&c<0xDC00&&i+1<s.length)?2:1,ch=s.substr(i,n);
    range.setStart(node,i);range.setEnd(node,i+n);i+=n;
    var r=range.getBoundingClientRect();
    if(r.width<0.5&&r.height<0.5)continue;
    if(/^\s+$/.test(ch)&&!cur)continue;
    var key=vertical?r.left+r.width/2:r.top+r.height/2,size=Math.max(1,vertical?r.width:r.height);
    if(!cur||Math.abs(key-cur.k)>Math.max(size,cur.s)*0.6){cur={k:key,s:size,t:'',b:[]};out.push(cur);}
    cur.t+=ch;
    var box=[q(r.left/W),q(r.top/H),q(r.width/W),q(r.height/H)];
    for(var j=0;j<n;j++)cur.b.push(box);
    }
    }
    return out.map(function(x){var t=x.t,b=x.b;while(t.length&&/\s/.test(t.charAt(t.length-1))){t=t.slice(0,-1);b.pop();}return {t:t,b:b};}).filter(function(x){return x.t.length>0;});
    }
    function layers(){
    var list=[],k=window.TYRANO&&TYRANO.kag;
    try{if(k&&k.getMessageInnerLayer){var j=k.getMessageInnerLayer();for(var i=0;j&&i<j.length;i++)list.push(j[i]);}}catch(e){}
    var all=document.querySelectorAll('.message_inner');
    for(var i=0;i<all.length;i++)if(list.indexOf(all[i])<0)list.push(all[i]);
    return list;
    }
    function frame(el){
    var layer=(el.closest&&el.closest('.layer'))||el.parentElement,o=layer&&layer.querySelector('.message_outer');
    var t=(o&&shown(o))?o:el,r=t.getBoundingClientRect(),W=window.innerWidth||1,H=window.innerHeight||1;
    return [q(r.left/W),q(r.top/H),q(r.width/W),q(r.height/H)];
    }
    N.read=function(){
    var list=layers();
    var b=document.getElementById('tyrano_base'),st=null,W=window.innerWidth||1,H=window.innerHeight||1;
    if(b){var g=b.getBoundingClientRect(),x0=Math.max(0,g.left),y0=Math.max(0,g.top),x1=Math.min(W,g.right),y1=Math.min(H,g.bottom);if(x1>x0&&y1>y0)st=[q(x0/W),q(y0/H),q((x1-x0)/W),q((y1-y0)/H)];}
    for(var i=0;i<list.length;i++){var el=list[i];if(!shown(el))continue;var r=rows(el);if(r.length)return {rows:r,box:frame(el),stage:st};}
    return {rows:[],box:null,stage:st};
    };
    N.pause=function(){
    try{if(window.Howler&&Howler.ctx&&Howler.ctx.state==='running'){Howler.ctx.suspend();N.ctx=1;}}catch(e){}
    var m=document.querySelectorAll('audio,video');held=[];
    for(var i=0;i<m.length;i++)if(!m[i].paused){held.push(m[i]);try{m[i].pause();}catch(e){}}
    };
    N.resume=function(){
    try{if(N.ctx&&window.Howler&&Howler.ctx)Howler.ctx.resume();}catch(e){}
    N.ctx=0;
    for(var i=0;i<held.length;i++){try{held[i].play();}catch(e){}}
    held=[];
    };
    function run(m){
    if(m.c==='read'){var v;try{v=N.read();}catch(e){v={rows:[],box:null};}send('text',v);}
    else if(m.c==='pause')N.pause();
    else if(m.c==='resume')N.resume();
    NW_DEV_HOOK
    }
    function wait(){
    var x=new XMLHttpRequest();
    x.open('GET','/__nw/wait?'+Date.now(),true);
    x.onload=function(){var m=null;try{m=x.status===200?JSON.parse(x.responseText):null;}catch(e){}if(m)run(m);setTimeout(wait,0);};
    x.onerror=function(){setTimeout(wait,1000);};
    x.send();
    }
    window.__nwNovel=N;
    wait();
    })();
    """#
}

#if NW_TOOLS_DEV_IMPORT
@MainActor
enum ShellNovelDev {
    private static var documents: URL { NWStorage.documents }

    static func run(_ verb: String, _ argument: String) {
        switch verb {
        case "vnimport":
            Task { @MainActor in
                await ShellImportCenter.importRouted([documents.appendingPathComponent(argument)], chosen: argument.hasPrefix("any/") ? nil : .vn)
                list()
            }
        case "vnlist": list()
        case "vn":
            guard let game = NWPlayerLibrary.games().first(where: { $0.system == .vn && ($0.title == argument || $0.relativePath.hasPrefix(argument + "/")) }) else { return }
            ShellLibraryMemory.played(game.id)
            ShellNovelPlayer.launch(game)
        case "vnjs":
            try? FileManager.default.removeItem(at: documents.appendingPathComponent("nw-vn-js.txt"))
            ShellNovelPlayer.script(argument)
        case "vnstudy": ShellNovelPlayer.study()
        case "vnstudyclose": ShellStudy.devClose()
        case "vnclose": ShellNovelPlayer.close()
        default: break
        }
    }

    private static func list() {
        let games = NWPlayerLibrary.games().filter { $0.system == .vn }.map { ["title": $0.title, "path": $0.relativePath, "id": $0.id] }
        if let data = try? JSONSerialization.data(withJSONObject: ["games": games, "notice": ShellState.shared.notice?.text ?? "", "message": ShellState.shared.message ?? ""], options: [.prettyPrinted, .sortedKeys]) {
            try? data.write(to: documents.appendingPathComponent("nw-vn.json"))
        }
    }
}
#endif
