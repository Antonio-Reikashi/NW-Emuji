// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI

func SL(_ key: String) -> String { NSLocalizedString(key, tableName: "Sideload", comment: "") }

@MainActor @Observable final class ShellJITStatus {
    static let shared = ShellJITStatus()
    private(set) var phase = NWSideloadJIT.phase
    private(set) var failure = NWSideloadJIT.failure

    private init() {
        NotificationCenter.default.addObserver(forName: .NWSideloadJITChanged, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated {
                let status = ShellJITStatus.shared
                status.phase = NWSideloadJIT.phase
                status.failure = NWSideloadJIT.failure
            }
        }
    }

    var active: Bool { phase == .active }
    var busy: Bool { phase == .waiting || phase == .preparing }
    var canRequest: Bool { !active && !busy && phase != .notDebuggable }

    var value: String { active ? SL("Attivo") : busy ? SL("In preparazione") : SL("Non attivo") }

    var reason: String {
        switch phase {
        case .off: SL("Senza JIT i giochi usano gli interpreti, come nella versione dell'App Store. Per attivarlo servono StikDebug e la Modalità sviluppatore: i passaggi sono nella guida.")
        case .notDebuggable: SL("Questa installazione non consente il debug, quindi il JIT non è disponibile. Reinstalla Emuji con un sideloader che usa il tuo Apple ID.")
        case .waiting: SL("In attesa di StikDebug…")
        case .preparing: SL("Preparazione della memoria per il codice tradotto. Non chiudere l'app.")
        case .active: SL("Attivo fino alla chiusura dell'app. Lo usano i giochi avviati da ora: se un gioco è già aperto, chiudilo e riavvialo.")
        case .heldAfterCrash: SL("L'ultima attivazione si è interrotta, quindi Emuji non riprova da sola. Tocca «Attiva il JIT» per riprovare.")
        case .failed:
            switch failure {
            case "no-tool": SL("StikDebug non è installato o non si è aperto.")
            case "timeout": SL("StikDebug non ha risposto. Controlla che la VPN locale sia attiva e riprova.")
            case "no-debugger", "prepare-refused": SL("StikDebug non ha preparato la memoria. Aggiornalo e riprova.")
            default: SL("La memoria per il JIT non è utilizzabile su questo dispositivo: i giochi usano gli interpreti.")
            }
        @unknown default: ""
        }
    }
}

struct ShellMemoryCaps {
    let increasedLimit: Bool
    let extendedAddresses: Bool
    let limitBytes: UInt64

    static let current: ShellMemoryCaps = {
        let memory = NWSideloadJIT.memory()
        return ShellMemoryCaps(increasedLimit: memory["increasedMemoryLimit"]?.boolValue ?? false,
                               extendedAddresses: memory["extendedVirtualAddressing"]?.boolValue ?? false,
                               limitBytes: memory["memoryLimitBytes"]?.uint64Value ?? 0)
    }()

    static let demanding: [ShellConsole] = [.vita, .nx, .x360, .wiiu]
    static let recompiled: [ShellConsole] = [.ps2, .psp, .vita, .n3ds, .gc, .wii, .wiiu, .nx, .x360]

    func missing(for console: ShellConsole) -> [String] {
        guard Self.demanding.contains(console) else { return [] }
        var list: [String] = []
        if !increasedLimit { list.append(SL("limite di memoria")) }
        if !extendedAddresses { list.append(SL("spazio di indirizzi")) }
        return list
    }

    static func launchNotice() -> String? {
        let caps = current
        let missing = caps.missing(for: .vita)
        let shown = "\(caps.increasedLimit ? 1 : 0)\(caps.extendedAddresses ? 1 : 0)"
        let defaults = UserDefaults.standard
        guard !missing.isEmpty, defaults.string(forKey: "nw.sideload.memoryNotice") != shown else { return nil }
        defaults.set(shown, forKey: "nw.sideload.memoryNotice")
        let consoles = ListFormatter.localizedString(byJoining: demanding.map(\.title))
        return String(format: SL("Permessi di memoria mancanti: %1$@.\n\n%2$@ potrebbero non avviarsi o chiudersi durante il gioco. Le altre console funzionano normalmente. I dettagli sono in Impostazioni › JIT e memoria."),
                      ListFormatter.localizedString(byJoining: missing), consoles)
    }
}

struct ShellJITMemoryView: View {
    private let status = ShellJITStatus.shared
    private let caps = ShellMemoryCaps.current

