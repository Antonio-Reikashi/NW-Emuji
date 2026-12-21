// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UniformTypeIdentifiers

struct ShellCheatsView: View {
    let iso: String?
    let title: String
    @Environment(\.dismiss) private var dismiss
    @State private var cheats: [String] = []
    @State private var patches: [String] = []
    @State private var enabledCheats: Set<String> = []
    @State private var enabledPatches: Set<String> = []
    @State private var importing = false
    @State private var importAsCheat = true
    @State private var note: String?

    var body: some View {
        ShellForm {
            if let note { Section { Text(LocalizedStringKey(note)).font(.footnote).foregroundStyle(.secondary) } }
            Section {
                if cheats.isEmpty { Text("Nessun trucco per questo gioco.").foregroundStyle(.secondary) }
                ForEach(cheats, id: \.self) { name in
                    Toggle(name, isOn: Binding(get: { enabledCheats.contains(name) }, set: { on in
                        if on { enabledCheats.insert(name) } else { enabledCheats.remove(name) }
                        save(cheat: true)
                    }))
                }
                Button("Importa un file di trucchi (.pnach)…") { importAsCheat = true; importing = true }
            } header: { Text("Trucchi") } footer: { ShellFootnote("I trucchi cambiano il gioco: attivali solo se sai cosa fanno. Si applicano subito.") }
            Section {
                if patches.isEmpty { Text("Nessuna patch per questo gioco.").foregroundStyle(.secondary) }
                ForEach(patches, id: \.self) { name in
                    Toggle(name, isOn: Binding(get: { enabledPatches.contains(name) }, set: { on in
                        if on { enabledPatches.insert(name) } else { enabledPatches.remove(name) }
                        save(cheat: false)
                    }))
                }
                Button("Importa un file di patch (.pnach)…") { importAsCheat = false; importing = true }
            } header: { Text("Patch") } footer: { ShellFootnote("Patch di compatibilità o miglioramento (per esempio widescreen).") }
            ShellWidescreenSearchSection(iso: iso)
        }
        .navigationTitle(title)
        .navigationBarTitleDisplayMode(.inline)
        .shellCloseButton()
        .onAppear(perform: reload)
        .fileImporter(isPresented: $importing, allowedContentTypes: [.data, .plainText], allowsMultipleSelection: false) { result in
            guard case .success(let urls) = result, let url = urls.first else { return }
            install(url, asCheat: importAsCheat)
        }
    }

    private func groups(asCheat: Bool) -> [String] {
        guard let path = ARMSX2Bridge.pnachPath(forISO: iso, asCheat: asCheat),
              let text = try? String(contentsOfFile: path, encoding: .utf8) else { return [] }
        var names: [String] = []
        for line in text.components(separatedBy: .newlines) {
            let trimmed = line.trimmingCharacters(in: .whitespaces)
            guard trimmed.hasPrefix("["), trimmed.hasSuffix("]"), trimmed.count > 2 else { continue }
            let name = String(trimmed.dropFirst().dropLast()).trimmingCharacters(in: .whitespaces)
            if !name.isEmpty, !names.contains(name) { names.append(name) }
        }
        return names
    }

    private func reload() {
        cheats = groups(asCheat: true)
        patches = groups(asCheat: false)
        enabledCheats = Set(ARMSX2Bridge.patchEnableList(forISO: iso, section: "Cheats", key: "Enable"))
        enabledPatches = Set(ARMSX2Bridge.patchEnableList(forISO: iso, section: "Patches", key: "Enable"))
    }

    private func save(cheat: Bool) {
        if cheat {
            ARMSX2Bridge.setPatchEnableList(cheats.filter { enabledCheats.contains($0) }, forISO: iso, section: "Cheats", key: "Enable")
            if !enabledCheats.isEmpty { ARMSX2Bridge.setINIBool("EmuCore", key: "EnableCheats", value: true) }
        } else {
            ARMSX2Bridge.setPatchEnableList(patches.filter { enabledPatches.contains($0) }, forISO: iso, section: "Patches", key: "Enable")
        }
        ARMSX2Bridge.flushINISettings()
        ARMSX2Bridge.reloadPatches()
    }

