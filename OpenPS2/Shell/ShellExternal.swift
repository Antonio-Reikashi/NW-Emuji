// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import AVFoundation
import AVKit
import SwiftUI
import UIKit

@MainActor
@Observable
final class ShellExternalScreen {
    static let shared = ShellExternalScreen()
    private(set) var attached = false
    private(set) var onPhone = false
    private(set) var streamOwnsTV = false
    var connected: Bool { attached && !onPhone && !streamOwnsTV }
    private(set) var name = ""
    private var observer: Any?

    private init() {
        observer = NotificationCenter.default.addObserver(forName: AVAudioSession.routeChangeNotification, object: nil, queue: .main) { _ in
            MainActor.assumeIsolated { ShellExternalScreen.shared.refreshName() }
        }
    }

    func setConnected(_ value: Bool) {
        attached = value
        if !value { onPhone = false }
        apply()
    }

    func setOnPhone(_ value: Bool) {
        guard attached else { return }
        onPhone = value
        apply()
    }

    func setStreamOwnsTV(_ value: Bool) {
        guard streamOwnsTV != value else { return }
        streamOwnsTV = value
        apply()
    }

    private func apply() {
        ShellState.shared.externalDisplay = connected
        if !connected { ShellSessionCenter.shared.hosted?.attachExternal(nil) }
        refreshName()
    }

    func refreshName() {
        let outputs = AVAudioSession.sharedInstance().currentRoute.outputs
        let port = outputs.first { [.airPlay, .HDMI].contains($0.portType) }
        name = port?.portName ?? ""
    }

    var displayName: String { name.isEmpty ? L("schermo esterno") : name }
    var statusText: String { L("In riproduzione su %@", displayName) }
}

final class ShellExternalContainer: UIView {
    var onLayout: ((ShellExternalContainer) -> Void)?
    override init(frame: CGRect) {
        super.init(frame: frame)
        backgroundColor = .black
        isUserInteractionEnabled = false
    }
    @available(*, unavailable) required init?(coder: NSCoder) { fatalError("init(coder:) has not been implemented") }
    override func layoutSubviews() { super.layoutSubviews(); onLayout?(self) }
    func fit(aspect: CGFloat) -> CGRect {
        let size = bounds.size
        guard size.width > 0, size.height > 0, aspect > 0 else { return bounds }
        let width = min(size.width, size.height * aspect), height = width / aspect
        return CGRect(x: (size.width - width) / 2, y: (size.height - height) / 2, width: width, height: height)
    }
    var screenScale: CGFloat { window?.windowScene?.screen.scale ?? 2 }
}

struct ShellExternalDisplay: View {
    @State private var state = ShellState.shared
    @State private var center = ShellSessionCenter.shared
    @State private var screen = ShellExternalScreen.shared
    var body: some View {
        ZStack {
            Color.black
            if screen.connected, let hosted = center.hosted {
                ShellExternalSessionView(session: hosted).id(ObjectIdentifier(hosted))
            } else if screen.connected, state.screen == .playing {
                ShellRenderSurface()
            } else {
                VStack(spacing: 18) {
                    Image(uiImage: ShellTheme.compass).resizable().scaledToFit().frame(width: 120).opacity(0.25)
                    if screen.onPhone {
                        Text("Il gioco è sull'iPhone").font(ShellTheme.display(20)).foregroundStyle(Color.white.opacity(0.45))
                    }
                }
            }
        }
        .ignoresSafeArea()
    }
}

private struct ShellExternalSessionView: UIViewRepresentable {
    let session: any ShellEmulatorSession
    final class Coordinator { weak var session: (any ShellEmulatorSession)? }
    func makeCoordinator() -> Coordinator { Coordinator() }
    func makeUIView(context: Context) -> ShellExternalContainer {
        let container = ShellExternalContainer()
        context.coordinator.session = session
        DispatchQueue.main.async { [weak container] in
            if let container, ShellSessionCenter.shared.hosted === session { session.attachExternal(container) }
        }
        return container
    }
    func updateUIView(_ view: ShellExternalContainer, context: Context) {}
    static func dismantleUIView(_ view: ShellExternalContainer, coordinator: Coordinator) {
        MainActor.assumeIsolated { coordinator.session?.attachExternal(nil) }
    }
}

