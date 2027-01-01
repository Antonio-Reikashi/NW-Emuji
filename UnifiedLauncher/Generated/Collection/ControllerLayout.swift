import SwiftUI
import UIKit

enum PlayControllerPreset:String,CaseIterable,Identifiable {
    case a,b,c,d,e,f
    var id:String{rawValue}
    var title:String{switch self{case .a:"A · Arco";case .b:"B · Griglia";case .c:"C · Compatto";case .d:"D · Flusso";case .e:"E · Passi";case .f:"F · Zen"}}
}
enum PlayControllerFinish: String, CaseIterable, Identifiable {
    case silk, glass, outline
    var id: String { rawValue }
    var title: String { switch self { case .silk: "A · Seta"; case .glass: "B · Cristallo"; case .outline: "C · Essenziale" } }
}
enum PlayControllerPalette: String, CaseIterable, Identifiable {
    case niji, sakura, twilight
    var id: String { rawValue }
    var title: String { switch self { case .niji: "Niji Hikari"; case .sakura: "Sakura"; case .twilight: "Crepuscolo" } }
    func accent(_ id: String) -> UIColor {
        let colors: [UIColor]
        switch self {
        case .niji: colors = [UIColor(red:0.65,green:0.90,blue:0.82,alpha:1), UIColor(red:0.98,green:0.73,blue:0.79,alpha:1), UIColor(red:0.68,green:0.81,blue:1,alpha:1), UIColor(red:0.85,green:0.76,blue:1,alpha:1)]
        case .sakura: colors = [UIColor(red:0.98,green:0.80,blue:0.87,alpha:1), UIColor(red:0.94,green:0.70,blue:0.79,alpha:1), UIColor(red:0.88,green:0.80,blue:0.97,alpha:1), UIColor(red:1,green:0.88,blue:0.83,alpha:1)]
        case .twilight: colors = [UIColor(red:0.71,green:0.82,blue:1,alpha:1), UIColor(red:0.78,green:0.76,blue:0.98,alpha:1), UIColor(red:0.64,green:0.88,blue:0.93,alpha:1), UIColor(red:0.85,green:0.81,blue:1,alpha:1)]
        }
        return colors[id == "a" ? 0 : id == "b" ? 1 : id == "x" ? 2 : 3]
    }
}
struct PlayControllerOptions:Equatable {
    var preset:PlayControllerPreset = .a
    var scale:CGFloat=1
    var opacity:CGFloat=0.82
    var mirrored=false
    var finish: PlayControllerFinish = .silk
    var palette: PlayControllerPalette = .niji
    var glow = true
    var spacing: CGFloat = 1
}
struct PlayControl:Identifiable {
    let id:String
    let label:String
    let mask:UInt16
    let frame:CGRect
}
struct PlayControllerGeometry {
    let dpad:CGRect
    let buttons:[PlayControl]
    init(canvas:CGSize,insets:NWStudyInsets,system:GameSystem,options:PlayControllerOptions) {
        let portrait=canvas.height>canvas.width
        let bottom=canvas.height-max(8,insets.bottom)
        let usable=canvas.width-insets.left-insets.right
        let right=canvas.width-insets.right-84
        let scale=min(1.2,max(0.8,options.scale))
        let padSize=min(portrait ? min(156,usable*0.4):124,max(100,(options.preset == .c ? 112:options.preset == .b ? 148:132)*scale))
        let left=portrait ? insets.left+10+padSize/2:insets.left+84
        let y=bottom-(portrait ? 145:112)
        func mirror(_ rect:CGRect)->CGRect {
            options.mirrored ? CGRect(x:insets.left+canvas.width-insets.right-rect.maxX,y:rect.minY,width:rect.width,height:rect.height):rect
        }
        func rect(_ center:CGPoint,_ width:CGFloat,_ height:CGFloat)->CGRect {
            CGRect(x:center.x-width/2,y:center.y-height/2,width:width,height:height)
        }
        dpad=mirror(rect(CGPoint(x:left,y:y),padSize,padSize))
        var size=min(portrait ? min(62,(usable-padSize-40)/3):46,max(44,(options.preset == .c ? 48:56)*scale))
        if system == .md {size=44}
        let step=size+max(4,min(14,8*options.spacing))
        let faceY=portrait ? y-8:bottom-128
        var controls:[PlayControl]=[]
        func add(_ id:String,_ label:String,_ mask:UInt16,_ x:CGFloat,_ y:CGFloat,_ width:CGFloat?=nil,_ height:CGFloat?=nil,_ mirrored:Bool=true) {
            let frame=rect(CGPoint(x:x,y:y),width ?? size,height ?? size)
            controls.append(PlayControl(id:id,label:label,mask:mask,frame:mirrored ? mirror(frame):frame))
        }
        if system == .md {
            for (index,item) in [("x","X",UInt16(1024)),("y","Y",UInt16(2048)),("z","Z",UInt16(8192)),("a","A",UInt16(16)),("b","B",UInt16(32)),("c","C",UInt16(4096))].enumerated() {
                add(item.0,item.1,item.2,right+CGFloat(index%3-1)*step,faceY+(index<3 ? -step/2:step/2))
            }
        } else
        if system.fourButtons {
            if [.b,.f].contains(options.preset) {
                add("y","Y",2048,right-step/2,faceY-step/2);add("x","X",1024,right+step/2,faceY-step/2)
                add("b","B",32,right-step/2,faceY+step/2);add("a","A",16,right+step/2,faceY+step/2)
            }else if options.preset == .d || options.preset == .e {
                let flow=options.preset == .d
                let leftY=faceY-step*(flow ? 0.55:0.6),rightY=faceY-step*(flow ? 0.55:0.2)
                let shift:CGFloat=flow ? 4:0
                add("y","Y",2048,right-step/2-shift,leftY);add("x","X",1024,right+step/2-shift,rightY)
                add("b","B",32,right-step/2+shift,leftY+step*1.1);add("a","A",16,right+step/2+shift,rightY+step*1.1)
            }else{
                let radius=size+max(4,min(8,6*options.spacing))
                let center=portrait ? canvas.width-insets.right-8-size/2-radius:right
                add("y","Y",2048,center-radius,faceY);add("x","X",1024,center,faceY-radius)
                add("b","B",32,center,faceY+radius);add("a","A",16,center+radius,faceY)
            }
        }else{
            let offset:CGFloat=options.preset == .f ? 0:options.preset == .e ? 28:options.preset == .d ? 12:20
            add("b",system.secondaryLabel,32,right-step/2,y+offset);add("a",system.primaryLabel,16,right+step/2,y-offset)
        }
        if system.hasSelect {add("select",system.selectLabel,64,portrait ? canvas.width/2-37:right-27,bottom-22,48,44,false)}
        if system.hasStart {add("start",system.startLabel,128,portrait ? canvas.width/2+37:right+27,bottom-22,48,44,false)}
        if system.shoulders {
            let shoulderY=portrait ? y-padSize/2-35:y-padSize/2-24
            add("l","L",256,left+padSize/2-25,shoulderY,54,44)
            let shoulderX=system.fourButtons ? (portrait ? canvas.width-insets.right-34:right-62):right-36
            let rightY=system.fourButtons ? (portrait ? min(shoulderY,faceY-size*1.5-32):faceY-88):shoulderY
            add("r","R",512,shoulderX,rightY,54,44)
        }
        if system == .ws || system == .wsc {add("ybank","Y PAD",32768,right-30,faceY-105,60,44)}
        if system == .msx || system == .msx2 {add("keyboard","KEYS",16384,right-30,faceY-105,60,44)}
        let viewport=GamePlayerLayout.viewport(canvas,aspect:system.aspect,insets:insets)
        buttons=controls.map { key in
            var frame=key.frame
            frame.origin.x=min(max(insets.left+4,frame.minX),canvas.width-insets.right-frame.width-4)
            frame.origin.y=min(max(insets.top+4,frame.minY),canvas.height-insets.bottom-frame.height-4)
            if !portrait && frame.intersects(viewport) {
                if frame.midX < canvas.width/2 { frame.origin.x=viewport.minX-frame.width-6 }
                else { frame.origin.x=viewport.maxX+6 }
            }
            return PlayControl(id:key.id,label:key.label,mask:key.mask,frame:frame)
        }
    }
}

