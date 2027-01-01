// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

final class NWSettingsFile: @unchecked Sendable {
    static let format = 1

    struct Places {
        var home: URL
        var bundle: String
        var defaults: UserDefaults

        static var current: Places {
            let home = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0].deletingLastPathComponent()
            return Places(home: home.standardizedFileURL, bundle: Bundle.main.bundleIdentifier ?? "", defaults: .standard)
        }
    }

    static let retired = ["nw.console.nx", "nw.console.x360"]
    static let retiredSections = ["consoles"]

    static let engineFiles: [String] = [
        "PCSX2/ARMSX2-iOS.ini", "PCSX2/PCSX2-iOS.ini", "PCSX2/inis/*.ini", "PCSX2/gamesettings/*.ini", "PCSX2/inputprofiles/*.ini",
        "PSP/SYSTEM/*.ini",
        "Vita/config/*.yml", "Vita/config/*.xml",
        "Dolphin/Config/*.ini",
        "3DS/User/Azahar/config/*.ini",
        "X360/config/*.toml",
    ] + switchFiles
#if NW_NOSWITCH
    private static let switchFiles: [String] = []
#else
    private static let switchFiles: [String] = ["Switch/config/*.ini"]
#endif
    static let notSettings = ["token", "secret", "password", "receipt", "cookie", "auth", "account", "purchase",
                              "nw.demos.", "nw.storage.", "nw.transfer."]

    let places: Places
    private let fm = FileManager.default
    init(_ places: Places = .current) { self.places = places }

    var folder: URL { places.home.appendingPathComponent("Documents/Settings", isDirectory: true) }
    var file: URL { folder.appendingPathComponent("NW-Emuji settings.json") }
    var engines: URL { places.home.appendingPathComponent("Library/Application Support/Engines", isDirectory: true) }
    private var state: URL { places.home.appendingPathComponent("Library/Application Support/Settings/state.json") }

    enum Applied: Equatable { case applied, created, restoredDefaults(damaged: Bool) }

    @discardableResult
    func applyAtLaunch() -> Applied {
        for key in Self.retired { places.defaults.removeObject(forKey: key) }
        let written = record["written"] as? Bool ?? false
        var result: Applied
        if let data = try? Data(contentsOf: file) {
            if let document = try? JSONSerialization.jsonObject(with: data) as? [String: Any], document["format"] as? Int != nil {
                apply(document)
                result = .applied
            } else {
                let aside = Self.free(folder.appendingPathComponent("NW-Emuji settings (damaged \(Self.stamp()))"), ext: "json")
                guard (try? fm.moveItem(at: file, to: aside)) != nil else { return .restoredDefaults(damaged: true) }
                restoreDefaults()
                result = .restoredDefaults(damaged: true)
            }
        } else if written {
            restoreDefaults()
            result = .restoredDefaults(damaged: false)
        } else {
            result = .created
        }
        write(force: true)
        return result
    }

    private func apply(_ document: [String: Any]) {
        let defaults = places.defaults
        if let app = document["app"] as? [String: Any] {
            for (key, value) in app where Self.isSetting(key) && !Self.retired.contains(key) {
                if let decoded = Self.decode(value) { defaults.set(decoded, forKey: key) }
            }
        }
        if let files = document["engines"] as? [String: Any] {
            for (path, value) in files where Self.isEngineFile(path) {
                guard let lines = value as? [String] else { continue }
                let target = engines.appendingPathComponent(path)
                let text = lines.joined(separator: "\n") + "\n"
                if (try? String(contentsOf: target, encoding: .utf8)) == text { continue }
                try? fm.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
                try? text.write(to: target, atomically: true, encoding: .utf8)
            }
        }
    }

    private func restoreDefaults() {
        let defaults = places.defaults
        for key in (defaults.persistentDomain(forName: places.bundle) ?? [:]).keys where Self.isSetting(key) {
            defaults.removeObject(forKey: key)
        }
        let earlier = Self.free(state.deletingLastPathComponent().appendingPathComponent("Earlier \(Self.stamp())", isDirectory: true), ext: "")
        for path in currentEngineFiles() {
            let target = earlier.appendingPathComponent(path)
            try? fm.createDirectory(at: target.deletingLastPathComponent(), withIntermediateDirectories: true)
            try? fm.moveItem(at: engines.appendingPathComponent(path), to: target)
        }
    }

    func write(force: Bool = false) {
        let existing = (try? Data(contentsOf: file)).flatMap { try? JSONSerialization.jsonObject(with: $0) as? [String: Any] }
        if !force, let data = try? Data(contentsOf: file), Self.digest(data) != lastWritten { return }
        var document = existing ?? [:]
        document["format"] = Self.format
        for section in Self.retiredSections { document.removeValue(forKey: section) }
        var app = document["app"] as? [String: Any] ?? [:]
        let domain = places.defaults.persistentDomain(forName: places.bundle) ?? [:]
        for key in app.keys where Self.isSetting(key) && domain[key] == nil { app.removeValue(forKey: key) }
        for (key, value) in domain where Self.isSetting(key) && !Self.retired.contains(key) {
            if let encoded = Self.encode(value) { app[key] = encoded }
        }
        for key in Self.retired { app.removeValue(forKey: key) }
        document["app"] = app
        var files = document["engines"] as? [String: Any] ?? [:]
        for path in currentEngineFiles() {
            guard let text = try? String(contentsOf: engines.appendingPathComponent(path), encoding: .utf8) else { continue }
            var lines = text.components(separatedBy: "\n")
            if lines.last == "" { lines.removeLast() }
            files[path] = lines.map { $0.hasSuffix("\r") ? String($0.dropLast()) : $0 }
        }
        document["engines"] = files
        guard let data = try? JSONSerialization.data(withJSONObject: document, options: [.prettyPrinted, .sortedKeys, .withoutEscapingSlashes]) else { return }
        if let current = try? Data(contentsOf: file), current == data { lastWritten = Self.digest(data); return }
        try? fm.createDirectory(at: folder, withIntermediateDirectories: true)
        guard (try? data.write(to: file, options: .atomic)) != nil else { return }
        lastWritten = Self.digest(data)
    }

    private var record: [String: Any] {
        (try? Data(contentsOf: state)).flatMap { try? JSONSerialization.jsonObject(with: $0) as? [String: Any] } ?? [:]
    }
    private var lastWritten: String? {
        get { record["digest"] as? String }
        set {
            try? fm.createDirectory(at: state.deletingLastPathComponent(), withIntermediateDirectories: true)
            if let data = try? JSONSerialization.data(withJSONObject: ["written": true, "digest": newValue ?? ""]) { try? data.write(to: state, options: .atomic) }
        }
    }

    private func currentEngineFiles() -> [String] {
        var found: [String] = []
        for pattern in Self.engineFiles {
            if !pattern.contains("*") {
                if fm.fileExists(atPath: engines.appendingPathComponent(pattern).path) { found.append(pattern) }
                continue
            }
            let folderPath = (pattern as NSString).deletingLastPathComponent
            let ext = (pattern as NSString).pathExtension
            let names = (try? fm.contentsOfDirectory(atPath: engines.appendingPathComponent(folderPath).path)) ?? []
            for name in names.sorted() where (name as NSString).pathExtension == ext {
                let path = folderPath + "/" + name
                var info = stat()
                guard lstat(engines.appendingPathComponent(path).path, &info) == 0, (info.st_mode & S_IFMT) == S_IFREG,
                      info.st_size < 512 * 1024 else { continue }
                found.append(path)
            }
        }
        return found
    }

    static func isSetting(_ key: String) -> Bool {
        if key.hasPrefix("Apple") || key.hasPrefix("NS") || key.hasPrefix("com.apple.") || key.hasPrefix("WebKit") || key.hasPrefix("SK") { return false }
        let lower = key.lowercased()
        return !notSettings.contains { lower.contains($0) }
    }

    static func isEngineFile(_ path: String) -> Bool {
        guard !path.contains(".."), !path.hasPrefix("/") else { return false }
        return engineFiles.contains { pattern in
            guard pattern.contains("*") else { return pattern == path }
            let folderPath = (pattern as NSString).deletingLastPathComponent
            return (path as NSString).deletingLastPathComponent == folderPath && (path as NSString).pathExtension == (pattern as NSString).pathExtension
        }
    }

    static let typeKey = "nw.type"
    static func encode(_ value: Any) -> Any? {
        switch value {
        case let number as NSNumber:
            if CFGetTypeID(number) == CFBooleanGetTypeID() { return number.boolValue }
            return CFNumberIsFloatType(number) && !number.doubleValue.isFinite ? nil : number
        case let text as String: return text
        case let data as Data: return data.count <= 64 * 1024 ? [typeKey: "data", "value": data.base64EncodedString()] : nil
        case let date as Date: return [typeKey: "date", "value": dateFormat(fractional: true).string(from: date)]
        case let list as [Any]: return list.compactMap(encode)
        case let map as [String: Any]:
            let group = map.compactMapValues(encode)
            let ambiguous = group[typeKey] != nil || (group.count == 1 && (group["data"] != nil || group["date"] != nil))
            return ambiguous ? [typeKey: "group", "value": group] : group
        default: return nil
        }
    }

    static func decode(_ value: Any) -> Any? {
        switch value {
        case let map as [String: Any]:
            if map.count == 2, let type = map[typeKey] as? String {
                switch (type, map["value"]) {
                case ("data", let text as String): return Data(base64Encoded: text)
                case ("date", let text as String): return dateFormat(fractional: true).date(from: text) ?? dateFormat(fractional: false).date(from: text)
                case ("group", let group as [String: Any]): return group.compactMapValues(decode)
                default: break
                }
            }
            if map.count == 1, let text = map["data"] as? String, let data = Data(base64Encoded: text) { return data }
            if map.count == 1, let text = map["date"] as? String, let date = dateFormat(fractional: false).date(from: text) { return date }
            return map.compactMapValues(decode)
        case let list as [Any]: return list.compactMap(decode)
        case let number as NSNumber where CFGetTypeID(number) != CFBooleanGetTypeID() && CFNumberIsFloatType(number) && !number.doubleValue.isFinite:
            return nil
        case is NSNull: return nil
        default: return value
        }
    }

    private static func dateFormat(fractional: Bool) -> ISO8601DateFormatter {
        let format = ISO8601DateFormatter()
        if fractional { format.formatOptions = [.withInternetDateTime, .withFractionalSeconds] }
        return format
    }

    private static func free(_ url: URL, ext: String) -> URL {
        let folder = url.deletingLastPathComponent(), stem = url.lastPathComponent
        var n = 1
        while true {
            let name = (n == 1 ? stem : "\(stem) \(n)") + (ext.isEmpty ? "" : "." + ext)
            let candidate = folder.appendingPathComponent(name)
            if !FileManager.default.fileExists(atPath: candidate.path) { return candidate }
            n += 1
        }
    }

    private static func digest(_ data: Data) -> String {
        var hash: UInt64 = 0xcbf2_9ce4_8422_2325
        for byte in data { hash = (hash ^ UInt64(byte)) &* 0x100_0000_01b3 }
        return String(hash, radix: 16) + ":" + String(data.count)
    }
    private static func stamp() -> String {
        let format = DateFormatter()
        format.locale = Locale(identifier: "en_US_POSIX")
        format.dateFormat = "yyyy-MM-dd HH.mm.ss"
        return format.string(from: Date())
    }
}

extension NWSettingsFile {
    static func changed() {
        DispatchQueue.main.async {
            pending?.cancel()
            let work = DispatchWorkItem { NWSettingsFile().write() }
            pending = work
            DispatchQueue.main.asyncAfter(deadline: .now() + 1, execute: work)
        }
    }
    nonisolated(unsafe) private static var pending: DispatchWorkItem?
    nonisolated(unsafe) private static var observers: [NSObjectProtocol] = []

    static func startAtLaunch() {
        NWSettingsFile().applyAtLaunch()
        let center = NotificationCenter.default
        for name in [UserDefaults.didChangeNotification, Notification.Name("UIApplicationWillResignActiveNotification"),
                     Notification.Name("WayfinderShellSessionChanged")] {
            observers.append(center.addObserver(forName: name, object: nil, queue: .main) { _ in changed() })
        }
    }
}
