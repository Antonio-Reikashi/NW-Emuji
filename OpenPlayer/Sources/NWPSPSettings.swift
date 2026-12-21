// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI
import UIKit

private struct PSPPageLink:Identifiable {let id:String;let title:String}
private enum PSPSettingsDestination:Hashable {
    case native(String), controls, study, presentation, notices
}
private struct PSPRow:Identifiable {
    let raw:[String:Any]
    var id:String{raw["id"] as? String ?? ""}
    var title:String{raw["title"] as? String ?? ""}
    var hint:String{raw["hint"] as? String ?? ""}
    var kind:Int{raw["type"] as? Int ?? -1}
    var enabled:Bool{raw["enabled"] as? Bool ?? false}
    var choices:[[String:Any]]{raw["choices"] as? [[String:Any]] ?? []}
    var number:Double{(raw["value"] as? NSNumber)?.doubleValue ?? 0}
}
private struct PSPRowSection:Identifiable {
    let id:String
    var title:String
    var rows:[PSPRow]
    var footer:[String]=[]
}
private struct PSPPageAppearance {
    let icon:String
    let group:String
    static func forPage(_ id:String)->PSPPageAppearance {
        switch id {
        case "GameSettingsGeneral":return .init(icon:"slider.horizontal.3",group:"Emulazione")
        case "GameSettingsSystem":return .init(icon:"cpu",group:"Emulazione")
        case "GameSettingsGraphics":return .init(icon:"paintbrush",group:"Emulazione")
        case "GameSettingsAudio":return .init(icon:"speaker.wave.2",group:"Emulazione")
        case "GameSettingsControls":return .init(icon:"gamecontroller",group:"Comandi e collegamenti")
        case "GameSettingsNetworking":return .init(icon:"network",group:"Comandi e collegamenti")
        default:return .init(icon:"wrench.and.screwdriver",group:"Strumenti")
        }
    }
}
private final class PSPPreferences:ObservableObject {
    @Published var schema:NSDictionary
    @Published var busy=false
    @Published var error:String?
    @Published var presentationReady=false
    private var pendingPage:String?
    let action:(String,NSDictionary)->Void
    init(_ values:NSDictionary,action:@escaping(String,NSDictionary)->Void){schema=values;self.action=action}
    var pages:[PSPPageLink]{(schema["pages"] as? [[String:String]] ?? []).compactMap{entry in guard let id=entry["id"] else{return nil};return PSPPageLink(id:id,title:entry["title"] ?? id)}}
    var rows:[PSPRow]{(schema["rows"] as? [[String:Any]] ?? []).filter{$0["visible"] as? Bool ?? false}.map{PSPRow(raw:$0)}}
    func load(_ id:String){if busy{pendingPage=id;return};pendingPage=nil;busy=true;action("page",["page":id])}
    func send(_ command:String,_ row:PSPRow,_ value:Any=NSNull()){
        guard !busy else{return};busy=true
        action(command,["page":schema["page"] ?? "","generation":schema["generation"] ?? 0,"index":row.raw["index"] ?? -1,"value":value])
    }
    func receive(_ values:NSDictionary?,_ message:String?){
        busy=false;if let values{schema=values};error=message
        let next=pendingPage;pendingPage=nil
        if message==nil,let next,next != schema["page"] as? String{load(next)}
    }
}
private struct PSPSettingsRoot:View {
    @ObservedObject var model:PSPPreferences
    @State private var path:[PSPSettingsDestination]=[]
    var body:some View {
        NavigationStack(path:$path) {
            List {
                Section {
                    NavigationLink(value:PSPSettingsDestination.study){
                        HStack(spacing:12){
                            Image(uiImage:UIImage(named:"WayfinderCompass.png") ?? UIImage()).resizable().scaledToFit().frame(width:28,height:28).accessibilityHidden(true)
                            Text("Studio nel gioco")
                        }
                    }.accessibilityIdentifier("nw.psp.settings.study")
                    NavigationLink(value:PSPSettingsDestination.controls){Label("Controller Wayfinder",systemImage:"gamecontroller")}.accessibilityIdentifier("nw.psp.settings.controls")
                    NavigationLink(value:PSPSettingsDestination.presentation){Label("Schermo e comandi",systemImage:"rectangle.inset.filled")}.accessibilityIdentifier("nw.psp.settings.presentation")
                } header:{Text("Nihongo Wayfinder")}
                if model.presentationReady {
                    ForEach(["Emulazione","Comandi e collegamenti","Strumenti"],id:\.self){group in
                        let pages=model.pages.filter{PSPPageAppearance.forPage($0.id).group==group}
                        if !pages.isEmpty {
                            Section(group){
                                ForEach(pages){page in
                                    NavigationLink(value:PSPSettingsDestination.native(page.id)){
                                        Label(page.title,systemImage:PSPPageAppearance.forPage(page.id).icon)
                                    }.accessibilityIdentifier("nw.psp.native.page.\(page.id)")
                                }
                            }
                        }
                    }
                } else {
                    Section{ProgressView("Apertura impostazioni…")}
                }
                Section {
                    NavigationLink(value:PSPSettingsDestination.notices){Label("Informazioni e licenze",systemImage:"doc.text")}
                } footer:{
                    Text(model.schema["scope"] as? String ?? "Configurazione PSP")
                    Text("Le modifiche vengono salvate con Fine.")
                }
            }.listStyle(.insetGrouped).navigationTitle("Impostazioni PSP").navigationBarTitleDisplayMode(.inline)
                .navigationDestination(for:PSPSettingsDestination.self){destination in
                    switch destination {
                    case .native(let id):PSPNativePage(model:model,pageID:id)
                    case .controls:Form{PSPPhysicalControllerSection();PlayControllerSection()}.navigationTitle("Controller Wayfinder")
                    case .study:PSPStudySettings(model:model)
                    case .presentation:PSPPresentationSettings()
                    case .notices:PSPNotices()
                    }
                }
                .toolbar{ToolbarItem(placement:.confirmationAction){Button("Fine"){model.action("close",[:])}.accessibilityIdentifier("nw.psp.settings.done")}}
        }.font(.custom("Georgia",size:16)).tint(Color(red:0.46,green:0.34,blue:0.63)).accessibilityIdentifier("nw.psp.settings")
            .alert("Impostazioni PSP",isPresented:Binding(get:{model.error != nil},set:{if !$0{model.error=nil}})){Button("OK",role:.cancel){model.error=nil}} message:{Text(model.error ?? "")}
    }
}
private struct PSPNativePage:View {
    @ObservedObject var model:PSPPreferences
    let pageID:String
    var body:some View {
        Form {
            if model.busy && model.schema["page"] as? String != pageID {ProgressView("Caricamento…")}
            else if model.schema["page"] as? String == pageID {
                if let notice=model.rows.compactMap({$0.raw["hostNotice"] as? String}).first{
                    Section{Label(notice,systemImage:"rectangle.inset.filled").font(.custom("Georgia",size:13)).foregroundStyle(.secondary)}
                }
                ForEach(sections){section in
                    Section {
                        ForEach(section.rows){row in
                            VStack(alignment:.leading,spacing:7){
                                control(row).accessibilityIdentifier("nw.psp.native.setting.\(pageID).\(row.raw["key"] as? String ?? "")")
                                if !row.hint.isEmpty{Text(row.hint).font(.custom("Georgia",size:12)).foregroundStyle(.secondary)}
                                if !row.enabled,let reason=row.raw["reason"] as? String,!reason.isEmpty{
                                    Text(reason).font(.custom("Georgia",size:12)).foregroundStyle(.secondary)
                                }
                            }.padding(.vertical,3)
                        }
                    } header:{
                        if !section.title.isEmpty{Text(section.title)}
                    } footer:{
                        if !section.footer.isEmpty{Text(section.footer.joined(separator:"\n\n"))}
                    }
                }
            }
        }.listStyle(.insetGrouped).navigationTitle(model.schema["page"] as? String==pageID ? model.schema["title"] as? String ?? "PSP":"PSP")
            .font(.custom("Georgia",size:16)).disabled(model.busy).onAppear{model.load(pageID)}
            .toolbar{ToolbarItem(placement:.confirmationAction){Button("Fine"){model.action("close",[:])}.accessibilityIdentifier("nw.psp.settings.done")}}
    }
    private var sections:[PSPRowSection] {
        var result:[PSPRowSection]=[]
        var current=PSPRowSection(id:"start",title:"",rows:[])
        for row in model.rows {
            if row.kind==0 {
                if !current.rows.isEmpty || !current.footer.isEmpty || !current.title.isEmpty{result.append(current)}
                current=PSPRowSection(id:row.id,title:row.title,rows:[])
            }else{current.rows.append(row)}
        }
        if !current.rows.isEmpty || !current.title.isEmpty{result.append(current)}
        return result.map{section in
            var group=section
            while let last=group.rows.last,last.kind==8{
                group.footer.insert(last.title,at:0);group.rows.removeLast()
            }
            return group
        }
    }
    @ViewBuilder private func control(_ row:PSPRow)->some View {
        switch row.kind {
        case 0:Text(row.title).font(.custom("Georgia",size:14)).foregroundStyle(.secondary)
        case 1:Toggle(row.title,isOn:Binding(get:{row.raw["value"] as? Bool ?? false},set:{model.send("set",row,$0)})).disabled(!row.enabled)
        case 2:
            Picker(row.title,selection:Binding(get:{Int(row.number)},set:{model.send("set",row,$0)})) {
                ForEach(Array(row.choices.enumerated()),id:\.offset){_,choice in Text(choice["title"] as? String ?? "").tag(choice["value"] as? Int ?? 0)}
            }.pickerStyle(.menu).disabled(!row.enabled)
        case 3:
            Picker(row.title,selection:Binding(get:{row.raw["value"] as? String ?? ""},set:{model.send("set",row,$0)})) {
                ForEach(Array(row.choices.enumerated()),id:\.offset){_,choice in Text(choice["title"] as? String ?? "").tag(choice["value"] as? String ?? "")}
            }.pickerStyle(.menu).disabled(!row.enabled)
        case 4,5:
            if row.raw["native"] as? Bool ?? false {nativeButton(row)}
            else {PSPNativeSlider(row:row){model.send("set",row,$0)}.disabled(!row.enabled)}
        case 6,9:nativeButton(row)
        case 7:HStack{Text(row.title);Spacer();Text(row.raw["detail"] as? String ?? "").foregroundStyle(.secondary)}
        case 8:Text(row.title).font(.custom("Georgia",size:13)).foregroundStyle(.secondary)
        case 10:
            if let next=row.raw["page"] as? String {NavigationLink(row.title,value:PSPSettingsDestination.native(next)).disabled(!row.enabled)}
            else {nativeButton(row)}
        default:nativeButton(row)
        }
    }
    private func nativeButton(_ row:PSPRow)->some View {
        Button {model.send("native",row)} label:{HStack{Text(row.title.isEmpty ? "Apri impostazioni":row.title);Spacer();Image(systemName:"chevron.right").font(.caption.weight(.semibold)).foregroundStyle(.tertiary)}}.foregroundStyle(.primary).disabled(!row.enabled)
    }
}
private struct PSPPresentationSettings:View {
    @AppStorage("nw.psp.presentation.native") private var nativePresentation=false
    var body:some View {
        Form {
            Section {
                Toggle("Disposizione nativa PPSSPP",isOn:$nativePresentation).accessibilityIdentifier("nw.psp.presentation.native")
            } header:{Text("Schermo e comandi")} footer:{
                Text(nativePresentation ? "Comandi touch e disposizione dello schermo seguono le impostazioni PPSSPP.":"Wayfinder dispone lo schermo e i comandi lasciando spazio alle scorciatoie di studio. Le tue impostazioni PPSSPP restano salvate: attiva la disposizione nativa per utilizzarle durante il gioco.")
            }
        }.navigationTitle("Schermo e comandi").navigationBarTitleDisplayMode(.inline)
            .onChange(of:nativePresentation){_,_ in NotificationCenter.default.post(name:Notification.Name("NWPSPPresentationChanged"),object:nil)}
    }
}
private struct PSPNativeSlider:View {
    let row:PSPRow
    let commit:(Any)->Void
    @State private var value=0.0
    var body:some View {
        VStack(alignment:.leading,spacing:10){Text(row.title)
            HStack{Text(display).foregroundStyle(.secondary);Spacer();Button("Predefinito"){if let number=row.raw["default"]{commit(number)}}.font(.custom("Georgia",size:12))}
            if let allowed=row.raw["allowed"] as? [Int],!allowed.isEmpty {
                Picker("Valore",selection:Binding(get:{Int(value)},set:{value=Double($0);commit($0)})){ForEach(allowed,id:\.self){Text(String($0)).tag($0)}}.pickerStyle(.menu)
            }else{
                let low=(row.raw["min"] as? NSNumber)?.doubleValue ?? 0
                let high=(row.raw["max"] as? NSNumber)?.doubleValue ?? low
                let step=max((row.raw["step"] as? NSNumber)?.doubleValue ?? 1,row.kind==4 ? 1:0.001)
                if high>low{Slider(value:$value,in:low...high,step:step,onEditingChanged:{editing in if !editing{commit(row.kind==4 ? value.rounded():value)}})}
            }
        }.onAppear{value=row.number}.onChange(of:row.id){_,_ in value=row.number}
    }
    private var display:String {
        if value==0,let label=row.raw["zero"] as? String,!label.isEmpty{return label}
        if value<0,let label=row.raw["negative"] as? String,!label.isEmpty{return label}
        return String(format:row.kind==4 ? "%.0f":"%.3g",value)+(row.raw["units"] as? String ?? "")
    }
}
private struct PSPStudySettings:View {
    @ObservedObject var model:PSPPreferences
    @AppStorage(NWStudyTextFilter.preferenceKey) private var textFilter=NWStudyTextFilter.japaneseOnly.rawValue
    var body:some View {List {
        Section {Picker("Testi selezionabili",selection:$textFilter){ForEach(NWStudyTextFilter.allCases){Text($0.title).tag($0.rawValue)}}.pickerStyle(.menu).accessibilityIdentifier("nw.study.target-filter");Text((NWStudyTextFilter(rawValue:textFilter) ?? .japaneseOnly).explanation).font(.custom("Georgia",size:14)).foregroundStyle(.secondary)}
        Section {Button("Verifica collegamento"){model.action("service-check",[:])}.accessibilityIdentifier("nw.psp.service-check");Button("Modifica collegamento"){model.action("service",[:])}.accessibilityIdentifier("nw.psp.service")}
    }.navigationTitle("Studio nel gioco").font(.custom("Georgia",size:16))}
}
private struct PSPNotices:View {
    var body:some View {ScrollView{VStack(alignment:.leading,spacing:18){Text("Nihon-go Games Wayfinder").font(.custom("Georgia",size:26));Text("Motore PSP: PPSSPP. Sorgenti e licenze sono inclusi nella consegna del player.");Text(Bundle.main.url(forResource:"GPL",withExtension:"txt").flatMap{try? String(contentsOf:$0,encoding:.utf8)} ?? "").font(.custom("Georgia",size:12))}.padding(22)}.navigationTitle("Informazioni").font(.custom("Georgia",size:16))}
}
@objc(NWPSPSettingsController) public final class NWPSPSettingsController:UIViewController {
    private var preferences:PSPPreferences!
    private var host:UIHostingController<PSPSettingsRoot>?
    @objc public static func make(_ values:NSDictionary,action:@escaping(String,NSDictionary)->Void)->UIViewController {let controller=NWPSPSettingsController();controller.preferences=PSPPreferences(values,action:action);return controller}
    @objc public func update(_ schema:NSDictionary?,error:String?){preferences.receive(schema,error)}
    public override func viewDidLoad(){super.viewDidLoad();isModalInPresentation=true;UINavigationBar.appearance().titleTextAttributes=[.font:UIFont(name:"Georgia",size:17)!];UINavigationBar.appearance().largeTitleTextAttributes=[.font:UIFont(name:"Georgia",size:30)!];UIBarButtonItem.appearance().setTitleTextAttributes([.font:UIFont(name:"Georgia",size:16)!],for:.normal);let host=UIHostingController(rootView:PSPSettingsRoot(model:preferences));self.host=host;addChild(host);view.addSubview(host.view);host.didMove(toParent:self)}
    public override func viewDidLayoutSubviews(){super.viewDidLayoutSubviews();host?.view.frame=view.bounds}
    public override func viewDidAppear(_ animated:Bool){super.viewDidAppear(animated);preferences.presentationReady=true}
    public override func viewWillDisappear(_ animated:Bool){preferences.presentationReady=false;super.viewWillDisappear(animated)}
}
