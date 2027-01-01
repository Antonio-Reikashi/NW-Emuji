// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI
import VideoToolbox

enum ShellFrameGenMode: Int, CaseIterable, Identifiable {
    case off = 0, to60 = 1, to30 = 2, saver = 3, to120 = 4
    var id: Int { rawValue }
}

@MainActor
struct ShellFrameGenStore {
    let read: () -> ShellFrameGenMode
    let write: (ShellFrameGenMode) -> Void
    var readReduceLoad: (() -> Bool)? = nil
    var writeReduceLoad: ((Bool) -> Void)? = nil
    var readDrawAll: (() -> Bool)? = nil
    var writeDrawAll: ((Bool) -> Void)? = nil
    var offersSaver = false
    var paced = false
    var saver: Bool { readReduceLoad != nil || offersSaver }
    var readFeedback: (() -> Bool)? = nil
    var writeFeedback: ((Bool) -> Void)? = nil
    var readsPreviousFrame: (() -> Bool)? = nil
    var readFeedbackRefused: (() -> Bool)? = nil

    static func supports(_ console: ShellConsole) -> Bool {
        switch console {
        case .ps2, .psp, .vita, .nx, .x360, .xbox: true
#if NW_UNIFIED_COLLECTION && NW_EXPERIMENTAL_ENGINE_SLICES
        case .n3ds: true
#endif
#if NW_DOLPHIN
        case .gc, .wii, .wiiNunchuk, .wiiClassic, .wiiRemote: true
#endif
        default:
#if NW_EMUJI_RETRO
            GameSystem(rawValue: console.rawValue) != nil
#else
            false
#endif
        }
    }

    private static var known: (session: ObjectIdentifier, mode: ShellFrameGenMode?, time: CFTimeInterval)?
    static func runningMode(_ session: any ShellEmulatorSession) -> ShellFrameGenMode? {
        if session.pauseMenuVisible { known = nil; return running(session)?.read() }
        let now = CACurrentMediaTime(), id = ObjectIdentifier(session)
        if let known, known.session == id, now - known.time < 10 { return known.mode }
        let mode = running(session)?.read()
        known = (id, mode, now)
        return mode
    }
    static func forgetRunningMode() { known = nil }

    static func running(_ session: any ShellEmulatorSession) -> ShellFrameGenStore? {
        switch session.console {
        case .ps2:
            let game = ShellState.shared.runningGame
            return ps2(iso: game == nil || game == "BIOS" ? nil : "")
        case .psp: return pspRunningGame()
        case .nx: return ShellSwitchHost.frameGenStore()
        case .x360: return ShellX360Host.frameGenStore()
        case .xbox: return ShellXboxHost.frameGenStore()
        case .vita: return vita(titleID: (session as? ShellVitaSession)?.titleID ?? "")
#if NW_UNIFIED_COLLECTION && NW_EXPERIMENTAL_ENGINE_SLICES
        case .n3ds: return n3ds { (session as? Shell3DSSession)?.refreshGraphics() }
#endif
#if NW_DOLPHIN
        case .gc, .wii, .wiiNunchuk, .wiiClassic, .wiiRemote: return gameCube()
#endif
        default:
#if NW_EMUJI_RETRO
            return (session as? ShellRetroSession)?.game.map(retro)
#else
            return nil
#endif
        }
    }

#if NW_EMUJI_RETRO
    static func retro(_ game: LibraryGame) -> ShellFrameGenStore {
        ShellFrameGenStore(
            read: { ShellFrameGenMode(rawValue: NWRetroLook.current(game.system, game: game.id).frameGen) ?? .off },
            write: { mode in
                var look = NWRetroLook.current(game.system, game: game.id)
                look.frameGen = mode.rawValue
                if NWRetroLook.game(game.id) != nil { NWRetroLook.setGame(look, game.id) } else { NWRetroLook.setConsole(look, game.system) }
            }, paced: game.system.isComputer)
    }
    static func retro(_ look: Binding<Int>, system: GameSystem) -> ShellFrameGenStore {
        ShellFrameGenStore(read: { ShellFrameGenMode(rawValue: look.wrappedValue) ?? .off }, write: { look.wrappedValue = $0.rawValue }, paced: system.isComputer)
    }
#endif

