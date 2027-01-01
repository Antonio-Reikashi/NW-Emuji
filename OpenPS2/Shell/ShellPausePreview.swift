// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_TOOLS_DEV_IMPORT
import SwiftUI
import UIKit

enum ShellStoreMock {
    static let enabled = ProcessInfo.processInfo.arguments.contains("--nw-store-mock")
    static var folder: URL {
        FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0].appendingPathComponent("StoreMock", isDirectory: true)
    }
    static func argument(_ name: String) -> String? {
        let arguments = ProcessInfo.processInfo.arguments
        guard let index = arguments.firstIndex(of: name), index + 1 < arguments.count else { return nil }
        return arguments[index + 1]
    }
    static func cover(_ title: String) -> URL? {
        guard enabled else { return nil }
        let url = folder.appendingPathComponent("covers/\(title).png")
        return FileManager.default.fileExists(atPath: url.path) ? url : nil
    }
    static func artwork(_ title: String) -> ShellGameArtwork? { cover(title).map { ShellGameArtwork(photo: $0) } }
    static func lounge(_ item: ShellLoungeItem) -> ShellLoungeItem {
        guard let url = cover(item.title) else { return item }
        return ShellLoungeItem(id: item.id, title: item.title, console: item.console, source: item.source, art: url, background: url,
                               favorite: item.favorite, played: item.played, recentRank: item.recentRank, file: item.file)
    }
    static func frame(_ console: ShellConsole) -> UIImage? {
        guard enabled else { return nil }
        let name = argument("--nw-store-frame") ?? console.rawValue
        return UIImage(contentsOfFile: folder.appendingPathComponent("frames/\(name).png").path)
    }
}

@MainActor
@Observable
final class ShellPreviewSession: ShellEmulatorSession {
    let console: ShellConsole
    init(console: ShellConsole) {
        self.console = console
        pauseMenuVisible = !ProcessInfo.processInfo.arguments.contains("--nw-pause-closed")
        editingPad = ProcessInfo.processInfo.arguments.contains("--nw-pause-arrange")
        if editingPad { pauseMenuVisible = false }
    }
    var title: String {
        if let title = ShellStoreMock.argument("--nw-store-title") { return title }
        return switch console {
        case .ps2: "Demo PS2"
        case .psp: "Demo PSP"
        case .n3ds: "Demo 3DS"
        default: "Kotoba no Niwa"
        }
    }
    var capabilities: ShellSessionCapabilities {
        switch console {
        case .ps2: return ShellPS2Session.shared.capabilities
        case .psp: return ShellPSPSession.supported
        case .vita: return ShellVitaSession.supported
        case .nx: return ShellSwitchSession.supported
        case .x360: return ShellX360Session.supported
        case .xbox: return ShellXboxSession.supported
        case .wiiu: return ShellWiiUSession.supported
#if NW_DOLPHIN
        case .gc, .wii: return ShellGCSession.supported(console: console)
#endif
        case .n3ds: return [.fastForward, .snapshot, .study, .arrangePad, .controllerSettings, .consoleSettings, .padToggle]
        default: return [.quickSave, .quickLoad, .fastForward, .snapshot, .study, .arrangePad, .controllerSettings, .consoleSettings, .padToggle]
        }
    }
    var pauseMenuVisible = true
    var editingPad = false
    var controllerConnected: Bool { ProcessInfo.processInfo.arguments.contains("--nw-preview-controller") }
    func quickSave(_ done: @escaping @MainActor (Bool) -> Void) { done(true) }
    func quickLoad(_ done: @escaping @MainActor (Bool) -> Void) { done(false) }
    func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) { done(nil) }
    func manualSlots(_ ready: @escaping @MainActor (ShellManualSlots?) -> Void) {
        let files = ShellStateFiles(folder: NWStorage.documents.appendingPathComponent("nw-preview-states", isDirectory: true), prefix: "slot-", suffix: ".state")
        ready(ShellManualSlots(files: files, save: { slot, done in
            try? FileManager.default.createDirectory(at: files.folder, withIntermediateDirectories: true)
            done((try? Data(count: 1 << 20).write(to: files.url(slot))) != nil)
        }, load: { _, done in done(true) }))
    }
    func study() {
        guard let image = ShellStoreMock.frame(console), let host = UIApplication.shared.shellTopController else { return }
        pauseMenuVisible = false
        ShellStudy.open(image: image, from: host) {}
    }
    func restart() {}
    func quit() { pauseMenuVisible = false }
    func readFPS() -> ShellFPSReading {
        let speed = Double(ShellFastForward.shared.active ? ShellFastForward.speed(self) : 1)
        return pauseMenuVisible ? .paused : .make(fps: (console == .n3ds ? 30 : 60) * speed, speedPercent: 100 * speed)
    }
    func sheet(_ kind: ShellSessionSheet) -> AnyView? { nil }
    func resetPadArrangement(landscape: Bool) {}
    func attachExternal(_ container: ShellExternalContainer?) {}
    func applyThermal(_ mode: ShellThermal.Mode) {}
}

