// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Compression
import CryptoKit
import Foundation

enum ShellZipError: Error, Equatable, CustomStringConvertible {
    case notZip
    case unsupported(String)
    case corrupt(String)
    case io(String)
    var description: String {
        switch self {
        case .notZip: return "not a ZIP file"
        case .unsupported(let what): return "unsupported ZIP feature: \(what)"
        case .corrupt(let what): return "damaged ZIP: \(what)"
        case .io(let what): return "I/O: \(what)"
        }
    }
}

struct ShellCRC32 {
    static let tables: [UInt32] = {
        var t = [UInt32](repeating: 0, count: 8 * 256)
        for i in 0..<256 {
            var c = UInt32(i)
            for _ in 0..<8 { c = (c & 1) != 0 ? 0xEDB8_8320 ^ (c >> 1) : c >> 1 }
            t[i] = c
        }
        for i in 0..<256 {
            for k in 1..<8 { let p = t[(k - 1) * 256 + i]; t[k * 256 + i] = (p >> 8) ^ t[Int(p & 0xFF)] }
        }
        return t
    }()
    private var state: UInt32 = 0xFFFF_FFFF
    var value: UInt32 { state ^ 0xFFFF_FFFF }

    mutating func update(_ buffer: UnsafeRawBufferPointer) {
        guard var p = buffer.baseAddress?.assumingMemoryBound(to: UInt8.self) else { return }
        var n = buffer.count
        var c = state
        Self.tables.withUnsafeBufferPointer { t in
            while n >= 8 {
                let a = c ^ (UInt32(p[0]) | UInt32(p[1]) << 8 | UInt32(p[2]) << 16 | UInt32(p[3]) << 24)
                let b = UInt32(p[4]) | UInt32(p[5]) << 8 | UInt32(p[6]) << 16 | UInt32(p[7]) << 24
                c = t[7 * 256 + Int(a & 0xFF)] ^ t[6 * 256 + Int((a >> 8) & 0xFF)] ^ t[5 * 256 + Int((a >> 16) & 0xFF)] ^ t[4 * 256 + Int(a >> 24)]
                  ^ t[3 * 256 + Int(b & 0xFF)] ^ t[2 * 256 + Int((b >> 8) & 0xFF)] ^ t[256 + Int((b >> 16) & 0xFF)] ^ t[Int(b >> 24)]
                p += 8; n -= 8
            }
            while n > 0 { c = t[Int((c ^ UInt32(p[0])) & 0xFF)] ^ (c >> 8); p += 1; n -= 1 }
        }
        state = c
    }
    mutating func update(_ data: Data) { data.withUnsafeBytes { update($0) } }
    static func of(_ data: Data) -> UInt32 { var c = ShellCRC32(); c.update(data); return c.value }
}

extension SHA256Digest {
    var shellHex: String { map { String(format: "%02x", $0) }.joined() }
}

final class ShellDeflateStream {
    private let stream = UnsafeMutablePointer<compression_stream>.allocate(capacity: 1)
    private let output: UnsafeMutablePointer<UInt8>
    private let outputSize = 1 << 16
    private var open = false

    init(encode: Bool) throws {
        output = .allocate(capacity: outputSize)
        guard compression_stream_init(stream, encode ? COMPRESSION_STREAM_ENCODE : COMPRESSION_STREAM_DECODE, COMPRESSION_ZLIB) == COMPRESSION_STATUS_OK else {
            output.deallocate(); stream.deallocate()
            throw ShellZipError.io("compression stream")
        }
        open = true
    }
    deinit {
        if open { compression_stream_destroy(stream) }
        stream.deallocate(); output.deallocate()
    }

    @discardableResult
    func process(_ input: UnsafeRawBufferPointer, final: Bool, sink: (UnsafeRawBufferPointer) throws -> Void) throws -> Bool {
        stream.pointee.src_ptr = UnsafePointer(input.baseAddress?.assumingMemoryBound(to: UInt8.self) ?? UnsafePointer(output))
        stream.pointee.src_size = input.count
        while true {
            stream.pointee.dst_ptr = output
            stream.pointee.dst_size = outputSize
            let before = stream.pointee.src_size
            let status = compression_stream_process(stream, final ? Int32(COMPRESSION_STREAM_FINALIZE.rawValue) : 0)
            let produced = outputSize - stream.pointee.dst_size
            if produced > 0 { try sink(UnsafeRawBufferPointer(start: output, count: produced)) }
            switch status {
            case COMPRESSION_STATUS_END: return true
            case COMPRESSION_STATUS_OK:
                if stream.pointee.dst_size == 0 { continue }
                if produced == 0 && stream.pointee.src_size == before { return false }
                if stream.pointee.src_size == 0 && !final { return false }
            default: throw ShellZipError.corrupt("deflate stream")
            }
        }
    }
}

