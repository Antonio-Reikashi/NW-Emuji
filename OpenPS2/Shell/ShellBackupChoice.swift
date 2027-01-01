// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation
import SwiftUI

enum ShellBackupChoice {
    enum Content: String, CaseIterable, Identifiable {
        case all, saves, nothing
        var id: String { rawValue }
        var title: LocalizedStringKey {
            switch self {
            case .all: "Giochi, salvataggi e stati"
            case .saves: "Solo salvataggi e stati"
            case .nothing: "Niente"
            }
        }
    }
    static let key = "nw.backup.content"
    private static let markedKey = "nw.backup.marked"
    static var content: Content { Content(rawValue: UserDefaults.standard.string(forKey: key) ?? "") ?? .all }

    static func choose(_ content: Content) {
        UserDefaults.standard.set(content.rawValue, forKey: key)
        apply()
    }

    private static let queue = DispatchQueue(label: "nw.backup.choice", qos: .utility)
    private static func clearEarlierMarks() {
        let done = "nw.backup.states-cleared"
        guard !UserDefaults.standard.bool(forKey: done) else { return }
        UserDefaults.standard.set(true, forKey: done)
#if !NW_NOSWITCH
        queue.async { for folder in children(NWStorage.engine("Switch").appendingPathComponent("states", isDirectory: true)) { set(folder, false) } }
#endif
    }
    static func apply() {
        clearEarlierMarks()
        let content = content, defaults = UserDefaults.standard
        guard content != .all || defaults.bool(forKey: markedKey) else { return }
        if content != .all { defaults.set(true, forKey: markedKey) }
        queue.async {
            for folder in consoleFolders() { mark(folder, leaveOut: content == .saves) }
            for folder in engineFolders where exists(folder) { set(folder, content == .saves) }
            for item in children(NWStorage.documents) + children(NWStorage.applicationSupport) where item.lastPathComponent != NWStorage.preparedRoot.lastPathComponent { set(item, content == .nothing) }
            if content == .all { DispatchQueue.main.async { if self.content == .all { UserDefaults.standard.removeObject(forKey: markedKey) } } }
        }
    }

    private static func consoleFolders() -> [URL] {
        children(NWStorage.documents.appendingPathComponent(NWStorage.Kind.games.rawValue, isDirectory: true)).filter(isFolder)
    }
    private static var engineFolders: [URL] {
        let vita = NWVitaGames.engineFolder.deletingLastPathComponent()
        return [NWStorage.collectionLibrary.appendingPathComponent("ROMs", isDirectory: true)]
            + ["app", "patch", "addcont"].map { vita.appendingPathComponent($0, isDirectory: true) }
    }

    private static let saveExtensions: Set<String> = [
        "sav", "srm", "dsv", "sps", "eep", "sra", "fla", "mpk", "rtc", "mcr", "mcd", "mc", "gme", "ps2", "psu", "psv", "max", "cbs", "gci", "gcs", "raw", "vmp",
        "state", "p2s", "ppst", "cst", "nwvs", "save", "bak", "zip",
    ]
    private static let pspGameFiles: Set<String> = ["pbp", "iso", "cso", "zso", "chd", "prx", "psar", "elf", "edat"]
    private static func isSave(_ file: URL) -> Bool { saveExtensions.contains(file.pathExtension.lowercased()) }

    static func mark(_ folder: URL, leaveOut: Bool) {
        let memoryStick = folder.lastPathComponent == NWStorage.games(.psp).lastPathComponent
        let items = children(folder), folders = Set(items.filter(isFolder))
        let installed = folder.lastPathComponent == NWStorage.vitaGamesFolder
        let holdsSaves = installed ? [] : folders.filter { memoryStick || children($0).contains(where: isSave) }
        guard leaveOut, memoryStick || !holdsSaves.isEmpty || items.contains(where: { isSave($0) && !folders.contains($0) }) else {
            set(folder, leaveOut)
            for item in items {
                set(item, false)
                if holdsSaves.contains(item) { for file in children(item) { set(file, false) } }
            }
            return
        }
        set(folder, false)
        for item in items {
            if !folders.contains(item) { set(item, !isSave(item)); continue }
            guard holdsSaves.contains(item) else { set(item, true); continue }
            set(item, false)
            for file in children(item) where !isFolder(file) {
                set(file, memoryStick ? pspGameFiles.contains(file.pathExtension.lowercased()) : !isSave(file))
            }
        }
    }

