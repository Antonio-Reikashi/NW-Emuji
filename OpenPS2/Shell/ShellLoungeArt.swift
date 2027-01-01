// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import CoreImage
import SwiftUI
import UIKit

enum ShellLoungeType {
    static func display(_ size: CGFloat, _ weight: Font.Weight = .semibold) -> Font { .system(size: size, weight: weight, design: .serif) }
    static func text(_ size: CGFloat, _ weight: Font.Weight = .medium) -> Font { .system(size: size, weight: weight) }
    static func caps(_ size: CGFloat, _ weight: Font.Weight = .bold) -> Font { .system(size: size, weight: weight).width(.expanded) }
    static func mincho(_ size: CGFloat, bold: Bool = false) -> Font { .custom(bold ? "HiraMinProN-W6" : "HiraMinProN-W3", fixedSize: size) }
    static func gameTitle(_ size: CGFloat, bold: Bool = false) -> Font { .custom(bold ? "HelveticaNeue-Bold" : "HelveticaNeue-Medium", fixedSize: size) }
    static let gameTitleTracking: CGFloat = -0.25

    static let displayTracking: CGFloat = -0.4
    static let capsTracking: CGFloat = 1.6
    static let kanaTracking: CGFloat = 1.8
}

struct ShellLoungeTone: Equatable, Sendable {
    let deep: UInt32, light: UInt32, glow: UInt32
    let kanji: String, kana: String
    var deepColor: Color { Color(hex: deep) }
    var lightColor: Color { Color(hex: light) }
    var glowColor: Color { Color(hex: glow) }

    static let recent = ShellLoungeTone(deep: 0x241C33, light: 0x6D5A86, glow: 0xEBCC97, kanji: "旅", kana: "たび")
    static let favorites = ShellLoungeTone(deep: 0x351A27, light: 0x9A5470, glow: 0xFABAC9, kanji: "宝", kana: "たから")
    static func console(_ console: ShellConsole) -> ShellLoungeTone {
        switch console {
        case .ps1: ShellLoungeTone(deep: 0x2B2220, light: 0x8B654C, glow: 0xF2C291, kanji: "琥", kana: "こ")
        case .ps2: ShellLoungeTone(deep: 0x161D45, light: 0x3D4FA8, glow: 0x9DAAFF, kanji: "藍", kana: "あい")
        case .psp: ShellLoungeTone(deep: 0x10302C, light: 0x2F7A6C, glow: 0x8FE0C8, kanji: "翠", kana: "みどり")
        case .vita: ShellLoungeTone(deep: 0x0F2442, light: 0x2E6DB4, glow: 0xA6D0FF, kanji: "空", kana: "そら")
        case .n3ds: ShellLoungeTone(deep: 0x3A1012, light: 0xA8352A, glow: 0xFF9C7A, kanji: "朱", kana: "しゅ")
        case .gc: ShellLoungeTone(deep: 0x3A2306, light: 0xC0691A, glow: 0xFFC487, kanji: "橙", kana: "だいだい")
        case .wii: ShellLoungeTone(deep: 0x22262F, light: 0x8A93A8, glow: 0xE4EAF4, kanji: "銀", kana: "ぎん")
        case .c64: ShellLoungeTone(deep: 0x1D1B4A, light: 0x6A63C8, glow: 0xC3BCFF, kanji: "菫", kana: "すみれ")
        case .amiga: ShellLoungeTone(deep: 0x3A0F1A, light: 0xC23B4E, glow: 0xFFB3AE, kanji: "紅", kana: "くれない")
        case .cpc: ShellLoungeTone(deep: 0x123018, light: 0x3E8A4C, glow: 0xB4EDB0, kanji: "緑", kana: "みどり")
        case .zx: ShellLoungeTone(deep: 0x14161B, light: 0x4A5262, glow: 0xF5D0A0, kanji: "墨", kana: "すみ")
        default: ShellLoungeTone(deep: 0x1B2836, light: 0x3B4E66, glow: 0xEBCC97, kanji: "遊", kana: "あそび")
        }
    }
}

extension ShellConsole {
    var loungeBadge: String {
        switch self { case .ps2: "PS2"; case .psp: "PSP"; case .vita: "VITA"; case .n3ds: "3DS"; case .gc: "GC"; case .wii: "Wii"; case .sg1000: "SG-1000"; case .amiga: "Amiga"; default: rawValue.uppercased() }
    }
}

