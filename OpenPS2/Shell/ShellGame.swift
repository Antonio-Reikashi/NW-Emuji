// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit

struct ShellGameView: View {
    @State private var state = ShellState.shared
    @AppStorage("nw.pad.visible") private var padVisible = true
    @AppStorage(ShellStatusStrip.visibleKey) private var showFPS = true
    @AppStorage("nw.pad.skin") private var skin = ShellPadSkin.seta.rawValue
    @AppStorage("nw.pad.layout") private var layout = ShellPadLayout.classic.rawValue
    @AppStorage("nw.pad.opacity.portrait") private var opacityPortrait = 0.9
    @AppStorage("nw.pad.opacity.landscape") private var opacityLandscape = 0.3
    @AppStorage("nw.pad.scale") private var scale = 1.0
    @AppStorage("nw.pad.labels") private var labels = true
    @AppStorage("nw.pad.mirrored") private var mirrored = false
    @AppStorage(ShellEdgeChrome.enabledKey) private var edgeChrome = true
    @AppStorage(ShellEdgeChrome.insetKey) private var edgeInset = 0.0
    private let session = ShellPS2Session.shared

    var body: some View {
        GeometryReader { geo in
            let _ = ShellINIStore.shared.revision
            let _ = ShellLiveText.shared.layoutRevision
            let _ = { ShellPadGeometry.aspectGame = state.runningGame == "BIOS" ? nil : state.runningGame }()
            let safe = UIEdgeInsets(top: geo.safeAreaInsets.top, left: geo.safeAreaInsets.leading,
                                    bottom: geo.safeAreaInsets.bottom, right: geo.safeAreaInsets.trailing)
            let full = CGSize(width: geo.size.width + safe.left + safe.right, height: geo.size.height + safe.top + safe.bottom)
            let controller = !state.editingPad && state.controllerConnected
            let padHidden = !state.editingPad && !controller && !padVisible
            let frames = ShellPadGeometry.frames(size: full, safe: safe, layout: ShellPadLayout(rawValue: layout) ?? .classic, userScale: scale,
                                                 controller: controller, padHidden: padHidden)
            ZStack(alignment: .topLeading) {
                ShellStageBackground(picture: frames.picture)
                picture(frames.picture)
                if state.introShowing {
                    ShellBrandIntroStage(radius: ShellPictureCover.cornerRadius, pressSkips: true) { state.finishBootIntro() }
                        .overlay { pictureBorder.allowsHitTesting(false) }
                        .frame(width: frames.picture.width, height: frames.picture.height)
                        .offset(x: frames.picture.minX, y: frames.picture.minY)
                }
                ShellPadOverlay(visible: state.editingPad || (!state.controllerConnected && !state.pauseMenuVisible),
                                editing: state.editingPad,
                                safe: safe, reserved: padHidden ? [frames.picture, frames.chromeLeft, frames.chromeRight, frames.fastForward].filter { !$0.isEmpty } : [],
                                picture: frames.picture, token: "\(padVisible)|\(skin)|\(layout)|\(opacityPortrait)|\(opacityLandscape)|\(scale)|\(labels)|\(mirrored)|\(edgeChrome)|\(edgeInset)|\(showFPS)|\(ShellLiveText.shared.layoutRevision)")
                    .frame(width: full.width, height: full.height)
                let chromeFrames = ShellChromeFrames(frames, size: full, safe: safe)
                if !state.editingPad, !state.pauseMenuVisible, !state.externalDisplay {
                    ShellLiveTextLayer(frames: chromeFrames)
                }
                let touring = ShellTour.shared.showsChrome(session)
                if state.editingPad {
                    ShellEditBanner(session: session, frames: chromeFrames)
                } else if !state.pauseMenuVisible || touring {
                    ShellSessionChrome(session: session, frames: chromeFrames)
                    ShellGraphicsPreparationCard(session: session, frames: chromeFrames)
                }
                if (state.pauseMenuVisible && !touring) || ShellFastForward.shared.peeking {
                    ShellPauseLayer(session: session, frames: chromeFrames)
                }
                ShellTourLayer(session: session, frames: chromeFrames)
            }
            .frame(width: full.width, height: full.height, alignment: .topLeading)
            .coordinateSpace(.named(ShellTour.space))
            .offset(x: -safe.left, y: -safe.top)
            .animation(.easeOut(duration: 0.16), value: state.pauseMenuVisible)
        }
        .background(ShellTheme.stage.ignoresSafeArea())
        .persistentSystemOverlays(.hidden)
    }

