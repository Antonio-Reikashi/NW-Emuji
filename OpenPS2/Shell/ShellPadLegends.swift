// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import UIKit

extension ShellPadSkin {
    static let legendary: [ShellPadSkin] = [.neon, .ukiyoe, .ryujin, .hoshizora, .hanabi, .sumie, .kitsunebi]
    var isLegendary: Bool { Self.legendary.contains(self) }
}

private func rgb(_ hex: UInt32, _ alpha: CGFloat = 1) -> UIColor {
    UIColor(red: CGFloat((hex >> 16) & 0xFF) / 255, green: CGFloat((hex >> 8) & 0xFF) / 255, blue: CGFloat(hex & 0xFF) / 255, alpha: alpha)
}

private struct SeededRandom {
    var state: UInt64
    init(_ seed: UInt64) { state = seed &* 0x9E3779B97F4A7C15 | 1 }
    mutating func next() -> CGFloat {
        state = state &* 6364136223846793005 &+ 1442695040888963407
        return CGFloat((state >> 33) & 0xFFFFFF) / CGFloat(0xFFFFFF)
    }
}

@MainActor
struct ShellPadLegend {
    typealias Mark = ShellPadArt.Mark
    typealias Tone = ShellPadTone
    enum Role: String { case face, dpad, shoulder, pill, stick, knob, eye }
    let skin: ShellPadSkin

    private static var screenScale: CGFloat { UIScreen.main.scale }
    static var motionAllowed: Bool {
        !UIAccessibility.isReduceMotionEnabled && !ProcessInfo.processInfo.isLowPowerModeEnabled
            && ProcessInfo.processInfo.thermalState.rawValue < ProcessInfo.ThermalState.serious.rawValue
    }

    func tint(_ tone: Tone?) -> UIColor {
        switch skin {
        case .neon:
            switch tone { case .mint: rgb(0x3DFFE3); case .rose: rgb(0xFF3EB5); case .sky: rgb(0x4FA8FF); case .lilac: rgb(0xC77DFF); case .gold: rgb(0xFFD23E); case .green: rgb(0x52FF8A); case nil: rgb(0x3DF2FF) }
        case .ukiyoe: tone == .rose ? rgb(0xC0392B) : rgb(0x1D3461)
        case .ryujin: rgb(0xF5D27A)
        case .hoshizora:
            switch tone { case .mint, .green: rgb(0x8CFFD9); case .rose: rgb(0xFFA6DA); case .sky: rgb(0x9CC2FF); case .lilac: rgb(0xD7B8FF); case .gold: rgb(0xFFE7A0); case nil: rgb(0xDDE6FF) }
        case .hanabi:
            switch tone { case .mint, .gold: rgb(0xFFD45E); case .rose: rgb(0xFF5A4E); case .sky: rgb(0x5FD3FF); case .lilac: rgb(0xFF7BD8); case .green: rgb(0x9BE87A); case nil: rgb(0xF2C46D) }
        case .sumie: rgb(0xF3F0E8)
        case .kitsunebi:
            switch tone { case .mint, .green: rgb(0x9DF3FF); case .rose: rgb(0xC3B5FF); case .sky: rgb(0x8EC5FF); case .lilac: rgb(0xB5E3FF); case .gold: rgb(0xFFF0CC); case nil: rgb(0xCDE9FF) }
        default: UIColor(ShellTheme.ink)
        }
    }

    func labelTint(_ label: String) -> UIColor {
        guard skin == .neon else { return tint(nil) }
        let upper = label.uppercased()
        if upper == "START" || upper == "+" { return rgb(0xFFB347) }
        if upper == "L+R" || upper == "SELECT" || upper == "−" { return rgb(0xC77DFF) }
        if upper.hasPrefix("L") || upper.hasPrefix("ZL") { return rgb(0xFF3EB5) }
        return rgb(0x3DF2FF)
    }

    private var glow: UIColor? {
        switch skin {
        case .kitsunebi: rgb(0x4D9CFF)
        case .neon, .hoshizora, .hanabi: .clear
        default: nil
        }
    }
    private func glyphGlow(_ tint: UIColor) -> UIColor? {
        guard let glow else { return nil }
        return glow == .clear ? tint : glow
    }

    private func font(_ points: CGFloat) -> UIFont {
        .systemFont(ofSize: points, weight: .bold, width: skin == .neon ? .condensed : .standard)
    }

    private func outline(_ role: Role, _ size: CGSize) -> UIBezierPath {
        let r = CGRect(origin: .zero, size: size).insetBy(dx: 1.5, dy: 1.5)
        let side = min(r.width, r.height)
        switch role {
        case .face:
            switch skin {
            case .neon: return UIBezierPath(roundedRect: r, cornerRadius: side * 0.3)
            case .ryujin:
                let c = CGPoint(x: r.midX, y: r.midY), radius = side / 2
                let points = (0..<6).map { k -> CGPoint in
                    let a = (-90 + 60 * CGFloat(k)) * .pi / 180
                    return CGPoint(x: c.x + cos(a) * radius, y: c.y + sin(a) * radius)
                }
                return Self.roundedPolygon(points, radius: side * 0.12)
            default: return UIBezierPath(ovalIn: r)
            }
        case .dpad:
            if skin == .neon {
                let c = CGPoint(x: r.midX, y: r.midY), a = size.width * 0.17, e = r.width / 2
                let p: [CGPoint] = [(-a, -e), (a, -e), (a, -a), (e, -a), (e, a), (a, a), (a, e), (-a, e), (-a, a), (-e, a), (-e, -a), (-a, -a)]
                    .map { CGPoint(x: c.x + $0.0, y: c.y + $0.1) }
                return Self.roundedPolygon(p, radius: a * 0.45)
            }
            return UIBezierPath(ovalIn: r)
        case .shoulder, .pill:
            switch skin {
            case .neon: return UIBezierPath(roundedRect: r, cornerRadius: r.height * 0.3)
            case .ukiyoe: return UIBezierPath(roundedRect: r, cornerRadius: min(5, r.height * 0.2))
            case .ryujin:
                let k = r.height * 0.3
                let p = [CGPoint(x: r.minX + k, y: r.minY), CGPoint(x: r.maxX - k, y: r.minY), CGPoint(x: r.maxX, y: r.minY + k),
                         CGPoint(x: r.maxX, y: r.maxY - k), CGPoint(x: r.maxX - k, y: r.maxY), CGPoint(x: r.minX + k, y: r.maxY),
                         CGPoint(x: r.minX, y: r.maxY - k), CGPoint(x: r.minX, y: r.minY + k)]
                return Self.roundedPolygon(p, radius: 2)
            default: return UIBezierPath(roundedRect: r, cornerRadius: r.height / 2)
            }
        case .stick, .knob, .eye: return UIBezierPath(ovalIn: r)
        }
    }

    static func roundedPolygon(_ points: [CGPoint], radius: CGFloat) -> UIBezierPath {
        let path = CGMutablePath()
        let n = points.count
        path.move(to: CGPoint(x: (points[n - 1].x + points[0].x) / 2, y: (points[n - 1].y + points[0].y) / 2))
        for i in 0..<n { path.addArc(tangent1End: points[i], tangent2End: points[(i + 1) % n], radius: radius) }
        path.closeSubpath()
        return UIBezierPath(cgPath: path)
    }

    func face(_ mark: Mark, size: CGSize, showMark: Bool) -> CALayer {
        let ink = tint(mark.tone)
        let (container, upper) = key(.face, size: size, tint: ink)
        if showMark {
            let s = min(size.width, size.height), c = CGPoint(x: size.width / 2, y: size.height / 2)
            let path = ShellPadArt.glyph(mark, center: c, side: s)
            if skin == .sumie { path.apply(CGAffineTransform(translationX: c.x, y: c.y).rotated(by: -0.08).translatedBy(x: -c.x, y: -c.y)) }
            upper.addSublayer(glyphLayer(path, tint: ink, width: s * (skin == .sumie ? 0.095 : skin == .ukiyoe ? 0.085 : 0.07)))
        }
        return container
    }

    func letterFace(_ label: String, size: CGSize, tone: Tone?) -> CALayer {
        let ink = tint(tone)
        let (container, upper) = key(.face, size: size, tint: ink)
        if !label.isEmpty { upper.addSublayer(text(L(label), size: size, fontSize: min(size.width, size.height) * 0.46, color: ink)) }
        return container
    }

