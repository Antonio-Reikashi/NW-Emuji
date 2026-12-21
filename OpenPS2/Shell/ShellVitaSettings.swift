// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI

@MainActor
@Observable
private final class ShellVitaSettingsModel {
    let titleID: String
    var gameScope = false
    var values = Array(repeating: 0.0, count: Int(NWConfigCount.rawValue))
    var hasOverride = false
    var error: String?
    var confirmReset = false
    var confirmClearGraphics = false
    var confirmDefaults = false
    var cacheCleared = false
    var scope: String { gameScope ? titleID : "" }
    private var host: OpaquePointer? { NWVitaPlayHost.shared().handle }

    init(titleID: String) {
        self.titleID = titleID
        gameScope = !titleID.isEmpty && Self.hasProfile(titleID)
        reload()
    }
    private static func hasProfile(_ titleID: String) -> Bool {
        var error: NSString?
        guard NWVitaPlayHost.shared().prepare(&error), let host = NWVitaPlayHost.shared().handle else { return false }
        var snapshot = NWOfficialConfigValues()
        snapshot.struct_size = UInt32(MemoryLayout<NWOfficialConfigValues>.size)
        var message = [CChar](repeating: 0, count: 256)
        return NWOfficialConfigGet(host, titleID, &snapshot, &message, message.count) == 0 && snapshot.has_game_override != 0
    }

    func reload() {
        var prepareError: NSString?
        guard NWVitaPlayHost.shared().prepare(&prepareError), let host else {
            error = (prepareError as String?) ?? L("PSVEmuji-Core non disponibile."); return
        }
        var snapshot = NWOfficialConfigValues()
        snapshot.struct_size = UInt32(MemoryLayout<NWOfficialConfigValues>.size)
        var message = [CChar](repeating: 0, count: 1024)
        guard NWOfficialConfigGet(host, scope, &snapshot, &message, message.count) == 0 else {
            error = L("Impossibile leggere le impostazioni") + ": " + cText(message); return
        }
        values = withUnsafeBytes(of: snapshot.values) { Array($0.bindMemory(to: Double.self)) }
        if !titleID.isEmpty && !gameScope {
            snapshot.struct_size = UInt32(MemoryLayout<NWOfficialConfigValues>.size)
            _ = NWOfficialConfigGet(host, titleID, &snapshot, &message, message.count)
        }
        hasOverride = !titleID.isEmpty && snapshot.has_game_override != 0
    }
    func value(_ key: NWOfficialConfigKey) -> Double { values[Int(key.rawValue)] }
    func save(_ key: NWOfficialConfigKey, _ value: Double) {
        guard let host else { return }
        let creatingProfile = gameScope && !hasOverride
        var message = [CChar](repeating: 0, count: 1024)
        if NWOfficialConfigSet(host, scope, key, value, &message, message.count) != 0 {
            error = L("Impossibile salvare le impostazioni") + ": " + cText(message)
        } else if creatingProfile && key != NWConfigConfirmButton { seedRegionConfirm(host) }
        NWVitaPlayHost.shared().reloadPreferences()
        reload()
    }
    var automaticConfirm: Bool { NWVitaPlayHost.automaticConfirmButton }
    func setConfirm(_ value: Double) {
        NWVitaPlayHost.automaticConfirmButton = value < 0
        if value >= 0 { save(NWConfigConfirmButton, value) } else { reload() }
    }
    private func seedRegionConfirm(_ host: OpaquePointer) {
        guard NWVitaPlayHost.automaticConfirmButton, !titleID.isEmpty else { return }
        var message = [CChar](repeating: 0, count: 256)
        _ = NWOfficialConfigSet(host, titleID, NWConfigConfirmButton,
                                Double(NWVitaPlayHost.regionConfirmButton(forTitle: titleID)), &message, message.count)
    }
    static let recommended: [(NWOfficialConfigKey, Double)] = [
        (NWConfigResolution, 1), (NWConfigAnisotropy, 1), (NWConfigTextureCache, 1), (NWConfigHighAccuracy, 0),
        (NWConfigDisableSurfaceSync, 1), (NWConfigAsyncPipelines, 1), (NWConfigVSync, 1), (NWConfigVolume, 100), (NWConfigNGS, 1),
        (NWConfigPSTV, 0), (NWConfigModules, 0), (NWConfigImportTextures, 0), (NWConfigShowShaders, 0), (NWConfigPerformance, 0),
        (NWConfigPerformanceDetail, 0), (NWConfigPerformancePosition, 0), (NWConfigAnalogMultiplier, 1), (NWConfigLogLevel, 3),
        (NWConfigThermalProtection, 1), (NWConfigPrecompileShaders, 1), (NWConfigTouchMode, 0),
    ]
    func restoreRecommended(_ editable: (NWOfficialConfigKey) -> Bool) {
        guard let host else { return }
        let creatingProfile = gameScope && !hasOverride
        var message = [CChar](repeating: 0, count: 1024)
        var wrote = false
        for (key, value) in Self.recommended where editable(key) && self.value(key) != value {
            if NWOfficialConfigSet(host, scope, key, value, &message, message.count) != 0 {
                error = L("Impossibile salvare le impostazioni") + ": " + cText(message)
                break
            }
            wrote = true
        }
        if creatingProfile && wrote { seedRegionConfirm(host) }
        NWVitaPlayHost.shared().reloadPreferences()
        reload()
    }
    func clearGraphics() {
        guard let host else { return }
        var message = [CChar](repeating: 0, count: 1024)
        if NWOfficialClearGraphicsCache(host, titleID, &message, message.count) != 0 {
            error = L("Impossibile cancellare la cache grafica") + ": " + cText(message)
        } else { cacheCleared = true }
    }
    func resetGame() {
        guard let host else { return }
        var message = [CChar](repeating: 0, count: 1024)
        if NWOfficialConfigResetGame(host, titleID, &message, message.count) != 0 {
            error = L("Impossibile salvare le impostazioni") + ": " + cText(message)
        }
        gameScope = false
        reload()
    }
}