struct PlayControllerSection:View {
    var previewSystem:GameSystem = .snes
    @AppStorage("nw.play.controller.preset") private var preset="a"
    @AppStorage("nw.play.controller.scale") private var scale=1.0
    @AppStorage("nw.play.controller.opacity") private var opacity=0.82
    @AppStorage("nw.play.controller.mirrored") private var mirrored=false
    @AppStorage("nw.play.controller.finish") private var finish="silk"
    @AppStorage("nw.play.controller.palette") private var palette="niji"
    @AppStorage("nw.play.controller.glow") private var glow=true
    @AppStorage("nw.play.controller.spacing") private var spacing=1.0
    @State private var portraitPreview=false
    private var options:PlayControllerOptions {
        PlayControllerOptions(preset:PlayControllerPreset(rawValue:preset) ?? .a,scale:scale,opacity:opacity,mirrored:mirrored,
            finish:PlayControllerFinish(rawValue:finish) ?? .silk,palette:PlayControllerPalette(rawValue:palette) ?? .niji,glow:glow,spacing:spacing)
    }
    var body:some View {
        Section("Il tuo controller") {
            ControllerLayoutPreview(options:options,portrait:portraitPreview,system:previewSystem)
            Picker("Anteprima",selection:$portraitPreview) {Text("Orizzontale").tag(false);Text("Verticale").tag(true)}.pickerStyle(.segmented)
            Picker("Disposizione",selection:$preset){ForEach(PlayControllerPreset.allCases){Text($0.title).tag($0.rawValue)}}
                .pickerStyle(.menu).accessibilityIdentifier("play.controller.preset")
            Picker("Finitura",selection:$finish){ForEach(PlayControllerFinish.allCases){Text($0.title).tag($0.rawValue)}}
                .accessibilityIdentifier("play.controller.finish")
            Picker("Palette",selection:$palette){ForEach(PlayControllerPalette.allCases){Text($0.title).tag($0.rawValue)}}
                .accessibilityIdentifier("play.controller.palette")
            Toggle("Bagliore al tocco",isOn:$glow)
            Toggle("Inverti pad e pulsanti",isOn:$mirrored)
            VStack(alignment:.leading){Text("Dimensione · \(Int(scale*100))%");Slider(value:$scale,in:0.8...1.2,step:0.05)}
            VStack(alignment:.leading){Text("Spaziatura · \(Int(spacing*100))%");Slider(value:$spacing,in:0.5...1.75,step:0.05)}
            VStack(alignment:.leading){Text("Opacità · \(Int(opacity*100))%");Slider(value:$opacity,in:0.35...1,step:0.05)}
            Button("Ripristina controller"){preset="a";scale=1;opacity=0.82;mirrored=false;finish="silk";palette="niji";glow=true;spacing=1}
            Text("Sei disposizioni e tre finiture originali. Le preferenze vengono conservate; il controller fisico continua a nascondere i comandi touch.")
                .font(.custom("Georgia",size:13)).foregroundStyle(.secondary)
        }
    }
}
private struct ControllerLayoutPreview:View {
    let options:PlayControllerOptions
    var portrait=false
    var system:GameSystem = .snes
    var body:some View {
        Canvas{context,size in
            let canvas=portrait ? CGSize(width:393,height:852) : CGSize(width:812,height:375)
            context.scaleBy(x:size.width/canvas.width,y:size.height/canvas.height)
            let insets=portrait ? NWStudyInsets(top:59,bottom:34) : NWStudyInsets(left:44,bottom:21,right:44)
            let geometry=PlayControllerGeometry(canvas:canvas,insets:insets,system:system,options:options)
            let game=GamePlayerLayout.viewport(canvas,aspect:system.aspect,insets:insets)
            context.fill(Path(roundedRect:game,cornerRadius:12),with:.color(.white.opacity(0.08)))
            context.draw(Text("日本語").font(.custom("Georgia",size:28)).foregroundColor(.white.opacity(0.7)),at:CGPoint(x:game.midX,y:game.midY))
            let picture=UIGraphicsImageRenderer(size:canvas).image{renderer in
                for key in geometry.buttons+[PlayControl(id:"dpad",label:"",mask:0,frame:geometry.dpad)] {
                    renderer.cgContext.saveGState();renderer.cgContext.translateBy(x:key.frame.minX,y:key.frame.minY)
                    PlayControlArt.draw(renderer.cgContext,bounds:CGRect(origin:.zero,size:key.frame.size),id:key.id,label:key.label,options:options,active:false)
                    renderer.cgContext.restoreGState()
                }
            }
            context.opacity=options.opacity;context.draw(Image(uiImage:picture),in:CGRect(origin:.zero,size:canvas))
        }.aspectRatio(portrait ? 393.0/852 : 812.0/375,contentMode:.fit)
            .frame(maxHeight:portrait ? 320 : 180).frame(maxWidth:.infinity)
            .background(.black,in:RoundedRectangle(cornerRadius:22))
            .accessibilityLabel("Anteprima del controller \(options.preset.title), \(options.finish.title)")
    }
}
struct PlayControllerSettings:View {
    var system:GameSystem = .snes
    let closed:()->Void
    @Environment(\.dismiss) private var dismiss
    var body:some View {
        NavigationStack{Form{PlayControllerSection(previewSystem:system)}.font(.custom("Georgia",size:16)).navigationTitle("Controller").navigationBarTitleDisplayMode(.inline)
            .toolbar{ToolbarItem(placement:.confirmationAction){Button("Fine"){dismiss()}}}}
            .onDisappear(perform:closed)
    }
}

