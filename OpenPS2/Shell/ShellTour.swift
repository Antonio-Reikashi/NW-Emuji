// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit

enum ShellTourTarget: Hashable {
    case pause, saveButton, saveChip, fastForward, compass, liveText
}

enum ShellTourStop: String, Hashable {
    case pause, save, fastForward, study, liveText, help

    var symbol: String? {
        switch self {
        case .pause: "pause.fill"
        case .save: "bookmark.fill"
        case .fastForward: "forward.fill"
        case .study: nil
        case .liveText: "captions.bubble"
        case .help: "questionmark.circle"
        }
    }

    var title: String {
        switch self {
        case .pause: "Pausa e menu"
        case .save: "Salva stato"
        case .fastForward: "Avanti veloce"
        case .study: "Studia con Nihon-go Wayfinder"
        case .liveText: "Traduzione dal vivo"
        case .help: "Serve aiuto?"
        }
    }

    @MainActor func body(_ capabilities: ShellSessionCapabilities) -> String {
        switch self {
        case .pause: "Tocca qui per fermare il gioco: nel menu trovi le impostazioni di questo gioco, i comandi, il riavvio e, dove disponibili, Emuji-FrameGen per un movimento più fluido ed Emuji-Upscale per un’immagine più nitida."
        case .save: capabilities.contains(.quickLoad) ? "Salva il punto esatto in cui sei, quando vuoi, e riprendilo più tardi con «Carica stato»."
                                                      : "Salva il punto esatto in cui sei, quando vuoi."
        case .fastForward: ShellFastForwardOptions.bar == .hold ? "Tieni premuto per far correre il gioco, lascia il dito per tornare alla velocità normale."
                                                                : "Tocca per far correre il gioco, tocca ancora per tornare alla velocità normale."
        case .study: "Tocca la bussola: il gioco si ferma, il giapponese sullo schermo viene letto e Nihon-go Wayfinder ti mostra parole, letture e grammatica."
        case .liveText: "Da qui accendi i sottotitoli: il giapponese del gioco viene tradotto mentre giochi, oppure mostrato con il furigana."
        case .help: "In Impostazioni › Assistenza trovi la pagina di aiuto, puoi scrivere al supporto e rivedere questo tour."
        }
    }

    var note: String? {
        self == .study ? "L'account è facoltativo e gratuito: serve per salvare le parole e ritrovare il ripasso." : nil
    }
}

@MainActor
@Observable
final class ShellTour {
    static let shared = ShellTour()
    static let seenKey = "nw.tour.seen"
    static let space = "nw.tour"

    private(set) var active = false
    private(set) var stops: [ShellTourStop] = []
    private(set) var index = 0
    private(set) var landscape = false
    private(set) var targets: [ShellTourTarget: CGRect] = [:]
    @ObservationIgnored private weak var session: (any ShellEmulatorSession)?
    @ObservationIgnored var frames = ShellChromeFrames()
    @ObservationIgnored var card = CGRect.zero

    private init() {
#if NW_TOOLS_DEV_IMPORT
        if ProcessInfo.processInfo.arguments.contains("--nw-tour") { UserDefaults.standard.removeObject(forKey: Self.seenKey) }
#endif
    }

    static var wanted: Bool { !UserDefaults.standard.bool(forKey: seenKey) }

    static func replay() {
        UserDefaults.standard.set(false, forKey: seenKey)
    }

    var stop: ShellTourStop? { active && stops.indices.contains(index) ? stops[index] : nil }
    var last: Bool { index >= stops.count - 1 }

    func owns(_ session: any ShellEmulatorSession) -> Bool { active && self.session === session }

    func showsChrome(_ session: any ShellEmulatorSession) -> Bool {
        guard owns(session), let stop else { return false }
        return !Self.onPauseMenu(stop, landscape: landscape)
    }

