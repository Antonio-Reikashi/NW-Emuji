// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI

struct ShellEmujiBIOSView: View {
    let onClose: () -> Void
    @State private var state = ShellState.shared
    @State private var showDiscs = false
    @State private var showCards = false
    @State private var showSystem = false
    @State private var showAbout = false
    @State private var intro = ShellBrandIntro.plays

    private var version: String {
        let info = Bundle.main.infoDictionary
        return "\(info?["CFBundleShortVersionString"] as? String ?? "") (\(info?["CFBundleVersion"] as? String ?? ""))"
    }

    var body: some View {
        ZStack {
            screen
            if intro {
                Color.black.ignoresSafeArea()
                ShellBrandIntroStage { intro = false }.ignoresSafeArea()
            }
        }
    }

    private var screen: some View {
        NavigationStack {
            ScrollView {
                VStack(spacing: 18) {
                    header
                    VStack(spacing: 10) {
                        ShellGoldButton(title: "Avvia un disco", symbol: "opticaldisc") { showDiscs = true }
                        ShellOutlineButton(title: "Memory card", symbol: "sdcard") { showCards = true }
                        ShellOutlineButton(title: "Impostazioni di sistema", symbol: "gearshape") { showSystem = true }
                        ShellOutlineButton(title: "Informazioni e licenze", symbol: "info.circle") { showAbout = true }
                    }
                    details
                }
                .padding(20)
                .frame(maxWidth: 560)
                .frame(maxWidth: .infinity)
            }
            .background(ShellTheme.paper.ignoresSafeArea())
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Chiudi") { onClose() }.accessibilityIdentifier("nw.emujiBIOS.close")
                }
            }
            .toolbarBackground(ShellTheme.paper, for: .navigationBar)
            .toolbarColorScheme(.dark, for: .navigationBar)
            .navigationDestination(isPresented: $showDiscs) { ShellEmujiBIOSDiscs(onStart: start) }
            .navigationDestination(isPresented: $showCards) { ShellMemoryCardSettings() }
            .navigationDestination(isPresented: $showSystem) { ShellEmujiBIOSSystem() }
            .navigationDestination(isPresented: $showAbout) { ShellAboutView() }
        }
        .tint(ShellTheme.gold)
        .preferredColorScheme(.dark)
        .accessibilityIdentifier("nw.emujiBIOS")
    }

    private var header: some View {
        VStack(spacing: 8) {
            if let emblem = ShellBrandIntro.emblem {
                Image(uiImage: emblem).resizable().interpolation(.high).scaledToFit().frame(width: 92, height: 92)
                    .accessibilityHidden(true)
            }
            Text("BIOS Emuji").font(ShellTheme.display(32, .bold)).foregroundStyle(ShellTheme.ink)
            Text("Il sistema PlayStation 2 di \(ShellAppName.value)").font(.subheadline).foregroundStyle(ShellTheme.muted)
                .multilineTextAlignment(.center)
        }
        .padding(.top, 8)
    }

    private var details: some View {
        VStack(alignment: .leading, spacing: 14) {
            row("Versione", Text(verbatim: version))
            row("Che cos'è", Text("Scritto da zero per \(ShellAppName.value): non contiene codice né file del BIOS della console. I giochi PS2 partono anche senza il BIOS della tua console."))
            row("Regione", Text("Si adatta a ogni disco: Giappone, USA, Europa, Asia."))
            row("Non ancora disponibili", Text("Dischi audio e DVD video."))
            if state.biosAvailable {
                row("BIOS della console", Text("Importato. Con il BIOS Emuji attivo i giochi non lo usano; il suo menu si apre da Console › Avvia il BIOS della console."))
            }
            row("Licenza", Text(verbatim: "GPL-3.0-or-later"))
        }
        .padding(18)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(RoundedRectangle(cornerRadius: 18, style: .continuous).fill(ShellTheme.panel))
        .overlay(RoundedRectangle(cornerRadius: 18, style: .continuous).strokeBorder(ShellTheme.rim, lineWidth: 1))
    }

    private func row(_ title: LocalizedStringKey, _ value: Text) -> some View {
        VStack(alignment: .leading, spacing: 3) {
            Text(title).font(.footnote.weight(.semibold)).foregroundStyle(ShellTheme.gold)
            value.font(.callout).foregroundStyle(ShellTheme.ink).fixedSize(horizontal: false, vertical: true)
        }
    }

    private func start(_ game: NWPlayerGame) {
        ShellLibraryMemory.played(game.id)
        onClose()
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.4) { state.boot(iso: game.relativePath) }
    }
}

struct ShellEmujiBIOSDiscs: View {
    let onStart: (NWPlayerGame) -> Void
    @State private var games: [NWPlayerGame] = []
    var body: some View {
        ShellForm {
            Section {
                if games.isEmpty { Text("Nessun gioco PS2 nella libreria: aggiungilo dalla scheda Libreria.").foregroundStyle(.secondary) }
                ForEach(games, id: \.id) { game in
                    Button { onStart(game) } label: {
                        HStack(spacing: 12) {
                            ShellCover(system: game.system, title: game.title).frame(width: 40, height: 40)
                            Text(verbatim: game.title).foregroundStyle(.primary)
                            Spacer()
                            Image(systemName: "play.fill").foregroundStyle(ShellPage.accent)
                        }
                    }
                }
            } footer: { ShellFootnote("Il gioco parte con il BIOS Emuji.") }
        }
        .navigationTitle("Avvia un disco")
        .onAppear {
            games = NWPlayerLibrary.games().filter { $0.system == .ps2 }
                .sorted { $0.title.localizedStandardCompare($1.title) == .orderedAscending }
        }
    }
}

struct ShellEmujiBIOSSystem: View {
    var body: some View {
        ShellForm {
            Section {
                ShellPicker("Lingua", selection: ShellINI.int("EmuCore", "NWEmujiLanguage", -1)) {
                    Text("Automatica (dal disco)").tag(-1)
                    Text(verbatim: "日本語").tag(0)
                    Text(verbatim: "English").tag(1)
                    Text(verbatim: "Français").tag(2)
                    Text(verbatim: "Español").tag(3)
                    Text(verbatim: "Deutsch").tag(4)
                    Text(verbatim: "Italiano").tag(5)
                    Text(verbatim: "Nederlands").tag(6)
                    Text(verbatim: "Português").tag(7)
                }
                .accessibilityIdentifier("nw.emujiBIOS.language")
                ShellPicker("Formato dello schermo", selection: ShellINI.int("EmuCore", "NWEmujiScreen", 0)) {
                    Text(verbatim: "4:3").tag(0)
                    Text("Schermo intero").tag(1)
                    Text(verbatim: "16:9").tag(2)
                }
                .accessibilityIdentifier("nw.emujiBIOS.screen")
            } footer: { ShellFootnote("Valgono per i giochi avviati con il BIOS Emuji, dal prossimo avvio. Automatica: giapponese per i dischi giapponesi, inglese per gli altri. Molti giochi hanno una sola lingua e ignorano questa scelta; il formato dice ai giochi che lo supportano come disegnare l'immagine.") }
            Section {
                TimelineView(.everyMinute) { context in
                    ShellInfoRow("Orologio") { Text(context.date, format: .dateTime.day().month().year().hour().minute()) }
                }
            } footer: { ShellFootnote("L'orologio della console segue quello dell'iPhone.") }
        }
        .navigationTitle("Impostazioni di sistema")
    }
}