struct TouchControls:View {
    let system:GameSystem
    let insets:NWStudyInsets
    let press:(UInt16,String)->Void
    @AppStorage("nw.play.controller.preset") private var preset="a"
    @AppStorage("nw.play.controller.scale") private var scale=1.0
    @AppStorage("nw.play.controller.opacity") private var opacity=0.82
    @AppStorage("nw.play.controller.mirrored") private var mirrored=false
    @AppStorage("nw.play.controller.finish") private var finish="silk"
    @AppStorage("nw.play.controller.palette") private var palette="niji"
    @AppStorage("nw.play.controller.glow") private var glow=true
    @AppStorage("nw.play.controller.spacing") private var spacing=1.0
    var body:some View {
        PlayControllerSurface(system:system,insets:insets,options:PlayControllerOptions(preset:PlayControllerPreset(rawValue:preset) ?? .a,scale:scale,opacity:opacity,mirrored:mirrored,
            finish:PlayControllerFinish(rawValue:finish) ?? .silk,palette:PlayControllerPalette(rawValue:palette) ?? .niji,glow:glow,spacing:spacing),press:press).ignoresSafeArea()
    }
}
private struct PlayControllerSurface:UIViewRepresentable {
    let system:GameSystem
    let insets:NWStudyInsets
    let options:PlayControllerOptions
    let press:(UInt16,String)->Void
    func makeUIView(context:Context)->PlayControllerCanvas{PlayControllerCanvas()}
    func updateUIView(_ view:PlayControllerCanvas,context:Context) {
        view.system=system;view.insets=insets;view.options=options;view.press=press;view.setNeedsLayout()
    }
}
private final class PlayControllerCanvas:UIView {
    var system=GameSystem.gb
    var insets=NWStudyInsets()
    var options=PlayControllerOptions()
    var press:((UInt16,String)->Void)?
    private var keys:[String:PlayTouchKey]=[:]
    override init(frame:CGRect){super.init(frame:frame);backgroundColor = .clear;isMultipleTouchEnabled=true}
    required init?(coder:NSCoder){fatalError()}
    override func hitTest(_ point:CGPoint,with event:UIEvent?)->UIView? {
        let hit=super.hitTest(point,with:event);return hit === self ? nil:hit
    }
    override func layoutSubviews() {
        super.layoutSubviews()
        let geometry=PlayControllerGeometry(canvas:bounds.size,insets:insets,system:system,options:options)
        let dpad=PlayControl(id:"dpad",label:"",mask:0,frame:geometry.dpad)
        let controls=geometry.buttons+[dpad],active=Set(controls.map(\.id))
        for id in Array(keys.keys) where !active.contains(id){keys.removeValue(forKey:id)?.removeFromSuperview()}
        for control in controls {
            let key=keys[control.id] ?? PlayTouchKey()
            if keys[control.id]==nil {keys[control.id]=key;addSubview(key)}
            key.id=control.id;key.keyMask=control.mask;key.label=control.label;key.frame=control.frame
            key.options=options
            key.alpha=min(1,max(0.35,options.opacity));key.press=press
            key.accessibilityIdentifier=control.id=="dpad" ? "play.dpad":"play.key."+control.id
            key.accessibilityLabel=control.id=="dpad" ? "Pad direzionale":control.label
            key.setNeedsDisplay()
        }
    }
    func releaseAll(){for key in keys.values{key.release()}}
    override func didMoveToWindow(){super.didMoveToWindow();if window==nil{releaseAll()}}
}
private final class PlayTouchKey:UIControl {
    var id="",label=""
    var keyMask:UInt16=0
    var options=PlayControllerOptions()
    var press:((UInt16,String)->Void)?
    private var tracked:UITouch?
    private var current:UInt16=0
    override init(frame:CGRect){super.init(frame:frame);backgroundColor = .clear;isAccessibilityElement=true;accessibilityTraits = .button;isMultipleTouchEnabled=false}
    required init?(coder:NSCoder){fatalError()}
    private func update(_ touch:UITouch) {
        let point=touch.location(in:self)
        var value:UInt16=0
        if id=="dpad" {
            let x=point.x-bounds.midX,y=point.y-bounds.midY
            let dead=max(9,bounds.width*0.09)
            if x>dead{value |= 1};if x < -dead{value |= 2}
            if y < -dead{value |= 4};if y>dead{value |= 8}
        }else if bounds.insetBy(dx:-12,dy:-12).contains(point){value=keyMask}
        if value != current{current=value;press?(value,id);setNeedsDisplay()}
    }
    override func touchesBegan(_ touches:Set<UITouch>,with event:UIEvent?){guard tracked==nil,let touch=touches.first else{return};tracked=touch;update(touch)}
    override func touchesMoved(_ touches:Set<UITouch>,with event:UIEvent?){if let touch=tracked,touches.contains(touch){update(touch)}}
    override func touchesEnded(_ touches:Set<UITouch>,with event:UIEvent?){if let touch=tracked,touches.contains(touch){release()}}
    override func touchesCancelled(_ touches:Set<UITouch>,with event:UIEvent?){release()}
    func release(){tracked=nil;if current != 0{current=0;press?(0,id);setNeedsDisplay()}}
    override func accessibilityActivate()->Bool {
        guard id != "dpad" else{return false};press?(keyMask,id)
        DispatchQueue.main.asyncAfter(deadline:.now()+0.12){[weak self] in guard let self else{return};self.press?(0,self.id)};return true
    }
    override func draw(_ rect:CGRect) {
        guard let context=UIGraphicsGetCurrentContext() else{return}
        PlayControlArt.draw(context,bounds:bounds,id:id,label:label,options:options,active:current != 0)
    }
}
enum PlayControlArt {
    static func draw(_ context:CGContext,bounds:CGRect,id:String,label:String,options:PlayControllerOptions,active:Bool) {
        let accent=options.palette.accent(id)
        let fill=UIColor(red:0.11,green:0.10,blue:0.17,alpha:1)
        let glass=options.finish == .glass,outline=options.finish == .outline
        context.saveGState();defer{context.restoreGState()}
        let inset:CGFloat=4
        let radius:CGFloat=outline ? 14 : glass ? bounds.height/2 : min(19,bounds.height*0.33)
        let path=UIBezierPath(roundedRect:bounds.insetBy(dx:inset,dy:inset),cornerRadius:id == "dpad" ? (outline ? 24 : bounds.width/2) : radius)
        if active && options.glow {
            context.setShadow(offset:.zero,blur:12,color:accent.withAlphaComponent(0.6).cgColor)
        } else if !outline {
            context.setShadow(offset:CGSize(width:0,height:2),blur:3,color:UIColor.black.withAlphaComponent(0.45).cgColor)
        }
        fill.withAlphaComponent(outline ? 0.40 : glass ? 0.72 : 0.96).setFill();path.fill()
        context.setShadow(offset:.zero,blur:0,color:nil)
        if !outline {
            context.saveGState();path.addClip()
            let colors=[accent.withAlphaComponent(active ? 0.45 : glass ? 0.24 : 0.16).cgColor,fill.withAlphaComponent(0.08).cgColor] as CFArray
            if let gradient=CGGradient(colorsSpace:CGColorSpaceCreateDeviceRGB(),colors:colors,locations:[0,1]) {
                context.drawLinearGradient(gradient,start:CGPoint(x:0,y:0),end:CGPoint(x:bounds.maxX,y:bounds.maxY),options:[])
            }
            context.restoreGState()
        }
        accent.withAlphaComponent(active ? 1 : outline ? 0.68 : 0.42).setStroke();path.lineWidth=active ? 2 : 1;path.stroke()
        if id == "dpad" {
            let w=bounds.width
            let cross=UIBezierPath(roundedRect:CGRect(x:w*0.36,y:10,width:w*0.28,height:w-20),cornerRadius:8)
            cross.append(UIBezierPath(roundedRect:CGRect(x:10,y:w*0.36,width:w-20,height:w*0.28),cornerRadius:8))
            accent.withAlphaComponent(outline ? 0.07 : 0.10).setFill();cross.fill()
            for (symbol,point) in [("chevron.right",CGPoint(x:w*0.79,y:w/2)),("chevron.left",CGPoint(x:w*0.21,y:w/2)),("chevron.up",CGPoint(x:w/2,y:w*0.21)),("chevron.down",CGPoint(x:w/2,y:w*0.79))] {
                let configuration=UIImage.SymbolConfiguration(pointSize:12,weight:.semibold)
                UIImage(systemName:symbol,withConfiguration:configuration)?.withTintColor(accent,renderingMode:.alwaysOriginal).draw(in:CGRect(x:point.x-6,y:point.y-6,width:12,height:12))
            }
            accent.withAlphaComponent(0.5).setFill();UIBezierPath(ovalIn:CGRect(x:bounds.midX-2,y:bounds.midY-2,width:4,height:4)).fill()
        } else {
            let font=UIFont(name:label.count>2 ? "Georgia" : "Georgia-Bold",size:label.count>4 ? 8 : label.count>2 ? 11 : 19) ?? UIFont.systemFont(ofSize:19)
            let attrs:[NSAttributedString.Key:Any]=[.font:font,.foregroundColor:accent]
            let size=label.size(withAttributes:attrs)
            label.draw(at:CGPoint(x:bounds.midX-size.width/2,y:bounds.midY-size.height/2),withAttributes:attrs)
            if options.finish == .silk && label.count == 1 {
                accent.withAlphaComponent(0.30).setFill()
                UIBezierPath(roundedRect:CGRect(x:bounds.midX-7,y:bounds.maxY-10,width:14,height:1),cornerRadius:0.5).fill()
            }
        }
    }
}