func shellLoungeSeed(_ text: String) -> UInt32 { text.unicodeScalars.reduce(UInt32(7)) { ($0 &* 31) &+ $1.value } }

@MainActor
enum ShellLoungeArt {
    static let covers: NSCache<NSString, UIImage> = { let cache = NSCache<NSString, UIImage>(); cache.totalCostLimit = 160 << 20; return cache }()
    static let backdrops: NSCache<NSString, UIImage> = { let cache = NSCache<NSString, UIImage>(); cache.countLimit = 64; return cache }()
    private static let arts = NSCache<NSString, UIImage>()
    private static let glows = NSCache<NSString, UIImage>()

    static let cornerRatio: CGFloat = 0.07

    static func decodedArt(_ url: URL) async -> UIImage? {
        if let image = arts.object(forKey: url.path as NSString) { return image }
        let path = url.path
        let image = await Task.detached(priority: .userInitiated) { () -> UIImage? in
            guard let image = UIImage(contentsOfFile: path) else { return nil }
            return image.preparingForDisplay() ?? image
        }.value
        if let image { arts.setObject(image, forKey: path as NSString) }
        return image
    }

    static func coverKey(_ item: ShellLoungeItem, _ size: CGSize) -> NSString {
        "\(item.id)|\(item.title)|\(item.art?.path ?? "-")|\(item.background?.path ?? "-")|\(Int(size.width))x\(Int(size.height))" as NSString
    }

    static func renderCover(_ item: ShellLoungeItem, art: UIImage?, background: UIImage?, size: CGSize, scale: CGFloat) -> UIImage? {
        let renderer = ImageRenderer(content: ShellLoungeCoverArt(item: item, art: art, background: background).frame(width: size.width, height: size.height))
        renderer.scale = scale
        renderer.isOpaque = false
        guard let image = renderer.uiImage else { return nil }
        covers.setObject(image, forKey: coverKey(item, size), cost: Int(size.width * size.height * scale * scale * 4))
        return image
    }

    static func cachedGlow(_ tone: ShellLoungeTone, size: CGSize) -> UIImage? { glows.object(forKey: glowKey(tone, size)) }
    private static func glowKey(_ tone: ShellLoungeTone, _ size: CGSize) -> NSString { "\(tone.glow)|\(Int(size.width))x\(Int(size.height))" as NSString }

    static func prepareGlows(_ tones: [ShellLoungeTone], size: CGSize) async {
        for tone in tones where cachedGlow(tone, size: size) == nil {
            let image = await Task.detached(priority: .userInitiated) { drawGlow(tone.glow, size: size) }.value
            glows.setObject(image, forKey: glowKey(tone, size))
        }
    }

    nonisolated static func drawGlow(_ hex: UInt32, size: CGSize) -> UIImage {
        let pad: CGFloat = 36
        let format = UIGraphicsImageRendererFormat()
        format.scale = 2
        format.opaque = false
        let canvas = CGSize(width: size.width + pad * 2, height: size.height + pad * 2)
        let color = UIColor(red: CGFloat((hex >> 16) & 0xFF) / 255, green: CGFloat((hex >> 8) & 0xFF) / 255, blue: CGFloat(hex & 0xFF) / 255, alpha: 1)
        return UIGraphicsImageRenderer(size: canvas, format: format).image { context in
            let rect = CGRect(x: pad, y: pad + 5, width: size.width, height: size.height)
            let path = UIBezierPath(roundedRect: rect, cornerRadius: size.width * 0.07)
            context.cgContext.setShadow(offset: .zero, blur: 26, color: color.withAlphaComponent(0.85).cgColor)
            color.withAlphaComponent(0.55).setFill()
            path.fill()
        }
    }
    static let glowPad: CGFloat = 36

    static let inkCompass: UIImage = {
        guard let cg = ShellTheme.compass.cgImage else { return ShellTheme.compass }
        let input = CIImage(cgImage: cg).applyingFilter("CIColorControls", parameters: [kCIInputSaturationKey: 0, kCIInputBrightnessKey: 0.08])
        guard let out = CIContext().createCGImage(input, from: input.extent) else { return ShellTheme.compass }
        return UIImage(cgImage: out, scale: ShellTheme.compass.scale, orientation: .up)
    }()

