// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit

struct ShellPalette {
    var bg: UInt32, surface: UInt32, surfaceAlt: UInt32, card: UInt32, text: UInt32, textMuted: UInt32
    var accent: UInt32, onAccent: UInt32, border: UInt32, heroFrom: UInt32, heroTo: UInt32, heroAccent: UInt32
    var light = false
    var accentSoft: UInt32? = nil
}

enum ShellTheme {
    static let palette: ShellPalette? = {
#if NW_TOOLS_DEV_IMPORT
        let arguments = ProcessInfo.processInfo.arguments
        guard let index = arguments.firstIndex(of: "--nw-palette"), index + 1 < arguments.count else { return nil }
        return previewPalettes[arguments[index + 1]]
#else
        return nil
#endif
    }()
#if NW_TOOLS_DEV_IMPORT
    static let previewPalettes: [String: ShellPalette] = [
        "shu-yoru": ShellPalette(bg: 0x170C0E, surface: 0x22121A, surfaceAlt: 0x2C171D, card: 0x25141A, text: 0xF7ECE6, textMuted: 0xC7A49D,
                                 accent: 0xF0613F, onAccent: 0x1A0B0B, border: 0x3E2328, heroFrom: 0xE34234, heroTo: 0x7D0F2B, heroAccent: 0xFFD6A5, accentSoft: 0x3A1C1C),
        "shu-hiru": ShellPalette(bg: 0xFBF2EC, surface: 0xFFFAF6, surfaceAlt: 0xF5E3DA, card: 0xFFFAF6, text: 0x2A1114, textMuted: 0x7B5550,
                                 accent: 0xC4321C, onAccent: 0xFFFFFF, border: 0xEAD2C8, heroFrom: 0xE34234, heroTo: 0x9B1430, heroAccent: 0xFFE2BD, light: true, accentSoft: 0xF6DCD2),
        "kurenai": ShellPalette(bg: 0x12080B, surface: 0x1D0D12, surfaceAlt: 0x271218, card: 0x1F0F14, text: 0xF6EAE6, textMuted: 0xBF9A98,
                                accent: 0xE2384F, onAccent: 0xFFFFFF, border: 0x3A1B22, heroFrom: 0xB3122E, heroTo: 0x3D0715, heroAccent: 0xFF8A5C, accentSoft: 0x36141C),
        "torii": ShellPalette(bg: 0x0F1218, surface: 0x171B24, surfaceAlt: 0x1F2430, card: 0x191E28, text: 0xF1ECE6, textMuted: 0xA9A3A0,
                              accent: 0xFF5A36, onAccent: 0x140A08, border: 0x2B303C, heroFrom: 0xFF5A36, heroTo: 0xA0122E, heroAccent: 0xFFE0B3, accentSoft: 0x2A1D22),
    ]
#endif
    private static func pick(_ fallback: UInt32, _ key: KeyPath<ShellPalette, UInt32>) -> Color { Color(hex: palette?[keyPath: key] ?? fallback) }