    func dpad(size: CGSize) -> CALayer {
        let ink = skin == .neon ? rgb(0x3DF2FF) : tint(nil)
        let (container, upper) = key(.dpad, size: size, tint: ink)
        let arm = size.width * 0.34, c = CGPoint(x: size.width / 2, y: size.height / 2)
        if skin != .neon {
            let cross = UIBezierPath(roundedRect: CGRect(x: c.x - arm / 2, y: size.height * 0.08, width: arm, height: size.height * 0.84), cornerRadius: arm * 0.28)
            cross.append(UIBezierPath(roundedRect: CGRect(x: size.width * 0.08, y: c.y - arm / 2, width: size.width * 0.84, height: arm), cornerRadius: arm * 0.28))
            cross.usesEvenOddFillRule = false
            let (fill, stroke) = armColors
            let arms = ShellPadArt.shape(cross, fill: fill, stroke: stroke, width: 1)
            container.insertSublayer(arms, below: container.sublayers?.first { $0.name == "press" })
        }
        let rects: [(String, CGRect)] = [
            ("press.up", CGRect(x: c.x - arm / 2, y: size.height * 0.08, width: arm, height: c.y - size.height * 0.08)),
            ("press.down", CGRect(x: c.x - arm / 2, y: c.y, width: arm, height: size.height * 0.92 - c.y)),
            ("press.left", CGRect(x: size.width * 0.08, y: c.y - arm / 2, width: c.x - size.width * 0.08, height: arm)),
            ("press.right", CGRect(x: c.x, y: c.y - arm / 2, width: size.width * 0.92 - c.x, height: arm))]
        container.sublayers?.first { $0.name == "press" }?.removeFromSuperlayer()
        for (name, rect) in rects {
            let light = pressLayer(UIBezierPath(roundedRect: rect, cornerRadius: arm * 0.28), tint: ink)
            light.name = name
            container.insertSublayer(light, below: upper)
        }
        for angle in [0.0, 90.0, 180.0, 270.0] {
            let chevron = UIBezierPath()
            chevron.move(to: CGPoint(x: -arm * 0.18, y: arm * 0.09)); chevron.addLine(to: CGPoint(x: 0, y: -arm * 0.1)); chevron.addLine(to: CGPoint(x: arm * 0.18, y: arm * 0.09))
            let r = angle * .pi / 180
            chevron.apply(CGAffineTransform(rotationAngle: r).concatenating(CGAffineTransform(translationX: c.x + sin(r) * size.width * 0.32, y: c.y - cos(r) * size.height * 0.32)))
            upper.addSublayer(glyphLayer(chevron, tint: ink, width: max(2, arm * 0.085)))
        }
        if skin == .sumie || skin == .ukiyoe {
            upper.addSublayer(ShellPadArt.shape(UIBezierPath(ovalIn: CGRect(x: c.x - 2.5, y: c.y - 2.5, width: 5, height: 5)), fill: skin == .ukiyoe ? rgb(0xC0392B) : rgb(0xC8312A), stroke: nil, width: 0))
        }
        return container
    }

    func shoulder(_ label: String, size: CGSize) -> CALayer { tablet(label, size: size, role: .shoulder, fontScale: 0.48) }
    func pill(_ label: String, size: CGSize) -> CALayer { tablet(label, size: size, role: .pill, fontScale: 0.42) }

    private func tablet(_ label: String, size: CGSize, role: Role, fontScale: CGFloat) -> CALayer {
        let ink = labelTint(label)
        let (container, upper) = key(role, size: size, tint: ink)
        let seal = (skin == .ukiyoe || skin == .sumie) && role == .shoulder && size.width > size.height * 2.2 && label.count <= 3
        if seal {
            let h = size.height * 0.36
            let rect = CGRect(x: size.width - h - size.height * 0.34, y: (size.height - h) / 2, width: h, height: h)
            let stamp = ShellPadArt.shape(UIBezierPath(roundedRect: rect, cornerRadius: h * 0.18), fill: rgb(0xC0392B, 0.92), stroke: nil, width: 0)
            upper.addSublayer(stamp)
            let inner = ShellPadArt.shape(UIBezierPath(roundedRect: rect.insetBy(dx: h * 0.22, dy: h * 0.22), cornerRadius: 1), fill: .clear, stroke: rgb(0xF4ECD8, 0.75), width: 0.8)
            upper.addSublayer(inner)
        }
        if !label.isEmpty { upper.addSublayer(text(L(label), size: size, fontSize: size.height * fontScale, color: ink)) }
        return container
    }

    func stickBase(size: CGSize, tone: Tone? = nil) -> CALayer {
        let (container, upper) = key(.stick, size: size, tint: tint(tone))
        let c = CGPoint(x: size.width / 2, y: size.height / 2), r = min(size.width, size.height) * 0.36
        let guide = ShellPadArt.shape(UIBezierPath(ovalIn: CGRect(x: c.x - r, y: c.y - r, width: 2 * r, height: 2 * r)), fill: .clear, stroke: guideColor, width: 0.8)
        if skin == .neon || skin == .hoshizora { guide.lineDashPattern = [2, 4] }
        upper.addSublayer(guide)
        if skin == .kitsunebi {
            for (index, x) in [0.22, 0.78].enumerated() {
                let w = size.width * 0.13
                let wisp = Self.flame(width: w, height: w * 1.6, color: rgb(0x9FD8FF, 0.9), glow: rgb(0x3D8BFF))
                wisp.position = CGPoint(x: size.width * x, y: size.height * (index == 0 ? 0.28 : 0.36))
                wisp.name = "nw.amb.wisp"
                wisp.setValue(size.height * 0.16, forKey: "nw.rise")
                wisp.setValue(Double(index) * 0.5, forKey: "nw.lag")
                wisp.opacity = 0.75
                container.addSublayer(wisp)
            }
        }
        return container
    }

    func stickKnob(size: CGSize, label: String, tone: Tone? = nil) -> CALayer {
        let knob = CALayer()
        knob.bounds = CGRect(origin: .zero, size: size)
        let path = outline(.knob, size)
        let image = CALayer()
        image.frame = knob.bounds
        image.contents = Self.surface(skin: skin, role: .knob, size: size, path: path.cgPath, tint: tint(tone))
        image.contentsScale = Self.screenScale
        knob.addSublayer(image)
        let press = pressLayer(path, tint: tint(tone)); press.name = "press"
        knob.addSublayer(press)
        let rim: CAShapeLayer
        switch skin {
        case .neon: rim = tube(path, color: tint(tone), width: 2)
        case .ukiyoe: rim = ShellPadArt.shape(path, fill: .clear, stroke: rgb(0xF4ECD8), width: 1.6)
        case .ryujin: rim = ShellPadArt.shape(path, fill: .clear, stroke: rgb(0xE8C27A), width: 1.6)
        case .hoshizora: rim = ShellPadArt.shape(path, fill: .clear, stroke: rgb(0xFFFFFF, 0.55), width: 1); glowLayer(rim, rgb(0xC9D6FF), 9, 0.8, Self.stroked(path, 1))
        case .hanabi: rim = ShellPadArt.shape(path, fill: .clear, stroke: rgb(0xE6B65A), width: 1.4)
        case .sumie: rim = ShellPadArt.shape(path, fill: .clear, stroke: rgb(0x000000, 0.25), width: 0.8)
        default: rim = ShellPadArt.shape(path, fill: .clear, stroke: rgb(0xBFE3FF, 0.8), width: 1); glowLayer(rim, rgb(0x4D9CFF), 10, 0.95, Self.stroked(path, 1))
        }
        knob.addSublayer(rim)
        if skin == .hanabi {
            let dots = UIBezierPath(), c = CGPoint(x: size.width / 2, y: size.height / 2), r = size.width * 0.36
            for k in 0..<12 {
                let a = CGFloat(k) / 12 * 2 * .pi
                dots.append(UIBezierPath(ovalIn: CGRect(x: c.x + cos(a) * r - 1, y: c.y + sin(a) * r - 1, width: 2, height: 2)))
            }
            knob.addSublayer(ShellPadArt.shape(dots, fill: rgb(0xE6B65A, 0.8), stroke: nil, width: 0))
        }
        if skin != .neon && skin != .kitsunebi && skin != .hoshizora {
            knob.shadowColor = UIColor.black.cgColor; knob.shadowOpacity = 0.55; knob.shadowRadius = 4; knob.shadowOffset = CGSize(width: 0, height: 2); knob.shadowPath = path.cgPath
        }
        if !label.isEmpty { knob.addSublayer(text(L(label), size: size, fontSize: size.height * 0.28, color: knobLabel)) }
        return knob
    }

    func caption(_ string: String, size: CGSize, fontSize: CGFloat) -> CATextLayer { text(string, size: size, fontSize: fontSize, color: tint(nil)) }

    func visibilityKey(hidden: Bool, size: CGSize) -> CALayer {
        let path = outline(.eye, size)
        let container = CALayer(); container.frame = CGRect(origin: .zero, size: size)
        let base = CALayer(); base.frame = container.bounds
        base.contents = Self.surface(skin: skin, role: .eye, size: size, path: path.cgPath, tint: tint(nil))
        base.contentsScale = Self.screenScale
        container.addSublayer(base)
        container.addSublayer(rim(path, role: .eye, tint: tint(nil)))
        if let symbol = UIImage(systemName: hidden ? "eye" : "eye.slash", withConfiguration: UIImage.SymbolConfiguration(pointSize: size.height * 0.42, weight: .semibold))?
            .withTintColor(labelOnBase, renderingMode: .alwaysOriginal) {
            let image = UIGraphicsImageRenderer(size: symbol.size).image { _ in symbol.draw(at: .zero) }
            let glyph = CALayer()
            glyph.contents = image.cgImage
            glyph.contentsGravity = .resizeAspect
            glyph.contentsScale = Self.screenScale
            let side = size.height * 0.56
            glyph.frame = CGRect(x: (size.width - side) / 2, y: (size.height - side) / 2, width: side, height: side)
            container.addSublayer(glyph)
        }
        container.shouldRasterize = true; container.rasterizationScale = Self.screenScale
        return container
    }

