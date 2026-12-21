import Foundation

enum LauncherIdentity {
    private struct Palette:Decodable {let light:String;let dark:String}
    private struct Manifest:Decodable {let name:String;let slogan:String;let colors:[String:Palette]}
    private static let manifest:Manifest? = {
        guard let url=Bundle.main.url(forResource:"LauncherIdentity",withExtension:"json"),
              let data=try? Data(contentsOf:url) else{return nil}
        return try? JSONDecoder().decode(Manifest.self,from:data)
    }()
    static var name:String{manifest?.name ?? "Nihon-go Games Wayfinder"}
    static var slogan:String{manifest?.slogan ?? "Find your way through Japanese"}
    static func palette(_ key:String,fallback:(UInt32,UInt32))->(UInt32,UInt32) {
        guard let palette=manifest?.colors[key],let light=UInt32(palette.light,radix:16),let dark=UInt32(palette.dark,radix:16) else{return fallback}
        return (light,dark)
    }
}
