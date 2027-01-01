// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation
import CryptoKit
import Darwin

enum NW3DSCacheSeeds {
    private struct Entry: Codable { let path: String; let bytes: UInt64; let sha256: String }
    private struct Seed: Codable {
        let schema: Int; let sourceRunID: String; let gameFilename: String; let engineSHA: String
        let cacheCheckpointSucceeded: Bool; let files: [Entry]; let manifestSHA256: String
    }
    private static var fm: FileManager { FileManager() }
    private static let limit: UInt64 = 256 * 1024 * 1024
    private static func invalid(_ reason: String) -> NSError {
        NSError(domain: "NW3DSCacheSeeds", code: 1, userInfo: [NSLocalizedDescriptionKey: reason])
    }
    private static func uuid(_ value: String) throws -> String {
        guard let id = UUID(uuidString: value)?.uuidString.lowercased(), value.lowercased() == id else { throw invalid("Invalid benchmark UUID") }; return id
    }
    private static func identity(_ game: String, _ engine: String) throws {
        guard !game.isEmpty, game.count <= 240, game != ".", game != "..", !game.contains("/"), !game.contains("\\"), !game.contains(":"), game.rangeOfCharacter(from: .controlCharacters) == nil,
              engine.count == 64, engine.utf8.allSatisfy({ (48...57).contains($0) || (97...102).contains($0) }) else { throw invalid("Invalid game or engine identity") }
    }
    private static func checked(_ url: URL, documents: URL) throws -> URL {
        let original = documents.standardizedFileURL, root = original.resolvingSymlinksInPath().standardizedFileURL
        let parts = url.standardizedFileURL.pathComponents
        let prefix = parts.starts(with: original.pathComponents) ? original.pathComponents : root.pathComponents
        guard parts.starts(with: prefix), parts.count > prefix.count else { throw invalid("Path outside Documents") }
        var current = root
        for component in parts.dropFirst(prefix.count) {
            guard component != ".", component != "..", !component.isEmpty else { throw invalid("Unsafe path component") }
            current.appendPathComponent(component)
            var info = stat()
            if lstat(current.path, &info) == 0 {
                guard (info.st_mode & S_IFMT) != S_IFLNK else { throw invalid("Symbolic link in cache path") }
            } else if errno != ENOENT { throw invalid("Cannot inspect cache path") }
        }
        guard current.resolvingSymlinksInPath().standardizedFileURL == current else { throw invalid("Cache path escapes canonical root") }; return current
    }
    private static func fileURL(_ path: String, root: URL, documents: URL) throws -> URL {
        let parts = path.split(separator: "/", omittingEmptySubsequences: false)
        guard !path.isEmpty, path.utf8.count <= 1024, !path.contains("\\"), !path.contains(":"), path.rangeOfCharacter(from: .controlCharacters) == nil,
              parts.allSatisfy({ !$0.isEmpty && $0 != "." && $0 != ".." }) else { throw invalid("Unsafe manifest path") }
        return try checked(root.appendingPathComponent(path), documents: documents)
    }
    private static func hash(_ url: URL, maximum: UInt64 = limit) throws -> (UInt64, String) {
        let descriptor = open(url.path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)
        guard descriptor >= 0 else { throw invalid("Cache file unreadable") }
        let handle = FileHandle(fileDescriptor: descriptor, closeOnDealloc: true); defer { try? handle.close() }
        var info = stat()
        guard fstat(descriptor, &info) == 0, (info.st_mode & S_IFMT) == S_IFREG, info.st_size >= 0, UInt64(info.st_size) <= maximum else { throw invalid("Cache file is not bounded regular data") }
        var digest = SHA256(), count: UInt64 = 0
        while let data = try handle.read(upToCount: 1024 * 1024), !data.isEmpty {
            count += UInt64(data.count); guard count <= maximum else { throw invalid("Cache file exceeds limit") }; digest.update(data: data)
        }
        guard count == UInt64(info.st_size) else { throw invalid("Cache changed while reading") }
        return (count, digest.finalize().map { String(format: "%02x", $0) }.joined())
    }
    private static func encoded<T: Encodable>(_ value: T) throws -> Data {
        let encoder = JSONEncoder(); encoder.outputFormatting = [.sortedKeys, .withoutEscapingSlashes]; return try encoder.encode(value)
    }
    private static func manifestHash(_ entries: [Entry]) throws -> String {
        SHA256.hash(data: try encoded(entries)).map { String(format: "%02x", $0) }.joined()
    }
    private static func metadataData(_ url: URL) throws -> Data {
        let descriptor = open(url.path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)
        guard descriptor >= 0 else { throw invalid("Seed metadata unreadable") }
        let handle = FileHandle(fileDescriptor: descriptor, closeOnDealloc: true); defer { try? handle.close() }
        var info = stat(); let maximum = 8 * 1024 * 1024
        guard fstat(descriptor, &info) == 0, (info.st_mode & S_IFMT) == S_IFREG, info.st_size > 0, info.st_size <= maximum else { throw invalid("Invalid metadata size/type") }
        var result = Data()
        while let part = try handle.read(upToCount: 1024 * 1024), !part.isEmpty {
            guard result.count + part.count <= maximum else { throw invalid("Metadata exceeds limit") }; result.append(part)
        }
        return result
    }
    private static func scan(_ shaders: URL, documents: URL) throws -> [Entry] {
        var entries = [Entry](), total: UInt64 = 0, enumerationError: Error?
        guard let enumerator = fm.enumerator(at: shaders, includingPropertiesForKeys: [.isRegularFileKey, .isDirectoryKey, .isSymbolicLinkKey], options: [], errorHandler: { _, error in enumerationError = error; return false }) else { throw invalid("Missing shader cache") }
        for case let url as URL in enumerator {
            let item = try checked(url, documents: documents), values = try item.resourceValues(forKeys: [.isRegularFileKey, .isDirectoryKey, .isSymbolicLinkKey])
            guard values.isSymbolicLink != true else { throw invalid("Symlink in shader cache") }
            if values.isDirectory == true { continue }
            guard values.isRegularFile == true, entries.count < 4096 else { throw invalid("Invalid cache file or file-count limit") }
            let relative = item.pathComponents.dropFirst(shaders.pathComponents.count).joined(separator: "/")
            _ = try fileURL(relative, root: shaders, documents: documents)
            let (bytes, sha) = try hash(item, maximum: limit - total); total += bytes
            entries.append(Entry(path: relative, bytes: bytes, sha256: sha))
        }
        if let error = enumerationError { throw error }
        guard !entries.isEmpty else { throw invalid("Empty shader cache") }; return entries.sorted { $0.path < $1.path }
    }
    private static func report(_ seed: Seed, installed: Bool) -> [String: Any] {
        ["shaderCacheSeedID": seed.sourceRunID, "shaderCacheSeedSourceRunID": seed.sourceRunID,
         "shaderCacheSeedManifestSHA256": seed.manifestSHA256, "shaderCacheSeedFiles": seed.files.count,
         "shaderCacheSeedBytes": seed.files.reduce(UInt64(0)) { $0 + $1.bytes },
         "shaderCacheSeedInstalled": installed, "shaderCacheSeedPublished": !installed]
    }
    static func publish(runID: String, gameFilename: String, engineSHA: String, userURL: URL, cacheCheckpointSucceeded: Bool) throws -> [String: Any] {
        let id = try uuid(runID); try identity(gameFilename, engineSHA)
        guard cacheCheckpointSucceeded else { throw invalid("A successful paused cache checkpoint is required") }
        let run = userURL.deletingLastPathComponent(), benchmarks = run.deletingLastPathComponent(), threeDS = benchmarks.deletingLastPathComponent(), documents = threeDS.deletingLastPathComponent()
        guard userURL.lastPathComponent == "User", run.lastPathComponent == id, benchmarks.lastPathComponent == "Benchmarks", threeDS.lastPathComponent == "3DS" else { throw invalid("Only isolated benchmark caches may be published") }
        let root = try checked(run, documents: documents), shaders = try checked(userURL.appendingPathComponent("Azahar/shaders"), documents: documents)
        let files = try scan(shaders, documents: documents)
        let seed = Seed(schema: 1, sourceRunID: id, gameFilename: gameFilename, engineSHA: engineSHA, cacheCheckpointSucceeded: true, files: files, manifestSHA256: try manifestHash(files))
        let metadata = try checked(root.appendingPathComponent("ShaderCacheSeed.json"), documents: documents)
        try encoded(seed).write(to: metadata, options: .atomic); return report(seed, installed: false)
    }
    static func install(seedID: String, gameFilename: String, engineSHA: String, documentsURL: URL, destinationUserURL: URL) throws -> [String: Any] {
        let id = try uuid(seedID); try identity(gameFilename, engineSHA)
        let benchmarks = documentsURL.appendingPathComponent("3DS/Benchmarks"), source = try checked(benchmarks.appendingPathComponent(id), documents: documentsURL)
        let destination = try checked(destinationUserURL, documents: documentsURL), destRun = destination.deletingLastPathComponent()
        guard destination.lastPathComponent == "User", destRun.deletingLastPathComponent() == (try checked(benchmarks, documents: documentsURL)), try uuid(destRun.lastPathComponent) != id else { throw invalid("Destination must be a fresh separate benchmark User") }
        let metadata = try checked(source.appendingPathComponent("ShaderCacheSeed.json"), documents: documentsURL)
        let seed = try JSONDecoder().decode(Seed.self, from: metadataData(metadata))
        guard seed.schema == 1, seed.sourceRunID == id, seed.gameFilename == gameFilename, seed.engineSHA == engineSHA, seed.cacheCheckpointSucceeded,
              !seed.files.isEmpty, seed.files.count <= 4096, seed.files.map(\.path) == seed.files.map(\.path).sorted(), Set(seed.files.map(\.path)).count == seed.files.count,
              seed.manifestSHA256 == (try manifestHash(seed.files)) else { throw invalid("Seed identity or manifest mismatch") }
        var total: UInt64 = 0
        for entry in seed.files { guard entry.bytes <= limit - total else { throw invalid("Seed exceeds size limit") }; total += entry.bytes }
        let target = try checked(destination.appendingPathComponent("Azahar/shaders"), documents: documentsURL)
        if fm.fileExists(atPath: target.path) { guard try fm.contentsOfDirectory(atPath: target.path).isEmpty else { throw invalid("Destination shader directory must be fresh") } }
        let stage = try checked(target.deletingLastPathComponent().appendingPathComponent("shaders.seed-" + UUID().uuidString.lowercased()), documents: documentsURL)
        try fm.createDirectory(at: stage, withIntermediateDirectories: true); defer { try? fm.removeItem(at: stage) }
        let sourceShaders = try checked(source.appendingPathComponent("User/Azahar/shaders"), documents: documentsURL)
        for entry in seed.files {
            let from = try fileURL(entry.path, root: sourceShaders, documents: documentsURL), to = try fileURL(entry.path, root: stage, documents: documentsURL)
            let original = try hash(from); guard original.0 == entry.bytes, original.1 == entry.sha256 else { throw invalid("Seed file changed or was tampered with") }
            try fm.createDirectory(at: to.deletingLastPathComponent(), withIntermediateDirectories: true); try fm.copyItem(at: from, to: to)
            let copied = try hash(to); guard copied.0 == entry.bytes, copied.1 == entry.sha256 else { throw invalid("Copied seed hash mismatch") }
        }
        if fm.fileExists(atPath: target.path) { try fm.removeItem(at: target) }
        try fm.moveItem(at: stage, to: target); return report(seed, installed: true)
    }
}
