// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CryptoKit
import Foundation

enum NWDiagFormat {
    static let chunkMagic = Data("NWDC".utf8)
    static let bundleMagic = Data("NWDB".utf8)
    static let version: UInt8 = 1
    static let suiteX25519ChaCha: UInt8 = 1
    static let info = Data("NW-Emuji diagnostics v1".utf8)
    static let chunkExtension = "nwdc"
    static let bundleExtension = "nwdiag"

    struct Key {
        let publicKey: Curve25519.KeyAgreement.PublicKey
        let id: Data

        init(raw: Data) throws {
            publicKey = try Curve25519.KeyAgreement.PublicKey(rawRepresentation: raw)
            id = Data(SHA256.hash(data: raw).prefix(8))
        }

        init?(resource url: URL) {
            guard let data = try? Data(contentsOf: url),
                  let doc = try? JSONSerialization.jsonObject(with: data) as? [String: Any],
                  let text = doc["publicKey"] as? String, let raw = Data(base64Encoded: text),
                  let key = try? Key(raw: raw) else { return nil }
            if let id = doc["fingerprint"] as? String, id != key.id.map({ String(format: "%02x", $0) }).joined() { return nil }
            self = key
        }
    }

    static func chunkHeader(_ key: Key) -> Data {
        var header = chunkMagic
        header.append(contentsOf: [version, suiteX25519ChaCha, 0, 0])
        header.append(key.id)
        return header
    }

    static func sealRecord(_ text: Data, key: Key, header: Data) throws -> Data {
        let packed = try (text as NSData).compressed(using: .zlib) as Data
        var sender = try HPKE.Sender(recipientKey: key.publicKey, ciphersuite: .Curve25519_SHA256_ChachaPoly, info: info)
        let sealed = try sender.seal(packed, authenticating: header)
        var record = Data()
        appendUInt32(&record, UInt32(sender.encapsulatedKey.count + sealed.count))
        record.append(sender.encapsulatedKey)
        record.append(sealed)
        return record
    }

    static func bundle(_ chunks: [(name: String, data: Data)]) -> Data {
        var out = bundleMagic
        out.append(contentsOf: [version, 0, 0, 0])
        appendUInt32(&out, UInt32(chunks.count))
        for chunk in chunks {
            let name = Data(chunk.name.utf8.prefix(64))
            out.append(contentsOf: [UInt8(name.count & 0xff), UInt8(name.count >> 8)])
            out.append(name)
            appendUInt32(&out, UInt32(chunk.data.count))
            out.append(chunk.data)
        }
        return out
    }

    private static func appendUInt32(_ data: inout Data, _ value: UInt32) {
        withUnsafeBytes(of: value.littleEndian) { data.append(contentsOf: $0) }
    }
}

