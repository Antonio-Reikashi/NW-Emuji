import Foundation
import CryptoKit
import Observation

enum GameSystem:String,Codable,CaseIterable,Identifiable {
    case gb,gbc,gba,snes,nes,sms,gg,md,pce,sgx,ws,wsc,msx,msx2,a26,nds,sg1000
#if NW_EMUJI_RETRO
    case ps1,n64,c64,amiga,cpc,zx
#endif
    var id:String {rawValue}
    var title:String {switch self {
        case .gb:"Game Boy";case .gbc:"Game Boy Color";case .gba:"Game Boy Advance";case .snes:"Super Nintendo";case .nes:"NES / Famicom";case .sms:"Master System";case .gg:"Game Gear"
        case .md:"Mega Drive / Genesis";case .pce:"PC Engine / TurboGrafx-16";case .sgx:"SuperGrafx";case .ws:"WonderSwan";case .wsc:"WonderSwan Color"
        case .msx:"MSX";case .msx2:"MSX2";case .a26:"Atari 2600";case .nds:"Nintendo DS";case .sg1000:"Sega SG-1000"
#if NW_EMUJI_RETRO
        case .ps1:"PlayStation";case .n64:"Nintendo 64"
        case .c64:"Commodore 64";case .amiga:"Amiga";case .cpc:"Amstrad CPC";case .zx:"ZX Spectrum"
#endif
    }}
#if NW_EMUJI_RETRO
    static let computers:[GameSystem]=[.c64,.amiga,.cpc,.zx]
    var isComputer:Bool {Self.computers.contains(self)}
    var short:String {switch self {case .sg1000:"SG-1000";case .amiga:"Amiga";case .zx:"Spectrum";default:rawValue.uppercased()}}
#else
    var short:String {self == .sg1000 ? "SG-1000":rawValue.uppercased()}
#endif
    var aspect:CGFloat {switch self {
        case .nds:256.0/384;case .ws,.wsc:224.0/144;case .a26:4.0/3
        #if NW_EMUJI_RETRO
        case .ps1,.n64,.c64,.amiga,.cpc,.zx:4.0/3
#endif
        case .md,.pce,.sgx,.msx,.msx2:4.0/3;case .nes:256.0/240;case .sms,.sg1000:256.0/192;case .snes:256.0/224;case .gba:240.0/160;default:160.0/144
    }}
    var romExtension:String {self == .snes ? "sfc":self == .sg1000 ? "sg":rawValue}
    var classicKind:Int32? {switch self {
        case .nes:0;case .sms:1;case .gg:2;case .md:3;case .pce:4;case .sgx:5;case .ws:6;case .wsc:7;case .msx:10;case .msx2:11;case .a26:12;case .nds:13;case .sg1000:14
#if NW_EMUJI_RETRO
        case .n64:15
#endif
        default:nil
    }}
#if NW_EMUJI_RETRO
    var primaryLabel:String {isComputer ? "FIRE":consoleLabels.primary}
    var secondaryLabel:String {isComputer ? "2":consoleLabels.secondary}
    var startLabel:String {isComputer ? "START":consoleLabels.start}
    var selectLabel:String {isComputer ? "SELECT":consoleLabels.select}
#else
    var primaryLabel:String {consoleLabels.primary}
    var secondaryLabel:String {consoleLabels.secondary}
    var startLabel:String {consoleLabels.start}
    var selectLabel:String {consoleLabels.select}
#endif
    private var consoleLabels:(primary:String,secondary:String,start:String,select:String) {(
        [.sms,.gg,.sg1000].contains(self) ? "2":self == .pce || self == .sgx ? "I":self == .a26 ? "FIRE":"A",
        [.sms,.gg,.sg1000].contains(self) ? "1":self == .pce || self == .sgx ? "II":"B",
        self == .sms ? "PAUSE":self == .pce || self == .sgx ? "RUN":self == .a26 ? "RESET":self == .msx || self == .msx2 ? "ENTER":"START",
        self == .md ? "MODE":self == .msx || self == .msx2 ? "SPACE":"SELECT")}
    var hasSelect:Bool {![.sms,.gg,.sg1000,.ws,.wsc].contains(self)}
    var hasStart:Bool {self != .sg1000}
#if NW_EMUJI_RETRO
    var fourButtons:Bool {self == .snes || self == .nds || isComputer}
    var shoulders:Bool {self == .gba || self == .snes || self == .nds || isComputer}
    var experimental:Bool {[.nds,.msx,.msx2,.a26].contains(self) || isComputer}
#else
    var fourButtons:Bool {self == .snes || self == .nds}
    var shoulders:Bool {self == .gba || self == .snes || self == .nds}
    var experimental:Bool {[.nds,.msx,.msx2,.a26].contains(self)}
#endif
    static let cartridgeExtensions:[String] = {
        var extensions=["gb","gbc","gba","sfc","smc","nes","sms","gg","md","gen","bin","pce","sgx","ws","wsc","msx","msx2","rom","a26","nds","sg","sg1000"]
#if NW_NATIVE_N64
        extensions += ["n64","z64","v64"]
#endif
        return extensions
    }()
#if NW_EMUJI_RETRO
    static let computerExtensions=Set(ShellComputerProbe.extensions.keys)
#endif
}
struct LibraryGame:Codable,Identifiable,Equatable {
    let id:String
    var title:String
    var system:GameSystem
    var filename:String
    let bytes:Int
    let added:Date
    var lastPlayed:Date?
    var favorite=false
    var isDemo=false
}
struct CartridgeInfo {
    let system:GameSystem
    let internalTitle:String
    static func inspect(_ data:Data, extension ext:String)throws -> Self {
        guard GameSystem.cartridgeExtensions.contains(ext.lowercased()) else {
            throw LibraryFailure("Seleziona una cartuccia di una delle console supportate, oppure un archivio compresso.")
        }
#if NW_NATIVE_N64
        if ["n64","z64","v64"].contains(ext.lowercased()) {
            let status = data.withUnsafeBytes { NWClassicValidate($0.bindMemory(to:UInt8.self).baseAddress,data.count,15) }
            guard status == 0 else { throw LibraryFailure("Cartuccia Nintendo 64 incompleta o con intestazione non valida. Sono supportati file fino a 64 MB.") }
            return Self(system:.n64,internalTitle:"")
        }
#endif
        let extra:[String:GameSystem]=["md":.md,"gen":.md,"bin":.md,"pce":.pce,"sgx":.sgx,"ws":.ws,"wsc":.wsc,"msx":.msx,"msx2":.msx2,"rom":.msx,"a26":.a26,"nds":.nds,"sg":.sg1000,"sg1000":.sg1000]
        if var system=extra[ext.lowercased()] {
            let status=data.withUnsafeBytes { bytes -> Int32 in
                let pointer=bytes.bindMemory(to:UInt8.self).baseAddress
                return system == .nds ? NWNDSValidate(pointer,data.count):NWClassicValidate(pointer,data.count,system.classicKind!)
            }
            if system == .md && status == -2 {throw LibraryFailure("Le cartucce 32X richiedono un'espansione non abilitata in questa versione.")}
            guard status==0 else {throw LibraryFailure(system == .nds ? "ROM DS incompleta, intestazione non valida o titolo DSi non supportato.":ext.lowercased()=="bin" ? "Il file BIN non è una cartuccia Mega Drive riconoscibile. Per Atari usa l'estensione .a26; immagini disco e BIOS vanno importati nelle sezioni dedicate.":String(format:NSLocalizedString("Cartuccia %@ incompleta o non riconosciuta.",comment:""),String(describing:system.title)))}
            if system == .ws && data[data.count-9] != 0 {system = .wsc}
            let title=system == .nds ? String(bytes:data.prefix(12).prefix(while:{$0 != 0}),encoding:.ascii) ?? "":""
            return Self(system:system,internalTitle:title)
        }
        if ["nes","sms","gg"].contains(ext.lowercased()) {
            let system:GameSystem=ext.lowercased()=="nes" ? .nes:ext.lowercased()=="sms" ? .sms:.gg
            let kind:Int32=system == .nes ? 0:system == .sms ? 1:2
            let status=data.withUnsafeBytes{NWClassicValidate($0.bindMemory(to:UInt8.self).baseAddress,data.count,kind)}
            guard status != -2 else{throw LibraryFailure("Questa variante NES non è ancora supportata. Sono disponibili le cartucce iNES / NES 2.0 con mapper 0, 1, 2, 3, 4, 7, 9, 10, 11 e 66; trainer, periferiche speciali e dischi FDS non sono inclusi.")}
            guard status==0 else{throw LibraryFailure(system == .nes ? "L'intestazione NES è danneggiata o la dimensione dichiarata non corrisponde al file.":"La cartuccia Sega è incompleta o supera i 4 MB.")}
            return Self(system:system,internalTitle:"")
        }
        if ["sfc","smc"].contains(ext.lowercased()) {
            let status=data.withUnsafeBytes{NWSNESValidate($0.bindMemory(to:UInt8.self).baseAddress,data.count)}
            guard status != -2 else{throw LibraryFailure("Questa cartuccia SNES richiede un firmware aggiuntivo non incluso nel launcher. Sono supportati i giochi standard e SA-1, fra gli altri; nessun firmware viene scaricato.")}
            guard status==0 else{throw LibraryFailure("L'intestazione SNES non è valida o il file è incompleto (massimo 8 MB, più eventuale intestazione SMC).")}
            return Self(system:.snes,internalTitle:"")
        }
        if ext.lowercased()=="gba" {
            guard data.count>=192,data.count<=32*1024*1024,data[0xb2]==0x96 else {throw LibraryFailure("L'intestazione GBA non è valida, oppure la cartuccia supera i 32 MB.")}
            var checksum:UInt8=0
            for byte in data[0xa0...0xbc]{checksum=checksum &- byte}
            checksum=checksum &- 0x19
            guard checksum==data[0xbd] else{throw LibraryFailure("Il controllo dell'intestazione GBA non corrisponde: il file potrebbe essere danneggiato.")}
            let title=String(bytes:data[0xa0..<0xac].prefix(while:{$0 != 0}),encoding:.ascii) ?? ""
            return Self(system:.gba,internalTitle:title.trimmingCharacters(in:.whitespacesAndNewlines))
        }
        guard data.count>=0x8000, data.count<=8*1024*1024 else {throw LibraryFailure("La cartuccia è incompleta o supera gli 8 MB.")}
        var checksum:UInt8=0
        for byte in data[0x134...0x14c] {checksum=checksum &- byte &- 1}
        guard checksum==data[0x14d] else {throw LibraryFailure("L'intestazione della cartuccia non è valida. Il file potrebbe essere incompleto.")}
        let sizes:[UInt8:Int]=[0:32768,1:65536,2:131072,3:262144,4:524288,5:1048576,6:2097152,7:4194304,8:8388608,0x52:1179648,0x53:1310720,0x54:1572864]
        guard let expected=sizes[data[0x148]], data.count>=expected else {throw LibraryFailure("Mancano dati della cartuccia rispetto alla dimensione dichiarata.")}
        let color=data[0x143] & 0x80 != 0
        let titleBytes=data[0x134..<(color ? 0x143 : 0x144)].prefix(while:{$0 != 0})
        let title=String(bytes:titleBytes,encoding:.ascii)?.trimmingCharacters(in:.whitespacesAndNewlines) ?? ""
        return Self(system:color ? .gbc : .gb,internalTitle:title)
    }
}
struct LibraryFailure:LocalizedError {
    let message:String
    init(_ message:String){self.message=NSLocalizedString(message,comment:"")}
    init(_ format:String,_ values:CVarArg...){message=String(format:NSLocalizedString(format,comment:""),arguments:values)}
    var errorDescription:String? {message}
}