    func shows(_ target: ShellTourTarget, _ session: any ShellEmulatorSession) -> Bool {
        showsChrome(session) && stop.flatMap { Self.target($0, landscape: landscape) } == target
    }

    static func onPauseMenu(_ stop: ShellTourStop, landscape: Bool) -> Bool {
        stop == .liveText || (stop == .save && landscape)
    }

    static func target(_ stop: ShellTourStop, landscape: Bool) -> ShellTourTarget? {
        switch stop {
        case .pause: .pause
        case .save: landscape ? .saveChip : .saveButton
        case .fastForward: .fastForward
        case .study: .compass
        case .liveText: .liveText
        case .help: nil
        }
    }

    static func stops(_ session: any ShellEmulatorSession, frames: ShellChromeFrames) -> [ShellTourStop] {
        let caps = session.capabilities
        var list: [ShellTourStop] = [.pause]
        if caps.contains(.quickSave) { list.append(.save) }
        if caps.contains(.fastForward), !frames.landscape || !frames.fastForward.isEmpty { list.append(.fastForward) }
        if caps.contains(.study) { list.append(.study) }
        if ShellLiveText.supports(session.console) { list.append(.liveText) }
        list.append(.help)
        return list
    }

    static func ready(_ session: any ShellEmulatorSession) -> Bool {
        guard ShellSessionCenter.shared.current === session, !session.pauseMenuVisible, !session.editingPad,
              ShellPictureState.shown(session), session.graphicsPreparation() == nil,
              !ShellFastForward.shared.introPlaying, !ShellFastForward.shared.active else { return false }
        if session === ShellPS2Session.shared {
            let state = ShellState.shared
            return state.screen == .playing && !state.introShowing && !state.restoringState && state.runningGame != "BIOS"
        }
        return true
    }

    @ObservationIgnored private var owners: [ShellTourTarget: UUID] = [:]

    func mark(_ target: ShellTourTarget, _ rect: CGRect, by owner: UUID) {
        owners[target] = owner
        if targets[target] != rect { targets[target] = rect }
    }

    func unmark(_ target: ShellTourTarget, by owner: UUID) {
        guard owners[target] == owner else { return }
        owners[target] = nil
        targets[target] = nil
    }

    func layout(_ frames: ShellChromeFrames, for session: any ShellEmulatorSession) {
        self.frames = frames
        if landscape != frames.landscape { landscape = frames.landscape }
        guard owns(session) else { return }
        let current = stop
        let list = Self.stops(session, frames: frames)
        guard list != stops else { return }
        stops = list
        index = current.flatMap { list.firstIndex(of: $0) } ?? min(index, list.count - 1)
    }

    func start(_ session: any ShellEmulatorSession) {
        guard !active else { return }
        UserDefaults.standard.set(true, forKey: Self.seenKey)
        self.session = session
        landscape = frames.landscape
        stops = Self.stops(session, frames: frames)
        index = 0
        active = true
        session.pauseMenuVisible = true
    }

    func next() {
        guard active else { return }
        if last { finish() } else { index += 1 }
    }

    func back() {
        guard active, index > 0 else { return }
        index -= 1
    }

    func go(_ number: Int) {
        guard active, stops.indices.contains(number) else { return }
        index = number
    }

    func finish(resume: Bool = true) {
        guard active else { return }
        active = false
        let session = self.session
        self.session = nil
        if resume { session?.pauseMenuVisible = false }
    }

    func watch(_ session: any ShellEmulatorSession) async {
        var since: CFTimeInterval?
        weak var top: UIViewController?
        while !Task.isCancelled {
            try? await Task.sleep(for: .milliseconds(400))
            if active {
                if self.session === session, !session.pauseMenuVisible { finish(resume: false) }
                since = nil
                continue
            }
            guard Self.wanted, Self.ready(session) else { since = nil; continue }
            let current = UIApplication.shared.shellTopController
            guard let started = since, top === current else { since = CACurrentMediaTime(); top = current; continue }
            if CACurrentMediaTime() - started >= 1.6 { start(session) }
        }
    }

#if NW_TOOLS_DEV_IMPORT
    @ObservationIgnored private var devTimer: Timer?
    @ObservationIgnored private weak var devSession: (any ShellEmulatorSession)?

