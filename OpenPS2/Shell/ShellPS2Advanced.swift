// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI

@MainActor
enum ShellPS2Advanced {
    static let graphicsFixes: [(key: String, value: Int)] = [
        ("UserHacks_HalfPixelOffset", 0), ("UserHacks_native_scaling", 0), ("UserHacks_round_sprite_offset", 0),
        ("UserHacks_BilinearHack", 0), ("UserHacks_TCOffsetX", 0), ("UserHacks_TCOffsetY", 0), ("UserHacks_SkipDraw_Start", 0),
        ("UserHacks_SkipDraw_End", 0), ("UserHacks_AutoFlushLevel", 0), ("UserHacks_TextureInsideRt", 0),
        ("UserHacks_GPUTargetCLUTMode", 0), ("UserHacks_CPUSpriteRenderBW", 0), ("UserHacks_CPUSpriteRenderLevel", 0),
        ("UserHacks_CPUCLUTRender", 0),
    ]
    static let graphicsFixFlags = ["UserHacks_align_sprite_X", "UserHacks_merge_pp_sprite", "UserHacks_DisableDepthSupport",
                                   "UserHacks_DisablePartialInvalidation"]
    static let rounding = ["FPU.Roundmode", "VU0.Roundmode", "VU1.Roundmode"]
    static let clamping = ["vu0Overflow", "vu0ExtraOverflow", "vu0SignOverflow", "vu1Overflow", "vu1ExtraOverflow", "vu1SignOverflow"]
    static let speedhacks = ["vuThread", "vu1Instant", "IntcStat", "WaitLoop", "vuFlagHack"]
    static let osdFlags = ["OsdShowFPS", "OsdShowSpeed", "OsdShowVPS", "OsdShowCPU", "OsdShowGPU", "OsdShowResolution",
                           "OsdShowGSStats", "OsdShowFrameTimes"]
    static func osdLevel(_ flag: String) -> Int {
        switch flag {
        case "OsdShowFPS", "OsdShowSpeed": return 1
        case "OsdShowVPS", "OsdShowCPU", "OsdShowGPU", "OsdShowResolution": return 2
        default: return 3
        }
    }

    static func restoreRecommended(iso: String?) {
        if let iso {
            for key in rounding { ARMSX2Bridge.deletePerGameINIValue("EmuCore/CPU", key: key, forISO: iso) }
            for key in clamping { ARMSX2Bridge.deletePerGameINIValue("EmuCore/CPU/Recompiler", key: key, forISO: iso) }
            for key in speedhacks + ["NWIopThread"] { ARMSX2Bridge.deletePerGameINIValue("EmuCore/Speedhacks", key: key, forISO: iso) }
            for key in ["ManualMTVU", "ManualMTVUVersion"] { ARMSX2Bridge.deletePerGameINIValue("ARMSX2iOS/PerGame", key: key, forISO: iso) }
            for key in ["UserHacks"] + graphicsFixes.map(\.key) + graphicsFixFlags {
                ARMSX2Bridge.deletePerGameINIValue("EmuCore/GS", key: key, forISO: iso)
            }
        } else {
            for key in rounding { ARMSX2Bridge.setINIInt("EmuCore/CPU", key: key, value: 3) }
            for key in clamping { ARMSX2Bridge.setINIBool("EmuCore/CPU/Recompiler", key: key, value: key == "vu0Overflow" || key == "vu1Overflow") }
            for key in speedhacks { ARMSX2Bridge.setINIBool("EmuCore/Speedhacks", key: key, value: true) }
            ARMSX2Bridge.setINIBool("EmuCore/Speedhacks", key: "NWIopThread", value: false)
            ARMSX2Bridge.setINIBool("EmuCore/GS", key: "UserHacks", value: false)
            for fix in graphicsFixes { ARMSX2Bridge.setINIInt("EmuCore/GS", key: fix.key, value: Int32(fix.value)) }
            for key in graphicsFixFlags { ARMSX2Bridge.setINIBool("EmuCore/GS", key: key, value: false) }
            for key in osdFlags { ARMSX2Bridge.setINIBool("EmuCore/GS", key: key, value: false) }
        }
        ARMSX2Bridge.flushINISettings()
        ShellINIStore.shared.revision += 1
        ARMSX2Bridge.applyGraphicsSettingsNow()
    }
}

