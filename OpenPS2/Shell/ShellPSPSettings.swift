// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI

@MainActor
@Observable
private final class ShellPSPSettingsModel {
    let inGame: Bool
    var gameScope = false
    var values: [String: Double] = [:]
    var game = ""
    var hasProfile = false
    var perGame: Set<String> = []
    var restart: Set<String> = []
    var defaults: [String: Double] = [:]
    var confirmReset = false
    var confirmDefaults = false

    init(inGame: Bool) {
        self.inGame = inGame
        if inGame { readInfo() }
    }
    private var loaded = false
    func load() {
        readInfo()
        if !loaded { gameScope = inGame && hasProfile; loaded = true }
        reload()
    }
    private func readInfo() {
        let info = NWPSPConfigInfo() ?? [:]
        game = inGame ? (info["game"] as? String ?? "") : ""
        hasProfile = !game.isEmpty && (info["gameProfile"] as? NSNumber)?.boolValue == true
        perGame = Set(info["perGame"] as? [String] ?? [])
        restart = Set(info["restart"] as? [String] ?? [])
        defaults = (info["defaults"] as? [String: NSNumber] ?? [:]).mapValues(\.doubleValue)
    }
    var global: Bool { !(inGame && !game.isEmpty && gameScope) }
    var nickname = ""
    func reload() {
        values = (NWPSPConfigValuesForScope(global) ?? [:]).mapValues(\.doubleValue)
        nickname = NWPSPConfigNicknameForScope(global) ?? ""
    }
    func saveNickname() {
        guard loaded, nickname != (NWPSPConfigNicknameForScope(global) ?? "") else { return }
        _ = NWPSPConfigSetNicknameForScope(nickname, global)
        readInfo()
        reload()
    }
    func value(_ key: String) -> Double { values[key] ?? defaults[key] ?? 0 }
    func set(_ key: String, _ value: Double) {
        guard NWPSPConfigSetForScope(key, NSNumber(value: value), global) else { return }
        if key == "analogDeadzone" { UserDefaults.standard.set(value, forKey: "nw.psp.controller.deadzone") }
        readInfo()
        reload()
    }
    func useGlobal() {
        _ = NWPSPConfigDeleteGameProfile()
        gameScope = false
        readInfo()
        reload()
    }
    func restoreDefaults(_ keys: [String]) {
        for key in keys where editable(key) {
            if let value = defaults[key] { _ = NWPSPConfigSetForScope(key, NSNumber(value: value), global) }
        }
        if let deadzone = defaults["analogDeadzone"], editable("analogDeadzone") {
            UserDefaults.standard.set(deadzone, forKey: "nw.psp.controller.deadzone")
        }
        readInfo()
        reload()
    }
    func editable(_ key: String) -> Bool { global || perGame.contains(key) }
}

private struct ShellPSPChoice: Identifiable { let value: Double; let label: String; var id: Double { value } }
private func choice(_ value: Double, _ label: String) -> ShellPSPChoice { ShellPSPChoice(value: value, label: label) }

@MainActor
enum ShellPSPLibraryEngine {
    private static var screens = 0
    private static var pending: DispatchWorkItem?

    static func screenAppeared() {
        screens += 1
        pending?.cancel(); pending = nil
    }
    static func screenDisappeared() {
        screens = max(0, screens - 1)
        guard screens == 0 else { return }
        pending?.cancel()
        let work = DispatchWorkItem {
            MainActor.assumeIsolated {
                pending = nil
                guard screens == 0, !ShellPSPSession.isRunning else { return }
                NWPSPShutdown()
            }
        }
        pending = work
        DispatchQueue.main.asyncAfter(deadline: .now() + 1, execute: work)
    }
}

struct ShellPSPSettings: View {
    var inGame = false
    @State private var model: ShellPSPSettingsModel
#if NW_TOOLS_DEV_IMPORT
    @MainActor static var devScrollTarget: String?
#endif

    init(inGame: Bool = false) {
        self.inGame = inGame
        _model = State(initialValue: ShellPSPSettingsModel(inGame: inGame))
    }