    static func ps2(iso: String?) -> ShellFrameGenStore {
        let enabled = ShellINI.bool("EmuCore/GS", "FrameInterpolation", false, iso: iso)
        let target = ShellINI.int("EmuCore/GS", "FrameInterpolationTarget", 60, iso: iso)
#if NW_HALF_RENDER && NW_HALF_RENDER_GS
        let saver = ShellINI.bool("EmuCore/GS", "NWHalfRenderSaver", false, iso: iso)
#if !NW_DECRYPTED_ONLY
        let paced = ShellINI.bool("EmuCore/GS", "NWFrameGenPaced", false, iso: iso)
#endif
        return ShellFrameGenStore(
            read: {
                guard enabled.wrappedValue else { return .off }
                guard target.wrappedValue == 30 else { return .to60 }
                return .to30
            },
            write: { mode in
                if mode != .off { target.wrappedValue = mode == .to60 ? 60 : 30 }
                saver.wrappedValue = false
#if !NW_DECRYPTED_ONLY
                paced.wrappedValue = mode != .off
#endif
                enabled.wrappedValue = mode != .off
            },
            offersSaver: false)
#else
        return ShellFrameGenStore(
            read: { enabled.wrappedValue ? (target.wrappedValue == 30 ? .to30 : .to60) : .off },
            write: { mode in
                if mode != .off { target.wrappedValue = mode == .to30 ? 30 : 60 }
                enabled.wrappedValue = mode != .off
            })
#endif
    }

    static func psp(value: @escaping (String) -> Double, set: @escaping (String, Double) -> Void) -> ShellFrameGenStore {
        ShellFrameGenStore(
            read: {
                guard value("frameInterpolation") != 0 else { return .off }
                guard value("frameInterpolationTarget") == 30 else { return .to60 }
                return value("frameInterpolationReduceLoad") != 0 ? .saver : .to30
            },
            write: { mode in
                if mode != .off { set("frameInterpolationTarget", mode == .to60 ? 60 : 30) }
                set("frameInterpolationReduceLoad", mode == .saver ? 1 : 0)
                set("frameInterpolation", mode == .off ? 0 : 1)
            },
            readReduceLoad: { value("frameInterpolationReduceLoad") != 0 },
            writeReduceLoad: { set("frameInterpolationReduceLoad", $0 ? 1 : 0) })
    }

    private static func pspRunningGame() -> ShellFrameGenStore {
        let info = NWPSPConfigInfo() ?? [:]
        let game = info["game"] as? String ?? ""
        let global = game.isEmpty || (info["gameProfile"] as? NSNumber)?.boolValue != true
        return psp(
            value: { key in (NWPSPConfigValuesForScope(global)?[key] as? NSNumber)?.doubleValue ?? 0 },
            set: { key, value in _ = NWPSPConfigSetForScope(key, NSNumber(value: value), global) })
    }

    static func vita(value: @escaping () -> Double, set: @escaping (Double) -> Void) -> ShellFrameGenStore {
        ShellFrameGenStore(
            read: { ShellFrameGenMode(rawValue: Int(value())) ?? .off },
            write: { set(Double($0.rawValue)) })
    }

    private static func vita(titleID: String) -> ShellFrameGenStore {
        let host = NWVitaPlayHost.shared()
        func scope() -> String {
            guard !titleID.isEmpty, let handle = host.handle else { return "" }
            var snapshot = NWOfficialConfigValues()
            snapshot.struct_size = UInt32(MemoryLayout<NWOfficialConfigValues>.size)
            var message = [CChar](repeating: 0, count: 256)
            let ok = NWOfficialConfigGet(handle, titleID, &snapshot, &message, message.count) == 0
            return ok && snapshot.has_game_override != 0 ? titleID : ""
        }
        return vita(
            value: {
                guard let handle = host.handle else { return 0 }
                var snapshot = NWOfficialConfigValues()
                snapshot.struct_size = UInt32(MemoryLayout<NWOfficialConfigValues>.size)
                var message = [CChar](repeating: 0, count: 256)
                guard NWOfficialConfigGet(handle, scope(), &snapshot, &message, message.count) == 0 else { return 0 }
                return withUnsafeBytes(of: snapshot.values) { Array($0.bindMemory(to: Double.self)) }[Int(NWConfigFrameInterpolation.rawValue)]
            },
            set: { value in
                guard let handle = host.handle else { return }
                var message = [CChar](repeating: 0, count: 256)
                _ = NWOfficialConfigSet(handle, scope(), NWConfigFrameInterpolation, value, &message, message.count)
                host.reloadPreferences()
            })
    }

