// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation

enum ShellEngineMessage {
    @MainActor
    static func failure(_ console: ShellConsole, opening: String, reason: String?) -> String {
        guard let reason, !reason.isEmpty else { return opening }
        ShellDiagnostics.noteEngineFailure(console: console, reason: reason)
        guard let detail = plain(reason) else { return opening }
        return opening + " " + detail
    }

    static func plain(_ reason: String) -> String? {
        let text = reason.lowercased()
        func has(_ words: String...) -> Bool { words.contains { text.contains($0) } }
        if has("encrypt", "decrypt", "cifrat") { return L("Questa versione accetta soltanto software non cifrato.") }
        if has("firmware") {
            return L("Questo gioco usa un componente di sistema che l'app non supporta ancora.")
        }
        if has("no space", "not enough space", "storage is short", "disk full", "enospc") {
            return L("Non c'è abbastanza spazio libero. Libera spazio sul dispositivo e riprova.")
        }
        if has("out of memory", "not enough memory", "enomem", "allocation failed") {
            return L("La memoria non basta per questo gioco. Chiudi le altre app e riprova.")
        }
        if has("size does not match", "too short", "truncated", "hash mismatch", "corrupt", "checksum") {
            return L("Il file è incompleto o danneggiato: copialo di nuovo sul dispositivo.")
        }
        if has("not readable", "cannot open", "can't open", "could not open", "cannot read", "no such file", "permission denied") {
            return L("L'app non riesce ad aprire il file.")
        }
        if has("vulkan", "metal", "gpu", "graphics", "swapchain", "device lost", "shader") {
            return L("La grafica del gioco non si è avviata.")
        }
        if has("failed to load rom", "could not load this file", "not a valid", "invalid", "unsupported", "unknown format", "format version") {
            return L("Il file non contiene un gioco che questa versione sa avviare.")
        }
        return nil
    }
}