private enum ShellVitaSaveAnywhere {
    static let patchName = "Save anywhere"
    private static var configURL: URL {
        NWStorage.vitaEngine.appendingPathComponent("patch/patch_config.xml")
    }
    static func key(for titleID: String) -> String? {
        guard !titleID.isEmpty,
              let url = Bundle.main.url(forResource: "patchlist", withExtension: "xml", subdirectory: "VitaPatches"),
              let xml = try? String(contentsOf: url, encoding: .utf8) else { return nil }
        for group in xml.components(separatedBy: "<TitleID>").dropFirst() {
            guard group.contains("<ID>\(titleID)</ID>"), let start = group.range(of: "<Metadata") else { continue }
            let tag = String(group[start.lowerBound...].prefix { $0 != ">" })
            func attribute(_ name: String) -> String? {
                guard let open = tag.range(of: " \(name)=\"") else { return nil }
                return String(tag[open.upperBound...].prefix { $0 != "\"" })
            }
            guard attribute("Name") == patchName, let nid = attribute("NID") else { continue }
            return [titleID, attribute("AppVer") ?? "", attribute("AppElf") ?? "eboot.bin", nid, patchName].joined(separator: "|")
        }
        return nil
    }
    static func isEnabled(_ key: String) -> Bool {
        ((try? String(contentsOf: configURL, encoding: .utf8)) ?? "").contains("Key=\"\(key)\"")
    }
    static func setEnabled(_ key: String, _ on: Bool) -> Bool {
        var config = (try? String(contentsOf: configURL, encoding: .utf8)) ?? "<?xml version=\"1.0\"?>\n<PatchConfig>\n</PatchConfig>\n"
        config = config.components(separatedBy: "\n").filter { !$0.contains("Key=\"\(key)\"") }.joined(separator: "\n")
        if on {
            guard let close = config.range(of: "</PatchConfig>", options: .backwards) else { return false }
            config.insert(contentsOf: "\t<Enabled Key=\"\(key)\" />\n", at: close.lowerBound)
        }
        do {
            try FileManager.default.createDirectory(at: configURL.deletingLastPathComponent(), withIntermediateDirectories: true)
            try config.write(to: configURL, atomically: true, encoding: .utf8)
            return true
        } catch { return false }
    }
}