    static let grain: UIImage = {
        let side = 128
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        format.opaque = false
        return UIGraphicsImageRenderer(size: CGSize(width: side, height: side), format: format).image { context in
            var generator = SystemRandomNumberGenerator()
            for _ in 0..<1400 {
                let x = CGFloat(Int.random(in: 0..<side, using: &generator)), y = CGFloat(Int.random(in: 0..<side, using: &generator))
                UIColor(white: Bool.random(using: &generator) ? 1 : 0, alpha: CGFloat.random(in: 0.05...0.22, using: &generator)).setFill()
                context.fill(CGRect(x: x, y: y, width: 1, height: 1))
            }
            for _ in 0..<26 {
                let start = CGPoint(x: CGFloat.random(in: 0...CGFloat(side), using: &generator), y: CGFloat.random(in: 0...CGFloat(side), using: &generator))
                let path = UIBezierPath()
                path.move(to: start)
                path.addQuadCurve(to: CGPoint(x: start.x + CGFloat.random(in: -24...24, using: &generator), y: start.y + CGFloat.random(in: -10...10, using: &generator)),
                                  controlPoint: CGPoint(x: start.x + CGFloat.random(in: -12...12, using: &generator), y: start.y + CGFloat.random(in: -12...12, using: &generator)))
                UIColor(white: 1, alpha: 0.10).setStroke()
                path.lineWidth = 0.5
                path.stroke()
            }
        }
    }()

    static func backdropKey(_ item: ShellLoungeItem, _ tone: ShellLoungeTone) -> NSString {
        "\(item.id)|\((item.background ?? item.art)?.path ?? "-")|\(tone.deep)" as NSString
    }

    static func backdrop(for item: ShellLoungeItem, tone: ShellLoungeTone) async -> UIImage? {
        let key = backdropKey(item, tone)
        if let image = backdrops.object(forKey: key) { return image }
        let path = (item.background ?? item.art)?.path, seed = shellLoungeSeed(item.title)
        let image = await Task.detached(priority: .userInitiated) { drawBackdrop(artPath: path, tone: tone, seed: seed) }.value
        if let image { backdrops.setObject(image, forKey: key) }
        return image
    }

    nonisolated static func drawBackdrop(artPath: String?, tone: ShellLoungeTone, seed: UInt32) -> UIImage? {
        let side: CGFloat = 128
        let format = UIGraphicsImageRendererFormat()
        format.scale = 1
        format.opaque = true
        func color(_ hex: UInt32, _ alpha: CGFloat = 1) -> CGColor {
            CGColor(srgbRed: CGFloat((hex >> 16) & 0xFF) / 255, green: CGFloat((hex >> 8) & 0xFF) / 255, blue: CGFloat(hex & 0xFF) / 255, alpha: alpha)
        }
        let drawn = UIGraphicsImageRenderer(size: CGSize(width: side, height: side), format: format).image { context in
            let cg = context.cgContext
            let space = CGColorSpace(name: CGColorSpace.sRGB)!
            if let gradient = CGGradient(colorsSpace: space, colors: [color(tone.light), color(tone.deep), color(0x07070C)] as CFArray, locations: [0, 0.55, 1]) {
                cg.drawLinearGradient(gradient, start: CGPoint(x: side, y: 0), end: CGPoint(x: 0, y: side), options: [.drawsBeforeStartLocation, .drawsAfterEndLocation])
            }
            if let artPath, let art = UIImage(contentsOfFile: artPath) {
                let ratio = max(side / art.size.width, side / art.size.height)
                let size = CGSize(width: art.size.width * ratio, height: art.size.height * ratio)
                art.draw(in: CGRect(x: (side - size.width) / 2, y: (side - size.height) / 2, width: size.width, height: size.height), blendMode: .normal, alpha: 0.8)
                cg.setFillColor(color(tone.deep, 0.35))
                cg.setBlendMode(.multiply)
                cg.fill(CGRect(x: 0, y: 0, width: side, height: side))
                cg.setBlendMode(.normal)
            } else {
                let turn = Double(seed % 360) * .pi / 180
                let lights: [(CGPoint, UInt32, CGFloat)] = [
                    (CGPoint(x: side * (0.5 + 0.38 * cos(turn)), y: side * (0.35 + 0.2 * sin(turn))), tone.glow, 0.42),
                    (CGPoint(x: side * (0.5 - 0.3 * cos(turn)), y: side * 0.75), tone.light, 0.5),
                ]
                for (center, hex, alpha) in lights {
                    if let radial = CGGradient(colorsSpace: space, colors: [color(hex, alpha), color(hex, 0)] as CFArray, locations: [0, 1]) {
                        cg.drawRadialGradient(radial, startCenter: center, startRadius: 0, endCenter: center, endRadius: side * 0.6, options: [])
                    }
                }
            }
        }
        guard let cg = drawn.cgImage else { return drawn }
        let input = CIImage(cgImage: cg)
        let blurred = input.clampedToExtent().applyingGaussianBlur(sigma: 5).cropped(to: input.extent)
            .applyingFilter("CIColorControls", parameters: [kCIInputSaturationKey: 1.2])
        guard let out = CIContext().createCGImage(blurred, from: input.extent) else { return drawn }
        return UIImage(cgImage: out)
    }
}