    private func install(_ url: URL, asCheat: Bool) {
        let scoped = url.startAccessingSecurityScopedResource()
        defer { if scoped { url.stopAccessingSecurityScopedResource() } }
        guard let target = ARMSX2Bridge.pnachPath(forISO: iso, asCheat: asCheat) else { note = "Impossibile trovare il percorso per questo gioco."; return }
        do {
            let data = try Data(contentsOf: url)
            guard data.count < 2_000_000, String(data: data, encoding: .utf8) != nil else { note = "Il file non è un .pnach di testo."; return }
            try FileManager.default.createDirectory(at: URL(fileURLWithPath: target).deletingLastPathComponent(), withIntermediateDirectories: true)
            try data.write(to: URL(fileURLWithPath: target), options: .atomic)
            note = "File importato."
            ARMSX2Bridge.reloadPatches()
            reload()
        } catch { note = error.localizedDescription }
    }
}

struct ShellWidescreenSearchSection: View {
    let iso: String?
    @State private var found = false

    private var forRunningGame: Bool {
        guard ARMSX2Bridge.isVMRunning() else { return false }
        guard let iso else { return true }
        return ARMSX2Bridge.currentGameISOName().map { iso.hasSuffix($0) || $0.hasSuffix(iso) } ?? false
    }

    var body: some View {
        Section {
            TimelineView(.periodic(from: .now, by: 1)) { _ in
                let status = ARMSX2Bridge.widescreenSearchStatus().map(\.intValue)
                if let line = Self.statusLine(status) {
                    Text(line).font(.footnote).foregroundStyle(.secondary)
                }
            }
            if found {
                Toggle("Usa il widescreen trovato", isOn: ShellINI.bool("EmuCore", "EnableWideScreenPatches", false, iso: iso))
                Button("Dimentica il widescreen trovato", role: .destructive) { forget() }
            }
            if forRunningGame {
                Button("Cerca il widescreen per questo gioco") { start() }
            }
        } header: { Text("Widescreen automatico (beta)") } footer: { ShellFootnote("Torna al gioco in una scena 3D. Per circa un minuto l'app riporta più volte il gioco allo stesso istante, prova i punti in cui il gioco prepara l'immagine 4:3 e tiene quello che la allarga davvero; poi il gioco riprende da dove eri. Salva prima la partita: una prova può bloccare il gioco.") }
        .onAppear { found = patchExists() }
    }

    private static func statusLine(_ status: [Int]) -> String? {
        guard status.count == 3 else { return nil }
        switch status[0] {
        case 1: return L("In attesa che il gioco riparta…")
        case 2: return L("Ricerca in corso: %1$d di %2$d", status[1], status[2])
        case 3: return L("Widescreen trovato e attivo.")
        case 4: return L("Nessuna modifica adatta trovata in questo gioco.")
        case 5: return L("Da questo punto il gioco non si ripete uguale: riprova in un altro momento.")
        case 6: return L("Ricerca non riuscita.")
        case 7: return L("Widescreen trovato e attivo: per non deformare l'immagine il gioco mostra un po' meno in alto e in basso. Puoi disattivarlo quando vuoi con «Usa il widescreen trovato».")
        default: return nil
        }
    }

    private func patchExists() -> Bool {
        guard let path = ARMSX2Bridge.widescreenPatchPath(forISO: iso) else { return false }
        return FileManager.default.fileExists(atPath: path)
    }

    private func start() {
        ShellINI.bool("EmuCore", "EnableWideScreenPatches", false, iso: iso).wrappedValue = true
        ARMSX2Bridge.flushINISettings()
        ARMSX2Bridge.startWidescreenSearch()
    }

    private func forget() {
        if let path = ARMSX2Bridge.widescreenPatchPath(forISO: iso) { try? FileManager.default.removeItem(atPath: path) }
        found = false
        ARMSX2Bridge.reloadPatches()
    }
}
