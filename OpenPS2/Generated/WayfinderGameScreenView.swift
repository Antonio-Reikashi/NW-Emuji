// SPDX-License-Identifier: GPL-3.0-or-later
// SPDX-License-Identifier: GPL-3.0+

import SwiftUI
import UIKit
import GameController
import Observation

private let runtimeMenuStateChangedNotification = Notification.Name("ARMSX2iOSRuntimeMenuStateChanged")
private let retroAchievementsToastNotification = Notification.Name("ARMSX2RetroAchievementsNotification")

private extension View {
    func gameplayLaunchChrome(visible: Bool) -> some View {
        opacity(visible ? 1 : 0)
            .allowsHitTesting(visible)
            .accessibilityHidden(!visible)
            .animation(.easeOut(duration: 0.30), value: visible)
    }
}

private enum EmulationOnlyNativeReleaseFlag {
    static let patches: UInt = 1 << 0
    static let discordPresence: UInt = 1 << 1
    static let pine: UInt = 1 << 2
    static let achievements: UInt = 1 << 3
    static let inputRecording: UInt = 1 << 4
    static let osd: UInt = 1 << 5
}

private struct RetroAchievementsToast: Equatable {
    let categoryTitle: String
    let title: String
    let message: String
    let badgePath: String?
    let symbolName: String?
    let imageData: Data?
}

@MainActor
@Observable
private final class PerGameLivePreviewToastState {
    private(set) var status: PerGameLivePreviewStatus?

    func present(_ next: PerGameLivePreviewStatus) {
        guard status?.value != next.value else { return }
        withAnimation(.easeOut(duration: 0.14)) {
            status = next
        }
    }

    func clear() {
        guard status != nil else { return }
        withAnimation(.easeIn(duration: 0.14)) {
            status = nil
        }
    }
}

private struct GameScreenStatusToastOverlay: View {
    let livePreview: PerGameLivePreviewToastState?
    @ObservedObject var fallback: TransientBannerController<String>
    let bottomPadding: CGFloat
    let horizontalPadding: CGFloat

    var body: some View {
        if let message = livePreview?.status?.value ?? fallback.content {
            Text(message)
                .font(.callout.weight(.semibold))
                .foregroundStyle(.white)
                .contentTransition(
                    .numericText(
                        countsDown: livePreview?.status?.countsDown ?? false
                    )
                )
                .animation(.easeOut(duration: 0.14), value: message)
                .padding(.horizontal, 14)
                .padding(.vertical, 10)
                .background(.black.opacity(0.72), in: Capsule())
                .padding(.bottom, bottomPadding)
                .padding(.horizontal, horizontalPadding)
                .transition(.opacity.combined(with: .move(edge: .bottom)))
        }
    }
}

private struct PerGameLivePreviewExitOverlay: View {
    let controllerInput: MenuControllerInputRouter?
    let stopsWithCircle: Bool
    let onExit: () -> Void

    @Environment(\.uiContentTextColour) private var textColour
    @State private var exitRequested = false

    var body: some View {
        ZStack(alignment: .top) {
            Color.clear
                .contentShape(Rectangle())
                .onTapGesture {
                    requestExit(fromController: false)
                }

            Label(
                stopsWithCircle
                    ? "Tap or press Circle to return"
                    : "Tap or press any button to return",
                systemImage: "gamecontroller.fill"
            )
            .font(.callout.weight(.semibold))
            .foregroundStyle(textColour)
            .padding(.horizontal, 16)
            .padding(.vertical, 10)
            .glassSurface(
                clear: false,
                forceClear: false,
                cornerRadius: 22
            )
            .padding(.horizontal, 20)
            .padding(.top, 22)
            .allowsHitTesting(false)
        }
        .ignoresSafeArea()
        .onAppear {
            controllerInput?.setNavigationCaptured(
                true,
                owner: MenuControllerNavigationCaptureOwner
                    .perGameLivePreview,
                priority: 1_000
            )
        }
        .onDisappear {
            controllerInput?.setNavigationCaptured(
                false,
                owner: MenuControllerNavigationCaptureOwner
                    .perGameLivePreview,
                priority: 1_000
            )
        }
        .onChange(of: controllerInput?.latestEvent) { _, event in
            guard let event,
                  event.captureOwner
                    == MenuControllerNavigationCaptureOwner
                        .perGameLivePreview else { return }
            if event.command == .back {
                requestExit(fromController: true)
            } else if stopsWithCircle,
                      event.command.horizontalComponent != nil {
                _ = controllerInput?.adjustPerGameLivePreview(event.command)
            } else if !stopsWithCircle {
                requestExit(fromController: true)
            }
        }
    }

    private func requestExit(fromController: Bool) {
        guard !exitRequested else { return }
        exitRequested = true
        if fromController {
            controllerInput?.playFeedback(.back)
        } else {
            MenuAudioPackManager.shared.playEvent(.return)
            controllerInput?.playTouchHaptics(.back)
        }
        onExit()
    }
}

private struct RetroAchievementEntry: Identifiable, Equatable {
    let id: Int
    let title: String
    let description: String
    let badgePath: String?
    let measuredProgress: String
    let points: Int
    let state: Int
    let category: Int
    let bucket: Int
    let measuredPercent: Double

    init?(dictionary: [String: Any]) {
        guard let idNumber = dictionary["id"] as? NSNumber else { return nil }
        id = idNumber.intValue
        title = dictionary["title"] as? String ?? ""
        description = dictionary["description"] as? String ?? ""
        let rawBadgePath = (dictionary["badgePath"] as? String ?? "").trimmingCharacters(in: .whitespacesAndNewlines)
        badgePath = rawBadgePath.isEmpty ? nil : rawBadgePath
        measuredProgress = dictionary["measuredProgress"] as? String ?? ""
        points = (dictionary["points"] as? NSNumber)?.intValue ?? 0
        state = (dictionary["state"] as? NSNumber)?.intValue ?? 0
        category = (dictionary["category"] as? NSNumber)?.intValue ?? 0
        bucket = (dictionary["bucket"] as? NSNumber)?.intValue ?? 0
        measuredPercent = (dictionary["measuredPercent"] as? NSNumber)?.doubleValue ?? 0
    }

    var isUnlocked: Bool { state == 2 }
    var isUnsupported: Bool { state == 3 || bucket == 3 }
    var isUnofficial: Bool { (category & 2) != 0 || bucket == 4 }
    var isActiveChallenge: Bool { bucket == 6 || bucket == 7 }
}

private struct GameScreenSizePreferenceKey: PreferenceKey {
    static let defaultValue: CGSize = .zero
    static func reduce(value: inout CGSize, nextValue: () -> CGSize) {
        value = nextValue()
    }
}

private enum OverlayRoute: Equatable {
    case hidden
    case paused
    case pausedPresenting(QuickMenuDestination)
}

@MainActor
func portraitGameSplit(
    _ geo: GeometryProxy,
    deckHeight: CGFloat,
    fold: CGRect?,
    refitting snapshot: PadLayoutSnapshot?,
    analogStickScale: Float
) -> (gameHeight: CGFloat, fitted: PadLayoutSnapshot?, fit: PadPortraitFit?) {
    let barBase = geo.safeAreaInsets.bottom - GameplayControllerShortcutHelpOverlay.homeIndicatorSink(geo.safeAreaInsets.bottom)
    let stickScale = CGFloat(SettingsStore.clampedAnalogStickScale(analogStickScale))
    let envelope = snapshot?.portraitEnvelope(analogStickScale: stickScale)
    let padFloor = envelope.map {
        max(0, deckHeight - ($0.height * PadPortraitFit.outerMinimumScale + PadPortraitFit.topGap + barBase))
    } ?? .infinity
    let gameHeight = fold?.minY ?? min(geo.size.width * 3 / 4, deckHeight * 0.6, padFloor)
    let deck = CGSize(width: geo.size.width, height: deckHeight - gameHeight - (fold?.height ?? 0))
    let fit = envelope.flatMap { PadPortraitFit(envelope: $0, deck: deck, barBase: barBase) }
    let fitted = fit.flatMap { snapshot?.fittedToPortraitDeck($0, size: deck, analogStickScale: stickScale) } ?? snapshot
    return (gameHeight, fitted, fit)
}

@MainActor
func landscapePadInsets(_ geo: GeometryProxy, screen: CGSize) -> EdgeInsets {
    AppState.shared.hingePresent && usesLargeLayout(windowSize: screen)
        ? EdgeInsets(top: 0, leading: geo.safeAreaInsets.leading, bottom: 0, trailing: geo.safeAreaInsets.trailing)
        : EdgeInsets()
}

struct EmulationOnlyGameView: View {
    @State private var appState = AppState.shared
    @State private var settings = SettingsStore.shared
    @State private var dynamicSettings = DynamicThumbstickSettings.shared
    @State private var touchActionSession = VirtualPadTouchActionSession()

    @ViewBuilder
    var body: some View {
        if appState.emulationOnlyPresentation == .minimal {
            PhoneGameSurface()
                .ignoresSafeArea()
                .accessibilityElement(children: .ignore)
                .accessibilityLabel(Text("Game display"))
                .accessibilityAddTraits(.isImage)
                .persistentSystemOverlays(
                    settings.hideGameplayStatusBar ? .hidden : .automatic
                )
                .onAppear(perform: preparePresentation)
                .onDisappear(perform: releasePresentation)
        } else {
            retainedGameplayView
                .persistentSystemOverlays(
                    settings.hideGameplayStatusBar ? .hidden : .automatic
                )
                .onAppear(perform: preparePresentation)
                .onDisappear(perform: releasePresentation)
        }
    }

    private var retainedGameplayView: some View {
        GeometryReader { geometry in
            let screen = CGSize(
                width: geometry.size.width + geometry.safeAreaInsets.leading + geometry.safeAreaInsets.trailing,
                height: geometry.size.height + geometry.safeAreaInsets.top + geometry.safeAreaInsets.bottom
            )
            let isLandscape = screen.width > screen.height

            Group {
                if appState.emulationOnlyPresentation.showsVirtualControls && !isLandscape {
                    VStack(spacing: 0) {
                        let deckHeight = screen.height - geometry.safeAreaInsets.top
                        let fold = geometry.activeFold(book: false)
                        let (gameHeight, fittedSnapshot, fit) = portraitGameSplit(
                            geometry,
                            deckHeight: deckHeight,
                            fold: fold,
                            refitting: appState.hingePresent
                                ? appState.emulationOnlyPresentation.padLayoutSnapshot ?? PadLayoutStore.shared.snapshot() : nil,
                            analogStickScale: settings.analogStickScale
                        )
                        accessibleMetalSurface
                            .frame(height: gameHeight)
                            .clipped()
                            .overlay { dynamicCrosshairOverlay }
                        if let fold {
                            Color.black.frame(height: fold.height)
                        }

                        ZStack {
                            Color.black
                            retainedVirtualControls(isLandscape: false, screen: screen, fittedSnapshot: fittedSnapshot, fitScale: fittedSnapshot == nil ? nil : fit?.scale ?? 1)
                        }
                        .frame(maxWidth: .infinity, maxHeight: .infinity)
                    }
                    .ignoresSafeArea([.container, .keyboard], edges: .bottom)
                    .background(Color.black.ignoresSafeArea())
                } else {
                    let padInsets = landscapePadInsets(geometry, screen: screen)
                    ZStack {
                        accessibleMetalSurface
                        if appState.emulationOnlyPresentation.showsVirtualControls {
                            retainedVirtualControls(isLandscape: true, screen: screen)
                                .padding(padInsets)
                        }
                        dynamicCrosshairOverlay
                    }
                    .ignoresSafeArea()
                }
            }
        }
    }

    private var accessibleMetalSurface: some View {
        PhoneGameSurface()
            .accessibilityElement(children: .ignore)
            .accessibilityLabel(Text("Game display"))
            .accessibilityAddTraits(.isImage)
    }

    private func retainedVirtualControls(isLandscape: Bool, screen: CGSize, fittedSnapshot: PadLayoutSnapshot? = nil, fitScale: CGFloat? = nil) -> some View {
        VirtualControllerView(
            isLandscape: isLandscape,
            layoutSnapshot: fittedSnapshot ?? appState.emulationOnlyPresentation.padLayoutSnapshot,
            skinDescriptor: appState.emulationOnlyPresentation.padSkinDescriptor,
            touchActionSession: touchActionSession,
            largeLayout: usesLargeLayout(windowSize: screen),
            fitScale: fitScale
        )
        .gameplayLaunchChrome(visible: appState.gameplayLaunchControlsVisible)
    }

    private var dynamicCrosshairOverlay: some View {
        DynamicAimCrosshairOverlay(
            settings: dynamicSettings,
            leftRuntime: touchActionSession.left.crosshairState,
            rightRuntime: touchActionSession.right.crosshairState
        )
        .gameplayLaunchChrome(visible: appState.gameplayLaunchControlsVisible)
    }

