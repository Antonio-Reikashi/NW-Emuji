// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import GameController
import SwiftUI
import UIKit

enum ShellKeyAction: String, CaseIterable, Identifiable {
    case up, down, left, right, south, east, west, north, l1, r1, l2, r2, start, select, l3, r3
    case stickUp, stickDown, stickLeft, stickRight, cameraUp, cameraDown, cameraLeft, cameraRight, fastForward, pause
    var id: String { rawValue }

    var button: ARMSX2PadButton? {
        switch self {
        case .up: .up; case .down: .down; case .left: .left; case .right: .right
        case .south: .cross; case .east: .circle; case .west: .square; case .north: .triangle
        case .l1: .L1; case .r1: .R1; case .l2: .L2; case .r2: .R2; case .start: .start; case .select: .select; case .l3: .L3; case .r3: .R3
        default: nil
        }
    }

    var defaultKey: Int {
        switch self {
        case .up: 0x52; case .down: 0x51; case .left: 0x50; case .right: 0x4F
        case .south: 0x1D; case .east: 0x1B; case .west: 0x04; case .north: 0x16
        case .l1: 0x14; case .r1: 0x08; case .l2: 0x1E; case .r2: 0x20
        case .start: 0x28; case .select: 0xE1; case .l3: 0x06; case .r3: 0x19
        case .stickUp: 0x0C; case .stickDown: 0x0E; case .stickLeft: 0x0D; case .stickRight: 0x0F
        case .cameraUp: 0x17; case .cameraDown: 0x0A; case .cameraLeft: 0x09; case .cameraRight: 0x0B
        case .fastForward: 0x2B
        case .pause: 0x29
        }
    }

    var secondCross: Int? {
        switch self { case .cameraRight: 100; case .cameraLeft: 101; case .cameraUp: 102; case .cameraDown: 103; default: nil }
    }

    private var wiiNames: (name: String, classic: String?)? {
        switch self {
        case .south: ("A", "b"); case .r2: ("B", "ZR"); case .west: ("1", "y"); case .east: ("2", "a")
        case .l1: ("C", "L"); case .l2: ("Z", "ZL")
        default: nil
        }
    }

    static func actions(for console: ShellConsole) -> [ShellKeyAction] {
        let console = console.optionsConsole
        if console.isWii {
            return [.up, .down, .left, .right, .south, .r2, .west, .east, .select, .l3, .start, .l1, .l2, .north, .r3,
                    .stickUp, .stickDown, .stickLeft, .stickRight, .r1, .cameraUp, .cameraDown, .cameraLeft, .cameraRight, .fastForward, .pause]
        }
        let faces = console.faces.map(\.0)
        var list: [ShellKeyAction] = [.up, .down, .left, .right]
        list += [.south, .east, .west, .north, .l3, .r3].filter { $0.button.map(faces.contains) ?? false }
        if console.shoulders { list += [.l1, .r1] }
        list += [.l2, .r2].filter { shoulderName($0, console) != nil }
        list.append(.start)
        if console.select != nil { list.append(.select) }
        if console.sticks >= 1 { list += [.stickUp, .stickDown, .stickLeft, .stickRight] }
        if console.sticks >= 2 || console.dualPad { list += [.cameraUp, .cameraDown, .cameraLeft, .cameraRight] }
        if [.ps1, .ps2, .x360, .xbox, .nx, .wiiu].contains(console) { list += [.l3, .r3].filter { !list.contains($0) } }
        if console != .nx, console != .xbox { list.append(.fastForward) }
        list.append(.pause)
        return list
    }

    private static func shoulderName(_ action: ShellKeyAction, _ console: ShellConsole) -> String? {
        let names: [String]
        switch console {
        case .x360: names = ["LB", "RB", "LT", "RT"]
        case .xbox: names = ["White", "Black", "LT", "RT"]
        case .nx, .wiiu, .n3ds: names = ["L", "R", "ZL", "ZR"]
        case .ps2, .ps1: names = ["L1", "R1", "L2", "R2"]
        case .vita: names = ["L", "R", "", ""]
        case .gc: names = ["L", "R", "", "Z"]
        case .n64: names = ["L", "R", "Z", ""]
        default: names = console.shoulders ? ["L", "R", "", ""] : ["", "", "", ""]
        }
        guard let index = [ShellKeyAction.l1, .r1, .l2, .r2].firstIndex(of: action), !names[index].isEmpty else { return nil }
        return names[index]
    }

