// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI

struct ShellGCSettingsView: View {
    var inGame = false
    @AppStorage(ShellGCHost.resolutionKey) private var resolution = 1
    @AppStorage(ShellGCHost.aspectKey) private var aspect = 0
    @AppStorage(ShellGCHost.volumeKey) private var volume = 100
    @AppStorage(ShellGCHost.speedLimitKey) private var speedLimit = 100
    @AppStorage(ShellGCHost.dualCoreKey) private var dualCore = true
    @AppStorage(ShellGCHost.padMappingKey) private var padMapping = "position"
    @AppStorage(ShellGCHost.shaderModeKey) private var shaderMode = 2
    @AppStorage(ShellGCHost.waitShadersKey) private var waitShaders = true
    @AppStorage(ShellGCHost.smoothKey) private var smoothPresentation = true
    @AppStorage(ShellGCHost.idleSkipKey) private var idleSkipExt = true
    @State private var reading = ""
    private let timer = Timer.publish(every: 1, on: .main, in: .common).autoconnect()

    var body: some View {
        ShellForm {
            Section {
                ShellPicker("Risoluzione del gioco", selection: $resolution) {
                    Text("Originale (1×)").tag(1); Text(verbatim: "2×").tag(2); Text(verbatim: "3×").tag(3)
                }
                ShellPicker("Formato", selection: $aspect) {
                    Text("Automatico").tag(0); Text(verbatim: "16:9").tag(1); Text(verbatim: "4:3").tag(2); Text("Adatta allo schermo").tag(3)
                }
            } header: { Text("Grafica") } footer: { ShellFootnote("Più il numero è alto, più l’immagine è nitida, ma il dispositivo lavora, scalda e consuma di più. 1× è l’immagine della console originale, 2× è due volte più larga e più alta. Se il gioco rallenta, abbassa il numero.") }
            Section {
                ShellUpscaleRows(console: .gc)
                ShellFrameGenRows(store: .gameCube())
            } header: { Text("Immagine e fluidità") }
            Section {
                ShellPicker("Compilazione shader", selection: $shaderMode) {
                    Text("Ibrida (consigliata)").tag(2); Text("Sincrona").tag(0)
                    Text("Solo ubershader").tag(1); Text("Asincrona (salta il disegno)").tag(3)
                }
                Toggle("Compila gli shader prima di avviare", isOn: $waitShaders)
                Toggle("Presentazione fluida dei fotogrammi", isOn: $smoothPresentation)
            } header: { Text("Compilazione shader") } footer: { ShellFootnote("Ibrida: nessuno scatto quando compare un effetto nuovo; gli shader del gioco vengono ricordati e preparati prima dell'avvio successivo (si può saltare). Sincrona compila al volo e può fermare l'immagine per un istante.") }
            Section {
                ShellPicker("Limite di velocità", selection: $speedLimit) {
                    Text("Velocità reale").tag(100); Text("Nessun limite").tag(0)
                }
                if !reading.isEmpty {
                    ShellInfoRow("Velocità del gioco adesso") { Text(verbatim: reading).monospacedDigit().foregroundStyle(ShellPage.secondary) }
                }
                Toggle("Doppio core (CPU e GPU su due core)", isOn: $dualCore)
                Toggle("Salta le attese del gioco", isOn: $idleSkipExt)
            } header: { Text("Velocità") } footer: { ShellFootnote("Senza JIT il core GameCube usa l'interprete con cache. Il doppio core vale dal prossimo avvio del gioco.", "Salta le attese: quando il gioco gira a vuoto solo per aspettare il prossimo evento, il core passa subito all'evento. Rende molto più veloci alcuni giochi; se un gioco si comporta in modo strano, prova a disattivarlo.") }
            Section {
                ShellSliderRow("Volume", value: "\(volume)%", position: Binding(get: { Double(volume) }, set: { volume = Int($0.rounded()) }), in: 0...100, step: 5)
            } header: { Text("Audio") }
            Section {
                NavigationLink { ShellConsoleControllerSettings(console: .gc) } label: { Label("Comandi a schermo", systemImage: "gamecontroller") }
                ShellPicker("Controller fisico", selection: $padMapping) {
                    Text("Per posizione (A in basso)").tag("position"); Text("Per lettere (A=A, B=B…)").tag("letters")
                }
            } header: { Text("Comandi") } footer: { ShellFootnote("Grilletti L e R analogici, Z sul dorsale. Il tasto Menu del controller è START.") }
            Section {
                ShellInfoRow("Cartella dei dischi", value: "Games/GameCube")
            } footer: { ShellFootnote("Dischi GameCube (ISO, GCM, CISO, GCZ, RVZ, WIA) e programmi homebrew (DOL, ELF). I salvataggi delle memory card restano nei dati dell'app.") }
        }
        .navigationTitle("Nintendo GameCube")
        .onChange(of: resolution) { ShellGCHost.applySettings() }
        .onChange(of: aspect) { ShellGCHost.applySettings() }
        .onChange(of: volume) { ShellGCHost.applySettings() }
        .onChange(of: speedLimit) { ShellGCHost.applySettings() }
        .onChange(of: dualCore) { ShellGCHost.applySettings() }
        .onChange(of: shaderMode) { ShellGCHost.applySettings() }
        .onChange(of: waitShaders) { ShellGCHost.applySettings() }
        .onChange(of: smoothPresentation) { ShellGCHost.applySettings() }
        .onChange(of: idleSkipExt) { ShellGCHost.applySettings() }
        .onReceive(timer) { _ in refreshReading() }
        .onAppear { refreshReading() }
    }

    private func refreshReading() {
        guard ShellGCSession.current != nil else { reading = ""; return }
        let stats = ShellGCHost.stats()
        reading = stats.running != 0 ? "\(Int(stats.fps.rounded())) FPS · \(Int(stats.speed.rounded()))%" : ""
    }
}
