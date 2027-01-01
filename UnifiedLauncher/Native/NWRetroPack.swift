// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EMUJI_RETRO
import Foundation

enum NWRetroPack {
    struct Info: Equatable {
        let member: String
        let bytes: Int
        let packedBytes: Int
        let id: String?
        let ext: String?
    }

    nonisolated static let extensions = GameSystem.cartridgeExtensions.joined(separator: " ")

    nonisolated static func memoryLimit(_ system: GameSystem) -> Int {
        switch system {
        case .nds: 256 * 1024 * 1024
        case .n64: 64 * 1024 * 1024
        default: 32 * 1024 * 1024
        }
    }

    nonisolated static func inspect(_ url: URL) -> Info? {
        var info = nwrp_info()
        guard nwrp_inspect(url.path, extensions, &info) == NWRP_OK else { return nil }
        return Info(info)
    }

    nonisolated static func load(_ url: URL, limit: Int) -> (Data, Info)? {
        var info = nwrp_info()
        var bytes: UnsafeMutablePointer<UInt8>?
        var size = 0
        guard nwrp_load(url.path, extensions, limit, &bytes, &size, &info) == NWRP_OK, let bytes else { return nil }
        let data = Data(bytesNoCopy: bytes, count: size, deallocator: .free)
        return (data, Info(info))
    }

    nonisolated static let zstdLevel: Int32 = 12

    nonisolated static func write(_ data: Data, to url: URL, member: String, ext: String, progress: Progress? = nil) throws {
        let zstd = ext == "nds"
        let status = withExtendedLifetime(progress) {
            data.withUnsafeBytes { raw -> Int32 in
                nwrp_pack_progress(url.path, raw.bindMemory(to: UInt8.self).baseAddress, raw.count, member, ext,
                                   Int32(zstd ? NWRP_ZSTD : NWRP_DEFLATE), zstd ? zstdLevel : 9,
                                   progress == nil ? nil : Progress.callback, progress.map { Unmanaged.passUnretained($0).toOpaque() })
            }
        }
        if status == NWRP_ERR_CANCELED { throw CancellationError() }
        guard status == NWRP_OK else { throw CocoaError(.fileWriteUnknown) }
    }

    final class Progress: @unchecked Sendable {
        let step: @Sendable (UInt64, UInt64) -> Bool
        init(_ step: @escaping @Sendable (UInt64, UInt64) -> Bool) { self.step = step }
        nonisolated static let callback: nwrp_progress = { user, done, total in
            guard let user else { return 1 }
            return Unmanaged<Progress>.fromOpaque(user).takeUnretainedValue().step(done, total) ? 1 : 0
        }
    }

    nonisolated static func sha256(_ data: Data) -> String {
        var out = [CChar](repeating: 0, count: 65)
        data.withUnsafeBytes { raw in nwrp_sha256_hex(raw.bindMemory(to: UInt8.self).baseAddress, raw.count, &out) }
        return String(cString: out)
    }
}

private extension NWRetroPack.Info {
    init(_ info: nwrp_info) {
        var copy = info
        let member = withUnsafeBytes(of: &copy.member) { String(cString: $0.bindMemory(to: CChar.self).baseAddress!) }
        let id = copy.ours != 0 ? withUnsafeBytes(of: &copy.sha256) { String(cString: $0.bindMemory(to: CChar.self).baseAddress!) } : nil
        let ext = copy.ours != 0 ? withUnsafeBytes(of: &copy.ext) { String(cString: $0.bindMemory(to: CChar.self).baseAddress!) } : nil
        self.init(member: member, bytes: Int(copy.bytes), packedBytes: Int(copy.packed), id: id, ext: ext)
    }
}
#endif