final class ShellFileInput {
    let handle: FileHandle
    let size: UInt64
    init(url: URL) throws {
        do { handle = try FileHandle(forReadingFrom: url) } catch { throw ShellZipError.io("open \(url.lastPathComponent)") }
        size = (try? handle.seekToEnd()) ?? 0
    }
    deinit { try? handle.close() }
    func read(at offset: UInt64, count: Int) throws -> Data {
        guard offset <= size, count >= 0, UInt64(count) <= size - offset else { throw ShellZipError.corrupt("read past the end") }
        if count == 0 { return Data() }
        do {
            try handle.seek(toOffset: offset)
            guard let data = try handle.read(upToCount: count), data.count == count else { throw ShellZipError.corrupt("short read") }
            return data
        } catch let error as ShellZipError { throw error } catch { throw ShellZipError.io("read") }
    }
    func stream(at offset: UInt64, count: UInt64, chunk: Int = 1 << 20, _ body: (Data) throws -> Void) throws {
        guard offset <= size, count <= size - offset else { throw ShellZipError.corrupt("entry past the end") }
        do { try handle.seek(toOffset: offset) } catch { throw ShellZipError.io("seek") }
        var left = count
        while left > 0 {
            let n = Int(min(UInt64(chunk), left))
            let piece: Data
            do { piece = try handle.read(upToCount: n) ?? Data() } catch { throw ShellZipError.io("read") }
            guard piece.count == n else { throw ShellZipError.corrupt("short read") }
            try body(piece)
            left -= UInt64(n)
        }
    }
}

private func le16(_ v: UInt16) -> [UInt8] { [UInt8(v & 0xFF), UInt8(v >> 8)] }
private func le32(_ v: UInt32) -> [UInt8] { [UInt8(v & 0xFF), UInt8((v >> 8) & 0xFF), UInt8((v >> 16) & 0xFF), UInt8(v >> 24)] }
private func le64(_ v: UInt64) -> [UInt8] { le32(UInt32(v & 0xFFFF_FFFF)) + le32(UInt32(v >> 32)) }
private extension Data {
    func u16(_ o: Int) -> UInt16 { UInt16(self[startIndex + o]) | UInt16(self[startIndex + o + 1]) << 8 }
    func u32(_ o: Int) -> UInt32 { UInt32(u16(o)) | UInt32(u16(o + 2)) << 16 }
    func u64(_ o: Int) -> UInt64 { UInt64(u32(o)) | UInt64(u32(o + 4)) << 32 }
}

final class ShellZipWriter {
    enum Method: UInt16 { case store = 0, deflate = 8 }
    struct Written { let name: String; let size: UInt64; let crc32: UInt32; let sha256: String }

    private struct Central { let name: [UInt8]; let method: Method; let crc: UInt32; let compressed: UInt64; let size: UInt64; let offset: UInt64; let zip64: Bool }
    private let handle: FileHandle
    private var offset: UInt64 = 0
    private var buffer = [UInt8]()
    private var central: [Central] = []
    private var names = Set<String>()
    private let forceZip64: Bool
    private let dosTime: UInt16, dosDate: UInt16
    private var finished = false

    init(url: URL, forceZip64: Bool = false, date: Date = Date()) throws {
        guard FileManager.default.createFile(atPath: url.path, contents: nil), let handle = try? FileHandle(forWritingTo: url) else {
            throw ShellZipError.io("create \(url.lastPathComponent)")
        }
        self.handle = handle
        self.forceZip64 = forceZip64
        var calendar = Calendar(identifier: .gregorian)
        calendar.timeZone = TimeZone(identifier: "UTC")!
        let c = calendar.dateComponents([.year, .month, .day, .hour, .minute, .second], from: date)
        dosTime = UInt16((c.hour ?? 0) << 11 | (c.minute ?? 0) << 5 | (c.second ?? 0) / 2)
        dosDate = UInt16(max(0, (c.year ?? 1980) - 1980) << 9 | (c.month ?? 1) << 5 | (c.day ?? 1))
    }
    deinit { try? handle.close() }

