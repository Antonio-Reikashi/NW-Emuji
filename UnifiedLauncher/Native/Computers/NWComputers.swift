// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EMUJI_RETRO
import CoreGraphics
import Foundation

struct NWComputerKeyInfo: Identifiable, Equatable, Sendable {
    let id: String
    let label: String
    let shifted: String?
    let row: Int
    let width: Int
    let sticky: Bool
}

struct NWComputerModelInfo: Identifiable, Equatable, Sendable {
    let id: String
    let title: String
}

enum NWComputers {
    static func available(_ system: GameSystem) -> Bool { NWComputerAvailable(system.rawValue) }
    static var present: [GameSystem] { GameSystem.computers.filter(available) }
    static func takes(_ system: GameSystem, _ ext: String) -> Bool { ext.lowercased() == "m3u" ? available(system) : NWComputerTakes(system.rawValue, ext.lowercased()) }

    static func keys(_ system: GameSystem) -> [NWComputerKeyInfo] {
        var out: [NWComputerKeyInfo] = [], key = NWComputerKeyEntry()
        while NWComputerKeyAt(system.rawValue, UInt32(out.count), &key), let id = key.id, let label = key.label {
            out.append(NWComputerKeyInfo(id: String(cString: id), label: String(cString: label), shifted: key.shifted.map { String(cString: $0) },
                                         row: Int(key.row), width: max(1, Int(key.width4)), sticky: key.sticky))
        }
        return out
    }

    static func models(_ system: GameSystem) -> [NWComputerModelInfo] {
        var out: [NWComputerModelInfo] = [], id: UnsafePointer<CChar>?, title: UnsafePointer<CChar>?
        while NWComputerModelAt(system.rawValue, UInt32(out.count), &id, &title), let id, let title {
            out.append(NWComputerModelInfo(id: String(cString: id), title: String(cString: title)))
        }
        return out
    }

    static func lastError(_ system: GameSystem) -> String { String(cString: NWComputerLastError(system.rawValue)) }

    static let tapes: Set<String> = ["tap", "cdt", "tzx"]
    static func broadcasts(_ system: GameSystem) -> Bool { system == .c64 || system == .amiga }
    static func hasMouse(_ system: GameSystem) -> Bool { system == .amiga }
}

struct NWComputerOptions: Codable, Equatable {
    enum Stick: String, Codable, CaseIterable { case native, sinclair1, sinclair2, cursor, qaop, arrows }
    enum Typing: String, Codable, CaseIterable { case mixed, keys, stick }
    var model = ""
    var ntsc = false
    var fastLoad = true
    var port = 1
    var stick: Stick = .native
    var pad: [String: String] = [:]
    var typing: Typing = .mixed
    var pointer = 1.0

    init() {}

    init(_ system: GameSystem) {
        port = Self.ports(system).contains(1) && system != .cpc ? 1 : 0
    }

    init(from decoder: Decoder) throws {
        let box = try decoder.container(keyedBy: CodingKeys.self)
        func read<Value: Decodable>(_ key: CodingKeys, _ value: Value) -> Value { (try? box.decodeIfPresent(Value.self, forKey: key)) ?? value }
        model = read(.model, model)
        ntsc = read(.ntsc, ntsc)
        fastLoad = read(.fastLoad, fastLoad)
        port = min(1, max(0, read(.port, port)))
        stick = read(.stick, stick)
        pad = read(.pad, pad)
        typing = read(.typing, typing)
        pointer = min(3, max(0.3, read(.pointer, pointer)))
    }

    static func ports(_ system: GameSystem) -> [Int] { system == .zx ? [0] : [0, 1] }
    static func sticks(_ system: GameSystem) -> [Stick] {
        switch system {
        case .zx: [.native, .sinclair1, .sinclair2, .cursor, .qaop]
        case .cpc: [.native, .arrows, .qaop]
        default: [.native, .arrows]
        }
    }

