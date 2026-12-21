// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit

enum ShellOpeningStyle: String, CaseIterable, Identifiable {
    case needle, comet, origami, ripple, vortex, portal, arc, bloom, sail, classic, none

    static let preferenceKey = "nw.study.openingStyle"
    static let defaultStyle: Self = .needle
    static var stored: Self { Self(rawValue: UserDefaults.standard.string(forKey: preferenceKey) ?? "") ?? defaultStyle }

    var id: String { rawValue }
    var isAnimated: Bool { self != .none }
    var showsPetals: Bool { ![.needle, .comet, .origami, .ripple].contains(self) }
    var title: String {
        switch self {
        case .needle: "Ago magnetico"
        case .comet: "Cometa"
        case .origami: "Origami"
        case .ripple: "Increspatura"
        case .vortex: "Vortice di sakura"
        case .portal: "Portale"
        case .arc: "A · Arco"
        case .bloom: "B · Fioritura"
        case .sail: "C · Vela"
        case .classic: "D · Battito"
        case .none: "Nessuna animazione"
        }
    }
    var description: String {
        switch self {
        case .needle: "La bussola vola al centro, l'ago gira e si ferma a nord, e la scheda si apre da una linea di luce."
        case .comet: "La bussola attraversa lo schermo con una coda luminosa e atterra nell'intestazione: la scheda sboccia da lì."
        case .origami: "Un foglio si piega fuori dalla bussola e la scheda si dispiega dal bordo superiore, come carta."
        case .ripple: "Due battiti della bussola mandano onde sullo schermo e la scheda emerge morbida, a fuoco."
        case .vortex: "I petali turbinano dentro la bussola, un lampo, poi esplodono e la scheda si apre in un anello di luce."
        case .portal: "La bussola si stacca dal suo pulsante vorticando, un anello di luce si espande e il browser di studio si apre dal centro della bussola."
        case .arc: "Il logo ruota e segue un arco, con una scia di petali."
        case .bloom: "Il logo ruota e la scheda fiorisce dietro la bussola centrale."
        case .sail: "Un giro in 3D distende la scheda come una vela."
        case .classic: "Logo, flip orizzontale, battito di petali soffusi e apertura della scheda."
        case .none: "La scheda si apre subito, senza flip né petali."
        }
    }
}

enum ShellOpeningTiming {
    static let speedKey = "nw.study.openingSpeed"
    static let hasOpenedKey = "nw.study.hasCompletedOpening"
    static let baseDuration: TimeInterval = 1.4
    static let initialDuration: TimeInterval = baseDuration
    static let speedRange: ClosedRange<Double> = 0.5...3
    static let range: ClosedRange<TimeInterval> = 0.2...3

    static var speed: Double {
        let value = (UserDefaults.standard.object(forKey: speedKey) as? NSNumber)?.doubleValue ?? 1
        return value.isFinite ? min(speedRange.upperBound, max(speedRange.lowerBound, value)) : 1
    }
    static var current: TimeInterval { bounded(baseDuration / speed) }
    static func label(_ speed: Double) -> String {
        switch speed {
        case ..<0.75: L("Rallentatore")
        case ..<1.25: L("Normale")
        case ..<2: L("Veloce")
        default: L("Fulminea")
        }
    }
    static func bounded(_ value: TimeInterval) -> TimeInterval {
        value.isFinite ? min(range.upperBound, max(range.lowerBound, value)) : initialDuration
    }
}

@MainActor enum ShellStudyOrigin {
    static var compass: CGRect?
}

struct ShellOpeningColors {
    var card: Color, rim: Color, petalFrom: Color, petalTo: Color, glow: Color
    @MainActor static var current: ShellOpeningColors {
        let petals = ShellTheme.petalColors
        return ShellOpeningColors(card: ShellTheme.panel, rim: ShellTheme.gold.opacity(0.55),
                                  petalFrom: petals.0, petalTo: petals.1, glow: ShellTheme.heroAccent)
    }
}

enum ShellOpeningMotion {
    static let finalLogoSize: CGFloat = 68

    struct State {
        let progress: Double
        let logoCenter: CGPoint
        let logoSize: CGFloat
        let flipY: Double
        let logoRotationZ: Double
        let logoScale: CGFloat
        let panelRect: CGRect
        let cornerRadius: CGFloat
        let panelOpacity: Double
        let complete: Bool
    }