    private func emit(_ bytes: [UInt8]) throws {
        buffer += bytes
        offset += UInt64(bytes.count)
        if buffer.count >= 1 << 20 { try flush() }
    }
    private func emit(_ raw: UnsafeRawBufferPointer) throws {
        buffer.append(contentsOf: raw)
        offset += UInt64(raw.count)
        if buffer.count >= 1 << 20 { try flush() }
    }
    private func flush() throws {
        guard !buffer.isEmpty else { return }
        do { try handle.write(contentsOf: buffer) } catch { throw ShellZipError.io("write") }
        buffer.removeAll(keepingCapacity: true)
    }

    @discardableResult
    func add(name: String, method: Method, size: UInt64, read: (UnsafeMutableRawBufferPointer) throws -> Int) throws -> Written {
        guard !finished else { throw ShellZipError.io("archive already finished") }
        guard ShellSaveNames.isValidEntryName(name), !names.contains(name) else { throw ShellZipError.corrupt("entry name \(name)") }
        names.insert(name)
        let nameBytes = Array(name.utf8)
        let start = offset
        let zip64 = forceZip64 || size >= 0xFFFF_FFFF - (1 << 26)
        let version: UInt16 = zip64 ? 45 : 20
        var header = le32(0x0403_4B50) + le16(version) + le16(1 << 11) + le16(method.rawValue) + le16(dosTime) + le16(dosDate)
        header += le32(0) + le32(zip64 ? 0xFFFF_FFFF : 0) + le32(zip64 ? 0xFFFF_FFFF : UInt32(size))
        header += le16(UInt16(nameBytes.count)) + le16(zip64 ? 20 : 0) + nameBytes
        if zip64 { header += le16(1) + le16(16) + le64(size) + le64(0) }
        try emit(header)
        let dataStart = offset
        var crc = ShellCRC32()
        var sha = SHA256()
        var total: UInt64 = 0
        let chunk = UnsafeMutableRawBufferPointer.allocate(byteCount: 1 << 20, alignment: 16)
        defer { chunk.deallocate() }
        let deflater = method == .deflate ? try ShellDeflateStream(encode: true) : nil
        while true {
            let n = try read(chunk)
            guard n >= 0, n <= chunk.count else { throw ShellZipError.io("source") }
            if n == 0 { break }
            let piece = UnsafeRawBufferPointer(rebasing: chunk[0..<n])
            crc.update(piece)
            sha.update(bufferPointer: piece)
            total += UInt64(n)
            guard total <= size else { throw ShellZipError.io("\(name): source longer than announced") }
            if let deflater { try deflater.process(piece, final: false) { try emit($0) } } else { try emit(piece) }
        }
        guard total == size else { throw ShellZipError.io("\(name): source shorter than announced") }
        if let deflater { try deflater.process(UnsafeRawBufferPointer(start: nil, count: 0), final: true) { try emit($0) } }
        let compressed = offset - dataStart
        guard zip64 || compressed < 0xFFFF_FFFF else { throw ShellZipError.io("\(name): compressed data reached 4 GiB") }
        try flush()
        do {
            try handle.seek(toOffset: start + 14)
            try handle.write(contentsOf: le32(crc.value) + le32(zip64 ? 0xFFFF_FFFF : UInt32(compressed)))
            if zip64 {
                try handle.seek(toOffset: start + 30 + UInt64(nameBytes.count) + 4)
                try handle.write(contentsOf: le64(size) + le64(compressed))
            }
            try handle.seek(toOffset: offset)
        } catch { throw ShellZipError.io("patch header") }
        central.append(Central(name: nameBytes, method: method, crc: crc.value, compressed: compressed, size: size, offset: start, zip64: zip64))
        return Written(name: name, size: size, crc32: crc.value, sha256: sha.finalize().shellHex)
    }

    @discardableResult
    func add(name: String, data: Data, method: Method) throws -> Written {
        var position = 0
        return try add(name: name, method: method, size: UInt64(data.count)) { buffer in
            let n = min(buffer.count, data.count - position)
            if n > 0 { data.copyBytes(to: buffer.bindMemory(to: UInt8.self).baseAddress!, from: (data.startIndex + position)..<(data.startIndex + position + n)) }
            position += n
            return n
        }
    }