    private func preparePresentation() {
        appState.hideStatusBar = settings.hideGameplayStatusBar
        appState.hideHomeIndicator = true
        UIApplication.shared.isIdleTimerDisabled = true

        DispatchQueue.main.async {
            guard appState.isEmulationOnlyMode else { return }
            appState.hideStatusBar = settings.hideGameplayStatusBar
            appState.hideHomeIndicator = true
            UIApplication.shared.isIdleTimerDisabled = true
        }
    }

    private func releasePresentation() {
        if case .menu = appState.currentScreen {
            appState.hideStatusBar = settings.hideMenuStatusBar
            appState.hideHomeIndicator = false
        }
        UIApplication.shared.isIdleTimerDisabled = false
    }
}

struct GameScreenView: View {
    let showsGameplayControllerShortcutHelp: Bool

    @State private var appState = AppState.shared
    @State private var settings = SettingsStore.shared
    @State private var dynamicSettings = DynamicThumbstickSettings.shared
    @State private var layoutPresets = PadLayoutPresetStore.shared
    @State private var skinLibrary = VPadSkinLibraryStore.shared
    @State private var touchActionSession = VirtualPadTouchActionSession()
    @Environment(\.menuControllerInputRouter) private var controllerInput
    @State private var userVirtualPadVisible = true
    @State private var externalControllerConnected = false
    @State private var fullScreen = false
    @State private var menuButtonHidden = false
    @State private var vmMenuAvailable = false
    @State private var gameMenuAvailable = false
    @State private var noJITFallbackActive = false
    @State private var overlayRoute: OverlayRoute = .hidden
    @State private var pauseMenuChild: QuickMenuDestination?
    @State private var pauseCardFoldMemory: QuickMenuFoldMemory?
    @State private var cheatsSession = CheatsPatchesManagerView.Session()
    @State private var runtimePerGameSettingsEntry: ISOEntry?
    @State private var runtimePerGameSettings: [String: Any]?
    @State private var runtimePerGameStartsInGameController = false
    @State private var runtimePerGameStartsInShaders = false
    @State private var runtimePerGameLivePreviewPresentation:
        PerGameLivePreviewPresentation = .editing
    @State private var runtimePerGameLivePreviewDismissRequest: UInt64 = 0
    @State private var runtimePerGameLivePreviewToast:
        PerGameLivePreviewToastState?
    @State private var resumeGameplayTask: Task<Void, Never>?
    @State private var quickMenuResourceReleaseTask: Task<Void, Never>?
    @State private var runtimePadLayoutIdentity: PadLayoutGameIdentity?
    @State private var runtimeControllerSkinProposals:
        [AutomaticCustomSkinProposal] = []
    @State private var runtimeControllerSkinSelectionIndex = 0
    @State private var runtimeControllerSkinSetsLayout = false
    @State private var runtimeControllerSkinCatalogTask: Task<Void, Never>?
    @StateObject private var statusBanner = TransientBannerController<String>(defaultDisplayDuration: Self.briefStatusDisplayDuration)
    @StateObject private var achievementsBanner = TransientBannerController<RetroAchievementsToast>(defaultDisplayDuration: Self.retroAchievementsToastDisplayDuration, queuesConcurrentPresentations: true)
    @State private var runtimeOverlayPauseActive = false
    @State private var saveStateShortcutOperationActive = false
    private let saveStateUndo = SaveStateUndoModel.shared
    @State private var runtimeShortcutSpeedPercent: Int?
    @State private var previousHideHomeIndicator = false
    @State private var previousHideStatusBar = false
    @State private var wasBackgrounded = false
    @State private var padRebuildToken = 0
    @State private var menuButtonRevealed = false
    @State private var menuRevealTask: Task<Void, Never>?
    @State private var screenIsLandscape = true
    @State private var emulationOnlyTransitionTask: Task<Void, Never>?
    @State private var emulationOnlyActivationInFlight = false
    @State private var pendingEmulationOnlyPresentation: EmulationOnlyPresentation?

    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    private static let briefStatusDisplayDuration: TimeInterval = 2.2
    private static let importantStatusDisplayDuration: TimeInterval = 6.0
    private static let retroAchievementsToastDisplayDuration: TimeInterval = 5.0

    private var displaySafeAreaInsets: UIEdgeInsets {
        UIApplication.shared.appWindowScene?.windows.first?.safeAreaInsets ?? .zero
    }

    @ViewBuilder
    private var pauseMenuOverlay: some View {
        if case .paused = overlayRoute {
            GameOverlayContainer(
                onTapOutside: { overlayRoute = .hidden },
                frameMode: .landscapePanel,
                bottomReserve: controllerInput?.hasConnectedController == true
                    ? GameplayControllerShortcutHelpOverlay.pauseCardReserve : 0,
                spreadsAcrossFold: true
            ) { metrics in
                QuickMenuView(
                    settings: settings,
                    padVisible: $userVirtualPadVisible,
                    fullScreen: $fullScreen,
                    menuButtonHidden: $menuButtonHidden,
                    vmMenuAvailable: vmMenuAvailable,
                    gameMenuAvailable: gameMenuAvailable,
                    virtualPadHiddenByController: virtualPadHiddenByController,
                    shaderChainAvailable: true,
                    gameTitle: currentRuntimeGameName(),
                    variant: metrics.variant,
                    returningFrom: pauseMenuChild,
                    foldMemory: $pauseCardFoldMemory,
                    activePadLayoutName: activePadLayoutDisplayName,
                    activeControllerSkinName:
                        effectivePadSkinDescriptor.displayName,
                    onCycleOSD: { cycleOsdPreset() },
                    onOpen: { destination in
                        openPauseMenuChild(destination)
                    },
                    onClearCache: {
                        overlayRoute = .hidden
                        clearCurrentGameCache()
                    },
                    onBackToMenu: {
                        appState.returnToMenu()
                        if settings.autoSaveEnabled, settings.autoSaveOnLeave {
                            SaveStateAutoSave.shared.save(leaving: true) { _ in }
                        }
                    },
                    onStop: {
                        MenuAudioPackManager.shared
                            .playStoppingGameOnMainInterface()
                        if settings.hapticFeedback { GameEventHaptics.shared.medium.impactOccurred() }
                        overlayRoute = .hidden
                        appState.returnToMenu()
                        appState.stopGame()
                    },
                    onResume: {
                        if settings.hapticFeedback { GameEventHaptics.shared.light.impactOccurred() }
                        resumeGameplayAfterControllerRelease()
                    }
                )
            }
        }
    }

    @ViewBuilder
    private var runtimeQuickMenuOverlay: some View {
        switch overlayRoute {
        case .hidden:
            EmptyView()
        case .paused:
            pauseMenuOverlay.id(screenIsLandscape)
        case .pausedPresenting(let destination):
            switch destination {
            case .padLayout:
                PadLayoutEditView(
                    onDismiss: { finishRuntimePadLayoutEditing() },
                    context: runtimePadLayoutEditorContext
                )
                .frame(
                    maxWidth: .infinity,
                    maxHeight: .infinity,
                    alignment: .top
                )
            case .perGame, .gameController, .shaders:
                ZStack {
                    GameOverlayContainer(frameMode: .landscapePanel) { _ in
                        runtimePerGameSettingsContent
                    }
                    .opacity(
                        runtimePerGameLivePreviewPresentation.hidesSettingsUI
                            ? 0
                            : 1
                    )
                    .allowsHitTesting(
                        runtimePerGameLivePreviewPresentation == .editing
                    )
                    .accessibilityHidden(
                        runtimePerGameLivePreviewPresentation.hidesSettingsUI
                    )

                    if runtimePerGameLivePreviewPresentation.hidesSettingsUI {
                        PerGameLivePreviewExitOverlay(
                            controllerInput: controllerInput,
                            stopsWithCircle:
                                settings.perGameLivePreviewStopsWithCircle
                        ) {
                            runtimePerGameLivePreviewDismissRequest &+= 1
                        }
                        .transition(.opacity)
                        .zIndex(20_100)
                    }
                }
            case .controllerSkin:
                runtimeControllerSkinPicker
            case .saveStates:
                GameOverlayContainer(frameMode: .landscapePanel, ipadPortraitHeightCap: .infinity) { metrics in
                    SaveStatesPanel(
                        settings: settings,
                        undo: saveStateUndo,
                        variant: metrics.isLandscape || !screenIsLandscape ? metrics.variant : .phonePortrait,
                        landscape: screenIsLandscape,
                        gameTitle: currentRuntimeGameName(),
                        statusHandler: { message, isImportant in
                            presentStatusMessage(
                                message,
                                displayDuration: isImportant
                                    ? Self.importantStatusDisplayDuration
                                    : Self.briefStatusDisplayDuration
                            )
                        },
                        onLoaded: resumeGameplayAfterControllerRelease,
                        onClose: { overlayRoute = .paused },
                        onOpenControllerMacros: { openPauseMenuChild(.gameController) }
                    )
                }
            case .changeDisc:
                GameOverlayContainer(frameMode: .landscapePanel) { metrics in
                    ChangeDiscPanel(
                        settings: settings,
                        variant: metrics.variant,
                        discs: availableDiscSwapNames,
                        driveDisc: ARMSX2Bridge.discInDriveName(),
                        onEject: {
                            ejectDisc()
                            overlayRoute = .paused
                        },
                        onInsert: { disc in
                            changeDisc(to: disc)
                            overlayRoute = .paused
                        },
                        onRestart: restartWithDisc,
                        onClose: { overlayRoute = .paused }
                    )
                }
            case .resetROM:
                runtimeResetROMAlert
            case .speed where appState.hingePartiallyOpen:
                GameOverlayContainer(frameMode: .landscapePanel) { _ in
                    SpeedControlPanel(settings: settings, onClose: { overlayRoute = .paused })
                        .glassSurface(clear: false, cornerRadius: 26)
                }
                .accessibilityElement(children: .contain)
                .accessibilityAction(.escape) { overlayRoute = .paused }
            case .retroAchievements where appState.hingePartiallyOpen:
                GameOverlayContainer(frameMode: .landscapePanel) { _ in
                    RetroAchievementsGamePanel(settings: settings, onClose: { overlayRoute = .paused })
                        .glassSurface(clear: false, cornerRadius: 26)
                }
                .accessibilityElement(children: .contain)
                .accessibilityAction(.escape) { overlayRoute = .paused }
            case .cheats where appState.hingePartiallyOpen:
                GameOverlayContainer(frameMode: .landscapePanel) { _ in
                    CheatsPatchesManagerView(
                        isoName: ARMSX2Bridge.currentGameISOName() ?? "",
                        gameTitle: "",
                        launchContext: .inGame,
                        controllerInput: controllerInput,
                        onClose: { overlayRoute = .paused },
                        session: cheatsSession
                    )
                }
                .accessibilityElement(children: .contain)
                .accessibilityAction(.escape) { overlayRoute = .paused }
            case .speed, .cheats,
                 .retroAchievements:
                EmptyView()
            }
        }
    }

