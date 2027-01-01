// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit
import GameController

struct ShellControlsSettings: View {
    @AppStorage("nw.pad.visible") private var visible = true
    @State private var opacityRevision = 0
    @AppStorage("nw.pad.scale") private var scale = 1.0
    @AppStorage("nw.pad.labels") private var labels = true
    @AppStorage("nw.pad.mirrored") private var mirrored = false
    @AppStorage("nw.pad.skin") private var skin = ShellPadSkin.seta.rawValue
    @AppStorage("nw.pad.layout") private var layout = ShellPadLayout.classic.rawValue
    @AppStorage("nw.game.fps") private var showFPS = true
    @AppStorage(ShellEdgeChrome.enabledKey) private var edgeChrome = true
    @AppStorage(ShellEdgeChrome.insetKey) private var edgeInset = 0.0
    @State private var previewLandscape = true
    @State private var macPad = ShellPhysicalPads.macPadShown
    @State private var ownSkins: [ShellConsole] = []
    @State private var customized = [true, false].contains { l in ShellPadLayout.allCases.contains { ShellPadCustom.isCustomized(landscape: l, layout: $0) } }

    var body: some View {
        ShellForm {
            Section {
                VStack(spacing: 14) {
                    ShellPadPreview(skin: ShellPadSkin(rawValue: skin) ?? .seta, layout: ShellPadLayout(rawValue: layout) ?? .classic,
                                    landscape: previewLandscape, opacity: Double(opacityRevision), scale: scale)
                    Picker("Orientamento", selection: $previewLandscape) { Text("Orizzontale").tag(true); Text("Verticale").tag(false) }
                        .pickerStyle(.segmented).labelsHidden()
                }
                .listRowInsets(EdgeInsets(top: 0, leading: 0, bottom: 8, trailing: 0))
                .listRowBackground(Color.clear)
            }
            Section {
                ShellSkinGrid(console: .ps2, selection: $skin)
                if !ownSkins.isEmpty {
                    Button("Usa questo stile su tutte le console") {
                        for console in ownSkins { UserDefaults.standard.removeObject(forKey: ShellConsoleOptions(console: console).key("skin")) }
                        ownSkins = []
                        NotificationCenter.default.post(name: ShellPadCustom.changed, object: nil)
                    }
                }
            } header: { Text("Stile") } footer: {
                ShellFootnote("Lo stile vale per i comandi di tutte le console, ognuna con i propri tasti. Da «Comandi per console» puoi sceglierne uno diverso per una sola.")
            }
            Section {
                Picker("Disposizione", selection: $layout) {
                    ForEach(ShellPadLayout.allCases) { Text(LocalizedStringKey($0.title)).tag($0.rawValue) }
                }
                .pickerStyle(.segmented).labelsHidden()
                ShellSliderRow("Dimensione", value: "\(Int((scale * 100).rounded()))%", position: $scale, in: 0.8...1.25, step: 0.05)
                ShellPadOpacitySliders(console: .ps2) { opacityRevision += 1 }
                if customized {
                    Button("Ripristina tutte le disposizioni", role: .destructive) { ShellPadCustom.reset(); customized = false }
                }
            } header: { Text("Disposizione") } footer: {
                ShellFootnote("Puoi spostare ogni comando dove preferisci: durante il gioco apri la pausa e tocca «Disponi i comandi». Vale per ogni orientamento e per ogni disposizione.")
            }
            Section {
                Toggle("Mostra i comandi a schermo", isOn: $visible)
                Toggle("Mostra etichette", isOn: $labels)
                Toggle("Inverti pad e pulsanti", isOn: $mirrored)
                ShellConfirmSwapRow(console: .ps2) { opacityRevision += 1 }
                Toggle("Mostra FPS e batteria", isOn: $showFPS)
            } header: { Text("Comportamento") } footer: {
                ShellFootnote("Con un controller collegato i comandi a schermo si nascondono da soli. Doppio tocco su uno stick = L3/R3.")
            }
            ShellTurboSection()
            ShellVibrationSection(console: .ps2)
            if ShellPlatform.isMac {
                Section {
                    Toggle("Comandi a schermo sul Mac", isOn: Binding(get: { macPad }, set: { macPad = $0; ShellPhysicalPads.setMacPadShown($0) }))
                } header: { Text(verbatim: "Mac") } footer: {
                    ShellFootnote("Sul Mac giochi con la tastiera o con un controller e i comandi a schermo restano nascosti. Attivali per usarli con il mouse o il trackpad.")
                }
            }
            if !ShellPlatform.isMac {
                Section {
                    Toggle("Pulsanti nei bordi dello schermo", isOn: $edgeChrome)
                        .onChange(of: edgeChrome) { _, _ in previewLandscape = true; ShellEdgeChrome.notifyChanged() }
                    if edgeChrome {
                        ShellSliderRow("Distanza dal bordo", value: "\(Int(edgeInset.rounded())) pt", position: $edgeInset, in: ShellEdgeChrome.insetRange, step: 1)
                            .onChange(of: edgeInset) { _, _ in ShellEdgeChrome.notifyChanged() }
                    }
                } header: { Text("Bordi dello schermo") } footer: {
                    ShellFootnote("In orizzontale, pausa e Wayfinder si spostano nelle fasce ai lati dello schermo, accanto al notch o alla Dynamic Island: l'immagine e i comandi guadagnano spazio. Non finiscono mai sotto il notch, la Dynamic Island o negli angoli arrotondati; dove le fasce non bastano (iPad, iPhone senza notch) restano al loro posto.")
                }
            }
            Section {
                NavigationLink {
                    ShellForm {
                        ForEach(ShellConsole.included.filter { $0 != .ps2 && $0.hasPad }) { console in
                            NavigationLink { ShellConsoleControllerSettings(console: console) } label: {
                                if console.symbol != nil { ShellConsoleLabel(console) } else { Label(console.title, systemImage: "gamecontroller") }
                            }
                        }
                    }
                    .navigationTitle("Comandi per console")
                } label: { Label("Comandi per console", systemImage: "square.stack") }
                NavigationLink { ShellKeyboardSettings() } label: {
                    Label {
                        VStack(alignment: .leading, spacing: 2) {
                            Text("Tastiera")
                            ShellCaption("Tasti per ogni console")
                        }
                    } icon: { Image(systemName: "keyboard") }
                }
                NavigationLink { ShellPhysicalControllerSettings() } label: {
                    Label {
                        VStack(alignment: .leading, spacing: 2) {
                            Text("Controller fisici")
                            ShellCaption("Mappatura tasti, multitap")
                        }
                    } icon: { Image(systemName: "gamecontroller") }
                }
            } header: { Text("Altri comandi") }
        }
        .contentMargins(.top, 4, for: .scrollContent)
        .onAppear { ownSkins = Self.withOwnSkin() }
        .navigationTitle("Comandi")
        .navigationBarTitleDisplayMode(.inline)
    }