    var body: some View {
        ShellForm {
            Section {
                HStack {
                    Label(SL("JIT"), systemImage: "bolt")
                    Spacer()
                    if status.busy { ProgressView().padding(.trailing, 6) }
                    Text(verbatim: status.value)
                        .foregroundStyle(status.active ? ShellPage.positive : ShellPage.secondary)
                }
                .accessibilityElement(children: .combine)
                .accessibilityIdentifier("nw.jit.state")
                if status.canRequest {
                    Button { NWSideloadJIT.request() } label: {
                        Label(SL("Attiva il JIT"), systemImage: "bolt.fill").foregroundStyle(ShellPage.accent)
                    }
                    .accessibilityIdentifier("nw.jit.request")
                }
            } footer: {
                Text(verbatim: status.reason).shellFootnote()
            }
            Section {
                ForEach(ShellMemoryCaps.recompiled, id: \.self) { ShellConsoleLabel($0) }
            } header: { Text(verbatim: SL("Console con JIT")) } footer: {
                Text(verbatim: SL("Quando il JIT è attivo lo usano queste console. Le altre console e i computer usano sempre gli interpreti.")).shellFootnote()
            }
            Section {
                permission(SL("Limite di memoria più alto"), symbol: "memorychip", granted: caps.increasedLimit)
                permission(SL("Spazio di indirizzi esteso"), symbol: "square.stack.3d.up", granted: caps.extendedAddresses)
                if caps.limitBytes > 0 {
                    HStack {
                        Label(SL("Memoria disponibile per l'app"), systemImage: "gauge.with.dots.needle.50percent")
                        Spacer()
                        Text(verbatim: ByteCountFormatter.string(fromByteCount: Int64(caps.limitBytes), countStyle: .memory))
                            .foregroundStyle(ShellPage.secondary).monospacedDigit()
                    }
                }
            } header: { Text(verbatim: SL("Memoria")) } footer: {
                Text(verbatim: SL("Questi permessi dipendono da come è stata installata l'app: un account sviluppatore a pagamento può concederli entrambi, un Apple ID gratuito di solito no.")).shellFootnote()
            }
            Section {
                ForEach(ShellMemoryCaps.demanding, id: \.self) { console in
                    let missing = caps.missing(for: console)
                    HStack {
                        ShellConsoleLabel(console)
                        Spacer()
                        Text(verbatim: missing.isEmpty ? SL("Pronta") : String(format: SL("Manca: %@"), ListFormatter.localizedString(byJoining: missing)))
                            .foregroundStyle(missing.isEmpty ? ShellPage.positive : ShellPage.warning)
                            .multilineTextAlignment(.trailing)
                    }
                    .accessibilityElement(children: .combine)
                }
            } header: { Text(verbatim: SL("Console che richiedono più memoria")) } footer: {
                Text(verbatim: SL("Se manca un permesso, queste console potrebbero non avviarsi o chiudersi durante il gioco. Le altre funzionano normalmente.")).shellFootnote()
            }
        }
        .navigationTitle(Text(verbatim: SL("JIT e memoria")))
    }

    private func permission(_ title: String, symbol: String, granted: Bool) -> some View {
        HStack {
            Label(title, systemImage: symbol)
            Spacer()
            Text(verbatim: granted ? SL("Concesso") : SL("Non concesso"))
                .foregroundStyle(granted ? ShellPage.positive : ShellPage.warning)
        }
        .accessibilityElement(children: .combine)
    }
}

struct ShellJITSettingsSection: View {
    private let status = ShellJITStatus.shared
    var body: some View {
        Section {
            NavigationLink { ShellJITMemoryView() } label: {
                HStack {
                    Label(SL("JIT e memoria"), systemImage: "bolt")
                    Spacer()
                    Text(verbatim: status.value).foregroundStyle(status.active ? ShellPage.positive : ShellPage.secondary)
                }
            }
            .accessibilityIdentifier("nw.settings.jit")
        }
    }
}

struct ShellKofiRow: View {
    static let url = URL(string: "https://ko-fi.com/nihongowayfinder")!
    var body: some View {
        Link(destination: Self.url) {
            Label {
                VStack(alignment: .leading, spacing: 2) {
                    Text(verbatim: SL("Sostieni il progetto")).foregroundStyle(ShellPage.text)
                    Text(verbatim: SL("Donazione facoltativa su Ko-fi: non sblocca nulla."))
                        .font(.footnote).foregroundStyle(ShellPage.secondary)
                }
            } icon: { Image(systemName: "heart") }
        }
        .accessibilityIdentifier("nw.settings.kofi")
    }
}

struct ShellJITPauseLine: View {
    let console: ShellConsole
    var body: some View {
        if Self.inUse(console) {
            Label { Text(verbatim: SL("JIT")) } icon: { Image(systemName: "bolt.fill") }
                .font(.system(size: 11, weight: .semibold))
                .foregroundStyle(ShellTheme.mint)
                .accessibilityIdentifier("nw.pause.jit")
        }
    }

    static func inUse(_ console: ShellConsole) -> Bool {
        switch console {
        case .ps2:
            let snapshot: [String: Any] = NWJITStatusSnapshot() ?? [:]
            return (snapshot["codeMemoryReady"] as? Bool ?? false) && !(snapshot["forcedInterpreter"] as? Bool ?? true)
        case .psp: return NWPSPUsesJIT()
        case .n3ds: return NW3DSUsesJIT()
        case .vita: return NWVitaUsesJIT()
        case .nx: return nxc_uses_jit() == 1
        case .wiiu: return wiiuc_uses_jit() == 1
        case .x360: return x360c_uses_jit() == 1
        case .gc, .wii: return nwd_uses_jit() == 1
        default: return false
        }
    }
}
