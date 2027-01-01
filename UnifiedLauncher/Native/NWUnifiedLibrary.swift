// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation
import Observation
import CryptoKit

enum NWUnifiedConsole:String,CaseIterable,Identifiable {
    case gb,gbc,gba,snes,nes,sms,gg,md,pce,sgx,ws,wsc,msx,msx2,a26,nds,sg1000,n64,c64,amiga,cpc,zx,ps1,psp,ps2,n3ds="3ds",psv
    var id:String{rawValue}
    var retro:GameSystem?{GameSystem(rawValue:rawValue)}
    var title:String{retro?.title ?? additional?.title ?? (self == .psp ? "PlayStation Portable":"PlayStation 2")}
    var additional:NWAdditionalSystem?{NWAdditionalSystem(rawValue:rawValue)}
    var short:String{self == .n3ds ? "3DS":retro?.short ?? rawValue.uppercased()}
    var romExtension:String{retro?.romExtension ?? additional?.extensions.sorted().joined(separator:" / ") ?? "iso / cso / chd"}
    var experimental:Bool{additional != nil || (retro?.experimental ?? false)}
    init(_ system:GameSystem){self=Self(rawValue:system.rawValue)!}
}
struct NWUnifiedGame:Identifiable,Equatable {
#if NW_EMUJI_RETRO
    let retro:LibraryGame?
#endif
    let disc:NWPlayerGame?
    var additional:NWAdditionalGame?=nil
#if NW_EMUJI_RETRO
    var id:String{retro?.id ?? disc?.id ?? additional!.id}
    var system:NWUnifiedConsole{if let additional{return NWUnifiedConsole(rawValue:additional.system.rawValue)!};return retro.map{NWUnifiedConsole($0.system)} ?? (disc!.system == .psp ? .psp:.ps2)}
#else
    var id:String{disc?.id ?? additional!.id}
    var system:NWUnifiedConsole{if let additional{return NWUnifiedConsole(rawValue:additional.system.rawValue)!};return disc!.system == .psp ? .psp:.ps2}
#endif
    var title:String
    var favorite:Bool
    var lastPlayed:Date?
    var added:Date
#if NW_EMUJI_RETRO
    var isDemo:Bool{retro?.isDemo ?? false}
#else
    var isDemo:Bool{false}
#endif
    static func ==(a:Self,b:Self)->Bool{a.id==b.id && a.title==b.title && a.favorite==b.favorite && a.lastPlayed==b.lastPlayed}
}
enum NWUnifiedImport:String,CaseIterable,Identifiable {
#if NW_EMUJI_RETRO
    case retro
#endif
    case psp,ps2,n3ds="3ds",psv
    var id:String{rawValue}
    var title:String{switch self{
#if NW_EMUJI_RETRO
        case .retro:"ROM delle console retro"
#endif
        case .psp:"Giochi PSP";case .ps2:"Giochi PS2";case .n3ds:"File 3DS · in sviluppo";case .psv:"Pacchetti Vita · in sviluppo"}}
}
@MainActor @Observable final class NWUnifiedLibrary {
    private struct DiscDetails:Codable {var title:String?;var favorite=false;var played:Date?}
#if NW_EMUJI_RETRO
    var retro=GameLibrary(root:NWStorage.collectionLibrary)
#endif
    private(set) var discs:[NWPlayerGame]=[]
    private(set) var additional:[NWAdditionalGame]=[]
    private var details:[String:DiscDetails]=[:]
    private var importingDisc=false
    private var discStatus=""
    private var progress:Progress?
    var message:String?
    var notice:String?
    init(){
        if let data=UserDefaults.standard.data(forKey:"nw.unified.disc-details"),let value=try? JSONDecoder().decode([String:DiscDetails].self,from:data){details=value}
        refresh()
#if NW_SHELL_CONTROLLERS
        NotificationCenter.default.addObserver(forName:ShellSessionCenter.sessionChanged,object:nil,queue:.main){[weak self] _ in
            MainActor.assumeIsolated{self?.resumeRefresh()}
        }
#endif
    }
#if NW_SHELL_CONTROLLERS
    private var postponed=false
    func refreshBetweenGames(){
        if ShellSessionCenter.shared.current != nil{postponed=true}else{refresh()}
    }
    func resumeRefresh(){
        guard postponed,ShellSessionCenter.shared.current==nil else{return}
        postponed=false;refresh()
    }
#endif
#if NW_EMUJI_RETRO
    var games:[NWUnifiedGame]{
        retro.games.map{NWUnifiedGame(retro:$0,disc:nil,title:$0.title,favorite:$0.favorite,lastPlayed:$0.lastPlayed,added:$0.added)} +
        discs.map{game in
            let extra=details[game.id]
            let date=(try? game.url.resourceValues(forKeys:[.creationDateKey]))?.creationDate ?? .distantPast
            return NWUnifiedGame(retro:nil,disc:game,title:extra?.title ?? game.title,favorite:extra?.favorite ?? false,lastPlayed:extra?.played,added:date)
        } + additional.map{game in
            let extra=details[game.id]
            let date=(try? game.url.resourceValues(forKeys:[.creationDateKey]))?.creationDate ?? .distantPast
            return NWUnifiedGame(retro:nil,disc:nil,additional:game,title:extra?.title ?? game.title,favorite:extra?.favorite ?? false,lastPlayed:extra?.played,added:date)
        }
    }
#else
    var games:[NWUnifiedGame]{
        discs.map{game in
            let extra=details[game.id]
            let date=(try? game.url.resourceValues(forKeys:[.creationDateKey]))?.creationDate ?? .distantPast
            return NWUnifiedGame(disc:game,title:extra?.title ?? game.title,favorite:extra?.favorite ?? false,lastPlayed:extra?.played,added:date)
        } + additional.map{game in
            let extra=details[game.id]
            let date=(try? game.url.resourceValues(forKeys:[.creationDateKey]))?.creationDate ?? .distantPast
            return NWUnifiedGame(disc:nil,additional:game,title:extra?.title ?? game.title,favorite:extra?.favorite ?? false,lastPlayed:extra?.played,added:date)
        }
    }
#endif
    var recent:NWUnifiedGame?{games.filter{$0.lastPlayed != nil}.max{($0.lastPlayed ?? .distantPast)<($1.lastPlayed ?? .distantPast)}}
#if NW_EMUJI_RETRO
    private(set) var sorting=false
    private var noted:[String]=UserDefaults.standard.stringArray(forKey:"nw.retro.inbox-noted") ?? []
    private var told:[String]=UserDefaults.standard.stringArray(forKey:"nw.retro.folder-errors") ?? []
    var loading:Bool{retro.loading || importingDisc || sorting}
    var importStatus:String{importingDisc ? discStatus:sorting ? L("Aggiornamento della libreria…"):retro.importStatus}
    var importProgress:Double{importingDisc ? 0:retro.importProgress}
    private func isRetro(_ id:String)->Bool{retro.games.contains(where:{$0.id==id})}
    func refresh(){
        guard !loading else{return}
        retro=GameLibrary(root:NWStorage.collectionLibrary);discs=NWPlayerLibrary.games().filter{$0.system != .gc};additional=NWAdditionalLibrary.games()
        if let error=retro.message{message=error}
        sortFolders()
    }
    private func sortFolders(){
        guard !sorting,!retro.locked else{return}
        sorting=true
        let library=retro
        Task{
            let report=await NWRetroFolders.sync(library)
            sorting=false
            discs=NWPlayerLibrary.games().filter{$0.system != .gc};additional=NWAdditionalLibrary.games()
            var lines:[String]=[]
            if report.added>0{lines.append(report.added==1 ? L("Libreria aggiornata · 1 gioco aggiunto dalle cartelle"):L("Libreria aggiornata · %ld giochi aggiunti dalle cartelle",report.added))}
            let left=NWRetroFolders.leftInInbox+report.unknown
            if Set(left) != Set(noted){
                noted=left;UserDefaults.standard.set(left,forKey:"nw.retro.inbox-noted")
                if !left.isEmpty{lines.append(L("Non riconosciuti, restano dove sono: %@",left.prefix(8).joined(separator:", ")+(left.count>8 ? "…":"")))}
            }
            lines+=report.errors.filter{!told.contains($0)}.prefix(4)
            let known=report.skipped>0 ? told+report.errors.filter{!told.contains($0)}:report.errors
            if known != told{told=Array(known.suffix(64));UserDefaults.standard.set(told,forKey:"nw.retro.folder-errors")}
            if lines.count==1,report.added>0{notice=lines[0]}else if !lines.isEmpty{message=lines.joined(separator:"\n")}
        }
    }
    private func idle()async{
        while loading{try? await Task.sleep(for:.milliseconds(200))}
    }
    func importRetro(_ urls:[URL])async->NWRetroReport{
        await idle()
        sorting=true
        var report=await NWRetroFolders.place(urls,library:retro)
        report.merge(await NWRetroFolders.sync(retro,again:true))
        sorting=false
        discs=NWPlayerLibrary.games().filter{$0.system != .gc};additional=NWAdditionalLibrary.games()
        return report
    }
    func thumbnailURL(_ game:NWUnifiedGame)->URL{
        if let item=game.retro{return retro.thumbnailURL(item)}
        let key=SHA256.hash(data:Data(game.id.utf8)).map{String(format:"%02x",$0)}.joined()
        return retro.root.appendingPathComponent("DiscPreviews/"+key+".png")
    }
#else
    var loading:Bool{importingDisc}
    var importStatus:String{importingDisc ? discStatus:""}
    var importProgress:Double{0}
    func refresh(){
        guard !loading else{return}
        discs=NWPlayerLibrary.games().filter{$0.system != .gc};additional=NWAdditionalLibrary.games()
    }
    func thumbnailURL(_ game:NWUnifiedGame)->URL{
        let key=SHA256.hash(data:Data(game.id.utf8)).map{String(format:"%02x",$0)}.joined()
        return NWStorage.collectionLibrary.appendingPathComponent("DiscPreviews/"+key+".png")
    }
#endif
    func markPlayed(_ id:String)throws{
#if NW_EMUJI_RETRO
        if isRetro(id){try retro.markPlayed(id);return}
#endif
        var value=details[id] ?? DiscDetails();value.played=Date();details[id]=value;persist()
    }
    func favorite(_ id:String){
#if NW_EMUJI_RETRO
        if isRetro(id){retro.favorite(id);return}
#endif
        var value=details[id] ?? DiscDetails();value.favorite.toggle();details[id]=value;persist()
    }
    func rename(_ id:String,to title:String){
#if NW_EMUJI_RETRO
        if isRetro(id){retro.rename(id,to:title);return}
#endif
        let clean=title.trimmingCharacters(in:.whitespacesAndNewlines);guard !clean.isEmpty else{return};var value=details[id] ?? DiscDetails();value.title=String(clean.prefix(120));details[id]=value;persist()
    }
    func remove(_ id:String){
#if NW_EMUJI_RETRO
        if isRetro(id){NWRetroFolders.forget(id);retro.remove(id);message=retro.message;return}
#endif
        if let game=additional.first(where:{$0.id==id}){
            do{try FileManager.default.removeItem(at:game.url);details[id]=nil;persist();refresh()}catch{message=error.localizedDescription}
        }
        else if let game=discs.first(where:{$0.id==id}){
            do{try FileManager.default.removeItem(at:game.url);details[id]=nil;persist();refresh()}catch{message=error.localizedDescription}
        }
    }
#if NW_EMUJI_RETRO
    func alternativeSystems(for game:NWUnifiedGame)->[NWUnifiedConsole]{game.retro.map{retro.alternativeSystems(for:$0).map(NWUnifiedConsole.init)} ?? []}
    func changeSystem(_ game:NWUnifiedGame,to system:NWUnifiedConsole){if let item=game.retro,let target=system.retro{retro.changeSystem(item,to:target);message=retro.message}}
    func demo(system:NWUnifiedConsole = .gb)async->NWUnifiedGame?{
        guard let target=system.retro,let game=await retro.demo(system:target) else{message=retro.message;return nil}
        return games.first{$0.id==game.id}
    }
    func cancelImport(){retro.cancelImport();progress?.cancel()}
    func importFiles(_ urls:[URL],destination:NWUnifiedImport = .retro)async{
        if destination == .retro{message=await importRetro(urls).summary;return}
        await idle()
        await importCopies(urls,destination:destination)
    }
#else
    func cancelImport(){progress?.cancel()}
    func importFiles(_ urls:[URL],destination:NWUnifiedImport)async{
        while loading{try? await Task.sleep(for:.milliseconds(200))}
        await importCopies(urls,destination:destination)
    }
#endif
    private func importCopies(_ urls:[URL],destination:NWUnifiedImport)async{
        importingDisc=true;discStatus="Copio i file \(destination.rawValue.uppercased())…";progress=Progress(totalUnitCount:100)
        let before=Set(NWPlayerLibrary.games().map(\.id)+NWAdditionalLibrary.games().map(\.id))
        do{
            if let system=NWAdditionalSystem(rawValue:destination.rawValue){
                try await NWPS2Files.importFiles(urls,bios:false,progress:progress,customRoot:system.folder,customTypes:system.extensions)
            }else{try await NWPS2Files.importFiles(urls,bios:false,psp:destination == .psp,progress:progress)}
            let after=Set(NWPlayerLibrary.games().map(\.id)+NWAdditionalLibrary.games().map(\.id))
            message=L("Giochi importati · %ld",after.subtracting(before).count)
        }
        catch is CancellationError{message=L("Importazione interrotta; i file già copiati restano disponibili.")}
        catch{message=error.localizedDescription}
        importingDisc=false;progress=nil;refresh()
    }
    func moveDetails(from old:String,to new:String){
        guard let value=details.removeValue(forKey:old) else{refresh();return}
        details[new]=value;persist();refresh()
    }
    private func persist(){if let data=try? JSONEncoder().encode(details){UserDefaults.standard.set(data,forKey:"nw.unified.disc-details")}}
}
