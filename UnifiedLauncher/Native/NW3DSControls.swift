// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EXPERIMENTAL_ENGINE_SLICES
import SwiftUI
import UIKit

enum NW3DSMapping {
    static let key="nw.play.hardware.mapping.3ds"
    static let actions:[PlayHardwareAction]=[
        .init(id:"up",title:"Pad ↑",mask:1<<4,standard:.up),.init(id:"down",title:"Pad ↓",mask:1<<5,standard:.down),
        .init(id:"left",title:"Pad ←",mask:1<<6,standard:.left),.init(id:"right",title:"Pad →",mask:1<<7,standard:.right),
        .init(id:"a",title:"A",mask:1<<8,standard:.b),.init(id:"b",title:"B",mask:1<<0,standard:.a),
        .init(id:"x",title:"X",mask:1<<9,standard:.y),.init(id:"y",title:"Y",mask:1<<1,standard:.x),
        .init(id:"l",title:"L",mask:1<<10,standard:.l),.init(id:"r",title:"R",mask:1<<11,standard:.r),
        .init(id:"zl",title:"ZL",mask:1<<12,standard:.l2),.init(id:"zr",title:"ZR",mask:1<<13,standard:.r2),
        .init(id:"select",title:"Select",mask:1<<2,standard:.select),.init(id:"start",title:"Start",mask:1<<3,standard:.start)]
    static func load()->PlayHardwareProfile{
        guard let data=UserDefaults.standard.data(forKey:key),var value=try? JSONDecoder().decode(PlayHardwareProfile.self,from:data) else{return PlayHardwareProfile(bindings:[:],stickAsDpad:false,deadzone:0.2)}
        value.deadzone=value.deadzone.isFinite ? min(0.8,max(0.1,value.deadzone)):0.2;return value
    }
    static func save(_ value:PlayHardwareProfile){if let data=try? JSONEncoder().encode(value){UserDefaults.standard.set(data,forKey:key)};NotificationCenter.default.post(name:.playHardwareMappingChanged,object:nil)}
}
struct NW3DSControllerSettings:View {
    let closed:()->Void
    @Environment(\.dismiss) private var dismiss
    @State private var profile=NW3DSMapping.load()
    var body:some View {
        NavigationStack{ShellForm{
#if NW_SHELL_CONTROLLERS
            Section{
                NavigationLink{ShellConsoleControllerSettings(console:.n3ds)} label:{Label("Comandi a schermo",systemImage:"gamecontroller")}
            }
#endif
            Section{
                ForEach(NW3DSMapping.actions){action in
                    ShellPicker(LocalizedStringKey(action.title),selection:Binding(get:{profile.button(for:action)},set:{profile.bindings[action.id]=$0.rawValue;NW3DSMapping.save(profile)})){
                        ForEach(PlayHardwareButton.allCases){Text(LocalizedStringKey($0.title)).tag($0)}
                    }
                }
                Toggle("Stick sinistro anche come pad",isOn:Binding(get:{profile.stickAsDpad},set:{profile.stickAsDpad=$0;NW3DSMapping.save(profile)}))
                ShellSliderRow("Zona morta",value:"\(Int((profile.deadzone*100).rounded()))%",
                               position:Binding(get:{Double(profile.deadzone)},set:{profile.deadzone=Float($0);NW3DSMapping.save(profile)}),in:0.1...0.8,step:0.05)
                Button("Ripristina mapping 3DS",role:.destructive){UserDefaults.standard.removeObject(forKey:NW3DSMapping.key);profile=NW3DSMapping.load();NW3DSMapping.save(profile)}
            } header:{Text("Mapping controller")} footer:{
                ShellFootnote("Lo stick sinistro controlla il Circle Pad; il destro il C-Stick. Il touch resta sullo schermo inferiore. Collegando un controller, i pulsanti sullo schermo scompaiono.")
            }
#if !NW_SHELL_CONTROLLERS
            PlayControllerSection(previewSystem:.nds)
#endif
        }.navigationTitle("Controller 3DS").navigationBarTitleDisplayMode(.inline).shellCloseButton{dismiss()}}
            .onDisappear(perform:closed)
    }
}
struct NW3DSControlsGeometry {
    static func placements(size:CGSize,insets:UIEdgeInsets,options:PlayControllerOptions)->[(String,String,UInt16,CGRect)] {
        let portrait=size.height>size.width
        let bottom=size.height-insets.bottom-8,left=insets.left,right=size.width-insets.right
        let scale=min(1.12,max(0.8,options.scale)),faceSize:CGFloat=portrait ? min(48,max(44,48*scale)):max(44,42*scale)
        let radius=max(faceSize+2,(portrait ? 47:43)*min(1.05,scale))
        let canvasWidth=size.width
        var rows:[(String,String,UInt16,CGRect)]=[]
        func add(_ id:String,_ label:String,_ mask:UInt16,_ center:CGPoint,_ size:CGSize){
            var frame=CGRect(x:center.x-size.width/2,y:center.y-size.height/2,width:size.width,height:size.height)
            if options.mirrored{frame.origin.x=canvasWidth-insets.right-(frame.maxX-insets.left)}
            rows.append((id,label,mask,frame))
        }
        let deckTop=size.height-228
        let circle=CGPoint(x:left+(portrait ? 72:74),y:portrait ? deckTop+100:bottom-135)
        add("circle","Circle Pad",0,circle,CGSize(width:(portrait ? 88:96)*scale,height:(portrait ? 88:96)*scale))
        add("dpad","Croce",0,CGPoint(x:left+(portrait ? 48:70),y:portrait ? deckTop+192:bottom-34),CGSize(width:62*scale,height:62*scale))
        let face=CGPoint(x:right-(portrait ? 76:79),y:portrait ? deckTop+123:bottom-132)
        if [.b,.f].contains(options.preset){
            add("y","Y",1<<1,CGPoint(x:face.x-radius/2,y:face.y-radius/2),CGSize(width:faceSize,height:faceSize))
            add("x","X",1<<9,CGPoint(x:face.x+radius/2,y:face.y-radius/2),CGSize(width:faceSize,height:faceSize))
            add("b","B",1<<0,CGPoint(x:face.x-radius/2,y:face.y+radius/2),CGSize(width:faceSize,height:faceSize))
            add("a","A",1<<8,CGPoint(x:face.x+radius/2,y:face.y+radius/2),CGSize(width:faceSize,height:faceSize))
        }else{
            add("y","Y",1<<1,CGPoint(x:face.x-radius,y:face.y),CGSize(width:faceSize,height:faceSize))
            add("x","X",1<<9,CGPoint(x:face.x,y:face.y-radius),CGSize(width:faceSize,height:faceSize))
            add("b","B",1<<0,CGPoint(x:face.x,y:face.y+radius),CGSize(width:faceSize,height:faceSize))
            add("a","A",1<<8,CGPoint(x:face.x+radius,y:face.y),CGSize(width:faceSize,height:faceSize))
        }
        let stickSize=portrait ? min(52,max(44,50*scale)):56*scale
        add("cstick","C-Stick",0,CGPoint(x:portrait ? size.width/2:right-138,y:portrait ? deckTop+26:insets.top+84),CGSize(width:stickSize,height:stickSize))
        add("l","L",1<<10,CGPoint(x:circle.x,y:portrait ? deckTop+22:circle.y-83),CGSize(width:52,height:44))
        add("r","R",1<<11,CGPoint(x:face.x,y:portrait ? deckTop+22:face.y-96),CGSize(width:52,height:44))
        let anchor=portrait ? size.width/2:right-76
        add("select","SELECT",1<<2,CGPoint(x:anchor-30,y:portrait ? deckTop+206:bottom-14),CGSize(width:54,height:44))
        add("start","START",1<<3,CGPoint(x:anchor+30,y:portrait ? deckTop+206:bottom-14),CGSize(width:54,height:44))
        return rows
    }
}
#if NW_SHELL_CONTROLLERS
@MainActor final class NW3DSControls: UIView {
    var input: ((UInt16,Float,Float,Float,Float,String)->Void)?
    var safeInsets = UIEdgeInsets.zero { didSet { pad.safe=safeInsets } }
    var picture = CGRect.zero { didSet { pad.pictureOverride=picture;pad.reserved=[picture]+chrome } }
    var gamePicture: CGRect? { get { pad.gamePicture } set { pad.gamePicture=newValue } }
    var chrome: [CGRect] = [] { didSet { pad.reserved=[picture]+chrome } }
    private let pad = ShellPadView()
    var controlFrames: [CGRect] { pad.controlFrames }
    var editing: Bool { get { pad.editing } set { pad.editing=newValue;setNeedsLayout() } }
    override init(frame:CGRect) {
        super.init(frame:frame);backgroundColor = .clear;pad.console = .n3ds
        pad.input = { [weak self] raw,circle,cstick in
            self?.input?(ShellConsole.n3ds.mask(raw),Float(circle.x),Float(circle.y),Float(cstick.x),Float(cstick.y),"shell-touch")
        }
        addSubview(pad)
    }
    required init?(coder:NSCoder) { fatalError() }
    override func layoutSubviews() { super.layoutSubviews();pad.frame=bounds;pad.isHidden = false }
    override func point(inside point:CGPoint,with event:UIEvent?)->Bool { pad.point(inside:point,with:event) }
    func reload() { pad.reload();setNeedsLayout() }
    func releaseAll() { pad.releaseAll() }
    override var isHidden:Bool { didSet { if isHidden { releaseAll() } } }
    override func didMoveToWindow() { super.didMoveToWindow();if window==nil { releaseAll() } }
}
#else
@MainActor final class NW3DSControls:UIView {
    var input:((UInt16,Float,Float,Float,Float,String)->Void)?
    var safeInsets=UIEdgeInsets.zero
    private var keys:[String:NW3DSControl]=[:]
    private var options=PlayControllerOptions()
    override init(frame:CGRect){super.init(frame:frame);backgroundColor = .clear;isMultipleTouchEnabled=true;reload()}
    required init?(coder:NSCoder){fatalError()}
    func reload(){
        let defaults=UserDefaults.standard
        options=PlayControllerOptions(preset:PlayControllerPreset(rawValue:defaults.string(forKey:"nw.play.controller.preset") ?? "a") ?? .a,scale:defaults.object(forKey:"nw.play.controller.scale") as? Double ?? 1,opacity:defaults.object(forKey:"nw.play.controller.opacity") as? Double ?? 0.82,mirrored:defaults.bool(forKey:"nw.play.controller.mirrored"),finish:PlayControllerFinish(rawValue:defaults.string(forKey:"nw.play.controller.finish") ?? "silk") ?? .silk,palette:PlayControllerPalette(rawValue:defaults.string(forKey:"nw.play.controller.palette") ?? "niji") ?? .niji,glow:defaults.object(forKey:"nw.play.controller.glow") as? Bool ?? true,spacing:defaults.object(forKey:"nw.play.controller.spacing") as? Double ?? 1)
        setNeedsLayout()
    }
    override func hitTest(_ point:CGPoint,with event:UIEvent?)->UIView?{let view=super.hitTest(point,with:event);return view === self ? nil:view}
    override func layoutSubviews(){
        super.layoutSubviews()
        let rows=NW3DSControlsGeometry.placements(size:bounds.size,insets:safeInsets,options:options)
        for row in rows{
            let key=keys[row.0] ?? NW3DSControl()
            if keys[row.0]==nil{keys[row.0]=key;addSubview(key)}
            key.id=row.0;key.label=row.1;key.actionMask=row.2;key.options=options
            key.frame=row.3;key.alpha=min(1,max(0.35,options.opacity));key.accessibilityLabel=L(row.1);key.accessibilityIdentifier="nw.3ds.control."+row.0
            key.changed={[weak self] mask,x,y,id in
                if id=="circle"{self?.input?(0,x,y,0,0,id)}
                else if id=="cstick"{self?.input?(0,0,0,x,y,id)}
                else{self?.input?(mask,0,0,0,0,id)}
            }
            key.setNeedsDisplay()
        }
    }
    var controlFrames:[CGRect]{keys.values.map(\.frame)}
    func releaseAll(){for key in keys.values{key.release()}}
    override func didMoveToWindow(){super.didMoveToWindow();if window==nil{releaseAll()}}
}
@MainActor private final class NW3DSControl:UIControl {
    var id="",label="",actionMask:UInt16=0,options=PlayControllerOptions()
    var changed:((UInt16,Float,Float,String)->Void)?
    private var tracked:UITouch?,x:Float=0,y:Float=0,current:UInt16=0
    override init(frame:CGRect){super.init(frame:frame);backgroundColor = .clear;isMultipleTouchEnabled=false;isAccessibilityElement=true;accessibilityTraits = .button}
    required init?(coder:NSCoder){fatalError()}
    private func update(_ touch:UITouch){
        let point=touch.location(in:self);var mask:UInt16=0,dx:Float=0,dy:Float=0
        if id=="circle" || id=="cstick"{
            dx=Float((point.x-bounds.midX)/max(1,bounds.width*0.4));dy=Float((point.y-bounds.midY)/max(1,bounds.height*0.4));let length=max(1,sqrt(dx*dx+dy*dy));dx/=length;dy/=length
        }else if id=="dpad"{
            let dx=point.x-bounds.midX,dy=point.y-bounds.midY,dead=bounds.width*0.13
            if dx>dead{mask|=1<<7};if dx < -dead{mask|=1<<6};if dy>dead{mask|=1<<5};if dy < -dead{mask|=1<<4}
        }else if bounds.insetBy(dx:-12,dy:-12).contains(point){mask=self.actionMask}
        if mask != current || dx != x || dy != y{current=mask;x=dx;y=dy;changed?(mask,dx,dy,id);setNeedsDisplay()}
    }
    override func touchesBegan(_ touches:Set<UITouch>,with event:UIEvent?){guard tracked==nil,let touch=touches.first else{return};tracked=touch;update(touch)}
    override func touchesMoved(_ touches:Set<UITouch>,with event:UIEvent?){if let touch=tracked,touches.contains(touch){update(touch)}}
    override func touchesEnded(_ touches:Set<UITouch>,with event:UIEvent?){if let touch=tracked,touches.contains(touch){release()}}
    override func touchesCancelled(_ touches:Set<UITouch>,with event:UIEvent?){release()}
    func release(){tracked=nil;if current != 0 || x != 0 || y != 0{current=0;x=0;y=0;changed?(0,0,0,id);setNeedsDisplay()}}
    override func accessibilityActivate()->Bool{guard id != "dpad",id != "circle",id != "cstick" else{return false};changed?(actionMask,0,0,id);DispatchQueue.main.asyncAfter(deadline:.now()+0.15){[weak self] in guard let self else{return};self.changed?(0,0,0,self.id)};return true}
    override func draw(_ rect:CGRect){
        guard let context=UIGraphicsGetCurrentContext() else{return}
        if id=="circle" || id=="cstick"{
            let accent=options.palette.accent(id),base=bounds.insetBy(dx:4,dy:4)
            context.setFillColor(UIColor(red:0.10,green:0.09,blue:0.16,alpha:0.85).cgColor);context.fillEllipse(in:base)
            context.setStrokeColor(accent.withAlphaComponent(0.6).cgColor);context.setLineWidth(1.5);context.strokeEllipse(in:base)
            var knob=base.insetBy(dx:base.width*0.22,dy:base.height*0.22);knob.origin.x+=CGFloat(x)*base.width*0.15;knob.origin.y+=CGFloat(y)*base.height*0.15
            if (x != 0 || y != 0) && options.glow{context.setShadow(offset:.zero,blur:10,color:accent.cgColor)}
            context.setFillColor(accent.withAlphaComponent(options.finish == .outline ? 0.15:0.45).cgColor);context.fillEllipse(in:knob);context.setStrokeColor(accent.cgColor);context.strokeEllipse(in:knob)
        }else{PlayControlArt.draw(context,bounds:bounds,id:id,label:label,options:options,active:current != 0)}
    }
}
#endif
#endif