    private static func withOwnSkin() -> [ShellConsole] { ShellConsole.included.filter { $0.hasPad && ShellConsoleOptions(console: $0).ownSkin != nil } }
}

struct ShellSkinGrid: View {
    let console: ShellConsole
    @Binding var selection: String
    @Environment(\.dynamicTypeSize) private var typeSize

    var body: some View {
        group("Epici", [.seta, .niji, .sakura, .kintsugi])
        group("Leggendari", ShellPadSkin.legendary)
        group("Minimali", [.linea, .fantasma])
    }

    private func group(_ title: LocalizedStringKey, _ skins: [ShellPadSkin]) -> some View {
        VStack(alignment: .leading, spacing: 10) {
            Text(title).font(.subheadline).foregroundStyle(ShellPage.secondary)
            LazyVGrid(columns: Array(repeating: GridItem(.flexible(), spacing: 10, alignment: .top), count: typeSize.isAccessibilitySize ? 1 : 2), spacing: 10) {
                ForEach(skins) { item in
                    let chosen = selection == item.rawValue
                    Button { withAnimation(.easeOut(duration: 0.15)) { selection = item.rawValue } } label: {
                        VStack(alignment: .leading, spacing: 6) {
                            ShellSkinSwatch(skin: item, console: console).frame(height: 46).padding(8)
                                .background(RoundedRectangle(cornerRadius: 8, style: .continuous).fill(ShellTheme.stage))
                            Text(LocalizedStringKey(item.title)).font(.subheadline.weight(.semibold))
                            Text(LocalizedStringKey(item.subtitle)).font(.caption).foregroundStyle(ShellPage.secondary).lineLimit(2, reservesSpace: true).minimumScaleFactor(0.85)
                                .multilineTextAlignment(.leading)
                        }
                        .padding(8)
                        .frame(maxWidth: .infinity, alignment: .leading)
                        .background(RoundedRectangle(cornerRadius: 12, style: .continuous).fill(ShellPage.raised))
                        .overlay(RoundedRectangle(cornerRadius: 12, style: .continuous).strokeBorder(ShellPage.accent, lineWidth: chosen ? 2 : 0))
                    }
                    .buttonStyle(.plain)
                    .accessibilityAddTraits(chosen ? .isSelected : [])
                }
            }
        }
        .padding(.vertical, 6)
    }
}