private func cText(_ buffer: [CChar]) -> String {
    String(decoding: buffer.prefix { $0 != 0 }.map { UInt8(bitPattern: $0) }, as: UTF8.self)
}

private struct ShellVitaChoice: Identifiable { let value: Double; let label: String; var id: Double { value } }
private func choice(_ value: Double, _ label: String) -> ShellVitaChoice { ShellVitaChoice(value: value, label: label) }
private let vitaLanguages: [ShellVitaChoice] = [
    choice(0, "日本語"), choice(1, "English (US)"), choice(2, "Français"), choice(3, "Español"), choice(4, "Deutsch"), choice(5, "Italiano"),
    choice(6, "Nederlands"), choice(7, "Português"), choice(8, "Русский"), choice(9, "한국어"), choice(10, "繁體中文"), choice(11, "简体中文"),
    choice(12, "Suomi"), choice(13, "Svenska"), choice(14, "Dansk"), choice(15, "Norsk"), choice(16, "Polski"), choice(17, "Português (Brasil)"),
    choice(18, "English (UK)"), choice(19, "Türkçe")]

struct ShellVitaSettingsView: View {
    let titleID: String
    @State private var model: ShellVitaSettingsModel
    private let saveAnywhereKey: String?
    @State private var saveAnywhere: Bool

    init(titleID: String) {
        self.titleID = titleID
        _model = State(initialValue: ShellVitaSettingsModel(titleID: titleID))
        let key = ShellVitaSaveAnywhere.key(for: titleID)
        saveAnywhereKey = key
        _saveAnywhere = State(initialValue: key.map(ShellVitaSaveAnywhere.isEnabled) ?? false)
    }

