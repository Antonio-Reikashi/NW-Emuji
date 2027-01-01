// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UniformTypeIdentifiers

@MainActor @Observable
final class ShellINIStore {
    static let shared = ShellINIStore()
    var revision = 0
}

@MainActor
enum ShellINI {
    static func int(_ section: String, _ key: String, _ fallback: Int, iso: String? = nil) -> Binding<Int> {
        Binding(
            get: { _ = ShellINIStore.shared.revision; return iso.map { ARMSX2Bridge.getPerGameINIInt(section, key: key, defaultValue: Int32(ARMSX2Bridge.getINIInt(section, key: key, defaultValue: Int32(fallback))), forISO: $0) }.map(Int.init)
                   ?? Int(ARMSX2Bridge.getINIInt(section, key: key, defaultValue: Int32(fallback))) },
            set: { value in
                if let iso { ARMSX2Bridge.setPerGameINIInt(section, key: key, value: Int32(value), forISO: iso) }
                else { ARMSX2Bridge.setINIInt(section, key: key, value: Int32(value)) }
                commit(section)
            })
    }
    static func float(_ section: String, _ key: String, _ fallback: Float, iso: String? = nil) -> Binding<Float> {
        Binding(
            get: { _ = ShellINIStore.shared.revision; return iso.map { ARMSX2Bridge.getPerGameINIFloat(section, key: key, defaultValue: ARMSX2Bridge.getINIFloat(section, key: key, defaultValue: fallback), forISO: $0) }
                   ?? ARMSX2Bridge.getINIFloat(section, key: key, defaultValue: fallback) },
            set: { value in
                if let iso { ARMSX2Bridge.setPerGameINIFloat(section, key: key, value: value, forISO: iso) }
                else { ARMSX2Bridge.setINIFloat(section, key: key, value: value) }
                commit(section)
            })
    }
    static func bool(_ section: String, _ key: String, _ fallback: Bool, iso: String? = nil) -> Binding<Bool> {
        Binding(
            get: { _ = ShellINIStore.shared.revision; return iso.map { ARMSX2Bridge.getPerGameINIBool(section, key: key, defaultValue: ARMSX2Bridge.getINIBool(section, key: key, defaultValue: fallback), forISO: $0) }
                   ?? ARMSX2Bridge.getINIBool(section, key: key, defaultValue: fallback) },
            set: { value in
                if let iso { ARMSX2Bridge.setPerGameINIBool(section, key: key, value: value, forISO: iso) }
                else { ARMSX2Bridge.setINIBool(section, key: key, value: value) }
                commit(section)
            })
    }
    static func string(_ section: String, _ key: String, _ fallback: String, iso: String? = nil) -> Binding<String> {
        Binding(
            get: { _ = ShellINIStore.shared.revision; return iso.map { ARMSX2Bridge.getPerGameINIString(section, key: key, defaultValue: ARMSX2Bridge.getINIString(section, key: key, defaultValue: fallback), forISO: $0) }
                   ?? ARMSX2Bridge.getINIString(section, key: key, defaultValue: fallback) },
            set: { value in
                if let iso { ARMSX2Bridge.setPerGameINIString(section, key: key, value: value, forISO: iso) }
                else { ARMSX2Bridge.setINIString(section, key: key, value: value) }
                commit(section)
            })
    }
    private static func commit(_ section: String) {
        ShellINIStore.shared.revision += 1
        ARMSX2Bridge.flushINISettings()
        NWSettingsFile.changed()
        if section == "EmuCore/GS" { ARMSX2Bridge.applyGraphicsSettingsNow() }
    }
}

struct ShellSettingsView: View {
    @Environment(\.dismiss) private var dismiss
    @AppStorage(ShellLibraryStyle.key) private var libraryStyle = ShellLibraryStyle.standard
    private let opening: AnyView?
    @State private var openingShown: Bool

    init(opening: AnyView? = nil) {
        self.opening = opening
        _openingShown = State(initialValue: opening != nil)
    }

    static func console<Page: View>(@ViewBuilder _ page: () -> Page) -> ShellSettingsView {
        ShellSettingsView(opening: AnyView(page()))
    }