    private var runtimeResetROMAlert: some View {
        ControllerNavigationAlert(
            title: settings.localized("Reset ROM?"),
            message: settings.localized(
                "Restart the current game? Unsaved progress will be lost."
            ),
            actions: [
                .init(
                    id: "cancel",
                    title: settings.localized("Cancel")
                ),
                .init(
                    id: "reset",
                    title: settings.localized("Reset ROM"),
                    isDestructive: true
                ),
            ],
            selectedIndex: 0,
            onSelect: { index in
                if index == 0 {
                    overlayRoute = .paused
                } else {
                    resetCurrentROM()
                }
            },
            onDismiss: {
                overlayRoute = .paused
            }
        )
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput,
            scopeKey: "runtime.reset-rom-confirmation",
            priority: 320,
            orbStyle: .plain,
            onBack: {
                overlayRoute = .paused
                return true
            },
            usesExplicitTargetGeometryOnly: true,
            preferredInitialFocusLabel: settings.localized("Cancel")
        )
    }

    var body: some View {
        GeometryReader { geo in
            let screen = CGSize(
                width: geo.size.width + geo.safeAreaInsets.leading + geo.safeAreaInsets.trailing,
                height: geo.size.height + geo.safeAreaInsets.top + geo.safeAreaInsets.bottom
            )
            let isLandscape = screen.width > screen.height

            Group {
                if externalControllerConnected && settings.autoHideVirtualPadWhenControllerConnected {
                    wayfinderPhysicalControllerSurface(geo:geo,screen:screen)
                } else if isLandscape {
                    let padInsets = landscapePadInsets(geo, screen: screen)
                    let nwInsets=UIEdgeInsets(top:geo.safeAreaInsets.top,left:geo.safeAreaInsets.leading,bottom:geo.safeAreaInsets.bottom,right:geo.safeAreaInsets.trailing)
                    let nwFrame=NWWayfinderPS2ControllerLayout.viewport(screen,insets:nwInsets)
                    ZStack {
                        PhoneGameSurface()
                            .frame(width:nwFrame.width,height:nwFrame.height)
                            .position(x:nwFrame.midX,y:nwFrame.midY)
                            .onTapGesture { revealMenuButtonBriefly() }
                            .accessibilityElement(children: .ignore)
                            .accessibilityLabel(Text("Game display"))
                            .accessibilityAddTraits(.isImage)
                            .accessibilityHint(Text("VoiceOver image recognition can read on-screen text."))
                            .overlay { menuRevealTapCatcher }
                        AccessibilityHUDMirror()
                        if effectiveVirtualPadVisible {
                            VirtualControllerView(
                                isLandscape: true,
                                layoutSnapshot: effectivePadLayoutSnapshot,
                                skinDescriptor: effectivePadSkinDescriptor,
                                touchActionSession: touchActionSession,
                                largeLayout: usesLargeLayout(windowSize: screen)
                            )
                            .padding(padInsets)
                            .id(padRebuildToken)
                            .gameplayLaunchChrome(visible: appState.gameplayLaunchControlsVisible)
                        }
                        dynamicCrosshairOverlay
                        Group {
                            if !menuButtonHidden || menuButtonRevealed {
                                menuButton()
                                    .position(x:NWWayfinderGameLayout(screen,nwInsets,4/3,false).menu.midX,y:NWWayfinderGameLayout(screen,nwInsets,4/3,false).menu.midY)
                            }
                        }
                            .gameplayLaunchChrome(visible: appState.gameplayLaunchControlsVisible)
                    }
                    .ignoresSafeArea()
                } else {
                    VStack(spacing: 0) {
                        Color.black.frame(height:72)
                        let deckHeight = max(0,screen.height - geo.safeAreaInsets.top - 72)
                        let fold = geo.activeFold(book: false)
                        let (gameHeight, fittedSnapshot, fit) = portraitGameSplit(
                            geo,
                            deckHeight: deckHeight,
                            fold: fold,
                            refitting: appState.hingePresent && effectiveVirtualPadVisible
                                ? effectivePadLayoutSnapshot ?? PadLayoutStore.shared.snapshot() : nil,
                            analogStickScale: settings.analogStickScale
                        )
                        PhoneGameSurface()
                            .frame(height: gameHeight)
                            .clipped()
                            .onTapGesture { revealMenuButtonBriefly() }
                            .accessibilityElement(children: .ignore)
                            .accessibilityLabel(Text("Game display"))
                            .accessibilityAddTraits(.isImage)
                            .accessibilityHint(Text("VoiceOver image recognition can read on-screen text."))
                            .overlay {
                                ZStack {
                                    menuRevealTapCatcher
                                    AccessibilityHUDMirror()
                                    dynamicCrosshairOverlay
                                }
                            }
                        if let fold {
                            Color.black.frame(height: fold.height)
                        }

                        if effectiveVirtualPadVisible {
                            ZStack {
                                Color.black
                                VirtualControllerView(
                                    layoutSnapshot: fittedSnapshot ?? effectivePadLayoutSnapshot,
                                    skinDescriptor: effectivePadSkinDescriptor,
                                    touchActionSession: touchActionSession,
                                    largeLayout: usesLargeLayout(windowSize: screen),
                                    fitScale: fittedSnapshot == nil ? nil : fit?.scale ?? 1
                                )
                                .frame(maxWidth: .infinity, maxHeight: .infinity)
                                .gameplayLaunchChrome(visible: appState.gameplayLaunchControlsVisible)
                            }
                            .frame(maxWidth: .infinity, maxHeight: .infinity)
                            .id(padRebuildToken)
                        }
                    }
                    .overlay(alignment: .topLeading) {
                        if !menuButtonHidden || menuButtonRevealed {
                            menuButton()
                                .padding(.top, 8)
                                .padding(.leading, 8)
                                .gameplayLaunchChrome(visible: appState.gameplayLaunchControlsVisible)
                        }
                    }
                    .ignoresSafeArea([.container, .keyboard], edges: .bottom)
                    .background(Color.black.ignoresSafeArea())
                }
            }
            .preference(key: GameScreenSizePreferenceKey.self, value: screen)
            .onChange(of: geo.size) { _, _ in syncFullscreenStateFromWindow() }
        }
        .accessibilityHidden(overlayRoute != .hidden)
        .onPreferenceChange(GameScreenSizePreferenceKey.self) { size in
            let landscape = size.width > size.height
            if screenIsLandscape != landscape {
                screenIsLandscape = landscape
            }
        }
        .sheet(isPresented: childPresentedBinding(.speed)) {
            SpeedControlPanel(settings: settings)
                .presentationDetents([.medium, .large])
        }
        .sheet(isPresented: childPresentedBinding(.retroAchievements)) {
            RetroAchievementsGamePanel(settings: settings)
                .presentationDetents([.medium, .large])
        }
        .sheet(isPresented: childPresentedBinding(.cheats)) {
            CheatsPatchesManagerView(
                isoName: ARMSX2Bridge.currentGameISOName() ?? "",
                gameTitle: "",
                launchContext: .inGame,
                controllerInput: controllerInput,
                session: cheatsSession
            )
            .presentationDetents([.medium, .large])
        }
        .overlay(alignment: .bottom) {
            statusToastOverlay
        }
        .overlay(alignment: .top) {
            retroAchievementsToastOverlay
        }
        .overlay {
            if showsGameplayControllerShortcutHelp, overlayRoute == .hidden {
                GameplayControllerShortcutHelpOverlay(
                    settings: settings,
                    controllerInput: controllerInput
                )
                    .transition(.opacity.combined(with: .scale(scale: 0.96)))
            }
        }
        .overlay {
            if overlayRoute == .hidden { NWPS2StudyRail() }
        }
        .overlay {
            runtimeQuickMenuOverlay
        }
        .overlay {
            if overlayRoute == .paused {
                GeometryReader { geo in
                    let insets = geo.safeAreaInsets
                    let window = CGSize(width: geo.size.width + insets.leading + insets.trailing,
                                        height: geo.size.height + insets.top + insets.bottom)
                    if !(appState.hingePresent && usesLargeLayout(windowSize: window)) {
                        GameplayControllerShortcutHelpOverlay(
                            settings: settings,
                            controllerInput: controllerInput,
                            overPauseMenu: true
                        )
                    }
                }
                    .transition(.identity)
            }
        }
        .overlay(alignment: .top) { saveStateUndoOverlay }
        .animation(reduceMotion ? nil : .easeInOut(duration: 0.2), value: overlayRoute)
        .onAppear {
            let nativeEmulationOnlyMode = ARMSX2Bridge.isEmulationOnlyModeActive()
            if !appState.isEmulationOnlyMode && nativeEmulationOnlyMode {
                restoreEmulationOnlyPresentation()
            } else if !appState.isEmulationOnlyMode {
                FrameTimeDynamicResolutionController.shared.resumeAfterEmulationOnlyMode()
            }
            enterGameplaySystemChromeMode()
            syncFullscreenStateFromWindow()
            applyInitialFullscreenPreference()
            refreshExternalControllerConnectionState()
            refreshRuntimeMenuState()
            consumePendingRetroAchievementsToast()
            enterEmulationOnlyModeIfReady()
        }
        .onDisappear {
            resumeGameplayTask?.cancel()
            resumeGameplayTask = nil
            releaseAllQuickMenuPresentationResources()
            cancelEmulationOnlyTransition()
            statusBanner.cancelDismiss()
            achievementsBanner.cancelDismiss()
            cancelMenuButtonReveal()
            leaveGameplaySystemChromeMode()
        }
        .onChange(of: overlayRoute) { _, route in
            if route == .hidden { (pauseMenuChild, pauseCardFoldMemory) = (nil, nil) }
            if route == .paused {
                refreshRuntimeMenuState()
            }
            updateRuntimeOverlayPause()
            updateRuntimeControllerMenuOwnership()
            scheduleInactiveQuickMenuResourceRelease(for: route)
        }
        .onChange(of: saveStateShortcutOperationActive) { _, _ in
            updateRuntimeOverlayPause()
        }
        .onChange(of: controllerInput?.latestQuickPauseRequest) { _, request in
            guard request != nil,
                  overlayRoute == .hidden,
                  !saveStateShortcutOperationActive else { return }
            if settings.hapticFeedback { GameEventHaptics.shared.medium.impactOccurred() }
            controllerInput?.setMenuActive(true)
            controllerInput?.playFeedback(.tabTransition)
            refreshRuntimeMenuState()
            overlayRoute = .paused
        }
        .onChange(of: controllerInput?.latestEmulationShortcutRequest) { _, request in
            guard let request else { return }
            handleEmulationControllerShortcut(request.shortcut)
        }
        .onReceive(NotificationCenter.default.publisher(for: UIApplication.didEnterBackgroundNotification)) { _ in
            wasBackgrounded = true
        }
        .onReceive(NotificationCenter.default.publisher(for: UIApplication.didBecomeActiveNotification)) { _ in
            syncFullscreenStateFromWindow()
            if wasBackgrounded && overlayRoute == .hidden {
                refreshRuntimeMenuState()
                overlayRoute = .paused
            }
            wasBackgrounded = false
        }
        .onChange(of: fullScreen) { _, isEnabled in
            applyFullscreenState(isEnabled)
        }
        .onChange(of: appState.gameplayLaunchTransition?.id) { previous, current in
            guard previous != nil, current == nil else { return }
            applyFullscreenState(fullScreen)
        }
        .onChange(of: settings.hideGameplayStatusBar) { _, _ in
            updateGameplayStatusBar(forFullscreen: fullScreen)
        }
        .onChange(of: settings.hideMenuButton) { _, isHidden in
            if menuButtonHidden != isHidden {
                menuButtonHidden = isHidden
            }
            cancelMenuButtonReveal()
        }
        .onChange(of: settings.emulationOnlyModeEnabled) { _, isEnabled in
            if isEnabled {
                enterEmulationOnlyModeIfReady()
            } else {
                cancelEmulationOnlyTransition()
            }
        }
        .onChange(of: appState.emulationOnlyStartupReady) { _, isReady in
            if isReady {
                enterEmulationOnlyModeIfReady()
            }
        }
        .onReceive(NotificationCenter.default.publisher(for: runtimeMenuStateChangedNotification)) { _ in
            refreshRuntimeMenuState()
        }
        .onReceive(
            NotificationCenter.default.publisher(
                for: AppState.emulationOnlyResourcesReleasedNotification
            )
        ) { _ in
            finishEmulationOnlyActivation()
        }
        .onReceive(NotificationCenter.default.publisher(for: .GCControllerDidConnect)) { _ in
            refreshExternalControllerConnectionState()
            enterEmulationOnlyModeIfReady()
        }
        .onReceive(NotificationCenter.default.publisher(for: .GCControllerDidDisconnect)) { _ in
            refreshExternalControllerConnectionState()
        }
        .onReceive(NotificationCenter.default.publisher(for: gameplaySurfaceTapNotification)) { _ in
            revealMenuButtonBriefly()
        }
        .onReceive(NotificationCenter.default.publisher(for: retroAchievementsToastNotification)) { _ in
            consumePendingRetroAchievementsToast()
        }
        .onChange(of: statusBanner.generation) { oldGeneration, newGeneration in
            guard newGeneration > oldGeneration else { return }
            MenuAudioPackManager.shared.playEvent(.uiToast)
        }
        .onChange(of: achievementsBanner.generation) { oldGeneration, newGeneration in
            guard newGeneration > oldGeneration else { return }
            MenuAudioPackManager.shared.playEvent(.achievementToast)
        }
        .persistentSystemOverlays(.hidden)
    }

    private func wayfinderPhysicalControllerSurface(geo:GeometryProxy,screen:CGSize)->some View {
        let insets=UIEdgeInsets(top:geo.safeAreaInsets.top,left:geo.safeAreaInsets.leading,bottom:geo.safeAreaInsets.bottom,right:geo.safeAreaInsets.trailing)
        let frame=NWWayfinderPS2ControllerLayout.viewport(screen,insets:insets)
        return ZStack(alignment:.topLeading){
            Color.black
            PhoneGameSurface().frame(width:frame.width,height:frame.height)
                .position(x:frame.midX,y:frame.midY)
                .accessibilityElement(children:.ignore)
                .accessibilityLabel(Text("Game display"))
                .accessibilityAddTraits(.isImage)
            menuButton().position(x:NWWayfinderGameLayout(screen,insets,4/3,true).menu.midX,y:NWWayfinderGameLayout(screen,insets,4/3,true).menu.midY)
                .gameplayLaunchChrome(visible:appState.gameplayLaunchControlsVisible)
        }.ignoresSafeArea()
    }

    @ViewBuilder
    private func menuButtonOverlay(isLandscape: Bool) -> some View {
        if !menuButtonHidden || menuButtonRevealed {
            VStack {
                HStack {
                    Spacer()
                    menuButtonCluster()
                }
                .padding(.top, isLandscape ? 8 : 4)
                .padding(.trailing, isLandscape ? 8 : 4)
                Spacer()
            }
        }
    }

    private func menuButton() -> some View {
        Button {
            controllerInput?.setMenuActive(true)
            MenuAudioPackManager.shared.playEvent(.tabTransition)
            if settings.hapticFeedback { GameEventHaptics.shared.light.impactOccurred() }
            refreshRuntimeMenuState()
            overlayRoute = .paused
        } label: {
            menuButtonLabel
        }
        .accessibilityLabel(settings.localized("Pause Menu"))
        .accessibilityHint(settings.localized("Opens the pause menu"))
    }

    private func menuButtonCluster() -> some View {
        HStack(spacing: 6) {
            if noJITFallbackActive {
                Text(settings.localized("No JIT"))
                    .font(.caption.weight(.semibold))
                    .uiCriticalForegroundStyle()
                    .padding(.horizontal, 9)
                    .padding(.vertical, 6)
                    .background(.black.opacity(0.40), in: Capsule())
                    .accessibilityLabel(settings.localized("No JIT mode"))
            }
            menuButton()
        }
    }

    @MainActor
    private func enterEmulationOnlyModeIfReady() {
        guard settings.emulationOnlyModeEnabled,
              appState.emulationOnlyStartupReady,
              !appState.isEmulationOnlyMode,
              ARMSX2Bridge.isVMRunning(),
              emulationOnlyTransitionTask == nil,
              !emulationOnlyActivationInFlight
        else {
            return
        }

        let delaySeconds = settings.emulationOnlyModeDelaySeconds
        guard delaySeconds > 0 else {
            activateEmulationOnlyModeIfReady()
            return
        }

        emulationOnlyTransitionTask = Task { @MainActor in
            do {
                try await Task.sleep(nanoseconds: UInt64(delaySeconds) * 1_000_000_000)
            } catch {
                return
            }

            guard !Task.isCancelled else { return }
            emulationOnlyTransitionTask = nil
            activateEmulationOnlyModeIfReady()
        }
    }

    @MainActor
    private func activateEmulationOnlyModeIfReady() {
        guard settings.emulationOnlyModeEnabled,
              appState.emulationOnlyStartupReady,
              !appState.isEmulationOnlyMode,
              ARMSX2Bridge.isVMRunning(),
              !emulationOnlyActivationInFlight
        else {
            return
        }

        pendingEmulationOnlyPresentation = makeEmulationOnlyPresentation()
        emulationOnlyActivationInFlight = true
        ARMSX2Bridge.releaseNonEmulationResources(emulationOnlyNativeReleaseFlags)
    }

    @MainActor
    private func restoreEmulationOnlyPresentation() {
        guard ARMSX2Bridge.isVMRunning(),
              ARMSX2Bridge.isEmulationOnlyModeActive(),
              !appState.isEmulationOnlyMode
        else {
            return
        }

        pendingEmulationOnlyPresentation = makeEmulationOnlyPresentation()
        emulationOnlyActivationInFlight = true
        finishEmulationOnlyActivation()
    }

    @MainActor
    private func makeEmulationOnlyPresentation() -> EmulationOnlyPresentation {
        let hasExternalController = !GCController.controllers().isEmpty
        let keepsVirtualControls =
            !hasExternalController ||
            (!settings.emulationOnlyDisableVirtualControls && effectiveVirtualPadVisible)
        let keepsQuickMenu = !settings.emulationOnlyDisableQuickMenu
        return EmulationOnlyPresentation(
            showsVirtualControls: keepsVirtualControls,
            showsQuickMenu: keepsQuickMenu,
            padLayoutSnapshot: keepsVirtualControls ? effectivePadLayoutSnapshot : nil,
            padSkinDescriptor: keepsVirtualControls ? effectivePadSkinDescriptor : nil
        )
    }

    @MainActor
    private func finishEmulationOnlyActivation() {
        guard emulationOnlyActivationInFlight,
              let presentation = pendingEmulationOnlyPresentation
        else {
            return
        }

        emulationOnlyActivationInFlight = false
        pendingEmulationOnlyPresentation = nil
        guard ARMSX2Bridge.isVMRunning(),
              appState.emulationOnlyStartupReady
        else {
            return
        }

        overlayRoute = .hidden
        if presentation.showsQuickMenu {
            menuButtonHidden = false
        }
        statusBanner.cancelDismiss()
        achievementsBanner.cancelDismiss()
        cancelMenuButtonReveal()

        releaseAllQuickMenuPresentationResources()
        runtimePadLayoutIdentity = nil

        if !presentation.showsVirtualControls {
            ARMSX2VirtualPadMaskImageCache.releaseForEmulationOnlyMode()
        }
        GameEventHaptics.shared.releaseForEmulationOnlyMode()
        PatchStore.shared.releasePresentationResources()
        if settings.emulationOnlyClearNetworkCache {
            URLCache.shared.removeAllCachedResponses()
        }
        if settings.emulationOnlyDisableFramePacing {
            FrameTimeDynamicResolutionController.shared.suspendForEmulationOnlyMode()
        }

        ARMSX2Bridge.setVMPaused(false)
        appState.enterEmulationOnlyMode(presentation: presentation)
    }

    @MainActor
    private func cancelEmulationOnlyTransition() {
        emulationOnlyTransitionTask?.cancel()
        emulationOnlyTransitionTask = nil
    }

    private var emulationOnlyNativeReleaseFlags: UInt {
        var flags: UInt = 0
        if settings.emulationOnlyDisablePatches { flags |= EmulationOnlyNativeReleaseFlag.patches }
        if settings.emulationOnlyDisableDiscordPresence { flags |= EmulationOnlyNativeReleaseFlag.discordPresence }
        if settings.emulationOnlyDisablePINE { flags |= EmulationOnlyNativeReleaseFlag.pine }
        if settings.emulationOnlyDisableRetroAchievements { flags |= EmulationOnlyNativeReleaseFlag.achievements }
        if settings.emulationOnlyDisableInputRecording { flags |= EmulationOnlyNativeReleaseFlag.inputRecording }
        if settings.emulationOnlyDisableOSD { flags |= EmulationOnlyNativeReleaseFlag.osd }
        return flags
    }

    private var dynamicCrosshairOverlay: some View {
        DynamicAimCrosshairOverlay(
            settings: dynamicSettings,
            leftRuntime: touchActionSession.left.crosshairState,
            rightRuntime: touchActionSession.right.crosshairState
        )
        .gameplayLaunchChrome(visible: appState.gameplayLaunchControlsVisible)
    }

    private var menuRevealTapCatcher: some View {
        Color.clear
            .contentShape(Rectangle())
            .onTapGesture { revealMenuButtonBriefly() }
            .accessibilityHidden(true)
    }

    @ViewBuilder
    private var menuButtonLabel: some View {
        Image(systemName: "pause.circle.fill")
            .font(.system(size: 22, weight: .semibold))
            .symbolRenderingMode(.hierarchical)
            .foregroundStyle(.white)
            .frame(width: 30, height: 30)
            .padding(7)
            .background(.black.opacity(0.40), in: Circle())
    }

    @ViewBuilder
    private var runtimeControllerSkinPicker: some View {
        if let proposal = selectedRuntimeControllerSkinProposal {
            let usesDefaultText = settings.controllerUIThemePreset == .defaultTheme
            let targetOrder = [
                "alert.detail.skin",
                "alert.detail.setCustomLayout",
                "alert.action.apply",
                "alert.action.cancel",
            ]

            ControllerNavigationAlert(
                title: settings.localized("Set New Per-Game Custom Skin?"),
                titleColour: usesDefaultText ? .white : settings.controllerContextMenuColor,
                contentColour: usesDefaultText ? .white : settings.controllerContextMenuColor,
                secondaryContentColour: usesDefaultText ? .white : settings.controllerContextMenuSecondaryColor,
                detailValueColour: usesDefaultText
                    ? settings.controllerNavigationAccentColor
                    : nil,
                previewImageURL: AutomaticCustomSkinManager.shared
                    .previewURL(for: proposal),
                previewSkinDescriptor: VPadSkinLibraryStore.shared
                    .descriptor(id: proposal.skinID),
                previewAccessibilityLabel:
                    "\(settings.localized("Preview")): \(settings.localized(proposal.skinName))",
                details: runtimeControllerSkinDetails(proposal: proposal),
                emphasizesPreview: true,
                usesClearGlass: false,
                usesLargeLandscapePanel: true,
                usesCompactPreviewPanel: true,
                showsActionButtonBackgrounds: true,
                dimsBackground: false,
                message: settings.localized(
                    "Choose the skin and optional linked controller layout for this game."
                ),
                actions: [
                    .init(id: "apply", title: settings.localized("Apply")),
                    .init(
                        id: "cancel",
                        title: settings.localized("Cancel"),
                        activationFeedback: .back
                    ),
                ],
                selectedIndex: 0,
                onSelect: { index in
                    if index == 0 {
                        applyRuntimeControllerSkinSelection()
                    } else {
                        dismissRuntimeControllerSkinPicker(playsSound: false)
                    }
                },
                onDismiss: {
                    dismissRuntimeControllerSkinPicker(playsSound: true)
                }
            )
            .controllerAccessibilityTargetOrder(targetOrder)
            .controllerAccessibilityNavigation(
                controllerInput: controllerInput,
                scopeKey: "runtime.controller-skin",
                priority: 360,
                orbStyle: .plain,
                onBack: {
                    dismissRuntimeControllerSkinPicker(playsSound: true)
                    return true
                },
                directionalLinks: Self.runtimeControllerSkinActionLinks,
                prioritizesDirectionalLinks: true,
                confinesHorizontalFocusMovement: true,
                usesExplicitTargetGeometryOnly: true,
                preferredInitialFocusLabel: "alert.detail.skin",
                declaredTargetOrder: targetOrder
            )
            .environment(\.clearLiquidGlassUIEnabled, false)
            .contextMenuPanelTextAppearance()
        }
    }

    private static let runtimeControllerSkinActionLinks: [ControllerAccessibilityDirectionalLink] = [
        .init(fromLabel: "alert.action.apply", direction: .right, toLabel: "alert.action.cancel"),
        .init(fromLabel: "alert.action.cancel", direction: .left, toLabel: "alert.action.apply"),
        .init(fromLabel: "alert.action.cancel", direction: .up, toLabel: "alert.detail.setCustomLayout"),
        .init(
            fromLabel: "alert.action.apply",
            direction: .down,
            toLabel: ControllerAccessibilityDirectionalLink.navigationBoundary
        ),
        .init(
            fromLabel: "alert.action.cancel",
            direction: .down,
            toLabel: ControllerAccessibilityDirectionalLink.navigationBoundary
        ),
    ]

    private var selectedRuntimeControllerSkinProposal:
        AutomaticCustomSkinProposal? {
        guard runtimeControllerSkinProposals.indices.contains(
            runtimeControllerSkinSelectionIndex
        ) else {
            return nil
        }
        return runtimeControllerSkinProposals[
            runtimeControllerSkinSelectionIndex
        ]
    }

    private func runtimeControllerSkinDetails(
        proposal: AutomaticCustomSkinProposal
    ) -> [ControllerNavigationAlertDetail] {
        [
            .init(
                id: "skin",
                label: settings.localized("Skin"),
                value: settings.localized(proposal.skinName),
                onPrevious: { selectRuntimeControllerSkin(offset: -1) },
                onNext: { selectRuntimeControllerSkin(offset: 1) },
                onActivate: { selectRuntimeControllerSkin(offset: 1) }
            ),
            .init(
                id: "game",
                label: settings.localized("Game"),
                value: currentRuntimeGameName().map {
                    ($0 as NSString).deletingPathExtension
                } ?? settings.localized("Current Game")
            ),
            .init(
                id: "setCustomLayout",
                label: settings.localized("Set custom layout"),
                value: runtimeControllerSkinSetsLayout
                    ? settings.localized("On")
                    : settings.localized("Off"),
                isOn: runtimeControllerSkinSetsLayout,
                onPrevious: { setRuntimeControllerSkinLayout(false) },
                onNext: { setRuntimeControllerSkinLayout(true) },
                onActivate: {
                    setRuntimeControllerSkinLayout(
                        !runtimeControllerSkinSetsLayout
                    )
                }
            ),
        ]
    }

    private func applyControllerSkin(_ skin: VPadSkinDescriptor) {
        if let identity = runtimePadLayoutIdentity {
            layoutPresets.setSkin(
                skin.id,
                for: identity,
                using: skinLibrary
            )
        }

        let serial = PadLayoutGameIdentity.normalizedSerial(
            runtimePadLayoutIdentity?.serial ?? appState.gameplayPadSerial
        )
        if !serial.isEmpty {
            layoutPresets.setAutomaticSkin(
                skin.id,
                forSerial: serial,
                using: skinLibrary
            )
        } else {
            skinLibrary.selectSkin(id: skin.id)
            settings.virtualPadSkin = skin.virtualPadSkin
        }

        padRebuildToken &+= 1
    }

    @ViewBuilder
    private var runtimePerGameSettingsContent: some View {
        if let runtimePerGameSettingsEntry {
            PerGameSettingsPanel(
                game: runtimePerGameSettingsEntry,
                preloadedSettings: runtimePerGameSettings,
                savesToRunningGame: true,
                initiallySelectsGameController:
                    runtimePerGameStartsInGameController,
                initiallySelectsShaders: runtimePerGameStartsInShaders,
                controllerInput: controllerInput,
                livePreviewDismissRequest:
                    runtimePerGameLivePreviewDismissRequest,
                onLivePreviewPresentationChange: { presentation in
                    guard case .pausedPresenting(let destination) = overlayRoute,
                          destination == .perGame
                            || destination == .gameController
                            || destination == .shaders else { return }
                    runtimePerGameLivePreviewPresentation = presentation
                    ARMSX2Bridge.setPerGameLivePreviewAudioMuted(
                        presentation != .editing
                    )
                    if presentation == .editing || presentation == .finishing {
                        runtimePerGameLivePreviewToast?.clear()
                    }
                    updateRuntimeOverlayPause()
                },
                onLivePreviewStatusChange: { status in
                    runtimePerGameLivePreviewToast?.present(status)
                }
            ) {
                closePerGameSettingsOverlay()
            }
        } else {
            NavigationStack {
                ContentUnavailableView(
                    settings.localized("No Game Active"),
                    systemImage: "gamecontroller",
                    description: Text(settings.localized("Start a game before changing per-game settings."))
                )
                .navigationTitle(settings.localized("Per-Game Settings"))
                .toolbar {
                    ToolbarItem(placement: .confirmationAction) {
                        Button(settings.localized("Done")) {
                            closePerGameSettingsOverlay()
                        }
                    }
                }
            }
        }
    }

    private func enterGameplaySystemChromeMode() {
        previousHideHomeIndicator = appState.hideHomeIndicator
        previousHideStatusBar = appState.hideStatusBar
        appState.hideHomeIndicator = true
        UIApplication.shared.isIdleTimerDisabled = true
    }

    private func leaveGameplaySystemChromeMode() {
        if case .menu = appState.currentScreen {
            appState.hideHomeIndicator = false
            appState.hideStatusBar = settings.hideMenuStatusBar
        } else {
            appState.hideHomeIndicator = previousHideHomeIndicator
            appState.hideStatusBar = previousHideStatusBar
        }
        UIApplication.shared.isIdleTimerDisabled = false
    }

    private func applyFullscreenState(_ enabled: Bool) {
        if !enabled || appState.gameplayLaunchTransition == nil {
            ARMSX2Bridge.setFullScreen(enabled)
        }
        updateGameplayStatusBar(forFullscreen: enabled)
    }

    private func applyInitialFullscreenPreference() {
        menuButtonHidden = settings.hideMenuButton
        let desired = settings.autoFullscreen
        if fullScreen != desired {
            fullScreen = desired
        }
        applyFullscreenState(desired)
    }

    private func syncFullscreenStateFromWindow() {
        let sdlFullscreen = ARMSX2Bridge.isSDLFullscreen()
        if fullScreen != sdlFullscreen {
            fullScreen = sdlFullscreen
        }
        updateGameplayStatusBar(forFullscreen: sdlFullscreen)
    }

    private func updateGameplayStatusBar(forFullscreen isFullscreen: Bool) {
        let shouldHide = settings.hideGameplayStatusBar
            && isFullscreen
            && appState.gameplayLaunchTransition == nil
        if appState.hideStatusBar != shouldHide {
            appState.hideStatusBar = shouldHide
        }
    }

    private func revealMenuButtonBriefly() {
        guard menuButtonHidden else { return }
        menuRevealTask?.cancel()
        withAnimation(.easeOut(duration: 0.18)) { menuButtonRevealed = true }
        menuRevealTask = Task { @MainActor in
            try? await Task.sleep(for: .seconds(4))
            guard !Task.isCancelled else { return }
            withAnimation(.easeIn(duration: 0.18)) { menuButtonRevealed = false }
        }
    }

    private func cancelMenuButtonReveal() {
        menuRevealTask?.cancel()
        menuRevealTask = nil
        menuButtonRevealed = false
    }

    private func updateRuntimeOverlayPause() {
        let perGameEditorIsVisible: Bool
        if case .pausedPresenting(let destination) = overlayRoute {
            perGameEditorIsVisible = destination == .perGame
                || destination == .gameController
                || destination == .shaders
        } else {
            perGameEditorIsVisible = false
        }
        let previewRunsGame = perGameEditorIsVisible
            && runtimePerGameLivePreviewPresentation.runsGame
        let shouldPause = (overlayRoute != .hidden && !previewRunsGame)
            || saveStateShortcutOperationActive
        guard runtimeOverlayPauseActive != shouldPause else { return }

        runtimeOverlayPauseActive = shouldPause
        if ARMSX2Bridge.isVMRunning() {
            ARMSX2Bridge.setVMPaused(shouldPause)
        }
    }

    @MainActor
    private func scheduleInactiveQuickMenuResourceRelease(
        for route: OverlayRoute
    ) {
        quickMenuResourceReleaseTask?.cancel()
        quickMenuResourceReleaseTask = Task { @MainActor in
            if reduceMotion {
                await Task.yield()
            } else {
                try? await Task.sleep(for: .milliseconds(220))
            }
            guard !Task.isCancelled, overlayRoute == route else { return }
            releaseInactiveQuickMenuPresentationResources(for: route)
            quickMenuResourceReleaseTask = nil
        }
    }

    @MainActor
    private func releaseInactiveQuickMenuPresentationResources(
        for route: OverlayRoute
    ) {
        let activeDestination: QuickMenuDestination?
        if case .pausedPresenting(let destination) = route {
            activeDestination = destination
        } else {
            activeDestination = nil
        }

        if activeDestination != .perGame
            && activeDestination != .gameController
            && activeDestination != .shaders {
            releasePerGamePresentationResources()
        }
        if activeDestination != .controllerSkin {
            releaseControllerSkinPresentationResources()
        }
        if activeDestination != .cheats {
            PatchStore.shared.releasePresentationResources()
        }
    }

    @MainActor
    private func releasePerGamePresentationResources() {
        ARMSX2Bridge.setPerGameLivePreviewAudioMuted(false)
        runtimePerGameSettingsEntry = nil
        runtimePerGameSettings = nil
        runtimePerGameStartsInGameController = false
        runtimePerGameStartsInShaders = false
        runtimePerGameLivePreviewPresentation = .editing
        runtimePerGameLivePreviewDismissRequest = 0
        runtimePerGameLivePreviewToast?.clear()
        runtimePerGameLivePreviewToast = nil
    }

    @MainActor
    private func releaseControllerSkinPresentationResources() {
        runtimeControllerSkinCatalogTask?.cancel()
        runtimeControllerSkinCatalogTask = nil
        runtimeControllerSkinProposals.removeAll(keepingCapacity: false)
        runtimeControllerSkinSelectionIndex = 0
        runtimeControllerSkinSetsLayout = false
    }

    @MainActor
    private func releaseAllQuickMenuPresentationResources() {
        quickMenuResourceReleaseTask?.cancel()
        quickMenuResourceReleaseTask = nil
        releasePerGamePresentationResources()
        releaseControllerSkinPresentationResources()
        PatchStore.shared.releasePresentationResources()
    }

    @MainActor
    private func resumeGameplayAfterControllerRelease() {
        resumeGameplayTask?.cancel()
        guard controllerInput?.pressedFaceButton == .cross else {
            overlayRoute = .hidden
            return
        }

        resumeGameplayTask = Task { @MainActor in
            while controllerInput?.pressedFaceButton == .cross {
                try? await Task.sleep(for: .milliseconds(8))
                guard !Task.isCancelled else { return }
            }
            try? await Task.sleep(for: .milliseconds(16))
            guard !Task.isCancelled else { return }
            resumeGameplayTask = nil
            overlayRoute = .hidden
        }
    }

    private func updateRuntimeControllerMenuOwnership() {
        controllerInput?.setMenuActive(overlayRoute != .hidden)
    }

    private func openPauseMenuChild(_ destination: QuickMenuDestination) {
        pauseMenuChild = destination
        switch destination {
        case .perGame:
            MenuAudioPackManager.shared.playEvent(.uiToast)
            openPerGameSettingsForCurrentGame()
        case .gameController:
            MenuAudioPackManager.shared.playEvent(.uiToast)
            openPerGameSettingsForCurrentGame(
                initiallySelectingGameController: true
            )
        case .cheats:
            MenuAudioPackManager.shared.playEvent(.uiToast)
            cheatsSession = CheatsPatchesManagerView.Session()
            overlayRoute = .pausedPresenting(destination)
        case .controllerSkin:
            openRuntimeControllerSkinPicker()
        case .shaders:
            MenuAudioPackManager.shared.playEvent(.uiToast)
            openPerGameSettingsForCurrentGame(
                initiallySelectingShaders: true
            )
        case .speed, .saveStates, .retroAchievements, .padLayout, .resetROM,
             .changeDisc:
            overlayRoute = .pausedPresenting(destination)
        }
    }

    private func openRuntimeControllerSkinPicker() {
        let serial = PadLayoutGameIdentity.normalizedSerial(
            runtimePadLayoutIdentity?.serial ?? appState.gameplayPadSerial
        )
        let proposals = AutomaticCustomSkinManager.shared
            .installedProposals(forSerial: serial)
        guard !proposals.isEmpty else {
            presentImportantStatusMessage(
                settings.localized(
                    "Controller skins need a running game with a valid serial."
                )
            )
            return
        }

        runtimeControllerSkinProposals = proposals
        runtimeControllerSkinSelectionIndex = proposals.firstIndex {
            $0.skinID == effectivePadSkinDescriptor.id
        } ?? 0
        runtimeControllerSkinSetsLayout = proposals[
            runtimeControllerSkinSelectionIndex
        ].shouldApplyCustomLayout
        MenuAudioPackManager.shared.playEvent(.uiToast)
        overlayRoute = .pausedPresenting(.controllerSkin)

        runtimeControllerSkinCatalogTask?.cancel()
        runtimeControllerSkinCatalogTask = Task { @MainActor in
            let refreshed = await AutomaticCustomSkinManager.shared
                .catalogProposals(forSerial: serial)
            guard !Task.isCancelled,
                  overlayRoute == .pausedPresenting(.controllerSkin),
                  !refreshed.isEmpty else { return }
            let selectedSkinID = selectedRuntimeControllerSkinProposal?.skinID
            runtimeControllerSkinProposals = refreshed
            runtimeControllerSkinSelectionIndex = selectedSkinID.flatMap {
                selectedID in
                refreshed.firstIndex { $0.skinID == selectedID }
            } ?? 0
            runtimeControllerSkinCatalogTask = nil
        }
    }

    private func selectRuntimeControllerSkin(offset: Int) {
        guard runtimeControllerSkinProposals.count > 1 else { return }
        let count = runtimeControllerSkinProposals.count
        runtimeControllerSkinSelectionIndex = (
            runtimeControllerSkinSelectionIndex + offset + count
        ) % count
    }

    private func setRuntimeControllerSkinLayout(_ enabled: Bool) {
        guard runtimeControllerSkinSetsLayout != enabled else { return }
        runtimeControllerSkinSetsLayout = enabled
    }

    private func applyRuntimeControllerSkinSelection() {
        guard let picked = selectedRuntimeControllerSkinProposal,
              picked.isCatalogListing else {
            applyRuntimeControllerSkin(selectedRuntimeControllerSkinProposal)
            return
        }
        runtimeControllerSkinCatalogTask?.cancel()
        runtimeControllerSkinCatalogTask = Task { @MainActor in
            let installed = await AutomaticCustomSkinManager.shared
                .installIfNeeded(picked)
            guard !Task.isCancelled else { return }
            applyRuntimeControllerSkin(installed ?? picked)
        }
    }

    private func applyRuntimeControllerSkin(_ proposal: AutomaticCustomSkinProposal?) {
        guard let proposal,
              let descriptor = skinLibrary.descriptor(id: proposal.skinID)
        else {
            presentImportantStatusMessage(
                settings.localized("The selected controller skin is unavailable.")
            )
            return
        }

        if runtimeControllerSkinSetsLayout,
           let layoutPresetID = proposal.layoutPresetID {
            if let identity = runtimePadLayoutIdentity {
                layoutPresets.setPreset(layoutPresetID, for: identity)
            }
            let serial = PadLayoutGameIdentity.normalizedSerial(
                runtimePadLayoutIdentity?.serial ?? appState.gameplayPadSerial
            )
            if !serial.isEmpty {
                layoutPresets.setAutomaticAssignment(
                    skinID: descriptor.id,
                    layoutPresetID: layoutPresetID,
                    forSerial: serial,
                    using: skinLibrary
                )
            }
        }

        applyControllerSkin(descriptor)
        presentStatusMessage(
            "\(settings.localized("Controller Skin")): "
                + settings.localized(descriptor.displayName)
        )
        dismissRuntimeControllerSkinPicker(playsSound: false)
    }

    private func dismissRuntimeControllerSkinPicker(playsSound: Bool) {
        guard overlayRoute == .pausedPresenting(.controllerSkin) else { return }
        if playsSound {
            MenuAudioPackManager.shared.playEvent(.return)
        }
        releaseControllerSkinPresentationResources()
        overlayRoute = .paused
    }

    private func childPresentedBinding(_ child: QuickMenuDestination) -> Binding<Bool> {
        Binding(
            get: { overlayRoute == .pausedPresenting(child) && !appState.hingePartiallyOpen },
            set: { isPresented in
                guard !isPresented, !appState.hingePartiallyOpen else { return }
                if case .pausedPresenting(let active) = overlayRoute, active == child {
                    overlayRoute = .paused
                }
            }
        )
    }

    private func refreshRuntimeMenuState() {
        let vmRunning = ARMSX2Bridge.isVMRunning()
        let runtimeSettings = vmRunning
            ? ARMSX2Bridge.gameSettingsForCurrentGame()
            : nil
        let identity = runtimePadLayoutIdentity(from: runtimeSettings)
        let gameReady = identity != nil || ARMSX2Bridge.hasValidSaveStateGame()
        let noJITActive = ARMSX2Bridge.isNoJITFallbackActive()
        if vmMenuAvailable != vmRunning {
            vmMenuAvailable = vmRunning
        }
        if gameMenuAvailable != gameReady {
            gameMenuAvailable = gameReady
        }
        if noJITFallbackActive != noJITActive {
            noJITFallbackActive = noJITActive
        }
        if let identity {
            AutomaticCustomSkinManager.shared.materializeAcceptedAssignment(
                for: identity
            )
        }
        if runtimePadLayoutIdentity != identity {
            runtimePadLayoutIdentity = identity
        }
    }

    private func refreshExternalControllerConnectionState() {
        let connected = !GCController.controllers().isEmpty
        if externalControllerConnected != connected {
            externalControllerConnected = connected
        }
    }

    private func currentRuntimeGameName() -> String? {
        if let gameName = normalizedRuntimeGameName(appState.runningGameName) {
            return gameName
        }

        if appState.runningGameName == "BIOS" && !gameMenuAvailable {
            return nil
        }

        if let gameName = normalizedRuntimeGameName(ARMSX2Bridge.currentGameISOName()) {
            return gameName
        }

        if let gameName = normalizedRuntimeGameName(ARMSX2Bridge.currentISOPath()) {
            return gameName
        }

        let bootISO = ARMSX2Bridge.getINIString("GameISO", key: "BootISO", defaultValue: "")
        if let gameName = normalizedRuntimeGameName(bootISO) {
            return gameName
        }

        return gameNameMatchingRuntimeIdentity()
    }

    private func normalizedRuntimeGameName(_ value: String?) -> String? {
        guard var value = value?.trimmingCharacters(in: .whitespacesAndNewlines),
              !value.isEmpty else {
            return nil
        }

        value = value.trimmingCharacters(in: CharacterSet(charactersIn: "\"'"))
        let fileName = (value as NSString).lastPathComponent
        guard !fileName.isEmpty,
              fileName != "BIOS",
              fileName != "AutoBoot" else {
            return nil
        }

        return fileName
    }

    private func gameNameMatchingRuntimeIdentity() -> String? {
        let identity = normalizedRuntimeIdentity(ARMSX2Bridge.currentDiscIdentity())
        guard !identity.isEmpty else {
            return nil
        }

        for gameName in ARMSX2Bridge.availableISOs() {
            let metadata = ARMSX2Bridge.gameMetadata(forISO: gameName)
            let serial = normalizedRuntimeIdentity(metadata["serial"])
            if !serial.isEmpty && serial == identity {
                return gameName
            }

            if let crc = metadata["crc"]?.trimmingCharacters(in: .whitespacesAndNewlines).uppercased(),
               !crc.isEmpty,
               (identity == crc || identity == "CRC-\(crc)") {
                return gameName
            }
        }

        return nil
    }

    private func normalizedRuntimeIdentity(_ value: String?) -> String {
        (value ?? "")
            .replacingOccurrences(of: "_", with: "-")
            .trimmingCharacters(in: .whitespacesAndNewlines)
            .uppercased()
    }

    private func openPerGameSettingsForCurrentGame(
        initiallySelectingGameController: Bool = false,
        initiallySelectingShaders: Bool = false
    ) {
        runtimePerGameStartsInGameController =
            initiallySelectingGameController
        runtimePerGameStartsInShaders = initiallySelectingShaders
        let destination: QuickMenuDestination = initiallySelectingShaders
            ? .shaders
            : (initiallySelectingGameController ? .gameController : .perGame)
        ARMSX2Bridge.setPerGameLivePreviewAudioMuted(false)
        runtimePerGameLivePreviewPresentation = .editing
        if runtimePerGameLivePreviewToast == nil {
            runtimePerGameLivePreviewToast = PerGameLivePreviewToastState()
        } else {
            runtimePerGameLivePreviewToast?.clear()
        }
        guard let gameName = currentRuntimeGameName(),
              let info = ARMSX2Bridge.gameSettingsForCurrentGame() else {
            runtimePerGameSettingsEntry = nil
            runtimePerGameSettings = nil
            withAnimation(.spring(response: 0.32, dampingFraction: 0.88)) {
                overlayRoute = .pausedPresenting(destination)
            }
            presentImportantStatusMessage(settings.localized("Per-game settings need a running game."))
            return
        }

        let serial = (info["serial"] as? String)?.trimmingCharacters(in: .whitespacesAndNewlines) ?? ""
        runtimePerGameSettingsEntry = ISOEntry(
            name: gameName,
            fileURL: nil,
            bootPath: nil,
            coverURL: nil,
            coverSignature: nil,
            metadata: ["serial": serial, "crc": (info["crc"] as? String) ?? ""].filter { !$0.value.isEmpty },
            size: 0,
            isFavorite: false
        )
        runtimePerGameSettings = info
        withAnimation(.spring(response: 0.32, dampingFraction: 0.88)) {
            overlayRoute = .pausedPresenting(destination)
        }
    }

    private func closePerGameSettingsOverlay() {
        ARMSX2Bridge.setPerGameLivePreviewAudioMuted(false)
        withAnimation(.easeInOut(duration: 0.2)) {
            overlayRoute = .paused
        }
        runtimePerGameLivePreviewToast?.clear()
    }

    private func finishRuntimePadLayoutEditing() {
        guard overlayRoute == .pausedPresenting(.padLayout) else { return }
        touchActionSession.reset()
        EmulatorBridge.shared.resetVirtualPadAnalogInput()
        padRebuildToken &+= 1
        overlayRoute = .paused
    }

    private func resetCurrentROM() {
        overlayRoute = .hidden
        appState.resetCurrentVM()
        presentStatusMessage(settings.localized("Restarting ROM..."))
    }

    private func clearCurrentGameCache() {
        guard let gameName = currentRuntimeGameName() else {
            presentImportantStatusMessage(settings.localized("Cache clear needs a running game."))
            return
        }

        let message = ARMSX2Bridge.clearCache(forISO: gameName)
        presentStatusMessage(message)
    }

    private func changeDisc(to discName: String) {
        presentStatusMessage("Changing disc...")
        ARMSX2Bridge.changeDisc(toISO: discName) { success in
            Task { @MainActor in
                if success {
                    presentStatusMessage("\(discName) inserted. Use the game's disc-swap prompt if needed.")
                } else {
                    presentImportantStatusMessage("Could not change discs. Open the game's disc-swap prompt first, or restart with the target disc.")
                }
            }
        }
    }

    private func restartWithDisc(_ discName: String) {
        overlayRoute = .hidden
        presentStatusMessage("Restarting with \(discName)...")
        appState.shutdownAndBoot(isoName: discName)
    }

    private func ejectDisc() {
        presentStatusMessage("Ejecting disc...")
        ARMSX2Bridge.ejectDisc { success in
            Task { @MainActor in
                if success {
                    presentStatusMessage("Disc ejected")
                } else {
                    presentImportantStatusMessage("Could not eject the disc. Try again after the game has finished loading.")
                }
            }
        }
    }

    @ViewBuilder
    private var statusToastOverlay: some View {
        GameScreenStatusToastOverlay(
            livePreview: runtimePerGameLivePreviewToast,
            fallback: statusBanner,
            bottomPadding: 24,
            horizontalPadding: max(
                max(
                    displaySafeAreaInsets.left,
                    displaySafeAreaInsets.right
                ),
                14
            )
        )
    }

    @ViewBuilder
    private var retroAchievementsToastOverlay: some View {
        if let retroAchievementsToast = achievementsBanner.content {
            HStack(spacing: 12) {
                retroAchievementsBadge(
                    path: retroAchievementsToast.badgePath,
                    imageData: retroAchievementsToast.imageData,
                    fallbackSystemImage: retroAchievementsToast.symbolName ?? "trophy.fill"
                )

                VStack(alignment: .leading, spacing: 2) {
                    HStack(spacing: 4) {
                        if let symbolName = retroAchievementsToast.symbolName {
                            Image(systemName: symbolName)
                        }
                        Text(retroAchievementsToast.categoryTitle)
                    }
                    .font(.caption.weight(.bold))
                    .foregroundStyle(.yellow)
                    Text(retroAchievementsToast.title)
                        .font(.callout.weight(.semibold))
                        .foregroundStyle(.white)
                        .lineLimit(1)
                    if !retroAchievementsToast.message.isEmpty {
                        Text(retroAchievementsToast.message)
                            .font(.caption)
                            .foregroundStyle(.white.opacity(0.82))
                            .lineLimit(2)
                    }
                }

                Spacer(minLength: 0)
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 10)
            .frame(maxWidth: 390)
            .background(.black.opacity(0.78), in: RoundedRectangle(cornerRadius: 16, style: .continuous))
            .overlay {
                RoundedRectangle(cornerRadius: 16, style: .continuous)
                    .stroke(.white.opacity(0.12), lineWidth: 1)
            }
            .padding(.top, max(displaySafeAreaInsets.top, 54))
            .padding(.horizontal, max(max(displaySafeAreaInsets.left, displaySafeAreaInsets.right), 14))
            .allowsHitTesting(false)
            .transition(.opacity.combined(with: .move(edge: .top)))
        }
    }

    @ViewBuilder
    private func retroAchievementsBadge(
        path: String?,
        imageData: Data? = nil,
        fallbackSystemImage: String = "trophy.fill"
    ) -> some View {
        if let imageData,
           let image = UIImage(data: imageData) {
            Image(uiImage: image)
                .resizable()
                .scaledToFill()
                .frame(width: 58, height: 42)
                .clipShape(RoundedRectangle(cornerRadius: 8, style: .continuous))
        } else if let path,
           let image = UIImage(contentsOfFile: path) {
            Image(uiImage: image)
                .resizable()
                .scaledToFit()
                .frame(width: 42, height: 42)
                .clipShape(RoundedRectangle(cornerRadius: 8, style: .continuous))
        } else {
            Image(systemName: fallbackSystemImage)
                .font(.system(size: 22, weight: .semibold))
                .foregroundStyle(.yellow)
                .frame(width: 42, height: 42)
                .background(.white.opacity(0.12), in: RoundedRectangle(cornerRadius: 8, style: .continuous))
        }
    }

    private func presentStatusMessage(
        _ message: String,
        displayDuration: TimeInterval = Self.briefStatusDisplayDuration
    ) {
        statusBanner.present(message, displayDuration: displayDuration)
    }

    private func cycleOsdPreset() {
        let allPresets: [OsdPreset] = OsdPreset.allCases
        guard let currentIndex = allPresets.firstIndex(of: settings.osdPreset) else {
            return
        }
        let nextIndex = (currentIndex + 1) % allPresets.count
        let nextPreset = allPresets[nextIndex]

        settings.osdPreset = nextPreset
        ARMSX2Bridge.setPerformanceOverlayVisible(nextPreset != .off)

        let label = nextPreset != .off
            ? settings.localized(nextPreset.label)
            : settings.localized("OFF")
        presentStatusMessage("OSD: \(label)")
    }

    private func presentRetroAchievementsToast(
        title rawTitle: String,
        message rawMessage: String,
        badgePath rawBadgePath: String,
        duration: TimeInterval?,
        categoryTitle: String = "RetroAchievements",
        symbolName: String? = nil,
        imageData: Data? = nil
    ) {
        let title = rawTitle.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !title.isEmpty else { return }

        let message = rawMessage.trimmingCharacters(in: .whitespacesAndNewlines)
        let badgePathValue = rawBadgePath.trimmingCharacters(in: .whitespacesAndNewlines)
        let toast = RetroAchievementsToast(
            categoryTitle: categoryTitle,
            title: title,
            message: message,
            badgePath: badgePathValue.isEmpty ? nil : badgePathValue,
            symbolName: symbolName,
            imageData: imageData
        )

        achievementsBanner.present(toast, displayDuration: duration)
    }

    private func consumePendingRetroAchievementsToast() {
        guard let pending = ARMSX2Bridge.consumePendingRetroAchievementsNotification() else { return }
        presentRetroAchievementsToast(
            title: pending.title,
            message: pending.message,
            badgePath: pending.badgePath,
            duration: pending.duration > 0 ? pending.duration : nil
        )
    }

    private func presentImportantStatusMessage(_ message: String) {
        presentStatusMessage(message, displayDuration: Self.importantStatusDisplayDuration)
    }

    private func handleEmulationControllerShortcut(
        _ shortcut: EmulationControllerShortcut
    ) {
        guard overlayRoute == .hidden,
              !saveStateShortcutOperationActive,
              ARMSX2Bridge.isVMRunning() else { return }

        switch shortcut {
        case .saveLastState:
            requestSaveToLastState()
        case .loadLastState:
            requestLoadFromLastState()
        case .increaseSpeed:
            if let percent = adjustActiveEmulationSpeed(byPercent: 25) {
                presentStatusMessage(
                    "\(settings.localized("Emulation Speed")): \(percent)%"
                )
            }
        case .decreaseSpeed:
            if let percent = adjustActiveEmulationSpeed(byPercent: -25) {
                presentStatusMessage(
                    "\(settings.localized("Emulation Speed")): \(percent)%"
                )
            }
        case .enableFastForward:
            settings.fastForwardScalar = 10.0
            settings.setRuntimeFastForwardEnabled(true)
            presentStatusMessage(settings.localized("Fast Forward: ON (1000%)"))
        case .disableFastForward:
            runtimeShortcutSpeedPercent = 100
            settings.setRuntimeFastForwardEnabled(false)
            presentStatusMessage(settings.localized("Fast Forward: OFF (100%)"))
        case .undoSaveState:
            undoSaveStateAction()
        }
    }

    @discardableResult
    private func adjustActiveEmulationSpeed(byPercent delta: Int) -> Int? {
        if ARMSX2Bridge.limiterMode() == 1 {
            let currentPercent = Int((settings.fastForwardScalar * 100).rounded())
            let nextPercent = min(
                max(currentPercent + delta, 125),
                1_000
            )
            guard nextPercent != currentPercent else { return nil }
            settings.fastForwardScalar = Float(nextPercent) / 100.0
            settings.setRuntimeFastForwardEnabled(true)
            return nextPercent
        }

        let storedPercent = Int((ARMSX2Bridge.getINIFloat(
            "Framerate",
            key: "NominalScalar",
            defaultValue: 1.0
        ) * 100).rounded())
        let currentPercent = runtimeShortcutSpeedPercent ?? storedPercent
        let minimumPercent = ARMSX2Bridge.isRetroAchievementsHardcoreActive()
            ? 100
            : 25
        let nextPercent = min(
            max(currentPercent + delta, minimumPercent),
            1_000
        )
        guard nextPercent != currentPercent else { return nil }
        runtimeShortcutSpeedPercent = nextPercent
        ARMSX2Bridge.setRuntimeEmulationSpeedPercent(Int32(nextPercent))
        return nextPercent
    }

    @ViewBuilder
    private var saveStateUndoOverlay: some View {
        Group {
            if saveStateUndo.item != nil, overlayRoute != .pausedPresenting(.saveStates) {
                SaveStateUndoToast(
                    undo: saveStateUndo,
                    settings: settings,
                    hint: externalControllerConnected
                        ? ControllerHintLine(parts: [.init(settings.controllerMacroUndoSaveState, settings.localized("Undo"))])
                        : nil,
                    onUndo: undoSaveStateAction
                )
                .padding(.horizontal, 16)
                .padding(.top, 14)
                .transition(.move(edge: .top).combined(with: .opacity))
            }
        }
        .onChange(of: saveStateUndo.item?.id) { _, id in
            controllerInput?.saveStateUndoPending = id != nil
        }
        .onChange(of: controllerInput?.saveStateUndoRequest) { _, _ in
            undoSaveStateAction()
        }
        .task(id: appState.emulationSessionID) {
            SaveStateAutoSave.shared.restart()
            while !Task.isCancelled {
                try? await Task.sleep(for: .seconds(5))
                if overlayRoute == .hidden, !runtimeOverlayPauseActive, appState.currentScreen == .playing,
                   UIApplication.shared.applicationState == .active, ARMSX2Bridge.isVMRunning() {
                    SaveStateAutoSave.shared.tick(5)
                }
            }
        }
    }

    private func requestSaveToLastState() {
        guard let quick = ARMSX2Bridge.saveStateSlots().first(where: { $0.slot == SaveStateSlot.quickSlot }) else {
            presentRetroAchievementsToast(
                title: settings.localized("Save states are not ready yet."),
                message: settings.localized(
                    "Wait until the game has fully identified, then try again."
                ),
                badgePath: "",
                duration: nil
            )
            return
        }
        let previous = SaveStateMetadataStore.shared.metadata(for: SaveStateFile(quick))
        let fileName = quick.fileName
        let slot = quick.slot
        saveStateUndo.finishIfTouching(slot: slot)
        beginSaveStateShortcutOperation()
        ARMSX2Bridge.saveState(toSlot: slot) { success, backupToken in
            Task { @MainActor in
                finishSaveStateShortcutOperation()
                guard success,
                      let saved = ARMSX2Bridge.saveStateSlots().first(where: { $0.slot == slot })
                        .map(SaveStateFile.init) else {
                    presentImportantStatusMessage(
                        "\(settings.localized("Quick Save")): \(settings.localized("Try again after gameplay has fully loaded."))"
                    )
                    return
                }
                SaveStateMetadataStore.shared.recordSave(
                    of: saved,
                    playedSeconds: ARMSX2Bridge.currentGamePlayedSeconds(),
                    fresh: backupToken == nil
                )
                SaveStateAutoSave.shared.didWrite()
                if let backupToken {
                    showQuickSaveUndo(
                        .overwrite(slot: slot, backupToken: backupToken, fileName: fileName, previous: previous),
                        verb: settings.localized("Replaced"),
                        preview: saved.preview,
                        undoLabel: "Undo save over %@"
                    )
                } else {
                    presentRetroAchievementsToast(
                        title: settings.localized("Quick Saved"),
                        message: settings.localized("Saved State Created"),
                        badgePath: "",
                        duration: nil,
                        categoryTitle: settings.localized("Save Game State"),
                        symbolName: "square.stack.3d.up.fill",
                        imageData: saved.preview
                    )
                }
            }
        }
    }

    private func requestLoadFromLastState() {
        guard !ARMSX2Bridge.isRetroAchievementsHardcoreActive() else {
            presentRetroAchievementsToast(
                title: settings.localized("Save State Unavailable"),
                message: settings.localized(
                    "Hardcore mode blocks loading save states."
                ),
                badgePath: "",
                duration: nil
            )
            return
        }

        guard let quick = ARMSX2Bridge.saveStateSlots().first(where: { $0.slot == SaveStateSlot.quickSlot }),
              quick.occupied else {
            presentRetroAchievementsToast(
                title: settings.localized("No Quick Save yet"),
                message: settings.localized("Create one by pressing")
                    + " \(settings.controllerMacroSaveGameState.title).",
                badgePath: "",
                duration: nil
            )
            return
        }
        let preview = quick.previewPNGData
        beginSaveStateShortcutOperation()
        ARMSX2Bridge.loadState(
            fromSlot: quick.slot,
            expectedModified: quick.modifiedDate,
            keepingUndo: true
        ) { success, undoPath in
            Task { @MainActor in
                finishSaveStateShortcutOperation()
                if success, let undoPath {
                    SaveStateAutoSave.shared.restart()
                    showQuickSaveUndo(
                        .load(path: undoPath),
                        verb: settings.localized("Loaded"),
                        preview: preview,
                        undoLabel: "Undo load of %@"
                    )
                } else if !success {
                    presentImportantStatusMessage(
                        "\(settings.localized("Quick Save")): \(settings.localized("Make sure it has a saved state first."))"
                    )
                }
            }
        }
    }

    private func showQuickSaveUndo(
        _ action: SaveStateUndoModel.Action,
        verb: String,
        preview: Data?,
        undoLabel: String
    ) {
        let name = settings.localized("Quick Save")
        let caption = verb
        saveStateUndo.show(
            .init(
                action: action,
                caption: caption,
                name: name,
                preview: preview,
                undoLabel: String(format: settings.localized(undoLabel), name)
            ),
            announcement: String(format: settings.localized("%1$@ %2$@. Undo is available."), caption, name)
        )
    }

    private func undoSaveStateAction() {
        guard saveStateUndo.item != nil else { return }
        saveStateUndo.undo { ok in
            if !ok { presentImportantStatusMessage(settings.localized("Could not undo.")) }
        }
    }

    private func beginSaveStateShortcutOperation() {
        saveStateShortcutOperationActive = true
        updateRuntimeOverlayPause()
        updateRuntimeControllerMenuOwnership()
    }

    private func finishSaveStateShortcutOperation() {
        saveStateShortcutOperationActive = false
        updateRuntimeOverlayPause()
    }

    private var effectiveVirtualPadVisible: Bool {
        if appState.isEmulationOnlyMode {
            return appState.emulationOnlyPresentation.showsVirtualControls
        }
        return userVirtualPadVisible &&
            (!settings.autoHideVirtualPadWhenControllerConnected || !externalControllerConnected) &&
            overlayRoute != .pausedPresenting(.padLayout)
    }

    private var effectivePadLayoutSnapshot: PadLayoutSnapshot? {
        layoutPresets.effectiveSnapshot(
            for: runtimePadLayoutIdentity ?? appState.gameplayPadIdentity,
            fallbackSerial: appState.gameplayPadSerial
        )
    }

    private var activePadLayoutDisplayName: String {
        if let preset = layoutPresets.effectivePreset(
            for: runtimePadLayoutIdentity ?? appState.gameplayPadIdentity,
            fallbackSerial: appState.gameplayPadSerial
        ) {
            return preset.displayName
        }
        return settings.localized("Current Layout")
    }

    private var effectivePadSkinDescriptor: VPadSkinDescriptor {
        layoutPresets.effectiveSkinDescriptor(
            for: runtimePadLayoutIdentity ?? appState.gameplayPadIdentity,
            fallbackSerial: appState.gameplayPadSerial,
            using: skinLibrary
        )
    }

    private var runtimePadLayoutEditorContext: PadLayoutEditorContext {
        let effectiveIdentity = runtimePadLayoutIdentity
            ?? appState.gameplayPadIdentity
        let preset = layoutPresets.effectivePreset(
            for: effectiveIdentity,
            fallbackSerial: appState.gameplayPadSerial
        )
        let editablePresetID = effectiveIdentity.flatMap {
            layoutPresets.presetID(for: $0)
        } ?? (effectiveIdentity == nil ? layoutPresets.globalPresetID : nil)
        return PadLayoutEditorContext(
            presetID: editablePresetID,
            gameIdentity: effectiveIdentity,
            initialSnapshot: preset?.snapshot,
            skinDescriptor: effectivePadSkinDescriptor
        )
    }

    private func runtimePadLayoutIdentity(
        from info: [String: Any]?
    ) -> PadLayoutGameIdentity? {
        guard let info else { return nil }
        return PadLayoutGameIdentity(
            serial: info["serial"] as? String,
            crc: info["crc"] as? String
        )
    }

    private var virtualPadHiddenByController: Bool {
        userVirtualPadVisible && settings.autoHideVirtualPadWhenControllerConnected && externalControllerConnected
    }

    private var availableDiscSwapNames: [String] {
        ARMSX2Bridge.availableISOs().filter { !$0.lowercased().hasSuffix(".elf") }
    }
}