    func detail(_ console: ShellConsole) -> String? {
        guard console.isWii else { return nil }
        let classic = ShellConsole.wiiClassic.title
        switch self {
        case .l1, .l2: return "Nunchuk · " + classic + ": " + (wiiNames?.classic ?? "")
        case .north: return classic + ": x"
        case .r1, .cameraUp, .cameraDown, .cameraLeft, .cameraRight: return classic
        case .stickUp, .stickDown, .stickLeft, .stickRight: return "Nunchuk · " + classic
        default: return wiiNames?.classic.map { classic + ": " + $0 }
        }
    }

    func title(_ console: ShellConsole) -> String {
        let console = console.optionsConsole
        if console.isWii {
            if let names = wiiNames { return L("Tasto %@", names.name) }
            switch self {
            case .select: return "−"
            case .l3: return "HOME"
            case .start: return "+"
            case .north: return L("Scuoti")
            case .r3: return L("Ricentra")
            case .r1: return L("Tasto %@", "R")
            default: break
            }
        }
        if console.dualPad {
            switch self {
            case .up: return L("Pad %@ %@", "X", "↑")
            case .down: return L("Pad %@ %@", "X", "↓")
            case .left: return L("Pad %@ %@", "X", "←")
            case .right: return L("Pad %@ %@", "X", "→")
            case .cameraUp: return L("Pad %@ %@", "Y", "↑")
            case .cameraDown: return L("Pad %@ %@", "Y", "↓")
            case .cameraLeft: return L("Pad %@ %@", "Y", "←")
            case .cameraRight: return L("Pad %@ %@", "Y", "→")
            default: break
            }
        }
        switch self {
        case .up: return L("Pad direzionale ↑")
        case .down: return L("Pad direzionale ↓")
        case .left: return L("Pad direzionale ←")
        case .right: return L("Pad direzionale →")
        case .south, .east, .west, .north, .l3, .r3:
            if let button, let face = console.faces.first(where: { $0.0 == button }) { return L("Tasto %@", face.1) }
            return L(self == .l3 ? "Stick sinistro (pressione)" : "Stick destro (pressione)")
        case .l1, .r1, .l2, .r2: return Self.shoulderName(self, console) ?? ""
        case .start: return console.start
        case .select: return console.select ?? "SELECT"
        case .stickUp: return L("Stick sinistro %@", "↑")
        case .stickDown: return L("Stick sinistro %@", "↓")
        case .stickLeft: return L("Stick sinistro %@", "←")
        case .stickRight: return L("Stick sinistro %@", "→")
        case .cameraUp: return L("Stick destro %@", "↑")
        case .cameraDown: return L("Stick destro %@", "↓")
        case .cameraLeft: return L("Stick destro %@", "←")
        case .cameraRight: return L("Stick destro %@", "→")
        case .fastForward: return L("Avanti veloce")
        case .pause: return L("Pausa")
        }
    }
}

enum ShellKeyMap {
    private static func storageKey(_ console: ShellConsole) -> String { "nw.keys." + console.optionsConsole.rawValue }

    static func keys(_ console: ShellConsole) -> [ShellKeyAction: Int] {
        let saved = UserDefaults.standard.dictionary(forKey: storageKey(console)) as? [String: Int] ?? [:]
        var map: [ShellKeyAction: Int] = [:]
        for action in ShellKeyAction.allCases { map[action] = saved[action.rawValue] ?? action.defaultKey }
        if saved[ShellKeyAction.fastForward.rawValue] == nil, saved.values.contains(ShellKeyAction.fastForward.defaultKey) { map[.fastForward] = 0 }
        return map
    }