struct ShellPS2AdvancedSettings: View {
    let iso: String?
    @State private var confirmRestore = false

    var body: some View {
        ShellForm {
            Section {
                ShellNote(.caution, "Opzioni per giochi con problemi specifici: lasciale ai valori consigliati se il gioco funziona.")
                    .listRowBackground(Color.clear)
                    .listRowInsets(EdgeInsets(top: 0, leading: 16, bottom: 0, trailing: 16))
            }
            graphicsFixes
            cpu
            speedhacks
            iopThread
            if iso == nil { overlay }
            Section {
                Button("Ripristina valori consigliati", role: .destructive) { confirmRestore = true }
            } footer: {
                Text(LocalizedStringKey(iso == nil ? "Riporta questa pagina ai valori consigliati per iPhone." : "Toglie i valori di questa pagina dal profilo del gioco: tornano quelli generali."))
                    .shellFootnote()
            }
        }
        .navigationTitle("Avanzate")
        .confirmationDialog("Ripristina valori consigliati", isPresented: $confirmRestore, titleVisibility: .visible) {
            Button("Ripristina", role: .destructive) { ShellPS2Advanced.restoreRecommended(iso: iso) }
            Button("Annulla", role: .cancel) {}
        }
        .accessibilityIdentifier("nw.ps2.advanced")
    }

    @ViewBuilder private var graphicsFixes: some View {
        let manual = ShellINI.bool("EmuCore/GS", "UserHacks", false, iso: iso)
        Section {
            Toggle("Correzioni grafiche manuali", isOn: manual)
        } header: { Text("Correzioni grafiche") } footer: { ShellFootnote("Accese, sostituiscono le correzioni automatiche del database dei giochi con le tue. Si vedono subito, anche a gioco avviato.") }
        if manual.wrappedValue {
            Section {
                ShellPicker("Offset di mezzo pixel", selection: gs("UserHacks_HalfPixelOffset")) {
                    Text("Disattivato").tag(0); Text("Normale (vertici)").tag(1); Text("Speciale (texture)").tag(2)
                    Text("Speciale aggressivo").tag(3); Text("Allinea alla nativa").tag(4); Text("Allinea alla nativa con offset texture").tag(5)
                }
                ShellPicker("Scalatura nativa", selection: gs("UserHacks_native_scaling")) {
                    Text("Disattivata").tag(0); Text("Normale").tag(1); Text("Aggressiva").tag(2)
                }
                ShellPicker("Arrotonda gli sprite", selection: gs("UserHacks_round_sprite_offset")) {
                    Text("Disattivato").tag(0); Text("Metà").tag(1); Text("Completo").tag(2)
                }
                ShellPicker("Upscaling bilineare", selection: gs("UserHacks_BilinearHack")) {
                    Text("Automatico").tag(0); Text("Bilineare forzato").tag(1); Text("Pixel forzato").tag(2)
                }
                Toggle("Allinea gli sprite", isOn: ShellINI.bool("EmuCore/GS", "UserHacks_align_sprite_X", false, iso: iso))
                Toggle("Unisci gli sprite", isOn: ShellINI.bool("EmuCore/GS", "UserHacks_merge_pp_sprite", false, iso: iso))
                intStepper("Offset texture X", gs("UserHacks_TCOffsetX"), 0...10000)
                intStepper("Offset texture Y", gs("UserHacks_TCOffsetY"), 0...10000)
            } header: { Text("Correzioni per l'upscaling") } footer: { ShellFootnote("Tolgono righe e bordi che compaiono sopra 1×. A risoluzione nativa non hanno effetto.") }
            Section {
                intStepper("Salta draw: dal numero", gs("UserHacks_SkipDraw_Start"), 0...10000)
                intStepper("Salta draw: fino al numero", gs("UserHacks_SkipDraw_End"), 0...10000)
                ShellPicker("Auto flush", selection: gs("UserHacks_AutoFlushLevel")) {
                    Text("Disattivato").tag(0); Text("Solo sprite").tag(1); Text("Attivo").tag(2)
                }
                ShellPicker("Texture dentro i target", selection: gs("UserHacks_TextureInsideRt")) {
                    Text("Disattivato").tag(0); Text("Dentro i target").tag(1); Text("Unisci i target").tag(2)
                }
                ShellPicker("CLUT dai target della GPU", selection: gs("UserHacks_GPUTargetCLUTMode")) {
                    Text("Disattivato").tag(0); Text("Attivo").tag(1); Text("Dentro il target").tag(2)
                }
                ShellPicker("Sprite disegnati dalla CPU", selection: gs("UserHacks_CPUSpriteRenderBW")) {
                    Text("Disattivato").tag(0)
                    ForEach(1...10, id: \.self) { Text(verbatim: "\($0 * 64) px").tag($0) }
                }
                if ShellINI.int("EmuCore/GS", "UserHacks_CPUSpriteRenderBW", 0, iso: iso).wrappedValue > 0 {
                    ShellPicker("Livello sprite CPU", selection: gs("UserHacks_CPUSpriteRenderLevel")) {
                        Text("Solo sprite").tag(0); Text("Sprite e triangoli").tag(1); Text("Sprite e triangoli sfumati").tag(2)
                    }
                }
                ShellPicker("CLUT disegnate dalla CPU", selection: gs("UserHacks_CPUCLUTRender")) {
                    Text("Disattivato").tag(0); Text("Normale").tag(1); Text("Aggressivo").tag(2)
                }
                Toggle("Disattiva l'emulazione della profondità", isOn: ShellINI.bool("EmuCore/GS", "UserHacks_DisableDepthSupport", false, iso: iso))
                Toggle("Disattiva l'invalidazione parziale", isOn: ShellINI.bool("EmuCore/GS", "UserHacks_DisablePartialInvalidation", false, iso: iso))
            } header: { Text("Correzioni di rendering") } footer: { ShellFootnote("Salta draw nasconde gli effetti con quei numeri di disegno (0 = nessuno). Le opzioni sulla CPU correggono effetti mancanti ma costano prestazioni e calore.") }
        }
    }