    static func sample(elapsed: TimeInterval, duration: TimeInterval, style: ShellOpeningStyle, canvas: CGSize,
                       start: CGPoint, startLogo: CGFloat, card: CGRect, instant: Bool) -> State {
        let p = instant ? 1 : clamp(max(0, elapsed) / ShellOpeningTiming.bounded(duration))
        let focal = CGPoint(x: canvas.width / 2, y: canvas.height / 2)
        let header = CGPoint(x: style == .bloom || style == .classic ? card.midX : card.minX + 55, y: card.minY + 40)
        if ShellOpeningStyle.signature.contains(style) {
            return signature(p: p, style: style, start: start, startLogo: startLogo, card: card, instant: instant)
        }
        if style == .portal {
            return portal(p: p, start: start, startLogo: startLogo, card: card, instant: instant)
        }
        if style != .classic {
            return previous(p: p, style: style, initial: start, startLogo: startLogo, focal: focal, header: header, card: card, instant: instant)
        }
        let entry = smooth(segment(p, 0, 0.18))
        let flip = smooth(segment(p, 0.18, 0.50))
        let opening = smooth(segment(p, 0.58, 1))
        let pulse = pow(sin(segment(p, 0.50, 0.66) * .pi), 2)
        let center = point(point(start, focal, entry), header, opening)
        let logo = mix(mix(startLogo, 132, entry), finalLogoSize * 0.6, opening)
        let width = mix(64, card.width, opening), height = mix(64, card.height, opening)
        let panelCenter = point(focal, CGPoint(x: card.midX, y: card.midY), opening)
        return State(progress: p, logoCenter: center, logoSize: logo, flipY: instant ? 0 : 360 * flip, logoRotationZ: 0,
                     logoScale: 1 + CGFloat(pulse) * 0.12,
                     panelRect: CGRect(x: panelCenter.x - width / 2, y: panelCenter.y - height / 2, width: width, height: height),
                     cornerRadius: mix(32, 22, opening), panelOpacity: p > 0.58 ? 1 : 0, complete: instant || p >= 1)
    }

    static let portalReveal = 0.46
    private static func portal(p: Double, start: CGPoint, startLogo: CGFloat, card: CGRect, instant: Bool) -> State {
        let focal = CGPoint(x: card.midX, y: card.midY)
        let header = CGPoint(x: card.minX + 34, y: card.minY + 30)
        let launch = easeOut(segment(p, 0, 0.42))
        let settle = smooth(segment(p, 0.62, 1))
        var center = point(start, focal, launch)
        center.x += 46 * CGFloat(sin(launch * .pi)) * (start.x > focal.x ? 1 : -1)
        center.y -= 30 * CGFloat(sin(launch * .pi))
        center = point(center, header, settle)
        let swell = pow(sin(segment(p, 0.36, 0.62) * .pi), 2)
        let logo = mix(mix(startLogo, 120, launch), 36, settle)
        let spin = 720 * easeOut(segment(p, 0, 0.62)) + 180 * settle
        return State(progress: p, logoCenter: center, logoSize: logo, flipY: instant ? 0 : 360 * smooth(segment(p, 0.5, 0.75)),
                     logoRotationZ: instant ? 0 : spin, logoScale: 1 + CGFloat(swell) * 0.28,
                     panelRect: card, cornerRadius: 22, panelOpacity: 0, complete: instant || p >= 1)
    }

    private static func previous(p: Double, style: ShellOpeningStyle, initial: CGPoint, startLogo: CGFloat, focal: CGPoint,
                                 header: CGPoint, card: CGRect, instant: Bool) -> State {
        let entry = soft(segment(p, 0, 0.25))
        let spin = soft(segment(p, 0.11, 0.64))
        let opening = soft(segment(p, 0.33, 0.94))
        let settle = soft(segment(p, 0.38, 1))
        let pulse = pow(sin(segment(p, 0.26, 0.45) * .pi), 2)
        var entering = point(initial, focal, entry)
        entering.y += 25 * sin(entry * .pi)
        var center = point(entering, header, settle)
        if style == .arc { center.y -= 39 * sin(settle * .pi) }
        if style == .sail { center.x += 27 * sin(settle * .pi); center.y -= 12 * sin(settle * .pi) }
        let logo = mix(mix(startLogo, 132, entry), finalLogoSize * 0.6, settle)
        let seed = CGSize(width: style == .sail ? 28 : 76, height: 76)
        let heightProgress = style == .sail ? easeOut(segment(p, 0.45, 0.97)) : opening
        let width = mix(seed.width, card.width, opening), height = mix(seed.height, card.height, heightProgress)
        let seedCenter = CGPoint(x: center.x + (style == .sail ? 15 : 0), y: center.y + (style == .sail ? 10 : 0))
        let panelCenter = point(seedCenter, CGPoint(x: card.midX, y: card.midY), opening)
        return State(progress: p, logoCenter: center, logoSize: logo,
                     flipY: instant ? 0 : (style == .sail ? 360 * spin : 18 * sin(spin * 2 * .pi)),
                     logoRotationZ: instant ? 0 : (style == .sail ? 12 * sin(spin * .pi) : 360 * spin),
                     logoScale: 1 + CGFloat(pulse) * 0.13,
                     panelRect: CGRect(x: panelCenter.x - width / 2, y: panelCenter.y - height / 2, width: width, height: height),
                     cornerRadius: mix(40, 22, opening), panelOpacity: soft(segment(p, 0.26, 0.34)), complete: instant || p >= 1)
    }