@MainActor @Observable final class GameLibrary {
    private struct Index:Codable {
        var version=1;var games:[LibraryGame]
        init(games:[LibraryGame]){self.games=games}
        init(from decoder:Decoder)throws {
            let container=try decoder.container(keyedBy:CodingKeys.self)
            version=try container.decode(Int.self,forKey:.version)
            games=try container.decode([Entry].self,forKey:.games).compactMap(\.game)
        }
        private struct Entry:Decodable {
            let game:LibraryGame?
            private enum Key:String,CodingKey {case system}
            init(from decoder:Decoder)throws {
                let system=try decoder.container(keyedBy:Key.self).decode(String.self,forKey:.system)
                game=GameSystem(rawValue:system) == nil ? nil:try LibraryGame(from:decoder)
            }
        }
    }
    let root:URL
    private(set) var games:[LibraryGame]=[]
    private(set) var loading=false
    private(set) var importStatus=""
    private(set) var importProgress=0.0
    private var cancelRequested=false
    private(set) var locked=false
    var message:String?
    init(root:URL?=nil) {
        self.root=root ?? NWStorage.collectionLibrary
        do {
            try FileManager.default.createDirectory(at:self.root.appendingPathComponent("ROMs"),withIntermediateDirectories:true)
            let index=self.root.appendingPathComponent("library.json")
            if FileManager.default.fileExists(atPath:index.path) {
                let value=try JSONDecoder().decode(Index.self,from:Data(contentsOf:index))
                guard value.version==1, Set(value.games.map(\.id)).count==value.games.count,
                      value.games.allSatisfy({game in
                          game.id.count==64 && game.id.allSatisfy(\.isHexDigit) &&
                          game.filename==game.id+"."+game.system.romExtension
                      }) else {throw LibraryFailure("La libreria usa un formato non valido o non supportato.")}
                games=value.games
            }
        } catch {locked=true;message=NSLocalizedString("Non riesco a leggere la libreria. I file originali sono stati conservati. ",comment:"")+error.localizedDescription}
    }
    var recent:LibraryGame? {games.filter{$0.lastPlayed != nil}.max{($0.lastPlayed ?? .distantPast)<($1.lastPlayed ?? .distantPast)}}
    func alternativeSystems(for game:LibraryGame)->[GameSystem] {
#if NW_EMUJI_RETRO
        if game.system.isComputer {
            let choices=NWComputerSet.alternatives(romURL(game))
            return choices.count>1 && choices.contains(game.system) ? choices:[]
        }
#endif
        for pair:[GameSystem] in [[.pce,.sgx],[.msx,.msx2],[.ws,.wsc]] where pair.contains(game.system) {return pair}
        return []
    }
    private static func sameContents(_ a:URL,_ b:URL)throws->Bool {
#if NW_EMUJI_RETRO
        if GameSystem.computers.contains(where:{$0.romExtension==a.pathExtension}) {return NWComputerSet.same(a,b)}
#endif
        return try Data(contentsOf:a,options:.mappedIfSafe)==Data(contentsOf:b,options:.mappedIfSafe)
    }
    func changeSystem(_ game:LibraryGame,to system:GameSystem) {
        do {
            guard !loading,!locked,alternativeSystems(for:game).contains(system),system != game.system,
                  let index=games.firstIndex(where:{$0.id==game.id}) else{return}
            try requireStorage()
            let old=storedURL(game),name=game.id+"."+system.romExtension
            var target=root.appendingPathComponent("ROMs").appendingPathComponent(name)
#if NW_EMUJI_RETRO
            if old != romURL(game) {target=target.appendingPathExtension("zip")}
#endif
            let created = !FileManager.default.fileExists(atPath:target.path)
            if created {try FileManager.default.copyItem(at:old,to:target)}
            else if try !Self.sameContents(old,target) {throw LibraryFailure("Il file della console alternativa ha dati diversi: nessun file è stato sostituito.")}
            do{try mutate{games[index].system=system;games[index].filename=name}}
            catch{if created{try? FileManager.default.removeItem(at:target)};throw error}
        }catch{message=error.localizedDescription}
    }
    func romURL(_ game:LibraryGame)->URL {root.appendingPathComponent("ROMs").appendingPathComponent(game.filename)}
#if NW_EMUJI_RETRO
    func packedURL(_ game:LibraryGame)->URL {romURL(game).appendingPathExtension("zip")}
    func storedURL(_ game:LibraryGame)->URL {
        let plain=romURL(game)
        if game.system == .ps1 || game.system.isComputer || FileManager.default.fileExists(atPath:plain.path) {return plain}
        let packed=packedURL(game)
        return FileManager.default.fileExists(atPath:packed.path) ? packed : plain
    }
    func isPacked(_ game:LibraryGame)->Bool {storedURL(game) != romURL(game)}
    nonisolated static func packHolds(_ url:URL,id:String,bytes:Int)->Bool {
        guard let info=NWRetroPack.inspect(url),info.bytes==bytes else {return false}
        return info.id==nil || info.id==id
    }
#else
    func storedURL(_ game:LibraryGame)->URL {romURL(game)}
#endif
    func saveFolder(_ game:LibraryGame)->URL {root.appendingPathComponent("Saves").appendingPathComponent(game.id,isDirectory:true)}
    func thumbnailURL(_ game:LibraryGame)->URL {saveFolder(game).appendingPathComponent("preview.png")}
    private func requireStorage()throws {
        for folder in [root,root.appendingPathComponent("ROMs",isDirectory:true)] {
            guard (try? folder.resourceValues(forKeys:[.isDirectoryKey]).isDirectory)==true else {
                throw LibraryFailure("La cartella della libreria non è più disponibile. Reimporta i giochi dopo aver riaperto il launcher. I file originali non vengono modificati.")
            }
        }
    }
    private func persist()throws {
        try requireStorage()
        try JSONEncoder().encode(Index(games:games)).write(to:root.appendingPathComponent("library.json"),options:.atomic)
    }
    private func mutate(_ change:()->Void)throws {
        guard !locked else {throw LibraryFailure("La libreria deve essere ripristinata prima di modificarla.")}
        let old=games;change()
        do {try persist()} catch {games=old;throw error}
    }
    @discardableResult func importFile(_ url:URL,demo:Bool=false,titleOverride:String?=nil)async throws->LibraryGame {
        guard !locked else {throw LibraryFailure("Importazione sospesa per proteggere la libreria esistente.")}
        try requireStorage()
        let input=try await Task.detached(priority:.userInitiated) {
            let scoped=url.startAccessingSecurityScopedResource()
            defer {if scoped {url.stopAccessingSecurityScopedResource()}}
            let values=try url.resourceValues(forKeys:[.fileSizeKey,.isRegularFileKey])
            guard values.isRegularFile==true, let size=values.fileSize,size<=512*1024*1024 else {throw LibraryFailure("Seleziona una cartuccia supportata di massimo 512 MB.")}
            var data=try Data(contentsOf:url,options:.mappedIfSafe)
            if (["sfc","smc"].contains(url.pathExtension.lowercased()) && data.count % 32768==512) || (["pce","sgx"].contains(url.pathExtension.lowercased()) && data.count % 8192==512) {
                data=Data(data.dropFirst(512))
            }
            let info=try CartridgeInfo.inspect(data,extension:url.pathExtension)
            return (data,info,SHA256.hash(data:data).map{String(format:"%02x",$0)}.joined())
        }.value
        if let duplicate=games.first(where:{$0.id==input.2}) {
#if NW_EMUJI_RETRO
            if isPacked(duplicate),Self.packHolds(packedURL(duplicate),id:duplicate.id,bytes:duplicate.bytes) {return duplicate}
#endif
            let target=romURL(duplicate)
            if (try? Data(contentsOf:target,options:.mappedIfSafe)) != input.0 {
                try input.0.write(to:target,options:.atomic)
            }
            return duplicate
        }
        let basename=titleOverride ?? url.deletingPathExtension().lastPathComponent
        let title=demo ? "Il giardino delle parole" : String((basename.isEmpty ? input.1.internalTitle : basename).prefix(120))
        let game=LibraryGame(id:input.2,title:title,system:input.1.system,filename:input.2+"."+input.1.system.romExtension,bytes:input.0.count,added:Date(),isDemo:demo)
        let target=romURL(game)
        let alreadyExists=FileManager.default.fileExists(atPath:target.path)
        if !alreadyExists {try input.0.write(to:target,options:.atomic)}
        do {try mutate{games.append(game)}} catch {
            if !alreadyExists {try? FileManager.default.removeItem(at:target)}
            throw error
        }
        return game
    }
#if NW_EMUJI_RETRO
    @discardableResult func importPacked(_ url:URL,titleOverride:String?=nil)async throws->LibraryGame {
        guard !locked else {throw LibraryFailure("Importazione sospesa per proteggere la libreria esistente.")}
        try requireStorage()
        let input=try await Task.detached(priority:.userInitiated) {
            guard let (data,info)=NWRetroPack.load(url,limit:512*1024*1024) else {throw LibraryFailure("Il file compresso è danneggiato o non contiene una sola cartuccia.")}
            let ext=(info.member as NSString).pathExtension.lowercased()
            var bytes=data,stripped=false
            if (["sfc","smc"].contains(ext) && bytes.count % 32768==512) || (["pce","sgx"].contains(ext) && bytes.count % 8192==512) {
                bytes=Data(bytes.dropFirst(512));stripped=true
            }
            let cart=try CartridgeInfo.inspect(bytes,extension:ext)
            guard bytes.count<=NWRetroPack.memoryLimit(cart.system) else {throw LibraryFailure("Questo gioco è troppo grande per restare compresso: importalo decompresso.")}
            return (bytes,cart,NWRetroPack.sha256(bytes),stripped,info.member)
        }.value
        let (bytes,cart,id,stripped,member)=input
        if let duplicate=games.first(where:{$0.id==id}) {
            if !FileManager.default.fileExists(atPath:storedURL(duplicate).path) {try storePacked(url,game:duplicate,data:stripped ? bytes:nil,member:member)}
            return duplicate
        }
        let basename=titleOverride ?? url.deletingPathExtension().lastPathComponent
        let title=String((basename.isEmpty ? cart.internalTitle:basename).prefix(120))
        let game=LibraryGame(id:id,title:title,system:cart.system,filename:id+"."+cart.system.romExtension,bytes:bytes.count,added:Date())
        let target=packedURL(game)
        let created = !FileManager.default.fileExists(atPath:target.path)
        if created {try storePacked(url,game:game,data:stripped ? bytes:nil,member:member)}
        do {try mutate{games.append(game)}} catch {
            if created {try? FileManager.default.removeItem(at:target)}
            throw error
        }
        return game
    }
    private func storePacked(_ url:URL,game:LibraryGame,data:Data?,member:String)throws {
        let target=packedURL(game)
        let pending=target.deletingLastPathComponent().appendingPathComponent(".pack-"+UUID().uuidString)
        defer {try? FileManager.default.removeItem(at:pending)}
        if let data {try NWRetroPack.write(data,to:pending,member:member,ext:game.system.romExtension)}
        else {try FileManager.default.copyItem(at:url,to:pending)}
        guard Self.packHolds(pending,id:game.id,bytes:game.bytes) else {throw LibraryFailure("Il file compresso è danneggiato o non contiene una sola cartuccia.")}
        guard Darwin.rename(pending.path,target.path)==0 else {throw LibraryFailure("Non riesco a scrivere il gioco nella libreria.")}
    }
#endif
    func importFiles(_ urls:[URL])async {
        guard !loading,!urls.isEmpty else{return}
        loading=true;cancelRequested=false;importProgress=0;defer{loading=false;importStatus=""}
        var added=0,duplicates=0,errors:[String]=[]
#if NW_EMUJI_RETRO
        let cues = urls.filter { $0.pathExtension.lowercased() == "cue" }
        var cueParts: [URL: [URL]] = [:]
        var usedParts: Set<URL> = []
        for cue in cues {
            do {
                let parts = try NWPS1Disc.parts(for: cue, in: urls)
                cueParts[cue] = parts
                usedParts.formUnion(parts)
            } catch { errors.append(cue.lastPathComponent + ": " + error.localizedDescription) }
        }
#endif
        for (index,url) in urls.enumerated() {
            if cancelRequested{break}
            importStatus="Apro \(url.lastPathComponent)…"
            do {
#if NW_EMUJI_RETRO
                if usedParts.contains(url) { continue }
                if let parts = cueParts[url] {
                    if try await importPS1(url, parts: parts) { added += 1 } else { duplicates += 1 }
                    continue
                }
                if url.pathExtension.lowercased() == "cue" { continue }
                if url.pathExtension.lowercased() == "iso" || NWPS1Disc.looksLikeRawDisc(url) {
                    if try await importPS1(url, parts: [url]) { added += 1 } else { duplicates += 1 }
                    continue
                }
#endif
                let prepared=try await Self.prepare(url)
                defer{try? FileManager.default.removeItem(at:prepared.folder)}
                if prepared.members.isEmpty {errors.append(url.lastPathComponent+": "+NSLocalizedString("nessun gioco supportato nell’archivio.",comment:""))}
#if NW_EMUJI_RETRO
                var archivedDiscs: [URL] = []
                for member in prepared.members where ["cue", "bin", "iso"].contains((member.name as NSString).pathExtension.lowercased()) {
                    guard let source = member.url else { continue }
                    let target = prepared.folder.appendingPathComponent(member.name)
                    guard !FileManager.default.fileExists(atPath: target.path) else {
                        throw LibraryFailure("L’archivio contiene più file chiamati «%@».",member.name)
                    }
                    try FileManager.default.linkItem(at: source, to: target)
                    archivedDiscs.append(target)
                }
                var archivedParts: Set<URL> = []
                for cue in archivedDiscs where cue.pathExtension.lowercased() == "cue" {
                    do {
                        let parts = try NWPS1Disc.parts(for: cue, in: archivedDiscs)
                        archivedParts.formUnion(parts)
                        if try await importPS1(cue, parts: parts) { added += 1 } else { duplicates += 1 }
                    } catch { errors.append(cue.lastPathComponent + ": " + error.localizedDescription) }
                }
                var discNames = Set(archivedParts.map(\.lastPathComponent))
                for disc in archivedDiscs where !archivedParts.contains(disc) {
                    let ext = disc.pathExtension.lowercased()
                    guard ext == "cue" || ext == "iso" || NWPS1Disc.looksLikeRawDisc(disc) else { continue }
                    discNames.insert(disc.lastPathComponent)
                    if ext == "cue" { continue }
                    do {
                        if try await importPS1(disc, parts: [disc]) { added += 1 } else { duplicates += 1 }
                    } catch { errors.append(disc.lastPathComponent + ": " + error.localizedDescription) }
                }
#endif
                for (memberIndex,member) in prepared.members.enumerated() {
#if NW_EMUJI_RETRO
                    if discNames.contains(member.name) { continue }
#endif
                    if cancelRequested{break}
                    importStatus=member.name
                    importProgress=(Double(index)+Double(memberIndex)/Double(max(1,prepared.members.count)))/Double(urls.count)
                    guard let source=member.url else{errors.append(member.name+": "+NSLocalizedString("formato non supportato da questa versione.",comment:""));continue}
                    let before=games.count
                    do {
                        _=try await importFile(source,titleOverride:(member.name as NSString).deletingPathExtension)
                        if games.count>before{added+=1}else{duplicates+=1}
                    } catch{errors.append(member.name+": "+error.localizedDescription)}
                }
            }catch{errors.append(url.lastPathComponent+": "+error.localizedDescription)}
            importProgress=Double(index+1)/Double(urls.count)
        }
        var lines:[String]=[]
        if added>0{lines.append(added==1 ? NSLocalizedString("1 gioco aggiunto.",comment:""):LibraryFailure("%lld giochi aggiunti.",Int64(added)).message)}
        if duplicates>0{lines.append(duplicates==1 ? NSLocalizedString("1 già presente.",comment:""):LibraryFailure("%lld già presenti.",Int64(duplicates)).message)}
        if cancelRequested{lines.append(NSLocalizedString("Importazione interrotta; i giochi già aggiunti restano disponibili.",comment:""))}
        lines+=errors.prefix(12)
        if errors.count>12{lines.append(errors.count==13 ? NSLocalizedString("Un altro file non importato.",comment:""):LibraryFailure("Altri %lld file non importati.",Int64(errors.count-12)).message)}
        message=lines.joined(separator:"\n")
    }
#if NW_EMUJI_RETRO
    private func importPS1(_ entry: URL, parts: [URL]) async throws -> Bool {
        do { return try await addPS1(entry, parts: parts).added } catch is CancellationError { return false }
    }
    func addPS1(_ entry: URL, parts: [URL]) async throws -> (game: LibraryGame, added: Bool) {
        guard !locked else { throw LibraryFailure("Importazione sospesa per proteggere la libreria esistente.") }
        try requireStorage()
        let roms = root.appendingPathComponent("ROMs", isDirectory: true)
        let prepared = try await Task.detached(priority: .userInitiated) {
            try NWPS1Disc.prepare(entry, parts: parts, parent: roms)
        }.value
        defer { try? FileManager.default.removeItem(at: prepared.folder) }
        guard !cancelRequested else { throw CancellationError() }
        let filename = prepared.id + ".ps1"
        let target = roms.appendingPathComponent(filename, isDirectory: true)
        let fm = FileManager.default
        if let old = games.first(where: { $0.id == prepared.id }) {
            if NWPS1Disc.storedBytes(target) != old.bytes {
                if fm.fileExists(atPath: target.path) {
                    _ = try fm.replaceItemAt(target, withItemAt: prepared.folder)
                } else {
                    try fm.moveItem(at: prepared.folder, to: target)
                }
            }
            return (old, false)
        }
        let exists = fm.fileExists(atPath: target.path)
        if exists {
            guard NWPS1Disc.storedBytes(target) == prepared.bytes else {
                throw LibraryFailure("Esiste già una cartella incompleta per questo disco.")
            }
        } else {
            try fm.moveItem(at: prepared.folder, to: target)
        }
        let title = String(entry.deletingPathExtension().lastPathComponent.prefix(120))
        let game = LibraryGame(id: prepared.id, title: title, system: .ps1, filename: filename,
                               bytes: prepared.bytes, added: Date())
        do { try mutate { games.append(game) } }
        catch {
            if !exists { try? fm.removeItem(at: target) }
            throw error
        }
        return (game, true)
    }
#endif
#if NW_EMUJI_RETRO
    func addPS1Packed(_ entry: URL, title: String) async throws -> (game: LibraryGame, added: Bool) {
        guard !locked else { throw LibraryFailure("Importazione sospesa per proteggere la libreria esistente.") }
        try requireStorage()
        let found = try await Task.detached(priority: .userInitiated) { () throws -> (String, String, Int) in
            guard let disc = NWPS1ChdOpen(entry.path) else { throw LibraryFailure(NWPS1Disc.invalid) }
            let sector = Int(NWPS1ChdSectorBytes(disc)), sectors = Int(NWPS1ChdSectors(disc))
            let layout = NWPS1Pack.note(entry)?.layout ?? NWPS1Pack.layout(of: disc)
            NWPS1ChdClose(disc)
            guard sectors * sector <= NWPS1Disc.maxBytes, let id = NWPS1Pack.identity(entry, layout: layout) else { throw LibraryFailure(NWPS1Disc.invalid) }
            if let note = NWPS1Pack.note(entry), note.id != id { throw LibraryFailure(NWPS1Disc.invalid) }
            return (id, layout, sectors * sector)
        }.value
        let (id, layout, bytes) = found
        let fm = FileManager.default
        let folder = root.appendingPathComponent("ROMs", isDirectory: true).appendingPathComponent(id + ".ps1", isDirectory: true)
        let chd = folder.appendingPathComponent("disc.chd")
        if !fm.fileExists(atPath: chd.path) && !fm.fileExists(atPath: folder.appendingPathComponent("part0").path) {
            try fm.createDirectory(at: folder, withIntermediateDirectories: true)
            try Data(layout.utf8).write(to: folder.appendingPathComponent("layout.txt"), options: .atomic)
            let pending = folder.appendingPathComponent(".disc-" + UUID().uuidString)
            try fm.copyItem(at: entry, to: pending)
            guard Darwin.rename(pending.path, chd.path) == 0 else { try? fm.removeItem(at: pending); throw LibraryFailure("Non riesco a scrivere il gioco nella libreria.") }
        }
        if let old = games.first(where: { $0.id == id }) { return (old, false) }
        let game = LibraryGame(id: id, title: String(title.prefix(120)), system: .ps1, filename: id + ".ps1", bytes: bytes, added: Date())
        try mutate { games.append(game) }
        return (game, true)
    }