    private func key(_ role: Role, size: CGSize, tint: UIColor) -> (CALayer, CALayer) {
        let path = outline(role, size)
        let bounds = CGRect(origin: .zero, size: size)
        let container = CALayer(); container.frame = bounds
        let base = CALayer(); base.frame = bounds
        base.contents = Self.surface(skin: skin, role: role, size: size, path: path.cgPath, tint: tint)
        base.contentsScale = Self.screenScale
        if skin != .neon && skin != .kitsunebi {
            base.shadowColor = UIColor.black.cgColor; base.shadowOpacity = skin == .ukiyoe ? 0.4 : 0.5; base.shadowRadius = 3
            base.shadowOffset = CGSize(width: 0, height: 2); base.shadowPath = path.cgPath
        }
        container.addSublayer(base)
        addAmbientLayers(to: container, role: role, size: size, path: path, tint: tint)
        let press = pressLayer(path, tint: tint); press.name = "press"
        container.addSublayer(press)
        let upper = CALayer(); upper.frame = bounds; upper.name = "upper"
        upper.addSublayer(rim(path, role: role, tint: tint))
        upper.shouldRasterize = true; upper.rasterizationScale = Self.screenScale
        container.addSublayer(upper)
        switch skin {
        case .neon:
            let neonTube = tube(path, color: tint, width: 2.2)
            if role == .shoulder || role == .stick { neonTube.name = "nw.amb.flicker" }
            container.addSublayer(neonTube)
        case .kitsunebi:
            let halo = ShellPadArt.shape(path, fill: .clear, stroke: rgb(0x7CC4FF, 0.9), width: 1.4)
            glowLayer(halo, rgb(0x3D8BFF), 9, 1, Self.stroked(path, 1.4))
            if role == .face || role == .dpad || role == .stick { halo.name = "nw.amb.breath" }
            container.addSublayer(halo)
        default: break
        }
        return (container, upper)
    }

    private func rim(_ path: UIBezierPath, role: Role, tint: UIColor) -> CALayer {
        let group = CALayer()
        switch skin {
        case .neon:
            if role == .eye { group.addSublayer(tube(path, color: rgb(0x3DF2FF), width: 1.6)) }
        case .ukiyoe:
            group.addSublayer(ShellPadArt.shape(path, fill: .clear, stroke: rgb(0x1D3461), width: 2))
            if role != .pill, role != .eye {
                let inner = outline(role, CGSize(width: path.bounds.maxX + 1.5, height: path.bounds.maxY + 1.5))
                inner.apply(CGAffineTransform(translationX: path.bounds.midX, y: path.bounds.midY).scaledBy(x: 1 - 7 / max(path.bounds.width, 1), y: 1 - 7 / max(path.bounds.height, 1)).translatedBy(x: -path.bounds.midX, y: -path.bounds.midY))
                group.addSublayer(ShellPadArt.shape(inner, fill: .clear, stroke: rgb(0x1D3461, 0.55), width: 0.7))
            }
        case .ryujin:
            let gold = CAGradientLayer()
            gold.frame = CGRect(origin: .zero, size: CGSize(width: path.bounds.maxX + 2, height: path.bounds.maxY + 2))
            gold.colors = [rgb(0xFFF3C4), rgb(0xE2B55A), rgb(0x8E5F17), rgb(0xF7D98C), rgb(0xB07A26)].map(\.cgColor)
            gold.startPoint = CGPoint(x: 0, y: 0); gold.endPoint = CGPoint(x: 1, y: 1)
            let mask = CAShapeLayer(); mask.path = Self.stroked(path, 2.4); gold.mask = mask
            group.addSublayer(gold)
            let seam = ShellPadArt.shape(path, fill: .clear, stroke: rgb(0x000000, 0.35), width: 0.6)
            seam.transform = CATransform3DMakeTranslation(0, 1.2, 0)
            group.insertSublayer(seam, at: 0)
        case .hoshizora:
            let line = ShellPadArt.shape(path, fill: .clear, stroke: rgb(0xC9D8FF, 0.75), width: 1.2)
            glowLayer(line, rgb(0x7FA2FF), 5, 0.8, Self.stroked(path, 1.2))
            group.addSublayer(line)
        case .hanabi:
            group.addSublayer(ShellPadArt.shape(path, fill: .clear, stroke: rgb(0xD9A24A, 0.95), width: 1.2))
            let inner = ShellPadArt.shape(path, fill: .clear, stroke: rgb(0xFFE7B0, 0.18), width: 0.6)
            inner.transform = CATransform3DMakeTranslation(0, 1, 0)
            group.addSublayer(inner)
        case .sumie:
            if role == .shoulder || role == .pill {
                group.addSublayer(ShellPadArt.shape(path, fill: .clear, stroke: rgb(0xF3F0E8, 0.92), width: 2))
                let dry = ShellPadArt.shape(path, fill: .clear, stroke: rgb(0xF3F0E8, 0.45), width: 0.7)
                dry.lineDashPattern = [14, 3, 26, 5, 8, 2]
                dry.transform = CATransform3DMakeTranslation(0.9, 1.1, 0)
                group.addSublayer(dry)
            } else if role == .eye {
                group.addSublayer(ShellPadArt.shape(path, fill: .clear, stroke: rgb(0xF3F0E8, 0.7), width: 1.2))
            }
        default:
            if role == .eye || role == .shoulder || role == .pill { group.addSublayer(ShellPadArt.shape(path, fill: .clear, stroke: rgb(0x86C8FF, 0.8), width: 1.2)) }
        }
        return group
    }

    private var armColors: (UIColor, UIColor?) {
        switch skin {
        case .ukiyoe: (rgb(0xF6EEDB, 0.96), rgb(0x1D3461, 0.75))
        case .ryujin: (rgb(0x06261E, 0.72), rgb(0xE8C27A, 0.55))
        case .hoshizora: (rgb(0x0B1035, 0.6), rgb(0xC9D8FF, 0.35))
        case .hanabi: (rgb(0x2A0D11, 0.9), rgb(0xD9A24A, 0.45))
        case .sumie: (rgb(0x2B2B30, 0.0), nil)
        default: (rgb(0x0B1D4A, 0.55), rgb(0x7CC4FF, 0.45))
        }
    }

    private var guideColor: UIColor {
        switch skin {
        case .neon: rgb(0xFF3EB5, 0.55)
        case .ukiyoe: rgb(0x1D3461, 0.35)
        case .ryujin: rgb(0xE8C27A, 0.45)
        case .hoshizora: rgb(0xC9D8FF, 0.45)
        case .hanabi: rgb(0xD9A24A, 0.35)
        case .sumie: rgb(0xF3F0E8, 0.0)
        default: rgb(0x7CC4FF, 0.4)
        }
    }

    private var knobLabel: UIColor {
        switch skin {
        case .neon: rgb(0xD8FFFF)
        case .ukiyoe: rgb(0xF4ECD8)
        case .ryujin: rgb(0x0A3A2C)
        case .hoshizora: rgb(0x1A2050)
        case .hanabi: rgb(0xFFF1D6)
        case .sumie: rgb(0x111111)
        default: rgb(0x0A1C4A)
        }
    }
    private var labelOnBase: UIColor { skin == .neon ? rgb(0xD8FFFF) : tint(nil) }

    private func pressLayer(_ path: UIBezierPath, tint: UIColor) -> CAShapeLayer {
        let fill: UIColor, glow: UIColor?, radius: CGFloat
        switch skin {
        case .neon: fill = tint.withAlphaComponent(0.38); glow = tint; radius = 12
        case .ukiyoe: fill = rgb(0x1D3461, 0.32); glow = nil; radius = 0
        case .ryujin: fill = rgb(0xF5D27A, 0.32); glow = rgb(0xFFD36B); radius = 10
        case .hoshizora: fill = rgb(0x6A4CFF, 0.5); glow = rgb(0x9B7BFF); radius = 11
        case .hanabi: fill = tint.withAlphaComponent(0.32); glow = tint; radius = 10
        case .sumie: fill = rgb(0xF3F0E8, 0.24); glow = nil; radius = 0
        default: fill = rgb(0x5AA9FF, 0.42); glow = rgb(0x3D8BFF); radius = 12
        }
        let layer = ShellPadArt.shape(path, fill: fill, stroke: nil, width: 0)
        if let glow { glowLayer(layer, glow, radius, 1, path.cgPath) }
        layer.isHidden = true
        return layer
    }

    private func glyphLayer(_ path: UIBezierPath, tint: UIColor, width: CGFloat) -> CALayer {
        let group = CALayer()
        switch skin {
        case .neon:
            let tube = ShellPadArt.shape(path, fill: .clear, stroke: tint, width: width)
            glowLayer(tube, tint, 6, 1, Self.stroked(path, width))
            group.addSublayer(tube)
            group.addSublayer(ShellPadArt.shape(path, fill: .clear, stroke: ShellPadArt.mix(.white, tint, 0.75), width: width * 0.38))
        case .ryujin:
            let line = ShellPadArt.shape(path, fill: .clear, stroke: tint, width: width)
            line.shadowColor = UIColor.black.cgColor; line.shadowOpacity = 0.85; line.shadowRadius = 1.5; line.shadowOffset = CGSize(width: 0, height: 1)
            line.shadowPath = Self.stroked(path, width)
            group.addSublayer(line)
        case .sumie:
            group.addSublayer(ShellPadArt.shape(path, fill: .clear, stroke: tint, width: width))
            let dry = ShellPadArt.shape(path, fill: .clear, stroke: tint.withAlphaComponent(0.35), width: width * 0.35)
            dry.transform = CATransform3DMakeTranslation(width * 0.45, width * 0.35, 0)
            group.addSublayer(dry)
        default:
            let line = ShellPadArt.shape(path, fill: .clear, stroke: tint, width: width)
            if let glow = glyphGlow(tint) { glowLayer(line, glow, skin == .kitsunebi ? 7 : 5, 0.95, Self.stroked(path, width)) }
            group.addSublayer(line)
        }
        return group
    }

