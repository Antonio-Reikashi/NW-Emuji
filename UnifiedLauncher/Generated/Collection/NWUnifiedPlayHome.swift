import SwiftUI
import UniformTypeIdentifiers

private struct PlaySelection:Identifiable {let game:NWUnifiedGame;var resume=true;var id:String{game.id}}
struct NWUnifiedPlayHome:View {
    @Bindable var library:NWUnifiedLibrary
    @Binding var tab:Int
    let playDisc:(NWPlayerGame)->Void
    let settingsPSP:()->Void
    let settingsPS2:()->Void
    let gameSettings:(NWPlayerGame)->Void
    @State private var chooseImport=false
    @State private var importDestination=NWUnifiedImport.retro
    @State private var pendingSettings:NWPlayerSystem?
    @State private var handledSimulatorGame=false
    @State private var additionalSelection:NWAdditionalGame?
    @State private var query=""
    @State private var filter="all"
    @State private var importing=false
    @State private var selection:PlaySelection?
    @State private var settings=false
    @State private var licenses=false
    @State private var web:URL?
    @State private var removing:NWUnifiedGame?
    @State private var renaming:NWUnifiedGame?
    @State private var name=""
    @State private var thumbnailsRevision=0
    @AppStorage(PlayAppearance.preferenceKey) private var appearanceRaw=PlayAppearance.system.rawValue
    @Environment(\.accessibilityReduceMotion) private var reduceMotion
    private var appearance:PlayAppearance{.resolve(appearanceRaw)}
    private var featured:NWUnifiedGame?{library.recent ?? library.games.first{$0.additional == nil || $0.additional?.system.canLaunchNatively == true}}
    private var visible:[NWUnifiedGame] {
        library.games.filter{game in
            (filter=="all" || filter=="favorites" && game.favorite || filter==game.system.rawValue) &&
            (query.isEmpty || game.title.localizedCaseInsensitiveContains(query))
        }.sorted{($0.lastPlayed ?? $0.added)>($1.lastPlayed ?? $1.added)}
    }
    var body:some View {
        GeometryReader {geo in
            let wide=geo.size.width>650
            VStack(spacing:0) {
                header.padding(.horizontal,wide ? 40 : 24).padding(.top,12).padding(.bottom,18)
                ScrollView {
                    Group {
                        if tab==0 {
                            VStack(alignment:.leading,spacing:28){
                                if wide {
                                    HStack(alignment:.top,spacing:28){hero.frame(maxWidth:.infinity);collection.frame(maxWidth:.infinity)}
                                }else{hero;collection}
                                studyCard
                                Text(LauncherIdentity.slogan).font(PlayTheme.editorial(14)).foregroundStyle(PlayTheme.secondary)
                                    .frame(maxWidth:.infinity).padding(.vertical,10)
                            }
                        }else if tab==1{consoles}
                        else{wayfinder}
                    }.frame(maxWidth:1100).padding(.horizontal,wide ? 40 : 24).padding(.bottom,24).frame(maxWidth:.infinity)
                }.scrollIndicators(.hidden).accessibilityIdentifier("play.content")
                navigation
            }.background{PlayBackground()}
        }.font(.custom("Georgia",size:16)).foregroundStyle(PlayTheme.ink).tint(PlayTheme.violet)
            .fileImporter(isPresented:$importing,allowedContentTypes:[.data],allowsMultipleSelection:true){result in
                switch result{case .success(let urls):Task{await library.importFiles(urls,destination:importDestination)};case .failure(let error):library.message=error.localizedDescription}
            }
            .onOpenURL{url in
                let ext=url.pathExtension.lowercased()
                if ["iso","cso","chd","pbp","elf","3ds","cci","cxi","app","3dsx","cia","vpk"].contains(ext){library.message="Scegli Aggiungi giochi e la console di destinazione, poi seleziona il file. 3DS e Vita sono ancora in sviluppo."}
                else{Task{await library.importFiles([url])}}
            }
            .fullScreenCover(item:$selection,onDismiss:{thumbnailsRevision+=1}){item in
                NWCollectionPlayer(game:item.game.retro!,rom:library.retro.romURL(item.game.retro!),saves:library.retro.saveFolder(item.game.retro!),resume:item.resume){selection=nil}
                    .ignoresSafeArea().interactiveDismissDisabled()
            }
#if NW_EXPERIMENTAL_ENGINE_SLICES
            .fullScreenCover(item:$additionalSelection){game in
                NW3DSPlayer(game:game){additionalSelection=nil}
                    .ignoresSafeArea().statusBarHidden(true).persistentSystemOverlays(.hidden).interactiveDismissDisabled()
            }
#endif
            .preferredColorScheme(appearance.colorScheme)
            .sheet(isPresented:$settings,onDismiss:{
                let destination=pendingSettings;pendingSettings=nil
                if destination == .psp{settingsPSP()}else if destination == .ps2{settingsPS2()}
            }){NWUnifiedSettings(openPSP:{pendingSettings = .psp;settings=false},openPS2:{pendingSettings = .ps2;settings=false}).preferredColorScheme(appearance.colorScheme)}
            .confirmationDialog("Aggiungi giochi",isPresented:$chooseImport,titleVisibility:.visible){
                ForEach(NWUnifiedImport.allCases){destination in Button(destination.title){importDestination=destination;importing=true}}
            }message:{Text("Scegli la console di destinazione. Puoi selezionare anche archivi compressi.")}
            .onAppear{recordPresentationAndHandleSimulatorGame()}
            .onChange(of:appearanceRaw,initial:true){_,_ in NWUnifiedAppearance.apply(appearance)}
            .sheet(isPresented:$licenses){PlayLicenses()}
            .sheet(item:Binding(get:{web.map{WebDestination(url:$0)}},set:{web=$0?.url})){NWUnifiedWebView(url:$0.url)}
            .alert("La tua libreria",isPresented:Binding(get:{library.message != nil},set:{if !$0{library.message=nil}})){
                Button("Va bene"){library.message=nil}
            }message:{Text(library.message ?? "")}
            .alert("Rinomina gioco",isPresented:Binding(get:{renaming != nil},set:{if !$0{renaming=nil}})){
                TextField("Titolo",text:$name)
                Button("Salva"){if let game=renaming{library.rename(game.id,to:name)};renaming=nil}
                Button("Annulla",role:.cancel){renaming=nil}
            }
            .confirmationDialog("Rimuovere \(removing?.title ?? "") dalla libreria?",isPresented:Binding(get:{removing != nil},set:{if !$0{removing=nil}}),titleVisibility:.visible){
                Button("Rimuovi gioco",role:.destructive){if let game=removing{library.remove(game.id)};removing=nil}
            }message:{Text("I salvataggi rimangono sul dispositivo e saranno ritrovati se importi la stessa cartuccia.")}
            .overlay{if library.loading{
                ZStack{PlayTheme.paper.opacity(0.86).ignoresSafeArea()
                    VStack(spacing:16){
                        Group{if importDestination == .retro{ProgressView(value:library.importProgress)}else{ProgressView()}}.tint(PlayTheme.violet)
                        Text("Aggiungo alla libreria…").font(PlayTheme.editorial(21))
                        Text(library.importStatus).font(.footnote).lineLimit(2)
                        Button("Interrompi dopo questo file"){library.cancelImport()}.font(.footnote)
                    }.padding(28).frame(maxWidth:330).background(.regularMaterial,in:RoundedRectangle(cornerRadius:24))
                }
            }}
    }
    private var header:some View {
        HStack(spacing:12){
            Image("LauncherMark").resizable().scaledToFit().frame(width:46,height:46).clipShape(RoundedRectangle(cornerRadius:11))
            VStack(alignment:.leading,spacing:4){
                Text("Nihon-go").font(PlayTheme.editorial(21)).lineLimit(1).minimumScaleFactor(0.7)
                Text("GAMES WAYFINDER").playEyebrow()
            }
            Spacer(minLength:8)
            Menu {
                Picker("Aspetto",selection:$appearanceRaw){
                    ForEach(PlayAppearance.allCases){item in Label(item.title,systemImage:item.symbol).tag(item.rawValue)}
                }
            }label:{Image(systemName:appearance.symbol).font(.system(size:18)).frame(width:40,height:44).background(PlayTheme.surface.opacity(0.8),in:Circle())}
                .accessibilityLabel("Aspetto del launcher").accessibilityValue(appearance.title).accessibilityIdentifier("play.appearance.menu")
            Button{settings=true}label:{NWAppIcon(name:"options-outline",size:23).frame(width:44,height:44).background(PlayTheme.surface.opacity(0.8),in:Circle())}
                .accessibilityLabel("Impostazioni Wayfinder").accessibilityIdentifier("play.settings")
        }
    }
    private var hero:some View {
        VStack(alignment:.leading,spacing:0){
            ZStack(alignment:.bottomLeading){
                WordGarden()
                LinearGradient(colors:[Color(red:0.12,green:0.09,blue:0.22).opacity(0.52),.clear],startPoint:.leading,endPoint:.trailing)
                LinearGradient(colors:[.clear,Color(red:0.10,green:0.07,blue:0.18).opacity(0.62)],startPoint:.center,endPoint:.bottom)
                VStack(alignment:.leading,spacing:10){
                    HStack(spacing:12){
                        NWLogo(size:56).shadow(color:Color.white.opacity(0.5),radius:12)
                        VStack(alignment:.leading,spacing:3){
                            Text("Nihon-go").font(PlayTheme.editorial(27))
                            Text("Games Wayfinder").font(PlayTheme.editorial(20))
                        }.shadow(color:Color(red:0.13,green:0.07,blue:0.23).opacity(0.9),radius:9)
                    }.padding(.vertical,5)
                        .background{Ellipse().fill(Color(red:0.18,green:0.10,blue:0.30).opacity(0.55)).blur(radius:22).padding(-15)}
                    Text(LauncherIdentity.slogan).font(.system(size:11)).foregroundStyle(.white.opacity(0.94))
                        .shadow(color:.black.opacity(0.75),radius:7)
                }.foregroundStyle(.white).padding(23).frame(maxWidth:.infinity,alignment:.leading)
            }.frame(height:featured == nil ? 260 : 220).accessibilityIdentifier("play.hero")
            VStack(alignment:.leading,spacing:14){
                if let recent=featured {
                    Text(recent.lastPlayed == nil ? "UN'AVVENTURA TI ASPETTA" : "IL VIAGGIO CONTINUA").playEyebrow()
                    Text(recent.title).font(PlayTheme.editorial(26)).tracking(-0.6).lineLimit(2)
                    Button{launch(recent)}label:{Label(recent.lastPlayed == nil ? "Gioca e scopri" : "Riprendi a esplorare",systemImage:"play.fill")}.buttonStyle(PlayPrimaryButton()).accessibilityIdentifier("play.resume")
                }else{
                    Text("Porta i tuoi giochi. Fermati su una parola.\nLascia che il giapponese ti sorprenda.")
                        .font(.system(size:13)).lineSpacing(4).foregroundStyle(PlayTheme.secondary)
                    Button{chooseImport=true}label:{Label("Aggiungi il primo gioco",systemImage:"plus")}.buttonStyle(PlayPrimaryButton()).accessibilityIdentifier("play.import.hero")
                }
            }.padding(22).frame(maxWidth:.infinity,alignment:.leading)
        }.background(PlayTheme.surface.opacity(0.94),in:RoundedRectangle(cornerRadius:29))
            .clipShape(RoundedRectangle(cornerRadius:29))
            .overlay(RoundedRectangle(cornerRadius:29).strokeBorder(PlayTheme.edge.opacity(0.8)))
            .shadow(color:PlayTheme.violet.opacity(0.07),radius:22,x:0,y:10)
    }
    private var collection:some View {
        VStack(alignment:.leading,spacing:18){
            HStack(alignment:.firstTextBaseline){
                Text("La tua libreria").font(PlayTheme.editorial(25))
                Text(String(format:"%02d",library.games.count)).font(.system(size:11,weight:.medium,design:.monospaced)).foregroundStyle(PlayTheme.secondary)
                Spacer()
                Button{library.refresh()}label:{Image(systemName:"arrow.clockwise").frame(width:32,height:36)}.accessibilityLabel("Aggiorna libreria").accessibilityIdentifier("nw.player.refresh")
                Menu{Button("Tutti"){filter="all"};ForEach(NWUnifiedConsole.allCases){system in Button(system.short){filter=system.rawValue}}}label:{Image(systemName:"line.3.horizontal.decrease").frame(width:32,height:36)}.accessibilityLabel("Console").accessibilityIdentifier("nw.player.console-filter")
                Button{chooseImport=true}label:{Image(systemName:"plus").font(.system(size:16,weight:.medium)).frame(width:36,height:36).background(PlayTheme.lilac.opacity(0.65),in:Circle())}
                    .accessibilityLabel("Importa giochi da File").accessibilityIdentifier("play.import")
            }
            HStack(spacing:9){
                Image(systemName:"magnifyingglass").font(.system(size:14)).foregroundStyle(PlayTheme.secondary)
                TextField("Cerca un'avventura",text:$query).font(.system(size:13)).textInputAutocapitalization(.never).autocorrectionDisabled().accessibilityIdentifier("play.search")
                if !query.isEmpty{Button{query=""}label:{Image(systemName:"xmark.circle.fill")}.accessibilityLabel("Cancella ricerca")}
            }.padding(14).background(PlayTheme.surface.opacity(0.88),in:RoundedRectangle(cornerRadius:15))
            ScrollView(.horizontal){
                HStack(spacing:7){
                    chip("Tutti",id:"all");chip("Preferiti",id:"favorites")
                    ForEach(NWUnifiedConsole.allCases){system in chip(system.short,id:system.rawValue)}
                }
            }.scrollIndicators(.hidden)
            if visible.isEmpty {
                VStack(alignment:.leading,spacing:14){
                    HStack{
                        NWAppIcon(name:"game-controller-outline",size:29).foregroundStyle(PlayTheme.violet)
                        Spacer();Text("01 / FIRST CHAPTER").playEyebrow()
                    }
                    Text(library.games.isEmpty ? "C'è spazio per\nla prossima scoperta." : "Nessuna avventura trovata.")
                        .font(PlayTheme.editorial(24)).lineSpacing(1)
                    Text(library.games.isEmpty ? "Importa i tuoi giochi retro, PSP e PS2 da File, iCloud Drive o da un disco collegato. Puoi scegliere anche archivi compressi." : "Cambia filtro oppure prova un altro titolo.")
                        .font(.system(size:12)).lineSpacing(4).foregroundStyle(PlayTheme.secondary)
                    if library.games.isEmpty {
                        Button{Task{if let game=await library.demo(){launch(game)}}}label:{HStack{Text("Prova il giardino delle parole");Spacer();Image(systemName:"arrow.up.right")}.font(.system(size:12,weight:.semibold))}
                            .padding(.top,8).accessibilityIdentifier("play.demo")
                        Text("Una piccola demo originale, già inclusa.").font(.system(size:10)).foregroundStyle(PlayTheme.secondary)
                    }
                }.frame(maxWidth:.infinity,alignment:.leading).playSurface().accessibilityIdentifier("play.empty")
            }else{
                LazyVGrid(columns:[GridItem(.adaptive(minimum:145),spacing:14)],alignment:.leading,spacing:20){
                    ForEach(visible){game in gameCard(game)}
                }.id(thumbnailsRevision)
            }
        }
    }
    private func chip(_ label:String,id:String)->some View {
        Button{withAnimation(reduceMotion ? nil : .easeInOut(duration:0.18)){filter=id}}label:{
            Text(label).font(.system(size:11,weight:.semibold)).padding(.horizontal,15).frame(height:35)
                .foregroundStyle(filter==id ? PlayTheme.buttonInk : PlayTheme.secondary)
                .background(filter==id ? PlayTheme.buttonFill : PlayTheme.surface.opacity(0.8),in:Capsule())
        }.buttonStyle(.plain).accessibilityIdentifier("play.filter."+id).accessibilityAddTraits(filter==id ? .isSelected : [])
    }
    private func gameCard(_ game:NWUnifiedGame)->some View {
        VStack(alignment:.leading,spacing:9){
            Button{launch(game)}label:{
                ZStack(alignment:.bottomLeading){
                    if let image=UIImage(contentsOfFile:library.thumbnailURL(game).path){
                        PlayTheme.imageWell
                        Image(uiImage:image).interpolation(.none).resizable().scaledToFit().padding(12)
                    }else if game.isDemo{WordGarden()}else{CartridgeArt(system:game.system)}
                    Text(game.system.short).font(.system(size:9,weight:.bold)).padding(.horizontal,9).padding(.vertical,5)
                        .background(.ultraThinMaterial,in:Capsule()).padding(10)
                }.frame(height:145).clipShape(RoundedRectangle(cornerRadius:20))
            }.buttonStyle(.plain).accessibilityLabel(((game.additional == nil || game.additional?.system.canLaunchNatively == true) ? "Gioca a ":"Stato integrazione: ")+game.title).accessibilityIdentifier(game.disc != nil ? "nw.player.game."+game.id:"nw.collection.game."+game.id)
            HStack(alignment:.top,spacing:4){
                Text(game.title).font(PlayTheme.editorial(16)).lineLimit(2)
                Spacer(minLength:0)
                Button{library.favorite(game.id)}label:{Image(systemName:game.favorite ? "heart.fill" : "heart").font(.system(size:13)).frame(width:28,height:28)}
                    .accessibilityLabel((game.favorite ? "Rimuovi dai preferiti: " : "Aggiungi ai preferiti: ")+game.title)
            }
            Text(game.isDemo ? "DEMO ORIGINALE" : game.system.title.uppercased()+(game.additional?.system.canLaunchNatively == true ? " · SPERIMENTALE":game.additional != nil ? " · IN SVILUPPO":game.system.experimental ? " · BETA":"")).font(.system(size:9,weight:.medium)).tracking(0.8).foregroundStyle(PlayTheme.secondary)
        }.contextMenu{
            if let disc=game.disc,disc.system == .ps2{Button("Impostazioni del gioco",systemImage:"slider.horizontal.3"){gameSettings(disc)}}
            Button((game.additional == nil || game.additional?.system.canLaunchNatively == true) ? "Gioca":"Stato integrazione",systemImage:(game.additional == nil || game.additional?.system.canLaunchNatively == true) ? "play":"info.circle"){launch(game)}
            if game.additional == nil || game.additional?.system.canLaunchNatively == true{Button("Avvia dall'inizio",systemImage:"arrow.counterclockwise"){launch(game,resume:false)}}
            if !library.alternativeSystems(for:game).isEmpty {
                Menu("Modello console",systemImage:"gamecontroller") {
                    ForEach(library.alternativeSystems(for:game)){system in
                        Button(system.title+(system == game.system ? " ✓":"")){library.changeSystem(game,to:system)}
                    }
                }
            }
            Button("Rinomina",systemImage:"pencil"){name=game.title;renaming=game}
            Button(game.favorite ? "Rimuovi dai preferiti" : "Aggiungi ai preferiti",systemImage:"heart"){library.favorite(game.id)}
            Button("Rimuovi dalla libreria",systemImage:"trash",role:.destructive){removing=game}
        }
    }
    private var studyCard:some View {
        Button{settings=true}label:{
            HStack(alignment:.center,spacing:16){
                NWLogo(size:48)
                VStack(alignment:.leading,spacing:6){
                    Text("Una pausa che ti porta lontano.").font(PlayTheme.editorial(18))
                    Text("Tocca Wayfinder nel gioco: leggi, scopri, ricorda.").font(.system(size:11)).foregroundStyle(PlayTheme.secondary).lineSpacing(3)
                }
                Spacer(minLength:0);Image(systemName:"arrow.up.right").font(.system(size:13))
            }.playSurface()
        }.buttonStyle(.plain)
    }
    private var consoles:some View {
        VStack(alignment:.leading,spacing:22){
            Text("Piccole console.\nGrandi avventure.").font(PlayTheme.editorial(36)).tracking(-1)
            Text("\(NWUnifiedConsole.allCases.filter{$0.additional == nil}.count) sistemi disponibili. 3DS e Vita sono in sviluppo.")
                .font(.subheadline).foregroundStyle(PlayTheme.secondary).lineSpacing(4)
            ForEach(NWUnifiedConsole.allCases){system in
                HStack(spacing:18){
                    CartridgeArt(system:system).frame(width:92,height:104).clipShape(RoundedRectangle(cornerRadius:18))
                    VStack(alignment:.leading,spacing:9){
                        Text(system.title).font(PlayTheme.editorial(23));if let extra=system.additional{Text(extra.canLaunchNatively ? "Player sperimentale · senza JIT":"In sviluppo · importazione disponibile, esecuzione non ancora collegata").font(.caption).foregroundStyle(PlayTheme.secondary)}
                        Text(system == .gb ? "Le storie che stanno in una tasca." : system == .gbc ? "Un po' di colore, infinite parole." : "Un'avventura più grande, parola dopo parola.").font(.system(size:12)).foregroundStyle(PlayTheme.secondary)
                        Text(".\(system.romExtension) · \(library.games.filter{$0.system==system}.count) giochi").font(.system(size:11,weight:.medium))
                    };Spacer(minLength:0)
                }.playSurface()
            }
            VStack(alignment:.leading,spacing:12){
                Text("I giardini delle parole").font(PlayTheme.editorial(25))
                Button{Task{if let game=await library.demo(system:.gba){launch(game)}}}label:{Label("Prova il giardino in Advance",systemImage:"play.circle")}.buttonStyle(PlayPrimaryButton(quiet:true)).accessibilityIdentifier("play.demo.gba")
                ForEach([NWUnifiedConsole.gb,.nes,.sms,.gg]){system in
                    Button{Task{if let game=await library.demo(system:system){launch(game)}}}label:{Label("Prova il giardino · \(system.title)",systemImage:"play.circle")}.buttonStyle(PlayPrimaryButton(quiet:true)).accessibilityIdentifier("play.demo."+system.rawValue)
                }
            }
            Button{chooseImport=true}label:{Label("Importa da File",systemImage:"folder.badge.plus")}.buttonStyle(PlayPrimaryButton())
            Text("NES / Famicom: cartucce con mapper supportato, senza FDS. Master System e Game Gear: avvio diretto senza BIOS; controller a due pulsanti.").font(.custom("Georgia",size:13)).foregroundStyle(PlayTheme.secondary)
            Text("Importa cartucce GB, GBA, SNES, NES, Sega, PC Engine, WonderSwan, MSX, Atari e DS, anche da ZIP, 7z, RAR, tar, gzip, bzip2 e xz. Gli archivi vengono aperti sul dispositivo; i duplicati sono riconosciuti anche se compressi in modo diverso.")
                .font(.footnote).foregroundStyle(PlayTheme.secondary).lineSpacing(4)
            Button{licenses=true}label:{Label("Motore e attribuzioni",systemImage:"info.circle")}.font(.footnote)
        }
    }
    private var wayfinder:some View {
        VStack(alignment:.leading,spacing:24){
            HStack(spacing:16){NWLogo(size:70);VStack(alignment:.leading,spacing:8){Text("Il tuo Wayfinder.").font(PlayTheme.editorial(31));Text(LauncherIdentity.slogan).font(.system(size:12)).foregroundStyle(PlayTheme.secondary)}}
            VStack(alignment:.leading,spacing:18){
                Button("Account Wayfinder"){web=NWUnifiedWebURL("/account")}
                Divider()
                Text("Ogni parola è un punto di partenza.").font(PlayTheme.editorial(25))
                Text("Ritrova dizionario, prontuario e le frasi che hai incontrato nei tuoi giochi.").font(.subheadline).foregroundStyle(PlayTheme.secondary).lineSpacing(4)
            }.playSurface()
            wayfinderRow("Dizionario","Una parola, tutte le sue sfumature.",icon:"search-outline"){web=NWUnifiedWebURL()}
            wayfinderRow("Prontuario","Dai forma a quello che leggi.",icon:"git-branch-outline"){web=NWUnifiedWebURL("/grammar/rules")}
            wayfinderRow("Studio nel gioco","Logo, riconoscimento e animazioni.",icon:"options-outline"){settings=true}
            wayfinderRow("Licenze e attribuzioni","Le fondamenta del nostro viaggio.",icon:"information-circle-outline"){licenses=true}
        }
    }
    private func wayfinderRow(_ title:String,_ subtitle:String,icon:String,action:@escaping ()->Void)->some View {
        Button(action:action){HStack(spacing:15){NWAppIcon(name:icon,size:26).foregroundStyle(PlayTheme.violet);VStack(alignment:.leading,spacing:5){Text(title).font(PlayTheme.editorial(20));Text(subtitle).font(.system(size:11)).foregroundStyle(PlayTheme.secondary)};Spacer();Image(systemName:"chevron.right").font(.system(size:12))}.playSurface()}.buttonStyle(.plain)
    }
    private var navigation:some View {
        HStack(spacing:4){
            nav("Libreria",icon:"grid-outline",index:0)
            nav("Console",icon:"game-controller-outline",index:1)
            nav("Wayfinder",icon:"compass-outline",index:2)
        }.padding(.horizontal,24).padding(.top,12).padding(.bottom,9)
            .background(.regularMaterial).overlay(alignment:.top){Rectangle().fill(PlayTheme.violet.opacity(0.08)).frame(height:1)}
    }
    private func nav(_ label:String,icon:String,index:Int)->some View {
        Button{tab=index}label:{
            VStack(spacing:5){NWAppIcon(name:icon,size:22);Text(label).font(.system(size:10,weight:.medium))}
                .frame(maxWidth:.infinity).frame(height:48).foregroundStyle(tab==index ? PlayTheme.violet : PlayTheme.secondary.opacity(0.75))
                .background(tab==index ? PlayTheme.lilac.opacity(0.4) : .clear,in:RoundedRectangle(cornerRadius:17))
        }.buttonStyle(.plain).accessibilityIdentifier("play.tab.\(index)").accessibilityAddTraits(tab==index ? .isSelected : [])
    }
    private func recordPresentationAndHandleSimulatorGame(){
        NWUnifiedAppearance.apply(appearance)
#if NW_EXPERIMENTAL_ENGINE_SLICES
        let launchArguments=ProcessInfo.processInfo.arguments
        if !handledSimulatorGame,let i=launchArguments.firstIndex(of:"--nw-3ds-import"),i+1<launchArguments.count{
            handledSimulatorGame=true
            let name=launchArguments[i+1]
            if name == (name as NSString).lastPathComponent,!name.contains(".."){
                let source=FileManager.default.urls(for:.documentDirectory,in:.userDomainMask)[0].appendingPathComponent(name)
                Task{
                    await library.importFiles([source],destination:.n3ds)
                    if let j=launchArguments.firstIndex(of:"--nw-3ds-game"),j+1<launchArguments.count,
                       let game=library.games.first(where:{$0.additional?.filename==launchArguments[j+1] && $0.additional?.system == .n3ds}){
                        library.message=nil;launch(game,resume:false)
                    }
                }
            }else{library.message="Il nome del file da importare non è valido."}
        }
        if !handledSimulatorGame,let i=launchArguments.firstIndex(of:"--nw-3ds-game"),i+1<launchArguments.count{
            handledSimulatorGame=true
            if let game=library.games.first(where:{$0.additional?.filename==launchArguments[i+1] && $0.additional?.system == .n3ds}){launch(game,resume:false)}
            else{library.message="Il gioco 3DS richiesto non è presente nella libreria."}
        }
#endif
#if targetEnvironment(simulator)
        let path=FileManager.default.urls(for:.documentDirectory,in:.userDomainMask)[0].appendingPathComponent("NWUnifiedLauncherUI.json")
        let payload:[String:Any]=["schema":2,"retroSystems":GameSystem.allCases.map(\.rawValue),"allSystems":NWUnifiedConsole.allCases.map(\.rawValue),"collectionShelfVisible":true,"frontend":"Collection PlayHome","games":library.games.count,"retroGames":library.retro.games.count]
        if let data=try? JSONSerialization.data(withJSONObject:payload,options:.sortedKeys){try? data.write(to:path,options:.atomic)}
        let arguments=ProcessInfo.processInfo.arguments
        if !handledSimulatorGame,arguments.contains("--nw-additional-import-smoke"){
            handledSimulatorGame=true;Task{await NWAdditionalSmoke.run(library)}
        }
        if !handledSimulatorGame,let i=arguments.firstIndex(of:"--nw-unified-smoke-game"),i+1<arguments.count,let game=library.games.first(where:{$0.id==arguments[i+1]}){
            handledSimulatorGame=true;launch(game,resume:arguments.contains("--nw-unified-smoke-resume"))
        }
#endif
    }
    private func launch(_ game:NWUnifiedGame,resume:Bool=true) {
        do{
            guard AppState.shared.runningGameName==nil,!AppState.shared.vmShutdownPending else{library.message="Termina prima la sessione in corso.";return}
            if let additional=game.additional{
#if NW_EXPERIMENTAL_ENGINE_SLICES
                if additional.system == .n3ds{try library.markPlayed(game.id);additionalSelection=additional;return}
#endif
                library.message=additional.system.runtimeNotice;return
            }
            try library.markPlayed(game.id)
            if let disc=game.disc{playDisc(disc)}else{selection=PlaySelection(game:game,resume:resume)}
        }
        catch{library.message=error.localizedDescription}
    }
}
private struct WebDestination:Identifiable{let url:URL;var id:String{url.absoluteString}}