    static func assign(_ key: Int, to action: ShellKeyAction, console: ShellConsole) {
        var map = keys(console)
        let previous = map[action]
        if let other = map.first(where: { $0.key != action && $0.value == key })?.key { map[other] = previous ?? 0 }
        map[action] = key
        save(map, console)
    }

    static func reset(_ console: ShellConsole) {
        UserDefaults.standard.removeObject(forKey: storageKey(console))
        NotificationCenter.default.post(name: ShellKeyboardPad.mapChanged, object: nil)
    }

    static func isCustomized(_ console: ShellConsole) -> Bool { UserDefaults.standard.object(forKey: storageKey(console)) != nil }

    private static func save(_ map: [ShellKeyAction: Int], _ console: ShellConsole) {
        let changed = map.filter { $0.value != $0.key.defaultKey }
        if changed.isEmpty { UserDefaults.standard.removeObject(forKey: storageKey(console)) }
        else { UserDefaults.standard.set(Dictionary(uniqueKeysWithValues: changed.map { ($0.key.rawValue, $0.value) }), forKey: storageKey(console)) }
        NotificationCenter.default.post(name: ShellKeyboardPad.mapChanged, object: nil)
    }

    static func name(_ key: Int) -> String {
        switch key {
        case 0x04...0x1D: return String(UnicodeScalar(UInt8(key - 0x04) + 65))
        case 0x1E...0x26: return String(key - 0x1D)
        case 0x27: return "0"
        case 0x28: return "↩\u{FE0E}"
        case 0x29: return "esc"
        case 0x2A: return "⌫"
        case 0x2B: return "⇥"
        case 0x2C: return L("Barra spaziatrice")
        case 0x2D: return "-"; case 0x2E: return "="; case 0x2F: return "["; case 0x30: return "]"; case 0x31: return "\\"
        case 0x33: return ";"; case 0x34: return "'"; case 0x35: return "`"; case 0x36: return ","; case 0x37: return "."; case 0x38: return "/"
        case 0x39: return "⇪"
        case 0x3A...0x45: return "F\(key - 0x39)"
        case 0x4A: return "↖"; case 0x4B: return "⇞"; case 0x4C: return "⌦"; case 0x4D: return "↘"; case 0x4E: return "⇟"
        case 0x4F: return "→"; case 0x50: return "←"; case 0x51: return "↓"; case 0x52: return "↑"
        case 0x54: return L("%@ (tastierino)", "/"); case 0x55: return L("%@ (tastierino)", "*")
        case 0x56: return L("%@ (tastierino)", "-"); case 0x57: return L("%@ (tastierino)", "+")
        case 0x58: return L("%@ (tastierino)", "↩\u{FE0E}")
        case 0x59...0x61: return L("%@ (tastierino)", String(key - 0x58))
        case 0x62: return L("%@ (tastierino)", "0"); case 0x63: return L("%@ (tastierino)", ".")
        case 0xE0: return L("%@ sinistro", "⌃"); case 0xE1: return L("%@ sinistro", "⇧")
        case 0xE2: return L("%@ sinistro", "⌥"); case 0xE3: return L("%@ sinistro", "⌘")
        case 0xE4: return L("%@ destro", "⌃"); case 0xE5: return L("%@ destro", "⇧")
        case 0xE6: return L("%@ destro", "⌥"); case 0xE7: return L("%@ destro", "⌘")
        case 0: return "—"
        default: return "#\(key)"
        }
    }
}

@MainActor
final class ShellKeyboardPad {
    static let shared = ShellKeyboardPad()
    nonisolated static let mapChanged = Notification.Name("NWKeyboardMapChanged")
    var capture: ((Int) -> Void)?
    var back: (() -> Bool)?
    private var held: Set<Int> = []
    private let pads = NSHashTable<ShellPadView>.weakObjects()
    private var cache: [ShellConsole: [ShellKeyAction: Int]] = [:]
    private var started = false

    var keyboardConnected: Bool { GCKeyboard.coalesced != nil }