    static let allKeys = ["internalResolution", "textureFiltering", "smart2DFiltering", "anisotropy", "msaa", "displayFilter",
                          "lowerResolutionEffects", "lensFlareOcclusion", "textureUpscaleLevel", "textureUpscaleType", "deposterize",
                          "replaceTextures", "saveNewTextures", "replacementLoadSpeed", "frameSkip", "autoFrameSkip", "skipBufferEffects",
                          "skipGPUReadbacks", "renderDuplicateFrames", "frameInterpolation", "frameInterpolationTarget", "frameInterpolationReduceLoad", "limit30", "cpuClock", "sound", "gameVolume",
                          "reverbVolume", "altSpeedVolume", "audioSync", "fillAudioGaps", "separateSASThread", "audioMixWithOthers",
                          "audioRespectSilent", "language", "confirmButton", "dateFormat", "timeFormat", "pspModel", "extendedMemory", "cheats",
                          "autoLoadState", "analogDeadzone", "analogSensitivity", "hardwareTransform", "ioTiming", "funcReplacements",
                          "forceLagSync", "dayLightSavings"]

    var body: some View {
        ScrollViewReader { proxy in
            ShellForm {
                scopeSection
                graphics
                textures
                performance
                audio
                system
                controls
                advanced
            }
            .onAppear {
#if NW_TOOLS_DEV_IMPORT
                if let target = Self.devScrollTarget {
                    DispatchQueue.main.asyncAfter(deadline: .now() + 0.6) { proxy.scrollTo(target, anchor: .top) }
                }
#endif
                _ = proxy
            }
        }
        .navigationTitle("PSP")
        .confirmationDialog("Usa impostazioni globali", isPresented: $model.confirmReset, titleVisibility: .visible) {
            Button("Ripristina", role: .destructive) { model.useGlobal() }
            Button("Annulla", role: .cancel) {}
        } message: { Text("Il profilo di questo gioco verrà rimosso.") }
        .confirmationDialog("Ripristina valori consigliati", isPresented: $model.confirmDefaults, titleVisibility: .visible) {
            Button("Ripristina", role: .destructive) { model.restoreDefaults(Self.allKeys) }
            Button("Annulla", role: .cancel) {}
        } message: { Text("Le opzioni PSP di questo ambito tornano ai valori consigliati.") }
        .accessibilityIdentifier("nw.psp.settings")
        .onAppear {
            if !inGame { ShellPSPLibraryEngine.screenAppeared() }
            model.load()
        }
        .onDisappear { if !inGame { ShellPSPLibraryEngine.screenDisappeared() } }
    }

    @ViewBuilder private var scopeSection: some View {
        if model.inGame && !model.game.isEmpty {
            Section {
                Picker("Ambito", selection: Binding(get: { model.gameScope }, set: { model.gameScope = $0; model.reload() })) {
                    Text("Globale").tag(false)
                    Text(verbatim: model.game).tag(true)
                }
                .pickerStyle(.segmented)
                Text(model.gameScope ? "Le modifiche creano un profilo completo per questo gioco." : "Le impostazioni globali valgono per i giochi senza un profilo dedicato.")
                    .font(.caption).foregroundStyle(ShellPage.secondary)
                if model.hasProfile {
                    Button("Usa impostazioni globali", role: .destructive) { model.confirmReset = true }
                }
            }
            .id("scope")
        }
    }

    private var graphics: some View {
        Section {
            pick("internalResolution", "Risoluzione del gioco", "Più il numero è alto, più l’immagine è nitida, ma il dispositivo lavora, scalda e consuma di più. 1× è l’immagine della console originale, 2× è due volte più larga e più alta. Se il gioco rallenta, abbassa il numero.",
                 [choice(0, "Automatica (schermo)"), choice(1, "Originale (1×)")] + (2...5).map { choice(Double($0), "\($0)×") })
            pick("textureFiltering", "Filtro texture", "Come vengono smussate le texture del gioco.",
                 [choice(1, "Automatico"), choice(2, "Pixel (più vicino)"), choice(3, "Lineare"), choice(4, "Automatico, alta qualità")])
            flag("smart2DFiltering", "Filtro 2D intelligente", "Evita bordi sfocati negli sfondi e nelle interfacce 2D.")
            pick("anisotropy", "Filtro anisotropico", "Texture più nitide sulle superfici viste di sbieco.",
                 [choice(0, "Disattivato"), choice(1, "2×"), choice(2, "4×"), choice(3, "8×"), choice(4, "16×")])
            pick("msaa", "Antialiasing (MSAA)", "Smussa i bordi dei poligoni; sulle GPU dei telefoni costa molto.",
                 [choice(0, "Disattivato"), choice(1, "2×"), choice(2, "4×")])
            pick("displayFilter", "Filtro schermo", "Il filtro schermo decide se l’immagine appare più morbida o più netta, senza cambiare la velocità del gioco. Provali e tieni quello che ti piace di più. Quando Emuji-Upscale è attivo, il filtro non viene usato.",
                 [choice(1, "Morbido"), choice(2, "Pixel netti")])
            pick("lowerResolutionEffects", "Effetti a risoluzione ridotta", "Disegna bagliori ed effetti a risoluzione più bassa per eliminare righe e artefatti.",
                 [choice(0, "Disattivato"), choice(1, "Sicuro"), choice(2, "Bilanciato"), choice(3, "Aggressivo")])
            pick("lensFlareOcclusion", "Occlusione dei bagliori", "Nasconde i riflessi di luce dietro gli oggetti, come sulla console.",
                 [choice(0, "Automatico"), choice(1, "Basso"), choice(2, "Disattivato"), choice(3, "Sempre attivo")])
        } header: { Text("Grafica").id("graphics") }
    }

