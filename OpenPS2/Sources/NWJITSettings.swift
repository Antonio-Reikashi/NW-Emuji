// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI

struct NWJITSettings:View {
    @State private var snapshot=NWJITStatusSnapshot() as? [String:Any] ?? [:]
    private let timer=Timer.publish(every:2,on:.main,in:.common).autoconnect()
    private func value(_ key:String)->Bool{(snapshot[key] as? NSNumber)?.boolValue ?? false}
    var body:some View {
        Form {
            Section("Stato") {
                LabeledContent("Variante di sviluppo",value:value("developmentBuild") ? "Disponibile":"Non inclusa")
                LabeledContent("Sessione di debug",value:value("debugAuthorization") ? "Abilitata":"Non attiva")
                LabeledContent("Memoria eseguibile PS2",value:value("jitMemoryReady") ? "Pronta":"Non preparata")
                Text("Il collegamento al debugger e la preparazione della memoria sono due passaggi distinti. Lo stato diventa Pronta solo dopo l’allocazione nativa del motore.")
                    .font(.footnote).foregroundStyle(.secondary)
            }
            Section("Attivazione dal Mac") {
                Text("Collega l’iPhone al Mac e apri lo strumento Attiva JIT del player. Lo strumento avvia una nuova sessione e prepara la memoria prima dell’esecuzione del gioco.")
                Text("Per questa prova il JIT riguarda il motore PS2. PSP conserva il suo interprete IR.")
                    .font(.footnote).foregroundStyle(.secondary)
                Text("Se la connessione non è disponibile puoi continuare a usare l’interprete. L’attivazione va verificata nuovamente dopo il riavvio dell’app.")
                    .font(.footnote).foregroundStyle(.secondary)
            }
        }.font(.custom("Georgia",size:16)).navigationTitle("Compilazione dinamica")
            .accessibilityIdentifier("nw.player.jit.settings")
            .onReceive(timer){_ in snapshot=NWJITStatusSnapshot() as? [String:Any] ?? [:]}
    }
}