    private var pictureShape: RoundedRectangle { RoundedRectangle(cornerRadius: ShellPictureCover.cornerRadius, style: .continuous) }
    private var pictureBorder: some View { pictureShape.strokeBorder(Color.white.opacity(0.08), lineWidth: 1) }

    @ViewBuilder private func picture(_ rect: CGRect) -> some View {
        let shape = pictureShape
        ZStack {
            shape.fill(Color.black)
                .shadow(color: ShellTheme.lilac.opacity(0.18), radius: 26)
                .shadow(color: .black.opacity(0.6), radius: 10, y: 6)
            if state.externalDisplay {
                ShellExternalPlaceholder()
            } else {
                ShellRenderSurface().clipShape(shape)
                shape.fill(Color.black)
                    .opacity(state.pictureShown ? 0 : 1)
                    .animation(.easeOut(duration: ShellPictureCover.fadeDuration), value: state.pictureShown)
                    .allowsHitTesting(false)
            }
            pictureBorder
        }
        .frame(width: rect.width, height: rect.height)
        .offset(x: rect.minX, y: rect.minY)
        .accessibilityHidden(true)
    }
}

private struct ShellStageBackground: View {
    let picture: CGRect
    var body: some View {
        ZStack(alignment: .topLeading) {
            ShellTheme.stage
            Ellipse()
                .fill(ShellTheme.lilac.opacity(0.07))
                .frame(width: picture.width * 1.25, height: picture.height * 1.25)
                .offset(x: picture.midX - picture.width * 0.625, y: picture.midY - picture.height * 0.625)
                .blur(radius: 40)
        }
        .allowsHitTesting(false)
    }
}

struct ShellFPSLabel: View {
    var session: any ShellEmulatorSession = ShellPS2Session.shared
    var stacked = false
    var body: some View {
        TimelineView(.periodic(from: ShellPulse.start, by: 1)) { _ in
            let reading = session.readFPS()
            let text = Self.text(reading, session: session)
            Text(stacked ? text.replacingOccurrences(of: " · ", with: "\n") : text)
                .font(.system(size: stacked ? 10 : 11, weight: .semibold).monospacedDigit())
                .foregroundStyle(reading.color)
                .lineLimit(stacked ? 2 : 1)
                .multilineTextAlignment(.center)
                .minimumScaleFactor(0.6)
        }
        .accessibilityLabel("Fotogrammi al secondo")
    }

    static func text(_ reading: ShellFPSReading, session: any ShellEmulatorSession) -> String {
        guard let fps = reading.fps, fps > 0, !session.pauseMenuVisible,
              let mode = ShellFrameGenStore.runningMode(session), mode != .off else { return reading.long }
        var game = 0.0, shown = 0.0
        guard NWFrameGenMeter.readGameRate(&game, shownRate: &shown), game >= min(10, fps) else { return reading.long }
        let target = mode == .to120 ? 120.0 : mode == .to60 || (mode == .saver && session.console == .nx) ? 60.0 : 30.0
        let real = Int(game.rounded()), output = Int(min(shown, max(target, game)).rounded())
        let speed = reading.speedText
        return output > real ? "\(real) → \(output) FPS\(speed)" : "\(real) FPS\(speed)"
    }
}

@MainActor
@Observable
final class ShellBatteryMonitor {
    static let shared = ShellBatteryMonitor()
    private(set) var level: Float = -1
    private(set) var state = UIDevice.BatteryState.unknown
    private(set) var percent: Int?
    @ObservationIgnored private var estimate = ShellBatteryMonitor.stored
    @ObservationIgnored private var exact = false

    private init() {
        UIDevice.current.isBatteryMonitoringEnabled = true
        read()
        for name in [UIDevice.batteryLevelDidChangeNotification, UIDevice.batteryStateDidChangeNotification] {
            NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { _ in
                MainActor.assumeIsolated { ShellBatteryMonitor.shared.read() }
            }
        }
        NotificationCenter.default.addObserver(forName: UIApplication.didEnterBackgroundNotification, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated {
                let monitor = ShellBatteryMonitor.shared
                monitor.store()
                monitor.estimate.interrupt()
            }
        }
    }

