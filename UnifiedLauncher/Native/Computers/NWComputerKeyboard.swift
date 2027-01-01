// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EMUJI_RETRO
import CoreGraphics
import Foundation

struct NWComputerKeyboardState {
    enum Lock: Equatable { case once, locked }
    let sticky: Set<String>
    private(set) var touches: [Int: String] = [:]
    private(set) var modifiers: [String: Lock] = [:]
    private var used: Set<Int> = []

    init(sticky: Set<String>) { self.sticky = sticky }

    var down: Set<String> { Set(touches.values).union(modifiers.keys) }

    mutating func press(_ id: String, touch: Int) {
        touches[touch] = id
        guard sticky.contains(id) else {
            for (other, key) in touches where sticky.contains(key) { used.insert(other) }
            return
        }
        modifiers[id] = switch modifiers[id] { case nil: .once; case .once: .locked; case .locked: nil }
    }

    mutating func move(touch: Int, to id: String) {
        guard let old = touches[touch], old != id, !sticky.contains(old), !sticky.contains(id) else { return }
        touches[touch] = id
    }

    mutating func lift(touch: Int) {
        guard let id = touches.removeValue(forKey: touch) else { return }
        if sticky.contains(id) {
            if used.remove(touch) != nil { modifiers[id] = nil }
            return
        }
        if !touches.values.contains(where: { !sticky.contains($0) }) {
            let held = Set(touches.values)
            modifiers = modifiers.filter { $0.value == .locked || held.contains($0.key) }
        }
    }

    mutating func clear() { self = NWComputerKeyboardState(sticky: sticky) }
}

struct NWComputerKeyPlace: Equatable {
    let id: String
    let frame: CGRect
}

enum NWComputerKeyboardLayout {
    static let close = "\u{0}close"
    static let most = 16

    private static func side(_ key: NWComputerKeyInfo) -> Bool {
        let plain = NWComputerKeymap.plain(key.id)
        if plain.count <= 3, plain.hasPrefix("f"), plain.dropFirst().allSatisfy(\.isNumber), plain.count > 1 { return true }
        return ["fdot", "copy", "help", "restore", "up", "down", "left", "right", "edit", "delete", "break", "enter", "crsrdown", "crsrright", "cursordown", "cursorright", "cursorup", "cursorleft"].contains(plain)
    }

    static func rows(_ keys: [[NWComputerKeyInfo]]) -> [[NWComputerKeyInfo]] {
        guard keys.contains(where: { $0.count > most }) || keys.count < 5 else { return keys }
        let extra = keys.flatMap { $0 }.filter(side)
        guard keys.contains(where: { $0.count > most }), !extra.isEmpty else { return keys }
        let rest = keys.map { $0.filter { !side($0) } }.filter { !$0.isEmpty }
        let half = extra.count > most ? (extra.count + 1) / 2 : extra.count
        return [Array(extra.prefix(half)), Array(extra.dropFirst(half))].filter { !$0.isEmpty } + rest
    }

    static func places(_ keys: [[NWComputerKeyInfo]], in area: CGRect) -> [NWComputerKeyPlace] {
        let rows = rows(keys)
        guard !rows.isEmpty, area.width > 40, area.height > 40 else { return [] }
        let gap: CGFloat = 3, height = min(52, (area.height - gap * CGFloat(rows.count - 1)) / CGFloat(rows.count))
        let total = height * CGFloat(rows.count) + gap * CGFloat(rows.count - 1)
        var y = area.maxY - total, out: [NWComputerKeyPlace] = []
        for (index, row) in rows.enumerated() {
            let closing = index == 0, units = row.reduce(0) { $0 + $1.width } + (closing ? 5 : 0)
            let count = row.count + (closing ? 1 : 0)
            let wide = area.width - gap * CGFloat(count - 1), unit = min(wide / CGFloat(units), 15)
            var x = area.minX + (area.width - unit * CGFloat(units) - gap * CGFloat(count - 1)) / 2
            for (id, width) in row.map({ ($0.id, $0.width) }) + (closing ? [(close, 5)] : []) {
                let size = unit * CGFloat(width)
                out.append(NWComputerKeyPlace(id: id, frame: CGRect(x: x, y: y, width: size, height: height)))
                x += size + gap
            }
            y += height + gap
        }
        return out
    }

    static func hit(_ point: CGPoint, _ places: [NWComputerKeyPlace]) -> String? {
        func distance(_ frame: CGRect) -> CGFloat {
            hypot(max(frame.minX - point.x, 0, point.x - frame.maxX), max(frame.minY - point.y, 0, point.y - frame.maxY))
        }
        guard let best = places.min(by: { distance($0.frame) < distance($1.frame) }), distance(best.frame) <= 14 else { return nil }
        return best.id
    }

    static func area(size: CGSize, insets: (top: CGFloat, left: CGFloat, bottom: CGFloat, right: CGFloat), picture: CGRect) -> CGRect {
        let bottom = size.height - max(6, insets.bottom)
        if size.height >= size.width {
            let top = min(picture.maxY + 58, bottom - 230)
            return CGRect(x: insets.left + 4, y: top, width: size.width - insets.left - insets.right - 8, height: bottom - top)
        }
        let height = min(330, size.height * 0.62)
        return CGRect(x: insets.left + 6, y: bottom - height, width: size.width - insets.left - insets.right - 12, height: height)
    }
}

struct NWComputerPointer {
    enum Event: Equatable { case move(Double, Double), click(UInt32), buttons(UInt32), none }
    private var points: [Int: CGPoint] = [:]
    private var began = 0.0
    private var travelled: CGFloat = 0
    private var most = 0
    private var dragging = false

    mutating func down(_ id: Int, _ point: CGPoint, time: Double, held: Bool) -> Event {
        if points.isEmpty { began = time; travelled = 0; most = 0; dragging = held }
        points[id] = point
        most = max(most, points.count)
        return dragging && points.count == 1 ? .buttons(1) : .none
    }

    mutating func moved(_ id: Int, _ point: CGPoint) -> Event {
        guard let old = points[id] else { return .none }
        points[id] = point
        let x = point.x - old.x, y = point.y - old.y
        travelled += hypot(x, y)
        return .move(Double(x) / Double(max(1, points.count)), Double(y) / Double(max(1, points.count)))
    }

    mutating func up(_ id: Int, time: Double) -> Event {
        guard points.removeValue(forKey: id) != nil, points.isEmpty else { return .none }
        if dragging { dragging = false; return .buttons(0) }
        return time - began < 0.3 && travelled < 12 ? .click(most > 1 ? 2 : 1) : .none
    }

    mutating func cancel() -> Event {
        points.removeAll()
        defer { dragging = false }
        return dragging ? .buttons(0) : .none
    }
}
#endif
