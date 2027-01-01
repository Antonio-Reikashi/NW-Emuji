// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit

enum ShellOpeningReveal {
    enum Kind { case circle, slit, unfold, focus }
    enum Origin { case centre, header }
}

extension ShellOpeningStyle {
    static let signature: [ShellOpeningStyle] = [.needle, .comet, .origami, .ripple, .vortex]

    var revealStart: Double? {
        switch self {
        case .needle: 0.55
        case .comet: 0.58
        case .origami: 0.42
        case .ripple: 0.50
        case .vortex: 0.47
        case .portal: ShellOpeningMotion.portalReveal
        default: nil
        }
    }
    var revealSpan: Double {
        switch self {
        case .origami: 0.42
        case .ripple: 0.40
        default: 0.45
        }
    }
    var revealKind: ShellOpeningReveal.Kind {
        switch self {
        case .needle: .slit
        case .origami: .unfold
        case .ripple: .focus
        default: .circle
        }
    }
    var revealOrigin: ShellOpeningReveal.Origin { self == .comet ? .header : .centre }
    var logoFade: (start: Double, end: Double) { self == .comet ? (0.36, 0.52) : (0.66, 0.84) }
    func logoOpacity(_ p: Double) -> Double { 1 - ShellOpeningMotion.soft(ShellOpeningMotion.segment(p, logoFade.start, logoFade.end)) }

    nonisolated(unsafe) static var landing: CGRect?
    static func header(of card: CGRect) -> CGPoint {
        guard let landing else { return CGPoint(x: card.minX + 28, y: card.minY + 34) }
        return CGPoint(x: card.minX + landing.midX, y: card.minY + landing.midY)
    }
    static var dockedSize: CGFloat { landing.map { max($0.width, $0.height) } ?? 28 }
    func revealPoint(card: CGRect) -> CGPoint {
        revealOrigin == .header ? Self.header(of: card) : CGPoint(x: card.midX, y: card.midY)
    }
}

extension ShellOpeningMotion {
    static func signature(p: Double, style: ShellOpeningStyle, start: CGPoint, startLogo: CGFloat, card: CGRect, instant: Bool) -> State {
        let focal = CGPoint(x: card.midX, y: card.midY)
        let header = ShellOpeningStyle.header(of: card)
        let docked = ShellOpeningStyle.dockedSize
        func state(_ centre: CGPoint, _ size: CGFloat, flip: Double = 0, spin: Double = 0, scale: CGFloat = 1) -> State {
            State(progress: p, logoCenter: centre, logoSize: size, flipY: instant ? 0 : flip, logoRotationZ: instant ? 0 : spin,
                  logoScale: scale, panelRect: card, cornerRadius: 22, panelOpacity: 0, complete: instant || p >= 1)
        }
        switch style {
        case .needle:
            let launch = easeOut(segment(p, 0, 0.34)), dock = smooth(segment(p, 0.70, 1))
            let centre = point(point(start, focal, launch), header, dock)
            let size = mix(mix(startLogo, 128, launch), docked, dock)
            let s = segment(p, 0.08, 0.66)
            let spin = 1080 * easeOut(s) + 16 * exp(-5 * s) * sin(s * .pi * 7)
            let beat = pow(sin(segment(p, 0.48, 0.64) * .pi), 2)
            return state(centre, size, spin: spin, scale: 1 + CGFloat(beat) * 0.12)
        case .comet:
            let s = soft(segment(p, 0, 0.60))
            let centre = cometPoint(s, start: start, card: card)
            let size = mix(startLogo, docked, s) + 46 * CGFloat(sin(s * .pi))
            let land = pow(sin(segment(p, 0.58, 0.74) * .pi), 2)
            return state(centre, size, spin: 720 * s, scale: 1 + CGFloat(land) * 0.18)
        case .origami:
            let move = smooth(segment(p, 0, 0.40)), dock = smooth(segment(p, 0.62, 1))
            let centre = point(point(start, focal, move), header, dock)
            let size = mix(mix(startLogo, 110, move), docked, dock)
            let flip = 180 * smooth(segment(p, 0.14, 0.44)) + 180 * smooth(segment(p, 0.62, 0.86))
            return state(centre, size, flip: flip)
        case .ripple:
            let move = easeOut(segment(p, 0, 0.32)), dock = smooth(segment(p, 0.66, 1))
            let centre = point(point(start, focal, move), header, dock)
            let size = mix(mix(startLogo, 104, move), docked, dock)
            let beats = pow(sin(segment(p, 0.32, 0.44) * .pi), 2) + pow(sin(segment(p, 0.46, 0.58) * .pi), 2)
            return state(centre, size, scale: 1 + CGFloat(beats) * 0.14)
        case .vortex:
            let move = soft(segment(p, 0, 0.42)), dock = smooth(segment(p, 0.64, 1))
            let centre = point(point(start, focal, move), header, dock)
            let size = mix(mix(startLogo, 116, move), docked, dock)
            let spin = 720 * soft(segment(p, 0, 0.5)) + 360 * dock
            let flash = pow(sin(segment(p, 0.42, 0.56) * .pi), 2)
            return state(centre, size, spin: spin, scale: 1 + CGFloat(flash) * 0.24)
        default:
            return state(start, startLogo)
        }
    }