struct ShellPadPreview: View {
    let skin: ShellPadSkin
    let layout: ShellPadLayout
    let landscape: Bool
    let opacity: Double
    let scale: Double
    @AppStorage(ShellEdgeChrome.enabledKey) private var edgeChrome = true
    @AppStorage(ShellEdgeChrome.insetKey) private var edgeInset = 0.0

    var body: some View {
        let screen = landscape ? CGSize(width: 874, height: 402) : CGSize(width: 402, height: 874)
        let safe = landscape ? UIEdgeInsets(top: 0, left: 62, bottom: 21, right: 62) : UIEdgeInsets(top: 62, left: 0, bottom: 34, right: 0)
        GeometryReader { geo in
            let factor = min(geo.size.width / screen.width, geo.size.height / screen.height)
            let frames = ShellPadGeometry.frames(size: screen, safe: safe, layout: layout, userScale: scale)
            ZStack(alignment: .topLeading) {
                ShellTheme.stage
                Group {
                    if let art = ShellTheme.gardenTwilight { Image(uiImage: art).resizable().scaledToFill() } else { ShellTheme.panel }
                }
                .frame(width: frames.picture.width, height: frames.picture.height)
                .clipShape(RoundedRectangle(cornerRadius: 14, style: .continuous))
                .shadow(color: ShellTheme.lilac.opacity(0.18), radius: 22)
                .offset(x: frames.picture.minX, y: frames.picture.minY)
                ShellPadPreviewPad(skin: skin, layout: layout, safe: safe, token: "\(skin)|\(layout)|\(opacity)|\(scale)|\(edgeChrome)|\(edgeInset)")
                    .frame(width: screen.width, height: screen.height)
                    .allowsHitTesting(false)
                if frames.landscape {
                    previewButton(frames.chromeLeft) { Image(systemName: "pause.fill").font(.system(size: 13, weight: .semibold)).foregroundStyle(ShellPage.text) }
                    previewButton(frames.chromeRight) { Image(uiImage: ShellTheme.compass).resizable().scaledToFit().padding(6) }
                }
            }
            .frame(width: screen.width, height: screen.height)
            .clipShape(RoundedRectangle(cornerRadius: 56, style: .continuous))
            .overlay(RoundedRectangle(cornerRadius: 56, style: .continuous).strokeBorder(Color.white.opacity(0.18), lineWidth: 6))
            .scaleEffect(factor, anchor: .topLeading)
            .frame(width: screen.width * factor, height: screen.height * factor, alignment: .topLeading)
            .frame(width: geo.size.width, height: geo.size.height)
        }
        .frame(height: landscape ? 190 : 420)
        .accessibilityLabel(L("Anteprima dei comandi: %@, %@", L(skin.title), L(layout.title)))
    }

    private func previewButton<Content: View>(_ rect: CGRect, @ViewBuilder _ content: () -> Content) -> some View {
        content()
            .frame(width: rect.width, height: rect.height)
            .background(Circle().fill(ShellTheme.toolbar.opacity(0.92)))
            .overlay(Circle().strokeBorder(ShellTheme.rim, lineWidth: 1))
            .offset(x: rect.minX, y: rect.minY)
            .accessibilityHidden(true)
    }
}

private struct ShellPadPreviewPad: UIViewRepresentable {
    let skin: ShellPadSkin
    let layout: ShellPadLayout
    let safe: UIEdgeInsets
    let token: String
    func makeUIView(context: Context) -> ShellPadView {
        let view = ShellPadView()
        view.isUserInteractionEnabled = false
        view.keyboardInput = false
        return view
    }
    func updateUIView(_ view: ShellPadView, context: Context) {
        view.skinOverride = skin
        view.layoutOverride = layout
        view.safe = safe
        view.refreshAppearance()
    }
}

private struct ShellSkinSwatch: UIViewRepresentable {
    let skin: ShellPadSkin
    let console: ShellConsole
    final class View: UIView {
        var skin = ShellPadSkin.seta { didSet { if skin != oldValue { setNeedsLayout() } } }
        var console = ShellConsole.ps2 { didSet { if console != oldValue { setNeedsLayout() } } }
        override func layoutSubviews() {
            super.layoutSubviews()
            layer.sublayers?.forEach { $0.removeFromSuperlayer() }
            let gap: CGFloat = 6
            let side = min(bounds.height - 4, (bounds.width - 3 * gap) / 4)
            guard side > 4 else { return }
            let art = ShellPadArt(skin: skin)
            let samples = console.sampleKeys
            let x0 = (bounds.width - CGFloat(samples.count) * side - CGFloat(samples.count - 1) * gap) / 2
            for (index, sample) in samples.enumerated() {
                let key = art.sample(sample.control, label: sample.label, size: CGSize(width: side, height: side), console: console, tone: console.tone(sample.control, group: sample.group))
                key.frame = CGRect(x: x0 + CGFloat(index) * (side + gap), y: (bounds.height - side) / 2, width: side, height: side)
                if skin == .fantasma { key.opacity = 0.55 }
                layer.addSublayer(key)
                ShellPadLegend.startAmbient(in: key, phase: CGFloat(index) / 4)
            }
        }
    }
    func makeUIView(context: Context) -> View { let view = View(); view.isUserInteractionEnabled = false; return view }
    func updateUIView(_ view: View, context: Context) { view.skin = skin; view.console = console }
}