struct ShellPausePreview: View {
    @State private var session: ShellPreviewSession
    @AppStorage private var padVisible: Bool
    init(console: ShellConsole) {
        _session = State(initialValue: ShellPreviewSession(console: console))
        _padVisible = AppStorage(wrappedValue: true, ShellConsoleOptions(console: console).key("visible"))
    }
    private var padConsole: ShellConsole {
        session.console == .wii ? ShellStoreMock.argument("--nw-wii-pad").flatMap { ShellConsole(rawValue: "wii." + $0) } ?? .wii : session.console
    }
    private var controller: Bool { session.controllerConnected && !session.editingPad }
    private var padHidden: Bool { !padVisible && !session.editingPad && !controller }

    var body: some View {
        GeometryReader { geo in
            let safe = UIEdgeInsets(top: geo.safeAreaInsets.top, left: geo.safeAreaInsets.leading,
                                    bottom: geo.safeAreaInsets.bottom, right: geo.safeAreaInsets.trailing)
            let full = CGSize(width: geo.size.width + safe.left + safe.right, height: geo.size.height + safe.top + safe.bottom)
            let frames = frames(full, safe)
            ZStack(alignment: .topLeading) {
                ShellTheme.stage
                placeholderPicture(frames.picture)
                let reserved = [padViewport(frames), frames.chromeLeft, frames.chromeRight, frames.fastForward].filter { !$0.isEmpty }
                if session.console == .ps2 {
                    ShellPadOverlay(visible: !session.pauseMenuVisible && !controller, editing: session.editingPad, safe: safe,
                                    reserved: padHidden ? reserved : [], picture: frames.picture, token: "preview|\(padVisible)")
                        .frame(width: full.width, height: full.height)
                } else if !session.pauseMenuVisible, !controller {
                    ShellConsolePadSurface(console: padConsole, editing: session.editingPad, token: padVisible ? 1 : 0, viewport: padViewport(frames),
                                           safe: safe, reserved: session.console == .ps1 && !padHidden ? [] : reserved, picture: frames.picture, session: frames)
                        .frame(width: full.width, height: full.height)
                }
                let touring = ShellTour.shared.showsChrome(session)
                if session.editingPad { ShellEditBanner(session: session, frames: frames) }
                else if !session.pauseMenuVisible || touring { ShellSessionChrome(session: session, frames: frames) }
                if (session.pauseMenuVisible && !touring) || ShellFastForward.shared.peeking { ShellPauseLayer(session: session, frames: frames) }
                ShellTourLayer(session: session, frames: frames)
            }
            .frame(width: full.width, height: full.height, alignment: .topLeading)
            .coordinateSpace(.named(ShellTour.space))
            .offset(x: -safe.left, y: -safe.top)
        }
        .persistentSystemOverlays(.hidden)
        .onAppear {
            if let mode = ShellStoreMock.argument("--nw-preview-slots").flatMap(ShellSlotMode.init) { ShellSessionCenter.shared.requestedSlotMode = mode }
        }
        .task {
            if ProcessInfo.processInfo.arguments.contains("--nw-ff-held") {
                try? await Task.sleep(for: .seconds(1))
                ShellFastForward.shared.press(session)
            }
            guard let delay = ShellStoreMock.argument("--nw-store-study").flatMap(Double.init) else { return }
            try? await Task.sleep(for: .seconds(delay))
            session.study()
        }
    }

