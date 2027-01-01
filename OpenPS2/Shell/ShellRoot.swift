// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI

struct ShellRootView: View {
    @State private var state = ShellState.shared
    @Environment(\.scenePhase) private var scenePhase
    @State private var devControls = false
    @State private var devGraphics = false
    @State private var devSettingsPage: String?
#if NW_TOOLS_DEV_IMPORT
    @State private var cycleSheets = ShellCycleDev.sheets
#endif
    @ViewBuilder private var shellContent: some View {
        let playing = state.screen == .playing
        if playing || state.retiring {
            ShellGameView().allowsHitTesting(playing).accessibilityHidden(!playing)
        }
        if !playing {
            if state.retiring { ShellTheme.paper.ignoresSafeArea() }
            ShellLibraryView()
        }
    }
    @State private var messageHeld = false
    private func settleMessage() {
        guard !messageHeld else { return }
        messageHeld = true
        Task {
            try? await Task.sleep(for: .seconds(0.6))
            if ShellSessionCenter.shared.hosted != nil {
                if let text = state.message { state.message = nil; state.notify(text) }
            } else {
                try? await Task.sleep(for: .seconds(0.6))
            }
            messageHeld = false
        }
    }

    var body: some View {
        ZStack {
#if NW_TOOLS_DEV_IMPORT
            if let index = ProcessInfo.processInfo.arguments.firstIndex(of: "--nw-pad-preview"),
               index + 1 < ProcessInfo.processInfo.arguments.count,
               let console = ShellConsole.parse(ProcessInfo.processInfo.arguments[index + 1]) {
                ShellConsolePreview(console: console)
            } else if let index = ProcessInfo.processInfo.arguments.firstIndex(of: "--nw-pause-preview"),
                      index + 1 < ProcessInfo.processInfo.arguments.count,
                      let console = ShellConsole.parse(ProcessInfo.processInfo.arguments[index + 1]) {
                ShellPausePreview(console: console)
            } else {
                shellContent
            }
#else
            shellContent
#endif
            if state.screen != .playing {
                VStack { Spacer(); ShellCompressBanner() }
            }
        }
        .shellCompressConfirmation()
        .shellBulkDialogs()
        .modifier(ShellStopQuestion())
        .onAppear {
            ShellTheme.applyControlAppearance()
            ShellKeyboardPad.shared.start()
            ShellTurbo.start()
            ShellPlayClock.shared.start()
#if NW_UNIFIED_COLLECTION
            let games = NWAdditionalLibrary.games().filter { $0.system == .n3ds }.map(\.url)
            DispatchQueue.global(qos: .utility).async { ShellCompress.recoverStates(of: games, library: games) }
#endif
            ShellRumbleOptions.settleEarlierDefaults()
            ShellBackupChoice.apply()
            ShellThermal.start()
            ShellUpscaleGovernor.start()
            ShellDiagnostics.start()
            ShellCompress.recoverAtLaunch()
#if NW_EMUJI_RETRO
            NWRetroCompress.recoverAtLaunch()
#endif
            ShellDemos.installAtFirstLaunch()
            if NWStorageMigration.reorganized {
                NWStorageMigration.reorganized = false
                state.notify("Le cartelle dell'app sono state riordinate: nell'app File trovi Games, BIOS, Cheats, Mods, Saves, States e Import, ciascuna con una cartella per console.")
            }
#if NW_DONATIONS
            ShellSupport.listenForTransactions()
#endif
#if NW_SIDELOAD_JIT
            NWSideloadJIT.launch()
            if let notice = ShellMemoryCaps.launchNotice() { state.message = notice }
#if NW_TOOLS_DEV_IMPORT
            if ProcessInfo.processInfo.arguments.contains("--nw-jit") { NWSideloadJIT.request() }
#endif
#endif
#if NW_TOOLS_DEV_IMPORT
            ShellPSPSession.devBootIfRequested()
            ShellVitaDev.start()
            ShellCompressDev.startIfRequested()
            ShellCycleDev.start()
            ShellDiagnosticsDev.start()
#if NW_DOLPHIN
            ShellGCDev.start()
#endif
#endif
        }
        .alert(ShellAppName.value, isPresented: Binding(get: { state.message != nil && !messageHeld && ShellSessionCenter.shared.hosted == nil }, set: { if !$0 { state.message = nil } })) {
            Button("OK") { state.message = nil }
        } message: { Text(LocalizedStringKey(state.message ?? "")) }
        .onChange(of: state.message) { _, message in if message != nil, ShellSessionCenter.shared.hosted != nil { settleMessage() } }
        .onChange(of: state.screen, initial: true) { _, screen in
            ShellAmbient.shared.set("ps2", active: screen == .playing)
            if screen == .playing { ShellLiveText.shared.wake() }
        }
        .onChange(of: scenePhase, initial: true) { _, phase in ShellAmbient.shared.setForeground(phase == .active) }
#if NW_TOOLS_DEV_IMPORT
        .sheet(isPresented: $devControls) { NavigationStack { ShellControlsSettings() }.preferredColorScheme(.dark) }
        .sheet(isPresented: $cycleSheets.pspSettings) { NavigationStack { ShellPSPSettings().shellCloseButton() }.preferredColorScheme(.dark) }
        .fullScreenCover(isPresented: $devGraphics) { NavigationStack { ShellGraphicsSettings(iso: nil) } }
        .fullScreenCover(isPresented: Binding(get: { devSettingsPage != nil }, set: { if !$0 { devSettingsPage = nil } })) {
            NavigationStack { ShellDevSettingsPage(page: devSettingsPage ?? "") }
                .preferredColorScheme(.dark)
        }
        .task {
            ARMSX2Bridge.allowPINEInDevelopment()
            let arguments = ProcessInfo.processInfo.arguments
            if let index = arguments.firstIndex(of: "--nw-boot"), index + 1 < arguments.count { state.boot(iso: arguments[index + 1]) }
            if let index = arguments.firstIndex(of: "--nw-study-script"), index + 1 < arguments.count {
                let steps = arguments[index + 1]
                Task { @MainActor in
                    let start = ContinuousClock.now
                    for step in steps.split(separator: ";") {
                        let parts = step.split(separator: "@")
                        guard parts.count == 2, let seconds = Double(parts[1]) else { continue }
                        try? await Task.sleep(until: start + .seconds(seconds), clock: .continuous)
                        let action = parts[0]
                        if action == "study" { if let hosted = ShellSessionCenter.shared.hosted { hosted.study() } else { ShellGameActions.study() } }
                        else if action == "close" { ShellStudy.devClose() }
                        else if action == "reload" { ShellStudy.devReload() }
                        else if action.hasPrefix("cv") { ShellStudy.devConventions(String(action)) }
                        else if action.hasPrefix("tap:") {
                            let xy = action.dropFirst(4).split(separator: ",").compactMap { Double($0) }
                            if xy.count == 2 { ShellStudy.devTap(CGPoint(x: xy[0], y: xy[1])) }
                        }
                        NSLog("NWStudyScript %@", String(action))
                    }
                }
            }
            if arguments.contains("--nw-portrait"),
               let scene = UIApplication.shared.connectedScenes.first(where: { $0.session.role == .windowApplication }) as? UIWindowScene {
                scene.requestGeometryUpdate(.iOS(interfaceOrientations: .portrait))
            }
            if arguments.contains("--nw-controls") { devControls = true }
            if let index = arguments.firstIndex(of: "--nw-opening-preview"), index + 1 < arguments.count,
               let style = ShellOpeningStyle(rawValue: arguments[index + 1]) {
                try? await Task.sleep(for: .seconds(1.5))
                ShellOpeningPreview.present(style: style)
            }
            if arguments.contains("--nw-graphics") { devGraphics = true }
            if let index = arguments.firstIndex(of: "--nw-settings-page"), index + 1 < arguments.count { devSettingsPage = arguments[index + 1] }
            if arguments.contains("--nw-transfer-send"), let places = NWTransfer.Places.current {
                let transfer = NWTransfer(places)
                if let i = arguments.firstIndex(of: "--nw-transfer-stop-after"), i + 1 < arguments.count { transfer.stopAfter = Int(arguments[i + 1]) }
                let preferences = NWTransfer.exportedPreferences(bundle: places.bundle)
                do {
                    let journal = try transfer.send(to: NWTransfer.storeBundle, keep: ShellTransfer.stays, preferences: preferences)
                    NSLog("NWTransferSent %ld items, %ld kept", journal.items.count, journal.kept.count)
                } catch {
                    NSLog("NWTransferSent failed: %@", String(describing: error))
                }
            }
            if let index = arguments.firstIndex(of: "--nw-graphics-set"), index + 2 < arguments.count {
                try? await Task.sleep(for: .seconds(4))
                ShellINI.int("EmuCore/GS", "TVShader", 0).wrappedValue = Int(arguments[index + 1]) ?? 0
                ShellINI.bool("EmuCore/GS", "ShadeBoost", false).wrappedValue = arguments[index + 2] == "1"
            }
            if arguments.contains("--nw-landscape") || arguments.contains("--nw-landscape-left"),
               let scene = UIApplication.shared.connectedScenes.first(where: { $0.session.role == .windowApplication }) as? UIWindowScene {
                scene.requestGeometryUpdate(.iOS(interfaceOrientations: arguments.contains("--nw-landscape-left") ? .landscapeLeft : .landscapeRight))
            }
            if let index = arguments.firstIndex(of: "--nw-study-at"), index + 1 < arguments.count, let seconds = Double(arguments[index + 1]) {
                try? await Task.sleep(for: .seconds(seconds))
                ShellGameActions.study()
            }
            if arguments.contains("--nw-account") {
                try? await Task.sleep(for: .seconds(3))
                if let host = UIApplication.shared.shellTopController { ShellStudy.openAccount(from: host) }
            }
            if let index = arguments.firstIndex(of: "--nw-signin"), index + 1 < arguments.count {
                try? await Task.sleep(for: .seconds(10))
                ShellStudy.devSignIn(provider: arguments[index + 1])
            }
            if arguments.contains("--nw-arrange") {
                try? await Task.sleep(for: .seconds(25))
                state.editingPad = true
                state.setPaused(true)
            }
            if arguments.contains("--nw-notice") {
                try? await Task.sleep(for: .seconds(3))
                state.notify("BIOS importato.")
                try? await Task.sleep(for: .seconds(3))
                state.notify("BIOS eliminato.")
            }
            if arguments.contains("--nw-pause") {
                try? await Task.sleep(for: .seconds(25))
                state.pauseMenuVisible = true
            }
            if let index = arguments.firstIndex(of: "--nw-quit-at"), index + 1 < arguments.count, let seconds = Double(arguments[index + 1]) {
                try? await Task.sleep(for: .seconds(seconds))
                ShellState.shared.stop()
            }
        }
#endif
    }
}

