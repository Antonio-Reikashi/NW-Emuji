// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

final class ShellPS2MemoryCard {
    struct Entry {
        let index: Int
        let mode: UInt32
        let length: UInt32
        let cluster: UInt32
        let name: String
        var exists: Bool { mode & 0x8000 != 0 }
        var isDirectory: Bool { mode & 0x0020 != 0 }
        var isFile: Bool { mode & 0x0010 != 0 }
    }
    enum Failure: Error, Equatable { case notACard, damaged(String), full, exists(String), io }

    static let dirMode: UInt32 = 0x8427, fileMode: UInt32 = 0x8417, parentMode: UInt32 = 0xA426
    static let magic = Array("Sony PS2 Memory Card Format ".utf8)

    let url: URL
    private let handle: FileHandle
    private let writable: Bool
    let pageSize: Int, pagesPerCluster: Int, clusters: Int
    let allocOffset: Int, allocEnd: Int, rootCluster: UInt32
    let rawPageSize: Int
    var hasECC: Bool { rawPageSize > pageSize }
    var clusterSize: Int { pageSize * pagesPerCluster }
    private var indirect: [UInt32]

    init(url: URL, writable: Bool = false) throws {
        self.url = url
        self.writable = writable
        do { handle = writable ? try FileHandle(forUpdating: url) : try FileHandle(forReadingFrom: url) } catch { throw Failure.io }
        let fileSize = (try? handle.seekToEnd()) ?? 0
        try? handle.seek(toOffset: 0)
        guard let head = try? handle.read(upToCount: 0x154), head.count == 0x154, Array(head.prefix(28)) == Self.magic else { throw Failure.notACard }
        func u16(_ o: Int) -> Int { Int(head[o]) | Int(head[o + 1]) << 8 }
        func u32(_ o: Int) -> UInt32 { UInt32(u16(o)) | UInt32(u16(o + 2)) << 16 }
        pageSize = u16(0x28); pagesPerCluster = u16(0x2A); clusters = Int(u32(0x30))
        allocOffset = Int(u32(0x34)); allocEnd = Int(u32(0x38)); rootCluster = u32(0x3C)
        indirect = (0..<32).map { u32(0x50 + $0 * 4) }
        guard pageSize == 512, pagesPerCluster == 2, clusters > 0, clusters <= 1 << 20, allocOffset + allocEnd <= clusters else { throw Failure.notACard }
        let pages = UInt64(clusters * pagesPerCluster)
        if fileSize == pages * UInt64(pageSize + 16) { rawPageSize = pageSize + 16 }
        else if fileSize == pages * UInt64(pageSize) { rawPageSize = pageSize }
        else { throw Failure.notACard }
    }
    deinit { try? handle.close() }

    private func readPage(_ page: Int) throws -> Data {
        guard page >= 0, page < clusters * pagesPerCluster else { throw Failure.damaged("page \(page)") }
        do {
            try handle.seek(toOffset: UInt64(page * rawPageSize))
            guard let data = try handle.read(upToCount: pageSize), data.count == pageSize else { throw Failure.damaged("page \(page)") }
            return data
        } catch let error as Failure { throw error } catch { throw Failure.io }
    }
    private func writePage(_ page: Int, _ data: Data) throws {
        guard writable, data.count == pageSize, page >= 0, page < clusters * pagesPerCluster else { throw Failure.io }
        do {
            try handle.seek(toOffset: UInt64(page * rawPageSize))
            try handle.write(contentsOf: data)
            if hasECC {
                var ecc = [UInt8]()
                for chunk in 0..<(pageSize / 128) { ecc += Self.ecc([UInt8](data[(data.startIndex + chunk * 128)..<(data.startIndex + chunk * 128 + 128)])) }
                try handle.write(contentsOf: ecc + [UInt8](repeating: 0, count: rawPageSize - pageSize - ecc.count))
            }
        } catch { throw Failure.io }
    }
    func readCluster(_ absolute: Int) throws -> Data {
        var data = Data()
        for p in 0..<pagesPerCluster { data += try readPage(absolute * pagesPerCluster + p) }
        return data
    }
    private func writeCluster(_ absolute: Int, _ data: Data) throws {
        guard data.count == clusterSize else { throw Failure.io }
        for p in 0..<pagesPerCluster { try writePage(absolute * pagesPerCluster + p, data.subdata(in: (p * pageSize)..<((p + 1) * pageSize))) }
    }

