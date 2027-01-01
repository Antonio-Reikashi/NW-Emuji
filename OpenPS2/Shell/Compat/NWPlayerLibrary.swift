// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI
import UIKit

enum NWPlayerSystem:String,CaseIterable,Identifiable {
    case psp="PSP",ps2="PS2",gc="GC",wii="Wii",nx="NX",x360="X360",xbox="Xbox",wiiu="WiiU",vn="VN"
    static var allCases:[NWPlayerSystem]{ sharedCases + (ShellOptionalConsole.nx.isOn ? [.nx] : []) + (ShellOptionalConsole.x360.isOn ? [.x360] : []) + (ShellOptionalConsole.xbox.isOn ? [.xbox] : []) + (ShellOptionalConsole.wiiu.isOn ? [.wiiu] : []) + [.vn] }
    static var sharedCases:[NWPlayerSystem]{
#if NW_DOLPHIN
        ShellConsole.wiiBuilt ? [.psp,.ps2,.gc,.wii] : [.psp,.ps2,.gc]
#else
        [.psp,.ps2]
#endif
    }
    var id:String{rawValue}
    var folder:URL {
        switch self {
        case .psp: return NWStorage.games(.psp)
        case .gc: return NWStorage.games(.gc)
        case .wii: return NWStorage.games(.wii)
        case .nx: return ShellSwitchHost.gamesFolder
        case .x360: return ShellX360Host.gamesFolder
        case .xbox: return ShellXboxHost.gamesFolder
        case .wiiu: return ShellWiiUHost.gamesFolder
        case .vn: return ShellNovelHost.gamesFolder
        case .ps2: return URL(fileURLWithPath:ARMSX2Bridge.isoDirectory(),isDirectory:true)
        }
    }
    static let gameCubeTypes:Set<String>=["iso","gcm","ciso","gcz","rvz","wia","dol","elf"]
    static let wiiTypes:Set<String>=["rvz","wia","dol","elf"]
#if NW_NOSWITCH
    static let switchTypes:Set<String>=[]
#else
    static let switchTypes:Set<String>=["nup","znup","nro","nso"]
#endif
    var extensions:Set<String>{self == .vn ? []:self == .wiiu ? ShellWiiUHost.types:self == .x360 ? ["xex"]:self == .xbox ? ShellXboxHost.types:self == .nx ? Self.switchTypes:self == .psp ? ["iso","cso","chd","pbp","elf"]:self == .gc ? Self.gameCubeTypes:self == .wii ? Self.wiiTypes:NWPS2Files.gameTypes}
    var engine:String{self == .vn ? "HTML5":self == .wiiu ? "WiiU":self == .x360 ? "X360":self == .xbox ? "Xbox":self == .nx ? ShellSwitchName.engineLabel:self == .psp ? "PPSSPP":self == .gc || self == .wii ? "Dolphin":"ARMSX2 / PCSX2"}
    var color:Color{self == .vn ? Color(red:0.80,green:0.42,blue:0.52):self == .wiiu ? Color(red:0.16,green:0.62,blue:0.85):self == .x360 ? Color(red:0.33,green:0.69,blue:0.22):self == .xbox ? Color(red:0.20,green:0.52,blue:0.24):self == .nx ? Color(red:0.86,green:0.25,blue:0.22):self == .psp ? Color(red:0.28,green:0.61,blue:0.61):self == .gc ? Color(red:0.75,green:0.41,blue:0.10):self == .wii ? Color(red:0.55,green:0.58,blue:0.66):Color(red:0.57,green:0.40,blue:0.72)}
    var console:ShellConsole{self == .vn ? .vn:self == .wiiu ? .wiiu:self == .x360 ? .x360:self == .xbox ? .xbox:self == .nx ? .nx:self == .psp ? .psp:self == .gc ? .gc:self == .wii ? .wii:.ps2}
    var consoleTitle:String{self == .vn ? "Visual novel":self == .wiiu ? "Wii U":self == .x360 ? "Xbox 360":self == .xbox ? "Xbox":self == .nx ? ShellSwitchName.console:self == .psp ? "PlayStation Portable":self == .gc ? "Nintendo GameCube":self == .wii ? "Nintendo Wii":"PlayStation 2"}
    static func dolphinFolder(for url:URL,chosen:NWPlayerSystem)->NWPlayerSystem {
        if ShellHomebrew.isDolphinExecutable(url) {
            switch ShellHomebrew.console(url) {
            case .gameCube: return .gc
            case .wii: return ShellConsole.wiiBuilt ? .wii : chosen
            case nil: return chosen
            }
        }
        switch ShellDecryptedOnly.disc(url) {
        case .gameCube: return .gc
        case .wiiEncrypted,.wiiDecrypted: return ShellConsole.wiiBuilt ? .wii : chosen
        case .unknown: return chosen
        }
    }
}
struct NWPlayerGame:Identifiable {
    let system:NWPlayerSystem
    let relativePath:String
    var id:String{system.rawValue+"/"+relativePath}
    var url:URL{system.folder.appendingPathComponent(relativePath)}
    var title:String{system == .vn ? ShellNovelHost.title(of:url) : system == .x360 ? ShellX360Host.title(of:url) : system == .xbox ? ShellXboxHost.title(of:url) : system == .wiiu ? ShellWiiUHost.title(of:url) : system == .nx ? ShellSwitchHost.title(of:url) : isHomebrew ? ShellHomebrew.title(url,nested:relativePath.contains("/")) : url.gameTitle}
    var isHomebrew:Bool{(system == .gc || system == .wii) && ShellHomebrew.isDolphinExecutable(url)}
}
extension URL {
    var gameTitle:String {
        let base=deletingPathExtension()
        return ["ps2","psp","gc","wii","3ds","psv","nx","xbox"].contains(base.pathExtension.lowercased()) ? base.deletingPathExtension().lastPathComponent:base.lastPathComponent
    }
}

