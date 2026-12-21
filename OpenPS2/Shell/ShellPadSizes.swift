// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI

enum ShellPadSizing {
    static let smallest: CGFloat = 0.6
    static let largest: CGFloat = 2
    static let step: CGFloat = 0.05
    static let reach: CGFloat = 10
    static let minimumTouch: CGFloat = 44

    struct Key {
        var group: String
        var round: Bool
        var frame: CGRect
    }

    struct Field {
        var bounds: CGRect
        var obstacles: [Key]
        var settle: (CGRect) -> CGPoint = { _ in .zero }

        init(console: ShellConsole, size: CGSize, safe inset: UIEdgeInsets, picture: CGRect?, obstacles: [Key]) {
            let height = size.height - max(8, inset.bottom)
            guard let picture else {
                bounds = CGRect(x: 0, y: 0, width: size.width, height: height)
                self.obstacles = obstacles
                return
            }
            bounds = CGRect(x: inset.left, y: 0, width: size.width - inset.left - inset.right, height: height)
            self.obstacles = obstacles + [Key(group: "picture", round: false, frame: picture)]
            settle = { ShellConsoleGeometry.clamp($0, size: size, safe: inset, picture: picture, handheld: console.edgePad(size)) }
        }
    }

    static func touchArea(_ frame: CGRect) -> CGRect {
        frame.insetBy(dx: -max(reach, (minimumTouch - frame.width) / 2), dy: -max(reach, (minimumTouch - frame.height) / 2))
    }

    static func hit(_ frames: [CGRect], at p: CGPoint) -> Int? {
        func edge(_ f: CGRect) -> CGFloat { hypot(max(f.minX - p.x, 0, p.x - f.maxX), max(f.minY - p.y, 0, p.y - f.maxY)) }
        func centre(_ f: CGRect) -> CGFloat { hypot(f.midX - p.x, f.midY - p.y) }
        return frames.indices.filter { touchArea(frames[$0]).contains(p) }.min {
            let a = edge(frames[$0]), b = edge(frames[$1])
            return abs(a - b) > 0.01 ? a < b : centre(frames[$0]) < centre(frames[$1])
        }
    }

    static func union(_ frames: [CGRect]) -> CGRect { frames.reduce(.null) { $0.union($1) } }

    static func tidy(_ scale: CGFloat, snap: CGFloat = 0) -> CGFloat {
        abs(scale - 1) <= snap ? 1 : (scale * 100).rounded() / 100
    }

    static func floor(_ homes: [Key]) -> CGFloat {
        let homes = homes.map(\.frame)
        var least = smallest
        for (i, a) in homes.enumerated() {
            least = max(least, (minimumTouch - 2 * reach) / max(1, min(a.width, a.height)))
            for b in homes[(i + 1)...] { least = max(least, minimumTouch / max(1, hypot(a.midX - b.midX, a.midY - b.midY))) }
        }
        return min(1, (least * 100).rounded(.up) / 100)
    }

    static func frames(_ homes: [Key], scale: CGFloat, in field: Field) -> [CGRect] {
        guard scale != 1 else { return homes.map(\.frame) }
        let home = union(homes.map(\.frame))
        var out = homes.map { key in
            let f = key.frame
            return CGRect(x: home.midX + (f.minX - home.midX) * scale, y: home.midY + (f.minY - home.midY) * scale,
                   width: f.width * scale, height: f.height * scale)
        }
        guard scale > 1 else { return out }
        func shift(_ d: CGPoint) { if d != .zero { out = out.map { $0.offsetBy(dx: d.x, dy: d.y) } } }
        func inside() {
            let r = union(out), b = bounds(home, field)
            shift(CGPoint(x: max(b.minX - r.minX, 0) + min(b.maxX - r.maxX, 0), y: max(b.minY - r.minY, 0) + min(b.maxY - r.maxY, 0)))
            shift(field.settle(union(out)))
        }
        inside()
        for _ in 0..<3 {
            guard let wall = walls(homes, field).first(where: { covers(homes, out, $0) })?.frame else { break }
            let r = union(out), gap: CGFloat = 1
            let ways = [CGPoint(x: wall.minX - gap - r.maxX, y: 0), CGPoint(x: wall.maxX + gap - r.minX, y: 0),
                        CGPoint(x: 0, y: wall.minY - gap - r.maxY), CGPoint(x: 0, y: wall.maxY + gap - r.minY)]
            let b = bounds(home, field).insetBy(dx: -0.01, dy: -0.01)
            guard let way = ways.filter({ b.contains(r.offsetBy(dx: $0.x, dy: $0.y)) }).min(by: { abs($0.x + $0.y) < abs($1.x + $1.y) }) else { break }
            shift(way)
            shift(field.settle(union(out)))
        }
        return out
    }