    static func ecc(_ chunk: [UInt8]) -> [UInt8] {
        var column: UInt8 = 0, line0: UInt8 = 0, line1: UInt8 = 0
        for (i, byte) in chunk.enumerated() {
            let c = eccTable[Int(byte)]
            column ^= c
            if c & 0x80 != 0 { line0 ^= ~UInt8(i); line1 ^= UInt8(i) }
        }
        return [~column & 0x77, ~line0 & 0x7F, ~line1 & 0x7F]
    }
    static let eccTable: [UInt8] = {
        let masks: [UInt8] = [0x55, 0x33, 0x0F, 0x00, 0xAA, 0xCC, 0xF0]
        return (0..<256).map { b in
            var v: UInt8 = (UInt8(b).nonzeroBitCount & 1) == 1 ? 0x80 : 0
            for (i, m) in masks.enumerated() where ((UInt8(b) & m).nonzeroBitCount & 1) == 1 { v |= 1 << UInt8(i) }
            return v
        }
    }()

    private let entriesPerCluster = 256
    private func fatLocation(_ relative: Int) throws -> (cluster: Int, slot: Int) {
        let fatIndex = relative / entriesPerCluster
        let ifc = Int(indirect[fatIndex / entriesPerCluster])
        let table = try readCluster(ifc)
        let fatCluster = Int(table.u32(4 * (fatIndex % entriesPerCluster)))
        guard fatCluster > 0, fatCluster < clusters else { throw Failure.damaged("FAT") }
        return (fatCluster, relative % entriesPerCluster)
    }
    func fat(_ relative: Int) throws -> UInt32 {
        let (cluster, slot) = try fatLocation(relative)
        return try readCluster(cluster).u32(slot * 4)
    }
    private func setFAT(_ relative: Int, _ value: UInt32) throws {
        let (cluster, slot) = try fatLocation(relative)
        var data = try readCluster(cluster)
        data.set32(slot * 4, value)
        try writeCluster(cluster, data)
    }
    func chain(_ start: UInt32) throws -> [Int] {
        var result: [Int] = []
        var c = start
        while c != 0xFFFF_FFFF {
            guard Int(c) < allocEnd, result.count <= allocEnd else { throw Failure.damaged("cluster chain") }
            result.append(Int(c))
            let next = try fat(Int(c))
            guard next & 0x8000_0000 != 0 else { throw Failure.damaged("chain into a free cluster") }
            if next == 0xFFFF_FFFF { break }
            c = next & 0x7FFF_FFFF
        }
        return result
    }
    func freeClusters() throws -> [Int] {
        var free: [Int] = []
        var cache: [Int: Data] = [:]
        for c in 0..<allocEnd {
            let (cluster, slot) = try fatLocation(c)
            if cache[cluster] == nil { cache[cluster] = try readCluster(cluster) }
            if cache[cluster]!.u32(slot * 4) & 0x8000_0000 == 0 { free.append(c) }
        }
        return free
    }

    private static func parse(_ raw: Data, index: Int) -> Entry {
        let nameBytes = raw.subdata(in: 0x40..<0x60).prefix { $0 != 0 }
        return Entry(index: index, mode: raw.u32(0), length: raw.u32(4), cluster: raw.u32(0x10),
                     name: String(decoding: nameBytes, as: UTF8.self))
    }
    private func entries(start: UInt32, count: Int) throws -> [Entry] {
        let clusters = try chain(start)
        var list: [Entry] = []
        for i in 0..<count {
            guard i / 2 < clusters.count else { throw Failure.damaged("directory") }
            let data = try readCluster(clusters[i / 2] + allocOffset)
            list.append(Self.parse(data.subdata(in: ((i % 2) * 512)..<((i % 2) * 512 + 512)), index: i))
        }
        return list
    }
    func root() throws -> [Entry] {
        let first = try readCluster(Int(rootCluster) + allocOffset)
        let dot = Self.parse(first.subdata(in: 0..<512), index: 0)
        guard dot.exists, dot.isDirectory, dot.length >= 2, dot.length < 65_536 else { throw Failure.damaged("root") }
        return try entries(start: rootCluster, count: Int(dot.length))
    }
    func folders() throws -> [Entry] {
        try root().dropFirst(2).filter { $0.exists && $0.isDirectory && !$0.name.isEmpty }
    }
    func files(in folder: Entry) throws -> [Entry] {
        try entries(start: folder.cluster, count: Int(folder.length)).dropFirst(2).filter { $0.exists && $0.isFile }
    }
    func read(_ file: Entry) throws -> Data {
        guard file.length > 0 else { return Data() }
        guard file.length <= UInt32(allocEnd * clusterSize) else { throw Failure.damaged(file.name) }
        var data = Data()
        for c in try chain(file.cluster) {
            data += try readCluster(c + allocOffset)
            if data.count >= Int(file.length) { break }
        }
        guard data.count >= Int(file.length) else { throw Failure.damaged(file.name) }
        return data.prefix(Int(file.length))
    }

