// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI
import UIKit
import GameController
import NWWayfinderGeometry

enum GameSystem:CaseIterable {case gb,gbc,gba,psp
    var aspect:CGFloat{self == .psp ? 480/272:self == .gba ? 1.5:160/144}
    var hasStart:Bool{true}
}
struct NWStudyInsets:Equatable {var top:CGFloat=0;var left:CGFloat=0;var bottom:CGFloat=0;var right:CGFloat=0}
enum GamePlayerLayout {
    static func viewport(_ size:CGSize,aspect:CGFloat,insets:NWStudyInsets,physicalController:Bool=false)->CGRect {
        NWWayfinderGameLayout(size,UIEdgeInsets(top:insets.top,left:insets.left,bottom:insets.bottom,right:insets.right),aspect,physicalController).viewport
    }
}
private struct PSPControls:View {
    let insets:NWStudyInsets
    let press:(UInt16,String)->Void
    let analog:(Float,Float)->Void
    @AppStorage("nw.play.controller.mirrored") private var mirrored=false
    @AppStorage("nw.play.controller.opacity") private var opacity=0.82
    @AppStorage("nw.play.controller.finish") private var finish="silk"
    @AppStorage("nw.play.controller.palette") private var palette="niji"
    @AppStorage("nw.play.controller.glow") private var glow=true
    var body:some View {
        GeometryReader {geometry in
            let frame=GamePlayerLayout.viewport(geometry.size,aspect:480/272,insets:insets)
            ZStack {
                TouchControls(system:.psp,insets:insets,press:press)
                AnalogStick(options:PlayControllerOptions(finish:PlayControllerFinish(rawValue:finish) ?? .silk,
                    palette:PlayControllerPalette(rawValue:palette) ?? .niji,glow:glow),changed:analog).frame(width:80,height:80)
                    .opacity(min(1,max(0.35,opacity)))
                    .position(x:mirrored ? geometry.size.width-insets.right-42:insets.left+42,
                              y:geometry.size.height>geometry.size.width ? max(frame.maxY+48,geometry.size.height-insets.bottom-295):geometry.size.height-max(8,insets.bottom)-228)
            }
        }.ignoresSafeArea()
    }
}
private struct AnalogStick:UIViewRepresentable {
    let options:PlayControllerOptions
    let changed:(Float,Float)->Void
    func makeUIView(context:Context)->AnalogView {let v=AnalogView();v.changed=changed;return v}
    func updateUIView(_ view:AnalogView,context:Context){view.changed=changed;view.options=options;view.setNeedsDisplay()}
}
private final class AnalogView:UIView {
    var options=PlayControllerOptions()
    var changed:((Float,Float)->Void)?
    private var value=CGPoint.zero
    override init(frame:CGRect){super.init(frame:frame);backgroundColor = .clear;accessibilityLabel="Stick analogico";accessibilityIdentifier="play.analog"}
    required init?(coder:NSCoder){fatalError()}
    private func update(_ touch:UITouch){
        var x=(touch.location(in:self).x-bounds.midX)/(bounds.width*0.35)
        var y=(touch.location(in:self).y-bounds.midY)/(bounds.height*0.35)
        let length=hypot(x,y);if length>1{x/=length;y/=length}
        value=CGPoint(x:x,y:y);changed?(Float(x),Float(-y));setNeedsDisplay()
    }
    override func touchesBegan(_ touches:Set<UITouch>,with event:UIEvent?){if let t=touches.first{update(t)}}
    override func touchesMoved(_ touches:Set<UITouch>,with event:UIEvent?){if let t=touches.first{update(t)}}
    override func touchesEnded(_ touches:Set<UITouch>,with event:UIEvent?){release()}
    override func touchesCancelled(_ touches:Set<UITouch>,with event:UIEvent?){release()}
    override func didMoveToWindow(){super.didMoveToWindow();if window==nil{release()}}
    private func release(){value = .zero;changed?(0,0);setNeedsDisplay()}
    override func draw(_ rect:CGRect){
        guard let context=UIGraphicsGetCurrentContext() else{return}
        PlayControlArt.draw(context,bounds:bounds,id:"analog",label:"",options:options,active:value != .zero)
        let accent=options.palette.accent("a")
        let knob=UIBezierPath(ovalIn:CGRect(x:bounds.midX-18+value.x*18,y:bounds.midY-18+value.y*18,width:36,height:36))
        UIColor(red:0.22,green:0.20,blue:0.31,alpha:1).setFill();knob.fill()
        accent.withAlphaComponent(0.75).setStroke();knob.lineWidth=1.5;knob.stroke()
    }
}
@objc(NWPSPOpenControlsController) public final class NWPSPOpenControlsController:UIViewController {
    private var host:UIHostingController<PSPControls>?
    private var previous=NWStudyInsets()
    private var press:((UInt16,String)->Void)?
    private var analog:((Float,Float)->Void)?
    @objc public static func make(_ press:@escaping (UInt16,String)->Void,analog:@escaping (Float,Float)->Void)->UIViewController {
        let view=NWPSPOpenControlsController();view.press=press;view.analog=analog;return view
    }
    @objc public static func settings()->UIViewController {UIHostingController(rootView:PlayControllerSettings(closed:{}))}
    @objc public static func hasPhysicalController()->Bool {
        GCController.controllers().contains { controller in
            controller.extendedGamepad != nil || (controller.physicalInputProfile.buttons[GCInputButtonA] != nil && controller.physicalInputProfile.dpads[GCInputDirectionPad] != nil)
        }
    }
    @objc public static func hidesTouchForController()->Bool {
        let defaults=UserDefaults.standard
        return hasPhysicalController() && (defaults.object(forKey:"nw.psp.controller.autoHide") as? Bool ?? true)
    }
    @objc public static func studyTargetFilter()->String{NWStudyTextFilter.current.rawValue}
    @objc public static func allowsStudyTarget(_ text:String,filter:String)->Bool{(NWStudyTextFilter(rawValue:filter) ?? .japaneseOnly).allowsTarget(text)}
    @objc public static func viewport(_ size:CGSize,insets:UIEdgeInsets)->CGRect {
        GamePlayerLayout.viewport(size,aspect:480/272,insets:NWStudyInsets(top:insets.top,left:insets.left,bottom:insets.bottom,right:insets.right),physicalController:hidesTouchForController())
    }
    public override func viewDidLoad(){
        super.viewDidLoad();view.backgroundColor = .clear
        let host=UIHostingController(rootView:PSPControls(insets:previous,press:{[weak self] in self?.press?($0,$1)},analog:{[weak self] in self?.analog?($0,$1)}))
        self.host=host;host.view.backgroundColor = .clear;addChild(host);view.addSubview(host.view);host.didMove(toParent:self)
    }
    public override func viewDidLayoutSubviews(){
        super.viewDidLayoutSubviews();host?.view.frame=view.bounds
        let raw=view.window?.safeAreaInsets ?? view.safeAreaInsets
        let current=NWStudyInsets(top:raw.top,left:raw.left,bottom:raw.bottom,right:raw.right)
        if previous != current{previous=current;host?.rootView=PSPControls(insets:current,press:{[weak self] in self?.press?($0,$1)},analog:{[weak self] in self?.analog?($0,$1)})}
    }
}