    static func n3ds(apply: @escaping () -> Void = {}) -> ShellFrameGenStore {
        ShellFrameGenStore(
            read: { ShellFrameGenMode(rawValue: NW3DSGraphicsPreferences.frameGenMode) ?? .off },
            write: { UserDefaults.standard.set($0.rawValue, forKey: NW3DSGraphicsPreferences.frameInterpolationKey); apply() })
    }

#if NW_DOLPHIN
    static func gameCube() -> ShellFrameGenStore {
        ShellFrameGenStore(
            read: { ShellFrameGenMode(rawValue: ShellGCHost.frameGenMode) ?? .off },
            write: { UserDefaults.standard.set($0.rawValue, forKey: ShellGCHost.frameInterpolationKey); ShellGCHost.applySettings() })
    }
#endif
}

struct ShellFrameGenRows: View {
    let store: ShellFrameGenStore
    @State private var mode: ShellFrameGenMode = .off
    @State private var reduceLoad = false
    @State private var drawAll = false
    @State private var feedback = false

    private var caption: LocalizedStringKey {
        switch mode {
        case .off: "Crea fotogrammi tra quelli reali per un movimento più fluido. I comandi rispondono un po’ più tardi."
        case .to60 where store.paced, .to120: "I computer europei disegnano 50 immagini al secondo e lo schermo ne mostra 60 o 120: Emuji-FrameGen calcola le posizioni intermedie, così il movimento è regolare. Il gioco resta alla sua velocità esatta; l’immagine arriva circa un fotogramma dopo."
        case .to60: "I giochi a 30 FPS arrivano a 60. Aggiunge circa un fotogramma di ritardo."
        case .to30: "I giochi a 15 FPS arrivano a 30; quelli già a 30 restano così. Consuma meno della modalità a 60 FPS."
        case .saver: store.offersSaver ?
            "La console disegna metà dei fotogrammi del gioco ed Emuji-FrameGen crea gli altri: un gioco a 60 FPS resta a 60, uno a 30 resta a 30. Il gioco e l’audio restano a piena velocità; meno lavoro e meno calore, a costo di qualche imprecisione in più nei movimenti rapidi." :
            "La console disegna circa 15 fotogrammi al secondo ed Emuji-FrameGen porta l’immagine a 30. Il gioco e l’audio restano a piena velocità; meno lavoro grafico, a costo di qualche imprecisione in più nei movimenti rapidi."
        }
    }