    func extract(_ folder: Entry, to target: URL) throws {
        let directory = target.appendingPathComponent(folder.name, isDirectory: true)
        try FileManager.default.createDirectory(at: directory, withIntermediateDirectories: true)
        for file in try files(in: folder) {
            guard ShellSaveNames.isValidEntryName(file.name), !file.name.contains("/") else { continue }
            try read(file).write(to: directory.appendingPathComponent(file.name), options: .atomic)
        }
    }

    private static func timestamp(_ date: Date) -> [UInt8] {
        var calendar = Calendar(identifier: .gregorian)
        calendar.timeZone = TimeZone(identifier: "Asia/Tokyo")!
        let c = calendar.dateComponents([.year, .month, .day, .hour, .minute, .second], from: date)
        let year = UInt16(c.year ?? 2000)
        return [0, UInt8(c.second ?? 0), UInt8(c.minute ?? 0), UInt8(c.hour ?? 0), UInt8(c.day ?? 1), UInt8(c.month ?? 1), UInt8(year & 0xFF), UInt8(year >> 8)]
    }
    private static func entryBytes(mode: UInt32, length: UInt32, cluster: UInt32, dirEntry: UInt32, name: String, date: Date) -> Data {
        var d = Data(count: 512)
        d.set32(0, mode); d.set32(4, length)
        let t = timestamp(date)
        d.replaceSubrange(8..<16, with: t)
        d.set32(0x10, cluster); d.set32(0x14, dirEntry)
        d.replaceSubrange(0x18..<0x20, with: t)
        let bytes = Array(name.utf8.prefix(31))
        d.replaceSubrange(0x40..<(0x40 + bytes.count), with: bytes)
        return d
    }

    func removeFolder(named name: String) throws {
        guard let folder = try folders().first(where: { $0.name == name }) else { return }
        for file in try entries(start: folder.cluster, count: Int(folder.length)).dropFirst(2) where file.exists && file.isFile && file.length > 0 {
            for c in try chain(file.cluster) { try setFAT(c, 0x7FFF_FFFF) }
        }
        for c in try chain(folder.cluster) { try setFAT(c, 0x7FFF_FFFF) }
        try updateRootEntry(folder.index) { raw in raw.set32(0, raw.u32(0) & ~0x8000) }
    }

    private func updateRootEntry(_ index: Int, _ change: (inout Data) -> Void) throws {
        let clusters = try chain(rootCluster)
        guard index / 2 < clusters.count else { throw Failure.damaged("root") }
        let absolute = clusters[index / 2] + allocOffset
        var data = try readCluster(absolute)
        var raw = data.subdata(in: ((index % 2) * 512)..<((index % 2) * 512 + 512))
        change(&raw)
        data.replaceSubrange(((index % 2) * 512)..<((index % 2) * 512 + 512), with: raw)
        try writeCluster(absolute, data)
    }