struct ShellExternalPlaceholder: View {
    @State private var screen = ShellExternalScreen.shared
    var body: some View {
        VStack(spacing: 12) {
            VStack(spacing: 10) {
                Image(systemName: "tv").font(.system(size: 34, weight: .light))
                Text(screen.statusText).font(ShellTheme.display(15)).multilineTextAlignment(.center).padding(.horizontal, 12)
            }
            .foregroundStyle(ShellTheme.muted)
            .accessibilityElement(children: .combine)
            .allowsHitTesting(false)
            Button { screen.setOnPhone(true) } label: {
                Label("Gioca sull'iPhone", systemImage: "iphone").font(.system(size: 14, weight: .semibold))
                    .padding(.horizontal, 14).padding(.vertical, 8)
                    .background(Capsule().fill(ShellTheme.control))
            }
            .tint(ShellTheme.ink)
            .accessibilityIdentifier("nw.external.phone")
        }
    }
}

struct ShellRoutePicker: UIViewRepresentable {
    func makeUIView(context: Context) -> AVRoutePickerView {
        let picker = AVRoutePickerView()
        picker.prioritizesVideoDevices = true
        picker.tintColor = UIColor(ShellTheme.ink)
        picker.activeTintColor = UIColor(ShellTheme.gold)
        picker.backgroundColor = .clear
        return picker
    }
    func updateUIView(_ view: AVRoutePickerView, context: Context) {}
}

struct ShellAirPlaySheet: View {
    @Environment(\.dismiss) private var dismiss
    @State private var screen = ShellExternalScreen.shared
    @State private var stream = ShellAirPlayStream.shared
    @AppStorage(ShellAirPlayStream.modeKey) private var mode = ShellAirPlayStream.Mode.stream.rawValue
    var body: some View {
        NavigationStack {
            ShellForm {
                Section {
                    Picker("Modalità", selection: $mode) {
                        Text("Streaming AirPlay").tag(ShellAirPlayStream.Mode.stream.rawValue)
                        Text("Duplicazione schermo").tag(ShellAirPlayStream.Mode.mirror.rawValue)
                    }
                    .pickerStyle(.segmented)
                    .accessibilityIdentifier("nw.airplay.mode")
                } footer: {
                    Text(mode == ShellAirPlayStream.Mode.stream.rawValue
                         ? "Streaming AirPlay (consigliato per smart TV): la TV riceve il gioco come un video, fluido anche su TV LG e Samsung."
                         : "Duplicazione schermo: la TV mostra direttamente lo schermo del gioco. Ideale con un adattatore HDMI o un Apple TV; su alcune smart TV può essere lenta.")
                    .shellFootnote()
            }
                if mode == ShellAirPlayStream.Mode.stream.rawValue { streamSections } else { mirrorSections }
            }
            .navigationTitle("AirPlay")
            .navigationBarTitleDisplayMode(.inline)
            .shellCloseButton()
        }
        .onAppear { stream.sheetVisible = true }
        .onDisappear { stream.sheetVisible = false }
        .onChange(of: mode) { _, value in
            if value == ShellAirPlayStream.Mode.mirror.rawValue, stream.phase != .off { stream.stop() }
            stream.evaluate()
        }
    }

    @ViewBuilder private var streamSections: some View {
        Section {
            HStack(spacing: 14) {
                ShellRoutePicker().frame(width: 52, height: 52)
                    .background(Circle().fill(stream.streaming ? ShellPage.accent.opacity(0.25) : ShellPage.raised))
                    .accessibilityLabel("Scegli un dispositivo AirPlay")
                VStack(alignment: .leading, spacing: 4) {
                    Text(stream.statusText).font(.headline)
                        .accessibilityIdentifier("nw.airplay.status")
                    Text(stream.streaming ? "Sul telefono restano il gioco e i comandi; l'audio esce dalla TV."
                                          : "Tocca l'icona e scegli la TV: video e audio del gioco passano alla TV.")
                        .font(.footnote).foregroundStyle(.secondary)
                }
            }
            .padding(.vertical, 4)
        }
        ShellAirPlayStreamSettings()
        Section("Come funziona") {
            Label("La TV riproduce il gioco come un video AirPlay, con alcuni secondi di ritardo: comodo per guardare filmati e scene o mostrare il gioco ad altri.", systemImage: "airplayvideo")
            Label("Sulla TV arrivano sia l'immagine sia l'audio del gioco; sul telefono continui a giocare con i comandi.", systemImage: "iphone")
            Label("iPhone e TV devono essere sulla stessa rete Wi-Fi. La prima volta iOS chiede l'accesso alla rete locale: serve solo per questo.", systemImage: "wifi")
            Label("Per smettere: tocca l'icona AirPlay e scegli l'iPhone.", systemImage: "xmark.rectangle")
        }
        .font(.subheadline)
    }