    static var paper: Color { pick(0x132233, \.bg) }
    static var panel: Color { pick(0x1B2836, \.card) }
    static var panelHigh: Color { pick(0x262E38, \.surfaceAlt) }
    static var control: Color { pick(0x1D2F41, \.surfaceAlt) }
    static var rim: Color { palette.map { Color(hex: $0.border) } ?? Color.white.opacity(0.12) }
    static var gold: Color { pick(0xEBCC97, \.accent) }
    static var onGold: Color { pick(0x231A0E, \.onAccent) }
    static var ink: Color { pick(0xF7F2EB, \.text) }
    static var muted: Color { pick(0xB5ADB9, \.textMuted) }
    static var segment: Color { pick(0x24313F, \.surface) }
    static var stage: Color { pick(0x131216, \.bg) }
    static var toolbar: Color { pick(0x23262C, \.surface) }
    static var heroVeil: [Color]? { palette.map { [Color(hex: $0.heroFrom, opacity: 0.55), Color(hex: $0.heroTo, opacity: 0.80)] } }
    static var heroAccent: Color { palette.map { Color(hex: $0.heroAccent) } ?? Color(hex: 0xF8E2ED) }
    static var isLight: Bool { palette?.light ?? false }
    static var webPalette: [String: String] {
        let p = palette ?? ShellPalette(bg: 0x132233, surface: 0x24313F, surfaceAlt: 0x262E38, card: 0x1B2836, text: 0xF7F2EB, textMuted: 0xB5ADB9,
                                        accent: 0xEBCC97, onAccent: 0x231A0E, border: 0x2A3747, heroFrom: 0x8E6FB0, heroTo: 0x132233,
                                        heroAccent: 0xF8E2ED, accentSoft: 0x2E3542)
        func hex(_ v: UInt32) -> String { String(format: "%06x", v) }
        var values = ["background": hex(p.bg), "surface": hex(p.surface), "surfaceAlt": hex(p.surfaceAlt), "card": hex(p.card),
                      "text": hex(p.text), "textMuted": hex(p.textMuted), "accent": hex(p.accent), "onAccent": hex(p.onAccent),
                      "border": hex(p.border), "heroFrom": hex(p.heroFrom), "heroTo": hex(p.heroTo), "heroAccent": hex(p.heroAccent)]
        if let soft = p.accentSoft { values["accentSoft"] = hex(soft) }
        return values
    }
    static var petalColors: (Color, Color) {
        palette.map { (Color(hex: $0.heroFrom), Color(hex: $0.accent)) } ?? (rose, lilac)
    }
    static let rose = Color(hex: 0xFABAC9)
    static let mint = Color(hex: 0xA6E6D1)
    static let sky = Color(hex: 0xADCFFF)
    static let lilac = Color(hex: 0xD9C2FF)
    static var accent: Color { gold }
    static var padBase: Color { pick(0x1C1A2B, \.surfaceAlt) }
    static var padGold: Color { pick(0xE8C27A, \.accent) }
    static var padLacquerHigh: Color { pick(0x16141A, \.surface) }
    static var padLacquerLow: Color { pick(0x08080A, \.bg) }
    static var padKnobHigh: Color { pick(0x2A2638, \.surfaceAlt) }
    static var padKnobLow: Color { pick(0x141220, \.surface) }

    static func display(_ size: CGFloat, _ weight: UIFont.Weight = .semibold) -> Font {
        Font(UIFontMetrics(forTextStyle: .body).scaledFont(for: .systemFont(ofSize: size, weight: weight)))
    }
    static func serif(_ size: CGFloat) -> Font { .custom("SourceSerif4-Regular", size: size) }
    static let wordmark = serif(28)
    static func applyControlAppearance() {
        UISegmentedControl.appearance().selectedSegmentTintColor = UIColor(gold)
        UISegmentedControl.appearance().backgroundColor = UIColor(segment)
        UISegmentedControl.appearance().setTitleTextAttributes([.foregroundColor: UIColor(ink)], for: .normal)
        UISegmentedControl.appearance().setTitleTextAttributes([.foregroundColor: UIColor(onGold)], for: .selected)
        UINavigationBar.appearance().titleTextAttributes = [.foregroundColor: UIColor(ink)]
        UINavigationBar.appearance().largeTitleTextAttributes = [.foregroundColor: UIColor(ink)]
    }
    static let compass = UIImage(named: "WayfinderCompass.png") ?? UIImage(named: "WayfinderCompass") ?? UIImage()
    static let gardenTwilight = UIImage(named: "AdventureGarden", in: nil, compatibleWith: UITraitCollection(userInterfaceStyle: .dark))
}

func L(_ key: String) -> String { NSLocalizedString(key, comment: "") }
func L(_ key: String, _ args: CVarArg...) -> String { String(format: NSLocalizedString(key, comment: ""), arguments: args) }

enum ShellTracking {
    static func joins(_ text: String) -> Bool {
        text.unicodeScalars.contains { s in
            switch s.value {
            case 0x0600...0x08FF, 0x0900...0x0DFF, 0x1800...0x18AF, 0xFB50...0xFDFF, 0xFE70...0xFEFF: true
            default: false
            }
        }
    }
    static func value(_ amount: CGFloat, _ text: String = "") -> CGFloat { joins(text) ? 0 : amount }
}

extension Color {
    init(hex: UInt32, opacity: Double = 1) {
        self.init(.sRGB, red: Double((hex >> 16) & 0xFF) / 255, green: Double((hex >> 8) & 0xFF) / 255, blue: Double(hex & 0xFF) / 255, opacity: opacity)
    }
}