    private func gs(_ key: String) -> Binding<Int> { ShellINI.int("EmuCore/GS", key, 0, iso: iso) }

    private var cpu: some View {
        Section {
            roundPicker("Arrotondamento EE", "FPU.Roundmode")
            roundPicker("Arrotondamento VU0", "VU0.Roundmode")
            roundPicker("Arrotondamento VU1", "VU1.Roundmode")
            clampPicker("Clamping VU0", "vu0")
            clampPicker("Clamping VU1", "vu1")
        } header: { Text("CPU: arrotondamento e clamping") } footer: { ShellFootnote("Servono solo se un gioco mostra personaggi deformati, oggetti che spariscono o si blocca. Valori diversi da quelli consigliati possono rallentare i calcoli VU. Il database dei giochi può imporre valori propri per alcuni titoli. Vale dal prossimo avvio del gioco.") }
    }

    private func roundPicker(_ title: LocalizedStringKey, _ key: String) -> some View {
        ShellPicker(title, selection: ShellINI.int("EmuCore/CPU", key, 3, iso: iso)) {
            Text("Al più vicino").tag(0); Text("Per difetto").tag(1); Text("Per eccesso").tag(2); Text("Tronca (consigliato)").tag(3)
        }
    }

    private func clampPicker(_ title: LocalizedStringKey, _ unit: String) -> some View {
        let overflow = ShellINI.bool("EmuCore/CPU/Recompiler", unit + "Overflow", true, iso: iso)
        let extra = ShellINI.bool("EmuCore/CPU/Recompiler", unit + "ExtraOverflow", false, iso: iso)
        let sign = ShellINI.bool("EmuCore/CPU/Recompiler", unit + "SignOverflow", false, iso: iso)
        let level = Binding<Int>(
            get: { sign.wrappedValue ? 3 : extra.wrappedValue ? 2 : overflow.wrappedValue ? 1 : 0 },
            set: { value in
                overflow.wrappedValue = value >= 1
                extra.wrappedValue = value >= 2
                sign.wrappedValue = value >= 3
            })
        return ShellPicker(title, selection: level) {
            Text("Nessuno").tag(0); Text("Normale (consigliato)").tag(1); Text("Extra").tag(2); Text("Extra e segno").tag(3)
        }
    }

