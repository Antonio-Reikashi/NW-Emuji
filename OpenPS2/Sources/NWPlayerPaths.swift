// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import Foundation

enum NWPlayerPaths {
    static func gameRelativePath(_ file:URL,in directory:URL)->String? {
        guard file.isFileURL,directory.isFileURL,!file.pathComponents.contains("..") else{return nil}
        let root=directory.standardizedFileURL.resolvingSymlinksInPath().pathComponents
        let candidate=file.standardizedFileURL.resolvingSymlinksInPath().pathComponents
        guard candidate.count>root.count,Array(candidate.prefix(root.count))==root else{return nil}
        return candidate.dropFirst(root.count).joined(separator:"/")
    }
}

enum NWStorage {
    enum Console:String,CaseIterable {
        case ps2="PS2",psp="PSP",vita="PS Vita",n3ds="3DS",gc="GameCube",wii="Wii"
    }
    enum Kind:String,CaseIterable {
        case games="Games",bios="BIOS",cheats="Cheats",saves="Saves",states="States",mods="Mods"
    }

    static var documents:URL{FileManager.default.urls(for:.documentDirectory,in:.userDomainMask)[0]}
    static var applicationSupport:URL{FileManager.default.urls(for:.applicationSupportDirectory,in:.userDomainMask)[0]}

    static func folder(_ kind:Kind,_ console:Console)->URL {
        documents.appendingPathComponent(kind.rawValue,isDirectory:true).appendingPathComponent(kind == .games && console == .vita ? vitaGamesFolder:console.rawValue,isDirectory:true)
    }
    static let vitaGamesFolder="PSV"
    static func games(_ console:Console)->URL{folder(.games,console)}
    static func bios(_ console:Console)->URL{folder(.bios,console)}
    static func cheats(_ console:Console)->URL{folder(.cheats,console)}
    static func saves(_ console:Console)->URL{folder(.saves,console)}
    static func states(_ console:Console)->URL{folder(.states,console)}
    static func mods(_ console:Console)->URL{folder(.mods,console)}
    static var importFolder:URL{documents.appendingPathComponent("Import",isDirectory:true)}

    static let retroFolders:[String:String]=[
        "ps1":"PS1","gb":"GB","gbc":"GBC","gba":"GBA","nds":"DS","nes":"NES","snes":"SNES",
        "md":"MD","sms":"SMS","gg":"GG","sg1000":"SG-1000","pce":"PCE","sgx":"SGX",
        "ws":"WS","wsc":"WSC","msx":"MSX","msx2":"MSX2","a26":"2600","n64":"N64",
        "c64":"C64","amiga":"Amiga","cpc":"CPC","zx":"ZX Spectrum",
    ]
    static func retroGames(_ system:String)->URL? {
        retroFolders[system].map{documents.appendingPathComponent(Kind.games.rawValue,isDirectory:true).appendingPathComponent($0,isDirectory:true)}
    }

    static var engines:URL{applicationSupport.appendingPathComponent("Engines",isDirectory:true)}
    static func engine(_ name:String)->URL{engines.appendingPathComponent(name,isDirectory:true)}
    static var ps2Engine:URL{engine("PCSX2")}
    static var pspMemoryStick:URL{engine("PSP")}
    static var vitaEngine:URL{engine("Vita")}
    static var dolphinUser:URL{engine("Dolphin")}
    static var n3dsEngine:URL{engine("3DS")}
    static var collectionLibrary:URL{engine("Collection").appendingPathComponent("GameLibrary",isDirectory:true)}

    static var preparedRoot:URL{applicationSupport.appendingPathComponent("Prepared",isDirectory:true)}
    static func keepPrepared(_ name:String,from old:URL,in root:URL)->URL {
        let files=FileManager.default
        let folder=root.appendingPathComponent(name,isDirectory:true),earlier=old.appendingPathComponent(name,isDirectory:true)
        try? files.createDirectory(at:root,withIntermediateDirectories:true)
        var marked=root,values=URLResourceValues()
        values.isExcludedFromBackup=true
        try? marked.setResourceValues(values)
        if !files.fileExists(atPath:folder.path) {
            do{try files.moveItem(at:earlier,to:folder)}
            catch{try? files.createDirectory(at:folder,withIntermediateDirectories:true)}
        }
        return folder
    }
    static func prepared(_ name:String)->URL {
        keepPrepared(name,from:FileManager.default.urls(for:.cachesDirectory,in:.userDomainMask)[0],in:preparedRoot)
    }

