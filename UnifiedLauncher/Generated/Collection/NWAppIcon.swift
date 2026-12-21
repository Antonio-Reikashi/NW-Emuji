import SwiftUI
import CoreText

struct NWAppIcon:View {
    let name:String
    var size:CGFloat=24
    private static let glyphs:[String:Int] = {
        if let font=Bundle.main.url(forResource:"Ionicons",withExtension:"ttf"){CTFontManagerRegisterFontsForURL(font as CFURL,.process,nil)}
        guard let url=Bundle.main.url(forResource:"WayfinderIcons",withExtension:"json"),let data=try? Data(contentsOf:url) else{return [:]}
        return (try? JSONDecoder().decode([String:Int].self,from:data)) ?? [:]
    }()
    var body:some View {Text(Self.glyphs[name].flatMap(UnicodeScalar.init).map(String.init) ?? "").font(.custom("Ionicons",size:size)).accessibilityHidden(true)}
}