    func devWatch(_ session: any ShellEmulatorSession) {
        devSession = session
        guard devTimer == nil else { return }
        devTimer = Timer.scheduledTimer(withTimeInterval: 0.4, repeats: true) { _ in MainActor.assumeIsolated { ShellTour.shared.devPoll() } }
    }

    private func devPoll() {
        let documents = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]
        let request = documents.appendingPathComponent("tour-control.request")
        if let command = try? String(contentsOf: request, encoding: .utf8) {
            try? FileManager.default.removeItem(at: request)
            let parts = command.trimmingCharacters(in: .whitespacesAndNewlines).split(separator: ":").map(String.init)
            switch parts.first ?? "" {
            case "start": if let devSession { start(devSession) }
            case "next": next()
            case "back": back()
            case "skip": finish()
            case "step" where parts.count > 1: go(Int(parts[1]) ?? 0)
            case "reset": Self.replay()
            case "landscape", "portrait":
                let scene = UIApplication.shared.connectedScenes.first { $0.session.role == .windowApplication } as? UIWindowScene
                scene?.requestGeometryUpdate(.iOS(interfaceOrientations: parts[0] == "landscape" ? .landscapeRight : .portrait))
            default: break
            }
        }
        func rect(_ r: CGRect?) -> [Double] { r.map { [$0.minX, $0.minY, $0.width, $0.height].map { (Double($0) * 10).rounded() / 10 } } ?? [] }
        var marks: [String: [Double]] = [:]
        for (key, value) in targets { marks[String(describing: key)] = rect(value) }
        let report: [String: Any] = ["active": active, "index": index, "stops": stops.map(\.rawValue), "stop": stop?.rawValue ?? "",
                                     "landscape": landscape, "seen": !Self.wanted, "card": rect(card), "targets": marks,
                                     "paused": devSession?.pauseMenuVisible ?? false, "size": [Double(frames.size.width), Double(frames.size.height)]]
        if let data = try? JSONSerialization.data(withJSONObject: report, options: [.prettyPrinted, .sortedKeys]) {
            try? data.write(to: documents.appendingPathComponent("tour-state.json"), options: .atomic)
        }
    }
#endif
}

private struct ShellTourMark: ViewModifier {
    let target: ShellTourTarget?
    @State private var owner = UUID()
    func body(content: Content) -> some View {
        if let target {
            content
                .onGeometryChange(for: CGRect.self) { $0.frame(in: .named(ShellTour.space)) } action: { ShellTour.shared.mark(target, $0, by: owner) }
                .onDisappear { ShellTour.shared.unmark(target, by: owner) }
        } else {
            content
        }
    }
}

extension View {
    func shellTourTarget(_ target: ShellTourTarget?) -> some View { modifier(ShellTourMark(target: target)) }
}

private struct ShellTourMask: Shape {
    var hole: CGRect
    var radius: CGFloat
    var animatableData: AnimatablePair<AnimatablePair<CGFloat, CGFloat>, AnimatablePair<AnimatablePair<CGFloat, CGFloat>, CGFloat>> {
        get { AnimatablePair(AnimatablePair(hole.minX, hole.minY), AnimatablePair(AnimatablePair(hole.width, hole.height), radius)) }
        set {
            hole = CGRect(x: newValue.first.first, y: newValue.first.second, width: newValue.second.first.first, height: newValue.second.first.second)
            radius = newValue.second.second
        }
    }
    func path(in rect: CGRect) -> Path {
        var path = Path(rect.insetBy(dx: -200, dy: -200))
        if hole.width > 0.5, hole.height > 0.5 {
            path.addRoundedRect(in: hole, cornerSize: CGSize(width: radius, height: radius), style: .continuous)
        }
        return path
    }
}