struct PSPPhysicalControllerSection:View {
    private static let key="nw.psp.controller.mapping"
    private let inputs:[(String,String,String)]=[
        ("a","A · inferiore","cross"),("b","B · destro","circle"),("x","X · sinistro","square"),("y","Y · superiore","triangle"),
        ("l1","Spalla sinistra","l"),("r1","Spalla destra","r"),("l2","Grilletto sinistro","none"),("r2","Grilletto destro","none"),
        ("options","Select / Options","select"),("menu","Start / Menu","start"),("l3","Clic stick sinistro","none"),("r3","Clic stick destro","none"),
        ("up","Croce · su","up"),("down","Croce · giù","down"),("left","Croce · sinistra","left"),("right","Croce · destra","right")]
    private let actions:[(String,String)]=[("none","Non assegnato"),("cross","A · inferiore"),("circle","B · destro"),("square","X · sinistro"),("triangle","Y · superiore"),("l","L"),("r","R"),("select","Select"),("start","Start"),("up","Su"),("down","Giù"),("left","Sinistra"),("right","Destra")]
    @State private var mapping=UserDefaults.standard.dictionary(forKey:Self.key) as? [String:String] ?? [:]
    @State private var controllerNames=GCController.controllers().compactMap(\.vendorName)
    @AppStorage("nw.psp.controller.autoHide") private var autoHide=true
    @AppStorage("nw.psp.controller.deadzone") private var deadzone=0.08
    @AppStorage("nw.psp.controller.invertX") private var invertX=false
    @AppStorage("nw.psp.controller.invertY") private var invertY=false
    var body:some View {
        Section("Controller fisico"){
            Label(controllerNames.isEmpty ? "Nessun controller collegato":controllerNames.joined(separator:", "),systemImage:"gamecontroller")
            Toggle("Nascondi i pulsanti touch",isOn:$autoHide).accessibilityIdentifier("nw.psp.controller.auto-hide")
            Text("Quando colleghi un controller, il gioco usa più spazio e lascia libere le azioni Wayfinder. Scollegandolo tornano i comandi touch.").font(.custom("Georgia",size:13)).foregroundStyle(.secondary)
            NavigationLink("Mappatura personalizzata"){
                Form{
                    Section("Pulsante fisico → azione PSP"){
                        ForEach(inputs,id:\.0){input in
                            Picker(input.1,selection:Binding(get:{mapping[input.0] ?? input.2},set:{value in mapping[input.0]=value;UserDefaults.standard.set(mapping,forKey:Self.key);changed()})){
                                ForEach(actions,id:\.0){action in Text(action.1).tag(action.0)}
                            }.accessibilityIdentifier("nw.psp.controller.mapping."+input.0)
                        }
                    }
                    Section("Stick analogico"){
                        Toggle("Inverti asse orizzontale",isOn:$invertX)
                        Toggle("Inverti asse verticale",isOn:$invertY)
                        VStack(alignment:.leading){Text("Zona morta · \(Int(deadzone*100))%");Slider(value:$deadzone,in:0...0.5,step:0.01)}
                    }
                    Section{Button("Ripristina mappatura"){
                        mapping=[:];UserDefaults.standard.removeObject(forKey:Self.key);invertX=false;invertY=false;deadzone=0.08;changed()
                    }.accessibilityIdentifier("nw.psp.controller.reset")}
                }.font(.custom("Georgia",size:16)).navigationTitle("Controller PSP")
            }.accessibilityIdentifier("nw.psp.controller.mapping")
        }
        .onChange(of:deadzone){_,_ in changed()}
        .onChange(of:invertX){_,_ in changed()}.onChange(of:invertY){_,_ in changed()}
        .onReceive(NotificationCenter.default.publisher(for:.GCControllerDidConnect)){_ in refresh()}
        .onReceive(NotificationCenter.default.publisher(for:.GCControllerDidDisconnect)){_ in refresh()}
    }
    private func changed(){NotificationCenter.default.post(name:Notification.Name("NWPSPControllerPreferencesChanged"),object:nil)}
    private func refresh(){controllerNames=GCController.controllers().compactMap(\.vendorName)}
}
