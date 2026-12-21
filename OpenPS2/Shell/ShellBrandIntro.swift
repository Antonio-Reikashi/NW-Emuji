// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import Accelerate
import AVFoundation
import SwiftUI
import UIKit

@MainActor
enum ShellBrandIntro {
    static let enabledKey = "nw.shell.brandIntro"
    static var enabled: Bool { UserDefaults.standard.object(forKey: enabledKey) == nil || UserDefaults.standard.bool(forKey: enabledKey) }
    static let emblem = Bundle.main.url(forResource: "BrandEmblem", withExtension: "png").flatMap { UIImage(contentsOfFile: $0.path) }
    static let jingle = Bundle.main.url(forResource: "BrandJingle", withExtension: "m4a")
    static let lettering: [String]? = Bundle.main.url(forResource: "BrandLettering", withExtension: "txt")
        .flatMap { try? String(contentsOf: $0, encoding: .utf8) }
        .map { $0.split(separator: "\n").map { $0.trimmingCharacters(in: .whitespaces) } }
        .flatMap { $0.count >= 3 ? $0 : nil }

    static var plays: Bool {
        enabled && !UIAccessibility.isVoiceOverRunning && !UIAccessibility.isReduceMotionEnabled
            && emblem != nil && jingle != nil && lettering != nil
    }
}

@MainActor
final class ShellBrandIntroView: UIView {
    private let sound = ShellBrandJingle()
    private var completion: (() -> Void)?
    private var stage: CALayer?
    private var start: CFTimeInterval?
    private var shown: CFTimeInterval = 0
    private var away = UIApplication.shared.applicationState == .background
    private var end: Timer?
    private var limit: Timer?
    private let pressSkips: Bool
    private var controllers: Timer?
    private var before: Set<ObjectIdentifier> = []
    private var pressed: Set<ObjectIdentifier>?

    private static weak var overGame: ShellBrandIntroView?
    static func takePress() -> Bool {
        guard let intro = overGame, intro.window != nil, intro.completion != nil, !menuOpen else { return false }
        if intro.pressed == nil { intro.skip() }
        return true
    }
    private static var menuOpen: Bool { ShellSessionCenter.shared.current.map { $0.pauseMenuVisible || $0.editingPad } ?? false }

    var radius: CGFloat {
        get { layer.cornerRadius }
        set { layer.cornerRadius = newValue }
    }