struct ShellPhysicalControllerSettings: View {
    private static let buttons: [(Int, String)] = [
        (0, "Pad direzionale ↑"), (1, "Pad direzionale ↓"), (2, "Pad direzionale ←"), (3, "Pad direzionale →"),
        (4, "Croce ✕"), (5, "Cerchio ○"), (6, "Quadrato □"), (7, "Triangolo △"),
        (8, "L1"), (9, "R1"), (12, "START"), (13, "SELECT"), (14, "L3"), (15, "R3")]
    @State private var capturing: Int?
    @State private var timer: Timer?
    @State private var version = 0
    @State private var connected = ShellPhysicalPads.controllerConnected

    var body: some View {
        ShellForm {
            Section {
                if !connected { Text("Collega un controller per assegnare i tasti.").foregroundStyle(.secondary) }
                ForEach(Self.buttons, id: \.0) { index, name in
                    Button { toggle(index) } label: {
                        ShellValueRow { Text(LocalizedStringKey(name)).foregroundStyle(ShellPage.text) } value: {
                            Text(capturing == index ? L("Premi un tasto…") : Self.sdlName(Int(ARMSX2Bridge.getButtonMapping(Int32(index)))))
                                .foregroundStyle(capturing == index ? ShellPage.accent : ShellPage.secondary)
                        }
                    }
                    .id("\(index)-\(version)")
                    .disabled(!connected)
                }
                Button("Ripristina la mappatura predefinita", role: .destructive) { ARMSX2Bridge.resetButtonMappings(); version += 1 }
            } header: { Text("Mappatura") } footer: { ShellFootnote("Tocca una funzione PS2, poi premi il tasto del controller da assegnare.") }
            Section {
                ShellPicker("Multitap", selection: ShellINI.int("ARMSX2iOS/Gamepad", "MultitapMode", 0)) {
                    Text("Automatico (3+ controller)").tag(0)
                    Text("Disattivato").tag(1)
                    Text("Porta 1").tag(2)
                    Text("Porta 2").tag(3)
                    Text("Porte 1 e 2").tag(4)
                }
            } header: { Text("Più giocatori") }
        }
        .navigationTitle("Controller fisici")
        .onDisappear(perform: stop)
        .onReceive(NotificationCenter.default.publisher(for: .GCControllerDidConnect)) { _ in connected = ShellPhysicalPads.controllerConnected }
        .onReceive(NotificationCenter.default.publisher(for: .GCControllerDidDisconnect)) { _ in connected = ShellPhysicalPads.controllerConnected }
    }

    private func toggle(_ index: Int) {
        if capturing == index { stop(); return }
        stop()
        capturing = index
        ARMSX2Bridge.startButtonCapture()
        timer = Timer.scheduledTimer(withTimeInterval: 0.05, repeats: true) { _ in
            MainActor.assumeIsolated {
                if !ARMSX2Bridge.isVMRunning() { ARMSX2Bridge.pollGamepadForCapture() }
                let captured = ARMSX2Bridge.capturedButton()
                guard captured >= 0, let target = capturing else { return }
                ARMSX2Bridge.setButtonMapping(Int32(target), toSDLButton: captured)
                stop()
                version += 1
            }
        }
    }

    private func stop() {
        timer?.invalidate(); timer = nil
        if capturing != nil { ARMSX2Bridge.stopButtonCapture() }
        capturing = nil
    }

    private static func sdlName(_ index: Int) -> String {
        switch index {
        case 0: L("A / ✕")
        case 1: L("B / ○")
        case 2: L("X / □")
        case 3: L("Y / △")
        case 4: L("Back / Share")
        case 5: L("Guide / PS")
        case 6: L("Start / Options")
        case 7: L("Stick sinistro (pressione)")
        case 8: L("Stick destro (pressione)")
        case 9: L("Dorsale sinistro")
        case 10: L("Dorsale destro")
        case 11: L("Pad ↑")
        case 12: L("Pad ↓")
        case 13: L("Pad ←")
        case 14: L("Pad →")
        case 15: L("Misc")
        case 20: L("Touchpad")
        case -1: L("—")
        default: L("Tasto %ld", index)
        }
    }
}