private struct RetroAchievementsGamePanel: View {
    @Environment(\.dismiss) private var dismiss
    @Environment(\.menuControllerInputRouter) private var controllerInput
    let settings: SettingsStore
    var onClose: (() -> Void)? = nil

    @State private var entries: [RetroAchievementEntry] = []
    @State private var state: [String: Any] = [:]

    var body: some View {
        NavigationStack {
            List {
                summarySection

                if entries.isEmpty {
                    emptySection
                } else {
                    ForEach(groupedEntries, id: \.title) { group in
                        if !group.entries.isEmpty {
                            Section(group.title) {
                                ForEach(group.entries) { entry in
                                    RetroAchievementRow(entry: entry, settings: settings)
                                        .controllerAccessibilityActionTarget(
                                            id: "runtime.retro-achievements.\(entry.id)",
                                            label: entry.title,
                                            activationFeedback: .silent
                                        ) {}
                                }
                            }
                        }
                    }
                }
            }
            .scrollContentBackground(onClose == nil ? .automatic : .hidden)
            .navigationTitle(settings.localized("RetroAchievements"))
            .toolbar {
                ToolbarItem(placement: .topBarTrailing) {
                    Button(settings.localized("Done")) {
                        close()
                    }
                }
            }
            .onAppear(perform: refresh)
            .onReceive(NotificationCenter.default.publisher(for: Notification.Name("ARMSX2RetroAchievementsStateChanged"))) { _ in
                refresh()
            }
            .onReceive(NotificationCenter.default.publisher(for: retroAchievementsToastNotification)) { _ in
                refresh()
            }
        }
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput,
            scopeKey: "runtime.retro-achievements",
            priority: 345,
            onBack: {
                close()
                return true
            },
            usesExplicitTargetGeometryOnly: true
        )
    }

    private func close() {
        if let onClose { onClose() } else { dismiss() }
    }

    private var summarySection: some View {
        Section {
            VStack(alignment: .leading, spacing: 10) {
                HStack(spacing: 12) {
                    gameBadge

                    VStack(alignment: .leading, spacing: 4) {
                        Text(gameTitle)
                            .font(.headline)
                            .lineLimit(2)
                        Text(progressText)
                            .font(.subheadline.monospacedDigit())
                            .foregroundStyle(.secondary)
                    }
                }

                ProgressView(value: progressFraction)
                    .tint(.yellow)

                if !richPresence.isEmpty {
                    Label(richPresence, systemImage: "quote.bubble")
                        .font(.caption)
                        .foregroundStyle(.secondary)
                }
            }
            .padding(.vertical, 4)
        }
    }

    @ViewBuilder
    private var emptySection: some View {
        Section {
            VStack(spacing: 10) {
                Image(systemName: "trophy")
                    .font(.largeTitle)
                    .foregroundStyle(.secondary)
                Text(emptyTitle)
                    .font(.headline)
                    .multilineTextAlignment(.center)
                Text(emptySubtitle)
                    .font(.caption)
                    .foregroundStyle(.secondary)
                    .multilineTextAlignment(.center)
            }
            .frame(maxWidth: .infinity)
            .padding(28)
        }
    }

    @ViewBuilder
    private var gameBadge: some View {
        if let path = state["gameIconPath"] as? String,
           !path.isEmpty,
           let image = UIImage(contentsOfFile: path) {
            Image(uiImage: image)
                .resizable()
                .scaledToFit()
                .frame(width: 54, height: 54)
                .clipShape(RoundedRectangle(cornerRadius: 10, style: .continuous))
        } else {
            Image(systemName: "trophy.fill")
                .font(.system(size: 26, weight: .semibold))
                .foregroundStyle(.yellow)
                .frame(width: 54, height: 54)
                .background(.yellow.opacity(0.14), in: RoundedRectangle(cornerRadius: 10, style: .continuous))
        }
    }

    private var gameTitle: String {
        let title = state["gameTitle"] as? String ?? ""
        return title.isEmpty ? settings.localized("Current Game") : title
    }

    private var richPresence: String {
        state["richPresence"] as? String ?? ""
    }

    private var unlockedCount: Int {
        (state["unlockedAchievements"] as? NSNumber)?.intValue ?? entries.filter(\.isUnlocked).count
    }

    private var totalCount: Int {
        (state["totalAchievements"] as? NSNumber)?.intValue ?? entries.filter { !$0.isUnofficial }.count
    }

    private var unlockedPoints: Int {
        (state["unlockedPoints"] as? NSNumber)?.intValue ?? entries.filter(\.isUnlocked).reduce(0) { $0 + $1.points }
    }

    private var totalPoints: Int {
        (state["totalPoints"] as? NSNumber)?.intValue ?? entries.filter { !$0.isUnofficial }.reduce(0) { $0 + $1.points }
    }

    private var progressFraction: Double {
        guard totalCount > 0 else { return 0 }
        return min(1, max(0, Double(unlockedCount) / Double(totalCount)))
    }

    private var progressText: String {
        "\(unlockedCount)/\(totalCount) \(settings.localized("achievements")) · \(unlockedPoints)/\(totalPoints) \(settings.localized("points"))"
    }

    private var emptyTitle: String {
        if (state["loggedIn"] as? NSNumber)?.boolValue == false {
            return settings.localized("RetroAchievements is not logged in.")
        }
        if (state["hasActiveGame"] as? NSNumber)?.boolValue == false {
            return settings.localized("No RetroAchievements game is active.")
        }
        return settings.localized("No achievements found for this game.")
    }

    private var emptySubtitle: String {
        settings.localized("Start a supported game with RetroAchievements enabled, then reopen this panel.")
    }

    private var groupedEntries: [(title: String, entries: [RetroAchievementEntry])] {
        let active = entries.filter { $0.isActiveChallenge && !$0.isUnlocked && !$0.isUnsupported && !$0.isUnofficial }
        let locked = entries.filter { !$0.isUnlocked && !$0.isActiveChallenge && !$0.isUnsupported && !$0.isUnofficial }
        let unlocked = entries.filter { $0.isUnlocked && !$0.isUnofficial }
        let unofficial = entries.filter(\.isUnofficial)
        let unsupported = entries.filter(\.isUnsupported)

        return [
            (settings.localized("Active / Almost There"), active),
            (settings.localized("Locked"), locked),
            (settings.localized("Unlocked"), unlocked),
            (settings.localized("Unofficial"), unofficial),
            (settings.localized("Unsupported"), unsupported),
        ]
    }

    private func refresh() {
        state = ARMSX2Bridge.retroAchievementsState()
        entries = ARMSX2Bridge.retroAchievementsForCurrentGame()
            .compactMap { RetroAchievementEntry(dictionary: $0) }
    }
}