    private static func key(_ system: GameSystem) -> String { "nw.computer." + system.rawValue }
    private static func key(game: String) -> String { "nw.computer.game." + game }
    private static func stored(_ key: String) -> NWComputerOptions? {
        guard let value = UserDefaults.standard.dictionary(forKey: key), JSONSerialization.isValidJSONObject(value),
              let data = try? JSONSerialization.data(withJSONObject: value) else { return nil }
        return try? JSONDecoder().decode(NWComputerOptions.self, from: data)
    }
    private static func store(_ options: NWComputerOptions?, _ key: String) {
        guard let options else { UserDefaults.standard.removeObject(forKey: key); return }
        guard let data = try? JSONEncoder().encode(options), let group = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return }
        UserDefaults.standard.set(group, forKey: key)
    }

    static func computer(_ system: GameSystem) -> NWComputerOptions { (stored(key(system)) ?? NWComputerOptions(system)).fitting(system) }
    static func setComputer(_ options: NWComputerOptions, _ system: GameSystem) {
        store(options, key(system))
        NotificationCenter.default.post(name: changed, object: nil)
    }
    static func game(_ id: String) -> NWComputerOptions? { stored(key(game: id)) }
    static func setGame(_ options: NWComputerOptions?, _ id: String) {
        store(options, key(game: id))
        NotificationCenter.default.post(name: changed, object: nil)
    }
    static func current(_ system: GameSystem, game id: String) -> NWComputerOptions { (game(id) ?? computer(system)).fitting(system) }
    static let changed = Notification.Name("NWComputerOptionsChanged")

    func fitting(_ system: GameSystem) -> NWComputerOptions {
        var out = self
        if !Self.ports(system).contains(port) { out.port = Self.ports(system)[0] }
        if !Self.sticks(system).contains(stick) { out.stick = .native }
        return out
    }

    func restarts(_ other: NWComputerOptions) -> Bool { model != other.model || ntsc != other.ntsc || fastLoad != other.fastLoad }
}

enum NWComputerSlot: String, CaseIterable, Identifiable {
    case a, b, x, y, l, r, select, start
    var id: String { rawValue }
    var bit: UInt16 {
        switch self { case .a: 16; case .b: 32; case .select: 64; case .start: 128; case .l: 256; case .r: 512; case .x: 1024; case .y: 2048 }
    }

    static func standard(_ system: GameSystem) -> [NWComputerSlot: String] {
        switch system {
        case .amiga: [.a: "fire1", .b: "fire2", .x: "up", .y: "key:space", .l: "mouse1", .r: "mouse2", .select: "key:esc", .start: "key:return"]
        case .cpc: [.a: "fire1", .b: "fire2", .x: "up", .y: "key:space", .l: "key:1", .r: "key:2", .select: "key:esc", .start: "key:return"]
        case .zx: [.a: "fire1", .b: "key:space", .x: "up", .y: "key:return", .l: "key:1", .r: "key:2", .select: "key:0", .start: "key:return"]
        default: [.a: "fire1", .b: "key:space", .x: "up", .y: "key:return", .l: "key:f1", .r: "key:f7", .select: "key:esc", .start: "key:return"]
        }
    }
}

struct NWComputerKeymap {
    let keys: [NWComputerKeyInfo]
    private let names: [String: String]
    private let seconds: [String: String]

    init(_ system: GameSystem) { self.init(keys: NWComputers.keys(system)) }
    init(keys: [NWComputerKeyInfo]) {
        self.keys = keys
        var names: [String: String] = [:]
        for key in keys { names[Self.plain(key.id)] = names[Self.plain(key.id)] ?? key.id }
        for key in keys { names[Self.plain(key.label)] = names[Self.plain(key.label)] ?? key.id }
        self.names = names
        seconds = Dictionary(keys.compactMap { key in key.shifted.flatMap { $0.isEmpty ? nil : (Self.plain($0), key.id) } }, uniquingKeysWith: { first, _ in first })
    }

