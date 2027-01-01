// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

import Foundation

enum ShellSwitchCompress {
    static let minimumSaving = 0.03

    static func worthCompressing(_ source: URL, size: Int64) -> Bool {
        var estimate: UInt64 = 0
        guard size > 0, nxc_compress_estimate(source.path, &estimate) == Int32(NXC_PACK_OK) else { return true }
        return Double(estimate) <= Double(size) * (1 - minimumSaving)
    }

    static func carryOver(from source: URL, to destination: URL) {
        ShellSwitchPrefs.moveProfile(from: source.lastPathComponent, to: destination.lastPathComponent)
        let fm = FileManager.default
        let seed = URL(fileURLWithPath: source.path + ".shaders"), moved = URL(fileURLWithPath: destination.path + ".shaders")
        if fm.fileExists(atPath: seed.path), !fm.fileExists(atPath: moved.path) { try? fm.moveItem(at: seed, to: moved) }
    }
}