#if NW_TOOLS_DEV_IMPORT
struct ShellDevSettingsPage: View {
    let page: String
    static func scrollIfRequested() {
        let arguments = ProcessInfo.processInfo.arguments
        guard let index = arguments.firstIndex(of: "--nw-settings-scroll"), index + 1 < arguments.count,
              let fraction = Double(arguments[index + 1]) else { return }
        for delay in [2.0, 3.0, 4.0] { DispatchQueue.main.asyncAfter(deadline: .now() + delay) {
            func scrollViews(_ view: UIView) -> [UIScrollView] { (view as? UIScrollView).map { [$0] } ?? [] + view.subviews.flatMap(scrollViews) }
            guard let top = UIApplication.shared.shellTopController?.view,
                  let list = scrollViews(top).max(by: { $0.contentSize.height < $1.contentSize.height }) else { return }
            let maximum = max(0, list.contentSize.height + list.adjustedContentInset.bottom - list.bounds.height)
            list.setContentOffset(CGPoint(x: 0, y: -list.adjustedContentInset.top + (maximum + list.adjustedContentInset.top) * fraction), animated: false)
        } }
    }
    var body: some View {
        content.onAppear { Self.scrollIfRequested(); Self.setIfRequested() }
    }
    static func setIfRequested() {
        let arguments = ProcessInfo.processInfo.arguments
        guard let index = arguments.firstIndex(of: "--nw-settings-set"), index + 1 < arguments.count else { return }
        DispatchQueue.main.asyncAfter(deadline: .now() + 1.5) {
            for item in arguments[index + 1].split(separator: ",").map(String.init) {
                guard let colon = item.firstIndex(of: ":"), let equal = item.lastIndex(of: "=") else { continue }
                let kind = String(item[..<colon]), target = String(item[item.index(after: colon)..<equal]), value = String(item[item.index(after: equal)...])
                let parts = target.split(separator: ":").map(String.init)
                switch kind {
                case "ps2i" where parts.count == 2: ShellINI.int(parts[0], parts[1], 0).wrappedValue = Int(value) ?? 0
                case "ps2b" where parts.count == 2: ShellINI.bool(parts[0], parts[1], false).wrappedValue = value == "1"
                case "ps2s" where parts.count == 2: ShellINI.string(parts[0], parts[1], "").wrappedValue = value
                case "psp": _ = NWPSPConfigSetForScope(target, NSNumber(value: Double(value) ?? 0), true)
                case "pspname": _ = NWPSPConfigSetNicknameForScope(value, true)
                case "vita":
                    var error: NSString?
                    if NWVitaPlayHost.shared().prepare(&error), let host = NWVitaPlayHost.shared().handle, let number = UInt32(target) {
                        var message = [CChar](repeating: 0, count: 256)
                        _ = NWOfficialConfigSet(host, "", NWOfficialConfigKey(rawValue: number), Double(value) ?? 0, &message, message.count)
                    }
                case "ps2restore": ShellPS2Advanced.restoreRecommended(iso: nil)
                case "del": UserDefaults.standard.removeObject(forKey: target)
                case "int": UserDefaults.standard.set(Int(value) ?? 0, forKey: target)
                case "str": UserDefaults.standard.set(value, forKey: target)
                default: break
                }
            }
            NSLog("NWSettingsSet done")
        }
    }
    @ViewBuilder private var content: some View {
        switch page {
        case "general": ShellSettingsView()
        case "controls": ShellControlsSettings()
        case "fastforward": ShellFastForwardSettings()
        case "keyboard": ShellKeyboardSettings()
        case let game where game.hasPrefix("ps2-game:"): ShellSystemSettings(iso: String(game.dropFirst(9)))
        case let game where game.hasPrefix("cover:"):
            if let item = ShellLoungeCatalog.rows(discs: NWPlayerLibrary.games(), favorites: []).flatMap(\.items).first(where: { $0.id == String(game.dropFirst(6)) }) {
                ShellCoverSheet(item: item)
            }
        case let pad where pad.hasPrefix("pad:"): ShellConsoleControllerSettings(console: ShellConsole.parse(String(pad.dropFirst(4))) ?? .psp)
        case "ps2": ShellPS2SettingsHub()
        case "ps2-graphics": ShellGraphicsSettings(iso: nil)
        case "ps2-audio": ShellAudioSettings()
        case "ps2-system": ShellSystemSettings(iso: nil)
        case "ps2-advanced": ShellPS2AdvancedSettings(iso: nil)
        case "ps2-bios": ShellBIOSSettings()
        case "emuji-bios": ShellEmujiBIOSView(onClose: {})
        case "emuji-bios-system": ShellEmujiBIOSSystem()
        case "emuji-bios-discs": ShellEmujiBIOSDiscs(onStart: { _ in })
#if NW_DONATIONS
        case "support": ShellForm { ShellSupportSection() }.navigationTitle("Impostazioni")
        case "help": ShellForm { ShellHelpSection() }.navigationTitle("Impostazioni")
#endif
#if NW_SIDELOAD_JIT
        case "jit": ShellJITMemoryView()
#endif
        case "psp": ShellPSPSettings()
        case "vita": ShellVitaSettingsView(titleID: "").navigationTitle("PS Vita")
        case "about": ShellAboutView()
        case "transfer": ShellTransferView()
        case "diagnostics": ShellDiagnosticsView()
        case "saves-export": ShellSaveExportView()
        case "saves-import": ShellSaveImportView()
        case "saves-scans": ShellScanHistoryView()
        case "saves-scans-first":
            let key = ShellSaves.shared.scans.keys().first ?? ""
            ShellScanGameView(key: key, title: (ShellSaves.shared.scans.meta(key)?["title"] as? String) ?? "")
#if NW_DOLPHIN
        case "gc": ShellGCSettingsView()
        case "wii": ShellWiiSettingsView()
#endif
#if NW_UNIFIED_COLLECTION
        case "3ds": ShellN3DSSettingsHub()
#endif
#if NW_EMUJI_RETRO
        case let retro where retro.hasPrefix("retro-") && GameSystem(rawValue: String(retro.dropFirst(6))) != nil:
            let system = GameSystem(rawValue: String(retro.dropFirst(6)))!
            ShellRetroOptionsView(system: system).navigationTitle(system.title)
#endif
        default: ShellSettingsView()
        }
    }
}
#endif