    static func cometPoint(_ s: Double, start: CGPoint, card: CGRect) -> CGPoint {
        let end = ShellOpeningStyle.header(of: card)
        let control = CGPoint(x: card.midX + (start.x - card.midX) * 0.15, y: card.maxY - card.height * 0.08)
        let t = CGFloat(s), u = 1 - t
        return CGPoint(x: u * u * start.x + 2 * u * t * control.x + t * t * end.x,
                       y: u * u * start.y + 2 * u * t * control.y + t * t * end.y)
    }
}

struct ShellOpeningSignatureLight: View {
    let style: ShellOpeningStyle
    let state: ShellOpeningMotion.State
    let start: CGPoint
    let card: CGRect
    let colors: ShellOpeningColors

    private var p: Double { state.progress }
    private typealias M = ShellOpeningMotion

    var body: some View {
        ZStack(alignment: .topLeading) {
            switch style {
            case .needle: needle
            case .comet: comet
            case .origami: origami
            case .ripple: ripple
            case .vortex: vortex
            default: EmptyView()
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        .allowsHitTesting(false)
    }

    @ViewBuilder private var needle: some View {
        let shown = M.soft(M.segment(p, 0.12, 0.30)) * (1 - M.soft(M.segment(p, 0.62, 0.78)))
        let side = state.logoSize * 1.75
        ZStack {
            Circle().strokeBorder(colors.rim.opacity(0.9), lineWidth: 1.2)
            Circle().inset(by: side * 0.12).strokeBorder(colors.glow.opacity(0.35), lineWidth: 0.8)
            ForEach(0..<4, id: \.self) { tick in
                Capsule().fill(colors.glow)
                    .frame(width: 2, height: side * 0.12)
                    .offset(y: -side * 0.44)
                    .rotationEffect(.degrees(Double(tick) * 90))
            }
        }
        .frame(width: side, height: side)
        .rotationEffect(.degrees(-state.logoRotationZ * 0.25))
        .shadow(color: colors.glow.opacity(0.6), radius: 8)
        .opacity(shown)
        .position(state.logoCenter)
        let open = M.easeOut(M.segment(p, 0.52, 0.66))
        Capsule()
            .fill(LinearGradient(colors: [.clear, colors.glow, .white, colors.glow, .clear], startPoint: .leading, endPoint: .trailing))
            .frame(width: card.width * CGFloat(open), height: 2.5)
            .shadow(color: colors.glow, radius: 10)
            .opacity(open > 0 ? 1 - M.soft(M.segment(p, 0.66, 0.86)) : 0)
            .position(x: card.midX, y: card.midY)
    }

    @ViewBuilder private var comet: some View {
        let s = M.soft(M.segment(p, 0, 0.60))
        let flying = p < 0.62
        let trail = 1 - M.soft(M.segment(p, 0.34, 0.50))
        Path { path in
            let steps = 28
            let from = max(0, s - 0.22)
            for k in 0...steps {
                let point = M.cometPoint(from + (s - from) * Double(k) / Double(steps), start: start, card: card)
                if k == 0 { path.move(to: point) } else { path.addLine(to: point) }
            }
        }
        .stroke(LinearGradient(colors: [.clear, colors.petalFrom.opacity(0.6), colors.glow], startPoint: .leading, endPoint: .trailing),
                style: StrokeStyle(lineWidth: max(2, state.logoSize * 0.16), lineCap: .round, lineJoin: .round))
        .blur(radius: 3)
        .opacity(flying ? min(1, s * 6) * trail : 0)
        ForEach(1..<7, id: \.self) { k in
            let ghost = M.cometPoint(max(0, s - Double(k) * 0.03), start: start, card: card)
            Image(uiImage: ShellTheme.compass).resizable().scaledToFit()
                .frame(width: state.logoSize * (1 - CGFloat(k) * 0.1), height: state.logoSize * (1 - CGFloat(k) * 0.1))
                .rotationEffect(.degrees(state.logoRotationZ - Double(k) * 18))
                .opacity(flying ? 0.32 * (1 - Double(k) / 7) * trail : 0)
                .position(ghost)
        }
        let burst = M.segment(p, 0.58, 0.9)
        Circle()
            .strokeBorder(colors.glow.opacity(0.9 * (1 - burst)), lineWidth: 1 + 3 * CGFloat(1 - burst))
            .frame(width: 20 + 180 * CGFloat(M.easeOut(burst)), height: 20 + 180 * CGFloat(M.easeOut(burst)))
            .shadow(color: colors.glow.opacity(0.7 * (1 - burst)), radius: 10)
            .opacity(burst > 0 && burst < 1 ? 1 : 0)
            .position(ShellOpeningStyle.header(of: card))
    }

    @ViewBuilder private var origami: some View {
        let grow = M.smooth(M.segment(p, 0.10, 0.42))
        let fade = 1 - M.soft(M.segment(p, 0.40, 0.52))
        let side = state.logoSize * (1.2 + 0.5 * CGFloat(grow))
        ZStack {
            RoundedRectangle(cornerRadius: side * 0.12, style: .continuous).fill(colors.card)
            RoundedRectangle(cornerRadius: side * 0.12, style: .continuous).strokeBorder(colors.rim, lineWidth: 1.2)
            Rectangle().fill(LinearGradient(colors: [.clear, colors.glow.opacity(0.55), .clear], startPoint: .top, endPoint: .bottom))
                .frame(width: side * 1.3, height: 1.5).rotationEffect(.degrees(45))
        }
        .frame(width: side, height: side)
        .rotationEffect(.degrees(45 * (1 - grow)))
        .rotation3DEffect(.degrees(70 * (1 - grow)), axis: (x: 1, y: 0, z: 0), anchor: .top, perspective: 0.6)
        .shadow(color: .black.opacity(0.35), radius: 8, y: 6)
        .opacity(p > 0.08 ? fade : 0)
        .position(state.logoCenter)
    }

    @ViewBuilder private var ripple: some View {
        let reach = hypot(card.width, card.height) * 0.7
        ForEach(0..<2, id: \.self) { ring in
            let local = M.segment(p, ring == 0 ? 0.36 : 0.50, ring == 0 ? 0.80 : 0.94)
            let radius = 16 + CGFloat(M.easeOut(local)) * reach
            Circle()
                .strokeBorder(ring == 0 ? colors.glow.opacity(0.85 * (1 - local)) : colors.petalFrom.opacity(0.75 * (1 - local)),
                              lineWidth: 1 + 2 * CGFloat(1 - local))
                .frame(width: radius * 2, height: radius * 2)
                .opacity(local > 0 && local < 1 ? 1 : 0)
                .position(x: card.midX, y: card.midY)
        }
        let halo = M.soft(M.segment(p, 0.2, 0.36)) * (1 - M.soft(M.segment(p, 0.62, 0.8)))
        Circle()
            .fill(RadialGradient(colors: [colors.glow.opacity(0.45), .clear], center: .center, startRadius: 0, endRadius: state.logoSize))
            .frame(width: state.logoSize * 2.2, height: state.logoSize * 2.2)
            .blendMode(.screen)
            .opacity(halo)
            .position(state.logoCenter)
    }

    @ViewBuilder private var vortex: some View {
        ForEach(0..<16, id: \.self) { i in
            let pose = Self.inward(i, p: p, centre: state.logoCenter)
            ShellPetalShape()
                .fill(LinearGradient(colors: [colors.petalFrom.opacity(0.95), colors.petalTo.opacity(0.8)], startPoint: .top, endPoint: .bottom))
                .frame(width: pose.side * 0.82, height: pose.side)
                .rotationEffect(.degrees(pose.roll))
                .opacity(pose.opacity)
                .position(pose.centre)
        }
        let flash = pow(sin(M.segment(p, 0.42, 0.56) * .pi), 2)
        Circle()
            .fill(RadialGradient(colors: [Color.white.opacity(0.9), colors.glow.opacity(0.6), .clear], center: .center,
                                 startRadius: 0, endRadius: state.logoSize * 1.4))
            .frame(width: state.logoSize * 2.8, height: state.logoSize * 2.8)
            .blendMode(.screen)
            .opacity(flash)
            .position(state.logoCenter)
        let open = M.segment(p, 0.47, 0.92)
        let reach = hypot(card.width, card.height) * 0.62
        Circle()
            .strokeBorder(AngularGradient(colors: [colors.glow, colors.petalFrom, colors.glow, colors.petalTo, colors.glow], center: .center),
                          lineWidth: 2 + 3 * CGFloat(1 - open))
            .frame(width: CGFloat(M.easeOut(open)) * reach * 2, height: CGFloat(M.easeOut(open)) * reach * 2)
            .shadow(color: colors.glow.opacity(0.8), radius: 12)
            .opacity(open > 0 && open < 1 ? 1 - open * 0.6 : 0)
            .position(x: card.midX, y: card.midY)
    }

    private static func inward(_ i: Int, p: Double, centre: CGPoint) -> (centre: CGPoint, side: CGFloat, roll: Double, opacity: Double) {
        func random(_ salt: Int) -> Double { let n = sin(Double(i) * 91.7 + Double(salt) * 47.3) * 43758.5453; return n - floor(n) }
        let begin = 0.04 + random(1) * 0.12
        let u = M.segment(p, begin, 0.46)
        let theta = random(2) * 2 * .pi + (1 - u) * 3.2
        let radius = CGFloat((150 + random(3) * 130) * pow(1 - u, 1.25))
        let side = CGFloat(13 + random(4) * 9) * CGFloat(0.55 + 0.45 * (1 - u))
        let opacity = u <= 0 ? 0 : M.soft(M.segment(u, 0, 0.2)) * (1 - M.soft(M.segment(u, 0.8, 1)))
        return (CGPoint(x: centre.x + cos(theta) * radius, y: centre.y + sin(theta) * radius * 0.85), side,
                theta * 180 / .pi + 90, opacity * 0.9)
    }
}

@MainActor enum ShellOpeningCardReveal {
    static func reveal(_ card: UIView, style: ShellOpeningStyle, from point: CGPoint, duration: TimeInterval) {
        guard card.alpha < 1 else { return }
        let b = card.bounds
        let time = max(0.18, duration)
        switch style.revealKind {
        case .circle:
            let reach = [CGPoint(x: b.minX, y: b.minY), CGPoint(x: b.maxX, y: b.minY), CGPoint(x: b.minX, y: b.maxY), CGPoint(x: b.maxX, y: b.maxY)]
                .map { hypot($0.x - point.x, $0.y - point.y) }.max() ?? max(b.width, b.height)
            mask(card, from: UIBezierPath(arcCenter: point, radius: 1, startAngle: 0, endAngle: .pi * 2, clockwise: true).cgPath,
                 to: UIBezierPath(arcCenter: point, radius: reach + 2, startAngle: 0, endAngle: .pi * 2, clockwise: true).cgPath, time: time)
        case .slit:
            mask(card, from: UIBezierPath(rect: CGRect(x: 0, y: point.y - 1, width: b.width, height: 2)).cgPath,
                 to: UIBezierPath(rect: b.insetBy(dx: 0, dy: -2)).cgPath, time: time)
        case .unfold:
            var fold = CATransform3DIdentity
            fold.m34 = -1 / 900
            fold = CATransform3DTranslate(fold, 0, -b.height / 2, 0)
            fold = CATransform3DRotate(fold, -.pi / 2 * 0.98, 1, 0, 0)
            fold = CATransform3DTranslate(fold, 0, b.height / 2, 0)
            card.alpha = 1
            let spring = CASpringAnimation(keyPath: "transform")
            spring.fromValue = NSValue(caTransform3D: fold)
            spring.toValue = NSValue(caTransform3D: CATransform3DIdentity)
            spring.damping = 14; spring.stiffness = 140; spring.mass = 1
            spring.duration = max(time, spring.settlingDuration * 0.8)
            card.layer.add(spring, forKey: "nw.unfold")
        case .focus:
            card.transform = CGAffineTransform(scaleX: 0.93, y: 0.93)
            UIView.animate(withDuration: time, delay: 0, usingSpringWithDamping: 0.86, initialSpringVelocity: 0.4) {
                card.alpha = 1
                card.transform = .identity
            }
        }
    }

    private static func mask(_ card: UIView, from: CGPath, to: CGPath, time: TimeInterval) {
        let shape = CAShapeLayer()
        shape.path = to
        card.layer.mask = shape
        card.alpha = 1
        CATransaction.begin()
        CATransaction.setCompletionBlock { [weak card] in card?.layer.mask = nil }
        let grow = CABasicAnimation(keyPath: "path")
        grow.fromValue = from
        grow.toValue = to
        grow.duration = time
        grow.timingFunction = CAMediaTimingFunction(controlPoints: 0.2, 0.9, 0.25, 1)
        shape.add(grow, forKey: "nw.reveal")
        CATransaction.commit()
    }
}

struct ShellOpeningPreviewReveal: ViewModifier {
    let style: ShellOpeningStyle
    let revealed: Bool
    let origin: CGPoint
    let size: CGSize

    func body(content: Content) -> some View {
        let reach = hypot(size.width, size.height) * 1.05
        switch style.revealKind {
        case .circle:
            content.mask(alignment: .topLeading) {
                Circle().frame(width: reach * 2, height: reach * 2).scaleEffect(revealed ? 1 : 0.001).position(origin)
            }
        case .slit:
            content.mask { Rectangle().scaleEffect(x: 1, y: revealed ? 1 : 0.004, anchor: UnitPoint(x: 0.5, y: origin.y / max(1, size.height))) }
        case .unfold:
            content.rotation3DEffect(.degrees(revealed ? 0 : -88), axis: (x: 1, y: 0, z: 0), anchor: .top, perspective: 0.7)
                .opacity(revealed ? 1 : 0)
        case .focus:
            content.scaleEffect(revealed ? 1 : 0.93).opacity(revealed ? 1 : 0).blur(radius: revealed ? 0 : 12)
        }
    }
}