    private var speedhacks: some View {
        Section {
            Toggle("VU1 su un thread separato (MTVU)", isOn: mtvu)
            Toggle("VU1 istantanea", isOn: ShellINI.bool("EmuCore/Speedhacks", "vu1Instant", true, iso: iso))
            Toggle("Rilevamento attese INTC", isOn: ShellINI.bool("EmuCore/Speedhacks", "IntcStat", true, iso: iso))
            Toggle("Rilevamento cicli di attesa", isOn: ShellINI.bool("EmuCore/Speedhacks", "WaitLoop", true, iso: iso))
            Toggle("Calcolo flag VU ridotto", isOn: ShellINI.bool("EmuCore/Speedhacks", "vuFlagHack", true, iso: iso))
        } header: { Text("Accelerazioni") } footer: { ShellFootnote("Tutte accese sono le più veloci e le più fresche. Spegnine una solo se un gioco si blocca o ha errori: il gioco andrà più lento. Vale dal prossimo avvio del gioco.") }
    }

    private var iopThread: some View {
        Section {
            Toggle("IOP in parallelo (sperimentale)", isOn: ShellINI.bool("EmuCore/Speedhacks", "NWIopThread", false, iso: iso))
        } footer: { ShellFootnote("Esegue l'IOP (ingressi, audio e disco della PS2) su un secondo core: più veloce nei giochi pesanti, ma in alcuni titoli può causare problemi all'audio o ai caricamenti. Usa più energia. Vale dal prossimo avvio del gioco.") }
    }

    private var mtvu: Binding<Bool> {
        let stored = ShellINI.bool("EmuCore/Speedhacks", "vuThread", true, iso: iso)
        return Binding(get: { stored.wrappedValue }, set: { value in
            stored.wrappedValue = value
            if let iso {
                ARMSX2Bridge.setPerGameINIBool("ARMSX2iOS/PerGame", key: "ManualMTVU", value: true, forISO: iso)
                ARMSX2Bridge.setPerGameINIInt("ARMSX2iOS/PerGame", key: "ManualMTVUVersion", value: 3, forISO: iso)
                ARMSX2Bridge.flushINISettings()
            }
        })
    }

    private var overlay: some View {
        Section {
            ShellPicker("Statistiche sopra l'immagine", selection: osdLevel) {
                Text("Spente").tag(0); Text("Essenziali").tag(1); Text("Dettagliate").tag(2); Text("Complete").tag(3)
            }
            if osdLevel.wrappedValue > 0 {
                ShellPicker("Posizione", selection: ShellINI.int("EmuCore/GS", "OsdPerformancePos", 3)) {
                    Text("In alto a sinistra").tag(1); Text("In alto a destra").tag(3); Text("In basso a sinistra").tag(7); Text("In basso a destra").tag(9)
                }
            }
        } header: { Text("Diagnostica") } footer: { ShellFootnote("Disegnate dal motore sopra il gioco, per capire dove rallenta. Per giocare lasciale spente: FPS e velocità compaiono già fuori dall'immagine. Vale subito.") }
    }

    private var osdLevel: Binding<Int> {
        Binding(get: {
            ShellPS2Advanced.osdFlags.reduce(0) { level, flag in
                ShellINI.bool("EmuCore/GS", flag, false).wrappedValue ? max(level, ShellPS2Advanced.osdLevel(flag)) : level
            }
        }, set: { level in
            for flag in ShellPS2Advanced.osdFlags {
                ARMSX2Bridge.setINIBool("EmuCore/GS", key: flag, value: ShellPS2Advanced.osdLevel(flag) <= level)
            }
            if level > 0, ARMSX2Bridge.getINIInt("EmuCore/GS", key: "OsdPerformancePos", defaultValue: 3) == 0 {
                ARMSX2Bridge.setINIInt("EmuCore/GS", key: "OsdPerformancePos", value: 3)
            }
            ShellINI.bool("EmuCore/GS", "OsdShowFPS", false).wrappedValue = level >= 1
        })
    }
}

@MainActor func intStepper(_ title: LocalizedStringKey, _ value: Binding<Int>, _ range: ClosedRange<Int>) -> some View {
    Stepper(value: value, in: range) {
        ShellInfoRow { Text(verbatim: "\(value.wrappedValue)").monospacedDigit() } label: { Text(title) }
    }
}
