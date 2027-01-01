// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation
import Combine
import UIKit

@MainActor final class NWPlayerIncoming:ObservableObject {
    static let shared=NWPlayerIncoming()
    @Published private(set) var running=false
    @Published private(set) var message=""
    @Published private(set) var failed=false
    @Published private(set) var fraction:Double?
    @Published private(set) var detail=""
    @Published private(set) var paused=UserDefaults.standard.bool(forKey:"nw.player.incoming.paused")
    @Published private(set) var cancelling=false
    private var activeProgress:Progress?
    private var activeID:UUID?
    func pause(){
        guard running else{return}
        cancelling=true;paused=true
        UserDefaults.standard.set(true,forKey:"nw.player.incoming.paused")
        activeProgress?.cancel()
        detail=L("Interruzione al prossimo blocco. Gli archivi originali restano disponibili.")
    }
    func retry()async{
        guard !running else{return}
        paused=false;UserDefaults.standard.set(false,forKey:"nw.player.incoming.paused")
        await process()
    }
    private struct Manifest:Decodable {let format:Int;let items:[Item]}
    private struct Item:Decodable {let filename:String;let bytes:Int64;let system:String;let imageName:String;let imageBytes:Int64}
    func process()async {
        guard !running,!paused else{return}
        let reports=NWStorage.diagnostics
        let inbox=NWStorage.importFolder,manifestURL=inbox.appendingPathComponent("manifest.json")
        guard FileManager.default.fileExists(atPath:manifestURL.path) else{return}
        running=true;failed=false;cancelling=false;fraction=nil;detail=""
        let wasIdleDisabled=UIApplication.shared.isIdleTimerDisabled
        UIApplication.shared.isIdleTimerDisabled=true
        let background=UIApplication.shared.beginBackgroundTask(withName:"Wayfinder local import"){[weak self] in
            Task{@MainActor in self?.pause()}
        }
        defer{
            activeID=nil;activeProgress=nil;running=false;cancelling=false;fraction=nil
            UIApplication.shared.isIdleTimerDisabled=wasIdleDisabled
            if background != .invalid{UIApplication.shared.endBackgroundTask(background)}
        }
        var receipts:[[String:Any]]=[]
        do {
            let data=try Data(contentsOf:manifestURL)
            guard data.count<=128*1024 else{throw failure(L("Elenco di importazione troppo grande."))}
            let manifest=try JSONDecoder().decode(Manifest.self,from:data)
            guard manifest.format==1,manifest.items.count<=50 else{throw failure(L("Elenco di importazione non valido."))}
            for (index,item) in manifest.items.enumerated() {
                if paused{throw CancellationError()}
                guard let system=NWPlayerSystem(rawValue:item.system),safeName(item.filename),safeName(item.imageName),item.bytes>0,item.bytes<=9*1024*1024*1024,item.imageBytes>0,item.imageBytes<=9*1024*1024*1024 else{throw failure(L("Un gioco nell'elenco non è valido."))}
                let source=inbox.appendingPathComponent(system.rawValue).appendingPathComponent(item.filename)
                let image=system.folder.appendingPathComponent(item.imageName)
                if !FileManager.default.fileExists(atPath:source.path),fileSize(image)==item.imageBytes {
                    receipts.append(["name":item.imageName,"system":system.rawValue,"status":"alreadyImported","bytes":item.imageBytes]);continue
                }
                guard fileSize(source)==item.bytes else{throw failure(L("Trasferimento incompleto: %@",item.filename))}
                if fileSize(image)==item.imageBytes {
                    receipts.append(["name":item.imageName,"system":system.rawValue,"status":"alreadyPresent","bytes":item.imageBytes,"archiveRetained":true])
                    writeReceipt(receipts,documents:reports,complete:false,error:nil)
                    continue
                }
                message=L("Estrazione %ld di %ld · %@",index+1,manifest.items.count,item.imageName)
                let progress=Progress(totalUnitCount:item.imageBytes),id=UUID()
                activeProgress=progress;activeID=id;fraction=0;detail=L("Preparazione dell’archivio…")
                let monitor=Task{[weak self] in
                    while !Task.isCancelled {
                        guard let self,self.running,self.activeID==id else{return}
                        if !self.cancelling {
                            let done=progress.completedUnitCount,total=progress.totalUnitCount
                            self.fraction=total>0 ? min(1,max(0,Double(done)/Double(total))):nil
                            let bytes=ByteCountFormatter.string(fromByteCount:done,countStyle:.file)
                            let target=ByteCountFormatter.string(fromByteCount:total,countStyle:.file)
                            self.detail=done>=total && total>0 ? L("Verifica dell’archivio e archiviazione del gioco…"):L("%@ di %@ estratti",bytes,target)
                        }
                        do{try await Task.sleep(for:.milliseconds(250))}catch{return}
                    }
                }
                defer{monitor.cancel()}
                try await NWPS2Files.importFiles([source],bios:false,psp:system == .psp,progress:progress)
                monitor.cancel();activeID=nil
                if progress.isCancelled || paused{throw CancellationError()}
                guard fileSize(image)==item.imageBytes else{throw failure(L("La dimensione del gioco importato non corrisponde: %@",item.imageName))}
                receipts.append(["name":item.imageName,"system":system.rawValue,"status":"imported","bytes":item.imageBytes])
                if source.standardizedFileURL != image.standardizedFileURL{try FileManager.default.removeItem(at:source)}
                writeReceipt(receipts,documents:reports,complete:false,error:nil)
            }
            try FileManager.default.removeItem(at:manifestURL)
            let retained=receipts.filter{($0["archiveRetained"] as? Bool)==true}.count
            message=retained==1 ? L("Libreria aggiornata · un gioco già presente; archivio conservato senza sostituirlo."):retained>1 ? L("Libreria aggiornata · %ld giochi già presenti; archivi conservati senza sostituirli.",retained):L("Giochi importati · %ld",receipts.count)
            detail="";writeReceipt(receipts,documents:reports,complete:true,error:nil)
        }catch{
            if paused || error is CancellationError || (error as NSError).code==NSUserCancelledError {
                paused=true;UserDefaults.standard.set(true,forKey:"nw.player.incoming.paused")
                message=L("Importazione interrotta");detail=L("I giochi completati e gli archivi originali sono conservati. Riprova riestrae il file incompleto.")
                writeReceipt(receipts,documents:reports,complete:false,error:nil)
            }else{
                failed=true;message=error.localizedDescription;detail=L("Gli archivi originali sono conservati.")
                writeReceipt(receipts,documents:reports,complete:false,error:error.localizedDescription)
            }
        }
    }
    private func safeName(_ text:String)->Bool{!text.isEmpty && text != "." && text != ".." && !text.contains("/") && !text.contains("\\") && !text.contains("\0")}
    private func fileSize(_ url:URL)->Int64? {
        guard let properties=try? url.resourceValues(forKeys:[.isRegularFileKey,.isSymbolicLinkKey,.fileSizeKey]),properties.isRegularFile==true,properties.isSymbolicLink != true,let bytes=properties.fileSize else{return nil}
        return Int64(bytes)
    }
    private func failure(_ text:String)->NSError{NSError(domain:"NWPlayerIncoming",code:1,userInfo:[NSLocalizedDescriptionKey:text])}
    private func writeReceipt(_ items:[[String:Any]],documents:URL,complete:Bool,error:String?){
        var result:[String:Any]=["format":1,"complete":complete,"items":items,"date":ISO8601DateFormatter().string(from:Date())]
        if let error{result["error"]=error}
        if let data=try? JSONSerialization.data(withJSONObject:result,options:.prettyPrinted){try? FileManager.default.createDirectory(at:documents,withIntermediateDirectories:true);try? data.write(to:documents.appendingPathComponent("WayfinderImportReceipt.json"),options:.atomic)}
    }
}