    static func clamp(_ t: Double) -> Double { min(1, max(0, t)) }
    static func segment(_ t: Double, _ a: Double, _ b: Double) -> Double { clamp((t - a) / (b - a)) }
    static func smooth(_ t: Double) -> Double { t * t * t * (t * (t * 6 - 15) + 10) }
    static func soft(_ t: Double) -> Double { t * t * (3 - 2 * t) }
    static func easeOut(_ t: Double) -> Double { 1 - pow(1 - t, 4) }
    static func mix(_ a: CGFloat, _ b: CGFloat, _ t: Double) -> CGFloat { a + (b - a) * CGFloat(t) }
    static func point(_ a: CGPoint, _ b: CGPoint, _ t: Double) -> CGPoint { CGPoint(x: mix(a.x, b.x, t), y: mix(a.y, b.y, t)) }
}

enum ShellPetalMotion {
    static let count = 22
    struct Pose { let center: CGPoint; let side: CGFloat; let opacity: Double; let roll: Double; let flipY: Double; let blur: CGFloat; let tint: Double }

    static func sample(index i: Int, progress p: Double, style: ShellOpeningStyle, origin: CGPoint) -> Pose {
        let near = i < 14
        let side = CGFloat(near ? 20 + random(i, 3) * 8 : 14 + random(i, 3) * 5)
        let soft = style == .classic
        let blur = soft ? CGFloat(0.3 + random(i, 10) * 0.4) : 0
        let contact = style == .vortex ? 0.47 + random(i, 5) * 0.03
            : style == .portal ? ShellOpeningMotion.portalReveal + random(i, 5) * 0.03
            : soft ? 0.58 + random(i, 5) * 0.02 : 0.355 + random(i, 5) * 0.025
        guard style.isAnimated, p > contact else {
            return Pose(center: origin, side: side, opacity: 0, roll: 0, flipY: 0, blur: blur, tint: random(i, 15))
        }
        let u = min(1, max(0, (p - contact) / (1 - contact)))
        let drag = 2.1 + random(i, 12) * 1.2
        let flight = (1 - exp(-drag * u)) / (1 - exp(-drag))
        let angle = random(i, 1) * 2 * .pi
        let radial = flight * (110 + random(i, 6) * 110)
        let tangential = flight * (30 + random(i, 7) * 50) * (i % 3 == 0 ? -1 : 1)
        let phase = random(i, 4) * 2 * .pi
        let breeze = sin(u * 4.2 + phase) * u * (5 + random(i, 2) * 7)
        let gravity = u * u * (24 + random(i, 13) * 34)
        let dx = cos(angle) * radial - sin(angle) * tangential + breeze
        let dy = sin(angle) * radial * 0.72 + cos(angle) * tangential * 0.62 + gravity
        let fade = ShellOpeningMotion.soft(ShellOpeningMotion.segment(u, 0, 0.12)) * (1 - ShellOpeningMotion.soft(ShellOpeningMotion.segment(u, 0.5, 1)))
        let roll = random(i, 14) * 360 + flight * (80 + random(i, 8) * 90) * (i % 2 == 0 ? 1 : -1)
        let flutter = sin(u * 7.2 + phase) * (38 + random(i, 9) * 17) * (1 - exp(-u * 9))
        return Pose(center: CGPoint(x: origin.x + dx, y: origin.y + dy), side: side, opacity: fade * (near ? 0.92 : 0.7),
                    roll: roll, flipY: flutter, blur: blur, tint: random(i, 15))
    }

    private static func random(_ index: Int, _ salt: Int) -> Double {
        let n = sin(Double(index) * 127.1 + Double(salt) * 311.7) * 43758.5453
        return n - floor(n)
    }
}