enum NWPlayerLibrary {
    static func games()->[NWPlayerGame] {
        NWPlayerSystem.allCases.flatMap{system in
            let folder=system.folder
            if system == .vn {
                return ShellNovelHost.library().map { NWPlayerGame(system: .vn, relativePath: $0) }
            }
            if system == .x360 {
                return ShellX360Disc.library(ShellX360Disc.entries(in: folder)).map {
                    NWPlayerGame(system: .x360, relativePath: $0)
                }
            }
            guard let files=FileManager.default.enumerator(at:folder,includingPropertiesForKeys:[.isRegularFileKey,.isSymbolicLinkKey],options:[.skipsHiddenFiles]) else{return [NWPlayerGame]()}
            return files.compactMap{item -> NWPlayerGame? in
                guard let url=item as? URL,system.extensions.contains(url.pathExtension.lowercased()),let values=try? url.resourceValues(forKeys:[.isRegularFileKey,.isSymbolicLinkKey]),values.isRegularFile==true,values.isSymbolicLink != true else{return nil}
                if system == .xbox && ShellXboxHost.isLaterPart(url){return nil}
                if system == .psp && url.lastPathComponent.uppercased()=="PBOOT.PBP"{return nil}
                guard let relativePath=NWPlayerPaths.gameRelativePath(url,in:folder) else{return nil}
                if (system == .gc || system == .wii) && relativePath.contains("/") && ShellHomebrew.isDolphinExecutable(url),
                   let app=ShellHomebrew.appExecutable(in:url.deletingLastPathComponent()),app.lastPathComponent != url.lastPathComponent{return nil}
                return NWPlayerGame(system:system,relativePath:relativePath)
            }
        }.sorted{$0.title.localizedStandardCompare($1.title) == .orderedAscending}
    }
}

struct ShellX360Disc: Sendable, Identifiable {
    let relativePath: String
    let titleID: UInt32
    let number: Int
    let count: Int
    var id: String { relativePath }
    var folder: URL {
        ShellX360Host.gamesFolder.appendingPathComponent(relativePath).deletingLastPathComponent()
    }

    static func metadata(at file: URL, relativePath: String) -> Self? {
        guard let handle = try? FileHandle(forReadingFrom: file) else { return nil }
        defer { try? handle.close() }
        return metadata(relativePath: relativePath) { offset, size in
            do {
                try handle.seek(toOffset: UInt64(offset))
                guard let data = try handle.read(upToCount: size), data.count == size else { return nil }
                return data
            } catch { return nil }
        }
    }

    static func metadata(relativePath: String, read: (Int, Int) -> Data?) -> Self? {
        func word(_ data: Data, _ offset: Int) -> UInt32 {
            data[offset..<(offset + 4)].reduce(UInt32(0)) { ($0 << 8) | UInt32($1) }
        }
        guard let header = read(0, 24), header.starts(with: "XEX2".utf8) else { return nil }
        let length = Int(word(header, 8)), bytes = Int(word(header, 20)) * 8
        guard length <= 4 << 20, bytes > 0, bytes + 24 <= length,
              let table = read(24, bytes) else { return nil }
        var result: Self?
        for index in stride(from: 0, to: bytes, by: 8) {
            let key = word(table, index)
            guard key == 0x40006 || key == 0x3ff else { continue }
            let offset = Int(word(table, index + 4)), size = key == 0x40006 ? 24 : 8
            guard offset >= bytes + 24, offset % 4 == 0, offset + size <= length,
                  let record = read(offset, size) else { return nil }
            if key == 0x3ff {
                guard record[4] == 0 && record[5] == 0 else { return nil }
                continue
            }
            let title = word(record, 12), n = Int(record[18]), total = Int(record[19])
            guard result == nil, title != 0, total > 1, n > 0, n <= total else { return nil }
            result = Self(relativePath: relativePath, titleID: title, number: n, count: total)
        }
        return result
    }

    static func entries(in root: URL) -> [(String, Self?)] {
        let keys: [URLResourceKey] = [.isDirectoryKey, .isRegularFileKey, .isSymbolicLinkKey]
        guard let files = FileManager.default.enumerator(at: root, includingPropertiesForKeys: keys,
                                                         options: [.skipsHiddenFiles]) else { return [] }
        var result: [(String, Self?)] = []
        for case let url as URL in files {
            guard let values = try? url.resourceValues(forKeys: Set(keys)), values.isSymbolicLink != true else { continue }
            if values.isDirectory == true {
                let executable = url.appendingPathComponent(ShellX360Host.executable)
                guard let item = try? executable.resourceValues(forKeys: Set(keys)),
                      item.isRegularFile == true, item.isSymbolicLink != true,
                      let path = NWPlayerPaths.gameRelativePath(executable, in: root) else { continue }
                files.skipDescendants()
                result.append((path, metadata(at: executable, relativePath: path)))
            }
        }
        return result.sorted { $0.0 < $1.0 }
    }

    static func library(_ entries: [(String, Self?)]) -> [String] {
        var games = [String]()
        var first = [UInt32: Self]()
        for (path, disc) in entries {
            guard let disc else { games.append(path); continue }
            if let previous = first[disc.titleID], previous.number <= disc.number { continue }
            first[disc.titleID] = disc
        }
        return games + first.values.map(\.relativePath).sorted()
    }

    static func candidates(_ entries: [(String, Self?)], title: UInt32, count: Int) -> [Self] {
        entries.compactMap { $0.1 }.filter { $0.titleID == title && $0.count == count }
            .sorted { ($0.number, $0.relativePath) < ($1.number, $1.relativePath) }
    }
}