    @discardableResult
    func add(name: String, file: URL, method: Method) throws -> Written {
        let input = try ShellFileInput(url: file)
        do { try input.handle.seek(toOffset: 0) } catch { throw ShellZipError.io("seek") }
        return try add(name: name, method: method, size: input.size) { buffer in
            let data: Data
            do { data = try input.handle.read(upToCount: buffer.count) ?? Data() } catch { throw ShellZipError.io("read \(file.lastPathComponent)") }
            data.copyBytes(to: buffer.bindMemory(to: UInt8.self).baseAddress!, count: data.count)
            return data.count
        }
    }

    func finish() throws {
        guard !finished else { return }
        finished = true
        let cdStart = offset
        for e in central {
            let big = forceZip64 || e.zip64 || e.size >= 0xFFFF_FFFF || e.compressed >= 0xFFFF_FFFF || e.offset >= 0xFFFF_FFFF
            var extra: [UInt8] = []
            if big { extra = le16(1) + le16(24) + le64(e.size) + le64(e.compressed) + le64(e.offset) }
            var record = le32(0x0201_4B50) + le16(0x0300 | (big ? 45 : 20)) + le16(big ? 45 : 20) + le16(1 << 11) + le16(e.method.rawValue)
            record += le16(dosTime) + le16(dosDate) + le32(e.crc)
            record += le32(big ? 0xFFFF_FFFF : UInt32(e.compressed)) + le32(big ? 0xFFFF_FFFF : UInt32(e.size))
            record += le16(UInt16(e.name.count)) + le16(UInt16(extra.count)) + le16(0) + le16(0) + le16(0)
            record += le32(UInt32(0o100644) << 16) + le32(big ? 0xFFFF_FFFF : UInt32(e.offset)) + e.name + extra
            try emit(record)
        }
        let cdSize = offset - cdStart
        let count = UInt64(central.count)
        let zip64 = forceZip64 || count >= 0xFFFF || cdSize >= 0xFFFF_FFFF || cdStart >= 0xFFFF_FFFF || central.contains { $0.zip64 }
        if zip64 {
            let recordStart = offset
            try emit(le32(0x0606_4B50) + le64(44) + le16(0x0300 | 45) + le16(45) + le32(0) + le32(0) + le64(count) + le64(count) + le64(cdSize) + le64(cdStart))
            try emit(le32(0x0706_4B50) + le32(0) + le64(recordStart) + le32(1))
        }
        try emit(le32(0x0605_4B50) + le16(0) + le16(0) + le16(zip64 ? 0xFFFF : UInt16(count)) + le16(zip64 ? 0xFFFF : UInt16(count))
                 + le32(zip64 ? 0xFFFF_FFFF : UInt32(cdSize)) + le32(zip64 ? 0xFFFF_FFFF : UInt32(cdStart)) + le16(0))
        try flush()
        do { try handle.synchronize(); try handle.close() } catch { throw ShellZipError.io("close") }
    }
}

final class ShellZipReader {
    struct Entry {
        let name: String
        let method: UInt16
        let flags: UInt16
        let crc32: UInt32
        let compressedSize: UInt64
        let size: UInt64
        let localOffset: UInt64
        var isDirectory: Bool { name.hasSuffix("/") }
    }
    let input: ShellFileInput
    private(set) var entries: [Entry] = []
    private var cdStart: UInt64 = 0

    static let maximumEntries = 1_000_000

    init(url: URL) throws {
        input = try ShellFileInput(url: url)
        try readDirectory()
    }