    static func plain(_ text: String) -> String {
        let lower = text.lowercased()
        let kept = lower.filter { $0.isLetter || $0.isNumber }
        return kept.isEmpty ? lower : kept
    }

    private static let others: [String: [String]] = [
        "return": ["return", "enter", "ret"], "space": ["space", "spacebar", "breakspace", "spacebreak"], "esc": ["esc", "escape", "runstop", "stop", "break"],
        "del": ["del", "delete", "backspace", "instdel", "insdel", "bs"], "tab": ["tab"], "clr": ["clr", "clear", "home", "clrhome", "fwddel"],
        "up": ["up", "cursorup", "crsrup", "curup"], "down": ["down", "cursordown", "crsrdown", "curdown", "crsrud", "crsrupdown"],
        "left": ["left", "cursorleft", "crsrleft", "curleft"], "right": ["right", "cursorright", "crsrright", "curright", "crsrlr", "crsrleftright"],
        "shift": ["shift", "lshift", "leftshift", "shiftleft", "shiftl", "capsshift", "cs", "caps"], "rshift": ["rshift", "rightshift", "shiftright", "shiftr", "shift", "capsshift", "caps"],
        "ctrl": ["ctrl", "control", "lctrl", "symbolshift", "symbol", "symshift", "sym", "ss"], "alt": ["lalt", "alt", "leftalt", "commodore", "cbm", "c", "copy"],
        "logo": ["lamiga", "leftamiga", "amigaleft", "commodore", "cbm", "copy"], "rlogo": ["ramiga", "rightamiga", "amigaright", "commodore", "cbm"],
        "capslock": ["capslock", "shiftlock", "caps"], "help": ["help", "copy", "restore"],
    ]

    func find(_ role: String) -> [String] {
        for name in Self.others[role] ?? [role] {
            guard let id = names[Self.plain(name)] else { continue }
            if role == "alt", name == "c" { continue }
            return [id]
        }
        let chords: [String: [[String]]] = ["up": [["shift", "down"], ["shift", "7"]], "left": [["shift", "right"], ["shift", "5"]], "down": [["shift", "6"]], "right": [["shift", "8"]],
                                            "del": [["shift", "0"]], "f2": [["shift", "f1"]], "f4": [["shift", "f3"]], "f6": [["shift", "f5"]], "f8": [["shift", "f7"]]]
        for chord in chords[role] ?? [] {
            let ids = chord.compactMap { name in (Self.others[name] ?? [name]).lazy.compactMap { names[Self.plain($0)] }.first }
            if ids.count == chord.count { return ids }
        }
        if let second = seconds[Self.plain(role)], let modifier = names["symbol"] ?? find("shift").first { return [modifier, second] }
        return []
    }

    func title(_ role: String) -> String {
        let found = find(role)
        return found.isEmpty ? role.uppercased() : found.compactMap { id in keys.first { $0.id == id } }.map { $0.label.isEmpty ? $0.id.uppercased() : $0.label }.joined(separator: " + ")
    }

    func rows() -> [[NWComputerKeyInfo]] {
        Dictionary(grouping: keys, by: \.row).sorted { $0.key < $1.key }.map(\.value)
    }
}

struct NWComputerInput: Equatable {
    var joystick: [UInt32] = [0, 0]
    var keys: Set<String> = []
    var mouse: UInt32 = 0
}

struct NWComputerControls {
    let system: GameSystem
    let options: NWComputerOptions
    let map: NWComputerKeymap
    private let actions: [(bit: UInt16, action: String)]

    init(system: GameSystem, options: NWComputerOptions, map: NWComputerKeymap? = nil) {
        self.system = system
        self.options = options.fitting(system)
        self.map = map ?? NWComputerKeymap(system)
        let standard = NWComputerSlot.standard(system)
        let chosen = self.options.pad
        actions = NWComputerSlot.allCases.map { ($0.bit, chosen[$0.rawValue] ?? standard[$0] ?? "none") }
    }