    private var textures: some View {
        Section {
            pick("textureUpscaleLevel", "Upscaling texture", "Ingrandisce le texture con un algoritmo sulla CPU: più dettaglio, più lavoro.",
                 [choice(1, "Disattivato"), choice(2, "2×"), choice(3, "3×")])
            pick("textureUpscaleType", "Tipo di upscaling", "Algoritmo usato per ingrandire le texture.",
                 [choice(0, "xBRZ"), choice(1, "Ibrido"), choice(2, "Bicubico"), choice(3, "Ibrido + bicubico")])
            flag("deposterize", "Deposterizza", "Ammorbidisce le bande di colore nelle texture ingrandite.")
            flag("replaceTextures", "Texture sostitutive", "Carica i pacchetti di texture dalla cartella Mods/PSP (app File).")
            flag("saveNewTextures", "Salva nuove texture", "Salva le texture del gioco per creare un pacchetto sostitutivo (occupa spazio).")
            pick("replacementLoadSpeed", "Caricamento texture sostitutive", "Velocità con cui le texture sostitutive vengono caricate durante il gioco.",
                 [choice(0, "Lento (fluido)"), choice(1, "Medio"), choice(2, "Veloce"), choice(3, "Istantaneo (può scattare)")])
        } header: { Text("Texture").id("textures") }
    }

    private var performance: some View {
        Section {
            pick("frameSkip", "Fotogrammi da saltare", "Salta alcuni fotogrammi per mantenere la velocità nei giochi pesanti.",
                 [choice(0, "Nessuno")] + (1...4).map { choice(Double($0), "\($0)") })
            flag("autoFrameSkip", "Salta fotogrammi automaticamente", "Salta fotogrammi solo quando il gioco rallenta.")
            flag("skipBufferEffects", "Salta effetti del buffer", "Più veloce, ma alcuni effetti grafici possono mancare.")
            pick("skipGPUReadbacks", "Salta letture dalla GPU", "Evita le letture lente della GPU; alcuni effetti possono mancare.",
                 [choice(0, "No"), choice(1, "Salta"), choice(2, "Copia in texture")])
            flag("renderDuplicateFrames", "Fotogrammi duplicati a 60 Hz", "Ripete i fotogrammi nei giochi a 30 FPS: movimento più regolare, più consumo.")
            ShellUpscaleRows(console: .psp)
            ShellFrameGenRows(store: .psp(value: { model.value($0) }, set: { model.set($0, $1) }))
                .disabled(!model.editable("frameInterpolation"))
            pick("limit30", "Limita a 30 FPS", "Limita i giochi che alternano 30 e 60 FPS, per una velocità più costante.",
                 [choice(0, "Automatico"), choice(1, "Sempre"), choice(2, "Mai")])
            if model.global {
                NavigationLink { ShellFastForwardSettings() } label: { ShellInfoRow("Avanti veloce") { Text(verbatim: "\(ShellFastForwardOptions.speed)×") } }
            } else {
                ShellFastForwardGameRow(game: ShellPSPSession.fastForwardKey(model.game))
            }
            pick("cpuClock", "Frequenza CPU", "Più alta può rendere fluidi i giochi che rallentano, ma pesa sul telefono.",
                 [choice(0, "Automatica")] + [111, 166, 222, 266, 333].map { choice(Double($0), "\($0) MHz") })
        } header: { Text("Prestazioni").id("performance") }
    }