enum NWDiagSanitizer {
    private static let identifierCharacters = CharacterSet(charactersIn:
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.:+#-")

    static func identifier(_ text: String?, maxLength: Int = 48) -> String? {
        guard let text else { return nil }
        let value = text.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !value.isEmpty, value.utf8.count <= maxLength,
              value.unicodeScalars.allSatisfy({ identifierCharacters.contains($0) }),
              !looksPrivate(value) else { return nil }
        return value
    }

    static func gameID(_ text: String?, console: String) -> String? {
        guard let value = text?.trimmingCharacters(in: .whitespacesAndNewlines).uppercased(), !value.isEmpty else { return nil }
        let pattern: String
        switch console {
        case "ps2": pattern = #"^([A-Z]{3,5}-\d{3,6}[A-Z]?|CRC-[0-9A-F]{8}|BIOS)$"#
        case "ps1": pattern = #"^([A-Z]{4}-\d{5}|CRC32-[0-9A-F]{8})$"#
        case "psp", "vita": pattern = #"^[A-Z]{4}\d{5}$"#
        case "gc", "wii": pattern = #"^[A-Z0-9]{4}([A-Z0-9]{2})?$"#
        case "3ds": pattern = #"^000400[0-9A-F]{10}$"#
        case "nx": pattern = #"^[0-9A-F]{16}$"#
        default: pattern = #"^CRC32-[0-9A-F]{8}$"#
        }
        return value.range(of: pattern, options: .regularExpression) != nil ? value : nil
    }

    static func model(_ text: String?) -> String? {
        guard let text, text.range(of: #"^(iPhone|iPad|iPod|arm|x86_)[A-Za-z0-9_]*(\d+,\d+)?$"#, options: .regularExpression) != nil else { return nil }
        return text
    }

    static func looksPrivate(_ value: String) -> Bool {
        let lower = value.lowercased()
        let patterns = [
            #"[/\\~]"#, #"@"#, #"^[a-z][a-z0-9+.-]*:(//|[^:]*$)"#,
            #"(users|mobile|documents|containers|library|private|volumes|appdata|desktop|downloads|icloud)[.:]"#,
            #"[0-9a-f]{12,}"#, #"\d{9,}"#, #"0x[0-9a-f]{6,}"#,
            #"^\d{1,3}(\.\d{1,3}){3}$"#, #"^[0-9a-f]{0,4}(:[0-9a-f]{0,4}){2,7}$"#,
            #"[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}"#,
            #"\.(iso|cso|chd|bin|cue|img|elf|pbp|vpk|pkg|rvz|wia|wbfs|gcm|gcz|ciso|3ds|cia|cci|cxi|app|zip|7z|rar|nds|gba|gbc|gb|sfc|smc|nes|md|z64|n64|v64|png|jpg|txt|ini|json|sav|ps2|mcd|state)$"#,
        ]
        return patterns.contains { lower.range(of: $0, options: .regularExpression) != nil }
    }

}

enum NWDiagLogPatterns {
    nonisolated(unsafe) private static let rules: [(kind: String, marker: String, regex: NSRegularExpression)] = [
        ("unimplemented", "import called", #"Unimplemented ([A-Za-z_][A-Za-z0-9_]*) import called"#),
        ("stubbed", "import called", #"Stubbed ([A-Za-z_][A-Za-z0-9_]*) import called"#),
        ("missing-import", "Import function", #"Import function for NID (0x)?[0-9A-Fa-f]+ not found()"#),
        ("module-load-failed", "Failed to load module", #"Failed to load module (?:.*[/:])?([A-Za-z0-9_.]+)\s*$"#),
        ("guest-fault", "Unhandled", #"Unhandled (access) to 0x"#),
        ("guest-fault", "Unhandled", #"Unhandled (write) protected region"#),
        ("emuji-bios-note", "@@NW_EMUJI_BIOS@@", #"@@NW_EMUJI_BIOS@@ note call=(-?\d+)"#),
        ("emuji-bios-stop", "@@NW_EMUJI_BIOS@@", #"@@NW_EMUJI_BIOS@@ (?:iop )?(stop) "#),
    ].compactMap { kind, marker, pattern in (try? NSRegularExpression(pattern: pattern)).map { (kind, marker, $0) } }

    static func match(_ line: String) -> [(String, String)] {
        var out: [(String, String)] = []
        for rule in rules where line.contains(rule.marker) {
            guard let match = rule.regex.firstMatch(in: line, range: NSRange(line.startIndex..., in: line)) else { continue }
            var name = "any"
            if match.numberOfRanges > 1, let range = Range(match.range(at: match.numberOfRanges - 1), in: line), !line[range].isEmpty {
                name = String(line[range])
            }
            if rule.kind == "emuji-bios-note" { name = "call" + name }
            out.append((rule.kind, name))
        }
        return out
    }
}

enum NWDiagGameFiles {
    static func id(of url: URL, console: String) -> String? {
        guard let handle = try? FileHandle(forReadingFrom: url) else { return nil }
        defer { try? handle.close() }
        switch console {
        case "3ds":
            guard let head = try? handle.read(upToCount: 0x200), head.count == 0x200 else { return nil }
            let magic = String(decoding: head[0x100..<0x104], as: UTF8.self)
            let offset = magic == "NCSD" ? 0x108 : magic == "NCCH" ? 0x118 : -1
            guard offset > 0 else { return nil }
            let value = head[offset..<offset + 8].enumerated().reduce(UInt64(0)) { $0 | UInt64($1.element) << (8 * UInt64($1.offset)) }
            return NWDiagSanitizer.gameID(String(format: "%016llX", value), console: console)
        case "ps1":
            guard let head = try? handle.read(upToCount: 1 << 20) else { return nil }
            let text = String(decoding: head.map { $0 < 0x80 ? $0 : 0x20 }, as: UTF8.self)
            guard let range = text.range(of: #"BOOT\s*=\s*cdrom:\\?([A-Z]{4})[_-](\d{3})\.(\d{2})"#, options: .regularExpression) else { return nil }
            let found = String(text[range])
            guard let serial = found.range(of: #"[A-Z]{4}[_-]\d{3}\.\d{2}"#, options: .regularExpression) else { return nil }
            let raw = found[serial].replacingOccurrences(of: "_", with: "-").replacingOccurrences(of: ".", with: "")
            return NWDiagSanitizer.gameID(raw, console: console)
        default:
            guard let size = try? handle.seekToEnd(), size > 0, size <= 64 << 20 else { return nil }
            try? handle.seek(toOffset: 0)
            var crc: UInt32 = 0
            while let block = try? handle.read(upToCount: 1 << 20), !block.isEmpty { crc = NWDiagCRC32.update(crc, block) }
            return NWDiagSanitizer.gameID(String(format: "CRC32-%08X", crc), console: console)
        }
    }
}

enum NWDiagCRC32 {
    private static let table: [UInt32] = (0..<256).map { i in
        (0..<8).reduce(UInt32(i)) { c, _ in c & 1 != 0 ? 0xEDB8_8320 ^ (c >> 1) : c >> 1 }
    }
    static func update(_ crc: UInt32, _ data: Data) -> UInt32 {
        var c = ~crc
        data.withUnsafeBytes { for byte in $0 { c = table[Int((c ^ UInt32(byte)) & 0xff)] ^ (c >> 8) } }
        return ~c
    }
}
