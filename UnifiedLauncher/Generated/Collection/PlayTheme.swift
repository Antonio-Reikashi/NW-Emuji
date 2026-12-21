import SwiftUI

enum PlayAppearance:String,CaseIterable,Identifiable {
    case system,light,dark
    static let preferenceKey="nw.play.appearance"
    var id:String{rawValue}
    static func resolve(_ raw:String)->Self{Self(rawValue:raw) ?? .system}
    var title:String{switch self{case .system:return "Automatico";case .light:return "Chiaro";case .dark:return "Scuro"}}
    var symbol:String{switch self{case .system:return "circle.lefthalf.filled";case .light:return "sun.max";case .dark:return "moon"}}
    var colorScheme:ColorScheme?{switch self{case .system:return nil;case .light:return .light;case .dark:return .dark}}
}
struct PlayAppearanceSection:View {
    @AppStorage(PlayAppearance.preferenceKey) private var raw=PlayAppearance.system.rawValue
    var body:some View {
        Section("Aspetto del launcher"){
            Picker("Tema",selection:$raw){ForEach(PlayAppearance.allCases){item in Text(item.title).tag(item.rawValue)}}
                .pickerStyle(.segmented).accessibilityIdentifier("play.appearance.picker")
            Text("Automatico segue l’aspetto del dispositivo. La scelta rimane memorizzata.")
                .font(.caption).foregroundStyle(.secondary)
        }
    }
}
enum PlayTheme {
    private static func adaptive(_ key:String,_ fallbackLight:UInt32,_ fallbackDark:UInt32)->Color {
        let (light,dark)=LauncherIdentity.palette(key,fallback:(fallbackLight,fallbackDark))
        return Color(uiColor:UIColor{traits in
            let value=traits.userInterfaceStyle == .dark ? dark : light
            return UIColor(red:CGFloat((value>>16)&255)/255,green:CGFloat((value>>8)&255)/255,blue:CGFloat(value&255)/255,alpha:1)
        })
    }
    static let ink=adaptive("ink",0x342640,0xF2ECFA)
    static let secondary=adaptive("secondary",0x71617E,0xB9ABC9)
    static let violet=adaptive("violet",0x6F4DA1,0xC3A8F0)
    static let buttonFill=adaptive("buttonFill",0x6F4DA1,0xB99AE9)
    static let buttonInk=adaptive("buttonInk",0xFFFFFF,0x21152F)
    static let lilac=adaptive("lilac",0xE1D4F5,0x352746)
    static let paper=adaptive("paper",0xFAF8FC,0x13101B)
    static let surface=adaptive("surface",0xFFFFFF,0x231C30)
    static let edge=adaptive("edge",0xFFFFFF,0x463654)
    static let mint=adaptive("mint",0xCCE8D9,0x24473F)
    static let peach=adaptive("peach",0xFCDBC9,0x422C36)
    static let imageWell=adaptive("imageWell",0xEEE9F2,0x191522)
    static let rainbow:[Color]=[peach,Color(red:0.98,green:0.92,blue:0.72),mint,Color(red:0.76,green:0.87,blue:0.97),lilac]
    static func editorial(_ size:CGFloat)->Font{NWStudyTypography.heading(size)}
}
struct PlayBackground:View {
    var body:some View {
        ZStack {
            PlayTheme.paper
            RadialGradient(colors:[PlayTheme.lilac.opacity(0.7),.clear],center:.topTrailing,startRadius:0,endRadius:650)
            RadialGradient(colors:[PlayTheme.peach.opacity(0.45),.clear],center:.bottomLeading,startRadius:0,endRadius:500)
        }.ignoresSafeArea()
    }
}
struct PlayPrimaryButton:ButtonStyle {
    var quiet=false
    func makeBody(configuration:Configuration)->some View {
        configuration.label.font(.system(size:14,weight:.semibold))
            .frame(minHeight:48).frame(maxWidth:.infinity)
            .foregroundStyle(quiet ? PlayTheme.violet : PlayTheme.buttonInk)
            .background(quiet ? PlayTheme.surface : PlayTheme.buttonFill,in:RoundedRectangle(cornerRadius:17))
            .scaleEffect(configuration.isPressed ? 0.98 : 1)
    }
}
extension View {
    func playEyebrow()->some View{font(.system(size:10,weight:.semibold)).tracking(2.1).foregroundStyle(PlayTheme.secondary)}
    func playSurface()->some View {
        padding(20).background(PlayTheme.surface.opacity(0.88),in:RoundedRectangle(cornerRadius:25))
            .overlay(RoundedRectangle(cornerRadius:25).strokeBorder(PlayTheme.edge.opacity(0.75)))
    }
}
struct WordGarden:View {
    var body:some View {
        GeometryReader {geo in
            Image("AdventureGarden").resizable().scaledToFill()
                .frame(width:geo.size.width,height:geo.size.height).clipped()
        }.accessibilityHidden(true)
    }
}
struct CartridgeArt:View {
    let system:NWUnifiedConsole
    var body:some View {
        ZStack {
            LinearGradient(colors:system == .gb ? [PlayTheme.mint,Color(red:0.66,green:0.78,blue:0.72)] : [PlayTheme.lilac,PlayTheme.peach],startPoint:.topLeading,endPoint:.bottomTrailing)
            RoundedRectangle(cornerRadius:16).fill(.white.opacity(0.34)).frame(width:82,height:98).rotationEffect(.degrees(-12))
                .overlay {
                    VStack(spacing:10){
                        Image(systemName:"sparkle").font(.system(size:29,weight:.ultraLight))
                        Text(system.short).font(PlayTheme.editorial(20))
                    }.foregroundStyle(PlayTheme.ink.opacity(0.60)).rotationEffect(.degrees(-12))
                }
            Circle().stroke(.white.opacity(0.40),lineWidth:1).frame(width:160).offset(x:65,y:-40)
        }
    }
}
