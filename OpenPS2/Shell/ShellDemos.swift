// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

@MainActor
enum ShellDemos {
    private static let installedKey = "nw.demos.installed"

    static func installAtFirstLaunch() {
        let defaults = UserDefaults.standard
        guard !defaults.bool(forKey: installedKey),
              let root = Bundle.main.url(forResource: "Demos", withExtension: nil) else { return }
        defaults.set(true, forKey: installedKey)
        let fm = FileManager.default
        func items(_ name: String) -> [URL] {
            (try? fm.contentsOfDirectory(at: root.appendingPathComponent(name, isDirectory: true), includingPropertiesForKeys: nil))?
                .filter { !$0.lastPathComponent.hasPrefix(".") } ?? []
        }
        let pspFolder = NWStorage.games(.psp)
        try? fm.createDirectory(at: pspFolder, withIntermediateDirectories: true)
        for folder in items("PSP") {
            let target = pspFolder.appendingPathComponent(folder.lastPathComponent, isDirectory: true)
            if !fm.fileExists(atPath: target.path) { try? fm.copyItem(at: folder, to: target) }
        }
        let staging = fm.temporaryDirectory.appendingPathComponent("demos-" + UUID().uuidString, isDirectory: true)
        func staged(_ list: [URL]) -> [URL] {
            try? fm.createDirectory(at: staging, withIntermediateDirectories: true)
            return list.compactMap { url in
                let copy = staging.appendingPathComponent(url.lastPathComponent)
                return (try? fm.copyItem(at: url, to: copy)) != nil ? copy : nil
            }
        }
        let vita = staged(items("Vita"))
#if NW_EMUJI_RETRO
        let guides = items("Guides")
        let language = Bundle.main.preferredLocalizations.first ?? "en"
        func guide(_ code: String) -> URL? { guides.first { $0.deletingPathExtension().lastPathComponent.hasSuffix("-" + code) } }
        let localGuide = guide(language) ?? guide(String(language.prefix(2))) ?? guide("en")
        let other = staged(items("Other") + (localGuide.map { [$0] } ?? []))
#else
        let other: [URL] = []
#endif
        guard !vita.isEmpty || !other.isEmpty else { return }
        Task {
            if !vita.isEmpty { await ShellVitaLibrary.shared.importExtracted(vita, kind: .vpk, quiet: true) }
            if !other.isEmpty { await ShellImportCenter.importRouted(other, chosen: nil) }
            try? FileManager.default.removeItem(at: staging)
        }
    }
}
