// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if targetEnvironment(simulator)
import Foundation
@MainActor enum NWAdditionalSmoke {
    static func run(_ library:NWUnifiedLibrary)async {
        let fm=FileManager.default
        let documents=fm.urls(for:.documentDirectory,in:.userDomainMask)[0]
        let fixtures=documents.appendingPathComponent("NWAdditionalFixtures",isDirectory:true)
        let resultURL=documents.appendingPathComponent("NWAdditionalSmoke.json")
        var result:[String:Any]=["passed":false,"phoneTouched":false]
        do {
            let cart=fixtures.appendingPathComponent("Counter.3dsx")
            let vita=fixtures.appendingPathComponent("OwnDemo.vpk")
            let archive=fixtures.appendingPathComponent("Homebrew.zip")
            let known=NWAdditionalSystem.n3ds.folder.appendingPathComponent(cart.lastPathComponent)
            let package=NWAdditionalSystem.psv.folder.appendingPathComponent(vita.lastPathComponent)
            func require(_ condition:Bool,_ message:String)throws{
                if !condition{throw NSError(domain:"NWAdditionalSmoke",code:1,userInfo:[NSLocalizedDescriptionKey:message])}
            }
            await library.importFiles([cart,archive],destination:.n3ds)
            try require(library.message==nil,"3DS import: "+(library.message ?? ""))
            await library.importFiles([vita],destination:.psv)
            try require(library.message==nil,"Vita import: "+(library.message ?? ""))
            let legacyPSP=fixtures.appendingPathComponent("LegacyPSP.elf"),legacyPS2=fixtures.appendingPathComponent("LegacyPS2.elf")
            try Data([1,2,3,4]).write(to:legacyPSP);try Data([5,6,7,8]).write(to:legacyPS2)
            try await NWPS2Files.importFiles([legacyPSP],bios:false,psp:true)
            try await NWPS2Files.importFiles([legacyPS2],bios:false)
            let legacy=NWPlayerLibrary.games()
            try require(legacy.contains{$0.system == .psp && $0.title=="LegacyPSP"},"Legacy PSP import broken")
            try require(legacy.contains{$0.system == .ps2 && $0.title=="LegacyPS2"},"Legacy PS2 import broken")
            let before=try Data(contentsOf:known),vpk=try Data(contentsOf:package)
            try require(before == (try Data(contentsOf:cart)),"3DS bytes changed")
            try require(vpk == (try Data(contentsOf:vita)),"VPK package was changed/extracted")
            result["indexedFiles"]=library.additional.map(\.id)
            try require(library.additional.count==3,"Direct, ZIP and Vita files not indexed")
            let ids=Set(library.additional.map(\.id))
            try require(ids.count==3,"New systems have colliding game identities")
            let id=library.additional.first{$0.system == .n3ds}!.id
            library.rename(id,to:"Il mio homebrew");library.favorite(id);library.refresh()
            try require(library.games.contains{$0.id==id && $0.title=="Il mio homebrew" && $0.favorite},"Metadata lost on refresh")
            try require(library.games.filter{$0.additional != nil}.allSatisfy{$0.lastPlayed==nil},"Unlaunched files marked played")
            try Data([99,88,77]).write(to:cart)
            await library.importFiles([cart],destination:.n3ds)
            try require(try Data(contentsOf:known)==before,"Existing game was overwritten")
            await library.importFiles([vita],destination:.n3ds)
            try require(!fm.fileExists(atPath:NWAdditionalSystem.n3ds.folder.appendingPathComponent(vita.lastPathComponent).path),"VPK treated as 3DS ROM")
            let link=NWAdditionalSystem.n3ds.folder.appendingPathComponent("link.3dsx")
            try fm.createSymbolicLink(at:link,withDestinationURL:known)
            library.refresh();try require(library.additional.count==3,"Symlink indexed as game")
            let cancelled=Progress(totalUnitCount:1);cancelled.cancel()
            do{try await NWPS2Files.importFiles([vita],bios:false,progress:cancelled,customRoot:NWAdditionalSystem.psv.folder,customTypes:["vpk"]);throw NSError(domain:"NWAdditionalSmoke",code:2)}catch is CancellationError{}
            library.message=nil
            result.merge(["passed":true,"imported":3,"vpkPreserved":true,"duplicatesPreserved":true,"wrongSystemRejected":true,"symlinkIgnored":true,"cancelledImportStopped":true,"metadataSurvivesRefresh":true,"unlaunchedNotMarkedPlayed":true]){_,new in new}
#if NW_EXPERIMENTAL_ENGINE_SLICES
            let components=NWAdditionalComponentsProbe()
            result["components"]=components
#endif
        }catch{result["passed"]=false;result["error"]=error.localizedDescription}
        if let data=try? JSONSerialization.data(withJSONObject:nwJSONSafe(result),options:[.prettyPrinted,.sortedKeys]){try? data.write(to:resultURL,options:.atomic)}
    }
}
#endif
