// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import SwiftUI

enum ShellOptionalConsole: String, CaseIterable, Identifiable {
    case nx, x360, wiiu
    var id: String { rawValue }

    var title: String {
        switch self {
        case .nx: "Nintendo Switch"
        case .x360: "Xbox 360"
        case .wiiu: "Wii U"
        }
    }
    var symbol: String {
        switch self {
        case .nx: "rectangle.split.3x1"
        case .x360: "circle.circle"
        case .wiiu: "gamecontroller"
        }
    }
    var engine: String {
        switch self {
        case .nx: "NXCore"
        case .x360: "NWX360Core"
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
        return url.pathExtension.lowercased() == "xex" ? .x360 : nil
    }
}