    private func tube(_ path: UIBezierPath, color: UIColor, width: CGFloat) -> CAShapeLayer {
        let tube = ShellPadArt.shape(path, fill: .clear, stroke: color, width: width)
        glowLayer(tube, color, 7, 1, Self.stroked(path, width))
        let core = ShellPadArt.shape(path, fill: .clear, stroke: ShellPadArt.mix(.white, color, 0.7), width: width * 0.4)
        tube.addSublayer(core)
        return tube
    }

    private func text(_ string: String, size: CGSize, fontSize: CGFloat, color: UIColor) -> CATextLayer {
        let layer = CATextLayer()
        let kern: CGFloat = skin == .neon ? 1.2 : 0.3
        let font = ShellPadArt.fitted(string, size: size, font: font(max(9, fontSize)), kern: kern)
        layer.string = NSAttributedString(string: string, attributes: [.font: font, .foregroundColor: color, .kern: kern])
        layer.alignmentMode = .center
        layer.contentsScale = Self.screenScale
        let height = font.ascender - font.descender
        layer.frame = CGRect(x: 0, y: (size.height - height) / 2, width: size.width, height: height + 2)
        switch skin {
        case .neon, .hoshizora, .kitsunebi:
            layer.shadowColor = (glyphGlow(color) ?? color).cgColor; layer.shadowOpacity = 0.9; layer.shadowRadius = 3; layer.shadowOffset = .zero
        case .ryujin, .hanabi:
            layer.shadowColor = UIColor.black.cgColor; layer.shadowOpacity = 0.8; layer.shadowRadius = 1; layer.shadowOffset = CGSize(width: 0, height: 1)
        default: break
        }
        return layer
    }

    private func glowLayer(_ layer: CALayer, _ color: UIColor, _ radius: CGFloat, _ opacity: Float, _ path: CGPath) {
        layer.shadowColor = color.cgColor; layer.shadowRadius = radius; layer.shadowOpacity = opacity; layer.shadowOffset = .zero; layer.shadowPath = path
    }

    static func stroked(_ path: UIBezierPath, _ width: CGFloat) -> CGPath {
        path.cgPath.copy(strokingWithWidth: max(width, 0.5), lineCap: .round, lineJoin: .round, miterLimit: 4)
    }

    static func flame(width w: CGFloat, height h: CGFloat, color: UIColor, glow: UIColor) -> CAShapeLayer {
        let r = w / 2, c = CGPoint(x: r, y: h - r)
        let path = UIBezierPath()
        path.move(to: CGPoint(x: 0, y: c.y))
        path.addCurve(to: CGPoint(x: w * 0.78, y: 0), controlPoint1: CGPoint(x: -w * 0.05, y: h * 0.38), controlPoint2: CGPoint(x: w * 0.5, y: h * 0.32))
        path.addCurve(to: CGPoint(x: w, y: c.y), controlPoint1: CGPoint(x: w * 0.62, y: h * 0.3), controlPoint2: CGPoint(x: w * 1.05, y: h * 0.42))
        path.addArc(withCenter: c, radius: r, startAngle: 0, endAngle: .pi, clockwise: true)
        path.close()
        let layer = ShellPadArt.shape(path, fill: color.withAlphaComponent(0.7), stroke: nil, width: 0)
        layer.bounds = CGRect(x: 0, y: 0, width: w, height: h)
        layer.shadowColor = glow.cgColor; layer.shadowRadius = w * 0.6; layer.shadowOpacity = 1; layer.shadowOffset = .zero; layer.shadowPath = path.cgPath
        let core = ShellPadArt.shape(UIBezierPath(ovalIn: CGRect(x: c.x - r * 0.5, y: c.y - r * 0.45, width: r, height: r)), fill: UIColor(white: 1, alpha: 0.85), stroke: nil, width: 0)
        layer.addSublayer(core)
        return layer
    }

    private func addAmbientLayers(to container: CALayer, role: Role, size: CGSize, path: UIBezierPath, tint: UIColor) {
        let bounds = CGRect(origin: .zero, size: size)
        func clipped(_ content: CALayer) -> CALayer {
            let holder = CALayer(); holder.frame = bounds
            let mask = CAShapeLayer(); mask.path = path.cgPath; holder.mask = mask
            holder.addSublayer(content)
            container.addSublayer(holder)
            return holder
        }
        switch skin {
        case .ukiyoe where role == .stick || role == .dpad:
            let r = max(6, min(size.width, size.height) * 0.085)
            let wide = CGSize(width: size.width + 2 * r, height: size.height)
            let waves = CALayer()
            waves.frame = CGRect(origin: .zero, size: wide)
            waves.contents = Self.cached("waves|\(Int(wide.width))x\(Int(wide.height))|\(Int(r * 10))") {
                Self.paint(wide) { ctx in
                    let top = role == .dpad ? 0 : size.height * 0.5
                    Self.seigaiha(ctx, rect: CGRect(x: 0, y: top, width: wide.width, height: size.height - top), radius: r,
                                  fill: rgb(0xEFE4CA), line: rgb(0x1D3461, role == .dpad ? 0.42 : 0.5), width: 0.8)
                }
            }
            waves.contentsScale = Self.screenScale
            waves.name = "nw.amb.drift"
            waves.setValue(2 * r, forKey: "nw.dx")
            _ = clipped(waves)
        case .ryujin where role == .face || role == .dpad:
            let band = CAGradientLayer()
            band.frame = CGRect(x: 0, y: -size.height * 0.25, width: size.width * 0.7, height: size.height * 1.5)
            band.colors = [rgb(0xFFFFFF, 0), rgb(0xFFF6D8, 0.42), rgb(0xFFFFFF, 0)].map(\.cgColor)
            band.startPoint = CGPoint(x: 0, y: 0.5); band.endPoint = CGPoint(x: 1, y: 0.5)
            band.transform = CATransform3DMakeRotation(0.35, 0, 0, 1)
            band.name = "nw.amb.sweep"
            band.setValue(size.width, forKey: "nw.dx")
            band.isHidden = !Self.motionAllowed
            _ = clipped(band)
        case .hoshizora where role == .dpad || role == .stick || role == .shoulder:
            let aurora = CAGradientLayer()
            aurora.frame = CGRect(x: 0, y: 0, width: size.width * 2.2, height: size.height)
            aurora.colors = [rgb(0x3DF5B0, 0), rgb(0x3DF5B0, 0.30), rgb(0x7A5CFF, 0.30), rgb(0xFF6EC7, 0.20), rgb(0x3DF5B0, 0.26), rgb(0x3DF5B0, 0)].map(\.cgColor)
            aurora.startPoint = CGPoint(x: 0, y: 0.2); aurora.endPoint = CGPoint(x: 1, y: 0.8)
            aurora.name = "nw.amb.aurora"
            aurora.setValue(size.width * 1.2, forKey: "nw.dx")
            _ = clipped(aurora)
        case .hoshizora where role == .face:
            var random = SeededRandom(UInt64(size.width * 13 + size.height * 7) + UInt64(tint.hashValue & 0xFFFF))
            let stars = UIBezierPath()
            for _ in 0..<3 {
                let p = CGPoint(x: size.width * (0.15 + 0.7 * random.next()), y: size.height * (0.12 + 0.76 * random.next()))
                if hypot(p.x - size.width / 2, p.y - size.height / 2) < size.width * 0.26 { continue }
                let k = 1.6 + random.next() * 1.4
                stars.move(to: CGPoint(x: p.x, y: p.y - k * 1.6))
                stars.addQuadCurve(to: CGPoint(x: p.x + k * 1.6, y: p.y), controlPoint: p)
                stars.addQuadCurve(to: CGPoint(x: p.x, y: p.y + k * 1.6), controlPoint: p)
                stars.addQuadCurve(to: CGPoint(x: p.x - k * 1.6, y: p.y), controlPoint: p)
                stars.addQuadCurve(to: CGPoint(x: p.x, y: p.y - k * 1.6), controlPoint: p)
            }
            let twinkle = ShellPadArt.shape(stars, fill: rgb(0xFFFFFF, 0.95), stroke: nil, width: 0)
            twinkle.name = "nw.amb.twinkle"
            container.addSublayer(twinkle)
        default: break
        }
    }

    private static var cache: [String: CGImage] = [:]
    private static func cached(_ key: String, _ make: () -> CGImage?) -> CGImage? {
        if let image = cache[key] { return image }
        guard let image = make() else { return nil }
        if cache.count > 96 { cache.removeAll() }
        cache[key] = image
        return image
    }
    private static func paint(_ size: CGSize, _ draw: (CGContext) -> Void) -> CGImage? {
        guard size.width >= 1, size.height >= 1 else { return nil }
        let format = UIGraphicsImageRendererFormat()
        format.scale = screenScale; format.opaque = false
        return UIGraphicsImageRenderer(size: size, format: format).image { draw($0.cgContext) }.cgImage
    }
    private static func gradient(_ colors: [UIColor], _ locations: [CGFloat]? = nil) -> CGGradient? {
        CGGradient(colorsSpace: CGColorSpaceCreateDeviceRGB(), colors: colors.map(\.cgColor) as CFArray, locations: locations)
    }