    var body: some View {
        NavigationStack {
            ShellForm {
                Section {
                    ShellPicker(selection: $libraryStyle) {
                        ForEach(ShellLibraryStyle.allCases) { style in style.label.tag(style) }
                    } label: { Label("Stile della libreria", systemImage: "square.grid.2x2") }
                    .accessibilityIdentifier("nw.settings.library-style")
                    ShellAmbientRows()
                    ShellBrandIntroRow()
                } header: { Text("Aspetto e musica") }
                Section {
                    NavigationLink { ShellControlsSettings() } label: { 
                        Label {
                            VStack(alignment: .leading, spacing: 2) {
                                Text("Comandi a schermo e controller")
                                ShellCaption("Stile, disposizione, vibrazione, tastiera")
                            }
                        } icon: { Image(systemName: "gamecontroller") }
                    }
                    NavigationLink { ShellFastForwardSettings() } label: { Label("Avanti veloce", systemImage: "forward") }
                        .accessibilityIdentifier("nw.settings.fastforward")
                    NavigationLink { ShellStudySettings() } label: { Label("Studio e testi selezionabili", systemImage: "text.viewfinder") }
                    Button {
                        if let host = UIApplication.shared.shellTopController { ShellStudy.openAccount(from: host) }
                    } label: { Label { Text("Account Nihon-go Wayfinder").foregroundStyle(ShellPage.text) } icon: { Image(systemName: "person.crop.circle") } }
                } header: { Text("Comandi e studio") }

                Section {
                    NavigationLink { ShellPS2SettingsHub() } label: { ShellConsoleLabel(.ps2) }
                    NavigationLink { ShellPSPSettings() } label: { ShellConsoleLabel(.psp) }
                    NavigationLink { ShellVitaSettingsView(titleID: "").navigationTitle("PS Vita") } label: { ShellConsoleLabel(.vita) }
#if NW_UNIFIED_COLLECTION
                    NavigationLink { ShellN3DSSettingsHub() } label: { ShellConsoleLabel(.n3ds) }
#endif
#if !NW_NOSWITCH
                    if ShellOptionalConsole.nx.isOn {
                        NavigationLink { ShellSwitchSettingsView() } label: {
                            Label { Text(verbatim: "Nintendo Switch") } icon: { Image(systemName: "rectangle.split.3x1") }
                        }
                        .accessibilityIdentifier("nw.settings.switch")
                    }
#endif
                    if ShellOptionalConsole.x360.isOn {
                        NavigationLink { ShellX360SettingsView(game: nil) } label: {
                            Label { Text(verbatim: "Xbox 360") } icon: { Image(systemName: ShellOptionalConsole.x360.symbol) }
                        }
                        .accessibilityIdentifier("nw.settings.x360")
                    }
                    if ShellOptionalConsole.xbox.isOn {
                        NavigationLink { ShellXboxSettingsView(game: nil) } label: {
                            Label { Text(verbatim: "Xbox") } icon: { Image(systemName: ShellOptionalConsole.xbox.symbol) }
                        }
                        .accessibilityIdentifier("nw.settings.xbox")
                    }
                    if ShellOptionalConsole.wiiu.isOn {
                        NavigationLink { ShellWiiUSettingsView(game: nil) } label: {
                            Label { Text(verbatim: "Wii U") } icon: { Image(systemName: ShellOptionalConsole.wiiu.symbol) }
                        }
                        .accessibilityIdentifier("nw.settings.wiiu")
                    }
#if NW_DOLPHIN
                    NavigationLink { ShellGCSettingsView() } label: { ShellConsoleLabel(.gc) }
                        .accessibilityIdentifier("nw.settings.gamecube")
                    if ShellConsole.wiiBuilt {
                        NavigationLink { ShellWiiSettingsView() } label: { ShellConsoleLabel(.wii) }
                            .accessibilityIdentifier("nw.settings.wii")
                    }
#endif
#if NW_EMUJI_RETRO
                    if !NWComputers.present.isEmpty {
                        NavigationLink {
                            ShellForm {
                                ForEach(NWComputers.present) { system in
                                    NavigationLink(system.title) { ShellRetroOptionsView(system: system).navigationTitle(system.title) }
                                }
                            }
                            .navigationTitle("Computer")
                        } label: { Label("Computer", systemImage: "desktopcomputer") }
                        .accessibilityIdentifier("nw.settings.computers")
                    }
                    NavigationLink {
                        ShellForm {
                            ForEach(GameSystem.shellIncluded.filter { !$0.isComputer }) { system in
                                NavigationLink(system.title) { ShellRetroOptionsView(system: system).navigationTitle(system.title) }
                            }
                            ShellRetroSpaceSection()
                        }
                        .navigationTitle("Console retro")
                    } label: { Label("Console retro", systemImage: "arcade.stick.console") }
                    .accessibilityIdentifier("nw.settings.retro")
#endif
                } header: { Text("Emulatori") } footer: {
                    ShellFootnote("Le impostazioni di ogni console valgono per tutti i suoi giochi; ogni gioco può averne di proprie dal suo menu.",
                                  "Tutte le impostazioni sono anche nel file «Settings/NW-Emuji settings.json», che puoi modificare dall'app File: le modifiche valgono dal prossimo avvio.")
                }

                ShellSavesSection()
                ShellBackupSection()
                ShellTransferSection()
                ShellBackendSettings()

#if NW_DONATIONS
                ShellSupportSection()
#endif
#if NW_SIDELOAD_JIT
                ShellJITSettingsSection()
#endif
                ShellHelpSection()
                Section {
                    NavigationLink { ShellAboutView() } label: { Label("Informazioni e licenze", systemImage: "info.circle") }
#if NW_SIDELOAD_JIT
                    ShellKofiRow()
#endif
                } header: { Text("Informazioni") }
            }
            .navigationTitle("Impostazioni")
            .navigationBarTitleDisplayMode(.large)
            .shellCloseButton()
            .onDisappear { NWSettingsFile.changed() }
            .navigationDestination(isPresented: $openingShown) {
                if let opening { opening.navigationBarTitleDisplayMode(.inline).shellCloseButton { dismiss() } }
            }
        }
    }
}

struct ShellPS2SettingsHub: View {
    var body: some View {
        ShellForm {
            Section {
                NavigationLink { ShellGraphicsSettings(iso: nil) } label: { Label("Grafica", systemImage: "display") }
                NavigationLink { ShellAudioSettings() } label: { Label("Audio", systemImage: "speaker.wave.2") }
                NavigationLink { ShellControlsSettings() } label: { 
                        Label {
                            VStack(alignment: .leading, spacing: 2) {
                                Text("Comandi a schermo e controller")
                                ShellCaption("Stile, disposizione, vibrazione, tastiera")
                            }
                        } icon: { Image(systemName: "gamecontroller") }
                    }
                NavigationLink { ShellSystemSettings(iso: nil) } label: { Label("Sistema, patch e velocità", systemImage: "gauge.with.needle") }
                NavigationLink { ShellPS2AdvancedSettings(iso: nil) } label: { Label("Avanzate", systemImage: "wrench.and.screwdriver") }
            } footer: { ShellFootnote("Ogni gioco può avere grafica, sistema e opzioni avanzate proprie, da «Impostazioni del gioco» nel suo menu.") }
            Section("Dati della console") {
                NavigationLink { ShellBIOSSettings() } label: { Label("BIOS", systemImage: "cpu") }
                NavigationLink { ShellMemoryCardSettings() } label: { Label("Memory card", systemImage: "sdcard") }
            }
        }
        .navigationTitle("PlayStation 2")
    }
}

#if NW_UNIFIED_COLLECTION
struct ShellN3DSSettingsHub: View {
    var body: some View {
        ShellForm {
            NW3DSSettingsSections()
            Section("Comandi") {
                NavigationLink { ShellConsoleControllerSettings(console: .n3ds) } label: { Label("Comandi a schermo", systemImage: "gamecontroller") }
            }
        }
        .navigationTitle("Nintendo 3DS")
    }
}
#endif

