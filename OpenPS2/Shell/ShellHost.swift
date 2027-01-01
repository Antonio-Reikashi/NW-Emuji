// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import GameController
import SwiftUI
import UIKit

@MainActor
@objc(ARMSX2ControllerEventHostViewController)
final class ShellControllerEventHost: GCEventViewController {
    private let content: UIViewController

    @objc init(contentController: UIViewController) {
        content = contentController
        super.init(nibName: nil, bundle: nil)
        controllerUserInteractionEnabled = false
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    override func viewDidLoad() {
        super.viewDidLoad()
        view.backgroundColor = .black
        if #available(iOS 26.0, *) {
            let events = GCEventInteraction()
            events.handledEventTypes = .gamepad
            events.receivesEventsInView = false
            view.addInteraction(events)
        }
        addChild(content)
        content.view.frame = view.bounds
        content.view.autoresizingMask = [.flexibleWidth, .flexibleHeight]
        view.addSubview(content.view)
        content.didMove(toParent: self)
    }

    override var childForStatusBarHidden: UIViewController? { children.last }
    override var childForStatusBarStyle: UIViewController? { children.last }
    override var childForHomeIndicatorAutoHidden: UIViewController? { children.last }
    override var childForScreenEdgesDeferringSystemGestures: UIViewController? { children.last }
}

@MainActor
final class ShellHostingController: UIHostingController<ShellRootView> {
    private var observation: Any?

    init() {
        ShellSongMatch.prepare()
        super.init(rootView: ShellRootView())
        observation = NotificationCenter.default.addObserver(forName: ShellState.chromeChanged, object: nil, queue: .main) { [weak self] _ in
            MainActor.assumeIsolated {
                self?.setNeedsStatusBarAppearanceUpdate()
                self?.setNeedsUpdateOfHomeIndicatorAutoHidden()
                self?.setNeedsUpdateOfScreenEdgesDeferringSystemGestures()
            }
        }
    }

    @available(*, unavailable)
    required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }

    private var externalDisplayRegistration: AnyObject?

    override func viewDidLoad() {
        super.viewDidLoad()
        if #available(iOS 27.0, *) {
            let configuration = UISceneConfiguration(name: "External Display", sessionRole: .windowExternalDisplayNonInteractive)
            if let delegate = NSClassFromString("ARMSX2ExternalDisplaySceneDelegate") { configuration.delegateClass = delegate }
            externalDisplayRegistration = registerSceneAccessory(.externalNonInteractive(sceneConfiguration: configuration))
        }
    }

#if NW_TOOLS_DEV_IMPORT
    private var playing: Bool { ShellState.shared.screen == .playing || ProcessInfo.processInfo.arguments.contains("--nw-pause-preview") }
#else
    private var playing: Bool { ShellState.shared.screen == .playing }
#endif
    override var prefersStatusBarHidden: Bool { playing ? ShellGameStatusBar.hidden(in: self) : ShellLoungeChrome.immersive }
    override var preferredStatusBarUpdateAnimation: UIStatusBarAnimation { .fade }
    override func viewWillTransition(to size: CGSize, with coordinator: any UIViewControllerTransitionCoordinator) {
        super.viewWillTransition(to: size, with: coordinator)
        ShellGameStatusBar.follow(coordinator, self)
    }
    override var prefersHomeIndicatorAutoHidden: Bool { playing || ShellLoungeChrome.immersive }
    override var preferredScreenEdgesDeferringSystemGestures: UIRectEdge { playing ? .all : [] }
    override var preferredStatusBarStyle: UIStatusBarStyle { .lightContent }
}

@objc public class SwiftUIHost: NSObject {
    @MainActor @objc(handleControllerPressesEvent:)
    public static func handleControllerPressesEvent(_ event: UIPressesEvent) -> Bool { false }

    @MainActor @objc(createControllerEventHostWithContentController:)
    public static func createControllerEventHost(contentController: UIViewController) -> UIViewController {
        ShellControllerEventHost(contentController: contentController)
    }

    @MainActor @objc public static func suppressAutomaticGameStartup() {}

    @MainActor @objc public static func createMenuController() -> UIViewController {
        let host = ShellHostingController()
        host.view.backgroundColor = .clear
        host.view.isOpaque = false
        return host
    }

    @MainActor @objc public static func createExternalDisplayController() -> UIViewController {
        let host = UIHostingController(rootView: ShellExternalDisplay())
        host.view.backgroundColor = .black
        return host
    }

    @MainActor @objc public static func setExternalDisplayConnected(_ connected: Bool) {
        ShellExternalScreen.shared.setConnected(connected)
    }

    @MainActor @objc public static func triggerDeviceHaptic(large: UInt, small: UInt) {
        ShellHaptics.shared.rumble(large: large, small: small)
    }
}

@MainActor
final class ShellHaptics {
    static let shared = ShellHaptics()
    private let heavy = UIImpactFeedbackGenerator(style: .heavy)
    private let light = UIImpactFeedbackGenerator(style: .light)
    private var last = Date.distantPast

    func rumble(large: UInt, small: UInt) {
        guard large > 0 || small > 0, Date().timeIntervalSince(last) > 0.06 else { return }
        last = Date()
        if large > 0 { heavy.impactOccurred(intensity: min(1, CGFloat(large) / 255)) }
        else { light.impactOccurred(intensity: min(1, CGFloat(small) / 255)) }
    }
}

struct ShellRenderSurface: UIViewRepresentable {
    func makeUIView(context: Context) -> UIView {
        let view = ARMSX2Bridge.gameRenderView()
        view.isUserInteractionEnabled = false
        return view
    }
    func updateUIView(_ view: UIView, context: Context) {}
}

extension UIApplication {
    @MainActor var shellTopController: UIViewController? {
        let scene = connectedScenes.first { $0.session.role == .windowApplication } as? UIWindowScene
        var top = scene?.keyWindow?.rootViewController ?? scene?.windows.first?.rootViewController
        while let presented = top?.presentedViewController { top = presented }
        return top
    }
}

@objc class DeepLinkBridge: NSObject {
    @objc @discardableResult
    static func handle(_ url: URL) -> Bool {
        Task { @MainActor in ShellLinks.open(url) }
        return true
    }
}

@MainActor
enum ShellLinks {
    static func open(_ url: URL) {
        let state = ShellState.shared
        if url.isFileURL {
            ShellImportCenter.shared.importOpened(url)
            return
        }
        guard let parts = URLComponents(url: url, resolvingAgainstBaseURL: false), parts.host == "play",
              let name = parts.queryItems?.first(where: { $0.name == "game" })?.value, !name.contains("..") else { return }
        let system: NWPlayerSystem = url.scheme == "nwpsp" ? .psp : .ps2
        guard let game = NWPlayerLibrary.games().first(where: { $0.system == system && ($0.relativePath == name || $0.title == name) }) else {
            state.message = "Il gioco richiesto non è nella libreria."
            return
        }
        ShellLibraryMemory.played(game.id)
        if system == .psp { state.startPSP(path: game.url.path) } else { state.boot(iso: game.relativePath) }
    }
}