    static func surface(skin: ShellPadSkin, role: Role, size: CGSize, path: CGPath, tint: UIColor) -> CGImage? {
        var r: CGFloat = 0, g: CGFloat = 0, b: CGFloat = 0, a: CGFloat = 0
        tint.getRed(&r, green: &g, blue: &b, alpha: &a)
        let key = "\(skin.rawValue)|\(role.rawValue)|\(Int(size.width * 4))x\(Int(size.height * 4))|\(Int(r * 255))-\(Int(g * 255))-\(Int(b * 255))"
        return cached(key) {
            paint(size) { ctx in
                let rect = CGRect(origin: .zero, size: size)
                var random = SeededRandom(UInt64(size.width * 31 + size.height * 17) &+ UInt64(role.rawValue.count * 977 + skin.rawValue.count * 131))
                ctx.saveGState()
                ctx.addPath(path); ctx.clip()
                switch skin {
                case .neon: neonSurface(ctx, rect, role, tint)
                case .ukiyoe: ukiyoeSurface(ctx, rect, role, &random)
                case .ryujin: ryujinSurface(ctx, rect, role)
                case .hoshizora: skySurface(ctx, rect, role, &random)
                case .hanabi: lacquerSurface(ctx, rect, role, &random)
                case .sumie: inkSurface(ctx, rect, role)
                default: foxSurface(ctx, rect, role)
                }
                ctx.restoreGState()
                if skin == .sumie, role == .face || role == .dpad || role == .stick {
                    let radius = min(size.width, size.height) / 2 - 2.4
                    enso(ctx, center: CGPoint(x: size.width / 2, y: size.height / 2), radius: radius, width: max(2.6, radius * 0.13),
                         start: -1.9 + random.next() * 0.6, sweep: 5.6, color: rgb(0xF3F0E8))
                }
            }
        }
    }

    private static func neonSurface(_ ctx: CGContext, _ rect: CGRect, _ role: Role, _ tint: UIColor) {
        if role == .knob {
            if let g = gradient([rgb(0x2A1145), rgb(0x0B0516)]) {
                ctx.drawRadialGradient(g, startCenter: CGPoint(x: rect.midX - rect.width * 0.15, y: rect.midY - rect.height * 0.2), startRadius: 0,
                                       endCenter: CGPoint(x: rect.midX, y: rect.midY), endRadius: rect.width / 2, options: .drawsAfterEndLocation)
            }
            return
        }
        if let g = gradient([rgb(0x1E0B36, 0.94), rgb(0x0A0517, 0.94), rgb(0x05030C, 0.94)]) {
            ctx.drawLinearGradient(g, start: CGPoint(x: rect.midX, y: rect.minY), end: CGPoint(x: rect.midX, y: rect.maxY), options: [])
        }
        if let g = gradient([tint.withAlphaComponent(0.22), tint.withAlphaComponent(0)]) {
            ctx.drawLinearGradient(g, start: CGPoint(x: rect.midX, y: rect.minY), end: CGPoint(x: rect.midX, y: rect.minY + rect.height * 0.45), options: [])
        }
        ctx.setFillColor(UIColor(white: 1, alpha: 0.045).cgColor)
        for y in stride(from: rect.minY + 1, to: rect.maxY, by: 3) { ctx.fill(CGRect(x: rect.minX, y: y, width: rect.width, height: 0.8)) }
        if role == .stick || role == .dpad {
            ctx.setStrokeColor(rgb(0xFF3EB5, 0.16).cgColor); ctx.setLineWidth(0.6)
            let horizon = rect.midY
            for k in -6...6 {
                ctx.move(to: CGPoint(x: rect.midX + CGFloat(k) * rect.width * 0.03, y: horizon))
                ctx.addLine(to: CGPoint(x: rect.midX + CGFloat(k) * rect.width * 0.22, y: rect.maxY))
            }
            var y = horizon + 2, step: CGFloat = 2
            while y < rect.maxY { ctx.move(to: CGPoint(x: rect.minX, y: y)); ctx.addLine(to: CGPoint(x: rect.maxX, y: y)); step *= 1.45; y += step }
            ctx.strokePath()
        }
    }

    private static func ukiyoeSurface(_ ctx: CGContext, _ rect: CGRect, _ role: Role, _ random: inout SeededRandom) {
        if role == .knob {
            if let g = gradient([rgb(0x3A5E9C), rgb(0x1D3461), rgb(0x0F1E3E)]) {
                ctx.drawRadialGradient(g, startCenter: CGPoint(x: rect.midX - rect.width * 0.18, y: rect.midY - rect.height * 0.22), startRadius: 0,
                                       endCenter: CGPoint(x: rect.midX, y: rect.midY), endRadius: rect.width / 2, options: .drawsAfterEndLocation)
            }
            ctx.setStrokeColor(rgb(0xF4ECD8, 0.35).cgColor); ctx.setLineWidth(0.8)
            for k in [0.34, 0.24, 0.14] as [CGFloat] {
                ctx.addArc(center: CGPoint(x: rect.midX, y: rect.maxY), radius: rect.width * k * 1.4, startAngle: .pi, endAngle: 2 * .pi, clockwise: false)
                ctx.strokePath()
            }
            return
        }
        if let g = gradient([rgb(0xF8F1E0), rgb(0xEFE4CA), rgb(0xE2D1AA)]) {
            ctx.drawRadialGradient(g, startCenter: CGPoint(x: rect.midX, y: rect.midY - rect.height * 0.1), startRadius: 0,
                                   endCenter: CGPoint(x: rect.midX, y: rect.midY), endRadius: max(rect.width, rect.height) * 0.62, options: .drawsAfterEndLocation)
        }
        ctx.setLineWidth(0.5)
        for _ in 0..<Int(rect.width * rect.height / 60) {
            let p = CGPoint(x: rect.width * random.next(), y: rect.height * random.next())
            let a = random.next() * .pi, l = 2 + random.next() * 5
            ctx.setStrokeColor(rgb(0x8B6F45, 0.06 + random.next() * 0.1).cgColor)
            ctx.move(to: p); ctx.addQuadCurve(to: CGPoint(x: p.x + cos(a) * l, y: p.y + sin(a) * l), control: CGPoint(x: p.x + cos(a + 0.6) * l * 0.5, y: p.y + sin(a + 0.6) * l * 0.5))
            ctx.strokePath()
        }
        if role == .face {
            let r = max(4.5, rect.width * 0.11)
            seigaiha(ctx, rect: CGRect(x: 0, y: rect.height * 0.74, width: rect.width, height: rect.height * 0.26), radius: r,
                     fill: rgb(0xEFE4CA), line: rgb(0x1D3461, 0.5), width: 0.7)
        }
    }

    static func seigaiha(_ ctx: CGContext, rect: CGRect, radius r: CGFloat, fill: UIColor, line: UIColor, width: CGFloat) {
        var row = 0, y = rect.minY + r * 0.5
        ctx.setLineWidth(width)
        while y <= rect.maxY + r {
            var x = rect.minX - 2 * r + (row % 2 == 0 ? 0 : r)
            while x <= rect.maxX + 2 * r {
                for (i, k) in [1.0, 0.74, 0.48, 0.22].enumerated() {
                    let rr = r * CGFloat(k)
                    let circle = CGRect(x: x - rr, y: y - rr, width: 2 * rr, height: 2 * rr)
                    if i == 0 { ctx.setFillColor(fill.cgColor); ctx.fillEllipse(in: circle) }
                    ctx.setStrokeColor(line.cgColor); ctx.strokeEllipse(in: circle)
                }
                x += 2 * r
            }
            y += r * 0.5; row += 1
        }
    }

    private static func ryujinSurface(_ ctx: CGContext, _ rect: CGRect, _ role: Role) {
        if role == .knob {
            if let g = gradient([rgb(0xF2FFF8), rgb(0xA8E8CF), rgb(0x3E9C7E), rgb(0x165643)], [0, 0.35, 0.8, 1]) {
                ctx.drawRadialGradient(g, startCenter: CGPoint(x: rect.midX - rect.width * 0.16, y: rect.midY - rect.height * 0.2), startRadius: 0,
                                       endCenter: CGPoint(x: rect.midX, y: rect.midY), endRadius: rect.width / 2, options: .drawsAfterEndLocation)
            }
            return
        }
        if let g = gradient([rgb(0x24976F), rgb(0x0E513E), rgb(0x062A21)]) {
            ctx.drawLinearGradient(g, start: .zero, end: CGPoint(x: rect.maxX, y: rect.maxY), options: [])
        }
        guard role != .eye else { return }
        let r = max(4.5, min(rect.width, rect.height) * (role == .stick ? 0.085 : role == .face ? 0.13 : 0.2))
        var rows: [CGFloat] = []
        var y = rect.minY - r * 0.2
        while y < rect.maxY + r { rows.append(y); y += r * 0.95 }
        for (index, y) in rows.enumerated().reversed() {
            var x = rect.minX - r + (index % 2 == 0 ? 0 : r)
            while x < rect.maxX + r {
                let circle = CGRect(x: x - r, y: y - r, width: 2 * r, height: 2 * r)
                ctx.saveGState()
                ctx.addEllipse(in: circle); ctx.clip()
                if let g = gradient([rgb(0x0B4535), rgb(0x1A7A5C), rgb(0x3CC495)], [0, 0.65, 1]) {
                    ctx.drawLinearGradient(g, start: CGPoint(x: x, y: y - r), end: CGPoint(x: x, y: y + r), options: [])
                }
                ctx.restoreGState()
                ctx.setStrokeColor(rgb(0x9CF7D3, 0.32).cgColor); ctx.setLineWidth(0.7); ctx.strokeEllipse(in: circle)
                ctx.setStrokeColor(rgb(0xF5D27A, 0.22).cgColor); ctx.setLineWidth(0.6)
                ctx.addArc(center: CGPoint(x: x, y: y), radius: r * 0.82, startAngle: 0.35 * .pi, endAngle: 0.65 * .pi, clockwise: false); ctx.strokePath()
                x += 2 * r
            }
        }
        if let g = gradient([rgb(0x021510, 0.62), rgb(0x021510, 0)]) {
            ctx.drawRadialGradient(g, startCenter: CGPoint(x: rect.midX, y: rect.midY), startRadius: 0, endCenter: CGPoint(x: rect.midX, y: rect.midY),
                                   endRadius: max(rect.width, rect.height) * (role == .stick ? 0.32 : 0.48), options: [])
        }
    }