struct ShellGraphicsSettings: View {
    let iso: String?
    static let keys = ["upscale_multiplier", "AspectRatio", "FMVAspectRatioSwitch", "filter", "deinterlace_mode", "IntegerScaling",
                       "pcrtc_antiblur", "pcrtc_offsets", "pcrtc_overscan", "fxaa", "TVShader", "CASMode", "CASSharpness", "ShadeBoost",
                       "ShadeBoost_Brightness", "ShadeBoost_Contrast", "ShadeBoost_Saturation", "dithering_ps2", "TriFilter",
                       "MaxAnisotropy", "hw_mipmap", "texture_preloading", "paltex", "accurate_blending_unit", "HWDownloadMode",
                       "SkipDuplicateFrames", "FrameInterpolation", "FrameInterpolationTarget", "NWHalfRenderSaver", "NWHalfRenderGS", "NWFrameGenPaced",
                       "NWHalfRenderFeedback", "NWHalfRenderFeedbackRefused"]
    var body: some View {
        ShellForm {
            Section {
                ShellPicker("Risoluzione del gioco", selection: ShellINI.float("EmuCore/GS", "upscale_multiplier", 1, iso: iso)) {
                    Text("Originale (1×)").tag(Float(1)); Text(verbatim: "2×").tag(Float(2))
                    Text(verbatim: "3×").tag(Float(3)); Text(verbatim: "4×").tag(Float(4))
                }
                if ShellINI.float("EmuCore/GS", "upscale_multiplier", 1, iso: iso).wrappedValue > 3 {
                    ShellNote(.caution, "4× scalda molto e consuma la batteria: usalo solo nei giochi leggeri.")
                }
                ShellPicker("Formato", selection: ShellINI.string("EmuCore/GS", "AspectRatio", "Auto 4:3/3:2", iso: iso)) {
                    Text("Automatico (4:3)").tag("Auto 4:3/3:2"); Text(verbatim: "4:3").tag("4:3"); Text(verbatim: "16:9").tag("16:9"); Text("Adatta allo schermo").tag("Stretch")
                }
                ShellPicker("Formato nei filmati", selection: ShellINI.string("EmuCore/GS", "FMVAspectRatioSwitch", "Off", iso: iso)) {
                    Text("Come il gioco").tag("Off"); Text("Automatico (4:3)").tag("Auto 4:3/3:2"); Text(verbatim: "4:3").tag("4:3"); Text(verbatim: "16:9").tag("16:9")
                }
                ShellPicker("Filtro texture", selection: ShellINI.int("EmuCore/GS", "filter", 2, iso: iso)) {
                    Text("Pixel (nessuno)").tag(0); Text("Bilineare forzato").tag(1); Text("Come la PS2").tag(2); Text("Bilineare tranne sprite").tag(3)
                }
                ShellPicker("Deinterlacciamento", selection: ShellINI.int("EmuCore/GS", "deinterlace_mode", 0, iso: iso)) {
                    Text("Automatico").tag(0); Text("Nessuno").tag(1); Text("Blend").tag(6); Text("Adattivo").tag(8)
                }
                Toggle("Scala intera", isOn: ShellINI.bool("EmuCore/GS", "IntegerScaling", false, iso: iso))
                Toggle("Anti-sfocatura", isOn: ShellINI.bool("EmuCore/GS", "pcrtc_antiblur", true, iso: iso))
                Toggle("Offset dello schermo (PCRTC)", isOn: ShellINI.bool("EmuCore/GS", "pcrtc_offsets", false, iso: iso))
                Toggle("Mostra overscan", isOn: ShellINI.bool("EmuCore/GS", "pcrtc_overscan", false, iso: iso))
                Toggle("FXAA", isOn: ShellINI.bool("EmuCore/GS", "fxaa", false, iso: iso))
            } header: { Text("Immagine") } footer: { ShellFootnote("Più il numero è alto, più l’immagine è nitida, ma il dispositivo lavora, scalda e consuma di più. 1× è l’immagine della console originale, 2× è due volte più larga e più alta. Se il gioco rallenta, abbassa il numero.",
                              "Offset dello schermo segue gli spostamenti dell'immagine che il gioco chiede alla TV; overscan mostra anche i bordi che la TV nascondeva.") }
            Section {
                if iso == nil { ShellUpscaleRows(console: .ps2) }
                ShellFrameGenRows(store: .ps2(iso: iso))
            } header: { Text("Immagine e fluidità") }
            Section {
                ShellPicker("Filtro TV", selection: ShellINI.int("EmuCore/GS", "TVShader", 0, iso: iso)) {
                    Text("Nessuno").tag(0); Text("Linee di scansione").tag(1); Text("Diagonale").tag(2); Text("Triangolare").tag(3)
                    Text("Onda").tag(4); Text("CRT Lottes").tag(5)
                }
                ShellPicker("Nitidezza", selection: ShellINI.int("EmuCore/GS", "CASMode", 0, iso: iso)) {
                    Text("Disattivata").tag(0); Text("Solo nitidezza").tag(1); Text("Più nitida a tutto schermo").tag(2)
                }
                if ShellINI.int("EmuCore/GS", "CASMode", 0, iso: iso).wrappedValue != 0 {
                    intSlider("Intensità nitidezza", ShellINI.int("EmuCore/GS", "CASSharpness", 50, iso: iso), 0...100)
                }
                Toggle("Regola colori", isOn: ShellINI.bool("EmuCore/GS", "ShadeBoost", false, iso: iso))
                if ShellINI.bool("EmuCore/GS", "ShadeBoost", false, iso: iso).wrappedValue {
                    intSlider("Luminosità", ShellINI.int("EmuCore/GS", "ShadeBoost_Brightness", 50, iso: iso), 1...100)
                    intSlider("Contrasto", ShellINI.int("EmuCore/GS", "ShadeBoost_Contrast", 50, iso: iso), 1...100)
                    intSlider("Saturazione", ShellINI.int("EmuCore/GS", "ShadeBoost_Saturation", 50, iso: iso), 1...100)
                }
                ShellPicker("Dithering", selection: ShellINI.int("EmuCore/GS", "dithering_ps2", 2, iso: iso)) {
                    Text("Disattivato").tag(0); Text("Scalato").tag(1); Text("Non scalato (PS2)").tag(2); Text("Forzato a 32 bit").tag(3)
                }
            } header: { Text("Aspetto") } footer: { ShellFootnote("Cambiano solo l’aspetto: il dispositivo lavora quasi come prima. Il filtro TV imita un vecchio televisore. La nitidezza rende i contorni più marcati.") }
            Section {
                ShellPicker("Filtro trilineare", selection: ShellINI.int("EmuCore/GS", "TriFilter", -1, iso: iso)) {
                    Text("Automatico").tag(-1); Text("Disattivato").tag(0); Text("Come la PS2").tag(1); Text("Forzato").tag(2)
                }
                ShellPicker("Filtro anisotropico", selection: ShellINI.int("EmuCore/GS", "MaxAnisotropy", 0, iso: iso)) {
                    Text("Disattivato").tag(0); Text(verbatim: "2×").tag(2); Text(verbatim: "4×").tag(4); Text(verbatim: "8×").tag(8); Text(verbatim: "16×").tag(16)
                }
                Toggle("Mipmapping", isOn: ShellINI.bool("EmuCore/GS", "hw_mipmap", true, iso: iso))
                ShellPicker("Precaricamento texture", selection: ShellINI.int("EmuCore/GS", "texture_preloading", 2, iso: iso)) {
                    Text("Disattivato").tag(0); Text("Parziale").tag(1); Text("Completo").tag(2)
                }
                Toggle("Conversione palette sulla GPU", isOn: ShellINI.bool("EmuCore/GS", "paltex", false, iso: iso))
            } header: { Text("Texture") } footer: { ShellFootnote("Il precaricamento completo è il più veloce. La conversione palette sulla GPU alleggerisce la CPU in alcuni giochi ma in altri crea errori.") }
            Section {
                ShellPicker("Precisione del blending", selection: ShellINI.int("EmuCore/GS", "accurate_blending_unit", 1, iso: iso)) {
                    Text("Minima").tag(0); Text("Base (consigliata)").tag(1); Text("Media").tag(2); Text("Alta").tag(3)
                }
                ShellPicker("Letture dalla GPU", selection: ShellINI.int("EmuCore/GS", "HWDownloadMode", 0, iso: iso)) {
                    Text("Precise (consigliate)").tag(0); Text("Non sincronizzate").tag(3); Text("Solo le essenziali").tag(2); Text("Disattivate").tag(4)
                }
                Toggle("Salta i fotogrammi duplicati", isOn: ShellINI.bool("EmuCore/GS", "SkipDuplicateFrames", true, iso: iso))
            } header: { Text("Qualità") } footer: { ShellFootnote("Valori più alti correggono rari errori grafici al costo di prestazioni e calore. Ridurre le letture dalla GPU velocizza, ma può rompere effetti e miniature dei salvataggi.") }
            Section {
                NavigationLink { ShellPS2AdvancedSettings(iso: iso) } label: { Label("Correzioni grafiche manuali e avanzate", systemImage: "wrench.and.screwdriver") }
            } footer: { ShellFootnote("Le modifiche grafiche si vedono subito, anche a gioco avviato.") }
            if let iso {
                Section {
                    Button("Usa le impostazioni generali", role: .destructive) {
                        for key in Self.keys { ARMSX2Bridge.deletePerGameINIValue("EmuCore/GS", key: key, forISO: iso) }
                        ARMSX2Bridge.flushINISettings()
                        ShellINIStore.shared.revision += 1
                        ARMSX2Bridge.applyGraphicsSettingsNow()
                    }
                }
            }
        }
        .navigationTitle("Grafica")
    }
}