    private static let directions: [(UInt16, UInt32, String)] = [(4, 1, "up"), (8, 2, "down"), (2, 4, "left"), (1, 8, "right")]
    private static let kinds: [NWComputerOptions.Stick: [String: String]] = [
        .sinclair1: ["left": "6", "right": "7", "down": "8", "up": "9", "fire": "0"],
        .sinclair2: ["left": "1", "right": "2", "down": "3", "up": "4", "fire": "5"],
        .cursor: ["left": "5", "down": "6", "up": "7", "right": "8", "fire": "0"],
        .qaop: ["left": "o", "right": "p", "down": "a", "up": "q", "fire": "space"],
        .arrows: ["left": "left", "right": "right", "down": "down", "up": "up", "fire": "space"],
    ]

    func resolve(_ first: UInt16, _ second: UInt16 = 0) -> NWComputerInput {
        var out = NWComputerInput()
        let kind = Self.kinds[options.stick]
        func move(_ name: String, _ bit: UInt32, _ port: Int) {
            if port == options.port, let kind { out.keys.formUnion(map.find(kind[name] ?? name)) } else { out.joystick[port] |= bit }
        }
        for (mask, port) in [(first, options.port), (second, 1 - options.port)] where mask != 0 {
            for (pad, bit, name) in Self.directions where mask & pad != 0 { move(name, bit, port) }
            for (bit, action) in actions where mask & bit != 0 {
                switch action {
                case "fire1": move("fire", 16, port)
                case "fire2": out.joystick[port] |= 32
                case "fire3": out.joystick[port] |= 64
                case "fire4": out.joystick[port] |= 128
                case "up", "down", "left", "right": if let found = Self.directions.first(where: { $0.2 == action }) { move(action, found.1, port) }
                case "mouse1": out.mouse |= 1
                case "mouse2": out.mouse |= 2
                default: if action.hasPrefix("key:") { out.keys.formUnion(map.find(String(action.dropFirst(4)))) }
                }
            }
        }
        for port in 0..<2 {
            if out.joystick[port] & 3 == 3 { out.joystick[port] &= ~3 }
            if out.joystick[port] & 12 == 12 { out.joystick[port] &= ~12 }
        }
        return out
    }
}

enum NWComputerTyping {
    static let roles: [Int: String] = {
        var out: [Int: String] = [40: "return", 41: "esc", 42: "del", 43: "tab", 44: "space", 45: "-", 46: "=", 47: "[", 48: "]", 49: "\\", 51: ";", 52: "'", 53: "`", 54: ",", 55: ".", 56: "/",
                                  57: "capslock", 73: "help", 74: "clr", 76: "clr", 79: "right", 80: "left", 81: "down", 82: "up", 88: "return",
                                  224: "ctrl", 225: "shift", 226: "alt", 227: "logo", 228: "ctrl", 229: "rshift", 231: "rlogo"]
        for (index, letter) in "abcdefghijklmnopqrstuvwxyz".enumerated() { out[4 + index] = String(letter) }
        for (index, digit) in "1234567890".enumerated() { out[30 + index] = String(digit) }
        for index in 1...10 { out[57 + index] = "f\(index)" }
        out[68] = "tab"
        out[69] = "esc"
        return out
    }()
    static let stick: [Int: UInt16] = [79: 1, 80: 2, 82: 4, 81: 8, 230: 16, 98: 16, 99: 32]

    static func split(_ pressed: Set<Int>, _ typing: NWComputerOptions.Typing) -> (roles: [String], mask: UInt16) {
        switch typing {
        case .keys: return (pressed.compactMap { roles[$0] }, 0)
        case .stick: return ([], 0)
        case .mixed:
            let mask = pressed.reduce(UInt16(0)) { $0 | (stick[$1] ?? 0) }
            return (pressed.filter { stick[$0] == nil }.compactMap { roles[$0] }, mask)
        }
    }
}

struct NWComputerStep: Equatable {
    var joystick: [UInt32] = [0, 0]
    var up: [String] = []
    var down: [String] = []
    var dx = 0
    var dy = 0
    var buttons: UInt32 = 0
}