    func addComputer(_ files:[URL],title:String,system:GameSystem)async throws->(game:LibraryGame,added:Bool) {
        guard !locked else {throw LibraryFailure("Importazione sospesa per proteggere la libreria esistente.")}
        try requireStorage()
        let roms=root.appendingPathComponent("ROMs",isDirectory:true)
        let prepared=try await Task.detached(priority:.userInitiated) {try NWComputerSet.prepare(files,parent:roms)}.value
        let fm=FileManager.default
        defer {try? fm.removeItem(at:prepared.folder)}
        let known=games.first{$0.id==prepared.id}
        let target=roms.appendingPathComponent(prepared.id+"."+(known?.system.isComputer == true ? known!.system:system).romExtension,isDirectory:true)
        if let known {
            guard known.system.isComputer else {return (known,false)}
            let stored=NWComputerSet.disks(target).count,whole=NWComputerSet.bytes(target)==known.bytes
            if whole && stored>=prepared.count {return (known,false)}
            if fm.fileExists(atPath:target.path) {_=try fm.replaceItemAt(target,withItemAt:prepared.folder)} else {try fm.moveItem(at:prepared.folder,to:target)}
            var game=LibraryGame(id:known.id,title:stored<prepared.count && stored>0 ? String(title.prefix(120)):known.title,system:known.system,filename:known.filename,bytes:prepared.bytes,added:known.added)
            game.lastPlayed=known.lastPlayed;game.favorite=known.favorite;game.isDemo=known.isDemo
            try mutate{if let index=games.firstIndex(where:{$0.id==known.id}){games[index]=game}}
            return (game,false)
        }
        let exists=fm.fileExists(atPath:target.path)
        if exists {_=try fm.replaceItemAt(target,withItemAt:prepared.folder)} else {try fm.moveItem(at:prepared.folder,to:target)}
        let game=LibraryGame(id:prepared.id,title:String(title.prefix(120)),system:system,filename:target.lastPathComponent,bytes:prepared.bytes,added:Date())
        do {try mutate{games.append(game)}} catch {
            if !exists {try? fm.removeItem(at:target)}
            throw error
        }
        return (game,true)
    }