@MainActor func intSlider(_ title: LocalizedStringKey, _ value: Binding<Int>, _ range: ClosedRange<Int>) -> some View {
    ShellSliderRow(title, value: "\(value.wrappedValue)",
                   position: Binding(get: { Double(value.wrappedValue) }, set: { value.wrappedValue = Int($0.rounded()) }),
                   in: Double(range.lowerBound)...Double(range.upperBound), step: 1)
}

struct ShellSystemSettings: View {
    let iso: String?
    @State private var fastForwardRow = 0
    private var targetFPS: Binding<Float> {
        let stored = ShellINI.float("ARMSX2iOS/FramePacing", "TargetFPS", 60, iso: iso)
        return Binding(get: { let value = stored.wrappedValue; return [60, 50, 40, 30].contains(value) ? value : 60 },
                       set: { stored.wrappedValue = $0; if ARMSX2Bridge.isVMRunning() { ARMSX2Bridge.setPresentFPSCap($0) } })
    }
    var body: some View {
        ShellForm {
            Section {
                Toggle("Patch widescreen (16:9)", isOn: ShellINI.bool("EmuCore", "EnableWideScreenPatches", false, iso: iso))
                Toggle("Patch senza interlacciamento", isOn: ShellINI.bool("EmuCore", "EnableNoInterlacingPatches", false, iso: iso))
                Toggle("Correzioni per i giochi", isOn: ShellINI.bool("EmuCore", "EnableGameFixes", true, iso: iso))
                Toggle("Patch del database", isOn: ShellINI.bool("EmuCore", "EnablePatches", true, iso: iso))
            } header: { Text("Patch") } footer: { ShellFootnote("Questi interruttori applicano le patch .pnach che importi in Trucchi e patch e il widescreen trovato dalla ricerca automatica. Con il widescreen imposta anche il formato 16:9 in Grafica.") }
            Section {
                ShellPicker("Frequenza EE", selection: ShellINI.int("EmuCore/Speedhacks", "EECycleRate", 0, iso: iso)) {
                    Text("50% (più fresco)").tag(-3); Text("60%").tag(-2); Text("75%").tag(-1); Text("100% (consigliata)").tag(0)
                    Text("130%").tag(1); Text("180%").tag(2); Text("300%").tag(3)
                }
                ShellPicker("Salto cicli EE", selection: ShellINI.int("EmuCore/Speedhacks", "EECycleSkip", 0, iso: iso)) {
                    Text("Disattivato").tag(0); Text("Lieve").tag(1); Text("Medio").tag(2); Text("Forte").tag(3)
                }
                Toggle("Lettura disco veloce", isOn: ShellINI.bool("EmuCore/Speedhacks", "fastCDVD", false, iso: iso))
            } header: { Text("Velocità e calore") } footer: { ShellFootnote("Abbassare la frequenza EE o saltare cicli raffredda il telefono nei giochi pesanti, ma alcuni giochi rallentano o si bloccano. In caso di problemi torna ai valori consigliati. Vale dal prossimo avvio del gioco.") }
            Section {
                ShellPicker("Fotogrammi mostrati al secondo", selection: targetFPS) {
                    Text("Tutti (60)").tag(Float(60)); Text(verbatim: "50").tag(Float(50)); Text(verbatim: "40").tag(Float(40)); Text(verbatim: "30").tag(Float(30))
                }
            } footer: { ShellFootnote("Il gioco continua alla sua velocità, ma lo schermo si aggiorna meno spesso: meno calore e batteria, movimento meno fluido. Vale subito.") }
            if iso == nil {
                Section {
                    NavigationLink { ShellFastForwardSettings() } label: { ShellInfoRow("Velocità e pulsanti") { Text(verbatim: "\(ShellFastForwardOptions.speed)×") } }
                    intSlider("Volume in avanti veloce", ShellINI.int("SPU2/Output", "FastForwardVolume", 100), 0...100)
                } header: { Text("Avanti veloce") } footer: { ShellFootnote("Il volume vale quando «Avanti veloce» resta attivo; mentre tieni premuto il pulsante il gioco è muto.") }
                Section {
                    Toggle("Avvio veloce (salta il logo PS2)", isOn: Binding(get: { ShellINI.bool("EmuCore", "EnableFastBoot", true).wrappedValue },
                                                                           set: { ShellINI.bool("GameISO", "FastBoot", true).wrappedValue = $0
                                                                                  ShellINI.bool("EmuCore", "EnableFastBoot", true).wrappedValue = $0 }))
                }
                Section {
                    Toggle("Priorità tempo reale (sperimentale)", isOn: ShellINI.bool("EmuCore", "NWWorkgroupJoin", false))
                } footer: { ShellFootnote("Segnala a iOS che il gioco deve stare dentro ogni fotogramma, per provare a tenere la velocità quando il telefono si scalda. Vale dal prossimo avvio dell'app. Se il gioco va peggio, spegnila.") }
            } else if let iso {
                Section { ShellFastForwardGameRow(game: ShellPS2Session.fastForwardKey(iso)).id(fastForwardRow) } header: { Text("Avanti veloce") }
                Section {
                    Button("Usa le impostazioni generali", role: .destructive) {
                        ShellFastForwardOptions.setSpeed(nil, of: ShellPS2Session.fastForwardKey(iso))
                        fastForwardRow += 1
                        for (section, key) in [("EmuCore", "EnableWideScreenPatches"), ("EmuCore", "EnableNoInterlacingPatches"), ("EmuCore", "EnableGameFixes"),
                                               ("EmuCore", "EnablePatches"), ("EmuCore/Speedhacks", "EECycleRate"), ("EmuCore/Speedhacks", "EECycleSkip"),
                                               ("EmuCore/Speedhacks", "fastCDVD"), ("ARMSX2iOS/FramePacing", "TargetFPS")] {
                            ARMSX2Bridge.deletePerGameINIValue(section, key: key, forISO: iso)
                        }
                        ARMSX2Bridge.flushINISettings()
                        ShellINIStore.shared.revision += 1
                        if ARMSX2Bridge.isVMRunning() { ARMSX2Bridge.setPresentFPSCap(60) }
                    }
                }
            }
        }
        .navigationTitle("Sistema")
    }
}