    func start() {
        guard !started else { return }
        started = true
        let center = NotificationCenter.default
        center.addObserver(forName: .GCKeyboardDidConnect, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { ShellKeyboardPad.shared.attach() }
        }
        center.addObserver(forName: Self.mapChanged, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { ShellKeyboardPad.shared.cache.removeAll() }
        }
        center.addObserver(forName: UIApplication.willResignActiveNotification, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { ShellKeyboardPad.shared.releaseAll() }
        }
        attach()
    }

    private func attach() {
        GCKeyboard.coalesced?.keyboardInput?.keyChangedHandler = { _, _, code, pressed in
            let key = code.rawValue
            DispatchQueue.main.async { MainActor.assumeIsolated { ShellKeyboardPad.shared.key(key, pressed: pressed) } }
        }
    }

    func register(_ pad: ShellPadView) { pads.add(pad) }

    private func releaseAll() {
        guard !held.isEmpty else { return }
        held.removeAll()
        ShellFastForward.shared.lift()
        notifyPads()
    }

    private func key(_ code: Int, pressed: Bool) {
        if pressed, let capture { self.capture = nil; capture(code); return }
        if pressed, skipsIntro(code) { return }
        guard pressed ? held.insert(code).inserted : held.remove(code) != nil else { return }
        if pressed, let pad = activePad, keys(pad.console)[.pause] == code, Self.onTop(pad) {
            if let back, back() {} else { togglePause() }
        }
        if let pad = activePad, keys(pad.console)[.fastForward] == code, code != 0 {
            if !pressed { ShellFastForward.shared.lift() }
            else if Self.onTop(pad), let session = ShellSessionCenter.shared.current { ShellFastForward.shared.press(session) }
        }
        notifyPads()
    }

    private func skipsIntro(_ code: Int) -> Bool {
        guard let pad = activePad, Self.onTop(pad) else { return false }
        let map = keys(pad.console)
        guard map[.pause] != code, !(0xE0...0xE7).contains(code) || map.values.contains(code) else { return false }
        return ShellBrandIntroView.takePress()
    }

    private static func onTop(_ pad: ShellPadView) -> Bool {
        var top = pad.window?.rootViewController
        while let next = top?.presentedViewController { top = next }
        guard let view = top?.viewIfLoaded else { return false }
        return pad.isDescendant(of: view)
    }

    private var activePad: ShellPadView? { pads.allObjects.first { $0.window != nil && $0.keyboardInput } }

    private func notifyPads() { for pad in pads.allObjects where pad.window != nil && pad.keyboardInput { pad.keyboardChanged() } }

    private func togglePause() {
        guard let session = ShellSessionCenter.shared.current, !session.editingPad else { return }
        session.pauseMenuVisible.toggle()
    }

    private func keys(_ console: ShellConsole) -> [ShellKeyAction: Int] {
        let owner = console.optionsConsole
        if let map = cache[owner] { return map }
        let map = ShellKeyMap.keys(owner)
        cache[owner] = map
        return map
    }

    private func isHeld(_ key: Int?) -> Bool {
        guard let key else { return false }
        if held.contains(key) { return true }
        switch key {
        case 0xE1: return held.contains(0xE5)
        case 0x28: return held.contains(0x58)
        default: return false
        }
    }

    private func typing(_ console: ShellConsole) -> Bool {
#if NW_EMUJI_RETRO
        guard console.computer, let system = GameSystem(rawValue: console.rawValue) else { return false }
        let game = (ShellSessionCenter.shared.current as? ShellRetroSession)?.game?.id
        return (game.map { NWComputerOptions.current(system, game: $0) } ?? NWComputerOptions.computer(system)).typing != .stick
#else
        return false
#endif
    }

    func typed(_ console: ShellConsole) -> Set<Int> {
        guard typing(console) else { return [] }
        let map = keys(console)
        return held.subtracting([map[.pause] ?? 0, map[.fastForward] ?? 0])
    }