struct ShellCircleButton: View {
    let symbol: String
    let label: String
    var size: CGFloat = 46
    let action: () -> Void
    var body: some View {
        Button(action: action) {
            Image(systemName: symbol)
                .font(.system(size: size * 0.38, weight: .medium))
                .foregroundStyle(ShellTheme.ink)
                .frame(width: size, height: size)
                .background(Circle().fill(ShellTheme.control))
                .overlay(Circle().strokeBorder(ShellTheme.rim, lineWidth: 1))
        }
        .buttonStyle(.plain)
        .accessibilityLabel(LocalizedStringKey(label))
    }
}

struct ShellGoldButton: View {
    let title: String
    var symbol: String?
    let action: () -> Void
    var body: some View {
        Button(action: action) {
            HStack(spacing: 10) {
                if let symbol { Image(systemName: symbol) }
                Text(LocalizedStringKey(title))
            }
            .font(.system(size: 17, weight: .semibold))
            .foregroundStyle(ShellTheme.onGold)
            .frame(maxWidth: .infinity, minHeight: 50)
            .background(Capsule().fill(LinearGradient(colors: [Color.white.opacity(0.24), .clear, Color.black.opacity(0.16)],
                                                      startPoint: .top, endPoint: .bottom)))
            .background(Capsule().fill(ShellTheme.gold))
            .overlay(Capsule().strokeBorder(LinearGradient(colors: [Color.white.opacity(0.75), Color.white.opacity(0.06), Color.black.opacity(0.2)],
                                                           startPoint: .top, endPoint: .bottom), lineWidth: 1.2).padding(1.5))
            .overlay(Capsule().strokeBorder(ShellTheme.onGold.opacity(0.6), lineWidth: 1.5))
            .background(Capsule().inset(by: -4).stroke(ShellTheme.gold.opacity(0.8), lineWidth: 1.3))
            .shadow(color: ShellTheme.gold.opacity(0.3), radius: 14, y: 4)
            .contentShape(Capsule())
        }
        .buttonStyle(ShellPressStyle())
    }
}

struct ShellPressStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .scaleEffect(configuration.isPressed ? 0.97 : 1)
            .brightness(configuration.isPressed ? -0.06 : 0)
            .animation(.easeOut(duration: 0.12), value: configuration.isPressed)
    }
}

struct ShellOutlineButton: View {
    let title: String
    var symbol: String?
    var tint: Color = ShellTheme.ink
    let action: () -> Void
    var body: some View {
        Button(action: action) {
            HStack(spacing: 10) {
                if let symbol { Image(systemName: symbol) }
                Text(LocalizedStringKey(title))
            }
            .font(.system(size: 16, weight: .semibold))
            .foregroundStyle(tint)
            .frame(maxWidth: .infinity, minHeight: 46)
            .background(Capsule().fill(Color.white.opacity(0.08)))
            .overlay(Capsule().strokeBorder(Color.white.opacity(0.22), lineWidth: 1))
        }
        .buttonStyle(.plain)
    }
}

struct ShellSegments<Value: Hashable>: View {
    let items: [(Value, String)]
    @Binding var selection: Value
    var body: some View {
        HStack(spacing: 4) {
            ForEach(items, id: \.0) { item in
                let selected = item.0 == selection
                Button { withAnimation(.easeOut(duration: 0.18)) { selection = item.0 } } label: {
                    Text(LocalizedStringKey(item.1))
                        .font(.system(size: 15, weight: .semibold))
                        .foregroundStyle(selected ? ShellTheme.onGold : ShellTheme.muted)
                        .frame(maxWidth: .infinity, minHeight: 40)
                        .background { if selected { Capsule().fill(ShellTheme.gold).shadow(color: .black.opacity(0.25), radius: 6, y: 2) } }
                }
                .buttonStyle(.plain)
            }
        }
        .padding(4)
        .background(Capsule().fill(ShellTheme.segment))
        .overlay(Capsule().strokeBorder(ShellTheme.rim, lineWidth: 1))
    }
}

struct ShellPanel<Content: View>: View {
    var padding: CGFloat = 16
    @ViewBuilder let content: Content
    var body: some View {
        content
            .padding(padding)
            .frame(maxWidth: .infinity, alignment: .leading)
            .background(RoundedRectangle(cornerRadius: 22, style: .continuous).fill(ShellTheme.panel))
            .overlay(RoundedRectangle(cornerRadius: 22, style: .continuous).strokeBorder(ShellTheme.rim, lineWidth: 1))
    }
}

enum ShellAppName {
    static let value = "NW-Emuji"
    static var product: String { value.hasPrefix("NW-") ? String(value.dropFirst(3)) : value }
    static let family = "Nihon-go Wayfinder"
}

