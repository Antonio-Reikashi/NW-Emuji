// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI
import UIKit

struct ShellNotice: Equatable, Identifiable {
    let id = UUID()
    let text: String
}

extension ShellState {
    static let noticeSeconds: Double = 5
}

@MainActor
enum ShellNoticeWindow {
    private static var window: ShellNoticePassthroughWindow?
    static var noteFrame: CGRect = .zero

    static func attach() {
        guard window == nil else { return }
        let scenes = UIApplication.shared.connectedScenes.compactMap { $0 as? UIWindowScene }
        guard let scene = scenes.first(where: { $0.activationState == .foregroundActive }) ?? scenes.first else { return }
        let window = ShellNoticePassthroughWindow(windowScene: scene)
        window.windowLevel = .alert + 1
        let host = UIHostingController(rootView: ShellNoticeLayer())
        host.view.backgroundColor = .clear
        window.rootViewController = host
        window.isHidden = false
        self.window = window
    }
}

final class ShellNoticePassthroughWindow: UIWindow {
    override func hitTest(_ point: CGPoint, with event: UIEvent?) -> UIView? {
        guard ShellState.shared.notice != nil, ShellNoticeWindow.noteFrame.contains(point) else { return nil }
        return super.hitTest(point, with: event)
    }
}

struct ShellNoticeLayer: View {
    @State private var state = ShellState.shared
    @Environment(\.accessibilityReduceMotion) private var reduceMotion

    var body: some View {
        VStack {
            Spacer()
            if let notice = state.notice {
                Text(verbatim: notice.text)
                    .font(.subheadline.weight(.medium)).foregroundStyle(ShellTheme.ink)
                    .multilineTextAlignment(.center)
                    .padding(.horizontal, 18).padding(.vertical, 12)
                    .background(Capsule().fill(ShellTheme.panelHigh))
                    .overlay(Capsule().strokeBorder(ShellTheme.rim, lineWidth: 1))
                    .shadow(color: .black.opacity(0.35), radius: 12, y: 4)
                    .frame(maxWidth: 520)
                    .padding(.horizontal, 20).padding(.bottom, 18)
                    .background(GeometryReader { proxy in
                        Color.clear.onAppear { ShellNoticeWindow.noteFrame = proxy.frame(in: .global) }
                            .onChange(of: proxy.frame(in: .global)) { _, frame in ShellNoticeWindow.noteFrame = frame }
                    })
                    .contentShape(Capsule())
                    .onTapGesture { state.dismissNotice() }
                    .accessibilityAddTraits(.isButton)
                    .accessibilityHint(Text("Tocca per chiudere"))
                    .accessibilityIdentifier("nw.notice")
                    .transition(.opacity)
                    .id(notice.id)
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .animation(reduceMotion ? nil : .easeInOut(duration: 0.35), value: state.notice)
    }
}