    func state(_ console: ShellConsole) -> (buttons: Set<Int>, left: CGPoint?, right: CGPoint?) {
        guard !held.isEmpty, !typing(console) else { return ([], nil, nil) }
        let map = keys(console)
        var buttons = Set<Int>()
        for action in ShellKeyAction.allCases {
            if let button = action.button, isHeld(map[action]) { buttons.insert(button.rawValue) }
            if console.dualPad, let code = action.secondCross, isHeld(map[action]) { buttons.insert(code) }
        }
        func stick(_ up: ShellKeyAction, _ down: ShellKeyAction, _ left: ShellKeyAction, _ right: ShellKeyAction) -> CGPoint? {
            let x = (isHeld(map[right]) ? 1.0 : 0) - (isHeld(map[left]) ? 1.0 : 0)
            let y = (isHeld(map[down]) ? 1.0 : 0) - (isHeld(map[up]) ? 1.0 : 0)
            guard x != 0 || y != 0 else { return nil }
            let length = hypot(x, y)
            return CGPoint(x: x / length, y: y / length)
        }
        return (buttons, stick(.stickUp, .stickDown, .stickLeft, .stickRight), console.dualPad ? nil : stick(.cameraUp, .cameraDown, .cameraLeft, .cameraRight))
    }
}

struct ShellKeyboardSettings: View {
    var body: some View {
        ShellForm {
            Section {
                ForEach(ShellConsole.included.filter(\.hasPad)) { console in
                    NavigationLink { ShellConsoleKeyboardSettings(console: console) } label: {
                        if console.symbol != nil { ShellConsoleLabel(console) } else { Label(console.title, systemImage: "gamecontroller") }
                    }
                }
            } footer: {
                ShellFootnote("Durante il gioco la tastiera fa da controller. Esc apre e chiude la pausa.")
            }
        }
        .navigationTitle("Tastiera")
    }
}

struct ShellConsoleKeyboardSettings: View {
    let console: ShellConsole
    @State private var capturing: ShellKeyAction?
    @State private var map: [ShellKeyAction: Int] = [:]
    @State private var customized = false
    @State private var connected = ShellKeyboardPad.shared.keyboardConnected

    var body: some View {
        ShellForm {
            Section {
                if !connected { Text("Collega una tastiera per assegnare i tasti.").foregroundStyle(.secondary) }
                ForEach(ShellKeyAction.actions(for: console)) { action in
                    Button { toggle(action) } label: {
                        ShellValueRow {
                            VStack(alignment: .leading, spacing: 2) {
                                Text(verbatim: action.title(console)).foregroundStyle(ShellPage.text)
                                if let detail = action.detail(console) { Text(verbatim: detail).font(.footnote).foregroundStyle(ShellPage.secondary) }
                            }
                        } value: {
                            Text(verbatim: capturing == action ? L("Premi un tasto…") : ShellKeyMap.name(map[action] ?? 0))
                                .foregroundStyle(capturing == action ? ShellPage.accent : ShellPage.secondary)
                                .monospacedDigit()
                        }
                    }
                    .disabled(!connected)
                }
                if customized {
                    Button("Ripristina i tasti predefiniti", role: .destructive) {
                        stop(); ShellKeyMap.reset(console); reload()
                    }
                }
            } header: { Text("Tasti") } footer: {
                ShellFootnote("Tocca una funzione, poi premi il tasto da assegnare. Se il tasto era già usato, le due funzioni si scambiano.")
            }
        }
        .navigationTitle(console.title)
        .onAppear(perform: reload)
        .onDisappear(perform: stop)
        .onReceive(NotificationCenter.default.publisher(for: .GCKeyboardDidConnect)) { _ in connected = true }
        .onReceive(NotificationCenter.default.publisher(for: .GCKeyboardDidDisconnect)) { _ in connected = ShellKeyboardPad.shared.keyboardConnected }
    }

    private func reload() {
        map = ShellKeyMap.keys(console)
        customized = ShellKeyMap.isCustomized(console)
    }

    private func toggle(_ action: ShellKeyAction) {
        if capturing == action { stop(); return }
        capturing = action
        ShellKeyboardPad.shared.capture = { key in
            ShellKeyMap.assign(key, to: action, console: console)
            capturing = nil
            reload()
        }
    }

    private func stop() {
        capturing = nil
        ShellKeyboardPad.shared.capture = nil
    }
}
