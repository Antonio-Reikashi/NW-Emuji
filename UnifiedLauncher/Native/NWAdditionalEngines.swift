// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation
import SwiftUI

enum NWAdditionalSystem:String,CaseIterable,Identifiable {
    case n3ds="3ds",psv
    var id:String{rawValue}
    var title:String{self == .n3ds ? "Nintendo 3DS":"PlayStation Vita"}
    var extensions:Set<String>{self == .n3ds ? ShellDiscProbe.n3dsGameTypes:["vpk"]}
    var folder:URL{self == .n3ds ? NWStorage.games(.n3ds):NWStorage.importFolder}
    var canLaunchNatively:Bool {
#if NW_EXPERIMENTAL_ENGINE_SLICES
        return self == .n3ds
#else
        return false
#endif
    }
    var runtimeNotice:String {
        self == .n3ds
          ? L("Il player 3DS sperimentale usa 3DSEmuji-Core senza JIT. Compatibilità e prestazioni dipendono dal gioco; le misure di questa build sono riportate durante la partita.")
          : L("L'interprete CPU di PSVEmuji-Core è compilato separatamente. Il caricamento dei pacchetti, il kernel e la GPU Vita non sono ancora collegati al launcher; l'interprete non supporta ancora tutte le istruzioni. Il pacchetto importato rimane nella libreria.")
    }
}
struct NWAdditionalGame:Identifiable {
    let system:NWAdditionalSystem
    let filename:String
    var id:String{"additional/"+system.rawValue+"/"+filename}
    var url:URL{system.folder.appendingPathComponent(filename)}
    var title:String{url.gameTitle}
}
enum NW3DSGraphicsPreferences {
    static let resolutionKey="nw.3ds.resolution-scale"
    static let scales=Array(1...8)
    static func validScale(_ value:Int)->Int{scales.contains(value) ? value:1}
    static var resolutionScale:Int{ShellUpscale.scale(.n3ds) ?? validScale(UserDefaults.standard.integer(forKey:resolutionKey))}
    static let topRightKey="nw.3ds.top-screen-right"
    static var topScreenRight:Bool{UserDefaults.standard.object(forKey:topRightKey) as? Bool ?? true}
    static let outputFilterKey="nw.3ds.output-filter",lcdColoursKey="nw.3ds.lcd-colours"
    static var outputFilter:Int{
        guard ShellUpscale.mode(.n3ds) == .off else{return 0}
        guard let stored=UserDefaults.standard.object(forKey:outputFilterKey) as? Int else{return 2}
        return min(3,max(0,stored))
    }
    static var lcdColours:Bool{ShellUpscale.mode(.n3ds) == .off && UserDefaults.standard.bool(forKey:lcdColoursKey)}
    static let frameInterpolationKey="nw.3ds.frame-interpolation"
    static var frameGenMode:Int{min(2,max(0,UserDefaults.standard.integer(forKey:frameInterpolationKey)))}
    static func label(_ scale:Int)->String{
        (scale==1 ? L("Originale (1×)"):"\(scale)×")+" · \(400*scale) × \(240*scale)"
    }
}
struct NW3DSGraphicsOptions:View {
    @AppStorage(NW3DSGraphicsPreferences.resolutionKey) private var scale=1
    @AppStorage(NW3DSGraphicsPreferences.topRightKey) private var topRight=true
    @AppStorage("nw.3ds.large-upper-screen") private var largeUpper=false
    @AppStorage("nw.3ds.fit-screen") private var fitScreen=true
    @AppStorage(NW3DSGraphicsPreferences.outputFilterKey) private var storedFilter:Int?
    @AppStorage("nw.3ds.emujiUpscale") private var upscaleMode=0
    private var upscaling:Bool{upscaleMode != 0}
    private var outputFilter:Binding<Int>{Binding(get:{_=storedFilter;return NW3DSGraphicsPreferences.outputFilter},set:{storedFilter=$0})}
    @AppStorage(NW3DSGraphicsPreferences.lcdColoursKey) private var lcdColours=false
    private var selection:Binding<Int>{Binding(get:{NW3DSGraphicsPreferences.validScale(scale)},set:{scale=NW3DSGraphicsPreferences.validScale($0)})}
    var body:some View {
        Section {
            ShellPicker("Risoluzione del gioco",selection:selection){
                ForEach(NW3DSGraphicsPreferences.scales,id:\.self){value in Text(NW3DSGraphicsPreferences.label(value)).tag(value)}
            }.accessibilityIdentifier("nw.3ds.resolution-scale")
        } header:{Text("Grafica")} footer:{
            ShellFootnote("Più il numero è alto, più l’immagine è nitida, ma il dispositivo lavora, scalda e consuma di più. 1× è l’immagine della console originale, 2× è due volte più larga e più alta. Se il gioco rallenta, abbassa il numero.")
        }
        Section {
            ShellPicker("Filtro schermo",selection:outputFilter){
                Text("Morbido").tag(0);Text("Pixel netti").tag(1);Text("Pixel netti, senza tremolio").tag(2);Text("Come lo schermo della console").tag(3)
            }.disabled(upscaling).accessibilityIdentifier("nw.3ds.output-filter")
            Toggle("Colori dello schermo originale",isOn:$lcdColours).disabled(upscaling).accessibilityIdentifier("nw.3ds.lcd-colours")
        } header:{Text("Filtro schermo")} footer:{
            ShellFootnote("Il filtro schermo decide se l’immagine appare più morbida o più netta, senza cambiare la velocità del gioco. Provali e tieni quello che ti piace di più. Quando Emuji-Upscale è attivo, il filtro non viene usato.","I colori dello schermo originale sono un’imitazione, non una copia esatta. Anche questi restano spenti mentre Emuji-Upscale è attivo.")
        }
        Section("Immagine e fluidità") {
            ShellUpscaleRows(console: .n3ds)
            ShellFrameGenRows(store: .n3ds())
        }
        Section {
            ShellPicker("Schermi in orizzontale",selection:$topRight){
                Text("Superiore a destra, inferiore a sinistra").tag(true)
                Text("Superiore a sinistra, inferiore a destra").tag(false)
            }.accessibilityIdentifier("nw.3ds.screen-order")
            Toggle("Schermo superiore più grande in orizzontale",isOn:$largeUpper).accessibilityIdentifier("nw.3ds.large-upper-screen")
            Toggle("Adatta allo schermo",isOn:$fitScreen).disabled(!largeUpper).accessibilityIdentifier("nw.3ds.fit-screen")
        } header:{Text("Disposizione degli schermi")} footer:{
            ShellFootnote("In verticale i due schermi sono uno sopra l'altro, come sulla console. Girando il telefono si affiancano nell'ordine scelto; il tocco segue sempre lo schermo inferiore. Con lo schermo superiore più grande, quello superiore usa tutta l'altezza disponibile e quello inferiore si rimpicciolisce al suo fianco (fino alla metà).",
                          "Adatta allo schermo: in orizzontale i due schermi occupano tutto lo spazio libero, sempre nelle proporzioni originali. Lo schermo superiore può diventare fino a quattro volte quello inferiore, che resta abbastanza grande da toccarlo.")
        }
    }
}
enum NW3DSSettings {
    static let volumeKey="nw.3ds.volume",rendererKey="nw.3ds.renderer",usernameKey="nw.3ds.username"
    static let monthKey="nw.3ds.birthday.month",dayKey="nw.3ds.birthday.day",optionPrefix="nw.3ds.option."
    static let optionDefaults:[String:String]=["citra_cpu_clock_percentage":"100","citra_is_new_3ds":"New 3DS","citra_region_value":"Auto",
        "citra_language_value":"Japanese","citra_audio_emulation":"hle","citra_use_disk_shader_cache":"enabled","citra_texture_filter":"none",
        "citra_texture_sampling":"GameControlled","citra_shaders_accurate_mul":"enabled","citra_custom_textures":"disabled",
        "citra_async_shader_compilation":"enabled","nw_prepare_shaders":"enabled"]
    static let pacingKey="nw.3ds.pacing"
    static var userDirectory:URL{NWStorage.n3dsEngine.appendingPathComponent("User",isDirectory:true)}
    static var shaderCache:URL{userDirectory.appendingPathComponent("Azahar/shaders",isDirectory:true)}
    static var engineOptionsAvailable:Bool{
#if NW_EXPERIMENTAL_ENGINE_SLICES
        NW3DSSession.engineOptionsAvailable()
#else
        false
#endif
    }
    static var coreActive:Bool{
#if NW_EXPERIMENTAL_ENGINE_SLICES
        NW3DSSession.coreActive()
#else
        false
#endif
    }
    static func consoleProfile()->(name:String,month:Int,day:Int)?{
#if NW_EXPERIMENTAL_ENGINE_SLICES
        guard let profile=NW3DSSession.systemProfile(inUserDirectory:userDirectory) else{return nil}
        return((profile["username"] as? String) ?? "",(profile["month"] as? NSNumber)?.intValue ?? 0,(profile["day"] as? NSNumber)?.intValue ?? 0)
#else
        return nil
#endif
    }
    static func restoreRecommended(){
        let defaults=UserDefaults.standard
        for key in [rendererKey,volumeKey,pacingKey,NW3DSGraphicsPreferences.resolutionKey,NW3DSGraphicsPreferences.outputFilterKey,NW3DSGraphicsPreferences.lcdColoursKey,NW3DSGraphicsPreferences.frameInterpolationKey]+optionDefaults.keys.map({optionPrefix+$0}){defaults.removeObject(forKey:key)}
    }
}