    private static func skySurface(_ ctx: CGContext, _ rect: CGRect, _ role: Role, _ random: inout SeededRandom) {
        if role == .knob {
            if let g = gradient([rgb(0xFBFCFF), rgb(0xD4DBF5), rgb(0x8C98C8)], [0, 0.6, 1]) {
                ctx.drawRadialGradient(g, startCenter: CGPoint(x: rect.midX - rect.width * 0.16, y: rect.midY - rect.height * 0.18), startRadius: 0,
                                       endCenter: CGPoint(x: rect.midX, y: rect.midY), endRadius: rect.width / 2, options: .drawsAfterEndLocation)
            }
            ctx.setFillColor(rgb(0x5A6698, 0.16).cgColor)
            for (x, y, k) in [(0.68, 0.32, 0.12), (0.3, 0.68, 0.09), (0.72, 0.7, 0.07)] as [(CGFloat, CGFloat, CGFloat)] {
                ctx.fillEllipse(in: CGRect(x: rect.width * (x - k), y: rect.height * (y - k), width: rect.width * 2 * k, height: rect.width * 2 * k))
            }
            return
        }
        if let g = gradient([rgb(0x1B2466, 0.95), rgb(0x0C1138, 0.95), rgb(0x05071A, 0.95)]) {
            ctx.drawLinearGradient(g, start: CGPoint(x: rect.midX, y: rect.minY), end: CGPoint(x: rect.midX, y: rect.maxY), options: [])
        }
        if let g = gradient([rgb(0xB9C6FF, 0), rgb(0xB9C6FF, 0.10), rgb(0xB9C6FF, 0)]) {
            ctx.drawLinearGradient(g, start: CGPoint(x: rect.minX, y: rect.minY + rect.height * 0.15), end: CGPoint(x: rect.maxX * 0.7, y: rect.maxY), options: [])
        }
        for _ in 0..<Int(rect.width * rect.height / 55) {
            let p = CGPoint(x: rect.width * random.next(), y: rect.height * random.next())
            let size = 0.35 + pow(random.next(), 3) * 0.9, alpha = 0.25 + random.next() * 0.7
            ctx.setFillColor(rgb(0xFFFFFF, alpha).cgColor)
            ctx.fillEllipse(in: CGRect(x: p.x - size, y: p.y - size, width: 2 * size, height: 2 * size))
        }
    }

    private static func lacquerSurface(_ ctx: CGContext, _ rect: CGRect, _ role: Role, _ random: inout SeededRandom) {
        let colors = role == .knob ? [rgb(0xE0473F), rgb(0x9E1B1F), rgb(0x4A0A0D)] : [rgb(0x43171C), rgb(0x170709), rgb(0x060203)]
        if let g = gradient(colors, [0, 0.55, 1]) {
            ctx.drawRadialGradient(g, startCenter: CGPoint(x: rect.minX + rect.width * 0.35, y: rect.minY + rect.height * 0.3), startRadius: 0,
                                   endCenter: CGPoint(x: rect.midX, y: rect.midY), endRadius: max(rect.width, rect.height) * 0.75, options: .drawsAfterEndLocation)
        }
        if role == .stick {
            let c = CGPoint(x: rect.midX, y: rect.midY), r = rect.width / 2
            for k in 0..<28 {
                let a = CGFloat(k) / 28 * 2 * .pi + 0.05
                let inner = r * 0.18, outer = r * (0.62 + random.next() * 0.22)
                ctx.setStrokeColor(rgb(0xE6B65A, 0.2).cgColor); ctx.setLineWidth(0.7)
                ctx.move(to: CGPoint(x: c.x + cos(a) * inner, y: c.y + sin(a) * inner)); ctx.addLine(to: CGPoint(x: c.x + cos(a) * outer, y: c.y + sin(a) * outer)); ctx.strokePath()
                ctx.setFillColor((k % 2 == 0 ? rgb(0xFFD36B, 0.55) : rgb(0xFF6A5E, 0.45)).cgColor)
                ctx.fillEllipse(in: CGRect(x: c.x + cos(a) * outer - 1, y: c.y + sin(a) * outer - 1, width: 2, height: 2))
            }
        }
        for _ in 0..<Int(max(10, rect.width * rect.height / 120)) {
            let t = random.next(), u = random.next()
            let p = CGPoint(x: rect.width * (0.45 + 0.55 * t), y: rect.height * (0.55 + 0.45 * u))
            let s = 0.3 + random.next() * 0.6
            ctx.setFillColor(rgb(0xE8B85A, 0.18 + random.next() * 0.4).cgColor)
            ctx.fillEllipse(in: CGRect(x: p.x - s, y: p.y - s, width: 2 * s, height: 2 * s))
        }
        if let g = gradient([rgb(0xFFFFFF, 0.2), rgb(0xFFFFFF, 0)]) {
            ctx.saveGState()
            ctx.addEllipse(in: CGRect(x: rect.width * 0.12, y: rect.height * 0.04, width: rect.width * 0.76, height: rect.height * 0.42)); ctx.clip()
            ctx.drawLinearGradient(g, start: CGPoint(x: rect.midX, y: rect.minY), end: CGPoint(x: rect.midX, y: rect.height * 0.46), options: [])
            ctx.restoreGState()
        }
    }

    private static func inkSurface(_ ctx: CGContext, _ rect: CGRect, _ role: Role) {
        if role == .knob {
            if let g = gradient([rgb(0xFAF8F2), rgb(0xD9D5CB), rgb(0x9C978C)], [0, 0.6, 1]) {
                ctx.drawRadialGradient(g, startCenter: CGPoint(x: rect.midX - rect.width * 0.18, y: rect.midY - rect.height * 0.2), startRadius: 0,
                                       endCenter: CGPoint(x: rect.midX, y: rect.midY), endRadius: rect.width / 2, options: .drawsAfterEndLocation)
            }
            return
        }
        ctx.setFillColor(rgb(0x0C0C0E, 0.9).cgColor); ctx.fill(rect)
        if let g = gradient([rgb(0x2C2C31, 0.9), rgb(0x0C0C0E, 0)]) {
            ctx.drawRadialGradient(g, startCenter: CGPoint(x: rect.width * 0.32, y: rect.height * 0.3), startRadius: 0,
                                   endCenter: CGPoint(x: rect.width * 0.32, y: rect.height * 0.3), endRadius: max(rect.width, rect.height) * 0.7, options: [])
        }
        let c = CGPoint(x: rect.midX, y: rect.midY)
        switch role {
        case .stick:
            ctx.setLineWidth(0.7)
            var r = rect.width * 0.3
            while r < rect.width * 0.46 { ctx.setStrokeColor(rgb(0xBDB8AC, 0.24).cgColor); ctx.strokeEllipse(in: CGRect(x: c.x - r, y: c.y - r, width: 2 * r, height: 2 * r)); r += 3.2 }
        case .dpad:
            brush(ctx, from: CGPoint(x: c.x - rect.width * 0.02, y: rect.height * 0.12), to: CGPoint(x: c.x + rect.width * 0.02, y: rect.height * 0.88), width: rect.width * 0.3, color: rgb(0x3C3C42))
            brush(ctx, from: CGPoint(x: rect.width * 0.12, y: c.y + rect.height * 0.02), to: CGPoint(x: rect.width * 0.88, y: c.y - rect.height * 0.02), width: rect.width * 0.3, color: rgb(0x3C3C42))
        default: break
        }
    }

    static func brush(_ ctx: CGContext, from a: CGPoint, to b: CGPoint, width: CGFloat, color: UIColor) {
        let n = 40
        ctx.setLineCap(.round); ctx.setStrokeColor(color.cgColor)
        for i in 0..<n {
            let t0 = CGFloat(i) / CGFloat(n), t1 = CGFloat(i + 1) / CGFloat(n)
            let profile = min(1, t0 / 0.12) * (t0 > 0.7 ? max(0.35, 1 - (t0 - 0.7) / 0.45) : 1)
            ctx.setLineWidth(width * max(0.2, profile))
            ctx.move(to: CGPoint(x: a.x + (b.x - a.x) * t0, y: a.y + (b.y - a.y) * t0))
            ctx.addLine(to: CGPoint(x: a.x + (b.x - a.x) * t1, y: a.y + (b.y - a.y) * t1))
            ctx.strokePath()
        }
    }