struct ShellGameSettingsView: View {
    let game: NWPlayerGame
    @Environment(\.dismiss) private var dismiss
    var body: some View {
        NavigationStack {
            ShellForm {
                NavigationLink { ShellGraphicsSettings(iso: game.relativePath) } label: { Label("Grafica per questo gioco", systemImage: "display") }
                NavigationLink { ShellSystemSettings(iso: game.relativePath) } label: { Label("Sistema e patch per questo gioco", systemImage: "gauge.with.needle") }
                NavigationLink { ShellPS2AdvancedSettings(iso: game.relativePath) } label: { Label("Avanzate per questo gioco", systemImage: "wrench.and.screwdriver") }
                NavigationLink { ShellCheatsView(iso: game.relativePath, title: game.title) } label: { Label("Trucchi e patch", systemImage: "wand.and.stars") }
                ShellCompressSection(target: ShellCompressTarget.disc(game), current: ShellCompressTarget.compressedFormat(of: game.url),
                                     expand: ShellCompressTarget.expand(game))
            }
            .navigationTitle(game.title)
            .navigationBarTitleDisplayMode(.inline)
            .shellCloseButton()
        }
    }
}

struct ShellAudioSettings: View {
    @State private var volume = Double(ARMSX2Bridge.emulatorVolumePercent())
    private var syncMode: Binding<String> {
        let stored = ShellINI.string("SPU2/Output", "SyncMode", "TimeStretch")
        return Binding(get: { stored.wrappedValue == "Disabled" ? "Disabled" : "TimeStretch" }, set: { stored.wrappedValue = $0 })
    }
    var body: some View {
        ShellForm {
            Section {
                ShellSliderRow("Volume del gioco", value: "\(Int(volume))%", position: $volume, in: 0...100, step: 5) { _ in
                    ARMSX2Bridge.setEmulatorVolumePercent(Int32(volume))
                }
            }
            Section {
                ShellPicker("Latenza", selection: ShellINI.int("SPU2/Output", "OutputLatencyMS", 20)) {
                    Text("Bassa (20 ms)").tag(20); Text("Media (40 ms)").tag(40); Text("Alta (80 ms)").tag(80)
                }
                ShellPicker("Riserva audio", selection: ShellINI.int("SPU2/Output", "BufferMS", 50)) {
                    Text(verbatim: "30 ms").tag(30); Text("50 ms (consigliata)").tag(50); Text(verbatim: "80 ms").tag(80); Text(verbatim: "120 ms").tag(120)
                }
                ShellPicker("Sincronizzazione", selection: syncMode) {
                    Text("Allunga l'audio (consigliata)").tag("TimeStretch"); Text("Nessuna").tag("Disabled")
                }
                Toggle("Inverti canali sinistro/destro", isOn: ShellINI.bool("SPU2/Output", "SwapChannels", false))
            } footer: { ShellFootnote("Se l'audio gracchia nelle scene pesanti, aumenta latenza o riserva (più ritardo). Allunga l'audio lo adatta quando il gioco rallenta; senza, l'audio salta ma resta più preciso. Le modifiche valgono dal prossimo avvio del gioco.") }
        }
        .navigationTitle("Audio")
    }
}

struct ShellBIOSSettings: View {
    @State private var infos: [ARMSX2BIOSInfo] = []
    @State private var selected = ARMSX2Bridge.defaultBIOSName()
    @State private var importing = false
    @State private var message: String?
    @State private var state = ShellState.shared
    @State private var toDelete: ARMSX2BIOSInfo?
    var body: some View {
        ShellForm {
            Section {
                Toggle("BIOS Emuji", isOn: Binding(get: { state.emujiBIOS }, set: { state.emujiBIOS = $0 }))
                    .accessibilityIdentifier("nw.ps2.emujiBIOS")
            } footer: { ShellFootnote("Il nostro BIOS, scritto da zero per Emuji: i giochi PS2 si avviano anche senza il BIOS della console. Gli stati salvati con il BIOS Emuji si caricano solo con il BIOS Emuji.") }
            Section {
                if infos.isEmpty { Text("Nessun BIOS importato.").foregroundStyle(.secondary) }
                ForEach(infos, id: \.fileName) { info in
                    Button {
                        ARMSX2Bridge.setDefaultBIOS(info.fileName); selected = info.fileName
                    } label: {
                        HStack {
                            VStack(alignment: .leading) {
                                Text(info.descriptionText.isEmpty ? info.fileName : info.descriptionText)
                                Text(info.regionName).font(.caption).foregroundStyle(.secondary)
                            }
                            Spacer()
                            if info.fileName == selected { Image(systemName: "checkmark").foregroundStyle(ShellPage.accent) }
                        }
                    }
                    .foregroundStyle(.primary)
                    .swipeActions { Button("Elimina", role: .destructive) { toDelete = info } }
                    .contextMenu { Button("Elimina", systemImage: "trash", role: .destructive) { toDelete = info } }
                }
                Button("Importa un BIOS…") { importing = true }
            } footer: { ShellFootnote("Il BIOS PS2 non è incluso nell'app. Quando il BIOS Emuji è attivo, i giochi non lo usano. Per eliminarne uno, scorri la riga verso sinistra o tienila premuta.") }
            if let message { Section { Text(LocalizedStringKey(message)).font(.footnote) } }
        }
        .navigationTitle("BIOS")
        .onAppear { infos = ARMSX2Bridge.availableBIOSInfos() }
        .confirmationDialog("Eliminare il BIOS?", isPresented: Binding(get: { toDelete != nil }, set: { if !$0 { toDelete = nil } }), titleVisibility: .visible) {
            Button("Elimina", role: .destructive) { if let info = toDelete { delete(info) }; toDelete = nil }
        } message: {
            Text("Il file viene tolto da questo iPhone insieme alle impostazioni di sistema salvate con lui. Le memory card e i salvataggi restano.")
        }
        .fileImporter(isPresented: $importing, allowedContentTypes: [.data], allowsMultipleSelection: true) { result in
            guard case .success(let urls) = result else { return }
            Task {
                do { try await NWPS2Files.importFiles(urls, bios: true); message = nil; state.notify("BIOS importato.") }
                catch { message = error.localizedDescription }
                infos = ARMSX2Bridge.availableBIOSInfos(); selected = ARMSX2Bridge.defaultBIOSName()
            }
        }
    }