    private func readDirectory() throws {
        let size = input.size
        guard size >= 22 else { throw ShellZipError.notZip }
        let tailLength = Int(min(size, 22 + 65_535 + 20))
        let tailStart = size - UInt64(tailLength)
        let tail = try input.read(at: tailStart, count: tailLength)
        var eocd = -1
        var i = tail.count - 22
        while i >= 0 {
            if tail.u32(i) == 0x0605_4B50, i + 22 + Int(tail.u16(i + 20)) == tail.count { eocd = i; break }
            i -= 1
        }
        guard eocd >= 0 else { throw ShellZipError.notZip }
        let disk = tail.u16(eocd + 4), cdDisk = tail.u16(eocd + 6)
        var onDisk = UInt64(tail.u16(eocd + 8)), total = UInt64(tail.u16(eocd + 10))
        var cdSize = UInt64(tail.u32(eocd + 12)), cdOffset = UInt64(tail.u32(eocd + 16))
        let needs64 = onDisk == 0xFFFF || total == 0xFFFF || cdSize == 0xFFFF_FFFF || cdOffset == 0xFFFF_FFFF
        let locator = eocd - 20
        if locator >= 0, tail.u32(locator) == 0x0706_4B50 {
            guard tail.u32(locator + 4) == 0, tail.u32(locator + 16) <= 1 else { throw ShellZipError.unsupported("archive split across disks") }
            let recordOffset = tail.u64(locator + 8)
            let record = try input.read(at: recordOffset, count: 56)
            guard record.u32(0) == 0x0606_4B50 else { throw ShellZipError.corrupt("ZIP64 end of directory") }
            guard record.u32(16) == 0, record.u32(20) == 0 else { throw ShellZipError.unsupported("archive split across disks") }
            onDisk = record.u64(24); total = record.u64(32); cdSize = record.u64(40); cdOffset = record.u64(48)
        } else if needs64 {
            throw ShellZipError.corrupt("ZIP64 locator missing")
        } else {
            guard disk == 0, cdDisk == 0 else { throw ShellZipError.unsupported("archive split across disks") }
        }
        guard onDisk == total else { throw ShellZipError.unsupported("archive split across disks") }
        guard total <= UInt64(Self.maximumEntries), cdOffset <= size, cdSize <= size - cdOffset, cdSize <= 512 << 20 else {
            throw ShellZipError.corrupt("central directory bounds")
        }
        cdStart = cdOffset
        var pending = Data()
        var consumed: UInt64 = 0
        var parsed: [Entry] = []
        parsed.reserveCapacity(Int(total))
        try input.stream(at: cdOffset, count: cdSize, chunk: 1 << 18) { piece in
            pending.append(piece)
            consumed += UInt64(piece.count)
            var p = 0
            while pending.count - p >= 46 {
                guard pending.u32(p) == 0x0201_4B50 else { throw ShellZipError.corrupt("central directory record") }
                let nameLength = Int(pending.u16(p + 28)), extraLength = Int(pending.u16(p + 30)), commentLength = Int(pending.u16(p + 32))
                let length = 46 + nameLength + extraLength + commentLength
                guard pending.count - p >= length else { break }
                parsed.append(try Self.parseRecord(pending.subdata(in: (pending.startIndex + p)..<(pending.startIndex + p + length))))
                guard parsed.count <= Self.maximumEntries else { throw ShellZipError.corrupt("too many entries") }
                p += length
            }
            pending = pending.subdata(in: (pending.startIndex + p)..<pending.endIndex)
        }
        guard pending.isEmpty, UInt64(parsed.count) == total else { throw ShellZipError.corrupt("central directory count") }
        entries = parsed
    }

    private static func parseRecord(_ r: Data) throws -> Entry {
        let flags = r.u16(8), method = r.u16(10)
        guard flags & 0x0001 == 0, flags & 0x0040 == 0 else { throw ShellZipError.unsupported("encrypted entry") }
        guard method == 0 || method == 8 else { throw ShellZipError.unsupported("compression method \(method)") }
        var compressed = UInt64(r.u32(20)), size = UInt64(r.u32(24)), local = UInt64(r.u32(42))
        var diskStart = UInt32(r.u16(34))
        let nameLength = Int(r.u16(28)), extraLength = Int(r.u16(30))
        let nameData = r.subdata(in: (r.startIndex + 46)..<(r.startIndex + 46 + nameLength))
        guard let name = String(data: nameData, encoding: .utf8) else { throw ShellZipError.corrupt("entry name is not UTF-8") }
        var e = 46 + nameLength
        let end = e + extraLength
        while e + 4 <= end {
            let id = r.u16(e), length = Int(r.u16(e + 2))
            guard e + 4 + length <= end else { throw ShellZipError.corrupt("extra field") }
            if id == 0x0001 {
                var q = e + 4
                func next() throws -> UInt64 { guard q + 8 <= e + 4 + length else { throw ShellZipError.corrupt("ZIP64 extra field") }; defer { q += 8 }; return r.u64(q) }
                if size == 0xFFFF_FFFF { size = try next() }
                if compressed == 0xFFFF_FFFF { compressed = try next() }
                if local == 0xFFFF_FFFF { local = try next() }
                if diskStart == 0xFFFF { guard q + 4 <= e + 4 + length else { throw ShellZipError.corrupt("ZIP64 extra field") }; diskStart = r.u32(q) }
            }
            e += 4 + length
        }
        guard diskStart == 0 else { throw ShellZipError.unsupported("archive split across disks") }
        return Entry(name: name, method: method, flags: flags, crc32: r.u32(16), compressedSize: compressed, size: size, localOffset: local)
    }