    var body: some View {
        ShellForm {
            if !titleID.isEmpty {
                let folder = NWVitaGames.location(titleID)
                ShellCompressSection(target: ShellVitaLibrary.shared.titles.first { $0.id == titleID }.flatMap(ShellVitaLibrary.shared.compressTarget),
                                     current: ShellCompressTarget.compressedFormat(of: folder),
                                     expand: ShellVitaLibrary.shared.titles.first { $0.id == titleID }.flatMap(ShellVitaLibrary.shared.expandTarget))
                Section {
                    Picker("Ambito", selection: Binding(get: { model.gameScope }, set: { model.gameScope = $0; model.reload() })) {
                        Text("Globale").tag(false)
                        Text(verbatim: titleID).tag(true)
                    }
                    .pickerStyle(.segmented)
                    Text(model.gameScope ? "Le modifiche creano un profilo completo per questo gioco." : "Le impostazioni globali valgono per i giochi senza un profilo dedicato.")
                        .font(.caption).foregroundStyle(ShellPage.secondary)
                    if model.hasOverride {
                        Button("Usa impostazioni globali", role: .destructive) { model.confirmReset = true }
                    }
                }
            }
            if let key = saveAnywhereKey {
                Section {
                    Toggle(isOn: Binding(get: { saveAnywhere }, set: { on in
                        if ShellVitaSaveAnywhere.setEnabled(key, on) { saveAnywhere = on }
                        else { model.error = L("Impossibile salvare le impostazioni") }
                    })) {
                        VStack(alignment: .leading, spacing: 3) { Text("Salva ovunque"); ShellRemark("Dal prossimo avvio") }
                    }
                    .accessibilityIdentifier("nw.vita.save-anywhere")
                } header: { Text("Salvataggi") } footer: { ShellFootnote("Il salvataggio del gioco si apre anche lontano dai punti di salvataggio, quando ti muovi liberamente. Durante eventi, battaglie e cambi di scena resta come nel gioco originale.") }
            }
            Section {
                pick(NWConfigResolution, "Risoluzione del gioco", [choice(1, "Originale (1×)"), choice(2, "2×"), choice(3, "3×")])
                if model.value(NWConfigResolution) > 1 {
                    ShellNote(.caution, "Sopra 1× il dispositivo scalda di più, la batteria dura meno e un gioco pesante può rallentare.")
                }
                pick(NWConfigScreenFilter, "Filtro schermo", [choice(0, "Morbido"), choice(1, "Pixel netti"), choice(2, "Nitido"), choice(5, "Molto nitido"), choice(3, "Bordi lisci"), choice(4, "Bordi lisci, più precisi")])
                    .disabled(ShellUpscale.mode(.vita) != .off)
                pick(NWConfigAnisotropy, "Filtro anisotropico", [1, 2, 4, 8, 16].map { choice(Double($0), "\($0)×") }, verbatim: true)
                pick(NWConfigDisplayMode, "Visualizzazione", [choice(0, "Adatta"), choice(1, "Allunga"), choice(2, "Pixel perfect")])
                flag(NWConfigVSync, "Sincronizzazione verticale")
            } header: { Text("Grafica") } footer: { ShellFootnote("Più il numero è alto, più l’immagine è nitida, ma il dispositivo lavora, scalda e consuma di più. 1× è l’immagine della console originale, 2× è due volte più larga e più alta. Se il gioco rallenta, abbassa il numero.", "La risoluzione cambia dal prossimo avvio del gioco.", "Il filtro schermo decide se l’immagine appare più morbida o più netta, senza cambiare la velocità del gioco. Provali e tieni quello che ti piace di più. Quando Emuji-Upscale è attivo, il filtro non viene usato.") }
            Section("Immagine e fluidità") {
                if ShellUpscale.supports(.vita) { ShellUpscaleRows(console: .vita) }
                ShellFrameGenRows(store: .vita(value: { model.value(NWConfigFrameInterpolation) }, set: { model.save(NWConfigFrameInterpolation, $0) }))
                    .disabled(!enabled(NWConfigFrameInterpolation))
                if NWVitaPlayHost.canSetSpeed { ShellFastForwardRow(game: titleID.isEmpty ? nil : ShellVitaSession.fastForwardKey(titleID)) }
            }
            Section {
                flag(NWConfigPrecompileShaders, "Precompila gli shader all’avvio")
                pick(NWConfigAsyncPipelines, "Compilazione delle pipeline", [
                    choice(1, "Asincrona (meno scatti, possibili elementi in ritardo)"),
                    choice(0, "Sincrona (nessun elemento in ritardo, possibili scatti la prima volta)")])
                flag(NWConfigShowShaders, "Mostra compilazione shader")
                if !titleID.isEmpty {
                    Button("Cancella cache grafica di questo gioco", role: .destructive) { model.confirmClearGraphics = true }
                    if model.cacheCleared { Text("Cache grafica cancellata.").font(.caption).foregroundStyle(ShellPage.positive) }
                }
            } header: { Text("Shader e pipeline") } footer: { ShellFootnote("La precompilazione prepara all'avvio la grafica già vista, per avere meno scatti durante il gioco.") }
            Section {
                slider(NWConfigVolume, "Volume", 0...100)
                flag(NWConfigNGS, "NGS")
            } header: { Text("Audio") } footer: { ShellFootnote("NGS è il motore audio che usano quasi tutti i giochi: spegnilo solo se un gioco si blocca all'avvio, ma resterà muto in parte.") }
            Section {
                pick(NWConfigSystemLanguage, "Lingua del sistema Vita", vitaLanguages, verbatim: true)
                ShellPicker("Lingua delle finestre di sistema", selection: binding(NWConfigDialogLanguage)) {
                    Text("Come la lingua del sistema").tag(-1.0)
                    ForEach(vitaLanguages) { item in Text(verbatim: item.label).tag(item.value) }
                } note: { caption(NWConfigDialogLanguage) }
                .disabled(!enabled(NWConfigDialogLanguage))
                if let key = languageFromRegionKey {
                    Toggle(isOn: Binding(get: { model.value(key) != 0 }, set: { model.save(key, $0 ? 1 : 0) })) {
                        VStack(alignment: .leading, spacing: 3) {
                            Text("Lingua secondo la regione del gioco")
                            ShellCaption("Il gioco e le sue finestre di sistema usano la lingua della sua regione: un gioco giapponese resta in giapponese. Nei giochi europei e americani resta la lingua del sistema Vita, se quella regione la prevede.")
                            caption(key)
                        }
                    }
                    .disabled(!enabled(key))
                    .accessibilityIdentifier("nw.vita.language-from-region")
                }
                if model.gameScope {
                    pick(NWConfigConfirmButton, "Tasto conferma", [choice(0, "○"), choice(1, "✕")], verbatim: true)
                } else {
                    ShellPicker("Tasto conferma", selection: Binding(get: { model.automaticConfirm ? -1 : model.value(NWConfigConfirmButton) },
                                                                set: { model.setConfirm($0) })) {
                        Text("Automatico (regione del gioco)").tag(-1.0)
                        Text(verbatim: "○").tag(0.0)
                        Text(verbatim: "✕").tag(1.0)
                    }
                }
                pick(NWConfigDateFormat, "Formato data", [choice(0, "YYYY/MM/DD"), choice(1, "DD/MM/YYYY"), choice(2, "MM/DD/YYYY")], verbatim: true)
                pick(NWConfigTimeFormat, "Formato ora", [choice(0, "12 ore"), choice(1, "24 ore")])
                flag(NWConfigPSTV, "Modalità PSTV")
            } header: { Text("Sistema") } footer: { ShellFootnote("In automatico i giochi giapponesi e asiatici confermano con ○, gli altri con ✕, come sulle console di quella regione. Per studiare con i giochi giapponesi scegli anche la lingua giapponese. La modalità PSTV fa credere al gioco di girare su PS TV (senza touch).") }
            Section("Comandi") {
                slider(NWConfigAnalogMultiplier, "Sensibilità stick", 0.5...2)
                pick(NWConfigTouchMode, "Touch anteriore/posteriore", [choice(0, "Anteriore"), choice(1, "Posteriore"), choice(2, "Diviso: sinistra posteriore"), choice(3, "Disattivato")])
            }
            Section {
                flag(NWConfigThermalProtection, "Protezione dal calore")
                flag(NWConfigPerformance, "Statistiche prestazioni")
                if model.value(NWConfigPerformance) != 0 {
                    pick(NWConfigPerformanceDetail, "Dettaglio statistiche", [choice(0, "Minimo"), choice(1, "Basso"), choice(2, "Medio"), choice(3, "Massimo")])
                    pick(NWConfigPerformancePosition, "Posizione statistiche", [choice(0, "Alto sinistra"), choice(1, "Alto centro"), choice(2, "Alto destra"), choice(3, "Basso sinistra"), choice(4, "Basso centro"), choice(5, "Basso destra")])
                }
            } header: { Text("Prestazioni e calore") } footer: { ShellFootnote("Con la protezione dal calore, quando l'iPhone scotta il motore abbassa il carico grafico invece di rallentare di colpo. Le statistiche compaiono sopra il gioco.") }
            Section {
                ShellNote(.caution, "Opzioni per giochi con problemi specifici: lasciale ai valori consigliati se il gioco funziona.")
                flag(NWConfigTextureCache, "Cache texture")
                flag(NWConfigHighAccuracy, "Alta precisione")
                flag(NWConfigDisableSurfaceSync, "Disattiva sincronizzazione superfici")
                pick(NWConfigModules, "Modalità moduli", [choice(0, "Automatica"), choice(1, "Automatica e manuale"), choice(2, "Manuale")])
                flag(NWConfigImportTextures, "Importa texture sostitutive")
                pick(NWConfigLogLevel, "Livello log", [choice(0, "Traccia"), choice(1, "Debug"), choice(2, "Informazioni"), choice(3, "Avvisi"), choice(4, "Errori"), choice(5, "Critico"), choice(6, "Disattivato")])
                Button("Ripristina valori consigliati", role: .destructive) { model.confirmDefaults = true }
            } header: { Text("Avanzate") } footer: { ShellFootnote("Senza cache texture e con l'alta precisione il gioco è più fedele ma molto più lento e caldo. La sincronizzazione superfici serve per le miniature dei salvataggi. Le texture sostitutive si leggono dalla cartella Mods/PS Vita/textures (app File).") }
        }
        .alert("Impostazioni", isPresented: Binding(get: { model.error != nil }, set: { if !$0 { model.error = nil } })) {
            Button("Chiudi", role: .cancel) { model.error = nil }
        } message: { Text(model.error ?? "") }
        .confirmationDialog("Cancella cache grafica di questo gioco", isPresented: $model.confirmClearGraphics, titleVisibility: .visible) {
            Button("Cancella cache", role: .destructive) { model.clearGraphics() }
            Button("Annulla", role: .cancel) {}
        } message: { Text("La cache verrà ricreata dal prossimo avvio del gioco.") }
        .confirmationDialog("Ripristina valori consigliati", isPresented: $model.confirmDefaults, titleVisibility: .visible) {
            Button("Ripristina", role: .destructive) { model.restoreRecommended { enabled($0) } }
            Button("Annulla", role: .cancel) {}
        } message: { Text("Le opzioni PS Vita di questo ambito tornano ai valori consigliati.") }
        .confirmationDialog("Usa impostazioni globali", isPresented: $model.confirmReset, titleVisibility: .visible) {
            Button("Ripristina", role: .destructive) { model.resetGame() }
            Button("Annulla", role: .cancel) {}
        } message: { Text("Il profilo di questo gioco verrà rimosso.") }
        .accessibilityIdentifier("nw.vita.settings")
    }