    private var audio: some View {
        Section {
            flag("sound", "Audio", "Attiva il suono del gioco.")
            slider("gameVolume", "Volume del gioco", "Volume della musica e degli effetti del gioco.", 0...100, step: 5, unit: "%")
            slider("reverbVolume", "Volume del riverbero", "Intensità dell'eco ambientale dei giochi che lo usano.", 0...200, step: 10, unit: "%")
            slider("altSpeedVolume", "Volume in avanti veloce", "Volume quando «Avanti veloce» resta attivo; mentre tieni premuto il pulsante il gioco è muto.", 0...100, step: 5, unit: "%")
            pick("audioSync", "Sincronizzazione audio", "Fluida riduce i crepitii; classica ha la latenza più bassa.",
                 [choice(0, "Fluida"), choice(1, "Classica (latenza minima)")])
            flag("fillAudioGaps", "Riempi i vuoti audio", "Evita i silenzi quando il gioco rallenta.")
            flag("separateSASThread", "Audio su un thread separato", "Calcola l'audio su un altro core del processore.")
            flag("audioMixWithOthers", "Mescola con altre app", "Lascia suonare la musica di altre app insieme al gioco.")
            flag("audioRespectSilent", "Rispetta il silenzioso", "Nessun suono quando l'iPhone è in modalità silenziosa.")
        } header: { Text("Audio").id("audio") }
    }

    private var system: some View {
        Section {
            pick("language", "Lingua della console", "Lingua che la PSP comunica al gioco.",
                 [choice(-1, "Automatica"), choice(0, "日本語"), choice(1, "English"), choice(2, "Français"), choice(3, "Español"), choice(4, "Deutsch"),
                  choice(5, "Italiano"), choice(6, "Nederlands"), choice(7, "Português"), choice(8, "Русский"), choice(9, "한국어"),
                  choice(10, "繁體中文"), choice(11, "简体中文")], verbatimFrom: 1)
            pick("confirmButton", "Tasto di conferma", "Tasto che conferma nei menu della console e dei giochi.",
                 [choice(0, "○ (giapponese)"), choice(1, "× (occidentale)")])
            pick("dateFormat", "Formato data", "Formato della data comunicato al gioco.",
                 [choice(0, "AAAA/MM/GG"), choice(1, "MM/GG/AAAA"), choice(2, "GG/MM/AAAA")])
            pick("timeFormat", "Formato ora", "Formato dell'ora comunicato al gioco.", [choice(0, "24 ore"), choice(1, "12 ore")])
            flag("dayLightSavings", "Ora legale", "La console aggiunge un'ora all'orario, come in estate.")
            nickname
            pick("pspModel", "Modello PSP", "Il 2000/3000 ha più memoria; il 1000 serve solo a pochi giochi.",
                 [choice(0, "PSP-1000"), choice(1, "PSP-2000/3000")], verbatimFrom: 0)
            flag("extendedMemory", "Memoria estesa (64 MB)", "Rende disponibili tutti i 64 MB del PSP-2000/3000: giochi, mod e trucchi che usano la memoria in più la trovano, gli altri giochi non cambiano. Vale con il modello 2000/3000, dal prossimo avvio del gioco.")
            flag("cheats", "Trucchi", "Attiva i trucchi CWCheat del gioco.")
            pick("autoLoadState", "Carica uno stato all'avvio", "Riprende automaticamente da uno stato salvato quando il gioco parte.",
                 [choice(0, "Disattivato"), choice(2, "Stato più recente"), choice(3, L("Stato di ripresa"))]
                    + (1...10).map { choice(Double($0 + 3), L("Stato %ld", $0)) },
                 verbatimFrom: 2)
        } header: { Text("Sistema").id("system") } footer: { ShellFootnote("Per studiare con i giochi giapponesi: lingua giapponese e conferma con ○, come sulla console originale. Lingua, formati e nome valgono dal prossimo avvio del gioco.") }
    }

    private var controls: some View {
        Section {
            padFlag("visible", "Mostra i comandi a schermo", "Il controller a schermo si nasconde da solo con un controller collegato.")
            slider("analogDeadzone", "Zona morta dello stick", "Movimento minimo dello stick del controller prima che il gioco lo senta.", 0...0.5, step: 0.01, unit: "%", percent: true)
            slider("analogSensitivity", "Sensibilità dello stick", "Quanto rapidamente lo stick del controller raggiunge il massimo.", 0.2...2, step: 0.05, unit: "×")
        } header: { Text("Controlli").id("controls") } footer: { ShellFootnote("Posizione, stile e dimensione del controller a schermo si regolano in Comandi; zona morta e sensibilità valgono per i controller fisici.") }
    }

