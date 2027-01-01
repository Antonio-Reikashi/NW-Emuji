// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

enum ShellStateFolders {
    static let tags = ["ps2", "psp", "gc", "wii", "3ds", "psv", "nx", "xbox"]

    static func earlier(_ file: String) -> [String] {
        let name = file as NSString, stem = name.deletingPathExtension as NSString
        func tagged(_ text: NSString) -> Bool { tags.contains(text.pathExtension.lowercased()) }
        switch name.pathExtension.lowercased() {
        case "zcci", "zcxi", "z3dsx":
            guard stem.pathExtension == "3ds" else { return [] }
            let title = stem.deletingPathExtension
            return (tagged(title as NSString) ? [] : [title]) + tags.filter { $0 != "3ds" }.map { title + "." + $0 }
        case "3ds", "cxi", "3dsx":
            return tagged(stem) ? [] : [(stem as String) + ".3ds"]
        default: return []
        }
    }

    @discardableResult
    static func recover(_ file: String, in root: URL, library: [String], title: () -> String?, log: (String) -> Void) -> String? {
        let fm = FileManager.default
        func states(_ name: String) -> ShellStateFiles { ShellStateFiles(folder: root.appendingPathComponent(name, isDirectory: true), prefix: "slot-", suffix: ".cst") }
        let own = (file as NSString).deletingPathExtension
        guard states(own).saved.isEmpty else { return nil }
        let found = earlier(file).filter { !states($0).saved.isEmpty }
        guard let old = found.first else { return nil }
        func leave(_ why: String) -> String? { log("3DS states of \(file) left in \(found.joined(separator: ", ")): \(why)"); return nil }
        guard found.count == 1 else { return leave("more than one earlier name") }
        guard !library.contains(where: { $0 != file && ($0 as NSString).deletingPathExtension.caseInsensitiveCompare(old) == .orderedSame }) else {
            return leave("another game has that name")
        }
        let files = states(old)
        guard let title = title()?.lowercased(), files.saved.allSatisfy({ ShellStateCheck.title3DS(files.url($0)) == title }) else {
            return leave("not all of them belong to this title")
        }
        let source = files.folder, target = states(own).folder
        do {
            if fm.fileExists(atPath: target.path) {
                let names = try fm.contentsOfDirectory(atPath: source.path)
                guard Set(names).isDisjoint(with: try fm.contentsOfDirectory(atPath: target.path)) else { return leave("files of the same name are there") }
                for name in names { try fm.moveItem(at: source.appendingPathComponent(name), to: target.appendingPathComponent(name)) }
                if try fm.contentsOfDirectory(atPath: source.path).isEmpty { try fm.removeItem(at: source) }
            } else {
                try fm.moveItem(at: source, to: target)
            }
        } catch { return leave(error.localizedDescription) }
        log("3DS states of \(file) brought over from \(old)")
        return old
    }
}