struct NWComputerDeck {
    static let hold = 3
    private(set) var controls: NWComputerControls
    private var pads: [String: UInt16] = [:]
    private var typed: [String: Set<String>] = [:]
    private var clicks: [String: UInt32] = [:]
    private var base = NWComputerInput()
    private var wanted: Set<String> = []
    private var fresh: Set<String> = []
    private var pressed: [String: Int] = [:]
    private var button: UInt32 = 0
    private var freshButton: UInt32 = 0
    private var buttonAge = NWComputerDeck.hold
    private var travel = CGPoint.zero
    private var drift = CGPoint.zero

    private var sticky: Set<String> = []

    init(_ controls: NWComputerControls) {
        self.controls = controls
        sticky = Set(controls.map.keys.filter(\.sticky).map(\.id))
    }

    mutating func use(_ controls: NWComputerControls) {
        self.controls = controls
        sticky = Set(controls.map.keys.filter(\.sticky).map(\.id))
        settle()
    }

    mutating func pad(_ mask: UInt16, source: String) {
        pads[source] = mask
        settle()
    }

    mutating func keys(_ ids: Set<String>, source: String) {
        typed[source] = ids.isEmpty ? nil : ids
        settle()
    }

    mutating func move(_ x: Double, _ y: Double) {
        guard x.isFinite, y.isFinite else { return }
        travel.x += x * controls.options.pointer
        travel.y += y * controls.options.pointer
    }

    mutating func click(_ buttons: UInt32, source: String) {
        clicks[source] = buttons == 0 ? nil : buttons
        settle()
    }

    mutating func drift(_ x: Double, _ y: Double) { drift = x.isFinite && y.isFinite ? CGPoint(x: x, y: y) : .zero }

    mutating func release() {
        self = NWComputerDeck(controls)
    }

    private mutating func settle() {
        var first: UInt16 = 0, second: UInt16 = 0
        for (source, mask) in pads { if source == "pad-1" { second |= mask } else { first |= mask } }
        base = controls.resolve(first, second)
        let next = typed.values.reduce(base.keys) { $0.union($1) }
        fresh.formUnion(next.subtracting(wanted))
        wanted = next
        let held = clicks.values.reduce(base.mouse, |)
        freshButton |= held & ~button
        button = held
    }

    mutating func step() -> NWComputerStep {
        var out = NWComputerStep()
        out.joystick = base.joystick
        for (key, age) in pressed { pressed[key] = age + 1 }
        for key in fresh.union(wanted).sorted() where pressed[key] == nil {
            pressed[key] = 0
            out.down.append(key)
        }
        fresh.removeAll()
        out.down.sort { (sticky.contains($0) ? 0 : 1, $0) < (sticky.contains($1) ? 0 : 1, $1) }
        let young = pressed.contains { $0.value < Self.hold && !sticky.contains($0.key) }
        for (key, age) in pressed.sorted(by: { $0.key < $1.key }) where age >= Self.hold && !wanted.contains(key) && !(young && sticky.contains(key)) {
            pressed[key] = nil
            out.up.append(key)
        }
        if freshButton != 0 { buttonAge = 0 }
        out.buttons = button | latched | freshButton
        latched = buttonAge < Self.hold ? latched | freshButton : 0
        freshButton = 0
        buttonAge = min(Self.hold, buttonAge + 1)
        travel.x += drift.x * 6 * controls.options.pointer
        travel.y += drift.y * 6 * controls.options.pointer
        out.dx = Int(max(-60, min(60, travel.x.rounded(.towardZero))))
        out.dy = Int(max(-60, min(60, travel.y.rounded(.towardZero))))
        travel.x = max(-240, min(240, travel.x - CGFloat(out.dx)))
        travel.y = max(-240, min(240, travel.y - CGFloat(out.dy)))
        return out
    }
    private var latched: UInt32 = 0
}
#endif