private struct RetroAchievementRow: View {
    let entry: RetroAchievementEntry
    let settings: SettingsStore

    var body: some View {
        HStack(alignment: .top, spacing: 12) {
            badge

            VStack(alignment: .leading, spacing: 5) {
                HStack(alignment: .firstTextBaseline, spacing: 8) {
                    Text(entry.title.isEmpty ? settings.localized("Untitled Achievement") : entry.title)
                        .font(.subheadline.weight(.semibold))
                        .foregroundStyle(entry.isUnlocked ? .primary : .secondary)
                        .lineLimit(2)
                    Spacer(minLength: 8)
                    Text("\(entry.points) pts")
                        .font(.caption.monospacedDigit().weight(.semibold))
                        .foregroundStyle(.yellow)
                }

                if !entry.description.isEmpty {
                    Text(entry.description)
                        .font(.caption)
                        .foregroundStyle(.secondary)
                        .lineLimit(3)
                }

                HStack(spacing: 8) {
                    Label(statusText, systemImage: statusIcon)
                        .font(.caption2.weight(.semibold))
                        .foregroundStyle(statusColor)

                    if !entry.measuredProgress.isEmpty {
                        Text(entry.measuredProgress)
                            .font(.caption2.monospacedDigit())
                            .foregroundStyle(.secondary)
                    } else if entry.measuredPercent > 0 && entry.measuredPercent < 100 {
                        Text("\(Int(entry.measuredPercent.rounded()))%")
                            .font(.caption2.monospacedDigit())
                            .foregroundStyle(.secondary)
                    }

                    Spacer(minLength: 0)
                }
            }
        }
        .padding(.vertical, 4)
    }