struct ShellPetalShape: Shape {
    func path(in r: CGRect) -> Path {
        var path = Path()
        let w = r.width, h = r.height
        path.move(to: CGPoint(x: r.midX, y: r.maxY))
        path.addCurve(to: CGPoint(x: r.minX + w * 0.30, y: r.minY + h * 0.02),
                      control1: CGPoint(x: r.minX - w * 0.05, y: r.minY + h * 0.70), control2: CGPoint(x: r.minX + w * 0.02, y: r.minY + h * 0.10))
        path.addQuadCurve(to: CGPoint(x: r.midX, y: r.minY + h * 0.16), control: CGPoint(x: r.midX - w * 0.06, y: r.minY))
        path.addQuadCurve(to: CGPoint(x: r.maxX - w * 0.30, y: r.minY + h * 0.02), control: CGPoint(x: r.midX + w * 0.06, y: r.minY))
        path.addCurve(to: CGPoint(x: r.midX, y: r.maxY),
                      control1: CGPoint(x: r.maxX - w * 0.02, y: r.minY + h * 0.10), control2: CGPoint(x: r.maxX + w * 0.05, y: r.minY + h * 0.70))
        path.closeSubpath()
        return path
    }
}

struct ShellStudyOpeningView: View {
    let style: ShellOpeningStyle
    let duration: TimeInterval
    let canvas: CGSize
    let start: CGPoint
    let startLogo: CGFloat
    let card: CGRect
    let colors: ShellOpeningColors
    let onCompleted: () -> Void
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @State private var started = Date()
    @State private var finished = false

    private var instant: Bool { reduceMotion || !style.isAnimated }

    var body: some View {
        TimelineView(.animation(minimumInterval: 1.0 / 60, paused: finished || instant)) { context in
            let elapsed = finished ? duration : context.date.timeIntervalSince(started)
            draw(ShellOpeningMotion.sample(elapsed: elapsed, duration: duration, style: style, canvas: canvas,
                                           start: start, startLogo: startLogo, card: card, instant: instant))
        }
        .frame(width: canvas.width, height: canvas.height)
        .allowsHitTesting(false)
        .accessibilityHidden(true)
        .task {
            if !instant { try? await Task.sleep(nanoseconds: UInt64(ShellOpeningTiming.bounded(duration) * 1_000_000_000)) }
            finished = true
            onCompleted()
        }
    }

    private func draw(_ state: ShellOpeningMotion.State) -> some View {
        ZStack(alignment: .topLeading) {
            RoundedRectangle(cornerRadius: state.cornerRadius, style: .continuous)
                .fill(colors.card)
                .overlay(RoundedRectangle(cornerRadius: state.cornerRadius, style: .continuous).strokeBorder(colors.rim, lineWidth: 1))
                .frame(width: state.panelRect.width, height: state.panelRect.height)
                .shadow(color: .black.opacity(0.45), radius: min(30, max(0, (state.panelRect.width - 64) / 18)), y: 10)
                .position(x: state.panelRect.midX, y: state.panelRect.midY)
                .opacity(state.panelOpacity)
            if ShellOpeningStyle.signature.contains(style) && !instant && !state.complete {
                ShellOpeningSignatureLight(style: style, state: state, start: start, card: card, colors: colors)
            }
            if style.isAnimated && !reduceMotion && !state.complete && style.showsPetals {
                ForEach(0..<ShellPetalMotion.count, id: \.self) { index in
                    let pose = ShellPetalMotion.sample(index: index, progress: state.progress, style: style,
                                                       origin: style == .portal ? CGPoint(x: card.midX, y: card.midY)
                                                                                : CGPoint(x: canvas.width / 2, y: canvas.height / 2))
                    ShellPetalShape()
                        .fill(LinearGradient(colors: [colors.petalFrom.opacity(0.95), colors.petalTo.opacity(0.85 - pose.tint * 0.3)],
                                             startPoint: .top, endPoint: .bottom))
                        .frame(width: pose.side * 0.82, height: pose.side)
                        .rotationEffect(.degrees(pose.roll))
                        .rotation3DEffect(.degrees(pose.flipY), axis: (x: 0, y: 1, z: 0))
                        .blur(radius: pose.blur)
                        .shadow(color: colors.glow.opacity(0.35), radius: 2)
                        .opacity(pose.opacity)
                        .position(pose.center)
                }
            }
            if style == .portal && !instant && !state.complete { portalLight(state) }
            Image(uiImage: ShellTheme.compass).resizable().scaledToFit()
                .frame(width: state.logoSize, height: state.logoSize)
                .scaleEffect(state.logoScale)
                .rotationEffect(.degrees(state.logoRotationZ))
                .rotation3DEffect(.degrees(state.flipY), axis: (x: 0, y: 1, z: 0), perspective: 0.65)
                .shadow(color: colors.glow.opacity(0.5), radius: 10)
                .position(state.logoCenter)
                .opacity(state.complete ? 0 : 1)
        }
        .frame(width: canvas.width, height: canvas.height)
    }