    func read(_ entry: Entry, _ body: (UnsafeRawBufferPointer) throws -> Void) throws {
        let header = try input.read(at: entry.localOffset, count: 30)
        guard header.u32(0) == 0x0403_4B50 else { throw ShellZipError.corrupt("local header of \(entry.name)") }
        guard header.u16(6) & 0x0001 == 0 else { throw ShellZipError.unsupported("encrypted entry") }
        let nameLength = Int(header.u16(26)), extraLength = Int(header.u16(28))
        let localName = try input.read(at: entry.localOffset + 30, count: nameLength)
        guard localName == Data(entry.name.utf8) else { throw ShellZipError.corrupt("local name of \(entry.name)") }
        let dataStart = entry.localOffset + 30 + UInt64(nameLength) + UInt64(extraLength)
        guard dataStart <= cdStart, entry.compressedSize <= cdStart - dataStart else { throw ShellZipError.corrupt("data of \(entry.name)") }
        var crc = ShellCRC32()
        var total: UInt64 = 0
        func deliver(_ piece: UnsafeRawBufferPointer) throws {
            total += UInt64(piece.count)
            guard total <= entry.size else { throw ShellZipError.corrupt("\(entry.name) is longer than recorded") }
            crc.update(piece)
            try body(piece)
        }
        if entry.method == 0 {
            guard entry.compressedSize == entry.size else { throw ShellZipError.corrupt("stored size of \(entry.name)") }
            try input.stream(at: dataStart, count: entry.compressedSize) { piece in try piece.withUnsafeBytes { try deliver($0) } }
        } else {
            let inflater = try ShellDeflateStream(encode: false)
            var ended = false
            try input.stream(at: dataStart, count: entry.compressedSize, chunk: 1 << 18) { piece in
                guard !ended else { return }
                try piece.withUnsafeBytes { raw in ended = try inflater.process(raw, final: false, sink: deliver) }
            }
            if !ended { ended = try inflater.process(UnsafeRawBufferPointer(start: nil, count: 0), final: true, sink: deliver) }
            guard ended else { throw ShellZipError.corrupt("deflate data of \(entry.name) is truncated") }
        }
        guard total == entry.size else { throw ShellZipError.corrupt("size of \(entry.name)") }
        guard crc.value == entry.crc32 else { throw ShellZipError.corrupt("CRC-32 of \(entry.name)") }
    }

    func data(_ entry: Entry, limit: Int = 64 << 20) throws -> Data {
        guard entry.size <= UInt64(limit) else { throw ShellZipError.corrupt("\(entry.name) is too large") }
        var out = Data(capacity: Int(entry.size))
        try read(entry) { out.append(contentsOf: $0) }
        return out
    }

    @discardableResult
    func extract(_ entry: Entry, to url: URL) throws -> String {
        guard FileManager.default.createFile(atPath: url.path, contents: nil), let out = try? FileHandle(forWritingTo: url) else {
            throw ShellZipError.io("create \(url.lastPathComponent)")
        }
        defer { try? out.close() }
        var sha = SHA256()
        var buffer = Data()
        do {
            try read(entry) { piece in
                sha.update(bufferPointer: piece)
                buffer.append(contentsOf: piece)
                if buffer.count >= 1 << 20 { try out.write(contentsOf: buffer); buffer.removeAll(keepingCapacity: true) }
            }
            if !buffer.isEmpty { try out.write(contentsOf: buffer) }
            try out.synchronize()
        } catch let error as ShellZipError { throw error } catch { throw ShellZipError.io("write \(url.lastPathComponent)") }
        return sha.finalize().shellHex
    }
}

enum ShellSaveNames {
    static func isValidEntryName(_ name: String) -> Bool {
        guard !name.isEmpty, name.utf8.count <= 0xFFFF, !name.hasPrefix("/"), !name.contains("\\") else { return false }
        if name.unicodeScalars.contains(where: { $0.value < 0x20 || $0.value == 0x7F || ($0.value >= 0x80 && $0.value < 0xA0) }) { return false }
        let parts = name.split(separator: "/", omittingEmptySubsequences: false)
        for part in parts {
            if part.isEmpty { return false }
            if part == "." || part == ".." { return false }
        }
        return true
    }
}
