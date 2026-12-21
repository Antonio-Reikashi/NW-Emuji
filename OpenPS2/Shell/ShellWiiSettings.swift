// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI

struct ShellWiiSettingsView: View {
    var inGame = false
    @AppStorage(ShellWiiHost.languageKey) private var language = -1
    @AppStorage(ShellWiiHost.widescreenKey) private var widescreen = true
    @AppStorage(ShellWiiHost.irSensitivityKey) private var irSensitivity = 3
    @AppStorage(ShellWiiHost.speakerKey) private var speaker = false
    @AppStorage(ShellWiiHost.gyroKey) private var gyroPointer = false
    @AppStorage(ShellWiiHost.tiltKey) private var tilt = false
    @AppStorage(ShellWiiHost.realShakeKey) private var realShake = false
    @AppStorage(ShellWiiHost.padMappingKey) private var padMapping = "classic"

    var body: some View {
        ShellForm {
            Section {
                ShellPicker("Lingua della Wii", selection: $language) {
                    Text("Automatica").tag(-1)
                    ForEach(ShellWiiHost.languages, id: \.0) { Text(verbatim: $0.1).tag($0.0) }
                }
                Toggle("Schermo 16:9", isOn: $widescreen)
            } header: { Text("Console") } footer: { ShellFootnote("Automatica: giapponese per i dischi giapponesi, altrimenti la lingua dell'app se la Wii la conosce. Lingua e formato valgono dal prossimo avvio del gioco.") }
            Section {
                Stepper(value: $irSensitivity, in: 1...5) {
                    ShellInfoRow("Sensibilità del puntatore") { Text(verbatim: "\(irSensitivity)").monospacedDigit() }
                }
                if !ShellPlatform.isMac {
                    Toggle("Puntatore col giroscopio", isOn: $gyroPointer)
                    Toggle("Inclinazione con l'accelerometro", isOn: $tilt)
                    Toggle("Scuoti davvero il telefono", isOn: $realShake)
                }
                Toggle("Altoparlante del Wii Remote", isOn: $speaker)
            } header: { Text("Wii Remote") } footer: { ShellFootnote("Tocca l'immagine del gioco per puntare: il puntatore resta dove lo lasci. Col giroscopio punti muovendo il telefono e il tasto Ricentra lo riporta al centro.", "Il tasto Scuoti agita il telecomando (e il Nunchuk); l'altoparlante del telecomando suona insieme al gioco.") }
            Section {
                NavigationLink { ShellConsoleControllerSettings(console: .wii) } label: { Label("Comandi a schermo", systemImage: "gamecontroller") }
                ShellPicker("Controller fisico", selection: $padMapping) {
                    Text("Classic Controller").tag("classic"); Text("Wii Remote + Nunchuk").tag("wiimote")
                }
            } header: { Text("Comandi") } footer: {
                ShellFootnote(text: [padMapping == "classic"
                                     ? L("Classic Controller: tasti per posizione (b in basso, a a destra, y a sinistra, x in alto), dorsali L e R, grilletti ZL e ZR, Menu = +, Opzioni = −.")
                                     : L("Wii Remote + Nunchuk: A in basso, B a destra, 1 a sinistra, 2 in alto; stick sinistro = Nunchuk, L1 = C, L2 = Z, R1 = scuoti, R2 = B. Lo stick destro muove il puntatore (premilo per ricentrarlo)."),
                                     L("Ogni gioco può usare un altro accessorio: in pausa › Accessorio Wii.")].joined(separator: "\n"))
                    .id(padMapping)
            }
            Section {
                NavigationLink { ShellGCSettingsView(inGame: inGame) } label: { Label("Grafica, velocità e shader", systemImage: "display") }
            } header: { Text("Condivise con GameCube") } footer: { ShellFootnote("Risoluzione interna, compilazione degli shader, limite di velocità e «Salta le attese del gioco» valgono per GameCube e Wii (lo stesso motore).") }
            Section {
                ShellInfoRow("Cartella dei dischi", value: "Games/Wii")
                if !ShellWiiEngine.available {
                    Text("Il motore di questa versione non avvia ancora i dischi Wii.").font(.footnote).foregroundStyle(ShellPage.accent)
                }
            } footer: { ShellFootnote("Soltanto software non cifrato (RVZ, WIA) e programmi homebrew (DOL, ELF o la cartella dell'app con boot.dol). I salvataggi restano nella memoria interna della Wii emulata, nei dati dell'app.") }
        }
        .navigationTitle("Nintendo Wii")
        .onChange(of: language) { ShellWiiHost.applySettings() }
        .onChange(of: widescreen) { ShellWiiHost.applySettings() }
        .onChange(of: irSensitivity) { ShellWiiHost.applySettings() }
        .onChange(of: speaker) { ShellWiiHost.applySettings() }
    }
}

struct ShellWiiAttachmentView: View {
    let gameID: String
    let current: ShellWiiProfile
    let choose: (ShellWiiProfile?) -> Void
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            ShellForm {
                Section {
                    row(nil, title: "Automatico", symbol: "wand.and.stars",
                        detail: ShellWiiHost.gameDefault(gameID).map { L("Per questo gioco: %@", L($0.title)) } ?? L("Wii Remote + Nunchuk, o la mappatura del controller fisico"))
                    ForEach(ShellWiiProfile.allCases) { profile in
                        row(profile, title: profile.title, symbol: profile.symbol, detail: detail(profile))
                    }
                } footer: { ShellFootnote("La scelta vale per questo gioco e viene ricordata. Il gioco vede l'accessorio collegato subito.") }
            }
            .navigationTitle("Accessorio Wii")
            .navigationBarTitleDisplayMode(.inline)
            .shellCloseButton()
        }
    }

    private func detail(_ profile: ShellWiiProfile) -> String {
        switch profile {
        case .nunchuk: L("Stick, C e Z nella mano sinistra; A, B, 1, 2 e pad nella destra")
        case .classic: L("Croce, a b x y, L R ZL ZR e due stick")
        case .remote: L("Tenuto di lato: pad a sinistra, 1 e 2 a destra")
        }
    }

    private func row(_ profile: ShellWiiProfile?, title: String, symbol: String, detail: String) -> some View {
        let selected = ShellWiiHost.chosen(gameID) == profile
        return Button {
            choose(profile)
            dismiss()
        } label: {
            HStack(spacing: 12) {
                Image(systemName: symbol).foregroundStyle(ShellPage.accent).frame(width: 26)
                VStack(alignment: .leading, spacing: 2) {
                    Text(LocalizedStringKey(title)).foregroundStyle(ShellPage.text)
                    Text(detail).font(.footnote).foregroundStyle(ShellPage.secondary)
                }
                Spacer()
                if selected { Image(systemName: "checkmark").foregroundStyle(ShellPage.accent) }
                else if profile == current, ShellWiiHost.chosen(gameID) == nil { Text("in uso").font(.footnote).foregroundStyle(ShellPage.secondary) }
            }
        }
        .accessibilityAddTraits(selected ? .isSelected : [])
    }
}