    private func delete(_ info: ARMSX2BIOSInfo) {
        let file = URL(fileURLWithPath: info.filePath)
        let folder = file.deletingLastPathComponent(), base = file.deletingPathExtension().lastPathComponent
        do { try FileManager.default.removeItem(at: file) } catch { message = error.localizedDescription; return }
        for ext in ["nvm", "mec", "NVM", "MEC"] { try? FileManager.default.removeItem(at: folder.appendingPathComponent(base).appendingPathExtension(ext)) }
        infos = ARMSX2Bridge.availableBIOSInfos()
        if info.fileName == selected {
            let next = infos.first(where: { $0.valid })?.fileName ?? ""
            ARMSX2Bridge.setDefaultBIOS(next); selected = next
        }
        message = nil
        state.notify("BIOS eliminato.")
    }
}

struct ShellMemoryCardSettings: View {
    @State private var cards: [String] = []
    @State private var slot1: String?
    @State private var slot2: String?
    @State private var newName = ""
    var body: some View {
        ShellForm {
            Section("Slot") {
                ShellPicker("Slot 1", selection: Binding(get: { slot1 ?? "" }, set: { assign(1, $0) })) {
                    Text("Nessuna").tag(""); ForEach(cards, id: \.self) { Text($0).tag($0) }
                }
                ShellPicker("Slot 2", selection: Binding(get: { slot2 ?? "" }, set: { assign(2, $0) })) {
                    Text("Nessuna").tag(""); ForEach(cards, id: \.self) { Text($0).tag($0) }
                }
            }
            Section("Nuova memory card") {
                TextField("Nome", text: $newName)
                Button("Crea (8 MB)") {
                    let name = newName.trimmingCharacters(in: .whitespaces)
                    guard !name.isEmpty else { return }
                    _ = ARMSX2Bridge.createMemoryCard(named: name.hasSuffix(".ps2") ? name : name + ".ps2", sizeMB: 8, folder: false)
                    newName = ""; reload()
                }
            }
        }
        .navigationTitle("Memory card")
        .onAppear(perform: reload)
    }
    private func reload() {
        cards = ARMSX2Bridge.availableMemoryCards()
        slot1 = ARMSX2Bridge.memoryCardName(forSlot: 1)
        slot2 = ARMSX2Bridge.memoryCardName(forSlot: 2)
    }
    private func assign(_ slot: Int, _ name: String) {
        ARMSX2Bridge.setMemoryCard(name: name, forSlot: slot, enabled: !name.isEmpty)
        reload()
    }
}

struct ShellStudySettings: View {
    @AppStorage("nw.study.targetFilter") private var targetFilter = "japanese"
    var body: some View {
        ShellForm {
            Section {
                ShellPicker("Testi selezionabili", selection: $targetFilter) {
                    Text("Solo giapponese").tag("japanese"); Text("Senza filtro").tag("unfiltered")
                }
            } footer: {
                Text("Il testo della schermata viene riconosciuto su questo dispositivo. Se nella pagina di studio di Nihon-go Wayfinder usi EmujiRec, l'immagine della schermata in pausa viene passata a quella pagina e letta sul dispositivo, senza essere inviata. Se invece attivi Google Cloud Vision, Claude o ChatGPT, l'immagine viene inviata rispettivamente a Google, Anthropic o OpenAI con il tuo codice di accesso personale, che resta nella pagina: l'app non lo vede né lo salva. Per il resto, nulla lascia il dispositivo oltre al testo riconosciuto.")
                    .shellFootnote()
            }
            ShellOpeningSettings()
        }
        .navigationTitle("Studio")
    }
}