    static func enso(_ ctx: CGContext, center c: CGPoint, radius: CGFloat, width: CGFloat, start: CGFloat, sweep: CGFloat, color: UIColor) {
        let n = 140
        func point(_ a: CGFloat, _ r: CGFloat) -> CGPoint { CGPoint(x: c.x + cos(a) * r, y: c.y + sin(a) * r) }
        ctx.setLineCap(.round); ctx.setStrokeColor(color.cgColor)
        for i in 0..<n {
            let t0 = CGFloat(i) / CGFloat(n), t1 = CGFloat(i + 1) / CGFloat(n)
            let profile = min(1, t0 / 0.05) * (0.6 + 0.4 * sin(.pi * min(1, t0 * 1.1))) * (t0 > 0.82 ? max(0.12, (1 - t0) / 0.18) : 1)
            let w = width * max(0.12, profile)
            let r = radius - w / 2 + radius * 0.012 * sin(3 * (start + sweep * t0))
            ctx.setLineWidth(w)
            ctx.move(to: point(start + sweep * t0, r)); ctx.addLine(to: point(start + sweep * t1, r)); ctx.strokePath()
        }
        ctx.setLineWidth(max(0.5, width * 0.12))
        for (offset, from, to) in [(-0.32, 0.55, 0.97), (0.05, 0.62, 0.99), (0.3, 0.5, 0.9)] as [(CGFloat, CGFloat, CGFloat)] {
            ctx.setStrokeColor(color.withAlphaComponent(0.55).cgColor)
            ctx.setLineDash(phase: 0, lengths: [6, 2, 10, 3])
            ctx.addArc(center: c, radius: radius - width * 0.5 + width * offset, startAngle: start + sweep * from, endAngle: start + sweep * to, clockwise: false)
            ctx.strokePath()
        }
        ctx.setLineDash(phase: 0, lengths: [])
    }

    private static func foxSurface(_ ctx: CGContext, _ rect: CGRect, _ role: Role) {
        if role == .knob {
            if let g = gradient([rgb(0xF2FAFF), rgb(0x9CD2FF), rgb(0x3B7FE0), rgb(0x10306E)], [0, 0.3, 0.75, 1]) {
                ctx.drawRadialGradient(g, startCenter: CGPoint(x: rect.midX, y: rect.midY + rect.height * 0.08), startRadius: 0,
                                       endCenter: CGPoint(x: rect.midX, y: rect.midY), endRadius: rect.width / 2, options: .drawsAfterEndLocation)
            }
            return
        }
        if let g = gradient([rgb(0x050A1E, 0.86), rgb(0x0A1838, 0.9)]) {
            ctx.drawLinearGradient(g, start: CGPoint(x: rect.midX, y: rect.minY), end: CGPoint(x: rect.midX, y: rect.maxY), options: [])
        }
        if let g = gradient([rgb(0x3F8CFF, 0.55), rgb(0x3F8CFF, 0)]) {
            ctx.drawRadialGradient(g, startCenter: CGPoint(x: rect.midX, y: rect.maxY + rect.height * 0.1), startRadius: 0,
                                   endCenter: CGPoint(x: rect.midX, y: rect.maxY + rect.height * 0.1), endRadius: max(rect.height * 0.8, rect.width * 0.35), options: [])
        }
        if let g = gradient([rgb(0x48E3FF, 0.26), rgb(0x48E3FF, 0)]) {
            ctx.drawRadialGradient(g, startCenter: CGPoint(x: rect.width * 0.3, y: rect.maxY), startRadius: 0,
                                   endCenter: CGPoint(x: rect.width * 0.3, y: rect.maxY), endRadius: max(rect.height * 0.55, rect.width * 0.25), options: [])
        }
        guard role != .eye else { return }
        let tall = role == .shoulder || role == .pill ? 0.55 : 0.42
        for (x, w, h, alpha) in [(0.26, 0.26, tall * 0.8, 0.22), (0.5, 0.34, tall, 0.28), (0.74, 0.24, tall * 0.7, 0.2)] as [(CGFloat, CGFloat, CGFloat, CGFloat)] {
            let base = CGPoint(x: rect.width * x, y: rect.maxY + 2), half = rect.width * w / 2, top = rect.maxY - rect.height * h
            let tongue = CGMutablePath()
            tongue.move(to: CGPoint(x: base.x - half, y: base.y))
            tongue.addCurve(to: CGPoint(x: base.x + half * 0.35, y: top), control1: CGPoint(x: base.x - half * 0.9, y: base.y - rect.height * h * 0.6), control2: CGPoint(x: base.x - half * 0.2, y: top + rect.height * h * 0.25))
            tongue.addCurve(to: CGPoint(x: base.x + half, y: base.y), control1: CGPoint(x: base.x + half * 0.2, y: top + rect.height * h * 0.35), control2: CGPoint(x: base.x + half * 1.1, y: base.y - rect.height * h * 0.45))
            tongue.closeSubpath()
            ctx.saveGState(); ctx.addPath(tongue); ctx.clip()
            if let g = gradient([rgb(0x9FDcFF, alpha), rgb(0x3F8CFF, alpha * 0.8), rgb(0x3F8CFF, 0)], [0, 0.45, 1]) {
                ctx.drawLinearGradient(g, start: CGPoint(x: base.x, y: base.y), end: CGPoint(x: base.x, y: top), options: [])
            }
            ctx.restoreGState()
        }
    }

    static func startAmbient(in root: CALayer, phase: CGFloat) {
        guard motionAllowed else { return }
        func visit(_ layer: CALayer) {
            if let name = layer.name, name.hasPrefix("nw.amb.") { animate(layer, kind: String(name.dropFirst(7)), phase: phase) }
            layer.sublayers?.forEach(visit)
        }
        visit(root)
    }

    static func stopAmbient(in root: CALayer) {
        func visit(_ layer: CALayer) {
            layer.removeAnimation(forKey: "nw.ambient")
            layer.sublayers?.forEach(visit)
        }
        visit(root)
    }

    static func restAmbient(in root: CALayer) {
        func visit(_ layer: CALayer) {
            if layer.animation(forKey: "nw.ambient") != nil, let shown = layer.presentation() {
                layer.opacity = shown.opacity
                layer.transform = shown.transform
                layer.removeAnimation(forKey: "nw.ambient")
            }
            layer.sublayers?.forEach(visit)
        }
        CATransaction.begin(); CATransaction.setDisableActions(true)
        visit(root)
        CATransaction.commit()
    }

    private static func animate(_ layer: CALayer, kind: String, phase: CGFloat) {
        let dx = layer.value(forKey: "nw.dx") as? CGFloat ?? 0
        let animation: CAAnimation
        switch kind {
        case "flicker":
            let flicker = CAKeyframeAnimation(keyPath: "opacity")
            flicker.values = [1, 1, 0.35, 0.95, 0.55, 1, 1]
            flicker.keyTimes = [0, 0.86, 0.865, 0.875, 0.885, 0.9, 1]
            flicker.calculationMode = .discrete
            flicker.duration = 5 + 4 * Double((phase * 7.3).truncatingRemainder(dividingBy: 1))
            animation = flicker
        case "drift":
            let drift = CABasicAnimation(keyPath: "transform.translation.x")
            drift.fromValue = 0; drift.toValue = -dx; drift.duration = 7
            animation = drift
        case "sweep":
            let sweep = CAKeyframeAnimation(keyPath: "transform.translation.x")
            sweep.values = [-dx * 1.1, dx * 1.5, dx * 1.5]
            sweep.keyTimes = [0, 0.2, 1]
            sweep.timingFunctions = [CAMediaTimingFunction(name: .easeInEaseOut), CAMediaTimingFunction(name: .linear)]
            sweep.duration = 6.5
            sweep.timeOffset = 6.5 - Double(phase) * 1.4
            animation = sweep
            layer.isHidden = false
        case "aurora":
            let aurora = CABasicAnimation(keyPath: "transform.translation.x")
            aurora.fromValue = 0; aurora.toValue = -dx; aurora.duration = 13; aurora.autoreverses = true
            aurora.timingFunction = CAMediaTimingFunction(name: .easeInEaseOut)
            aurora.timeOffset = Double(phase) * 9
            animation = aurora
        case "twinkle":
            let twinkle = CABasicAnimation(keyPath: "opacity")
            twinkle.fromValue = 0.1; twinkle.toValue = 1; twinkle.duration = 1.9 + Double(phase); twinkle.autoreverses = true
            twinkle.timingFunction = CAMediaTimingFunction(name: .easeInEaseOut)
            twinkle.timeOffset = Double(phase) * 5
            animation = twinkle
        case "breath":
            let breath = CABasicAnimation(keyPath: "opacity")
            breath.fromValue = 0.4; breath.toValue = 1; breath.duration = 2.4; breath.autoreverses = true
            breath.timingFunction = CAMediaTimingFunction(name: .easeInEaseOut)
            breath.timeOffset = Double(phase) * 2.4
            animation = breath
        case "wisp":
            let rise = layer.value(forKey: "nw.rise") as? CGFloat ?? 10
            let lag = layer.value(forKey: "nw.lag") as? Double ?? 0
            let move = CABasicAnimation(keyPath: "transform.translation.y"); move.fromValue = rise * 0.3; move.toValue = -rise
            let scale = CABasicAnimation(keyPath: "transform.scale"); scale.fromValue = 0.6; scale.toValue = 1.05
            let fade = CAKeyframeAnimation(keyPath: "opacity"); fade.values = [0, 0.9, 0.7, 0]; fade.keyTimes = [0, 0.25, 0.7, 1]
            let group = CAAnimationGroup(); group.animations = [move, scale, fade]; group.duration = 3.2
            group.timingFunction = CAMediaTimingFunction(name: .easeOut)
            group.timeOffset = (Double(phase) + lag) * 3.2
            animation = group
            layer.opacity = 0
        default: return
        }
        animation.repeatCount = .infinity
        animation.isRemovedOnCompletion = false
        animation.preferredFrameRateRange = kind == "sweep" ? CAFrameRateRange(minimum: 10, maximum: 30, preferred: 30)
            : CAFrameRateRange(minimum: 8, maximum: 15, preferred: 15)
        layer.add(animation, forKey: "nw.ambient")
    }

