// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI

struct ShellWhatsNewView: View {
    private struct Topic: Identifiable {
        let title: String, text: String
        var id: String { title }
    }
    private struct Release: Identifiable {
        let version: String, when: String
        var topics: [Topic] = []
        var summary: String = ""
        var id: String { version }
    }

    private let releases: [Release] = [
        Release(version: "1.0.1", when: "gennaio 2027", topics: [
            Topic(title: "Dispositivi", text: "Emuji funziona anche su iPhone e iPad con iOS 18 e iPadOS 18."),
            Topic(title: "Console", text: "Arrivano la prima Xbox e quattro computer di casa: Commodore 64, Amiga, Amstrad CPC e ZX Spectrum, con stati salvati, Emuji-Upscale ed Emuji-FrameGen. I giochi Xbox si aprono in formato ISO, CHD, CSO e CCI. Commodore 64, Amiga e ZX Spectrum partono subito; per Amstrad CPC servono i file di sistema del tuo apparecchio, da aggiungere in Impostazioni › Computer."),
            Topic(title: "Prestazioni e fluidità", text: "PS Vita, Xbox 360, Wii U, GameCube, Wii e Nintendo DS: meno lavoro per processore e grafica in molti giochi. Xbox 360: meno scatti quando una scena appare per la prima volta."),
            Topic(title: "Immagine", text: "Console classiche: PS1, Nintendo DS e Nintendo 64 disegnano i modelli 3D fino a 4 volte la risoluzione originale. Emuji-Upscale arriva su tutte le console classiche, insieme a nuovi filtri ed effetti, tra cui il televisore a tubo. Le scelte si vedono subito in un'anteprima, si possono fare per un solo gioco e sono anche nel menu di pausa."),
            Topic(title: "Controlli", text: "PS1: levette analogiche e tasto ANALOG a schermo. Nintendo DS in orizzontale: comandi sovrapposti all'immagine, con opacità regolabile."),
            Topic(title: "Audio", text: "PS Vita: riverbero ed effetti sonori di molti giochi ora si sentono, e la musica continua dopo aver caricato uno stato."),
            Topic(title: "Salvataggi e stati", text: "Wii U e Xbox 360: tutti gli stati che vuoi per ogni gioco. Gli stati salvati da questa versione in poi restano utilizzabili anche dopo gli aggiornamenti dell'app."),
            Topic(title: "Libreria e importazione", text: "I dischi in formato ISO vengono riconosciuti dal contenuto e vanno da soli alla console giusta. Se un file è incompleto o danneggiato, l'app lo segnala."),
            Topic(title: "Traduzione e studio", text: "La traduzione dal vivo parte in modo più affidabile e la riga in giapponese appare subito. Se la pagina di studio non si apre, l'app spiega perché e puoi riprovare."),
            Topic(title: "Compatibilità e stabilità", text: "PS Vita: in alcuni giochi corretti puntini colorati, zone nere e parti dell'interfaccia mancanti. Wii U: funzionano i filmati di altri giochi. Nintendo DS: in alcuni giochi i personaggi 3D non scompaiono più. Risolte alcune chiusure improvvise, anche dopo aver caricato uno stato; se l'app si interrompe, al riavvio scegli tu se inviarci i dati tecnici."),
        ]),
        Release(version: "1.0.0", when: "dicembre 2026", topics: [
            Topic(title: "Console", text: "Wii U si gioca anche in orizzontale, con il secondo schermo affiancato o nascosto e l'opzione Solo TV; i campi di testo dei giochi aprono la tastiera. Nintendo 3DS e Wii U in orizzontale: comandi sovrapposti all'immagine, con opacità regolabile, su ogni iPhone e iPad."),
            Topic(title: "Prestazioni e fluidità", text: "Emuji-FrameGen rende fluido anche il movimento dei personaggi, con fotogrammi a intervalli regolari e meno aloni ai cambi di scena; il contatore degli FPS conta solo i fotogrammi del gioco. Ogni console prepara la grafica prima di iniziare, così le prime scene non mostrano più colori sbagliati. Xbox 360, Wii U, PS2 e PS Vita: meno lavoro per processore e grafica in molte scene; su PS Vita il movimento è più regolare."),
            Topic(title: "Audio", text: "Wii U: audio pulito, senza gracchiare. Nel menu di pausa, «Riconosci brano» ti dice quale musica sta suonando nel gioco."),
            Topic(title: "Salvataggi e stati", text: "Wii U e Xbox 360: «Salva stato» e «Carica stato» sono disponibili anche qui, con immagine, data e ora. Riprendi la partita dal punto esatto, anche dopo aver chiuso l'app."),
            Topic(title: "Libreria e importazione", text: "Ogni file importato viene controllato e assegnato alla console giusta; se non si può usare, l'app spiega perché. «Comprimi» e «Decomprimi» funzionano ora anche con i giochi Wii, Wii U e Xbox 360, e «Decomprimi» anche con quelli GameCube. Ogni gioco viene controllato prima di sostituire l'originale."),
            Topic(title: "Compatibilità e stabilità", text: "PSP: tornano ad avviarsi i giochi che restavano su schermo nero. Nuova opzione PSP «Memoria estesa (64 MB)» per i giochi e i trucchi che la usano. Chiudendo un gioco, comandi e immagine spariscono subito. Il menu di pausa resta in ordine quando ruoti il dispositivo. Wii U: si avviano anche alcuni giochi che si chiudevano dopo il titolo. PS Vita: volti e vestiti che apparivano neri in alcuni giochi ora sono corretti, ed è risolta una chiusura improvvisa. Xbox 360: in alcuni giochi le immagini con una forte tinta gialla hanno di nuovo i colori giusti. Il contatore degli FPS non segna più in rosso i giochi che girano regolarmente a 30."),
        ]),
        Release(version: "0.9.9", when: "dicembre 2026", topics: [
            Topic(title: "Console e Mac", text: "NW-Emuji funziona anche sui Mac con Apple silicon, in una finestra ridimensionabile, con tastiera o controller; i tasti della tastiera si assegnano per ogni console. Arriva Wii U. GameCube e Wii avviano anche i programmi homebrew, con nome e icona; PS1 apre i programmi EXE e Xbox 360 anche un singolo file XEX."),
            Topic(title: "Prestazioni e fluidità", text: "Xbox 360: meno lavoro per la grafica nelle scene più impegnative. PS Vita: meno lavoro per il processore. Lo schermo di gioco indica quando la grafica è in preparazione. PS2: molti giochi scaldano e consumano meno."),
            Topic(title: "Immagine", text: "Xbox 360: in alcuni giochi i testi a schermo che mancavano o apparivano rovinati ora si vedono correttamente, i lampi di immagini rovinate sono più rari ed Emuji-Upscale si regola anche dal menu di pausa. In verticale, durante il gioco, restano in vista ora, segnale e batteria di iOS."),
            Topic(title: "Controlli", text: "Una tastiera collegata a iPhone o iPad si usa come controller, con i tasti da assegnare per ogni console. Xbox 360: anche le pressioni più brevi dei tasti vengono registrate. Avanti veloce a 2×, 3×, 4×, 5× o a una velocità a scelta fino a 10×, uguale per i due pulsanti; ogni pulsante funziona tenendolo premuto o come interruttore. Ora si usa anche dalla tastiera e, su 3DS, GameCube, Wii e console classiche, dal menu di pausa. La vibrazione parte spenta ovunque: in Comandi scegli quanto vibrano i tasti a schermo e, su PS2, Xbox 360 e Wii U, la vibrazione dei giochi sul controller o sull'iPhone, con un tasto per provarla. Wii e WonderSwan: tutti i tasti si possono assegnare sulla tastiera. Nintendo 64: lo stick ora segue la direzione giusta in alto e in basso. Pulsanti turbo, da attivare in Comandi o nel menu di pausa: tieni premuto un pulsante per 2 secondi e si preme da solo a raffica, alla velocità che scegli, finché lo tieni o, se preferisci, finché non lo premi di nuovo. In Disponi i comandi ogni comando si può anche ingrandire o rimpicciolire. Avanti veloce anche su PS Vita, Xbox 360 e Wii U. Sullo schermo puoi scambiare di posto ✕ e ○, oppure A e B, per ogni console: utile nei giochi giapponesi."),
            Topic(title: "Salvataggi e stati", text: "Salvi tutti gli stati che vuoi per ogni gioco, in un elenco con i più recenti in alto: immagine, data, tempo di gioco e spazio occupato. I salvataggi esportati possono comprendere tutti gli stati, con la dimensione indicata prima, e le copertine scelte. Nel backup iCloud del dispositivo scegli se comprendere giochi, salvataggi e stati, solo salvataggi e stati, o niente. Accanto a ogni stato leggi se si può caricare e, se no, perché e che cosa fare."),
            Topic(title: "Compatibilità e stabilità", text: "PS Vita: risolta una chiusura improvvisa durante i caricamenti in alcuni giochi. Quando un gioco non parte, un messaggio chiaro spiega il motivo. Alcuni giochi PS2 riprendono in modo più affidabile da uno stato salvato. Nintendo 3DS: i giochi partono nella lingua scelta nelle opzioni, quando la prevedono. Caricare uno stato salvato su Nintendo 3DS non chiude più l'app in alcuni giochi. Gli stati 3DS restano utilizzabili anche dopo aver compresso il gioco."),
            Topic(title: "Libreria e spazio", text: "«Comprimi tutti», «Decomprimi tutti» ed «Elimina tutti» agiscono su tutti i giochi di una console in una volta sola. «Decomprimi» riporta al file originale i giochi compressi dall'app su PS2, PSP, PS Vita e 3DS. Anche le console classiche mostrano l'avanzamento della compressione, e le dimensioni dei giochi si aggiornano subito. PS Vita: i giochi installati ora si trovano nella cartella Games/PSV dell'app File, dove puoi anche aggiungerne altri. Copertine personali: scegli un'immagine da Foto o File per qualsiasi gioco e torna all'originale quando vuoi."),
        ]),
        Release(version: "0.9.8", when: "dicembre 2026", topics: [
            Topic(title: "Console", text: "Sull'App Store e sulla schermata Home l'app si chiama Emuji. Arriva Xbox 360, in anteprima; Nintendo 64 si aggiunge alle console classiche. La libreria ha un filtro per ogni console, anche prima del primo gioco."),
            Topic(title: "Prestazioni e fluidità", text: "Più giochi PS2 a piena velocità, e molti scaldano meno. I giochi Xbox 360 preparano la grafica prima di iniziare, così le scene scattano meno la prima volta."),
            Topic(title: "Immagine", text: "Terreni e superfici d'acqua che mancavano in alcuni giochi ora vengono visualizzati. Meno difetti grafici nei giochi 3D più impegnativi. Nuove opzioni d'immagine per le console classiche, tra cui un'immagine ingrandita più nitida."),
            Topic(title: "Controlli", text: "Controlli touch e immagine del gioco si adattano all'iPhone pieghevole, aperto o chiuso."),
            Topic(title: "Libreria e spazio", text: "I giochi delle console classiche possono restare compressi per risparmiare spazio, e i giochi su più dischi stanno in un solo file. Tutte le impostazioni sono anche in un file da leggere e modificare con l'app File; le modifiche valgono dal prossimo avvio. Giochi, salvataggi e impostazioni passano da un'altra copia dell'app sullo stesso dispositivo in un solo passaggio, senza bisogno di spazio in più."),
        ]),
        Release(version: "0.9.7", when: "ottobre 2026", topics: [
            Topic(title: "Console supportate", text: "PS2, PSP, PS Vita, Nintendo 3DS, GameCube e Wii in un'unica app, più le console classiche. BIOS Emuji: i giochi PS2 partono senza il BIOS della console. Firmware Emuji: i giochi PS Vita partono senza il firmware della console."),
            Topic(title: "Prestazioni e fluidità", text: "Più giochi a piena velocità su ogni console. La grafica viene preparata prima di iniziare, così le scene scattano meno la prima volta. Fotogrammi più regolari e protezione dal calore nelle sessioni lunghe."),
            Topic(title: "Immagine", text: "Emuji-Upscale: immagine nitida a tutto schermo con meno lavoro per il dispositivo. Emuji-FrameGen: movimento più fluido, da 30 a 60 FPS o da 15 a 30, con i testi sempre nitidi. Widescreen automatico (beta) per i giochi PS2. Ogni gioco compare con una breve dissolvenza."),
            Topic(title: "Audio", text: "Suono più pulito e filmati fluidi con l'audio a tempo."),
            Topic(title: "Salvataggi e stati", text: "Salva stato e Carica stato su ogni console: 10 slot per gioco con data, ora, immagine e nome, più un punto di ripresa. Salvataggi esportabili e importabili con un file ZIP."),
            Topic(title: "Libreria e importazione", text: "Libreria divisa per console, in stile Standard o Console. Copertine prese dai file dei giochi, raccolte e note. «Comprimi» libera spazio, mostra l'avanzamento e si può annullare."),
            Topic(title: "Controlli", text: "Controlli touch per ogni console, con skin, dimensioni e opacità regolabili; «Disponi i comandi» sposta ogni tasto. Controller Bluetooth con mappatura per console. Avanti veloce: tieni premuto il tasto accanto alla pausa per giocare fino a tre volte più veloce; lascialo e torni alla velocità normale."),
            Topic(title: "Traduzione e studio", text: "Traduzione dal vivo: il testo giapponese sullo schermo viene riconosciuto e tradotto sul dispositivo mentre giochi, con furigana. Studio con Nihon-go Wayfinder: metti in pausa e analizza il testo parola per parola."),
            Topic(title: "Diagnostica", text: "Dati diagnostici attivi di serie e disattivabili nelle impostazioni: soltanto dati tecnici, che restano sul dispositivo e partono solo se scegli di inviarli."),
            Topic(title: "Accessibilità e lingue", text: "Interfaccia in 9 lingue. Transizioni più brevi con Riduci movimento. Lo stile Console si usa anche con il controller."),
            Topic(title: "Stabilità", text: "Meno blocchi e chiusure improvvise su ogni console, anche nei giochi più impegnativi."),
        ]),
        Release(version: "0.9", when: "settembre 2026", summary: "Il nuovo nome NW-Emuji. Arrivano GameCube e Wii, PS Vita diventa una console completa e nasce il BIOS Emuji. Salvataggi esportabili, breve intro prima di ogni gioco, app gratuita con mance facoltative."),
        Release(version: "0.8", when: "settembre 2026", summary: "Arriva Nintendo 3DS, con risoluzione fino a 3×. Primi passi su PS Vita."),
        Release(version: "0.7", when: "settembre 2026", summary: "Una sola libreria per tutte le console. Nuovi controlli touch e simboli dei tasti, indicatore di FPS e batteria, mappatura dei controller e skin. Audio più pulito."),
        Release(version: "0.6", when: "settembre 2026", summary: "Grandi passi avanti nella velocità dei giochi PS2, con indicatore degli FPS."),
        Release(version: "0.5", when: "settembre 2026", summary: "Lo studio esce dall'immagine del gioco: barra a lato e pannello accanto alla schermata in pausa, con il testo riconosciuto evidenziato."),
        Release(version: "0.4", when: "agosto 2026", summary: "PS2 si aggiunge alla PSP nella stessa app. Controller fisici su ogni console e impostazioni complete per PSP e PS2, anche per singolo gioco."),
        Release(version: "0.3", when: "agosto 2026", summary: "Studio dei testi giapponesi nei giochi e funzioni facoltative da attivare."),
        Release(version: "0.2", when: "agosto 2026", summary: "Stili grafici per l'interfaccia."),
        Release(version: "0.1", when: "agosto 2026", summary: "La prima versione: i giochi PSP su iPhone, con lo studio del giapponese di Nihon-go Wayfinder."),
    ]

    var body: some View {
        ShellForm {
            Section {
                Text("Il lavoro su NW-Emuji è iniziato ad agosto 2026. Le versioni sono datate per mese.")
                    .font(.footnote).foregroundStyle(.secondary)
            }
            ForEach(releases) { release in
                Section {
                    if release.topics.isEmpty {
                        Text(LocalizedStringKey(release.summary)).font(.subheadline)
                    }
                    ForEach(release.topics) { topic in
                        VStack(alignment: .leading, spacing: 4) {
                            Text(LocalizedStringKey(topic.title)).font(.subheadline.weight(.semibold))
                            Text(LocalizedStringKey(topic.text)).font(.footnote).foregroundStyle(.secondary)
                        }
                        .padding(.vertical, 2)
                        .accessibilityElement(children: .combine)
                    }
                } header: {
                    Text(verbatim: "\(release.version) · \(L(release.when))")
                }
            }
        }
        .navigationTitle("Novità")
    }
}