    @ViewBuilder
    private var badge: some View {
        if let path = entry.badgePath,
           let image = UIImage(contentsOfFile: path) {
            Image(uiImage: image)
                .resizable()
                .scaledToFit()
                .frame(width: 46, height: 46)
                .clipShape(RoundedRectangle(cornerRadius: 8, style: .continuous))
                .opacity(entry.isUnlocked ? 1 : 0.55)
        } else {
            Image(systemName: entry.isUnlocked ? "trophy.fill" : "lock.fill")
                .font(.system(size: 22, weight: .semibold))
                .foregroundStyle(entry.isUnlocked ? .yellow : .secondary)
                .frame(width: 46, height: 46)
                .background(.secondary.opacity(0.12), in: RoundedRectangle(cornerRadius: 8, style: .continuous))
        }
    }

    private var statusText: String {
        if entry.isUnsupported { return settings.localized("Unsupported") }
        if entry.isUnofficial { return settings.localized("Unofficial") }
        if entry.isUnlocked { return settings.localized("Unlocked") }
        if entry.isActiveChallenge { return settings.localized("Active") }
        return settings.localized("Locked")
    }

    private var statusIcon: String {
        if entry.isUnsupported { return "exclamationmark.triangle.fill" }
        if entry.isUnofficial { return "sparkles" }
        if entry.isUnlocked { return "checkmark.seal.fill" }
        if entry.isActiveChallenge { return "flame.fill" }
        return "lock.fill"
    }