    func addFolder(named name: String, files: [(name: String, data: Data)], date: Date = Date()) throws {
        guard !name.isEmpty, name.utf8.count <= 31, files.allSatisfy({ !$0.name.isEmpty && $0.name.utf8.count <= 31 }) else { throw Failure.damaged(name) }
        let rootEntries = try root()
        guard !rootEntries.dropFirst(2).contains(where: { $0.exists && $0.name == name }) else { throw Failure.exists(name) }
        let rootCount = rootEntries.count
        let rootChain = try chain(rootCluster)
        let needRoot = rootCount % 2 == 0 && rootCount / 2 >= rootChain.count ? 1 : 0
        let dirClusters = (2 + files.count + 1) / 2
        let dataClusters = files.map { ($0.data.count + clusterSize - 1) / clusterSize }
        var free = try freeClusters()
        guard free.count >= needRoot + dirClusters + dataClusters.reduce(0, +) else { throw Failure.full }
        func take(_ n: Int) -> [Int] { let part = Array(free.prefix(n)); free.removeFirst(n); return part }
        func link(_ list: [Int]) throws {
            for (i, c) in list.enumerated() { try setFAT(c, i + 1 < list.count ? 0x8000_0000 | UInt32(list[i + 1]) : 0xFFFF_FFFF) }
        }
        var fileEntries: [Data] = []
        for (file, count) in zip(files, dataClusters) {
            let chain = take(count)
            for (i, c) in chain.enumerated() {
                var block = Data(count: clusterSize)
                let start = i * clusterSize, end = min(file.data.count, start + clusterSize)
                block.replaceSubrange(0..<(end - start), with: file.data.subdata(in: (file.data.startIndex + start)..<(file.data.startIndex + end)))
                try writeCluster(c + allocOffset, block)
            }
            try link(chain)
            fileEntries.append(Self.entryBytes(mode: Self.fileMode, length: UInt32(file.data.count), cluster: chain.first.map(UInt32.init) ?? 0xFFFF_FFFF,
                                               dirEntry: 0, name: file.name, date: date))
        }
        let dirChain = take(dirClusters)
        var all = [Self.entryBytes(mode: Self.dirMode, length: 0, cluster: 0, dirEntry: UInt32(rootCount), name: ".", date: date),
                   Self.entryBytes(mode: Self.dirMode, length: 0, cluster: 0, dirEntry: 0, name: "..", date: date)] + fileEntries
        if all.count % 2 == 1 { all.append(Data(count: 512)) }
        for (i, c) in dirChain.enumerated() { try writeCluster(c + allocOffset, all[i * 2] + all[i * 2 + 1]) }
        try link(dirChain)
        let entry = Self.entryBytes(mode: Self.dirMode, length: UInt32(2 + files.count), cluster: UInt32(dirChain[0]), dirEntry: 0, name: name, date: date)
        if needRoot == 1 {
            let extra = take(1)[0]
            try writeCluster(extra + allocOffset, entry + Data(count: 512))
            try setFAT(extra, 0xFFFF_FFFF)
            try setFAT(rootChain.last!, 0x8000_0000 | UInt32(extra))
        } else {
            try updateRootEntry(rootCount) { $0 = entry }
        }
        try updateRootEntry(0) { raw in raw.set32(4, UInt32(rootCount + 1)) }
    }

    func synchronize() throws { do { try handle.synchronize() } catch { throw Failure.io } }

    static func install(folders source: URL, names: [String], into url: URL, removing: [String] = []) throws {
        let fm = FileManager.default
        let copy = url.deletingLastPathComponent().appendingPathComponent(".nw-mc-\(UUID().uuidString).ps2")
        try fm.copyItem(at: url, to: copy)
        defer { try? fm.removeItem(at: copy) }
        var expected: [String: [String: Data]] = [:]
        do {
            let card = try ShellPS2MemoryCard(url: copy, writable: true)
            for name in Set(removing + names) { try card.removeFolder(named: name) }
            for name in names {
                let folder = source.appendingPathComponent(name, isDirectory: true)
                let files = try fm.contentsOfDirectory(atPath: folder.path).sorted().compactMap { file -> (String, Data)? in
                    var isDirectory: ObjCBool = false
                    guard fm.fileExists(atPath: folder.appendingPathComponent(file).path, isDirectory: &isDirectory), !isDirectory.boolValue else { return nil }
                    return (file, try Data(contentsOf: folder.appendingPathComponent(file)))
                }
                try card.addFolder(named: name, files: files)
                expected[name] = Dictionary(uniqueKeysWithValues: files)
            }
            try card.synchronize()
        }
        let check = try ShellPS2MemoryCard(url: copy)
        for (name, files) in expected {
            guard let folder = try check.folders().first(where: { $0.name == name }) else { throw Failure.damaged(name) }
            let found = try check.files(in: folder)
            guard found.count == files.count else { throw Failure.damaged(name) }
            for file in found where try check.read(file) != files[file.name] { throw Failure.damaged(name + "/" + file.name) }
        }
        _ = try fm.replaceItemAt(url, withItemAt: copy)
    }
}

private extension Data {
    func u32(_ o: Int) -> UInt32 {
        UInt32(self[startIndex + o]) | UInt32(self[startIndex + o + 1]) << 8 | UInt32(self[startIndex + o + 2]) << 16 | UInt32(self[startIndex + o + 3]) << 24
    }
    mutating func set32(_ o: Int, _ v: UInt32) {
        self[startIndex + o] = UInt8(v & 0xFF); self[startIndex + o + 1] = UInt8((v >> 8) & 0xFF)
        self[startIndex + o + 2] = UInt8((v >> 16) & 0xFF); self[startIndex + o + 3] = UInt8(v >> 24)
    }
}