struct ShellAboutView: View {
    private struct Component: Identifiable {
        let name: String, role: String, license: String, holder: String, url: String
        var id: String { name }
    }
    private static func engine(_ name: String, _ role: String, _ license: String, _ holder: String, _ url: String) -> Component {
        Component(name: name, role: role, license: license, holder: holder, url: url)
    }
    private var engines: [Component] {
        [
            ShellAboutView.engine("PCSX2", "PS2Emuji-Core · PlayStation 2", "GPL-3.0-or-later", "© PCSX2 Dev Team", "https://github.com/PCSX2/pcsx2"),
            ShellAboutView.engine("ARMSX2", "PS2Emuji-Core · PlayStation 2", "GPL-3.0-or-later", "© ARMSX2 contributors", "https://github.com/ARMSX2/ARMSX2"),
            ShellAboutView.engine("PPSSPP", "PSPEmuji-Core · PlayStation Portable", "GPL-2.0-or-later", "© PPSSPP Project", "https://github.com/hrydgard/ppsspp"),
            ShellAboutView.engine("Vita3K", "PSVEmuji-Core · PlayStation Vita", "GPL-2.0-or-later", "© Vita3K team", "https://github.com/Vita3K/Vita3K"),
            ShellAboutView.engine("Azahar", "3DSEmuji-Core · Nintendo 3DS", "GPL-3.0-or-later", "© Citra Emulator Project / Azahar Emulator Project", "https://github.com/azahar-emu/azahar"),
            ShellAboutView.engine("Dolphin", "GCWiiEmuji-Core · Nintendo GameCube · Wii", "GPL-2.0-or-later", "© Dolphin Emulator Project", "https://github.com/dolphin-emu/dolphin"),
        ] + optionalEngines + retroEngines
    }
    private var optionalEngines: [Component] {
#if NW_NOSWITCH
        let first: [Component] = []
#else
        let first: [Component] = ShellOptionalConsole.nx.engineIncluded
            ? [ShellAboutView.engine("Eden", "NXEmuji-Core · Nintendo Switch", "GPL-3.0-or-later", "© Eden Emulator Project, yuzu Emulator Project", "https://git.eden-emu.dev/eden-emu/eden")]
            : []
#endif
        return first
        + (ShellOptionalConsole.x360.engineIncluded
            ? [ShellAboutView.engine("Xenia", "X360Emuji-Core · Xbox 360", "BSD-3-Clause", "© Ben Vanik", "https://github.com/has207/xenia-edge")]
            : [])
        + (ShellOptionalConsole.xbox.engineIncluded
            ? [ShellAboutView.engine("hakuX-lr", "XboxEmuji-Core · Xbox", "GPL-3.0-or-later", "© hakuX-lr contributors", "https://github.com/portare-ch/hakuX-lr")]
            : [])
        + (ShellOptionalConsole.wiiu.engineIncluded
            ? [ShellAboutView.engine("Cemu", "WiiUEmuji-Core · Wii U", "MPL-2.0", "© Cemu Project", "https://github.com/cemu-project/Cemu")]
            : [])
    }
    private var retroEngines: [Component] {
#if NW_EMUJI_RETRO
        [
            ShellAboutView.engine("SameBoy", "RetroEmuji-Core · Game Boy · Game Boy Color", "MIT", "© Lior Halphon", "https://github.com/LIJI32/SameBoy"),
            ShellAboutView.engine("SkyEmu", "RetroEmuji-Core · Game Boy Advance · Nintendo DS", "MIT", "© Skyler \"Sky\" Saleh", "https://github.com/skylersaleh/SkyEmu"),
            ShellAboutView.engine("ares", "RetroEmuji-Core · SNES · NES · Master System · Game Gear · Mega Drive · PC Engine · SuperGrafx · WonderSwan · MSX · Atari 2600 · SG-1000 · PlayStation", "ISC", "© ares team, Near et al", "https://github.com/ares-emulator/ares"),
        ]
        + (NWComputers.available(.c64)
            ? [ShellAboutView.engine("VICE", "C64Emuji-Core · Commodore 64", "GPL-2.0-or-later", "© VICE team", "https://vice-emu.sourceforge.io/")]
            : [])
        + (NWComputers.available(.amiga)
            ? [ShellAboutView.engine("vAmiga", "AmigaEmuji-Core · Amiga", "MPL-2.0 AND MIT", "© Dirk W. Hoffmann", "https://github.com/dirkwhoffmann/vAmiga")]
            : [])
#else
        []
#endif
    }
    private var own: [Component] {
        [ShellAboutView.engine("NW-Emuji", "", "GPL-3.0-or-later", "© Antonio Ciccarelli (Nihon-go Wayfinder)", ""),
         ShellAboutView.engine("Emuji BIOS", "PlayStation 2", "GPL-3.0-or-later", "© Antonio Ciccarelli (Nihon-go Wayfinder)", ""),
         ShellAboutView.engine("Firmware Emuji", "PlayStation Vita", "GPL-2.0-or-later", "© Antonio Ciccarelli (Nihon-go Wayfinder); font rendering with portions from PPSSPP (© PPSSPP Project)", ""),
         ShellAboutView.engine("Emuji-Upscale", "", "GPL-3.0-or-later", "© Antonio Ciccarelli (Nihon-go Wayfinder)", ""),
         ShellAboutView.engine("Emuji-FrameGen", "", "GPL-3.0-or-later", "© Antonio Ciccarelli (Nihon-go Wayfinder)", ""),
         ShellAboutView.engine("Nihon-go Wayfinder", "Logo · Jingle", "LicenseRef-NW-Emuji-Brand (not GPL)", "© Nihon-go Wayfinder. All rights reserved", "")]
            + (ShellAmbient.hasMusic ? [ShellAboutView.engine(L("Musica"), "", "LicenseRef-NW-Emuji-Music (not GPL)", "© Antonio Ciccarelli (Nihon-go Wayfinder). All rights reserved", "")] : [])
            + (ShellAboutView.ps1BootBranded ? [ShellAboutView.engine("Nihon-go Wayfinder · PlayStation", "Boot shell · Logo · Jingle", "LicenseRef-NW-Emuji-PS1-Boot (not GPL)", "Boot shell, logo and jingle © Antonio Ciccarelli (Nihon-go Wayfinder). All rights reserved. OpenBIOS, nugget crt0 and the stock shell's CD check © PCSX-Redux authors, MIT", "")] : [])
            + (ShellAboutView.hasComputer("cpc") ? [ShellAboutView.engine("CPCEmuji-Core", "Amstrad CPC", "GPL-3.0-or-later", "© Antonio Ciccarelli (Nihon-go Wayfinder)", "")] : [])
            + (ShellAboutView.hasComputer("zx") ? [ShellAboutView.engine("ZXEmuji-Core", "ZX Spectrum", "GPL-3.0-or-later", "© Antonio Ciccarelli (Nihon-go Wayfinder)", "")] : [])
    }
    private static func hasComputer(_ id: String) -> Bool {
#if NW_EMUJI_RETRO
        GameSystem(rawValue: id).map(NWComputers.available) ?? false
#else
        false
#endif
    }
    private static var ps1BootBranded: Bool { Bundle.main.url(forResource: "LICENSE-PS1-Wayfinder-Boot", withExtension: "txt") != nil }
    private let manifest = ShellLicenseManifest.shared