    @ViewBuilder private func portalLight(_ state: ShellOpeningMotion.State) -> some View {
        let charge = ShellOpeningMotion.segment(state.progress, 0.12, ShellOpeningMotion.portalReveal)
        Circle()
            .fill(RadialGradient(colors: [colors.glow.opacity(0.7 * charge), colors.petalFrom.opacity(0.25 * charge), .clear],
                                 center: .center, startRadius: 0, endRadius: state.logoSize * 1.2))
            .frame(width: state.logoSize * 2.4, height: state.logoSize * 2.4)
            .position(state.logoCenter)
            .blendMode(.screen)
        let wave = ShellOpeningMotion.segment(state.progress, ShellOpeningMotion.portalReveal, 1)
        let reach = hypot(card.width, card.height) * 0.62
        ForEach(0..<3, id: \.self) { ring in
            let local = ShellOpeningMotion.segment(wave, Double(ring) * 0.14, 1)
            let radius = 18 + CGFloat(ShellOpeningMotion.easeOut(local)) * reach
            Circle()
                .strokeBorder(ring == 1 ? colors.petalFrom.opacity(0.85 * (1 - local)) : colors.glow.opacity(0.9 * (1 - local)),
                              lineWidth: 1 + 4 * CGFloat(1 - local))
                .frame(width: radius * 2, height: radius * 2)
                .shadow(color: colors.glow.opacity(0.7 * (1 - local)), radius: 14)
                .position(x: card.midX, y: card.midY)
                .opacity(local > 0 && local < 1 ? 1 : 0)
        }
    }
}

struct ShellOpeningSettings: View {
    @AppStorage(ShellOpeningStyle.preferenceKey) private var raw = ShellOpeningStyle.defaultStyle.rawValue
    @AppStorage(ShellOpeningTiming.speedKey) private var speed = 1.0
    private var style: ShellOpeningStyle { ShellOpeningStyle(rawValue: raw) ?? .classic }

    var body: some View {
        Section {
            ShellPicker("Apertura della scheda", selection: $raw) {
                Section("Firme") {
                    ForEach(ShellOpeningStyle.signature) { Text(LocalizedStringKey($0.title)).tag($0.rawValue) }
                }
                Section("Classiche") {
                    ForEach(ShellOpeningStyle.allCases.filter { !ShellOpeningStyle.signature.contains($0) }) {
                        Text(LocalizedStringKey($0.title)).tag($0.rawValue)
                    }
                }
            }
            Text(LocalizedStringKey(style.description)).font(.footnote).foregroundStyle(.secondary)
            if style.isAnimated {
                ShellSliderRow("Velocità", value: "\(ShellOpeningTiming.label(speed)) · " + String(format: "%.1f s", ShellOpeningTiming.bounded(ShellOpeningTiming.baseDuration / speed)),
                               position: $speed, in: ShellOpeningTiming.speedRange, step: 0.1)
            }
            Button("Prova questa apertura") { ShellOpeningPreview.present(style: style) }
        } header: { Text("Animazione di apertura") } footer: { ShellFootnote("Le animazioni usano i colori del tema dell'app.") }
    }
}

struct ShellOpeningPreview: View {
    static let loops = 3
    let style: ShellOpeningStyle
    let close: () -> Void
    @State private var run = 0
    @State private var revealed = false
    @State private var finished = false
    @State private var started = Date()

    @MainActor static func present(style: ShellOpeningStyle) {
        guard let host = UIApplication.shared.shellTopController else { return }
        var controller: UIViewController?
        let view = ShellOpeningPreview(style: style) { controller?.dismiss(animated: true) }
        let hosting = UIHostingController(rootView: view)
        hosting.modalPresentationStyle = .overFullScreen
        hosting.modalTransitionStyle = .crossDissolve
        hosting.view.backgroundColor = .clear
        controller = hosting
        host.present(hosting, animated: true)
    }

