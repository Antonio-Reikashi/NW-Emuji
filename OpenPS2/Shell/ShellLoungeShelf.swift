// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit

@MainActor @Observable
final class ShellLoungeShelf {
    private(set) var row = 0
    private(set) var col = 0
    private(set) var spinning = false
    private(set) var changingRow = false
    private(set) var settleCount = 0

    @ObservationIgnored weak var view: ShellLoungeShelfUIView?
    @ObservationIgnored var controllerTick: (ShellLoungeFeedback) -> Void = { _ in }
    @ObservationIgnored var motionStarted: () -> Void = {}

    func report(row: Int, col: Int) {
        if self.row != row { self.row = row }
        if self.col != col { self.col = col }
    }
    func report(spinning: Bool) { if self.spinning != spinning { self.spinning = spinning } }
    func report(changingRow: Bool) { if self.changingRow != changingRow { self.changingRow = changingRow } }
    func reportSettled() { settleCount += 1 }

    func column(ofRow index: Int) -> Int { view?.column(ofRow: index) ?? 0 }

    @discardableResult func step(_ delta: Int) -> ShellLoungeFeedback { view?.step(delta) ?? .none }
    func roll(_ direction: Int, _ on: Bool) { view?.roll(direction, on) }
    @discardableResult func stepRow(_ delta: Int) -> ShellLoungeFeedback { view?.stepRow(delta) ?? .none }
    func glide(row: Int, col: Int) { view?.glide(row: row, col: col) }
    func fling(_ velocity: Double) { view?.fling(velocity) }
#if NW_TOOLS_DEV_IMPORT
    func devTap(_ point: CGPoint) { view?.devTap(point) }
#endif
}

struct ShellLoungeMenuAction {
    let title: String
    let symbol: String
    var destructive = false
    let run: () -> Void
}

struct ShellLoungeShelfView: UIViewRepresentable {
    let shelf: ShellLoungeShelf
    let rows: [ShellLoungeRow]
    let headings: [String: UIImage]
    let metrics: ShellLoungeMetrics
    let coverGeneration: Int
    let reduceMotion: Bool
    let launch: (ShellLoungeItem) -> Void
    let menu: (ShellLoungeItem) -> [ShellLoungeMenuAction]

    func makeUIView(context: Context) -> ShellLoungeShelfUIView {
        let view = ShellLoungeShelfUIView(shelf: shelf)
        shelf.view = view
        return view
    }

    func updateUIView(_ view: ShellLoungeShelfUIView, context: Context) {
        view.launch = launch
        view.menu = menu
        view.update(rows: rows, headings: headings, metrics: metrics, coverGeneration: coverGeneration, reduceMotion: reduceMotion)
    }
}

final class ShellLoungeShelfUIView: UIView, UIGestureRecognizerDelegate, UIContextMenuInteractionDelegate {
    var launch: (ShellLoungeItem) -> Void = { _ in }
    var menu: (ShellLoungeItem) -> [ShellLoungeMenuAction] = { _ in [] }

    private let shelf: ShellLoungeShelf
    private var rows: [ShellLoungeRow] = []
    private var rowSignatures: [String] = []
    private var headings: [String: UIImage] = [:]
    private var m: ShellLoungeMetrics?
    private var coverGeneration = -1
    private var reduceMotion = false

    private enum Mode { case idle, drag, decay, spring, roll }
    private struct Wheel { var pos = 0.0, vel = 0.0, target = 0.0, mode = Mode.idle, dragStart = 0.0, rollDirection = 0, rollStart = 0.0, crossed = 0, touched = false }
    private var wheels: [String: Wheel] = [:]
    private var vpos = 0.0, vvel = 0.0, vtarget = 0.0, vmode = Mode.idle, vdragStart = 0
    private var activeRow = 0
    private var link: CADisplayLink?
    private var lastFrame: CFTimeInterval = 0
    private var touchDriven = false
    private var lastTick: CFTimeInterval = 0
    private var dragAxis: Int = 0
    private var movedSinceSettle = false