    private static func bounds(_ home: CGRect, _ field: Field) -> CGRect {
        field.bounds.insetBy(dx: -0.01, dy: -0.01).contains(home) ? field.bounds : field.bounds.union(home)
    }
    private static func walls(_ homes: [Key], _ field: Field) -> [Key] {
        field.obstacles.filter { !$0.frame.isEmpty && !covers(homes, homes.map(\.frame), $0) }
    }
    private static func covers(_ homes: [Key], _ frames: [CGRect], _ obstacle: Key) -> Bool {
        zip(homes, frames).contains { home, frame in
            guard frame.intersects(obstacle.frame) else { return false }
            return overlap(frame, home.round, obstacle.frame, obstacle.round)
        }
    }
    static func overlap(_ a: CGRect, _ aRound: Bool, _ b: CGRect, _ bRound: Bool) -> Bool {
        guard bRound else { return a.intersects(b) }
        let ra = aRound ? min(a.width, a.height) / 2 : 0, rb = min(b.width, b.height) / 2
        let ia = a.insetBy(dx: ra, dy: ra)
        return hypot(max(0, ia.minX - b.midX, b.midX - ia.maxX), max(0, ia.minY - b.midY, b.midY - ia.maxY)) < ra + rb
    }

    static func fits(_ homes: [Key], scale: CGFloat, in field: Field) -> Bool {
        guard scale > 1 else { return true }
        let out = frames(homes, scale: scale, in: field), b = bounds(union(homes.map(\.frame)), field).insetBy(dx: -0.01, dy: -0.01)
        return b.contains(union(out)) && !walls(homes, field).contains { covers(homes, out, $0) }
    }

    static func allowed(_ wanted: CGFloat, homes: [Key], in field: Field) -> CGFloat {
        guard wanted.isFinite, !homes.isEmpty else { return 1 }
        let wanted = tidy(min(largest, wanted))
        guard wanted > 1 else { return max(floor(homes), wanted) }
        var last = 100
        while last < Int((wanted * 100).rounded()), fits(homes, scale: CGFloat(last + 1) / 100, in: field) { last += 1 }
        return CGFloat(last) / 100
    }

    static func stepped(_ scale: CGFloat, up: Bool, homes: [Key], in field: Field) -> CGFloat {
        let steps = scale / step
        return allowed(step * (up ? (steps + 0.01).rounded(.down) + 1 : (steps - 0.01).rounded(.up) - 1), homes: homes, in: field)
    }

    static func gap(_ a: Key, _ b: Key) -> CGFloat {
        func radius(_ k: Key) -> CGFloat {
            let side = min(k.frame.width, k.frame.height)
            return k.round ? side / 2 : k.group == "face" ? min(19, side * 0.36) : min(12, side * 0.42)
        }
        let ra = radius(a), rb = radius(b)
        let ia = a.frame.insetBy(dx: ra, dy: ra), ib = b.frame.insetBy(dx: rb, dy: rb)
        let dx = max(0, ib.minX - ia.maxX, ia.minX - ib.maxX), dy = max(0, ib.minY - ia.maxY, ia.minY - ib.maxY)
        return (dx * dx + dy * dy).squareRoot() - ra - rb
    }