struct ShellTourLayer: View {
    let session: any ShellEmulatorSession
    let frames: ShellChromeFrames
    @State private var tour = ShellTour.shared
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    @State private var cardHeight: CGFloat = 240
    @State private var pulse = false
    @AccessibilityFocusState private var focused: Bool

    var body: some View {
        ZStack(alignment: .topLeading) {
            Color.clear.frame(width: 0, height: 0)
                .task(id: ObjectIdentifier(session)) { await ShellTour.shared.watch(session) }
                .onChange(of: frames, initial: true) { _, new in tour.layout(new, for: session) }
#if NW_TOOLS_DEV_IMPORT
                .onAppear { ShellTour.shared.devWatch(session) }
#endif
            if tour.owns(session), let stop = tour.stop {
                overlay(stop)
            }
        }
        .frame(width: frames.size.width, height: frames.size.height, alignment: .topLeading)
    }

    private var motion: Animation? { reduceMotion ? nil : .spring(response: 0.42, dampingFraction: 0.86) }

    private func hole(_ stop: ShellTourStop) -> CGRect? {
        guard let target = ShellTour.target(stop, landscape: tour.landscape), let rect = tour.targets[target], !rect.isEmpty else { return nil }
        let padded = rect.insetBy(dx: -6, dy: -6)
        let screen = CGRect(origin: .zero, size: frames.size)
        guard screen.contains(CGPoint(x: padded.midX, y: padded.midY)), screen.intersection(padded).height >= rect.height * 0.8 else { return nil }
        return padded
    }

    private func radius(_ rect: CGRect) -> CGFloat {
        abs(rect.width - rect.height) < 4 ? min(rect.width, rect.height) / 2 : min(18, min(rect.width, rect.height) / 2)
    }

    private var bounds: CGRect {
        let s = frames.safe, size = frames.size
        let margin: CGFloat = 12
        return CGRect(x: s.left + margin, y: max(s.top, 8) + margin, width: max(1, size.width - s.left - s.right - 2 * margin),
                      height: max(1, size.height - max(s.top, 8) - max(s.bottom, 8) - 2 * margin))
    }

    private var cardWidth: CGFloat { min(bounds.width, 380) }

    private func place(around hole: CGRect?) -> CGRect {
        let area = bounds, width = cardWidth, height = min(cardHeight, area.height)
        func clampX(_ x: CGFloat, _ w: CGFloat) -> CGFloat { min(max(x, area.minX), area.maxX - w) }
        func clampY(_ y: CGFloat, _ h: CGFloat) -> CGFloat { min(max(y, area.minY), area.maxY - h) }
        guard let hole else { return CGRect(x: area.midX - width / 2, y: area.midY - height / 2, width: width, height: height) }
        let gap: CGFloat = 14
        let vertical = [
            CGRect(x: clampX(hole.midX - width / 2, width), y: hole.maxY + gap, width: width, height: height),
            CGRect(x: clampX(hole.midX - width / 2, width), y: hole.minY - gap - height, width: width, height: height),
        ]
        if let fit = vertical.first(where: { area.contains($0) && !$0.intersects(hole) }) { return fit }
        let right = area.maxX - hole.maxX - gap, left = hole.minX - gap - area.minX
        for (room, onRight) in [(right, true), (left, false)].sorted(by: { $0.0 > $1.0 }) where room >= 250 {
            let w = min(width, room), h = min(area.height, height * max(1, width / w))
            return CGRect(x: onRight ? hole.maxX + gap : hole.minX - gap - w, y: clampY(hole.midY - h / 2, h), width: w, height: h)
        }
        let below = area.maxY - hole.maxY, above = hole.minY - area.minY
        return CGRect(x: clampX(hole.midX - width / 2, width), y: below >= above ? area.maxY - height : area.minY, width: width, height: height)
    }