    var body: some View {
        ShellForm {
            Section {
                Text(verbatim: "\(ShellAppName.value) \(Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? "")")
                Text("Questo programma è software libero distribuito secondo la GNU General Public License versione 3. È fornito senza alcuna garanzia. Il codice sorgente completo è disponibile da chi distribuisce l'app.")
                    .font(.footnote).foregroundStyle(ShellPage.secondary)
                NavigationLink { ShellWhatsNewView() } label: { Label("Novità", systemImage: "sparkles") }
                    .accessibilityIdentifier("nw.about.whatsNew")
                NavigationLink { ShellLicenseTextsView() } label: { Label("Testi completi delle licenze", systemImage: "doc.text") }
            }
            Section("Riservatezza") {
                Text("Il testo della schermata viene riconosciuto su questo dispositivo. Se nella pagina di studio di Nihon-go Wayfinder usi EmujiRec, l'immagine della schermata in pausa viene passata a quella pagina e letta sul dispositivo, senza essere inviata. Se invece attivi Google Cloud Vision, Claude o ChatGPT, l'immagine viene inviata rispettivamente a Google, Anthropic o OpenAI con il tuo codice di accesso personale, che resta nella pagina: l'app non lo vede né lo salva. Per il resto, nulla lascia il dispositivo oltre al testo riconosciuto.")
                    .font(.footnote).foregroundStyle(ShellPage.secondary)
                Text("I dati diagnostici lasciano il dispositivo solo se li invii tu per email.")
                    .font(.footnote).foregroundStyle(ShellPage.secondary)
            }
            Section {
                ForEach(engines) { row($0) }
            } header: { Text("Motori di emulazione") } footer: { ShellFootnote("I core di Emuji si basano su questi progetti liberi e sono modificati per NW-Emuji da Antonio Ciccarelli (Nihon-go Wayfinder); i progetti restano dei loro autori e delle loro licenze. Tocca un nome per aprire il progetto e il suo codice sorgente; i testi completi delle licenze sono inclusi nell'app.") }
            Section("Componenti nostri") { ForEach(own) { row($0) } }
            ForEach(manifest.listedGroups) { group in
                Section {
                    ForEach(manifest.listed(in: group)) { entry in
                        row(Component(name: entry.name, role: "", license: entry.spdx, holder: entry.holders, url: entry.url))
                    }
                } header: { group.header }
            }
        }
        .navigationTitle("Informazioni")
    }

    @ViewBuilder private func row(_ item: Component) -> some View {
        let content = VStack(alignment: .leading, spacing: 2) {
            Text(verbatim: item.role.isEmpty ? item.name : "\(item.name) · \(item.role)")
            Text(verbatim: "\(item.license) · \(item.holder)").font(.caption).foregroundStyle(.secondary)
        }
        if let url = URL(string: item.url) {
            Link(destination: url) { content.frame(maxWidth: .infinity, alignment: .leading).contentShape(Rectangle()) }
                .foregroundStyle(.primary).accessibilityHint(Text(verbatim: item.url))
        } else {
            content
        }
    }
}

struct ShellLicenseManifest {
    struct Group: Identifiable {
        let id: String, title: String
        let localized: Bool?
        let frameworks: [String]?
        @ViewBuilder var header: some View {
            if localized == true { Text(LocalizedStringKey(title)) } else { Text(verbatim: title) }
        }
    }
    struct Entry: Identifiable {
        let id: String, name: String, group: String, spdx: String, holders: String, url: String
        let about: Bool, bundled: Bool
        let `where`: [String]
        let frameworks: [String]?
        let absentIn: [String]?
        let text: String?
        let textRoot: String?
        var textURL: URL? {
            guard let text else { return nil }
            let root = textRoot == "bundle" ? Bundle.main.resourceURL : ShellLicenseManifest.folder
            guard let url = root?.appendingPathComponent(text), FileManager.default.fileExists(atPath: url.path) else { return nil }
            return url
        }
    }
    static let folder = Bundle.main.resourceURL?.appendingPathComponent("Licenses")
    static let shared = ShellLicenseManifest()
    let groups: [Group]
    let entries: [Entry]

    private init() {
        groups = ShellLicenseManifest.shippedGroups
        entries = ShellLicenseManifest.shippedEntries.filter(ShellLicenseManifest.ships)
    }

    private static func embedded(_ framework: String) -> Bool {
        guard let url = Bundle.main.privateFrameworksURL?.appendingPathComponent(framework + ".framework") else { return false }
        return FileManager.default.fileExists(atPath: url.path)
    }

    private static let executable = Bundle.main.object(forInfoDictionaryKey: "CFBundleExecutable") as? String

    private static func ships(_ entry: Entry) -> Bool {
        if ShellDecryptedOnly.enabled, entry.absentIn?.contains("decrypted-only") == true { return false }
        if let frameworks = entry.frameworks, !frameworks.isEmpty, !frameworks.contains(where: embedded) { return false }
        if entry.textRoot == "bundle", entry.textURL == nil { return false }
        let resources = Bundle.main.resourceURL
        return entry.where.allSatisfy { path in
            path == executable || path.hasPrefix("Frameworks/")
                || resources.map { FileManager.default.fileExists(atPath: $0.appendingPathComponent(path).path) } ?? false
        }
    }

    var listedGroups: [Group] {
        groups.filter { group in
            !["engines", "own"].contains(group.id)
                && (group.frameworks ?? []).allSatisfy(ShellLicenseManifest.embedded)
                && !listed(in: group).isEmpty
        }
    }

    func listed(in group: Group) -> [Entry] { entries.filter { $0.group == group.id && $0.about } }

    struct LicenseText: Identifiable {
        let url: URL, names: [String]
        var id: URL { url }
    }

    var texts: [LicenseText] {
        var order: [URL] = [], names: [URL: [String]] = [:]
        for entry in entries where entry.bundled {
            guard let url = entry.textURL else { continue }
            if names[url] == nil { order.append(url) }
            names[url, default: []].append(entry.name)
        }
        return order.map { LicenseText(url: $0, names: names[$0] ?? []) }
    }
}

struct ShellLicenseTextsView: View {
    private let texts = ShellLicenseManifest.shared.texts

    var body: some View {
        ShellForm { ForEach(texts) { item in
            NavigationLink {
                ShellLicenseTextView(url: item.url, title: item.names.first ?? item.url.lastPathComponent)
            } label: {
                VStack(alignment: .leading, spacing: 2) {
                    Text(verbatim: item.names.first ?? item.url.lastPathComponent)
                    if item.names.count > 1 {
                        Text(verbatim: item.names.dropFirst().joined(separator: " · ")).font(.caption).foregroundStyle(.secondary)
                    }
                }
            }
        } }
        .navigationTitle("Testi completi delle licenze")
    }
}

private struct ShellLicenseTextView: View {
    let url: URL
    let title: String
    @State private var paragraphs: [String] = []

    var body: some View {
        ScrollView {
            LazyVStack(alignment: .leading, spacing: 8) {
                ForEach(paragraphs.indices, id: \.self) { index in
                    Text(verbatim: paragraphs[index]).font(.system(.footnote, design: .monospaced)).textSelection(.enabled)
                }
            }
            .padding()
            .foregroundStyle(ShellPage.text)
        }
        .background(ShellPage.background.ignoresSafeArea())
        .navigationTitle(Text(verbatim: title))
        .navigationBarTitleDisplayMode(.inline)
        .task {
            let text = (try? String(contentsOf: url, encoding: .utf8)) ?? ""
            paragraphs = text.components(separatedBy: "\n\n")
        }
    }
}