    static func setPressed(_ layer: CALayer, _ pressed: Bool, name: String = "press", squeeze: Bool = true) {
        layer.sublayers?.first { $0.name == name }?.isHidden = !pressed
        if squeeze { layer.sublayerTransform = pressed ? CATransform3DMakeScale(0.94, 0.94, 1) : CATransform3DIdentity }
    }

    func burst(in host: CALayer, center: CGPoint, radius r: CGFloat, tint: UIColor, outline: CGPath?) {
        let layer: CALayer
        var animations: [(CALayer, CAAnimation)] = []
        func group(_ items: [CAAnimation], _ duration: CFTimeInterval, delay: CFTimeInterval = 0) -> CAAnimationGroup {
            let g = CAAnimationGroup(); g.animations = items; g.duration = duration
            g.timingFunction = CAMediaTimingFunction(name: .easeOut)
            if delay > 0 { g.beginTime = CACurrentMediaTime() + delay; g.fillMode = .backwards }
            return g
        }
        func basic(_ path: String, _ from: Any, _ to: Any) -> CABasicAnimation {
            let a = CABasicAnimation(keyPath: path); a.fromValue = from; a.toValue = to; return a
        }
        switch skin {
        case .neon, .ryujin:
            let color = skin == .ryujin ? rgb(0xFFD36B) : tint
            let ring = CAShapeLayer()
            ring.frame = outline != nil ? host.bounds : CGRect(x: center.x - r, y: center.y - r, width: 2 * r, height: 2 * r)
            let path = outline.map { UIBezierPath(cgPath: $0) } ?? UIBezierPath(ovalIn: CGRect(x: 0, y: 0, width: 2 * r, height: 2 * r))
            ring.path = path.cgPath; ring.fillColor = UIColor.clear.cgColor; ring.strokeColor = color.cgColor; ring.lineWidth = 2.2
            glowLayer(ring, color, 8, 1, Self.stroked(path, 2.2))
            layer = ring
            animations = [(ring, group([basic("transform.scale", 1, 1.35), basic("opacity", 1, 0)], 0.36))]
        case .ukiyoe:
            layer = CALayer(); layer.frame = CGRect(x: center.x - r, y: center.y - r, width: 2 * r, height: 2 * r)
            for (index, color) in [rgb(0x1D3461, 0.85), rgb(0x1D3461, 0.5)].enumerated() {
                let ring = ShellPadArt.shape(UIBezierPath(ovalIn: layer.bounds), fill: .clear, stroke: color, width: 1.6)
                ring.frame = layer.bounds; ring.opacity = 0
                layer.addSublayer(ring)
                animations.append((ring, group([basic("transform.scale", 0.55, 1.55), basic("opacity", 1, 0)], 0.5, delay: Double(index) * 0.1)))
            }
        case .hoshizora, .hanabi:
            layer = CALayer(); layer.frame = CGRect(x: center.x - r, y: center.y - r, width: 2 * r, height: 2 * r)
            let rings: [(count: Int, color: UIColor, from: CGFloat, to: CGFloat, dot: Bool, delay: Double)] = skin == .hanabi
                ? [(14, tint, 0.5, 1.45, false, 0), (10, rgb(0xFFD36B), 0.3, 0.95, true, 0.06)]
                : [(8, rgb(0xFFFFFF), 0.4, 1.4, true, 0), (8, tint, 0.3, 1.0, true, 0.08)]
            for (index, ring) in rings.enumerated() {
                let replicator = CAReplicatorLayer()
                replicator.frame = layer.bounds
                replicator.instanceCount = ring.count
                replicator.instanceTransform = CATransform3DMakeRotation(2 * .pi / CGFloat(ring.count), 0, 0, 1)
                replicator.transform = CATransform3DMakeRotation(index == 0 ? 0 : .pi / CGFloat(ring.count), 0, 0, 1)
                let spark: CAShapeLayer
                if ring.dot {
                    let s: CGFloat = skin == .hoshizora ? 3.2 : 1.6
                    let star = UIBezierPath()
                    if skin == .hoshizora {
                        star.move(to: CGPoint(x: s, y: 0)); star.addQuadCurve(to: CGPoint(x: 2 * s, y: s), controlPoint: CGPoint(x: s, y: s))
                        star.addQuadCurve(to: CGPoint(x: s, y: 2 * s), controlPoint: CGPoint(x: s, y: s)); star.addQuadCurve(to: CGPoint(x: 0, y: s), controlPoint: CGPoint(x: s, y: s))
                        star.addQuadCurve(to: CGPoint(x: s, y: 0), controlPoint: CGPoint(x: s, y: s))
                    } else { star.append(UIBezierPath(ovalIn: CGRect(x: 0, y: 0, width: 2 * s, height: 2 * s))) }
                    spark = ShellPadArt.shape(star, fill: ring.color, stroke: nil, width: 0)
                    spark.bounds = CGRect(x: 0, y: 0, width: 2 * s, height: 2 * s)
                } else {
                    spark = ShellPadArt.shape(UIBezierPath(roundedRect: CGRect(x: 0, y: 0, width: 2, height: r * 0.32), cornerRadius: 1), fill: ring.color, stroke: nil, width: 0)
                    spark.bounds = CGRect(x: 0, y: 0, width: 2, height: r * 0.32)
                }
                spark.position = CGPoint(x: r, y: r - r * ring.from)
                spark.opacity = 0
                spark.shadowColor = ring.color.cgColor; spark.shadowRadius = 3; spark.shadowOpacity = 1; spark.shadowOffset = .zero; spark.shadowPath = spark.path
                replicator.addSublayer(spark)
                layer.addSublayer(replicator)
                let fly = basic("position.y", r - r * ring.from, r - r * ring.to)
                let fade = CAKeyframeAnimation(keyPath: "opacity"); fade.values = [1, 1, 0]; fade.keyTimes = [0, 0.45, 1]
                let shrink = basic("transform.scale", 1.0, 0.4)
                animations.append((spark, group([fly, fade, shrink], skin == .hanabi ? 0.55 : 0.5, delay: ring.delay)))
            }
        case .sumie:
            let rr = r * 1.12
            let ring = CAShapeLayer()
            ring.frame = CGRect(x: center.x - rr, y: center.y - rr, width: 2 * rr, height: 2 * rr)
            let start = -CGFloat.pi / 2 - 0.4
            ring.path = UIBezierPath(arcCenter: CGPoint(x: rr, y: rr), radius: rr, startAngle: start, endAngle: start + 5.7, clockwise: true).cgPath
            ring.fillColor = UIColor.clear.cgColor; ring.strokeColor = rgb(0xF3F0E8, 0.95).cgColor; ring.lineWidth = 3.2; ring.lineCap = .round
            ring.strokeEnd = 0
            layer = ring
            let draw = basic("strokeEnd", 0, 1); draw.duration = 0.2; draw.fillMode = .forwards
            let fade = CAKeyframeAnimation(keyPath: "opacity"); fade.values = [1, 1, 0]; fade.keyTimes = [0, 0.45, 1]
            let thin = basic("lineWidth", 3.6, 1.2)
            let all = group([draw, fade, thin], 0.45)
            all.timingFunction = CAMediaTimingFunction(name: .linear)
            animations = [(ring, all)]
        default:
            let w = r * 0.9
            let flame = Self.flame(width: w, height: w * 1.55, color: rgb(0xA8DCFF, 0.9), glow: rgb(0x3D8BFF))
            flame.position = center
            flame.opacity = 0
            layer = flame
            animations = [(flame, group([basic("transform.translation.y", 0, -r * 1.25), basic("transform.scale", 0.45, 1.1),
                                         { let f = CAKeyframeAnimation(keyPath: "opacity"); f.values = [0.95, 0.85, 0]; f.keyTimes = [0, 0.5, 1]; return f }()], 0.55))]
        }
        let rate = CAFrameRateRange(minimum: 30, maximum: 60, preferred: 60)
        CATransaction.begin()
        CATransaction.setCompletionBlock {
            CATransaction.begin(); CATransaction.setDisableActions(true)
            layer.removeFromSuperlayer()
            CATransaction.commit()
        }
        CATransaction.setDisableActions(true)
        let crossfade = CATransition()
        crossfade.preferredFrameRateRange = rate
        host.add(crossfade, forKey: kCATransition)
        host.addSublayer(layer)
        for (target, animation) in animations {
            animation.isRemovedOnCompletion = false
            if animation.fillMode == .removed { animation.fillMode = .forwards }
            animation.preferredFrameRateRange = rate
            target.add(animation, forKey: "nw.burst")
        }
        CATransaction.commit()
    }
}
