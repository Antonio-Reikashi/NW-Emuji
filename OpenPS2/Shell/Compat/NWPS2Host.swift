// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import UIKit

@MainActor @objc(NWOpenControlsController) final class NWOpenControlsController: NSObject {
    @objc static func studyTargetFilter() -> String { NWStudyTextFilter.current.rawValue }
    @objc static func allowsStudyTarget(_ text: String, filter: String) -> Bool {
        (NWStudyTextFilter(rawValue: filter) ?? .japaneseOnly).allowsTarget(text)
    }
    @objc static func viewport(_ size: CGSize, insets: UIEdgeInsets) -> CGRect {
        let state = ShellState.shared
        let controller = !state.editingPad && state.controllerConnected
        return ShellPadGeometry.frames(size: size, safe: insets, controller: controller,
                                       padHidden: !state.editingPad && !controller && !ShellConsoleOptions(console: .ps2).padVisible).picture
    }
}