    static func together(_ homes: [String: [Key]], from base: [String: CGFloat], by factor: CGFloat, in field: (String) -> Field) -> [String: CGFloat] {
        let groups = homes.keys.sorted()
        var sizes = Dictionary(uniqueKeysWithValues: groups.map { ($0, base[$0] ?? 1) })
        guard factor > 1 else {
            for g in groups { sizes[g] = max(min(sizes[g]!, floor(homes[g]!)), tidy(sizes[g]! * factor)) }
            return sizes
        }
        let fields = Dictionary(uniqueKeysWithValues: groups.map { ($0, field($0)) })
        func drawn(_ g: String, _ scale: CGFloat) -> [Key] {
            zip(homes[g]!, frames(homes[g]!, scale: scale, in: fields[g]!)).map { Key(group: g, round: $0.round, frame: $1) }
        }
        var keys = Dictionary(uniqueKeysWithValues: groups.map { ($0, drawn($0, sizes[$0]!)) })
        func room(_ g: String, _ own: [Key], _ other: String) -> CGFloat {
            own.reduce(.infinity) { least, a in keys[other]!.reduce(least) { min($0, gap(a, $1)) } }
        }
        let start = Dictionary(uniqueKeysWithValues: groups.map { g in (g, groups.map { $0 == g ? .infinity : room(g, keys[g]!, $0) }) })
        var growing = groups
        for level in 101...max(101, Int((factor * 100).rounded())) {
            growing.removeAll { g in
                let next = tidy((base[g] ?? 1) * CGFloat(level) / 100)
                guard next > sizes[g]! else { return false }
                guard next <= largest, fits(homes[g]!, scale: next, in: fields[g]!) else { return true }
                let own = drawn(g, next)
                for (i, other) in groups.enumerated() where other != g && room(g, own, other) < min(2, start[g]![i]) - 0.001 { return true }
                sizes[g] = next
                keys[g] = own
                return false
            }
            if growing.isEmpty { break }
        }
        return sizes
    }
}

@MainActor @Observable
final class ShellPadEditor {
    static let shared = ShellPadEditor()
    fileprivate(set) var name: String?
    fileprivate(set) var size = "100%"
    fileprivate(set) var canGrow = false
    fileprivate(set) var canShrink = false
    fileprivate(set) var frame = CGRect.null
    var bannerSize = CGSize(width: 360, height: 216)
    var bannerPlace: CGPoint?
    @ObservationIgnored private weak var pad: ShellPadView?

    func attach(_ pad: ShellPadView) { self.pad = pad; bannerPlace = nil }
    func detach(_ pad: ShellPadView) {
        guard self.pad === pad else { return }
        self.pad = nil
        name = nil; frame = .null
    }
    func update(_ pad: ShellPadView, name: String?, sizes: [CGFloat], canGrow: Bool, canShrink: Bool, frame: CGRect) {
        guard self.pad === pad else { return }
        let percent = sizes.map { Int(($0 * 100).rounded()) }
        let low = percent.min() ?? 100, high = percent.max() ?? 100
        let size = low == high ? "\(low)%" : "\(low)–\(high)%"
        if self.name != name { self.name = name }
        if self.size != size { self.size = size }
        if self.canGrow != canGrow { self.canGrow = canGrow }
        if self.canShrink != canShrink { self.canShrink = canShrink }
        if self.frame != frame { self.frame = frame }
    }
    func step(up: Bool) { pad?.stepSize(up: up) }
    func chooseAll() { pad?.choose(nil) }