struct NW3DSOptionPicker:View {
    let key:String
    let title:LocalizedStringKey
    let choices:[(value:String,label:String)]
    var verbatim=false
    @AppStorage private var value:String
    init(_ key:String,_ title:LocalizedStringKey,_ choices:[(value:String,label:String)],verbatim:Bool=false){
        self.key=key;self.title=title;self.choices=choices;self.verbatim=verbatim
        _value=AppStorage(wrappedValue:NW3DSSettings.optionDefaults[key] ?? "",NW3DSSettings.optionPrefix+key)
    }
    var body:some View {
        ShellPicker(title,selection:Binding(get:{choices.contains{$0.value==value} ? value:(NW3DSSettings.optionDefaults[key] ?? value)},set:{value=$0})){
            ForEach(choices,id:\.value){choice in
                if verbatim{Text(verbatim:choice.label).tag(choice.value)}else{Text(LocalizedStringKey(choice.label)).tag(choice.value)}
            }
        }
    }
}

struct NW3DSSettingsSections:View {
    @AppStorage(NW3DSSettings.rendererKey) private var renderer="auto"
    @AppStorage(NW3DSSettings.volumeKey) private var volume=100.0
    @AppStorage(NW3DSSettings.usernameKey) private var username=""
    @AppStorage(NW3DSSettings.monthKey) private var month=0
    @AppStorage(NW3DSSettings.dayKey) private var day=0
    @AppStorage(NW3DSSettings.pacingKey) private var pacing="display"
    @State private var console:(name:String,month:Int,day:Int)?
    @State private var confirmRestore=false
    @State private var confirmCache=false
    @State private var cacheCleared=false
    private let engine=NW3DSSettings.engineOptionsAvailable
    private var graphicsExplanation:String {
        var lines=[L("Automatico usa la GPU (Vulkan su Metal), molto più veloce. Software serve solo per confrontare errori grafici. Vale dal prossimo avvio del gioco.")]
        if engine{lines.append(L("Preparare la grafica all'avvio compila prima di giocare gli effetti già visti in questo gioco. La compilazione asincrona evita i piccoli blocchi quando compare un effetto nuovo, ma quell'oggetto può apparire con un attimo di ritardo."))}
        return lines.joined(separator:"\n")
    }
    var body:some View {
        NW3DSGraphicsOptions()
        Section {
            ShellPicker("Renderer",selection:Binding(get:{renderer=="software" ? "software":"auto"},set:{renderer=$0})){
                Text("Automatico (GPU)").tag("auto");Text("Software (CPU, solo 1×)").tag("software")
            }
            if engine{
                NW3DSOptionPicker("citra_texture_filter","Filtro texture",[("none","Nessuno"),("Bicubic","Bicubico"),("ScaleForce","ScaleForce"),("MMPX","MMPX"),("xBRZ","xBRZ")])
                ShellCaption("I filtri delle texture funzionano solo con risoluzione interna 2× o superiore.")
                NW3DSOptionPicker("citra_texture_sampling","Campionamento texture",[("GameControlled","Come il gioco"),("NearestNeighbor","Pixel (più vicino)"),("Linear","Lineare")])
                NW3DSOptionPicker("citra_use_disk_shader_cache","Cache degli shader su disco",[("enabled","Attiva"),("disabled","Disattivata")])
                NW3DSOptionPicker("citra_custom_textures","Texture personalizzate",[("disabled","Disattivate"),("enabled","Attive")])
                NW3DSOptionPicker("nw_prepare_shaders","Prepara la grafica all'avvio",[("enabled","Attiva"),("disabled","Disattivata")])
                NW3DSOptionPicker("citra_async_shader_compilation","Compilazione shader asincrona",[("disabled","Disattivata"),("enabled","Attiva")])
            }
            ShellPicker("Ritmo dei fotogrammi",selection:$pacing){
                Text("Sincronizzato con lo schermo").tag("display");Text("Timer (precedente)").tag("timer")
            }
        } header:{Text("Motore grafico")} footer:{
            ShellFootnote(text:graphicsExplanation)
        }
        Section {
            ShellSliderRow("Volume del gioco",value:"\(Int(volume))%",position:$volume,in:0...100,step:5)
            if engine{
                NW3DSOptionPicker("citra_audio_emulation","Emulazione audio",[("hle","Veloce (HLE, consigliata)"),("lle","Precisa (LLE)"),("lle_multithread","Precisa su più core (LLE)")])
            }
        } header:{Text("Audio")} footer:{
            ShellFootnote((engine ? "Il volume vale subito. L'emulazione precisa corregge rari suoni sbagliati ma è molto più pesante; vale dal prossimo avvio.":"Il volume vale subito, anche a gioco avviato."))
        }
        Section {
            ShellFieldRow("Nome utente"){TextField(console?.name.isEmpty == false ? console!.name:"Emuji",text:$username)}
                .textInputAutocapitalization(.never).autocorrectionDisabled()
                .onChange(of:username){_,value in if value.count>10{username=String(value.prefix(10))}}
            ShellPicker("Compleanno: mese",selection:$month){
                Text("Come la console").tag(0)
                ForEach(1...12,id:\.self){m in Text(verbatim:Calendar.current.standaloneMonthSymbols[m-1].capitalized).tag(m)}
            }
            if month>0{
                ShellPicker("Compleanno: giorno",selection:$day){
                    Text("Come la console").tag(0)
                    ForEach(1...31,id:\.self){d in Text(verbatim:"\(d)").tag(d)}
                }
            }
            if engine{
                NW3DSOptionPicker("citra_language_value","Lingua della console",[("Japanese","日本語"),("English","English"),("French","Français"),("Spanish","Español"),
                    ("German","Deutsch"),("Italian","Italiano"),("Dutch","Nederlands"),("Portuguese","Português"),("Russian","Русский"),("Korean","한국어"),
                    ("Traditional Chinese","繁體中文"),("Simplified Chinese","简体中文")],verbatim:true)
                NW3DSOptionPicker("citra_region_value","Regione",[("Auto","Automatica"),("Japan","Giappone"),("USA","America del Nord"),("Europe","Europa"),
                    ("Australia","Australia"),("China","Cina"),("Korea","Corea"),("Taiwan","Taiwan")])
                NW3DSOptionPicker("citra_is_new_3ds","Modello",[("New 3DS","New Nintendo 3DS"),("Old 3DS","Nintendo 3DS")],verbatim:true)
            }
        } header:{Text("Sistema")} footer:{
            ShellFootnote("Nome (fino a 10 caratteri) e compleanno sono quelli che i giochi leggono dalla console; vuoto lascia quelli attuali. Valgono dal prossimo avvio di un gioco 3DS (la prima volta, dal secondo).")
        }
        Section {
            ShellNote(.caution,"Opzioni per giochi con problemi specifici: lasciale ai valori consigliati se il gioco funziona.")
            if engine{
                NW3DSOptionPicker("citra_cpu_clock_percentage","Frequenza CPU",["25","50","75","100","125","150","200","300","400"].map{($0,$0+"%")},verbatim:true)
                NW3DSOptionPicker("citra_shaders_accurate_mul","Moltiplicazione precisa negli shader",[("enabled","Attiva (consigliata)"),("disabled","Disattivata")])
            }
            Button("Cancella la cache degli shader",role:.destructive){confirmCache=true}.disabled(NW3DSSettings.coreActive)
            if cacheCleared{ShellNote(.ready,"Cache degli shader cancellata.")}
            Button("Ripristina valori consigliati",role:.destructive){confirmRestore=true}
        } header:{Text("Avanzate")} footer:{
            ShellFootnote((engine ? "Una frequenza CPU più bassa rinfresca il telefono ma rallenta i giochi; più alta toglie rallentamenti solo in alcuni giochi e scalda. Cancellare la cache degli shader causa scatti finché non si ricrea; serve se la grafica appare corrotta.":"Cancellare la cache degli shader causa scatti finché non si ricrea; serve se la grafica appare corrotta. Ripristina non tocca nome e compleanno."))
        }
        .onAppear{console=NW3DSSettings.consoleProfile()}
        .confirmationDialog("Cancella la cache degli shader",isPresented:$confirmCache,titleVisibility:.visible){
            Button("Cancella cache",role:.destructive){
                try? FileManager.default.removeItem(at:NW3DSSettings.shaderCache);cacheCleared=true
            }
            Button("Annulla",role:.cancel){}
        }
        .confirmationDialog("Ripristina valori consigliati",isPresented:$confirmRestore,titleVisibility:.visible){
            Button("Ripristina",role:.destructive){NW3DSSettings.restoreRecommended()}
            Button("Annulla",role:.cancel){}
        } message:{Text("Renderer, risoluzione, volume e opzioni del motore tornano ai valori consigliati. Nome e compleanno restano.")}
    }
}
struct NW3DSGraphicsSettings:View {
    let closed:()->Void
    var body:some View {
        NavigationStack {
            ShellForm{NW3DSGraphicsOptions()}.navigationTitle("Grafica 3DS").navigationBarTitleDisplayMode(.inline)
                .shellCloseButton(closed)
        }.interactiveDismissDisabled()
    }
}
enum NWAdditionalLibrary {
    static func games()->[NWAdditionalGame]{
        NWAdditionalSystem.allCases.flatMap{system -> [NWAdditionalGame] in
            guard let files=try? FileManager.default.contentsOfDirectory(at:system.folder,includingPropertiesForKeys:[.isRegularFileKey,.isSymbolicLinkKey],options:.skipsHiddenFiles) else{return []}
            return files.compactMap{url in
                guard system.extensions.contains(url.pathExtension.lowercased()),
                      let values=try? url.resourceValues(forKeys:[.isRegularFileKey,.isSymbolicLinkKey]),
                      values.isRegularFile==true,values.isSymbolicLink != true else{return nil}
                return NWAdditionalGame(system:system,filename:url.lastPathComponent)
            }
        }.sorted{$0.title.localizedStandardCompare($1.title) == .orderedAscending}
    }
}