    private var languageFromRegionKey: NWOfficialConfigKey? {
        let raw = NWConfigFrameInterpolation.rawValue + 1
        return raw < NWConfigCount.rawValue ? NWOfficialConfigKey(rawValue: raw) : nil
    }
    private func enabled(_ key: NWOfficialConfigKey) -> Bool { !model.gameScope || NWOfficialConfigSupportsGame(key) != 0 }
    @ViewBuilder private func caption(_ key: NWOfficialConfigKey) -> some View {
        if !enabled(key) { ShellRemark("Solo globale") }
        else if NWOfficialConfigNeedsRestart(key) != 0 { ShellRemark("Dal prossimo avvio") }
    }
    private func binding(_ key: NWOfficialConfigKey) -> Binding<Double> {
        Binding(get: { model.value(key) }, set: { model.save(key, $0) })
    }
    private func flag(_ key: NWOfficialConfigKey, _ title: LocalizedStringKey) -> some View {
        Toggle(isOn: Binding(get: { model.value(key) != 0 }, set: { model.save(key, $0 ? 1 : 0) })) {
            VStack(alignment: .leading, spacing: 3) { Text(title); caption(key) }
        }.disabled(!enabled(key))
    }
    private func pick(_ key: NWOfficialConfigKey, _ title: LocalizedStringKey, _ choices: [ShellVitaChoice], verbatim: Bool = false) -> some View {
        ShellPicker(title, selection: binding(key)) {
            ForEach(choices) { item in
                if verbatim { Text(verbatim: item.label).tag(item.value) } else { Text(LocalizedStringKey(item.label)).tag(item.value) }
            }
        } note: { caption(key) }
        .disabled(!enabled(key))
    }
    private func slider(_ key: NWOfficialConfigKey, _ title: LocalizedStringKey, _ range: ClosedRange<Double>) -> some View {
        let volume = key == NWConfigVolume
        return VStack(alignment: .leading, spacing: 4) {
            ShellSliderRow(title, value: volume ? "\(Int(model.value(key).rounded()))%" : model.value(key).formatted(.number.precision(.fractionLength(2))) + "×",
                           position: Binding(get: { model.value(key) }, set: { model.values[Int(key.rawValue)] = $0 }), in: range, step: volume ? 1 : 0.01) {
                if !$0 { model.save(key, model.value(key)) }
            }
            caption(key)
        }.disabled(!enabled(key))
    }
}
