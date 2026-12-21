// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation
import CryptoKit

@MainActor enum NWCollectionMigration {
    private struct Index:Decodable {let version:Int;let games:[LibraryGame]}
    static func importFolder(_ selected:URL,into library:GameLibrary)async throws->String {
        let scoped=selected.startAccessingSecurityScopedResource();defer{if scoped{selected.stopAccessingSecurityScopedResource()}}
        let root=selected.standardizedFileURL.resolvingSymlinksInPath()
        let indexURL=try member("library.json",root:root,maxBytes:8*1024*1024)
        let index=try JSONDecoder().decode(Index.self,from:Data(contentsOf:indexURL))
        guard index.version==1,index.games.count<=10000,Set(index.games.map(\.id)).count==index.games.count else{throw LibraryFailure("Indice Collection non valido. Seleziona la cartella GameLibrary originale.")}
        var added=0,failures:[String]=[]
        for game in index.games {
            do{
                guard game.id.count==64,game.id.allSatisfy(\.isHexDigit),game.filename==game.id+"."+game.system.romExtension else{throw LibraryFailure("Identità o nome della cartuccia non valido.")}
                let rom=try member("ROMs/"+game.filename,root:root,maxBytes:512*1024*1024)
                let expectedBytes=game.bytes,expectedID=game.id
                let valid=try await Task.detached(priority:.userInitiated){
                    let data=try Data(contentsOf:rom,options:.mappedIfSafe)
                    return data.count==expectedBytes && SHA256.hash(data:data).map({String(format:"%02x",$0)}).joined()==expectedID
                }.value
                guard valid else{throw LibraryFailure("Cartuccia incompleta o modificata.")}
                let imported:LibraryGame
                if let existing=library.games.first(where:{$0.id==game.id}){imported=existing}
                else{
                    imported=try await library.importFile(rom,titleOverride:game.title)
                    if game.favorite{library.favorite(imported.id)}
                    if imported.system != game.system,library.alternativeSystems(for:imported).contains(game.system){library.changeSystem(imported,to:game.system)}
                }
                guard imported.id==game.id else{throw LibraryFailure("Identità importata diversa; copia originale conservata.")}
                let saves=library.saveFolder(imported);try FileManager.default.createDirectory(at:saves,withIntermediateDirectories:true)
                for name in ["battery.sav","resume.state","preview.png"] {
                    let path="Saves/"+game.id+"/"+name
                    if FileManager.default.fileExists(atPath:root.appendingPathComponent(path).path){
                        let source=try member(path,root:root,maxBytes:32*1024*1024),target=saves.appendingPathComponent(name)
                        if !FileManager.default.fileExists(atPath:target.path){try FileManager.default.copyItem(at:source,to:target)}
                    }
                }
                added+=1
            }catch{failures.append(game.title+": "+error.localizedDescription)}
        }
        return "\(added) cartucce recuperate. Salvataggi già presenti conservati.\n"+failures.prefix(12).joined(separator:"\n")
    }
    private static func member(_ path:String,root:URL,maxBytes:Int)throws->URL {
        let file=root.appendingPathComponent(path).standardizedFileURL,resolved=file.resolvingSymlinksInPath()
        guard resolved.path.hasPrefix(root.path+"/"),resolved.path==file.path else{throw LibraryFailure("Collegamento o percorso esterno alla libreria.")}
        let info=try file.resourceValues(forKeys:[.isRegularFileKey,.isSymbolicLinkKey,.fileSizeKey])
        guard info.isRegularFile==true,info.isSymbolicLink != true,let bytes=info.fileSize,bytes>=0,bytes<=maxBytes else{throw LibraryFailure("File non valido o troppo grande.")}
        return file
    }
}