struct PlayLicenses:View {
    @Environment(\.dismiss) var dismiss
    var body:some View {
        NavigationStack {
            List {
                Section("Game Boy / Game Boy Color"){
                    Text("SameBoy · Core MIT / Expat").font(.headline)
                    Text("Il launcher usa soltanto il core e le BootROM libere di SameBoy. L'interfaccia iOS di SameBoy non è inclusa.")
                    Text("Revisione ea667ad79aa28409f034b1fd6da7304e1844750d").font(.caption.monospaced()).textSelection(.enabled)
                    Text("Il permesso scritto per i marketplace riguarda i file della directory iOS di SameBoy, che non distribuiamo. Non è una condizione aggiuntiva del core MIT / Expat utilizzato qui.").font(.footnote).foregroundStyle(.secondary)
                    DisclosureGroup("Testo originale completo del repository") {
                        Text("Il testo comprende anche condizioni per componenti esclusi da questo launcher.").font(.footnote).foregroundStyle(.secondary)
                        license("SameBoy-LICENSE")
                    }
                }
                Section("Game Boy Advance"){
                    Text("SkyEmu · Core MIT").font(.headline)
                    Text("Solo il motore GBA, senza interfaccia o servizi di rete upstream. Firmware sostitutivo Cult-of-GBA MIT; nessun BIOS Nintendo incluso.")
                    license("SkyEmu-MIT")
                    license("GBAFirmware-MIT")
                }
                Section("SNES / NES / Sega"){
                    Text("ares · Core selezionati ISC e componenti BSD").font(.headline)
                    Text("Core selezionati per SNES, NES, Sega, PC Engine, WonderSwan, MSX e Atari 2600. SNES usa un firmware audio sostitutivo romdev MIT. NES e Sega avviano direttamente la cartuccia senza BIOS proprietari inclusi.")
                    Text("La selezione ares comprende anche algoritmi Z80 derivati da MAME sotto BSD-3-Clause. Non è incluso il frontend MAME. La licenza BSD richiede gli avvisi anche nei binari; non impone di pubblicare il sorgente del launcher.").font(.footnote).foregroundStyle(.secondary)
                    DisclosureGroup("Licenza ares e avvisi del repository") {
                        Text("Il documento originale elenca anche dipendenze del repository completo che non fanno parte dei core selezionati.").font(.footnote).foregroundStyle(.secondary)
                        license("Ares-LICENSE")
                    }
                    DisclosureGroup("IPL audio sostitutivo · MIT") { license("SNESIPL-MIT") }
                    DisclosureGroup("YMFM · BSD-3-Clause") { license("YMFM-BSD") }
                }
                Section("Nintendo DS"){
                    Text("SkyEmu · core MIT, BIOS sostitutivi BSD").font(.headline)
                    Text("Il database ROM adattato da melonDS ha una concessione MIT specifica. Non è incluso il core melonDS.")
                    DisclosureGroup("BIOS sostitutivi ARM7 / ARM9 · BSD-2-Clause") { license("NDSFirmware-BSD") }
                    DisclosureGroup("Database dei salvataggi · MIT") { license("NDSDatabase-MIT") }
                }
                Section("Archivi"){
                    Text("libarchive 3.8.11 · BSD").font(.headline)
                    license("libarchive-BSD")
                    Text("XZ / liblzma 5.8.4 · 0BSD")
                    license("XZ-0BSD")
                }
                Section("PSP e PS2"){
                    Text("PPSSPP · GPL-2.0-or-later; ARMSX2 / PCSX2 · GPL-3.0-or-later. Questo player unificato è GPL-3.0-or-later. Le modifiche del player e le dipendenze sono incluse nel suo rilascio sorgente.")
                    license("GPL-3.0")
                }
                Section("Wayfinder"){Text("I servizi di studio sono separati dal player. Le attribuzioni dei dati sono mostrate nelle schede e nel servizio Wayfinder.");Link("Attribuzioni del dizionario",destination:URL(string:"https://www.edrdg.org/edrdg/licence.html")!)}
                Section("Demo inclusa"){Text("Il giardino delle parole è una cartuccia dimostrativa originale creata per questo launcher. Non contiene dati di giochi commerciali.")}
            }.navigationTitle("Licenze").toolbar{ToolbarItem(placement:.confirmationAction){Button("Fine"){dismiss()}}}
        }
    }
    private func license(_ name:String)->some View {
        Text(Bundle.main.url(forResource:name,withExtension:"txt").flatMap{try? String(contentsOf:$0,encoding:.utf8)} ?? "Licenza non disponibile").font(.caption).textSelection(.enabled)
    }
}