    @ViewBuilder private func overlay(_ stop: ShellTourStop) -> some View {
        let hole = hole(stop)
        let shown = hole ?? CGRect(x: frames.size.width / 2, y: frames.size.height / 2, width: 0, height: 0)
        let card = place(around: hole)
        ZStack(alignment: .topLeading) {
            ShellTourMask(hole: shown, radius: hole.map(radius) ?? 0)
                .fill(Color.black.opacity(0.62), style: FillStyle(eoFill: true))
                .frame(width: frames.size.width, height: frames.size.height)
                .contentShape(Rectangle())
                .onTapGesture(coordinateSpace: .local) { point in
                    if let hole, hole.contains(point) { tour.next() }
                }
                .accessibilityHidden(true)
            if let hole {
                RoundedRectangle(cornerRadius: radius(hole) + 3, style: .continuous)
                    .strokeBorder(ShellTheme.gold, lineWidth: 2)
                    .shadow(color: ShellTheme.gold.opacity(0.8), radius: 10)
                    .opacity(reduceMotion ? 1 : (pulse ? 1 : 0.55))
                    .frame(width: hole.width + 6, height: hole.height + 6)
                    .offset(x: hole.minX - 3, y: hole.minY - 3)
                    .allowsHitTesting(false)
                    .accessibilityHidden(true)
            }
            ShellTourCard(stop: stop, index: tour.index, count: tour.stops.count, last: tour.last, capabilities: session.capabilities,
                          focused: $focused, height: { if abs(cardHeight - $0) > 0.5 { cardHeight = $0 } },
                          back: { tour.back() }, next: { tour.next() }, skip: { tour.finish() })
                .frame(width: card.width, height: bounds.height, alignment: .top)
                .offset(x: card.minX, y: card.minY)
                .onAppear { tour.card = card }
                .onChange(of: card) { _, new in tour.card = new }
        }
        .frame(width: frames.size.width, height: frames.size.height, alignment: .topLeading)
        .animation(motion, value: shown)
        .animation(motion, value: card)
        .accessibilityElement(children: .contain)
        .accessibilityAddTraits(.isModal)
        .transition(.opacity)
        .onAppear {
            if !reduceMotion { withAnimation(.easeInOut(duration: 0.9).repeatForever(autoreverses: true)) { pulse = true } }
            focused = true
        }
        .onChange(of: tour.index) { _, _ in
            focused = true
            UIAccessibility.post(notification: .screenChanged, argument: nil)
        }
    }
}

private struct ShellTourCard: View {
    let stop: ShellTourStop
    let index: Int, count: Int
    let last: Bool
    let capabilities: ShellSessionCapabilities
    var focused: AccessibilityFocusState<Bool>.Binding
    let height: (CGFloat) -> Void
    let back: () -> Void, next: () -> Void, skip: () -> Void
    @ScaledMetric(relativeTo: .headline) private var mark: CGFloat = 22

    var body: some View {
        ViewThatFits(in: .vertical) {
            panel(scrolls: false)
            panel(scrolls: true)
        }
        .dynamicTypeSize(...DynamicTypeSize.accessibility2)
        .environment(\.colorScheme, .dark)
    }

