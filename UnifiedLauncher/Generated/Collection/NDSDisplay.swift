import SwiftUI
import UIKit

struct PlayNDSScreenLayout {
    let upper:CGRect
    let touch:CGRect
    init(viewport:CGRect,horizontal:Bool,swapped:Bool) {
        let first=CGRect(x:viewport.minX,y:viewport.minY,width:horizontal ? viewport.width/2:viewport.width,height:horizontal ? viewport.height:viewport.height/2)
        let second=first.offsetBy(dx:horizontal ? first.width:0,dy:horizontal ? 0:first.height)
        upper=swapped ? second:first;touch=swapped ? first:second
    }
}
struct PlayNDSSettingsSection:View {
    @AppStorage("nw.play.nds.layout") private var layout="auto"
    @AppStorage("nw.play.nds.swap") private var swap=false
    var body:some View {
        Section("Nintendo DS · Schermi") {
            Picker("Disposizione",selection:$layout){Text("Automatica").tag("auto");Text("Sovrapposti").tag("stacked");Text("Affiancati").tag("side")}
            Toggle("Scambia gli schermi",isOn:$swap)
            Text("Il touch segue sempre lo schermo inferiore della console, anche quando lo sposti. In automatico gli schermi si affiancano in orizzontale.").font(.custom("Georgia",size:13)).foregroundStyle(.secondary)
        }
    }
}
final class PlayNDSStylusSurface:UIView {
    var changed:((Float,Float,Bool)->Void)?
    private var tracked:UITouch?
    override init(frame:CGRect){super.init(frame:frame);backgroundColor = .clear;isAccessibilityElement=true;accessibilityLabel="Touch screen Nintendo DS";accessibilityHint=NSLocalizedString("Tocca e trascina sullo schermo inferiore",comment:"")}
    required init?(coder:NSCoder){fatalError()}
    private func update(_ touch:UITouch){let point=touch.location(in:self);changed?(Float(point.x/max(1,bounds.width)),Float(point.y/max(1,bounds.height)),bounds.contains(point))}
    override func touchesBegan(_ touches:Set<UITouch>,with event:UIEvent?){guard tracked==nil,let touch=touches.first else{return};tracked=touch;update(touch)}
    override func touchesMoved(_ touches:Set<UITouch>,with event:UIEvent?){if let touch=tracked,touches.contains(touch){update(touch)}}
    override func touchesEnded(_ touches:Set<UITouch>,with event:UIEvent?){if let touch=tracked,touches.contains(touch){release()}}
    override func touchesCancelled(_ touches:Set<UITouch>,with event:UIEvent?){release()}
    override func didMoveToWindow(){super.didMoveToWindow();if window==nil{release()}}
    func release(){tracked=nil;changed?(0,0,false)}
}