enum ShellBrandIdentity {
#if NW_UNIFIED_COLLECTION
    static var name: String { LauncherIdentity.name }
    static var slogan: String { LauncherIdentity.slogan }
    static func color(_ key: String, _ light: UInt32, _ dark: UInt32) -> Color {
        let (l, d) = LauncherIdentity.palette(key, fallback: (light, dark))
        return Color(hex: ShellTheme.isLight ? l : d)
    }
#else
    static let name = "Nihon-go Games Wayfinder"
    static let slogan = "Find your way through Japanese"
    static func color(_ key: String, _ light: UInt32, _ dark: UInt32) -> Color { Color(hex: ShellTheme.isLight ? light : dark) }
#endif
    static var secondary: Color { color("secondary", 0x71617E, 0xB9ABC9) }
    static var violet: Color { color("violet", 0x6F4DA1, 0xC3A8F0) }
}

struct ShellBrand: View {
    var title = ShellAppName.product
    var family = ShellAppName.family
    var slogan: String? = nil
    var body: some View {
        HStack(spacing: 12) {
            Image(uiImage: ShellTheme.compass).resizable().scaledToFit().frame(width: 44, height: 44)
                .shadow(color: .white.opacity(0.25), radius: 8)
            VStack(alignment: .leading, spacing: 0) {
                Text(verbatim: family).font(ShellTheme.display(13, .medium)).foregroundStyle(slogan == nil ? ShellTheme.muted : ShellBrandIdentity.violet)
                    .lineLimit(1).minimumScaleFactor(0.75)
                Text(LocalizedStringKey(title)).font(ShellTheme.wordmark).foregroundStyle(ShellTheme.ink)
                    .lineLimit(1).fixedSize()
                if let slogan {
                    Text(verbatim: slogan).font(ShellTheme.display(12, .regular)).foregroundStyle(ShellBrandIdentity.secondary)
                        .lineLimit(1).minimumScaleFactor(0.55).padding(.top, 1)
                }
            }
        }
        .accessibilityElement(children: .combine)
    }
}

struct ShellMarqueeText: View {
    let text: String
    var verbatim = false
    var font: Font = .body
    var color: Color = ShellTheme.ink
    var alignment: Alignment = .leading
    var passes: Int?
    var frameRate: Float = 60
    @State private var textWidth: CGFloat = 0
    @State private var boxWidth: CGFloat = 0
    @State private var rested = false
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    private var label: Text { verbatim ? Text(verbatim: text) : Text(LocalizedStringKey(text)) }
    private var overflow: CGFloat { max(0, textWidth - boxWidth) }

    var body: some View {
        if reduceMotion {
            label.font(font).foregroundStyle(color).lineLimit(2).minimumScaleFactor(0.8)
                .multilineTextAlignment(alignment == .center ? .center : .leading)
                .frame(minWidth: 0, maxWidth: .infinity, alignment: alignment)
        } else if rested {
            label.font(font).foregroundStyle(color).lineLimit(1).truncationMode(.tail)
                .frame(minWidth: 0, maxWidth: .infinity, alignment: alignment)
                .accessibilityLabel(label)
        } else {
            line
                .background(GeometryReader { geo in
                    Color.clear.onAppear { textWidth = geo.size.width }
                        .onChange(of: geo.size.width) { _, width in textWidth = width }
                })
                .opacity(overflow > 1 ? 0 : 1)
                .frame(minWidth: 0, maxWidth: .infinity, alignment: overflow > 1 ? .leading : alignment)
                .background(GeometryReader { geo in
                    Color.clear.onAppear { boxWidth = geo.size.width }
                        .onChange(of: geo.size.width) { _, width in boxWidth = width }
                })
                .overlay { if overflow > 1 { ShellMarqueeStrip(line: line, key: text, distance: overflow + 10, passes: passes, frameRate: frameRate) } }
                .clipped()
                .accessibilityElement(children: .ignore)
                .accessibilityLabel(label)
                .task(id: overflow > 1 ? overflow : 0) {
                    guard let passes, overflow > 1 else { return }
                    try? await Task.sleep(for: .seconds(ShellMarqueeView.duration(distance: overflow + 10) * Double(passes) + 0.1))
                    if !Task.isCancelled { rested = true }
                }
        }
    }

    private var line: some View { label.font(font).foregroundStyle(color).lineLimit(1).fixedSize() }
}