    private static let simpleMethodLimit: LocalizedStringKey? = {
        if #available(iOS 26.0, *) {
            #if !targetEnvironment(simulator)
            if VTLowLatencyFrameInterpolationConfiguration.isSupported { return nil }
            #endif
            return "Questo dispositivo non supporta l’interpolazione di sistema, quindi Emuji-FrameGen usa un metodo più semplice: rende fluidi i movimenti della telecamera e gli scorrimenti, ma personaggi e oggetti che si muovono da soli restano meno fluidi e possono mostrare lievi aloni sui bordi."
        }
        return "Su questa versione di iOS Emuji-FrameGen usa un metodo più semplice: rende fluidi i movimenti della telecamera e gli scorrimenti, ma personaggi e oggetti che si muovono da soli restano meno fluidi e possono mostrare lievi aloni sui bordi. Con iOS 26 o successivo usa l’interpolazione di sistema, che rende fluido anche il loro movimento."
    }()

    var body: some View {
        VStack(alignment: .leading, spacing: 8) {
            Label { Text(verbatim: "Emuji-FrameGen") } icon: { ShellFrameGenIcon(size: 16) }
            Picker(selection: Binding(get: { mode }, set: { mode = $0; store.write($0); reduceLoad = store.readReduceLoad?() ?? false })) {
                Text("Spento").tag(ShellFrameGenMode.off)
                Text(verbatim: "60 FPS").tag(ShellFrameGenMode.to60)
                if store.paced {
                    if UIScreen.main.maximumFramesPerSecond >= 120 || mode == .to120 { Text(verbatim: "120 FPS").tag(ShellFrameGenMode.to120) }
                } else {
                    Text(verbatim: "30 FPS").tag(ShellFrameGenMode.to30)
                }
                if store.saver { Text("Risparmio").tag(ShellFrameGenMode.saver) }
            } label: {
                Text(verbatim: "Emuji-FrameGen")
            }
            .pickerStyle(.segmented)
            .labelsHidden()
            .accessibilityIdentifier("nw.framegen.mode")
            ShellCaption(caption)
            if mode != .off, let limit = Self.simpleMethodLimit {
                ShellNote(.caution, limit)
            }
        }
        .padding(.vertical, 2)
        .onAppear {
            mode = store.read()
            reduceLoad = store.readReduceLoad?() ?? false
            drawAll = store.readDrawAll?() ?? false
            feedback = store.readFeedback?() ?? false
        }
        if let write = store.writeReduceLoad, mode == .to60 {
            Toggle(isOn: Binding(get: { reduceLoad }, set: { reduceLoad = $0; write($0) })) {
                VStack(alignment: .leading, spacing: 3) {
                    Text("Riduci il carico")
                    ShellCaption("La console disegna un fotogramma su due ed Emuji-FrameGen crea l’altro: meno calore e meno batteria, anche quando il telefono non arriva da solo ai 30 FPS.")
                }
            }
            .accessibilityIdentifier("nw.framegen.reduce-load")
        }
        if let write = store.writeDrawAll, mode == .to60 || mode == .to30 {
            Toggle(isOn: Binding(get: { drawAll }, set: { drawAll = $0; write($0) })) {
                VStack(alignment: .leading, spacing: 3) {
                    Text("Disegna tutti i fotogrammi")
                    ShellCaption("Con Emuji-FrameGen la console disegna un fotogramma su due e il gioco resta a piena velocità. Attivalo solo per un gioco che mostra difetti: la console disegna ogni fotogramma e lavora di più.")
                }
            }
            .accessibilityIdentifier("nw.framegen.draw-all")
        }
        if let write = store.writeFeedback, mode == .saver, store.readsPreviousFrame?() == true {
            Toggle(isOn: Binding(get: { feedback }, set: { feedback = $0; write($0) })) {
                VStack(alignment: .leading, spacing: 3) {
                    Text("Risparmio anche su scie e sfocature")
                    ShellCaption("In questo gioco alcuni effetti (scie, sfocature di movimento, bagliori) partono dal fotogramma precedente, quindi Risparmio disegna tutti i fotogrammi. Attivalo per risparmiare anche qui.")
                    ShellNote(.caution, "Nei movimenti rapidi scie, sfocature e bagliori possono apparire leggermente diversi dall’originale.")
                    if feedback && store.readFeedbackRefused?() == true {
                        Label("Disattivato automaticamente per questo gioco", systemImage: "info.circle")
                            .font(.footnote).foregroundStyle(ShellPage.secondary).fixedSize(horizontal: false, vertical: true)
                    }
                }
            }
            .accessibilityIdentifier("nw.framegen.feedback")
        }
    }
}

struct ShellFrameGenSheet: View {
    let store: ShellFrameGenStore
    var body: some View {
        ShellSheetFrame(title: "Emuji-FrameGen") {
            ShellForm { Section { ShellFrameGenRows(store: store) } }
        }
    }
}

struct ShellFrameGenIcon: View {
    static let symbol = "nw.framegen.booster"
    var size: CGFloat = 14

    var body: some View {
        HStack(spacing: size * 0.04) {
            Text(verbatim: "FPS").font(.system(size: size * 0.48, weight: .heavy, design: .rounded)).kerning(-0.15)
            Image(systemName: "arrow.up").font(.system(size: size * 0.46, weight: .heavy))
        }
        .padding(.horizontal, size * 0.15).padding(.vertical, size * 0.09)
        .overlay(RoundedRectangle(cornerRadius: size * 0.26, style: .continuous).strokeBorder(lineWidth: size * 0.1))
        .fixedSize()
        .accessibilityHidden(true)
    }
}