    private var advanced: some View {
        Section {
            ShellNote(.caution, "Opzioni per giochi con problemi specifici: lasciale ai valori consigliati se il gioco funziona.")
            flag("hardwareTransform", "Trasformazioni sulla GPU", "Calcola la geometria sulla GPU: più veloce; disattivala solo se un gioco mostra errori.")
            flag("funcReplacements", "Sostituzione delle funzioni", "Esegue in modo nativo alcune funzioni comuni dei giochi: più veloce; spegnila solo se un gioco ha errori.")
            flag("forceLagSync", "Sincronizza con l'orologio reale", "Corregge i giochi che vanno a scatti o troppo veloci, ma costa prestazioni.")
            pick("ioTiming", "Temporizzazione I/O", "Come vengono simulati i tempi di lettura del disco UMD.",
                 [choice(0, "Veloce"), choice(1, "Come il dispositivo"), choice(2, "Simula i ritardi UMD"), choice(3, "Simula la lettura UMD lenta")])
            Button("Ripristina valori consigliati", role: .destructive) { model.confirmDefaults = true }
        } header: { Text("Avanzate").id("advanced") } footer: { ShellFootnote("Il visore FPS del motore resta spento: FPS e velocità compaiono fuori dall'immagine, se attivi Mostra FPS. La memoria veloce del motore non è mostrata: serve al JIT, che su iPhone non è disponibile.") }
    }

    private var nickname: some View {
        VStack(alignment: .leading, spacing: 3) {
            ShellFieldRow("Nome sulla console") { TextField("Emuji", text: $model.nickname) }
                .textInputAutocapitalization(.never).autocorrectionDisabled()
                .submitLabel(.done)
                .onSubmit { model.saveNickname() }
            ShellCaption("Il nome del giocatore che alcuni giochi mostrano o usano nei salvataggi.")
            if model.inGame { ShellRemark("Dal prossimo avvio") }
        }
        .onDisappear { model.saveNickname() }
    }

    @ViewBuilder private func caption(_ key: String, _ explanation: LocalizedStringKey) -> some View {
        ShellCaption(explanation)
        if let remark = remark(key) { ShellRemark(remark) }
    }
    private func remark(_ key: String) -> LocalizedStringKey? {
        if !model.editable(key) { return "Solo globale" }
        return model.inGame && model.restart.contains(key) ? "Dal prossimo avvio" : nil
    }
    private func flag(_ key: String, _ title: LocalizedStringKey, _ explanation: LocalizedStringKey) -> some View {
        ShellToggleRow(title, caption: explanation, remark: remark(key), isOn: Binding(get: { model.value(key) != 0 }, set: { model.set(key, $0 ? 1 : 0) }))
            .disabled(!model.editable(key))
    }
    private static func verbatim(_ label: String) -> Bool {
        label == "xBRZ" || label.range(of: "^[0-9]+(×|%| MHz)?$", options: .regularExpression) != nil
    }
    private func pick(_ key: String, _ title: LocalizedStringKey, _ explanation: LocalizedStringKey, _ choices: [ShellPSPChoice],
                      verbatimFrom: Int? = nil) -> some View {
        let current = model.value(key)
        let all = choices.contains { $0.value == current } ? choices : choices + [choice(current, String(format: "%g", current))]
        return ShellPicker(title, selection: Binding(get: { current }, set: { model.set(key, $0) })) {
            ForEach(Array(all.enumerated()), id: \.element.id) { index, item in
                if Self.verbatim(item.label) || (verbatimFrom.map { index >= $0 } ?? false) || index >= choices.count {
                    Text(verbatim: item.label).tag(item.value)
                } else {
                    Text(LocalizedStringKey(item.label)).tag(item.value)
                }
            }
        } note: { caption(key, explanation) }
        .disabled(!model.editable(key))
    }
    private func slider(_ key: String, _ title: LocalizedStringKey, _ explanation: LocalizedStringKey, _ range: ClosedRange<Double>,
                        step: Double, unit: String, percent: Bool = false) -> some View {
        let value = model.value(key)
        let shown = percent ? "\(Int((value * 100).rounded()))%" : unit == "%" ? "\(Int(value.rounded()))%" : String(format: "%.2f×", value)
        return VStack(alignment: .leading, spacing: 3) {
            ShellSliderRow(title, value: shown, position: Binding(get: { model.value(key) }, set: { model.values[key] = $0 }), in: range, step: step) {
                if !$0 { model.set(key, model.value(key)) }
            }
            caption(key, explanation)
        }.disabled(!model.editable(key))
    }
    private func padFlag(_ name: String, _ title: LocalizedStringKey, _ explanation: LocalizedStringKey) -> some View {
        let options = ShellConsoleOptions(console: .psp)
        return ShellToggleRow(title, caption: explanation, isOn: Binding(get: { options.flag(name, true) }, set: {
            UserDefaults.standard.set($0, forKey: options.key(name))
            NotificationCenter.default.post(name: ShellPadCustom.changed, object: nil)
            model.reload()
        }))
    }
}