struct ShellLoungeCoverArt: View {
    let item: ShellLoungeItem
    let art: UIImage?
    var background: UIImage? = nil

    var body: some View {
        GeometryReader { geo in
            let w = geo.size.width
            let shape = RoundedRectangle(cornerRadius: w * ShellLoungeArt.cornerRatio, style: .continuous)
            ZStack {
                if let art, item.artIsIcon {
                    icon(art, geo.size)
                } else if let art, item.artIsPhoto {
                    ShellLoungeGeneratedCover(title: item.title, console: item.console, photo: art)
                } else if let art, item.artIsCover {
                    ShellCoverPicture(image: art)
                } else if let art {
                    Image(uiImage: art).resizable().scaledToFill().frame(width: geo.size.width, height: geo.size.height)
                } else {
                    ShellLoungeGeneratedCover(title: item.title, console: item.console)
                }
            }
            .frame(width: geo.size.width, height: geo.size.height)
            .clipShape(shape)
            .contentShape(shape)
            .overlay(shape.strokeBorder(LinearGradient(colors: [.white.opacity(0.34), .white.opacity(0.08), .black.opacity(0.25)],
                                                       startPoint: .top, endPoint: .bottom), lineWidth: 1))
        }
    }

    private func icon(_ art: UIImage, _ size: CGSize) -> some View {
        let w = size.width
        let aspect = art.size.width / max(1, art.size.height)
        let iconW = w * (aspect > 1.3 ? 0.88 : item.console == .n3ds ? 0.62 : 0.8)
        let radius = min(iconW, iconW / aspect) * (aspect > 1.3 ? 0.1 : 0.14)
        return ZStack {
            if let background {
                Image(uiImage: background).resizable().scaledToFill().frame(width: size.width, height: size.height)
                    .blur(radius: w * 0.025).overlay(Color.black.opacity(0.3))
            } else {
                Image(uiImage: art).resizable().scaledToFill().frame(width: size.width, height: size.height)
                    .blur(radius: w * 0.12).saturation(1.25).overlay(Color.black.opacity(0.32))
            }
            LinearGradient(colors: [.clear, .black.opacity(0.5)], startPoint: .center, endPoint: .bottom)
            VStack(spacing: 0) {
                Image(uiImage: art).resizable().interpolation(item.console == .n3ds ? .medium : .high).scaledToFit().frame(width: iconW)
                    .clipShape(RoundedRectangle(cornerRadius: radius, style: .continuous))
                    .overlay(RoundedRectangle(cornerRadius: radius, style: .continuous).strokeBorder(.white.opacity(0.22), lineWidth: 0.75))
                    .shadow(color: .black.opacity(0.45), radius: w * 0.05, y: w * 0.03)
                    .padding(.top, w * (aspect > 1.3 ? 0.14 : 0.1))
                Spacer(minLength: 0)
                Text(verbatim: item.title).font(ShellLoungeType.gameTitle(max(9, w * 0.072))).tracking(ShellTracking.value(-0.1, item.title))
                    .foregroundStyle(.white).lineLimit(2).multilineTextAlignment(.center).minimumScaleFactor(0.75)
                    .padding(.horizontal, w * 0.08).padding(.bottom, w * 0.09)
            }
        }
    }
}

struct ShellLoungeGeneratedCover: View {
    let title: String
    let console: ShellConsole
    var photo: UIImage? = nil

