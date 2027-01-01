import SwiftUI

struct PlayMSXKeyboard:View {
    let finished:([String])->Void
    @State private var text=""
    @State private var commands:[String]=[]
    @ScaledMetric(relativeTo:.body) private var keyWidth:CGFloat=76
    private let special=["Return","Space","Escape","F1","F2","F3","F4","F5","Stop","Home","Insert","Delete","Left","Down","Up","Right"]
    var body:some View {
        NavigationStack {
            page.navigationTitle("Tastiera MSX").navigationBarTitleDisplayMode(.inline)
                .toolbar {
                    ToolbarItem(placement:.cancellationAction){Button("Annulla"){finished([])}}
                    ToolbarItem(placement:.confirmationAction){Button("Invia"){
                        let letters=text.uppercased().prefix(128).compactMap{character -> String? in
                            if character==" "{return "Space"};if character=="\n"{return "Return"}
                            return character.isASCII && (character.isLetter || character.isNumber) ? String(character):nil
                        }
                        finished(Array((letters+commands).prefix(256)))
                    }}
                }
        }.tint(accent)
    }
#if NW_EMUJI_RETRO
    private var page:some View {ShellForm { rows }}
    private var help:some View {ShellFootnote("Il testo e i tasti scelti vengono inviati quando torni al gioco. La partita resta in pausa mentre componi.")}
    private var accent:Color {ShellPage.accent}
#else
    private var page:some View {Form { rows }}
    private var help:some View {Text("Il testo e i tasti scelti vengono inviati quando torni al gioco. La partita resta in pausa mentre componi.")}
    private var accent:Color {.accentColor}
#endif
    @ViewBuilder private var rows:some View {
        Section {
            TextField("Lettere A–Z, numeri e spazi",text:$text).textInputAutocapitalization(.characters).autocorrectionDisabled()
        } header:{Text("Testo")} footer:{help}
        Section("Tasti") {
            LazyVGrid(columns:[GridItem(.adaptive(minimum:keyWidth))],spacing:10) {
                ForEach(special,id:\.self){key in Button{guard commands.count<128 else{return};commands.append(key)} label:{Text(verbatim:key).lineLimit(1).minimumScaleFactor(0.6).frame(maxWidth:.infinity,minHeight:28)}.buttonStyle(.bordered).tint(Color(red:0.62,green:0.74,blue:0.9)).frame(minHeight:44)}
            }
            if !commands.isEmpty {Text(commands.joined(separator:" · ")).font(.caption);Button("Cancella i tasti scelti"){commands=[]}}
        }
    }
}
