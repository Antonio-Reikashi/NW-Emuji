import Foundation
import SwiftUI
import GameController

enum PlayHardwareButton:String,Codable,CaseIterable,Identifiable {
    case none,up,down,left,right,a,b,x,y,l,r,l2,r2,select,start,leftStick,rightStick
    var id:String{rawValue}
    var title:String{switch self {
        case .none:"Disattivato";case .up:"Pad ↑";case .down:"Pad ↓";case .left:"Pad ←";case .right:"Pad →"
        case .a:"Inferiore · A";case .b:"Destro · B";case .x:"Sinistro · X";case .y:"Superiore · Y"
        case .l:"Spalla sinistra";case .r:"Spalla destra";case .l2:"Grilletto sinistro";case .r2:"Grilletto destro"
        case .select:"Select / Opzioni";case .start:"Start / Menu";case .leftStick:"Clic stick sinistro";case .rightStick:"Clic stick destro"
    }}
}
struct PlayHardwareAction:Identifiable {
    let id:String
    let title:String
    let mask:UInt16
    let standard:PlayHardwareButton
    static func actions(for system:GameSystem)->[Self]{
#if NW_EMUJI_RETRO
        if system == .n64 {
            return [
                .init(id:"right",title:"Destra",mask:1,standard:.right),.init(id:"left",title:"Sinistra",mask:2,standard:.left),
                .init(id:"up",title:"Su",mask:4,standard:.up),.init(id:"down",title:"Giù",mask:8,standard:.down),
                .init(id:"a",title:"A",mask:16,standard:.a),.init(id:"b",title:"B",mask:32,standard:.b),
                .init(id:"z",title:"Z",mask:64,standard:.l2),.init(id:"start",title:"Start",mask:128,standard:.start),
                .init(id:"l",title:"L",mask:256,standard:.l),.init(id:"r",title:"R",mask:512,standard:.r),
                .init(id:"cUp",title:"C ↑",mask:1024,standard:.y),.init(id:"cDown",title:"C ↓",mask:2048,standard:.rightStick),
                .init(id:"cLeft",title:"C ←",mask:4096,standard:.x),.init(id:"cRight",title:"C →",mask:8192,standard:.r2)
            ]
        }
        if system == .ps1 {
            return [
                .init(id:"right",title:"Destra",mask:1,standard:.right),
                .init(id:"left",title:"Sinistra",mask:2,standard:.left),
                .init(id:"up",title:"Su",mask:4,standard:.up),
                .init(id:"down",title:"Giù",mask:8,standard:.down),
                .init(id:"cross",title:"Croce",mask:16,standard:.a),
                .init(id:"circle",title:"Cerchio",mask:32,standard:.b),
                .init(id:"select",title:"Select",mask:64,standard:.select),
                .init(id:"start",title:"Start",mask:128,standard:.start),
                .init(id:"l",title:"L1",mask:256,standard:.l),
                .init(id:"r",title:"R1",mask:512,standard:.r),
                .init(id:"square",title:"Quadrato",mask:1024,standard:.x),
                .init(id:"triangle",title:"Triangolo",mask:2048,standard:.y),
                .init(id:"r2",title:"R2",mask:4096,standard:.r2),
                .init(id:"l2",title:"L2",mask:8192,standard:.l2),
                .init(id:"l3",title:"L3",mask:16384,standard:.leftStick),
                .init(id:"r3",title:"R3",mask:32768,standard:.rightStick)
            ]
        }
#endif
        var rows:[Self]=[
            .init(id:"right",title:"Destra",mask:1,standard:.right),.init(id:"left",title:"Sinistra",mask:2,standard:.left),
            .init(id:"up",title:"Su",mask:4,standard:.up),.init(id:"down",title:"Giù",mask:8,standard:.down),
            .init(id:"a",title:system.primaryLabel,mask:16,standard:.a),
            .init(id:"b",title:system.secondaryLabel,mask:32,standard:.b)]
        if system.hasSelect {rows.append(.init(id:"select",title:system.selectLabel,mask:64,standard:.select))}
        if system.hasStart {rows.append(.init(id:"start",title:system.startLabel,mask:128,standard:.start))}
        if system.shoulders {
            rows += [.init(id:"l",title:"L",mask:256,standard:.l),.init(id:"r",title:"R",mask:512,standard:.r)]
        }
        if system.fourButtons {rows += [.init(id:"x",title:"X",mask:1024,standard:.x),.init(id:"y",title:"Y",mask:2048,standard:.y)]}
        if system == .md {rows += [.init(id:"x",title:"X",mask:1024,standard:.x),.init(id:"y",title:"Y",mask:2048,standard:.y),.init(id:"c",title:"C",mask:4096,standard:.l),.init(id:"z",title:"Z",mask:8192,standard:.r)]}
        if system == .ws || system == .wsc {rows.append(.init(id:"ybank",title:"Pad Y (tieni premuto)",mask:32768,standard:.l))}
        return rows
    }
}
struct PlayHardwareProfile:Codable,Equatable {
    var bindings:[String:String]=[:]
    var stickAsDpad=true
    var deadzone:Float=0.35
    static func key(_ system:GameSystem)->String{"nw.play.hardware.mapping."+system.rawValue}
    static func load(_ system:GameSystem,defaults:UserDefaults = .standard)->Self {
        guard let data=defaults.data(forKey:key(system)),var profile=try? JSONDecoder().decode(Self.self,from:data) else{return Self()}
        profile.deadzone=profile.deadzone.isFinite ? min(0.8,max(0.15,profile.deadzone)):0.35
        return profile
    }
    func save(_ system:GameSystem,defaults:UserDefaults = .standard){if let data=try? JSONEncoder().encode(self){defaults.set(data,forKey:Self.key(system))}}
    func button(for action:PlayHardwareAction)->PlayHardwareButton {
        bindings[action.id].flatMap(PlayHardwareButton.init(rawValue:)) ?? action.standard
    }
    func mask(for buttons:Set<PlayHardwareButton>,system:GameSystem)->UInt16 {
        PlayHardwareAction.actions(for:system).reduce(0){value,action in
            let input=button(for:action);return input != .none && buttons.contains(input) ? value|action.mask:value
        }
    }
    func pressed(_ pad:GCExtendedGamepad,useStickAsDpad:Bool=true)->Set<PlayHardwareButton> {
        let inputs:[(PlayHardwareButton,GCControllerButtonInput?)]=[
            (.up,pad.dpad.up),(.down,pad.dpad.down),(.left,pad.dpad.left),(.right,pad.dpad.right),
            (.a,pad.buttonA),(.b,pad.buttonB),(.x,pad.buttonX),(.y,pad.buttonY),(.l,pad.leftShoulder),(.r,pad.rightShoulder),
            (.l2,pad.leftTrigger),(.r2,pad.rightTrigger),(.select,pad.buttonOptions),(.start,pad.buttonMenu),
            (.leftStick,pad.leftThumbstickButton),(.rightStick,pad.rightThumbstickButton)]
        var result=Set(inputs.compactMap{$0.1?.isPressed==true ? $0.0:nil})
        if stickAsDpad && useStickAsDpad {
            let limit=min(0.8,max(0.15,deadzone)),x=pad.leftThumbstick.xAxis.value,y=pad.leftThumbstick.yAxis.value
            if x>limit{result.insert(.right)};if x < -limit{result.insert(.left)}
            if y>limit{result.insert(.up)};if y < -limit{result.insert(.down)}
        }
        return result
    }
}
extension Notification.Name {static let playHardwareMappingChanged=Notification.Name("NWPlayHardwareMappingChanged")}