    private func panel(scrolls: Bool) -> some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack(spacing: 10) {
                dots
                Spacer(minLength: 8)
                Button(action: skip) {
                    Text("Salta").font(.subheadline.weight(.semibold)).foregroundStyle(ShellTheme.muted)
                        .padding(.vertical, 4).padding(.horizontal, 2)
                        .contentShape(Rectangle())
                }
                .buttonStyle(.plain)
                .accessibilityHint(Text("Chiude il tour e riprende il gioco."))
                .accessibilityIdentifier("nw.tour.skip")
            }
            if scrolls {
                ScrollView { words }.scrollBounceBehavior(.basedOnSize)
            } else {
                words
            }
            HStack(spacing: 10) {
                if index > 0 {
                    Button(action: back) { label("Indietro", symbol: "chevron.left", gold: false) }
                        .buttonStyle(ShellPressStyle())
                        .accessibilityIdentifier("nw.tour.back")
                }
                Button(action: next) { label(last ? "Fine" : "Avanti", symbol: last ? "checkmark" : "chevron.right", gold: true) }
                    .buttonStyle(ShellPressStyle())
                    .accessibilityIdentifier(last ? "nw.tour.done" : "nw.tour.next")
            }
        }
        .padding(18)
        .background(RoundedRectangle(cornerRadius: 24, style: .continuous).fill(ShellTheme.paper.opacity(0.98))
            .shadow(color: .black.opacity(0.45), radius: 22, y: 8))
        .overlay(RoundedRectangle(cornerRadius: 24, style: .continuous).strokeBorder(ShellTheme.gold.opacity(0.35), lineWidth: 1))
        .onGeometryChange(for: CGFloat.self) { $0.size.height } action: { height($0) }
        .accessibilityIdentifier("nw.tour.card")
    }

    private var dots: some View {
        HStack(spacing: 6) {
            ForEach(0..<count, id: \.self) { number in
                Capsule()
                    .fill(number == index ? ShellTheme.gold : ShellTheme.muted.opacity(number < index ? 0.7 : 0.3))
                    .frame(width: number == index ? 18 : 7, height: 7)
            }
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(Text(verbatim: L("Passo %ld di %ld", index + 1, count)))
    }

    private var words: some View {
        VStack(alignment: .leading, spacing: 8) {
            HStack(alignment: .firstTextBaseline, spacing: 8) {
                Group {
                    if let symbol = stop.symbol {
                        Image(systemName: symbol).foregroundStyle(ShellTheme.gold)
                    } else {
                        Image(uiImage: ShellTheme.compass).resizable().scaledToFit().frame(width: mark, height: mark).alignmentGuide(.firstTextBaseline) { $0[.bottom] - 4 }
                    }
                }
                .font(.headline)
                .accessibilityHidden(true)
                Text(LocalizedStringKey(stop.title))
                    .font(.headline).foregroundStyle(ShellTheme.ink)
                    .fixedSize(horizontal: false, vertical: true)
                    .accessibilityAddTraits(.isHeader)
                    .accessibilityFocused(focused)
            }
            Text(LocalizedStringKey(stop.body(capabilities)))
                .font(.subheadline).foregroundStyle(ShellTheme.ink.opacity(0.9))
                .fixedSize(horizontal: false, vertical: true)
            if let note = stop.note {
                Label { Text(LocalizedStringKey(note)) } icon: { Image(systemName: "person.crop.circle").foregroundStyle(ShellTheme.gold) }
                    .font(.footnote).foregroundStyle(ShellTheme.muted)
                    .fixedSize(horizontal: false, vertical: true)
            }
        }
        .frame(maxWidth: .infinity, alignment: .leading)
    }

    private func label(_ title: String, symbol: String, gold: Bool) -> some View {
        HStack(spacing: 6) {
            if !gold { Image(systemName: symbol).font(.footnote.weight(.bold)) }
            Text(LocalizedStringKey(title)).lineLimit(1).minimumScaleFactor(0.8)
            if gold { Image(systemName: symbol).font(.footnote.weight(.bold)) }
        }
        .font(.subheadline.weight(.semibold))
        .foregroundStyle(gold ? ShellTheme.onGold : ShellTheme.ink)
        .frame(maxWidth: .infinity, minHeight: 42)
        .background(Capsule().fill(gold ? ShellTheme.gold : Color.white.opacity(0.08)))
        .overlay(Capsule().strokeBorder(gold ? ShellTheme.onGold.opacity(0.4) : Color.white.opacity(0.22), lineWidth: 1))
        .contentShape(Capsule())
    }
}