    private static let storeKey = "nw.battery.estimate"
    private static var stored: ShellBatteryEstimate {
        UserDefaults.standard.data(forKey: storeKey).flatMap { try? JSONDecoder().decode(ShellBatteryEstimate.self, from: $0) } ?? ShellBatteryEstimate()
    }
    private func store() { UserDefaults.standard.set(try? JSONEncoder().encode(estimate), forKey: Self.storeKey) }

    func update(exact value: Int?) {
        guard level >= 0 else { return }
        exact = value != nil
        var next = value
        if next == nil {
            estimate.update(reported: Int((level * 100).rounded()), charging: charging, at: Date().timeIntervalSince1970)
            next = estimate.shown
        }
        guard percent != next else { return }
        percent = next
        if value == nil { store() }
    }

    private func read() {
        level = UIDevice.current.batteryLevel
        state = UIDevice.current.batteryState
#if NW_TOOLS_DEV_IMPORT
        let arguments = ProcessInfo.processInfo.arguments
        if let i = arguments.firstIndex(of: "--nw-battery"), i + 1 < arguments.count {
            let parts = arguments[i + 1].split(separator: ",")
            if let value = parts.first.flatMap({ Float($0) }) { level = value; state = parts.contains("charging") ? .charging : .unplugged }
        }
#endif
        if ShellPlatform.isMac { level = -1 }
        if level < 0 { percent = nil } else if !exact { update(exact: nil) }
    }

    var charging: Bool { state == .charging || state == .full }
    static func bars(_ level: Float) -> Int { min(6, max(0, Int((level * 6 + 0.5).rounded(.down)))) }
}

struct ShellBatteryGauge: View {
    var stacked = false
    @State private var battery = ShellBatteryMonitor.shared
    var body: some View {
        if let percent = battery.percent {
            let level = Float(percent) / 100
            let charging = battery.charging
            let color = charging || level > 0.4 ? ShellTheme.mint : level > 0.2 ? ShellTheme.gold : ShellTheme.rose
            (stacked ? AnyLayout(VStackLayout(spacing: 2)) : AnyLayout(HStackLayout(spacing: 3))) {
                ShellBatteryIcon(bars: ShellBatteryMonitor.bars(level), color: color, charging: charging)
                    .frame(width: 26, height: 12)
                Text(verbatim: "\(percent)%")
                    .font(.system(size: 10, weight: .semibold).monospacedDigit())
                    .foregroundStyle(color)
                    .lineLimit(1)
                    .minimumScaleFactor(0.7)
            }
            .accessibilityElement(children: .ignore)
            .accessibilityLabel(charging ? L("Batteria %ld%%, in carica", percent) : L("Batteria %ld%%", percent))
        }
    }
}

private struct ShellBatteryIcon: View {
    let bars: Int
    let color: Color
    let charging: Bool
    var body: some View {
        Canvas { context, size in
            let cap: CGFloat = 2
            let shell = CGRect(x: 0.5, y: 0.5, width: size.width - cap - 1.5, height: size.height - 1)
            context.stroke(Path(roundedRect: shell, cornerRadius: 3), with: .color(color.opacity(0.9)), lineWidth: 1)
            context.fill(Path(roundedRect: CGRect(x: shell.maxX + 1, y: size.height * 0.32, width: cap, height: size.height * 0.36), cornerRadius: 0.8),
                         with: .color(color.opacity(0.9)))
            let inner = shell.insetBy(dx: 2, dy: 2), gap: CGFloat = 0.75
            let width = (inner.width - 5 * gap) / 6
            for i in 0..<6 {
                let bar = CGRect(x: inner.minX + CGFloat(i) * (width + gap), y: inner.minY, width: width, height: inner.height)
                context.fill(Path(roundedRect: bar, cornerRadius: 0.6), with: .color(i < bars ? color : color.opacity(0.14)))
            }
        }
        .overlay {
            if charging {
                Image(systemName: "bolt.fill").font(.system(size: 8, weight: .black)).foregroundStyle(Color.white)
                    .shadow(color: .black.opacity(0.85), radius: 1)
            }
        }
    }
}