    private final class CoverLayer: CALayer {
        let veil = CALayer()
        let star = CALayer()
        var index = -1
        var itemID: String?
        override init() {
            super.init()
            anchorPoint = CGPoint(x: 0, y: 0.5)
            contentsGravity = .resize
            addSublayer(veil)
            addSublayer(star)
            veil.backgroundColor = UIColor.black.cgColor
            veil.cornerCurve = .continuous
        }
        override init(layer: Any) { super.init(layer: layer) }
        @available(*, unavailable) required init?(coder: NSCoder) { fatalError() }
    }
    private final class RowLayers {
        let container = CALayer()
        let heading = CALayer()
        let strip = CALayer()
        let glow = CALayer()
        let ring = CAGradientLayer()
        let ringMask = CAShapeLayer()
        let sheenHost = CALayer()
        let sheen = CAGradientLayer()
        var covers: [Int: CoverLayer] = [:]
        var pool: [CoverLayer] = []
    }
    private var rowLayers: [String: RowLayers] = [:]
    private let shelfLayer = CALayer()
    private var placeholders: [UInt32: UIImage] = [:]
    private var starImage: UIImage?
    private var previewView: UIImageView?

    init(shelf: ShellLoungeShelf) {
        self.shelf = shelf
        super.init(frame: .zero)
        backgroundColor = .clear
        layer.addSublayer(shelfLayer)
        let pan = UIPanGestureRecognizer(target: self, action: #selector(pan(_:)))
        pan.delegate = self
        addGestureRecognizer(pan)
        addGestureRecognizer(UITapGestureRecognizer(target: self, action: #selector(tap(_:))))
        addInteraction(UIContextMenuInteraction(delegate: self))
        isAccessibilityElement = false
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError() }

    func update(rows newRows: [ShellLoungeRow], headings: [String: UIImage], metrics: ShellLoungeMetrics, coverGeneration: Int, reduceMotion: Bool) {
        self.reduceMotion = reduceMotion
        let signatures = newRows.map(\.signature)
        var needsRender = false
        if signatures != rowSignatures {
#if NW_TOOLS_DEV_IMPORT
            let moving = rows.indices.contains(activeRow) ? wheels[rows[activeRow].id].map { "\($0.mode) pos=\($0.pos) target=\($0.target)" } ?? "-" : "-"
            NSLog("NWLoungeRows changed while %@: %@", moving, zip(newRows.map(\.id), signatures).filter { !rowSignatures.contains($0.1) }.map(\.0).joined(separator: ","))
#endif
            setRows(newRows)
            rowSignatures = signatures
            needsRender = true
        }
        if headings.count != self.headings.count || headings.keys.contains(where: { self.headings[$0] !== headings[$0] }) {
            self.headings = headings
            needsRender = true
            for (id, layers) in rowLayers { applyHeading(layers, id) }
        }
        if m != metrics {
            m = metrics
            starImage = nil
            for layers in rowLayers.values { configure(layers) }
            for (id, layers) in rowLayers {
                for cover in layers.covers.values { fill(cover, row: id) }
                applyHeading(layers, id)
            }
            needsRender = true
        }
        if coverGeneration != self.coverGeneration {
            self.coverGeneration = coverGeneration
            for (id, layers) in rowLayers { for cover in layers.covers.values { fill(cover, row: id) } }
        }
        if needsRender { render() }
    }

    private func setRows(_ fresh: [ShellLoungeRow]) {
        let activeID = rows.indices.contains(activeRow) ? rows[activeRow].id : nil
        var newWheels: [String: Wheel] = [:]
        for row in fresh {
            guard var wheel = wheels[row.id], wheel.touched, let old = rows.first(where: { $0.id == row.id }) else { newWheels[row.id] = Wheel(); continue }
            if old.signature == row.signature { newWheels[row.id] = wheel; continue }
            let index = Int((wheel.mode == .spring ? wheel.target : wheel.pos).rounded())
            if old.items.indices.contains(index) {
                let id = old.items[index].id
                let mapped = row.items.firstIndex { $0.id == id } ?? min(index, max(0, row.items.count - 1))
                wheel = Wheel(pos: Double(mapped), target: Double(mapped), crossed: mapped, touched: true)
            }
            newWheels[row.id] = wheel
        }
        wheels = newWheels
        for (id, layers) in rowLayers where !fresh.contains(where: { $0.id == id }) { layers.container.removeFromSuperlayer(); rowLayers[id] = nil }
        rows = fresh
        for row in fresh where rowLayers[row.id] == nil {
            let layers = RowLayers()
            shelfLayer.addSublayer(layers.container)
            layers.container.addSublayer(layers.heading)
            layers.container.addSublayer(layers.strip)
            layers.strip.anchorPoint = .zero
            layers.glow.zPosition = -1
            layers.strip.addSublayer(layers.glow)
            layers.ring.zPosition = 10
            layers.ring.mask = layers.ringMask
            layers.strip.addSublayer(layers.ring)
            layers.sheenHost.zPosition = 11
            layers.sheenHost.masksToBounds = true
            layers.sheenHost.cornerCurve = .continuous
            layers.sheenHost.addSublayer(layers.sheen)
            layers.strip.addSublayer(layers.sheenHost)
            rowLayers[row.id] = layers
            configure(layers)
            applyHeading(layers, row.id)
        }
        for row in fresh { if let layers = rowLayers[row.id] { for cover in layers.covers.values { fill(cover, row: row.id) } } }
        let index = activeID.flatMap { id in fresh.firstIndex { $0.id == id } } ?? min(activeRow, max(0, fresh.count - 1))
        activeRow = index
        vpos = Double(index); vtarget = vpos; vvel = 0; vmode = .idle
        report()
        setNeedsAccessibilityUpdate()
    }

    func column(ofRow index: Int) -> Int {
        guard rows.indices.contains(index), let wheel = wheels[rows[index].id] else { return 0 }
        return clampIndex(Int(wheel.pos.rounded()), rows[index])
    }

    private func configure(_ layers: RowLayers) {
        guard let m else { return }
        let scale = max(1, traitCollection.displayScale)
        for layer in [layers.container, layers.heading, layers.strip, layers.glow, layers.ring, layers.ringMask, layers.sheenHost, layers.sheen] as [CALayer] {
            layer.contentsScale = scale
        }
        let fs = m.focusScale
        let focused = CGRect(x: 0, y: -m.growY, width: m.tileW * fs, height: m.tileH * fs)
        let gap: CGFloat = 5
        let ringRect = focused.insetBy(dx: -gap, dy: -gap)
        layers.ring.frame = ringRect
        layers.ring.startPoint = CGPoint(x: 0, y: 0)
        layers.ring.endPoint = CGPoint(x: 1, y: 1)
        layers.ringMask.frame = layers.ring.bounds
        layers.ringMask.path = UIBezierPath(roundedRect: layers.ring.bounds.insetBy(dx: 1, dy: 1),
                                            cornerRadius: focused.width * ShellLoungeArt.cornerRatio + gap - 1).cgPath
        layers.ringMask.lineWidth = 2
        layers.ringMask.fillColor = nil
        layers.ringMask.strokeColor = UIColor.white.cgColor
        layers.glow.frame = focused.insetBy(dx: -ShellLoungeArt.glowPad * fs, dy: -ShellLoungeArt.glowPad * fs)
        layers.sheenHost.frame = focused
        layers.sheenHost.cornerRadius = focused.width * ShellLoungeArt.cornerRatio
        layers.sheen.frame = CGRect(x: -focused.width * 1.2, y: -focused.height * 0.5, width: focused.width * 2.2, height: focused.height * 2)
        layers.sheen.startPoint = CGPoint(x: 0, y: 0)
        layers.sheen.endPoint = CGPoint(x: 1, y: 1)
        layers.sheen.colors = [UIColor.clear.cgColor, UIColor(white: 1, alpha: 0.2).cgColor, UIColor.clear.cgColor]
        layers.sheen.locations = [0.35, 0.5, 0.65]
        layers.sheen.opacity = 0
        if let id = rowLayers.first(where: { $0.value === layers })?.key, let row = rows.first(where: { $0.id == id }) {
            let tone = row.tone
            layers.ring.colors = [UIColor.white.cgColor, UIColor(Color(hex: tone.glow)).cgColor, UIColor(ShellTheme.gold).cgColor]
            layers.glow.contents = (ShellLoungeArt.cachedGlow(tone, size: m.tileSize) ?? ShellLoungeArt.drawGlow(tone.glow, size: m.tileSize)).cgImage
        }
        for cover in layers.covers.values { sizeCover(cover) }
        for cover in layers.pool { sizeCover(cover) }
    }

    private func applyHeading(_ layers: RowLayers, _ id: String) {
        guard let m, let image = headings[id] else { layers.heading.contents = nil; return }
        layers.heading.contents = image.cgImage
        layers.heading.contentsScale = image.scale
        layers.heading.frame = CGRect(x: 0, y: (m.headingH - image.size.height) / 2, width: image.size.width, height: image.size.height)
    }

    private func sizeCover(_ cover: CoverLayer) {
        guard let m else { return }
        cover.bounds = CGRect(origin: .zero, size: m.tileSize)
        let radius = m.tileW * ShellLoungeArt.cornerRatio
        cover.veil.frame = cover.bounds
        cover.veil.cornerRadius = radius
        let side = (m.tileW * 0.15).rounded()
        cover.star.bounds = CGRect(x: 0, y: 0, width: side, height: side)
    }

    private func fill(_ cover: CoverLayer, row id: String) {
        guard let m, let row = rows.first(where: { $0.id == id }), row.items.indices.contains(cover.index) else { return }
        let item = row.items[cover.index]
        cover.itemID = item.id
        let image = ShellLoungeArt.covers.object(forKey: ShellLoungeArt.coverKey(item, m.tileSize)) ?? placeholder(row.tone)
        cover.contents = image.cgImage
        cover.contentsScale = image.scale
        cover.star.isHidden = !item.favorite
        if item.favorite {
            cover.star.contents = star().cgImage
            cover.star.contentsScale = star().scale
            let w = m.tileW, generated = item.art == nil || item.artIsPhoto
            let top = generated ? w * 0.27 : w * 0.06, right = generated ? w * 0.085 : w * 0.06
            cover.star.position = CGPoint(x: w - right - cover.star.bounds.width / 2, y: top + cover.star.bounds.height / 2)
        }
    }

    private func placeholder(_ tone: ShellLoungeTone) -> UIImage {
        if let image = placeholders[tone.deep] { return image }
        guard let m else { return UIImage() }
        let size = m.tileSize
        let image = UIGraphicsImageRenderer(size: size).image { context in
            let path = UIBezierPath(roundedRect: CGRect(origin: .zero, size: size), cornerRadius: size.width * ShellLoungeArt.cornerRatio)
            path.addClip()
            let colors = [UIColor(Color(hex: tone.light)).cgColor, UIColor(Color(hex: tone.deep)).cgColor] as CFArray
            if let gradient = CGGradient(colorsSpace: CGColorSpace(name: CGColorSpace.sRGB), colors: colors, locations: [0, 1]) {
                context.cgContext.drawLinearGradient(gradient, start: .zero, end: CGPoint(x: size.width, y: size.height), options: [])
            }
        }
        placeholders[tone.deep] = image
        return image
    }

    private func star() -> UIImage {
        if let starImage { return starImage }
        let side = (m?.tileW ?? 100) * 0.15
        let image = UIGraphicsImageRenderer(size: CGSize(width: side, height: side)).image { _ in
            UIColor(white: 0, alpha: 0.5).setFill()
            UIBezierPath(ovalIn: CGRect(x: 0, y: 0, width: side, height: side)).fill()
            let symbol = UIImage(systemName: "star.fill", withConfiguration: UIImage.SymbolConfiguration(pointSize: (side * 0.48).rounded(), weight: .semibold))?
                .withTintColor(UIColor(ShellTheme.gold), renderingMode: .alwaysOriginal)
            if let symbol { symbol.draw(at: CGPoint(x: (side - symbol.size.width) / 2, y: (side - symbol.size.height) / 2)) }
        }
        starImage = image
        return image
    }

    private static func smooth(_ x: Double) -> Double { let t = min(1, max(0, x)); return t * t * (3 - 2 * t) }
    private func clampIndex(_ index: Int, _ row: ShellLoungeRow) -> Int { max(0, min(row.items.count - 1, index)) }

    private func render() {
        guard let m, !rows.isEmpty else { return }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        shelfLayer.frame = bounds
        for (r, row) in rows.enumerated() {
            guard let layers = rowLayers[row.id], let wheel = wheels[row.id] else { continue }
            let t = Double(r) - vpos
            let y: Double, opacity: Double
            if t <= 0 {
                y = Double(m.headingY) + t * Double(m.nextPitch)
                opacity = max(0, 1 + t * 1.8)
            } else if t <= 1 {
                y = Double(m.headingY) + t * Double(m.nextY - m.headingY)
                opacity = 1 - 0.18 * t
            } else {
                y = Double(m.nextY) + (t - 1) * Double(m.nextPitch)
                opacity = 0.82
            }
            let emphasis = 1 - min(1, abs(t))
            layers.container.frame = CGRect(x: m.leading, y: CGFloat(y), width: max(0, bounds.width - m.leading), height: m.headingH)
            layers.container.opacity = Float(opacity)
            layers.container.isHidden = opacity <= 0.001 || y > Double(bounds.height) + 40
            if layers.container.isHidden { continue }
            let rowScale = Double(m.smallScale) + (1 - Double(m.smallScale)) * emphasis
            let tilesTop = Double(m.smallTilesTop) + Double(m.tilesTop - m.smallTilesTop) * emphasis
            layers.strip.position = CGPoint(x: 0, y: tilesTop)
            layers.strip.transform = CATransform3DMakeScale(rowScale, rowScale, 1)
            layoutCovers(layers, row: row, pos: wheel.pos, emphasis: emphasis, rowScale: rowScale)
            let nearest = Self.smooth(1 - abs(wheel.pos - wheel.pos.rounded()) * 2)
            layers.ring.opacity = Float(emphasis * (0.35 + 0.65 * nearest))
            layers.glow.opacity = Float(0.8 * emphasis * nearest)
            layers.sheenHost.opacity = Float(emphasis)
        }
        CATransaction.commit()
    }

    private func layoutCovers(_ layers: RowLayers, row: ShellLoungeRow, pos: Double, emphasis: Double, rowScale: Double) {
        guard let m, !row.items.isEmpty else { return }
        let pitch = Double(m.pitch)
        let visible = Int(((Double(bounds.width) - Double(m.leading)) / (pitch * rowScale)).rounded(.up)) + 2
        let first = max(0, Int(pos.rounded(.down)) - 2), last = min(row.items.count - 1, Int(pos.rounded(.down)) + visible)
        for (index, cover) in layers.covers where index < first || index > last {
            cover.removeFromSuperlayer(); layers.covers[index] = nil; layers.pool.append(cover)
        }
        guard first <= last else { return }
        for index in first...last {
            let cover: CoverLayer
            if let existing = layers.covers[index] { cover = existing } else {
                cover = layers.pool.popLast() ?? CoverLayer()
                cover.contentsScale = max(1, traitCollection.displayScale)
                sizeCover(cover)
                cover.index = index
                fill(cover, row: row.id)
                layers.strip.addSublayer(cover)
                layers.covers[index] = cover
            }
            let d = Double(index) - pos
            let e = Self.smooth(1 - abs(d)) * emphasis
            let x = d * pitch + Double(m.growX) * emphasis * Self.smooth(d)
            cover.position = CGPoint(x: x, y: Double(m.tileH) / 2)
            let s = 1 + (Double(m.focusScale) - 1) * (reduceMotion ? (e > 0.5 ? 1 : 0) : e)
            cover.transform = CATransform3DMakeScale(s, s, 1)
            cover.veil.opacity = Float(0.26 * (1 - e))
            cover.zPosition = CGFloat(e)
        }
    }

    private func startLink() {
        guard link == nil else { return }
        let link = CADisplayLink(target: self, selector: #selector(frame(_:)))
        link.preferredFrameRateRange = CAFrameRateRange(minimum: 80, maximum: 120, preferred: 120)
        link.add(to: .main, forMode: .common)
        self.link = link
        lastFrame = 0
        movedSinceSettle = true
        shelf.motionStarted()
    }

    @objc private func frame(_ link: CADisplayLink) {
        let now = link.timestamp
        let dt = lastFrame == 0 ? 1.0 / 120 : min(1.0 / 30, now - lastFrame)
        lastFrame = now
        var moving = false
        switch vmode {
        case .spring:
            let k = reduceMotion ? 400.0 : 190.0, c = 2 * sqrt(k) * 0.95
            for _ in 0..<2 {
                let h = dt / 2
                vvel += (-k * (vpos - vtarget) - c * vvel) * h
                vpos += vvel * h
            }
            if abs(vpos - vtarget) < 0.001 && abs(vvel) < 0.01 { vpos = vtarget; vvel = 0; vmode = .idle } else { moving = true }
        case .drag: moving = true
        default: break
        }
        if rows.indices.contains(activeRow), var wheel = wheels[rows[activeRow].id] {
            let row = rows[activeRow]
            let maxPos = Double(max(0, row.items.count - 1))
            switch wheel.mode {
            case .decay:
                wheel.pos += wheel.vel * dt
                wheel.vel *= pow(0.998, dt * 1000)
                if wheel.pos < 0 || wheel.pos > maxPos {
                    wheel.target = wheel.pos < 0 ? 0 : maxPos; wheel.mode = .spring
                } else if abs(wheel.vel) < 3.5 {
                    wheel.target = min(maxPos, max(0, (wheel.pos + wheel.vel * 0.12).rounded())); wheel.mode = .spring
                }
                moving = true
            case .roll:
                let elapsed = now - wheel.rollStart
                let speed = 6 + 14 * Self.smooth(elapsed / 1.0)
                let goal = Double(wheel.rollDirection) * speed
                wheel.vel += (goal - wheel.vel) * min(1, dt * 10)
                wheel.pos += wheel.vel * dt
                if (wheel.rollDirection > 0 && wheel.pos >= maxPos) || (wheel.rollDirection < 0 && wheel.pos <= 0) {
                    wheel.pos = wheel.rollDirection > 0 ? maxPos : 0
                    wheel.target = wheel.pos; wheel.vel = 0; wheel.mode = .spring
                    tick(.bump)
                }
                moving = true
            case .spring:
                let k = reduceMotion ? 500.0 : 230.0, c = 2 * sqrt(k) * 0.92
                for _ in 0..<2 {
                    let h = dt / 2
                    wheel.vel += (-k * (wheel.pos - wheel.target) - c * wheel.vel) * h
                    wheel.pos += wheel.vel * h
                }
                if abs(wheel.pos - wheel.target) < 0.001 && abs(wheel.vel) < 0.01 { wheel.pos = wheel.target; wheel.vel = 0; wheel.mode = .idle } else { moving = true }
            case .drag: moving = true
            case .idle: break
            }
            let index = clampIndex(Int(wheel.pos.rounded()), row)
            if index != wheel.crossed { wheel.crossed = index; tick(.tick) }
            wheels[row.id] = wheel
            shelf.report(spinning: abs(wheel.vel) > 7)
        }
        let index = max(0, min(rows.count - 1, Int(vpos.rounded())))
        if index != activeRow { activeRow = index; tick(.tick) }
        shelf.report(changingRow: vmode != .idle)
        report()
        render()
        if !moving { settle() }
    }

    private func settle() {
        link?.invalidate(); link = nil
        shelf.report(spinning: false)
        shelf.report(changingRow: false)
        guard movedSinceSettle else { return }
        movedSinceSettle = false
        shelf.reportSettled()
        setNeedsAccessibilityUpdate()
        if !reduceMotion, rows.indices.contains(activeRow), let layers = rowLayers[rows[activeRow].id] {
            let w = layers.sheenHost.bounds.width
            let animation = CABasicAnimation(keyPath: "position.x")
            animation.fromValue = -w * 0.6
            animation.toValue = w * 1.6
            animation.duration = 0.9
            animation.timingFunction = CAMediaTimingFunction(name: .easeOut)
            let fade = CAKeyframeAnimation(keyPath: "opacity")
            fade.values = [0, 1, 1, 0]
            fade.keyTimes = [0, 0.15, 0.8, 1]
            fade.duration = 0.9
            layers.sheen.add(animation, forKey: "cross")
            layers.sheen.add(fade, forKey: "fade")
        }
    }

    private func report() {
        guard rows.indices.contains(activeRow) else { return }
        shelf.report(row: activeRow, col: column(ofRow: activeRow))
    }

    private func tick(_ feedback: ShellLoungeFeedback) {
        let now = CACurrentMediaTime()
        guard feedback != .tick || now - lastTick > 0.035 else { return }
        lastTick = now
        if touchDriven {
            ShellKeyTap.play(ShellKeyTap.general, feedback == .bump ? 0.6 : 0.4)
        } else {
            shelf.controllerTick(feedback)
        }
    }

    private func mutateActive(_ change: (inout Wheel, Double) -> Void) {
        guard rows.indices.contains(activeRow) else { return }
        let row = rows[activeRow]
        var wheel = wheels[row.id] ?? Wheel()
        wheel.touched = true
        change(&wheel, Double(max(0, row.items.count - 1)))
        wheels[row.id] = wheel
        startLink()
    }

    func step(_ delta: Int) -> ShellLoungeFeedback {
        guard rows.indices.contains(activeRow), !rows[activeRow].items.isEmpty else { return .none }
        touchDriven = false
        let row = rows[activeRow]
        let wheel = wheels[row.id] ?? Wheel()
        let base = wheel.mode == .spring ? wheel.target : wheel.pos.rounded()
        let target = Double(clampIndex(Int(base) + delta, row))
        guard target != base else { return .bump }
        mutateActive { wheel, _ in wheel.target = target; if wheel.mode != .spring { wheel.mode = .spring } }
        return .none
    }

    func roll(_ direction: Int, _ on: Bool) {
        touchDriven = false
        mutateActive { wheel, maxPos in
            if on {
                wheel.mode = .roll; wheel.rollDirection = direction; wheel.rollStart = CACurrentMediaTime()
            } else if wheel.mode == .roll {
                let next = direction > 0 ? (wheel.pos + 0.02).rounded(.up) : (wheel.pos - 0.02).rounded(.down)
                wheel.target = min(maxPos, max(0, next)); wheel.mode = .spring
            }
        }
    }

    func stepRow(_ delta: Int) -> ShellLoungeFeedback {
        touchDriven = false
        let base = vmode == .spring ? vtarget : vpos.rounded()
        let target = Double(max(0, min(rows.count - 1, Int(base) + delta)))
        guard target != base else { return .bump }
        vtarget = target; vmode = .spring
        startLink()
        return .none
    }

    func glide(row: Int, col: Int) {
        guard rows.indices.contains(row) else { return }
        if Double(row) != vpos.rounded() || vmode != .idle { vtarget = Double(row); vmode = .spring }
        let target = Double(clampIndex(col, rows[row]))
        var wheel = wheels[rows[row].id] ?? Wheel()
        wheel.target = target; wheel.mode = .spring; wheel.touched = true
        wheels[rows[row].id] = wheel
        startLink()
    }

    func fling(_ velocity: Double) {
        touchDriven = true
        mutateActive { wheel, _ in wheel.vel = velocity; wheel.mode = .decay }
    }

    @objc private func pan(_ gesture: UIPanGestureRecognizer) {
        guard let m, !rows.isEmpty else { return }
        touchDriven = true
        let translation = gesture.translation(in: self)
        switch gesture.state {
        case .began:
            dragAxis = 0
        case .changed:
            if dragAxis == 0 {
                dragAxis = abs(translation.x) >= abs(translation.y) ? 1 : 2
                if dragAxis == 1 { mutateActive { wheel, _ in wheel.mode = .drag; wheel.dragStart = wheel.pos; wheel.vel = 0 } }
                else { vmode = .drag; vdragStart = Int(vpos.rounded()); vvel = 0; startLink() }
            }
            if dragAxis == 1 {
                mutateActive { wheel, maxPos in
                    var p = wheel.dragStart - Double(translation.x) / Double(m.pitch)
                    if p < 0 { p = -Self.band(-p) } else if p > maxPos { p = maxPos + Self.band(p - maxPos) }
                    wheel.pos = p
                }
            } else {
                var p = Double(vdragStart) - Double(translation.y) / Double(m.nextPitch)
                let low = Double(max(0, vdragStart - 1)), high = Double(min(rows.count - 1, vdragStart + 1))
                if p < low { p = low - Self.band(low - p) } else if p > high { p = high + Self.band(p - high) }
                vpos = p
            }
        case .ended, .cancelled, .failed:
            let velocity = gesture.velocity(in: self)
            if dragAxis == 1 {
                mutateActive { wheel, maxPos in
                    if wheel.pos < 0 || wheel.pos > maxPos { wheel.target = wheel.pos < 0 ? 0 : maxPos; wheel.vel = 0; wheel.mode = .spring }
                    else { wheel.vel = -Double(velocity.x) / Double(m.pitch); wheel.mode = .decay }
                }
            } else if dragAxis == 2 {
                let travel = Double(translation.y) / Double(m.nextPitch), speed = Double(velocity.y)
                var target = vdragStart
                if travel < -0.2 || speed < -350 { target = vdragStart + 1 } else if travel > 0.2 || speed > 350 { target = vdragStart - 1 }
                vtarget = Double(max(0, min(rows.count - 1, target)))
                vvel = -speed / Double(m.nextPitch) * 0.5
                vmode = .spring
                startLink()
            }
            dragAxis = 0
        default: break
        }
    }

    private static func band(_ overshoot: Double) -> Double { 0.55 * (1 - 1 / (1 + overshoot * 0.9)) }

    private func hit(_ point: CGPoint) -> (Int, Int)? {
        guard let m else { return nil }
        for (r, row) in rows.enumerated() {
            guard let layers = rowLayers[row.id], !layers.container.isHidden, layers.container.opacity > 0.3 else { continue }
            let local = layers.strip.convert(point, from: layer)
            var best: (index: Int, z: CGFloat, distance: CGFloat)?
            for (index, cover) in layers.covers where row.items.indices.contains(index) && cover.frame.contains(local) {
                let distance = abs(cover.frame.midX - local.x)
                if let b = best, b.z > cover.zPosition || (b.z == cover.zPosition && b.distance <= distance) { continue }
                best = (index, cover.zPosition, distance)
            }
            if let best { return (r, best.index) }
            _ = m
        }
        return nil
    }

    @objc private func tap(_ gesture: UITapGestureRecognizer) { tap(at: gesture.location(in: self)) }

    private func tap(at point: CGPoint) {
        touchDriven = true
        guard let (r, index) = hit(point) else { return }
        let settled = link == nil
        if r == activeRow, index == column(ofRow: r), settled {
            ShellKeyTap.play(ShellKeyTap.general, 0.9)
#if NW_TOOLS_DEV_IMPORT
            NSLog("NWLoungeTap launch row=%@ col=%ld id=%@", rows[r].id, index, rows[r].items[index].id)
#endif
            let shown = rowLayers[rows[r].id]?.covers[index]?.itemID
            let item = rows[r].items.first { $0.id == shown } ?? rows[r].items[index]
            launch(item)
            return
        }
        glide(row: r, col: index)
    }

#if NW_TOOLS_DEV_IMPORT
    func devTap(_ point: CGPoint) { tap(at: point) }
#endif

    func gestureRecognizer(_ gestureRecognizer: UIGestureRecognizer, shouldRecognizeSimultaneouslyWith other: UIGestureRecognizer) -> Bool { false }

    func contextMenuInteraction(_ interaction: UIContextMenuInteraction, configurationForMenuAtLocation location: CGPoint) -> UIContextMenuConfiguration? {
        guard let (r, index) = hit(location) else { return nil }
        let item = rows[r].items[index]
        let actions = menu(item)
        return UIContextMenuConfiguration(identifier: "\(r)|\(index)" as NSString, previewProvider: nil) { _ in
            UIMenu(children: actions.map { action in
                UIAction(title: action.title, image: UIImage(systemName: action.symbol), attributes: action.destructive ? .destructive : []) { _ in action.run() }
            })
        }
    }

    func contextMenuInteraction(_ interaction: UIContextMenuInteraction, configuration: UIContextMenuConfiguration,
                                highlightPreviewForItemWithIdentifier identifier: any NSCopying) -> UITargetedPreview? {
        guard let key = identifier as? String else { return nil }
        let parts = key.split(separator: "|").compactMap { Int($0) }
        guard parts.count == 2, rows.indices.contains(parts[0]), let layers = rowLayers[rows[parts[0]].id], let cover = layers.covers[parts[1]],
              let contents = cover.contents else { return nil }
        let frame = layers.strip.convert(cover.frame, to: layer)
        let view = UIImageView(image: UIImage(cgImage: contents as! CGImage))
        view.frame = frame
        addSubview(view)
        previewView?.removeFromSuperview()
        previewView = view
        cover.isHidden = true
        let parameters = UIPreviewParameters()
        parameters.visiblePath = UIBezierPath(roundedRect: view.bounds, cornerRadius: frame.width * ShellLoungeArt.cornerRatio)
        parameters.backgroundColor = .clear
        return UITargetedPreview(view: view, parameters: parameters)
    }

    func contextMenuInteraction(_ interaction: UIContextMenuInteraction, willEndFor configuration: UIContextMenuConfiguration,
                                animator: (any UIContextMenuInteractionAnimating)?) {
        let restore = { [weak self] in
            guard let self else { return }
            self.previewView?.removeFromSuperview(); self.previewView = nil
            for layers in self.rowLayers.values { for cover in layers.covers.values { cover.isHidden = false } }
        }
        if let animator { animator.addCompletion(restore) } else { restore() }
    }

    private final class Element: UIAccessibilityElement {
        var activate: () -> Void = {}
        override func accessibilityActivate() -> Bool { activate(); return true }
    }

    private func setNeedsAccessibilityUpdate() { cachedElements = nil }
    private var cachedElements: [Any]?

    override var accessibilityElements: [Any]? {
        get {
            if let cachedElements { return cachedElements }
            guard rows.indices.contains(activeRow), let layers = rowLayers[rows[activeRow].id] else { return [] }
            let row = rows[activeRow], focusedIndex = column(ofRow: activeRow)
            let elements: [Any] = layers.covers.keys.sorted().compactMap { index in
                guard let cover = layers.covers[index], row.items.indices.contains(index) else { return nil }
                let item = row.items[index]
                let element = Element(accessibilityContainer: self)
                element.accessibilityLabel = item.title
                element.accessibilityHint = item.console.title
                element.accessibilityTraits = index == focusedIndex ? [.button, .selected] : .button
                element.accessibilityIdentifier = "nw.lounge.tile." + item.id
                element.accessibilityFrameInContainerSpace = layers.strip.convert(cover.frame, to: layer)
                element.activate = { [weak self] in self?.launch(item) }
                return element
            }
            cachedElements = elements
            return elements
        }
        set {}
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        render()
    }
}