struct PlayHardwareMappingSection:View {
    @State private var system:GameSystem
    @State private var profile:PlayHardwareProfile
    init(initialSystem:GameSystem = .gba){_system=State(initialValue:initialSystem);_profile=State(initialValue:PlayHardwareProfile.load(initialSystem))}
    var body:some View {
        Section("Controller fisico"){
            Label("I pulsanti touch si nascondono quando colleghi un controller. Il gioco usa lo spazio libero e le azioni Wayfinder restano ai bordi.",systemImage:"gamecontroller").font(.custom("Georgia",size:14))
            Picker("Console",selection:$system){ForEach(GameSystem.allCases){Text($0.title).tag($0)}}.accessibilityIdentifier("play.hardware.system")
            ForEach(PlayHardwareAction.actions(for:system)){action in
                Picker(action.title,selection:Binding(get:{profile.button(for:action)},set:{profile.bindings[action.id]=$0.rawValue;save()})){
                    ForEach(PlayHardwareButton.allCases){Text($0.title).tag($0)}
                }.accessibilityIdentifier("play.hardware.map."+action.id)
            }
            Toggle("Stick sinistro come pad",isOn:Binding(get:{profile.stickAsDpad},set:{profile.stickAsDpad=$0;save()}))
            VStack(alignment:.leading){Text("Zona morta · \(Int(profile.deadzone*100))%");Slider(value:Binding(get:{Double(profile.deadzone)},set:{profile.deadzone=Float($0);save()}),in:0.15...0.8,step:0.05)}
            Button("Ripristina mapping \(system.short)"){profile=PlayHardwareProfile();save()}.accessibilityIdentifier("play.hardware.reset")
            Text("Mapping memorizzato per console. Puoi disattivare un'azione o assegnare lo stesso pulsante a più azioni. Il collegamento allo studio mantiene la scelta nelle impostazioni Wayfinder.").font(.custom("Georgia",size:13)).foregroundStyle(.secondary)
        }.onChange(of:system){_,value in profile=PlayHardwareProfile.load(value)}
    }
    private func save(){profile.save(system);NotificationCenter.default.post(name:.playHardwareMappingChanged,object:nil)}
}
struct PlayGameControllerSettings:View {
    let system:GameSystem
    let closed:()->Void
    @Environment(\.dismiss) private var dismiss
    var body:some View {
        NavigationStack{Form{PlayHardwareMappingSection(initialSystem:system);PlayControllerSection(previewSystem:system);if system == .nds {PlayNDSSettingsSection()}}.font(.custom("Georgia",size:16)).navigationTitle("Controller").navigationBarTitleDisplayMode(.inline)
            .toolbar{ToolbarItem(placement:.confirmationAction){Button("Fine"){dismiss()}.accessibilityIdentifier("play.hardware.done")}}}
            .onDisappear(perform:closed)
    }
}