    static var diagnostics:URL{applicationSupport.appendingPathComponent("Diagnostics",isDirectory:true)}
    static func diagnosticsFile(_ name:String)->URL {
        try? FileManager.default.createDirectory(at:diagnostics,withIntermediateDirectories:true)
        return diagnostics.appendingPathComponent(name)
    }
    static var logs:URL{diagnostics.appendingPathComponent("logs",isDirectory:true)}
    static var study:URL{applicationSupport.appendingPathComponent("Study",isDirectory:true)}
    static var layoutState:URL{applicationSupport.appendingPathComponent("StorageLayout",isDirectory:true)}

    static func dolphinConsole(gameID:String)->Console {
        guard let first=gameID.uppercased().first else{return .gc}
        return first=="R" || first=="S" ? .wii:.gc
    }

    static func built(_ console:Console)->Bool {
        switch console {
        case .ps2,.psp,.vita: return true
        case .gc,.wii:
#if NW_DOLPHIN
            return true
#else
            return false
#endif
        case .n3ds:
#if NW_UNIFIED_COLLECTION && NW_EXPERIMENTAL_ENGINE_SLICES
            return true
#else
            return false
#endif
        }
    }

    static let n3dsSystemFolder:Bool={
        false
    }()
    static var n3dsSysdata:URL{n3dsEngine.appendingPathComponent("User/Azahar/sysdata",isDirectory:true)}

    static let visible:[(Kind,[Console])]=[
        (.games,[.ps2,.psp,.vita,.n3ds,.gc,.wii]),
        (.bios,n3dsSystemFolder ? [.ps2,.n3ds]:[.ps2]),
        (.cheats,Console.allCases),
        (.saves,[.ps2,.psp,.n3ds,.gc,.wii]),
        (.states,[.ps2,.psp,.n3ds,.gc,.wii]),
        (.mods,Console.allCases),
    ]

    static var links:[(link:URL,target:URL)] {
        let ps2=ps2Engine,psp=pspMemoryStick
        let azahar=n3dsEngine.appendingPathComponent("User/Azahar",isDirectory:true)
        let all:[(Console,URL,URL)]=[
            (.ps2,ps2.appendingPathComponent("iso"),games(.ps2)),
            (.ps2,ps2.appendingPathComponent("bios"),bios(.ps2)),
            (.ps2,ps2.appendingPathComponent("memcards"),saves(.ps2)),
            (.ps2,ps2.appendingPathComponent("sstates"),states(.ps2)),
            (.ps2,ps2.appendingPathComponent("savestates"),states(.ps2)),
            (.ps2,ps2.appendingPathComponent("cheats"),cheats(.ps2)),
            (.ps2,ps2.appendingPathComponent("patches"),mods(.ps2).appendingPathComponent("patches")),
            (.ps2,ps2.appendingPathComponent("textures"),mods(.ps2).appendingPathComponent("textures")),
            (.psp,psp.appendingPathComponent("GAME"),games(.psp)),
            (.psp,psp.appendingPathComponent("SAVEDATA"),saves(.psp)),
            (.psp,psp.appendingPathComponent("PPSSPP_STATE"),states(.psp)),
            (.psp,psp.appendingPathComponent("Cheats"),cheats(.psp)),
            (.psp,psp.appendingPathComponent("TEXTURES"),mods(.psp)),
            (.gc,dolphinUser.appendingPathComponent("GC"),saves(.gc)),
            (.wii,dolphinUser.appendingPathComponent("Wii/title/00010000"),saves(.wii)),
            (.wii,dolphinUser.appendingPathComponent("Load/Riivolution"),mods(.wii).appendingPathComponent("Riivolution")),
            (.n3ds,azahar.appendingPathComponent("sdmc"),saves(.n3ds)),
            (.n3ds,azahar.appendingPathComponent("cheats"),cheats(.n3ds)),
            (.n3ds,n3dsSysdata,bios(.n3ds)),
            (.n3ds,azahar.appendingPathComponent("load"),mods(.n3ds)),
        ]
        return all.filter{built($0.0) && (n3dsSystemFolder || $0.1 != n3dsSysdata)}.map{($0.1,$0.2)}
    }

    static var sharedLinks:[(folder:URL,gc:URL,wii:URL)] {
        guard built(.gc) else{return []}
        return [
            (dolphinUser.appendingPathComponent("GameSettings"),cheats(.gc),cheats(.wii)),
            (dolphinUser.appendingPathComponent("Load/Textures"),mods(.gc).appendingPathComponent("Textures"),mods(.wii).appendingPathComponent("Textures")),
        ]
    }

    static var vitaCopies:[(engine:URL,visible:URL,own:Set<String>)] {
        [
            (vitaEngine.appendingPathComponent("cheats"),cheats(.vita),[]),
            (vitaEngine.appendingPathComponent("patch"),mods(.vita).appendingPathComponent("patch"),["patchlist.xml","patch_config.xml"]),
            (vitaEngine.appendingPathComponent("shared/textures"),mods(.vita).appendingPathComponent("textures"),[]),
        ]
    }
}