    init(radius: CGFloat, pressSkips: Bool = false, completion: @escaping () -> Void) {
        self.completion = completion
        self.pressSkips = pressSkips
        super.init(frame: .zero)
        backgroundColor = ShellBrandIntroScene.ink
        clipsToBounds = true
        layer.cornerCurve = .continuous
        layer.cornerRadius = radius
        accessibilityIdentifier = "nw.boot.picture"
        isAccessibilityElement = true
        accessibilityLabel = L("Tocca per saltare")
        accessibilityTraits = .button
        addGestureRecognizer(UITapGestureRecognizer(target: self, action: #selector(skip)))
        let center = NotificationCenter.default
        center.addObserver(self, selector: #selector(leaving), name: UIApplication.didEnterBackgroundNotification, object: nil)
        center.addObserver(self, selector: #selector(returning), name: UIApplication.willEnterForegroundNotification, object: nil)
    }

    @available(*, unavailable) required init?(coder: NSCoder) { fatalError() }

    override func didMoveToWindow() {
        super.didMoveToWindow()
        window == nil ? pause() : play()
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        if let stage, stage.bounds.size != bounds.size { draw() }
        play()
    }

    private func play() {
        guard completion != nil, window != nil, !away else { return }
        if limit == nil { limit = timer(after: 7) }
        if pressSkips, controllers == nil { watchControllers() }
        guard pressed == nil, start == nil, !bounds.isEmpty else { return }
        let start = CACurrentMediaTime() - shown
        self.start = start
        draw()
        sound.play(introStart: start)
        end = timer(after: start + ShellBrandIntroScene.length - CACurrentMediaTime())
    }

    private func pause() {
        guard completion != nil else { return }
        limit?.invalidate(); limit = nil
        controllers?.invalidate(); controllers = nil
        end?.invalidate(); end = nil
        guard let start else { return }
        shown = CACurrentMediaTime() - start
        self.start = nil
        sound.pause()
    }

    private func watchControllers() {
        Self.overGame = self
        before = ShellPhysicalPads.heldButtons
        let timer = Timer(timeInterval: 1 / 60, repeats: true) { [weak self] _ in MainActor.assumeIsolated { self?.readControllers() } }
        RunLoop.main.add(timer, forMode: .common)
        controllers = timer
    }

    private func readControllers() {
        let held = ShellPhysicalPads.heldButtons
        if let pressed {
            if pressed.isDisjoint(with: held) { finish(fade: 0) }
            return
        }
        guard !Self.menuOpen else { before = held; return }
        before.formIntersection(held)
        guard held != before else { return }
        pressed = held.subtracting(before)
        end?.invalidate(); end = nil
        sound.stop(fade: 0.2)
        stage?.removeFromSuperlayer(); stage = nil
        backgroundColor = .black
    }

    private func draw() {
        guard let start, let emblem = ShellBrandIntro.emblem, let lettering = ShellBrandIntro.lettering, !bounds.isEmpty else { return }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        stage?.removeFromSuperlayer()
        let scene = ShellBrandIntroScene(size: bounds.size, scale: max(1, traitCollection.displayScale), zero: layer.convertTime(start, from: nil))
        let stage = scene.stage(emblem: emblem, lettering: lettering)
        layer.addSublayer(stage)
        self.stage = stage
        CATransaction.commit()
    }

    private func timer(after seconds: TimeInterval) -> Timer {
        let timer = Timer(timeInterval: max(0, seconds), repeats: false) { [weak self] _ in
            MainActor.assumeIsolated { self?.finish(fade: 0.4) }
        }
        RunLoop.main.add(timer, forMode: .common)
        return timer
    }

    @objc private nonisolated func leaving() { onMain { $0.away = true; $0.pause() } }
    @objc private nonisolated func returning() { onMain { $0.away = false; $0.play() } }

    private nonisolated func onMain(_ body: @escaping @MainActor (ShellBrandIntroView) -> Void) {
        if Thread.isMainThread { MainActor.assumeIsolated { body(self) } } else { DispatchQueue.main.async { [weak self] in self.map(body) } }
    }

    @objc private func skip() { finish(fade: 0.2) }

    private func finish(fade: TimeInterval) {
        guard let done = completion else { return }
        completion = nil
        limit?.invalidate()
        controllers?.invalidate()
        end?.invalidate()
        if pressed == nil { sound.stop(fade: fade) }
        removeFromSuperview()
        done()
    }
}

private final class ShellBrandJingle: @unchecked Sendable {
    private let queue = DispatchQueue(label: "nw.boot.jingle", qos: .userInitiated)
    private var player: AVAudioPlayer?
    private var begins: CFTimeInterval = 0

    @MainActor func play(introStart: CFTimeInterval) {
        guard let url = ShellBrandIntro.jingle else { return }
        queue.async { [self] in
            if player == nil { player = try? AVAudioPlayer(contentsOf: url) }
            guard let player else { return }
            player.prepareToPlay()
            begins = introStart + 33 / 60
            let wait = begins - CACurrentMediaTime()
            if wait > 0 { player.play(atTime: player.deviceCurrentTime + wait) } else { player.play() }
        }
    }

    func pause() { queue.async { [self] in player?.pause() } }

    func stop(fade: TimeInterval) {
        queue.async { [self] in
            guard let player, player.isPlaying, CACurrentMediaTime() > begins else { self.player?.stop(); return }
            player.setVolume(0, fadeDuration: fade)
            queue.asyncAfter(deadline: .now() + fade + 0.05) { player.stop() }
        }
    }
}

@MainActor
private struct ShellBrandIntroScene {
    static let length: CFTimeInterval = black / 60
    static let ink = UIColor(red: 16 / 255, green: 16 / 255, blue: 24 / 255, alpha: 1)
    private static let black = 206.0
    private static let paper = UIColor(red: 244 / 255, green: 239 / 255, blue: 230 / 255, alpha: 1)
    private static let gold = UIColor(red: 235 / 255, green: 204 / 255, blue: 151 / 255, alpha: 1)
    private static let sloganGrey = UIColor(red: 176 / 255, green: 170 / 255, blue: 160 / 255, alpha: 1)
    private static let goldOnInk = UIColor(red: 251 / 255, green: 220 / 255, blue: 175 / 255, alpha: 1)
    private static let emblemSide = 206.0
    private static let ring = emblemSide / 2 * 365 / 466
    private static let reach = 160.0

    let size: CGSize
    let scale: CGFloat
    let zero: CFTimeInterval
    private var k: Double { min(size.width / 640, size.height / 480) }
    private var center: CGPoint { CGPoint(x: size.width / 2, y: size.height / 2 - 83 * k) }

    func stage(emblem: UIImage, lettering: [String]) -> CALayer {
        let stage = CALayer()
        stage.frame = CGRect(origin: .zero, size: size)
        stage.backgroundColor = Self.ink.cgColor
        let serif = UIFont(name: "SourceSerif4-Regular", size: 49 * k) ?? .systemFont(ofSize: 49 * k)
        let italic = UIFont(descriptor: serif.fontDescriptor.withMatrix(CGAffineTransform(a: 1, b: 0, c: 0.25, d: 1, tx: 0, ty: 0)), size: 22.5 * k)
        let name = text(lettering[0], serif, Self.paper, baseline: 112.2)
        let second = text(lettering[1], .systemFont(ofSize: 12.5 * k, weight: .semibold), Self.gold, kern: 6 * k, baseline: 139)
        let slogan = text(lettering[2], italic, Self.sloganGrey, baseline: 185.9)
        for layer in [name, second] { move(layer, "opacity", 56, 92) { Self.ramp($0, 56, 92) } }
        move(slogan, "opacity", 80, 116) { Self.ramp($0, 80, 116) }
        let curtain = CALayer()
        curtain.frame = stage.bounds
        curtain.backgroundColor = UIColor.black.cgColor
        move(curtain, "opacity", 180, Self.black) { Self.ramp($0, 180, Self.black) }
        for layer in [dust(), coin(emblem), name, second, slogan, light(emblem), curtain] { stage.addSublayer(layer) }
        return stage
    }

    private func coin(_ emblem: UIImage) -> CALayer {
        let side = (Self.emblemSide * k * scale).rounded() / scale
        let holder = CALayer()
        holder.frame = CGRect(x: pixel(center.x - side / 2), y: pixel(center.y - side / 2), width: side, height: side)
        holder.sublayerTransform.m34 = -1 / (384 * k)
        let coin = CALayer()
        coin.frame = holder.bounds
        coin.allowsEdgeAntialiasing = true
        let front = bitmap(side: side) { emblem.draw(in: CGRect(x: 0, y: 0, width: side, height: side)) }
        coin.contents = front
        coin.minificationFilter = .trilinear
        move(coin, "opacity", 0, 30) { Self.ramp($0, 0, 30) }
        move(coin, "transform.scale", 0, 50) { 0.72 + 0.28 * Self.easeOut(Self.ramp($0, 0, 50)) }
        move(coin, "transform.rotation.y", 50, 118) { 2 * .pi * Self.easeInOut(Self.ramp($0, 50, 118)) }
        if let front, let back = Self.shaded(front) {
            let quarter = 0.39685
            let sides = CAKeyframeAnimation(keyPath: "contents")
            sides.values = [front, back, front]
            sides.keyTimes = [0, quarter, 1 - quarter, 1].map { NSNumber(value: $0) }
            sides.calculationMode = .discrete
            add(sides, to: coin, 50, 118)
        }
        holder.addSublayer(coin)
        return holder
    }

    private static func shaded(_ image: CGImage) -> CGImage? {
        guard let space = CGColorSpace(name: CGColorSpace.sRGB),
              let context = CGContext(data: nil, width: image.width, height: image.height, bitsPerComponent: 8, bytesPerRow: 0, space: space,
                                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue) else { return nil }
        context.draw(image, in: CGRect(x: 0, y: 0, width: image.width, height: image.height))
        var pixels = vImage_Buffer(data: context.data, height: vImagePixelCount(image.height), width: vImagePixelCount(image.width), rowBytes: context.bytesPerRow)
        let matrix: [Int16] = [256, 0, 0, 0, 0, 256, 0, 0, 0, 0, 256, 0, -90, -90, -90, 256]
        guard vImageMatrixMultiply_ARGB8888(&pixels, &pixels, matrix, 256, nil, nil, vImage_Flags(kvImageNoFlags)) == kvImageNoError else { return nil }
        return context.makeImage()
    }

    private func text(_ string: String, _ font: UIFont, _ color: UIColor, kern: CGFloat = 0, baseline: Double) -> CALayer {
        let line = CTLineCreateWithAttributedString(NSAttributedString(string: string, attributes: [.font: font, .foregroundColor: color, .kern: kern]))
        var ascent: CGFloat = 0, descent: CGFloat = 0
        let width = CTLineGetTypographicBounds(line, &ascent, &descent, nil) - kern
        let margin = pixel(font.pointSize * 0.3)
        let up = pixel(ascent) + margin
        let box = CGSize(width: pixel(width) + 2 * margin, height: up + pixel(descent) + margin)
        let layer = CALayer()
        layer.frame = CGRect(origin: CGPoint(x: pixel(size.width / 2 - width / 2) - margin, y: pixel(size.height / 2 + baseline * k) - up), size: box)
        layer.contentsScale = scale
        layer.contents = bitmap(box) { context in
            context.translateBy(x: margin, y: up)
            context.scaleBy(x: 1, y: -1)
            context.textPosition = .zero
            CTLineDraw(line, context)
        }
        return layer
    }

    private func light(_ emblem: UIImage) -> CALayer {
        let half = Self.reach * k, side = 2 * half
        let light = CALayer()
        light.frame = CGRect(x: center.x - half, y: center.y - half, width: side, height: side)

        let lit = CALayer()
        lit.frame = light.bounds
        let drawn = Self.emblemSide * k
        lit.contents = bitmap(side: side, opaque: true) {
            let context = UIGraphicsGetCurrentContext()
            Self.ink.setFill(); context?.fill(CGRect(x: 0, y: 0, width: side, height: side))
            emblem.draw(in: CGRect(x: half - drawn / 2, y: half - drawn / 2, width: drawn, height: drawn))
            context?.setBlendMode(.plusLighter)
            Self.gold.setFill(); context?.fill(CGRect(x: 0, y: 0, width: side, height: side))
        }
        let dots = CALayer()
        dots.frame = light.bounds
        let trail = CALayer()
        trail.frame = light.bounds
        trail.allowsGroupOpacity = false
        for step in stride(from: 9, through: 0, by: -1) {
            let fade = 1 - Double(step) / 10
            let dot = self.dot(radius: (step == 0 ? 3.2 : 2.2 * fade) * k, .white)
            dot.opacity = Float(0.55 * fade)
            move(dot, "position", 104, 146) { NSValue(cgPoint: onRing($0 - Double(step) * 1.2)) }
            trail.addSublayer(dot)
        }
        during(trail, 104, 146) { _ in 1 }
        dots.addSublayer(trail)
        let top = onRing(146)
        for i in 0..<14 {
            let seed = Double(i) * 2.399, speed = (0.6 + Self.hash(Double(i) * 7.1)) * 1.6 * k
            let spark = dot(radius: 1.4 * k, .white)
            move(spark, "position", 146, 176) { f in
                let t = f - 146
                return NSValue(cgPoint: CGPoint(x: top.x + cos(seed) * speed * t, y: top.y + sin(seed) * speed * t - 0.02 * t * t * k))
            }
            during(spark, 146, 176) { 1 - ($0 - 146) / 30 }
            dots.addSublayer(spark)
        }
        let (rays, core, halo) = star()
        for layer in [rays, core, halo] {
            move(layer, "position", 104, 146) { NSValue(cgPoint: onRing($0)) }
            move(layer, "transform.scale", 146, 160) { 0.5 + 0.5 * sin(($0 - 146) / 14 * .pi) }
            during(layer, 104, 160) { f in
                let light = f < 146 ? 1 : 1 - (f - 146) / 14 * 0.6
                return layer === rays ? min(0.95, light * 1.15) : light
            }
        }
        dots.addSublayer(halo)
        lit.mask = dots
        during(lit, 104, 176) { _ in 1 }
        light.addSublayer(lit)
        light.addSublayer(core)
        light.addSublayer(rays)
        return light
    }

    private func onRing(_ frame: Double) -> CGPoint {
        let angle = -Double.pi / 2 + 2 * .pi * Self.easeInOut(Self.ramp(frame, 104, 146)), half = Self.reach * k, radius = Self.ring * k
        return CGPoint(x: half + cos(angle) * radius, y: half + sin(angle) * radius)
    }

    private func star() -> (rays: CALayer, core: CALayer, halo: CALayer) {
        let ray = 26 * k, glow = ray * 0.7, middle = CGPoint(x: ray, y: ray)
        func layer(_ draw: @escaping (CGContext) -> Void) -> CALayer {
            let layer = CALayer()
            layer.bounds = CGRect(x: 0, y: 0, width: 2 * ray, height: 2 * ray)
            layer.contents = bitmap(layer.bounds.size, draw: draw)
            return layer
        }
        func gradient(_ context: CGContext, _ alphas: [CGFloat]) {
            let colors = alphas.map { UIColor(white: 1, alpha: $0).cgColor } as CFArray
            guard let gradient = CGGradient(colorsSpace: nil, colors: colors, locations: [0, 0.5, 1]) else { return }
            context.drawRadialGradient(gradient, startCenter: middle, startRadius: 0, endCenter: middle, endRadius: glow, options: [])
        }
        let rays = layer { context in
            context.setFillColor(UIColor.white.cgColor)
            context.addLines(between: (0..<8).map { corner in
                let r = corner % 2 == 0 ? ray : ray * 0.14, a = Double(corner) * .pi / 4
                return CGPoint(x: middle.x + cos(a) * r, y: middle.y + sin(a) * r)
            })
            context.fillPath()
        }
        return (rays, layer { gradient($0, [0.95, 0, 0]) }, layer { gradient($0, [0, 0.45, 0]) })
    }

    private func dust() -> CALayer {
        let dust = CALayer()
        dust.frame = CGRect(origin: .zero, size: size)
        dust.allowsGroupOpacity = false
        move(dust, "opacity", 0, 40) { 0.35 * Self.ramp($0, 0, 40) }
        for i in 0..<36 {
            let n = Double(i)
            let x = Self.hash(n * 12.9898) * size.width, speed = (0.25 + Self.hash(n * 78.233) * 0.5) * k
            let risen = Self.hash(n * 3.7) * size.height, cycle = size.height + 20
            func place(_ f: Double, _ y: Double) -> NSValue { NSValue(cgPoint: CGPoint(x: x + sin(f / 40 + n) * 6 * k, y: y)) }
            let wrap = (cycle - risen) / speed
            var frames = stride(from: 0, through: Self.black, by: Self.black / 20).map { ($0, size.height - (risen + $0 * speed).truncatingRemainder(dividingBy: cycle)) }
            if wrap < Self.black {
                let at = frames.firstIndex { $0.0 >= wrap } ?? frames.endIndex
                frames.insert(contentsOf: [(wrap, -20), (wrap, size.height)], at: at)
            }
            let speck = dot(radius: (0.6 + Self.hash(n * 5.3)) * k, i % 4 == 0 ? .white : Self.goldOnInk)
            let drift = CAKeyframeAnimation(keyPath: "position")
            drift.values = frames.map { place($0.0, $0.1) }
            drift.keyTimes = frames.map { NSNumber(value: $0.0 / Self.black) }
            add(drift, to: speck, 0, Self.black)
            dust.addSublayer(speck)
        }
        return dust
    }

    private func dot(radius: Double, _ color: UIColor) -> CALayer {
        let side = (2 * radius * scale).rounded(.up) / scale + 2 / scale
        let dot = CALayer()
        dot.bounds = CGRect(x: 0, y: 0, width: side, height: side)
        dot.contents = bitmap(dot.bounds.size) { context in
            context.setFillColor(color.cgColor)
            context.fillEllipse(in: CGRect(x: side / 2 - radius, y: side / 2 - radius, width: 2 * radius, height: 2 * radius))
        }
        return dot
    }

    private func pixel(_ x: CGFloat) -> CGFloat { (x * scale).rounded() / scale }

    private func bitmap(_ size: CGSize, opaque: Bool = false, draw: (CGContext) -> Void) -> CGImage? {
        let format = UIGraphicsImageRendererFormat()
        format.scale = scale
        format.opaque = opaque
        format.preferredRange = .standard
        return UIGraphicsImageRenderer(size: size, format: format).image { $0.cgContext.interpolationQuality = .high; draw($0.cgContext) }.cgImage
    }
    private func bitmap(side: CGFloat, opaque: Bool = false, draw: () -> Void) -> CGImage? {
        bitmap(CGSize(width: side, height: side), opaque: opaque) { _ in draw() }
    }

    private func move(_ layer: CALayer, _ key: String, _ from: Double, _ to: Double, _ value: (Double) -> Any) {
        let animation = CAKeyframeAnimation(keyPath: key)
        animation.values = stride(from: from, through: to, by: 1).map(value)
        add(animation, to: layer, from, to)
    }
    private func during(_ layer: CALayer, _ from: Double, _ to: Double, _ opacity: (Double) -> Double) {
        layer.opacity = 0
        let animation = CAKeyframeAnimation(keyPath: "opacity")
        animation.values = stride(from: from, through: to, by: 1).map(opacity)
        add(animation, to: layer, from, to, fill: .removed)
    }
    private func add(_ animation: CAKeyframeAnimation, to layer: CALayer, _ from: Double, _ to: Double, fill: CAMediaTimingFillMode = .both) {
        animation.beginTime = zero + from / 60
        animation.duration = (to - from) / 60
        animation.fillMode = fill
        animation.isRemovedOnCompletion = false
        animation.preferredFrameRateRange = CAFrameRateRange(minimum: 60, maximum: 60, preferred: 60)
        layer.add(animation, forKey: animation.keyPath)
    }

    private static func ramp(_ f: Double, _ from: Double, _ to: Double) -> Double { min(1, max(0, (f - from) / (to - from))) }
    private static func easeOut(_ x: Double) -> Double { 1 - pow(1 - x, 3) }
    private static func easeInOut(_ x: Double) -> Double { x < 0.5 ? 4 * x * x * x : 1 - pow(-2 * x + 2, 3) / 2 }
    private static func hash(_ x: Double) -> Double { let s = sin(x) * 43758.5453; return s - floor(s) }
}

struct ShellBrandIntroStage: UIViewRepresentable {
    var radius: CGFloat = 0
    var pressSkips = false
    let finish: () -> Void
    func makeUIView(context: Context) -> ShellBrandIntroView { ShellBrandIntroView(radius: radius, pressSkips: pressSkips, completion: finish) }
    func updateUIView(_ uiView: ShellBrandIntroView, context: Context) {}
}

struct ShellBrandIntroRow: View {
    @AppStorage(ShellBrandIntro.enabledKey) private var enabled = true

    var body: some View {
        Toggle(isOn: $enabled) {
            ShellSwitchLabel(symbol: "play.circle") {
                VStack(alignment: .leading, spacing: 2) {
                    Text("Animazione d'avvio")
                    ShellCaption("Circa tre secondi prima di ogni gioco. Un tocco la salta.")
                }
            }
        }
        .accessibilityIdentifier("nw.settings.brand-intro")
    }
}
