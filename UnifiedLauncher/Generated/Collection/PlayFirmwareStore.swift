import Foundation
import SwiftUI
import UniformTypeIdentifiers

enum PlayFirmwareStore {
    struct Requirement:Identifiable {
        let file:String;let bytes:Int;let title:String
        var id:String{file}
    }
    static func requirements(for system:GameSystem)->[Requirement] {
        switch system {
        case .ws:return [.init(file:"ws-boot.bin",bytes:4096,title:"WonderSwan · Boot ROM")]
        case .wsc:return [.init(file:"wsc-boot.bin",bytes:8192,title:"WonderSwan Color · Boot ROM")]
        case .msx:return [.init(file:"msx-bios.bin",bytes:32768,title:"MSX · BIOS / BASIC")]
        case .msx2:return [.init(file:"msx2-bios.bin",bytes:32768,title:"MSX2 · BIOS / BASIC"),.init(file:"msx2-sub.bin",bytes:16384,title:"MSX2 · Sub-ROM")]
        default:return []
        }
    }
    static func directory()throws->URL {
        let folder=NWStorage.collectionLibrary.appendingPathComponent("Firmware",isDirectory:true)
        try FileManager.default.createDirectory(at:folder,withIntermediateDirectories:true);return folder
    }
    static func available(_ requirement:Requirement)->Bool {
        guard let folder=try? directory(),let info=try? folder.appendingPathComponent(requirement.file).resourceValues(forKeys:[.fileSizeKey,.isRegularFileKey]) else{return false}
        return info.isRegularFile==true && info.fileSize==requirement.bytes
    }
    static func missing(for system:GameSystem)->[String]{
#if NW_EMUJI_RETRO
        if system == .ws || system == .wsc || system.isComputer { return [] }
#endif
        return requirements(for:system).filter{!available($0)}.map(\.file)}
#if !NW_EMUJI_RETRO
    static func importFile(_ source:URL,as requirement:Requirement)throws {
        let scoped=source.startAccessingSecurityScopedResource();defer{if scoped{source.stopAccessingSecurityScopedResource()}}
        let info=try source.resourceValues(forKeys:[.fileSizeKey,.isRegularFileKey])
        guard info.isRegularFile==true,info.fileSize==requirement.bytes else{throw LibraryFailure("Per \\(requirement.title) serve un file di \\(requirement.bytes) byte.")}
        let data=try Data(contentsOf:source);guard data.count==requirement.bytes else{throw LibraryFailure("Il file del firmware è cambiato durante la lettura.")}
        try data.write(to:directory().appendingPathComponent(requirement.file),options:.atomic)
    }
#endif
}
#if !NW_EMUJI_RETRO
struct PlayFirmwareSection:View {
    var body:some View {
        Section("Console e firmware") {
            NavigationLink {PlayFirmwareView()} label:{Label("Firmware delle console",systemImage:"internaldrive")}
            Text("Importa i tuoi firmware per WonderSwan e MSX. DS usa BIOS sostitutivi liberi. Nessun firmware viene scaricato.").font(.custom("Georgia",size:13)).foregroundStyle(.secondary)
        }
    }
}
struct PlayFirmwareView:View {
    @State private var selected:PlayFirmwareStore.Requirement?
    @State private var importing=false
    @State private var message:String?
    @State private var revision=0
    var body:some View {
        List {
            Section {Text("Scegli file ottenuti dalle tue console. Puoi usare qualsiasi nome: il launcher li copia con il nome previsto dal core. Il controllo della dimensione non certifica il contenuto del BIOS.").font(.custom("Georgia",size:14))}
            ForEach([GameSystem.ws,.wsc,.msx,.msx2]){system in
                Section(system.title) {
                    ForEach(PlayFirmwareStore.requirements(for:system)){item in
                        Button{selected=item;importing=true}label:{
                            HStack {
                                VStack(alignment:.leading){Text(item.title);Text("\(item.file) · \(item.bytes / 1024) KB").font(.caption).foregroundStyle(.secondary)}
                                Spacer();Image(systemName:PlayFirmwareStore.available(item) ? "checkmark.circle.fill":"plus.circle").foregroundStyle(PlayFirmwareStore.available(item) ? .green:.secondary)
                            }
                        }.buttonStyle(.plain)
                    }
                }
            }
            Section("Nintendo DS") {Text("BIOS sostitutivi liberi ARM7/ARM9 già inclusi. Supporto beta; DSi non incluso.")}
            if let message {Section{Text(message).foregroundStyle(.secondary)}}
        }.id(revision).font(.custom("Georgia",size:16)).navigationTitle("Firmware")
            .fileImporter(isPresented:$importing,allowedContentTypes:[.data]){result in
                do{guard let item=selected else{return};try PlayFirmwareStore.importFile(result.get(),as:item);message="Importato "+item.file;revision+=1}
                catch{message=error.localizedDescription}
            }
    }
}
#endif
