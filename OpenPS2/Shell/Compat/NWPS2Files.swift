// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation
import SwiftUI
import UniformTypeIdentifiers

struct NWPS2Files {
    static let gameTypes=Set(["iso","cso","chd","elf","img","bin","mdf","zso","gz"])
    static let biosTypes=Set(["bin","rom","rom0","rom1","rom2","erom","nvm","mec"])
    static let archives=Set(["zip","7z","rar","tar","gz","gzip","bz2","bzip2","xz","lzma","tgz","tbz","tbz2","txz"])
    static func importFiles(_ urls:[URL],bios:Bool,psp:Bool=false,progress:Progress?=nil,customRoot:URL?=nil,customTypes:Set<String>?=nil)async throws {
        try await Task.detached(priority:.userInitiated){
            let root=customRoot ?? (bios ? NWStorage.bios(.ps2):psp ? NWStorage.games(.psp):URL(fileURLWithPath:ARMSX2Bridge.isoDirectory(),isDirectory:true))
            let supported=customTypes ?? (bios ? biosTypes:psp ? Set(["iso","cso","chd","pbp","elf"]):gameTypes)
            try FileManager.default.createDirectory(at:root,withIntermediateDirectories:true)
            var imported=0
            var refused=0
            for url in urls {
                if progress?.isCancelled==true{throw CancellationError()}
                let scoped=url.startAccessingSecurityScopedResource();defer{if scoped{url.stopAccessingSecurityScopedResource()}}
                let temporary=FileManager.default.temporaryDirectory.appendingPathComponent("NWPS2Import-"+UUID().uuidString,isDirectory:true)
                try FileManager.default.createDirectory(at:temporary,withIntermediateDirectories:true)
                defer{try? FileManager.default.removeItem(at:temporary)}
                let suffix=url.pathExtension.lowercased()
                var files:[(URL,String)]=[]
                if archives.contains(suffix) {
                    let values=try url.resourceValues(forKeys:[.fileSizeKey,.isRegularFileKey])
                    guard values.isRegularFile==true,(values.fileSize ?? Int.max)<=9*1024*1024*1024 else{throw failure("L'archivio supera i 9 GB o non è un file regolare.")}
                    files=try NWArchiveReader.extract(url,into:temporary,progress:progress).compactMap{member in member.temporaryURL.map{($0,member.name)}}
                }else{files=[(url,url.lastPathComponent)]}
                for (source,name) in files {
                    if progress?.isCancelled==true{throw CancellationError()}
                    let filename=(name as NSString).lastPathComponent
                    let ext=(filename as NSString).pathExtension.lowercased()
                    if ShellDecryptedOnly.refuses(source,name:filename,root:root){refused+=1;continue}
                    guard supported.contains(ext) else{continue}
                    let values=try source.resourceValues(forKeys:[.fileSizeKey,.isRegularFileKey,.isSymbolicLinkKey])
                    guard values.isRegularFile==true,values.isSymbolicLink != true,let size=values.fileSize,size>0,size<=(bios ? 8*1024*1024:64*1024*1024*1024) else{throw failure("Un file non è valido o supera la dimensione consentita.")}
                    let destination=root.appendingPathComponent(filename)
                    if destination.standardizedFileURL.path==source.standardizedFileURL.path{imported+=1;continue}
                    if FileManager.default.fileExists(atPath:destination.path){continue}
                    try place(source,at:destination)
                    imported+=1
                }
            }
            if refused>0{throw failure(ShellDecryptedOnly.message)}
            guard imported>0 else{throw failure(bios ? "Nessun nuovo file BIOS supportato. I file già importati sono conservati.":"Nessun nuovo disco o ELF supportato. I giochi già presenti sono conservati.")}
        }.value
    }
    private static let copiedLock=NSLock()
    nonisolated(unsafe) private static var copied:[String]=[]
    static func takeCopied()->[String]{copiedLock.lock();defer{copied=[];copiedLock.unlock()};return copied}
    @discardableResult static func place(_ source:URL,at destination:URL)throws->Bool {
        let fm=FileManager.default
        if movable(source,into:destination.deletingLastPathComponent()) {
            let own=[NWStorage.documents,fm.temporaryDirectory].contains{source.standardizedFileURL.resolvingSymlinksInPath().path.hasPrefix($0.standardizedFileURL.resolvingSymlinksInPath().path+"/")}
            if own {
                if (try? fm.moveItem(at:source,to:destination)) != nil{return true}
            }else{
                var moved=false,blocked:NSError?
                let coordinator=NSFileCoordinator()
                coordinator.coordinate(writingItemAt:source,options:.forMoving,writingItemAt:destination,options:.forReplacing,error:&blocked){from,to in
                    coordinator.item(at:from,willMoveTo:to)
                    if (try? fm.moveItem(at:from,to:to)) != nil{moved=true;coordinator.item(at:from,didMoveTo:to)}
                }
                if moved{return true}
            }
        }
        let needed=bytes(source)
        if let free=try? destination.deletingLastPathComponent().resourceValues(forKeys:[.volumeAvailableCapacityForImportantUsageKey]).volumeAvailableCapacityForImportantUsage,needed+256*1024*1024>free {
            throw failure("Non c'è abbastanza spazio libero. Libera spazio sul dispositivo e riprova.")
        }
        let pending=destination.deletingLastPathComponent().appendingPathComponent(".import-"+UUID().uuidString)
        do{try fm.copyItem(at:source,to:pending);try fm.moveItem(at:pending,to:destination)}catch{try? fm.removeItem(at:pending);throw error}
        copiedLock.lock();copied.append(source.lastPathComponent);copiedLock.unlock()
        return false
    }
    private static func movable(_ source:URL,into folder:URL)->Bool {
        guard let from=try? source.resourceValues(forKeys:[.volumeIdentifierKey,.isUbiquitousItemKey]),from.isUbiquitousItem != true,
              let to=try? folder.resourceValues(forKeys:[.volumeIdentifierKey]),
              let a=from.volumeIdentifier as? NSObject,let b=to.volumeIdentifier as? NSObject else{return false}
        return a.isEqual(b)
    }
    private static func bytes(_ url:URL)->Int64 {
        guard (try? url.resourceValues(forKeys:[.isDirectoryKey]).isDirectory)==true else{return Int64((try? url.resourceValues(forKeys:[.fileSizeKey]).fileSize) ?? 0)}
        var total:Int64=0
        let walker=FileManager.default.enumerator(at:url,includingPropertiesForKeys:[.fileSizeKey])
        while let file=walker?.nextObject() as? URL{total+=Int64((try? file.resourceValues(forKeys:[.fileSizeKey]).fileSize) ?? 0)}
        return total
    }
    private static func failure(_ message:String)->NSError{NSError(domain:"NWPS2Import",code:1,userInfo:[NSLocalizedDescriptionKey:NSLocalizedString(message,comment:"")])}
}