    private static func children(_ folder: URL) -> [URL] {
        (try? FileManager.default.contentsOfDirectory(at: folder, includingPropertiesForKeys: [.isDirectoryKey, .isSymbolicLinkKey, .isExcludedFromBackupKey], options: [.skipsHiddenFiles])) ?? []
    }
    private static func isFolder(_ url: URL) -> Bool {
        let values = try? url.resourceValues(forKeys: [.isDirectoryKey, .isSymbolicLinkKey])
        return values?.isDirectory == true && values?.isSymbolicLink != true
    }
    private static func exists(_ url: URL) -> Bool { FileManager.default.fileExists(atPath: url.path) }
    private static func set(_ url: URL, _ leaveOut: Bool) {
        var url = url
        guard let now = try? url.resourceValues(forKeys: [.isExcludedFromBackupKey, .isSymbolicLinkKey]), now.isSymbolicLink != true,
              (now.isExcludedFromBackup ?? false) != leaveOut else { return }
        var values = URLResourceValues()
        values.isExcludedFromBackup = leaveOut
        try? url.setResourceValues(values)
    }

    static func gamesSize() async -> Int64 {
        await Task.detached(priority: .utility) {
            consoleFolders().reduce(Int64(0)) { Task.isCancelled ? $0 : $0 + ShellLoungeCatalog.size(of: $1) }
        }.value
    }
}

struct ShellBackupSection: View {
    @State private var content = ShellBackupChoice.content
    @State private var confirming = false
    @State private var size: Int64?

    var body: some View {
        if !ShellPlatform.isMac {
            Section {
                ShellPicker("Backup iCloud del dispositivo", selection: Binding(get: { content }, set: { chosen in
                    if chosen == .nothing, content != .nothing { confirming = true } else { choose(chosen) }
                })) {
                    ForEach(ShellBackupChoice.Content.allCases) { Text($0.title).tag($0) }
                }
                .accessibilityIdentifier("nw.saves.backup")
                .alert("Non salvare niente nel backup?", isPresented: $confirming) {
                    Button("Non salvare niente", role: .destructive) { choose(.nothing) }
                    Button("Annulla", role: .cancel) {}
                } message: {
                    Text("Se ripristini o cambi il dispositivo, giochi, salvataggi e stati andranno persi. Per conservare i salvataggi usa «Esporta salvataggi».")
                }
                if let size, size > 0 {
                    ShellInfoRow("Spazio dei giochi") { Text(verbatim: ByteCountFormatter.string(fromByteCount: size, countStyle: .file)).monospacedDigit() }
                }
            } header: { Text("Backup") } footer: {
                if content == .nothing { ShellFootnote(caption) }
                else { ShellFootnote(caption, "Gli stati di alcune console sono grandi: anche centinaia di MB ciascuno.") }
            }
            .task { if size == nil { size = await ShellBackupChoice.gamesSize() } }
        }
    }

    private func choose(_ chosen: ShellBackupChoice.Content) {
        content = chosen
        ShellBackupChoice.choose(chosen)
    }
    private var caption: String {
        switch content {
        case .all: "Il backup del dispositivo comprende anche le copie dei giochi, che possono occupare molto spazio su iCloud. Dopo un ripristino ritrovi tutto."
        case .saves: "Il backup è molto più piccolo, ma dopo aver ripristinato il dispositivo devi copiare di nuovo i giochi. Salvataggi, stati, memory card, copertine e impostazioni restano nel backup. Vale anche per i backup sul computer."
        case .nothing: "Giochi, salvataggi e stati non entrano nel backup: dopo aver ripristinato il dispositivo non ci saranno più. iOS include comunque le piccole preferenze dell'app e l'accesso all'account. Vale anche per i backup sul computer."
        }
    }
}