    var body: some View {
        let tone = ShellLoungeTone.console(console)
        let seed = shellLoungeSeed(title)
        let turn = Double(seed % 360) * .pi / 180
        let light = UnitPoint(x: 0.5 + 0.5 * cos(turn), y: 0.5 - 0.5 * abs(sin(turn)))
        GeometryReader { geo in
            let w = geo.size.width, h = geo.size.height
            ZStack(alignment: .topLeading) {
                if let photo {
                    Image(uiImage: photo).resizable().scaledToFill().frame(width: w, height: h).clipped()
                    LinearGradient(colors: [tone.deepColor.opacity(0.15), tone.deepColor.opacity(0.55)], startPoint: .top, endPoint: .bottom)
                    LinearGradient(colors: [.black.opacity(0.35), .clear], startPoint: .top, endPoint: UnitPoint(x: 0.5, y: 0.25))
                    LinearGradient(colors: [.clear, .black.opacity(0.7)], startPoint: UnitPoint(x: 0.5, y: 0.4), endPoint: .bottom)
                } else {
                    LinearGradient(colors: [tone.lightColor, tone.deepColor], startPoint: light, endPoint: UnitPoint(x: 1 - light.x, y: 1))
                        .hueRotation(.degrees(Double(Int(seed % 25) - 12)))
                    RadialGradient(colors: [tone.glowColor.opacity(0.30), .clear], center: light, startRadius: 0, endRadius: w * 0.9)
                    Image(uiImage: ShellLoungeArt.grain).resizable(resizingMode: .tile).opacity(0.35)
                    Image(uiImage: ShellLoungeArt.inkCompass).resizable().scaledToFit()
                        .frame(width: w * 0.95).opacity(0.14)
                        .offset(x: w * 0.4, y: h * 0.45)
                    LinearGradient(colors: [.clear, .black.opacity(0.38)], startPoint: UnitPoint(x: 0.5, y: 0.45), endPoint: .bottom)
                }
                VStack(alignment: .leading, spacing: 0) {
                    HStack(alignment: .center) {
                        ShellLoungeCoverBadge(console: console, width: w)
                        Spacer(minLength: 4)
                        ShellLoungeSeal(kanji: tone.kanji, size: max(14, (w * 0.15).rounded()))
                    }
                    Spacer(minLength: 4)
                    Rectangle().fill(ShellTheme.gold.opacity(0.9)).frame(width: (w * 0.2).rounded(), height: 1).padding(.bottom, w * 0.055)
                    Text(verbatim: title).font(ShellLoungeType.gameTitle(max(10, w * 0.098), bold: true)).tracking(ShellTracking.value(-0.3, title))
                        .lineSpacing(-w * 0.012)
                        .foregroundStyle(.white)
                        .lineLimit(4).minimumScaleFactor(0.6).multilineTextAlignment(.leading)
                        .shadow(color: .black.opacity(0.35), radius: 4, y: 1)
                }
                .padding(w * 0.085)
            }
            .frame(width: w, height: h)
        }
    }
}

struct ShellLoungeCoverBadge: View {
    let console: ShellConsole
    let width: CGFloat
    var body: some View {
        let size = min(16, max(10, (width * 0.095).rounded()))
        Text(verbatim: console.loungeBadge)
            .font(ShellLoungeType.caps(size, .heavy)).tracking(size * 0.08)
            .lineLimit(1).fixedSize()
            .foregroundStyle(.white)
            .padding(.horizontal, (size * 0.5).rounded()).padding(.vertical, (size * 0.24).rounded())
            .background(Capsule().fill(Color.black.opacity(0.38)))
            .overlay(Capsule().strokeBorder(Color.white.opacity(0.28), lineWidth: 0.75))
    }
}

struct ShellLoungeSeal: View {
    let kanji: String
    var size: CGFloat = 22
    var body: some View {
        Text(verbatim: kanji)
            .font(ShellLoungeType.mincho(size * 0.6, bold: true))
            .foregroundStyle(Color(hex: 0xFFF4EC))
            .frame(width: size, height: size)
            .background(RoundedRectangle(cornerRadius: size * 0.14, style: .continuous).fill(
                LinearGradient(colors: [Color(hex: 0xD4412F), Color(hex: 0xB42E25)], startPoint: .top, endPoint: .bottom)))
            .overlay(RoundedRectangle(cornerRadius: size * 0.08, style: .continuous)
                .strokeBorder(Color(hex: 0xFFF4EC).opacity(0.55), lineWidth: max(0.5, size * 0.035)).padding(size * 0.09))
            .rotationEffect(.degrees(-3))
            .accessibilityHidden(true)
    }
}