    private func frames(_ size: CGSize, _ safe: UIEdgeInsets) -> ShellChromeFrames {
        let console = session.console
        if console == .ps2 {
            return ShellChromeFrames(ShellPadGeometry.frames(size: size, safe: safe, controller: controller, padHidden: padHidden), size: size, safe: safe)
        }
        if console == .ps1 {
            let options = ShellConsoleOptions(console: console)
            return ShellChromeFrames(ShellPadGeometry.frames(size: size, safe: safe, layout: options.layout, userScale: options.scale, controller: controller,
                                                             padHidden: padHidden, console: console), size: size, safe: safe)
        }
        let landscape = size.width > size.height
        let ndsLayout = UserDefaults.standard.string(forKey: "nw.play.nds.layout")
        let ndsSide = ndsLayout == "side" || (ndsLayout != "stacked" && landscape)
        var aspect = console.aspect
        if console == .n3ds { aspect = landscape ? 3 : 5 / 6 }
        else if console.handheld { aspect = 480 / 272 }
        else if console == .nds { aspect = ndsSide ? 8 / 3 : 2 / 3 }
        let edgePad = landscape && console.edgePad(size)
        return ShellSessionLayout.frames(size: size, safe: safe, aspect: aspect, physical: edgePad || controller,
                                         tallPicture: console == .n3ds || console == .nds, padHidden: padHidden, controller: controller,
                                         deck: console.classic ? ShellSessionLayout.retroDeck : 0,
                                         ndsLarge: console == .nds && landscape && ShellSessionLayout.ndsAutomatic)
    }

    private func padViewport(_ frames: ShellChromeFrames) -> CGRect {
        let console = session.console
        guard frames.landscape, !padHidden, console.edgePad(frames.size) else { return frames.padExclusion }
        if console.classic { return ShellSessionLayout.retroClear(frames) }
        return console.handheld ? frames.picture.insetBy(dx: min(frames.picture.width * 0.24, 160), dy: 0)
                                : frames.picture.insetBy(dx: min(frames.picture.width * 0.28, 190), dy: 0)
    }

    private func placeholderPicture(_ rect: CGRect) -> some View {
        let shape = RoundedRectangle(cornerRadius: 14, style: .continuous)
        if let frame = ShellStoreMock.frame(session.console) {
            return AnyView(Image(uiImage: frame).resizable().frame(width: rect.width, height: rect.height).clipShape(shape)
                .overlay(shape.strokeBorder(Color.white.opacity(0.08), lineWidth: 1)).offset(x: rect.minX, y: rect.minY))
        }
        return AnyView(ZStack {
            shape.fill(LinearGradient(colors: [ShellTheme.panelHigh, ShellTheme.control], startPoint: .topLeading, endPoint: .bottomTrailing))
            Image(uiImage: ShellTheme.compass).resizable().scaledToFit().frame(width: min(rect.width, rect.height) * 0.35).opacity(0.35)
            VStack {
                Spacer()
                Text(session.console.title).font(ShellTheme.display(14)).foregroundStyle(ShellTheme.muted).padding(.bottom, 10)
            }
            shape.strokeBorder(Color.white.opacity(0.08), lineWidth: 1)
        }
        .frame(width: rect.width, height: rect.height)
        .offset(x: rect.minX, y: rect.minY))
    }
}
#endif