    private var duration: TimeInterval { ShellOpeningTiming.current }

    var body: some View {
        GeometryReader { geo in
            let card = geo.size.width > geo.size.height
                ? CGRect(x: geo.size.width * 0.5, y: 16, width: geo.size.width * 0.46, height: geo.size.height - 32)
                : CGRect(x: 8, y: geo.size.height * 0.36, width: geo.size.width - 16, height: geo.size.height * 0.5)
            let start = CGPoint(x: geo.size.width - 40, y: geo.safeAreaInsets.top + 34)
            let origin = style.revealStart != nil ? style.revealPoint(card: card) : CGPoint(x: card.minX + 55, y: card.minY + 40)
            ZStack(alignment: .topLeading) {
                ShellTheme.stage.opacity(0.97).ignoresSafeArea()
                ShellWayfinderButton(size: 34) {}
                    .allowsHitTesting(false)
                    .position(start)
                RoundedRectangle(cornerRadius: 22, style: .continuous).fill(ShellTheme.panel)
                    .overlay(RoundedRectangle(cornerRadius: 22, style: .continuous).strokeBorder(ShellTheme.gold.opacity(0.4), lineWidth: 1))
                    .overlay(VStack(spacing: 6) {
                        Text("Scheda di studio").font(ShellTheme.display(19)).foregroundStyle(ShellTheme.ink)
                        Text(verbatim: "日本語を勉強しよう").font(.system(size: 15)).foregroundStyle(ShellTheme.muted)
                    })
                    .frame(width: card.width, height: card.height)
                    .modifier(ShellOpeningPreviewReveal(style: style, revealed: revealed,
                                                        origin: CGPoint(x: origin.x - card.minX, y: origin.y - card.minY), size: card.size))
                    .offset(x: card.minX, y: card.minY)
                ShellStudyOpeningView(style: style, duration: duration, canvas: geo.size, start: start, startLogo: 28,
                                      card: card, colors: .current) { completed() }
                    .id(run)
                VStack(spacing: 12) {
                    Spacer()
                    progress
                    HStack(spacing: 10) {
                        ShellOutlineButton(title: "Ripeti", symbol: "arrow.counterclockwise") { restart() }
                            .opacity(finished ? 1 : 0.4).disabled(!finished)
                        ShellGoldButton(title: "Chiudi", symbol: "xmark") { close() }
                    }
                }
                .padding(16)
                .frame(maxWidth: .infinity)
            }
        }
        .onAppear { begin() }
    }

    private var progress: some View {
        VStack(spacing: 6) {
            TimelineView(.animation(paused: finished)) { context in
                let elapsed = context.date.timeIntervalSince(started)
                HStack(spacing: 6) {
                    ForEach(0..<Self.loops, id: \.self) { index in
                        let fill = index < run ? 1 : index > run ? 0 : (finished ? 1 : min(1, elapsed / (duration + 0.7)))
                        GeometryReader { bar in
                            Capsule().fill(ShellTheme.control)
                                .overlay(alignment: .leading) { Capsule().fill(ShellTheme.gold).frame(width: bar.size.width * fill) }
                        }
                        .frame(height: 5)
                    }
                }
            }
            Text(finished ? L("Anteprima completata") : L("Anteprima %ld di %ld", run + 1, Self.loops))
                .font(.system(size: 12, weight: .semibold)).foregroundStyle(ShellTheme.muted).monospacedDigit()
        }
        .frame(maxWidth: 320)
        .accessibilityElement(children: .combine)
    }

    private func begin() {
        started = Date(); revealed = false
        if let at = style.revealStart, style.isAnimated {
            let current = run
            let animation: Animation = style.revealKind == .unfold
                ? .spring(response: duration * style.revealSpan, dampingFraction: 0.72)
                : .timingCurve(0.2, 0.9, 0.25, 1, duration: duration * style.revealSpan)
            DispatchQueue.main.asyncAfter(deadline: .now() + duration * at) {
                if run == current { withAnimation(animation) { revealed = true } }
            }
        }
    }

    private func completed() {
        if style.revealStart == nil { withAnimation(.timingCurve(0.2, 0.9, 0.25, 1, duration: 0.32)) { revealed = true } }
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.7) {
            if run + 1 < Self.loops {
                withAnimation(.easeOut(duration: 0.18)) { revealed = false }
                run += 1
                begin()
            } else {
                finished = true
            }
        }
    }

    private func restart() {
        finished = false
        revealed = false
        run = 0
        begin()
    }
}