    func addPS1Set(_ entry: URL, title: String) async throws -> (game: LibraryGame, added: Bool) {
        guard !locked else { throw LibraryFailure("Importazione sospesa per proteggere la libreria esistente.") }
        try requireStorage()
        let discs = try await Task.detached(priority: .userInitiated) { () throws -> [NWPS1Set.Disc] in
            guard let discs = NWPS1Set.discs(entry) else { throw LibraryFailure(NWPS1Disc.invalid) }
            return discs
        }.value
        let first = discs[0], fm = FileManager.default
        let folder = root.appendingPathComponent("ROMs", isDirectory: true).appendingPathComponent(first.id + ".ps1", isDirectory: true)
        let set = folder.appendingPathComponent(NWPS1Set.fileName)
        if !fm.fileExists(atPath: set.path) {
            try fm.createDirectory(at: folder, withIntermediateDirectories: true)
            for disc in discs {
                let layout = folder.appendingPathComponent(NWPS1Set.layoutName(disc.number))
                if disc.number > 1 || !fm.fileExists(atPath: layout.path) { try Data(disc.layout.utf8).write(to: layout, options: .atomic) }
            }
            let pending = folder.appendingPathComponent(".discs-" + UUID().uuidString)
            try fm.copyItem(at: entry, to: pending)
            guard Darwin.rename(pending.path, set.path) == 0 else { try? fm.removeItem(at: pending); throw LibraryFailure("Non riesco a scrivere il gioco nella libreria.") }
        }
        if let old = games.first(where: { $0.id == first.id }) { return (old, false) }
        let game = LibraryGame(id: first.id, title: String(title.prefix(120)), system: .ps1, filename: first.id + ".ps1",
                               bytes: first.bytes, added: Date())
        try mutate { games.append(game) }
        return (game, true)
    }
#endif
    func cancelImport(){cancelRequested=true}
    private struct ImportMember {let url:URL?;let name:String}
    private struct PreparedImport {let folder:URL;let members:[ImportMember]}
    private nonisolated static func prepare(_ url:URL)async throws->PreparedImport {
        try await Task.detached(priority:.userInitiated) {
            let scoped=url.startAccessingSecurityScopedResource()
            defer{if scoped{url.stopAccessingSecurityScopedResource()}}
            let values=try url.resourceValues(forKeys:[.fileSizeKey,.isRegularFileKey])
            guard values.isRegularFile==true,let size=values.fileSize,size<=1024*1024*1024 else{throw LibraryFailure("Seleziona un file o archivio di massimo 1 GB.")}
            let folder=FileManager.default.temporaryDirectory.appendingPathComponent("NWImport-"+UUID().uuidString)
            try FileManager.default.createDirectory(at:folder,withIntermediateDirectories:true)
            do {
                if GameSystem.cartridgeExtensions.contains(url.pathExtension.lowercased()) {
                    let ext=url.pathExtension.lowercased()
                    let megabytes = switch ext {
                        case "nds": 512
                        case "n64","z64","v64": 64
                        default: 32
                    }
                    let limit=megabytes*1024*1024
                    guard size<=limit else{throw LibraryFailure("La cartuccia supera il limite di %lld MB.",Int64(limit/1024/1024))}
                    let target=folder.appendingPathComponent(url.lastPathComponent)
                    try FileManager.default.copyItem(at:url,to:target)
                    return PreparedImport(folder:folder,members:[ImportMember(url:target,name:url.lastPathComponent)])
                }
                let formats=["zip","7z","rar","tar","gz","gzip","bz2","bzip2","xz","lzma","tgz","tbz","tbz2","txz"]
                guard formats.contains(url.pathExtension.lowercased()) else{throw LibraryFailure("Formato non supportato. Scegli una cartuccia delle console elencate oppure ZIP, 7z, RAR, tar, gzip, bzip2 o xz.")}
                let members=try NWCollectionArchiveReader.extract(url,into:folder)
                return PreparedImport(folder:folder,members:members.map{ImportMember(url:$0.temporaryURL,name:$0.name)})
            }catch{try? FileManager.default.removeItem(at:folder);throw error}
        }.value
    }
    func demo(system:GameSystem = .gb)async->LibraryGame? {
        guard let url=Bundle.main.url(forResource:"WayfinderGarden",withExtension:system.rawValue) else {message="La cartuccia dimostrativa non è disponibile.";return nil}
        do {return try await importFile(url,demo:true)}catch{message=error.localizedDescription;return nil}
    }
    func markPlayed(_ id:String)throws {
        try requireStorage()
        guard let game=games.first(where:{$0.id==id}) else {throw LibraryFailure("Questo gioco non è più nella libreria.")}
#if NW_EMUJI_RETRO
        if game.system == .ps1 {
            guard NWPS1Disc.storedBytes(romURL(game)) == game.bytes else {
                throw LibraryFailure("Il disco di «%@» è incompleto. Importa di nuovo i suoi file per ripristinarlo.",game.title)
            }
            try mutate { if let i = games.firstIndex(where: { $0.id == id }) { games[i].lastPlayed = Date() } }
            return
        }
        if game.system.isComputer {
            guard NWComputerSet.bytes(romURL(game)) == game.bytes else {
                throw LibraryFailure("I dischi di «%@» sono incompleti. Importa di nuovo i suoi file per ripristinarli; i salvataggi vengono conservati.",game.title)
            }
            try mutate { if let i = games.firstIndex(where: { $0.id == id }) { games[i].lastPlayed = Date() } }
            return
        }
#endif
#if NW_EMUJI_RETRO
        if isPacked(game) {
            guard Self.packHolds(packedURL(game),id:game.id,bytes:game.bytes) else {throw LibraryFailure("Il file di «%@» è incompleto o è stato modificato. Reimporta la ROM originale prima di avviarlo.",game.title)}
            try mutate{if let i=games.firstIndex(where:{$0.id==id}){games[i].lastPlayed=Date()}}
            return
        }
#endif
        guard let file=try? romURL(game).resourceValues(forKeys:[.isRegularFileKey,.fileSizeKey]),file.isRegularFile==true else {
            throw LibraryFailure("Il file di «%@» non è più presente sul dispositivo. Reimporta la stessa ROM per ripristinarlo; i salvataggi eventualmente presenti vengono conservati.",game.title)
        }
        guard file.fileSize==game.bytes else {throw LibraryFailure("Il file di «%@» è incompleto o è stato modificato. Reimporta la ROM originale prima di avviarlo.",game.title)}
        try mutate{if let i=games.firstIndex(where:{$0.id==id}){games[i].lastPlayed=Date()}}
    }
    func favorite(_ id:String) {do{try mutate{if let i=games.firstIndex(where:{$0.id==id}){games[i].favorite.toggle()}}}catch{message=error.localizedDescription}}
    func rename(_ id:String,to title:String) {
        let clean=title.trimmingCharacters(in:.whitespacesAndNewlines)
        guard !clean.isEmpty else{return}
        do{try mutate{if let i=games.firstIndex(where:{$0.id==id}){games[i].title=String(clean.prefix(120))}}}catch{message=error.localizedDescription}
    }
    func remove(_ id:String) {
        guard let game=games.first(where:{$0.id==id}) else{return}
        do {
            try mutate{games.removeAll{$0.id==id}}
            let stored=storedURL(game)
            try FileManager.default.removeItem(at:stored)
#if NW_EMUJI_RETRO
            if stored==romURL(game) {try? FileManager.default.removeItem(at:packedURL(game))}
#endif
        } catch {message=error.localizedDescription}
    }
}