    @ViewBuilder private var mirrorSections: some View {
        Section {
            HStack(spacing: 14) {
                ShellRoutePicker().frame(width: 52, height: 52)
                    .background(Circle().fill(ShellPage.raised))
                    .accessibilityLabel("Scegli un dispositivo AirPlay")
                VStack(alignment: .leading, spacing: 4) {
                    Text(screen.connected ? screen.statusText : screen.attached ? L("Il gioco è sull'iPhone") : L("Nessuno schermo esterno collegato"))
                        .font(.headline)
                    Text("Tocca l'icona per scegliere una TV o un Apple TV.").font(.footnote).foregroundStyle(.secondary)
                }
            }
            .padding(.vertical, 4)
            if screen.attached {
                Button { screen.setOnPhone(!screen.onPhone) } label: {
                    Label(screen.onPhone ? L("Gioca sulla TV") : L("Gioca sull'iPhone"), systemImage: screen.onPhone ? "tv" : "iphone")
                }
                .accessibilityIdentifier("nw.airplay.toggle")
            }
        }
        Section("Come funziona") {
            Label("Con un adattatore HDMI il gioco appare subito sulla TV.", systemImage: "cable.connector")
            Label("Tocca l'icona AirPlay e scegli la TV o l'Apple TV: il gioco passa a tutto schermo sulla TV, con l'audio.", systemImage: "airplayvideo")
            Label("In alternativa apri il Centro di Controllo, tocca Duplicazione schermo e scegli la TV.", systemImage: "rectangle.on.rectangle")
            Label("Sul telefono restano i comandi; scollegando la TV il gioco torna qui senza riavviarsi.", systemImage: "iphone")
            Label("Per scollegare la TV: tocca l'icona AirPlay e scegli l'iPhone, oppure Centro di Controllo › Duplicazione schermo › Interrompi duplicazione.", systemImage: "xmark.rectangle")
        }
        .font(.subheadline)
    }
}

#if NW_TOOLS_DEV_IMPORT
@MainActor
enum ShellExternalSimulation {
    private static var window: UIWindow?
    static func scheduleIfRequested() {
        let arguments = ProcessInfo.processInfo.arguments
        func delay(_ flag: String) -> Double? {
            guard let index = arguments.firstIndex(of: flag), index + 1 < arguments.count else { return nil }
            return Double(arguments[index + 1])
        }
        guard window == nil, let on = delay("--nw-external-sim") else { return }
        DispatchQueue.main.asyncAfter(deadline: .now() + on) { connect() }
        if let off = delay("--nw-external-sim-off") {
            DispatchQueue.main.asyncAfter(deadline: .now() + off) { disconnect() }
        }
    }
    private static func connect() {
        guard window == nil, let scene = UIApplication.shared.connectedScenes.first(where: { $0.session.role == .windowApplication }) as? UIWindowScene else { return }
        let bounds: CGRect
        if #available(iOS 26.0, *) { bounds = scene.effectiveGeometry.coordinateSpace.bounds } else { bounds = scene.coordinateSpace.bounds }
        let size = CGSize(width: 256, height: 144)
        let window = UIWindow(windowScene: scene)
        window.frame = CGRect(x: (bounds.width - size.width) / 2, y: bounds.height - size.height - 40, width: size.width, height: size.height)
        window.windowLevel = .alert + 1
        window.isUserInteractionEnabled = false
        window.layer.borderColor = UIColor(ShellTheme.gold).cgColor
        window.layer.borderWidth = 2
        let host = UIHostingController(rootView: ShellExternalDisplay())
        host.view.backgroundColor = .black
        window.rootViewController = host
        window.isHidden = false
        self.window = window
        ShellExternalScreen.shared.setConnected(true)
    }
    private static func disconnect() {
        ShellExternalScreen.shared.setConnected(false)
        window?.isHidden = true
        window = nil
    }
}
#endif