    private var statusColor: Color {
        if entry.isUnsupported { return .orange }
        if entry.isUnofficial { return .purple }
        if entry.isUnlocked { return .green }
        if entry.isActiveChallenge { return .red }
        return .secondary
    }
}

private struct SpeedControlPanel: View {
    @Bindable var settings: SettingsStore
    @Environment(\.dismiss) private var dismiss
    @Environment(\.menuControllerInputRouter) private var controllerInput
    @State private var hardcoreActive = false
    var onClose: (() -> Void)? = nil

    private static let controllerTargetOrder = [
        "runtime.speed.done",
        "runtime.speed.fast-forward",
        "runtime.speed.scalar",
    ]

    var body: some View {
        NavigationStack {
            Form {
                Section(settings.localized("Fast Forward")) {
                    Toggle(
                        settings.localized("Enable Fast Forward"),
                        isOn: fastForwardEnabledBinding
                    )
                    .controllerAccessibilityToggleTarget(
                        id: "runtime.speed.fast-forward",
                        label: settings.localized("Enable Fast Forward"),
                        isOn: fastForwardEnabledBinding
                    )

                    NumberRow(.fastForwardSpeed, value: $settings.fastForwardScalar,
                              settings: settings)
                        .controllerAccessibilityTargetID(
                            "runtime.speed.scalar"
                        )
                }

                if hardcoreActive {
                    Section(settings.localized("Hardcore Mode")) {
                        Text(settings.localized("Hardcore mode blocks slowdown and frame advance. Fast forward stays available; Normal Speed is locked at 100% or higher."))
                            .font(.caption)
                            .foregroundStyle(.secondary)
                    }
                }

                Section(settings.localized("How It Works")) {
                    Text(settings.localized("The FPS Target changes display presentation without slowing CPU, audio, or game timing. Fast Forward remains a separate emulation-speed control."))
                        .font(.caption)
                        .foregroundStyle(.secondary)

                    HStack {
                        Text(settings.localized("Normal Speed"))
                        Spacer()
                        Text(Self.formatPercent(SettingsStore.normalSpeedScalar(
                            frameLimiterEnabled: settings.frameLimiterEnabled)))
                            .foregroundStyle(.secondary)
                            .font(.callout.monospacedDigit())
                    }
                }
            }
            .scrollContentBackground(onClose == nil ? .automatic : .hidden)
            .navigationTitle(settings.localized("Speed / Fast Forward"))
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button(settings.localized("Done")) {
                        close()
                    }
                    .controllerAccessibilityActionTarget(
                        id: "runtime.speed.done",
                        label: settings.localized("Done"),
                        activationFeedback: .back
                    ) {
                        close()
                    }
                }
            }
            .onAppear {
                refreshRuntimeState()
            }
            .onReceive(NotificationCenter.default.publisher(for: Notification.Name("ARMSX2RetroAchievementsStateChanged"))) { _ in
                refreshRuntimeState()
            }
        }
        .controllerAccessibilityTargetOrder(Self.controllerTargetOrder)
        .controllerAccessibilityNavigation(
            controllerInput: controllerInput,
            scopeKey: "runtime.speed-control",
            priority: 345,
            orbStyle: .plain,
            onBack: {
                close()
                return true
            },
            confinesHorizontalFocusMovement: true,
            usesExplicitTargetGeometryOnly: true,
            focusScrollBehavior: .maintainWithinViewport,
            preferredInitialFocusLabel: "runtime.speed.fast-forward",
            declaredTargetOrder: Self.controllerTargetOrder
        )
    }

    private func close() {
        if let onClose { onClose() } else { dismiss() }
    }

    private var fastForwardEnabledBinding: Binding<Bool> {
        Binding(
            get: { settings.fastForwardRuntimeEnabled },
            set: { enabled in
                settings.setRuntimeFastForwardEnabled(enabled)
            }
        )
    }

    private func refreshRuntimeState() {
        settings.fastForwardRuntimeEnabled = ARMSX2Bridge.limiterMode() == 1
        hardcoreActive = ARMSX2Bridge.isRetroAchievementsHardcoreActive()
    }

    private static func formatPercent(_ scalar: Float) -> String {
        String(format: "%.0f%%", scalar * 100.0)
    }
}