private struct ShellMarqueeStrip<Line: View>: UIViewRepresentable {
    let line: Line
    let key: String
    let distance: CGFloat
    let passes: Int?
    let frameRate: Float

    func makeUIView(context: Context) -> ShellMarqueeView { ShellMarqueeView() }
    func updateUIView(_ view: ShellMarqueeView, context: Context) {
        let environment = context.environment
        view.show(key: "\(key)|\(distance)|\(environment.displayScale)|\(environment.colorScheme)|\(environment.dynamicTypeSize)", distance: distance, passes: passes,
                  frameRate: frameRate) {
            let renderer = ImageRenderer(content: line.environment(\.colorScheme, environment.colorScheme)
                .environment(\.dynamicTypeSize, environment.dynamicTypeSize).environment(\.locale, environment.locale))
            renderer.scale = max(1, environment.displayScale)
            return renderer.uiImage
        }
    }
}

private final class ShellMarqueeView: UIView {
    private let strip = CALayer()
    private let fade = CAGradientLayer()
    private var key = ""

    override init(frame: CGRect) {
        super.init(frame: frame)
        isUserInteractionEnabled = false
        strip.anchorPoint = .zero
        fade.colors = [UIColor.clear, .black, .black, .clear].map(\.cgColor)
        fade.locations = [0, 0.04, 0.92, 1]
        fade.startPoint = CGPoint(x: 0, y: 0.5); fade.endPoint = CGPoint(x: 1, y: 0.5)
        layer.addSublayer(strip)
        layer.mask = fade
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    override func layoutSubviews() {
        super.layoutSubviews()
        CATransaction.begin(); CATransaction.setDisableActions(true)
        fade.frame = bounds
        strip.position = CGPoint(x: 0, y: (bounds.height - strip.bounds.height) / 2)
        CATransaction.commit()
    }

    static func duration(distance: CGFloat) -> Double { 3.8 + Double(distance) / 30 }

    func show(key: String, distance: CGFloat, passes: Int?, frameRate: Float, render: () -> UIImage?) {
        guard key != self.key, let image = render() else { return }
        self.key = key
        CATransaction.begin(); CATransaction.setDisableActions(true)
        strip.contents = image.cgImage
        strip.contentsScale = image.scale
        strip.bounds = CGRect(origin: .zero, size: image.size)
        CATransaction.commit()
        setNeedsLayout()
        let slide = Double(distance) / 30
        let times = [0, 1.6, 1.6 + slide, 3 + slide, 3.4 + slide, 3.8 + slide], total = times[5]
        let motion = CAKeyframeAnimation(keyPath: "transform.translation.x")
        motion.values = [0, 0, -distance, -distance, 0, 0]
        motion.keyTimes = times.map { NSNumber(value: $0 / total) }
        motion.timingFunctions = [.linear, .linear, .linear, .easeInEaseOut, .linear].map { CAMediaTimingFunction(name: $0) }
        motion.duration = total
        motion.repeatCount = passes.map(Float.init) ?? .infinity
        motion.isRemovedOnCompletion = passes != nil
        motion.preferredFrameRateRange = CAFrameRateRange(minimum: min(30, frameRate), maximum: frameRate, preferred: frameRate)
        strip.removeAllAnimations()
        strip.add(motion, forKey: "slide")
    }
}


struct ShellCloseButton: ViewModifier {
    var close: (() -> Void)? = nil
    @Environment(\.dismiss) private var dismiss
    func body(content: Content) -> some View {
        if #available(iOS 26.0, *) {
            content.toolbar { item.sharedBackgroundVisibility(.hidden) }
        } else {
            content.toolbar { item }
        }
    }

    private var item: some ToolbarContent {
        ToolbarItem(placement: .topBarTrailing) {
            Button { if let close { close() } else { dismiss() } } label: {
                Image(systemName: "xmark").font(.system(size: 13, weight: .bold))
                    .foregroundStyle(ShellPage.secondary)
                    .frame(width: 30, height: 30)
                    .background(Circle().fill(ShellPage.raised))
                    .frame(width: 44, height: 44)
                    .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .accessibilityLabel(Text("Chiudi"))
            .accessibilityIdentifier("nw.sheet.close")
        }
    }
}

extension View {
    func shellCloseButton(_ close: (() -> Void)? = nil) -> some View { modifier(ShellCloseButton(close: close)) }
}