struct ShellGameIconButton: View {
    let symbol: String
    let label: String
    var size: CGFloat = 36
    var plain = false
    let action: () -> Void
    var body: some View {
        Button(action: action) {
            Image(systemName: symbol)
                .font(.system(size: size * 0.38, weight: .semibold))
                .foregroundStyle(ShellTheme.ink)
                .frame(width: size, height: size)
                .background { if !plain { ShellSilkCircle() } }
                .contentShape(Circle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel(LocalizedStringKey(label))
    }
}

struct ShellWayfinderButton: View {
    var size: CGFloat = 36
    var plain = false
    let action: () -> Void
    @State private var frame = CGRect.null
    var body: some View {
        Button {
            ShellStudyOrigin.compass = frame.isNull ? nil : frame
            action()
        } label: {
            Image(uiImage: ShellTheme.compass).resizable().scaledToFit()
                .padding(size * 0.16)
                .frame(width: size, height: size)
                .shadow(color: ShellTheme.gold.opacity(0.45), radius: 5)
                .background { if !plain { ShellSilkCircle(accent: ShellTheme.gold) } }
                .contentShape(Circle())
        }
        .buttonStyle(.plain)
        .onGeometryChange(for: CGRect.self) { $0.frame(in: .global) } action: { frame = $0 }
        .accessibilityLabel("Studia con Wayfinder")
        .accessibilityIdentifier("nw.game.study")
    }
}

struct ShellSilkCircle: View {
    var accent: Color = ShellTheme.lilac
    var body: some View {
        Circle()
            .fill(LinearGradient(colors: [accent.opacity(0.22), Color(hex: 0x1C1A2B, opacity: 0.94)], startPoint: .topLeading, endPoint: .bottomTrailing))
            .overlay(Circle().strokeBorder(accent.opacity(0.42), lineWidth: 1))
            .overlay(Circle().inset(by: 1.5).stroke(Color.white.opacity(0.07), lineWidth: 1).offset(y: 1))
            .shadow(color: .black.opacity(0.45), radius: 4, y: 2)
    }
}

struct ShellPadOverlay: UIViewRepresentable {
    let visible: Bool
    var editing = false
    let safe: UIEdgeInsets
    var reserved: [CGRect] = []
    var picture: CGRect?
    let token: String
    final class Coordinator { var token = "" }
    func makeCoordinator() -> Coordinator { Coordinator() }
    func makeUIView(context: Context) -> ShellPadView { ShellPadView() }
    func updateUIView(_ pad: ShellPadView, context: Context) {
        pad.safe = safe
        pad.editing = editing
        pad.reserved = reserved
        pad.gamePicture = picture
        if context.coordinator.token != token { context.coordinator.token = token; pad.refreshAppearance() }
        if pad.isHidden == visible { pad.isHidden = !visible; if !visible { pad.releaseAll() } }
    }
    static func dismantleUIView(_ pad: ShellPadView, coordinator: Coordinator) { pad.releaseAll() }
}

@MainActor
enum ShellGameActions {
    private static var studying = false

    static func study() {
        guard !studying, let host = UIApplication.shared.shellTopController else { return }
        studying = true
        ShellState.shared.setPaused(true)
#if NW_STUDY_LEGACY_OVERLAY
        NWPS2Capture { image, _, resume in
            MainActor.assumeIsolated {
                let finish = { studying = false; ShellState.shared.setPaused(false) }
                guard let image else { resume?(); finish(); return }
                UserDefaults.standard.set(ARMSX2Bridge.currentGameISOName() ?? "PS2", forKey: "nw.open.current-game")
                NWOpenStudyPresent(host, image) { resume?(); finish() }
            }
        }
#else
        ShellStudy.open(from: host) {
            studying = false
            ShellState.shared.setPaused(false)
        }
#endif
    }

    static func screenshot(_ done: @escaping (Bool) -> Void) {
        ShellPS2Session.shared.snapshot { image in done(ShellSnapshots.save(image, title: ShellState.shared.runningTitle.isEmpty ? "PS2" : ShellState.shared.runningTitle)) }
    }
}
