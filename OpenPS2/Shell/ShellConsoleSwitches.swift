// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI

enum ShellSwitchName {
#if NW_NOSWITCH
    static let console = "", short = "", core = "", framework = "", formats: [String] = [], alias = "", engineLabel = ""
#else
    static let console = "Nintendo Switch", short = "Switch", core = "NXEmuji-Core", framework = "NXCore", alias = "switch", engineLabel = "NX"
    static var formats: [String] { ["NUP", "ZNUP", "NRO", "NSO"] }
#endif
}

enum ShellOptionalConsole: String, CaseIterable, Identifiable {
    case nx, x360, xbox, wiiu
    var id: String { rawValue }

    var title: String {
        switch self {
        case .nx: ShellSwitchName.console
        case .x360: "Xbox 360"
        case .xbox: "Xbox"
        case .wiiu: "Wii U"
        }
    }
    var symbol: String {
        switch self {
        case .nx: "rectangle.split.3x1"
        case .x360: "circle.circle"
        case .xbox: "xmark.circle"
        case .wiiu: "gamecontroller"
        }
    }
    var engine: String {
        switch self {
        case .nx: ShellSwitchName.framework
        case .x360: "NWX360Core"
        case .xbox: "NWXboxCore"
        case .wiiu: "NWWiiUCore"
        }
    }

    var engineIncluded: Bool {
        guard let frameworks = Bundle.main.privateFrameworksURL else { return false }
        return FileManager.default.fileExists(atPath: frameworks.appendingPathComponent("\(engine).framework/\(engine)").path)
    }

    var isOn: Bool { engineIncluded }

    var offMessage: String { L("%@ non è ancora disponibile in questa versione di NW-Emuji.", title) }

    static func owner(of url: URL) -> ShellOptionalConsole? {
        if NWPlayerSystem.switchTypes.contains(url.pathExtension.lowercased()) { return .nx }
        if ShellWiiUHost.types.contains(url.pathExtension.lowercased()) { return .wiiu }
        if url.pathExtension.lowercased() == "xiso" { return .xbox }
        return url.pathExtension.lowercased() == "xex" ? .x360 : nil
    }
}