    func bannerRect(picture: CGRect, size: CGSize, safe: UIEdgeInsets) -> CGRect {
        let b = bannerSize
        let area = CGRect(x: safe.left + 6, y: safe.top + 6, width: max(1, size.width - safe.left - safe.right - 12),
                          height: max(1, size.height - safe.top - max(6, safe.bottom) - 12))
        func rect(_ c: CGPoint) -> CGRect {
            CGRect(x: max(area.minX, min(c.x - b.width / 2, area.maxX - b.width)), y: max(area.minY, min(c.y - b.height / 2, area.maxY - b.height)),
                   width: b.width, height: b.height)
        }
        let wanted = rect(bannerPlace.map { CGPoint(x: $0.x * size.width, y: $0.y * size.height) } ?? CGPoint(x: picture.midX, y: picture.midY))
        let control = frame.isNull ? CGRect.null : frame.insetBy(dx: -8, dy: -8)
        guard !control.isNull, wanted.intersects(control) else { return wanted }
        let places = [area.minX, wanted.midX, area.maxX, control.minX - b.width / 2, control.maxX + b.width / 2].flatMap { x in
            [area.minY, wanted.midY, area.maxY, control.minY - b.height / 2, control.maxY + b.height / 2].map { rect(CGPoint(x: x, y: $0)) }
        }
        func covered(_ r: CGRect) -> CGFloat { let i = r.intersection(control); return i.isNull ? 0 : i.width * i.height }
        func distance(_ r: CGRect) -> CGFloat { hypot(r.midX - wanted.midX, r.midY - wanted.midY) }
        return places.min { covered($0) != covered($1) ? covered($0) < covered($1) : distance($0) < distance($1) } ?? wanted
    }
}

struct ShellPadSizeRow: View {
    private let editor = ShellPadEditor.shared
    var body: some View {
        HStack(spacing: 10) {
            key("minus", "Rimpicciolisci", editor.canShrink) { editor.step(up: false) }
            VStack(spacing: 1) {
                if let name = editor.name {
                    Button { editor.chooseAll() } label: {
                        HStack(spacing: 5) {
                            Text(verbatim: name).lineLimit(1).minimumScaleFactor(0.7)
                            Image(systemName: "xmark.circle.fill").foregroundStyle(ShellTheme.muted)
                        }
                        .font(.system(size: 13, weight: .semibold)).foregroundStyle(ShellTheme.gold)
                        .frame(minHeight: 22).contentShape(Rectangle())
                    }
                    .buttonStyle(.plain)
                    .accessibilityLabel(Text(verbatim: name)).accessibilityHint(Text("Tutti i comandi"))
                } else {
                    Text("Tutti i comandi").font(.system(size: 13, weight: .semibold)).foregroundStyle(ShellTheme.ink)
                        .lineLimit(1).minimumScaleFactor(0.7).frame(minHeight: 22)
                }
                Text(verbatim: editor.size).font(.system(size: 17, weight: .semibold)).monospacedDigit().foregroundStyle(ShellTheme.ink)
            }
            .frame(maxWidth: .infinity)
            key("plus", "Ingrandisci", editor.canGrow) { editor.step(up: true) }
        }
    }

    private func key(_ symbol: String, _ label: LocalizedStringKey, _ enabled: Bool, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            Image(systemName: symbol).font(.system(size: 18, weight: .bold)).foregroundStyle(ShellTheme.gold)
                .frame(width: 52, height: 44)
                .background(Capsule().fill(Color.white.opacity(0.08)))
                .overlay(Capsule().strokeBorder(Color.white.opacity(0.22), lineWidth: 1))
                .contentShape(Capsule())
        }
        .buttonStyle(.plain)
        .buttonRepeatBehavior(.enabled)
        .disabled(!enabled)
        .opacity(enabled ? 1 : 0.35)
        .accessibilityLabel(Text(label))
        .accessibilityValue(Text(verbatim: editor.size))
    }
}

final class ShellPadAccessibleControl: UIAccessibilityElement {
    private weak var pad: ShellPadView?
    private let group: String
    init(pad: ShellPadView, group: String, name: String) {
        self.pad = pad
        self.group = group
        super.init(accessibilityContainer: pad)
        accessibilityLabel = name
        accessibilityTraits = [.button, .adjustable]
    }
    override var accessibilityFrame: CGRect {
        get { pad.map { UIAccessibility.convertToScreenCoordinates($0.drawnFrame(of: group), in: $0) } ?? .zero }
        set {}
    }
    override var accessibilityValue: String? {
        get { pad.map { "\(Int(($0.size(of: group) * 100).rounded()))%" } }
        set {}
    }
    override func accessibilityActivate() -> Bool { pad?.choose(group); return pad != nil }
    override func accessibilityIncrement() { pad?.choose(group); pad?.stepSize(up: true) }
    override func accessibilityDecrement() { pad?.choose(group); pad?.stepSize(up: false) }
}
