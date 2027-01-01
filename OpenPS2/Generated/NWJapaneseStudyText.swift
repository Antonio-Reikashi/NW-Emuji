// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Nihon-go Wayfinder
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
// of the Software, and to permit persons to whom the Software is furnished to do
// so, subject to the following conditions:
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.
import Foundation

enum NWJapaneseStudyText {
    private static let script=try! NSRegularExpression(pattern:"^[\\p{Hiragana}\\p{Katakana}\\p{Han}]$")
    private static let marks:Set<UInt32>=[0x30fc,0xff70,0x3005,0x303b,0x3006,0x3099,0x309a,0xff9e,0xff9f]
    private static let systems=["Hiragana","Katakana","Han"].map{try! NSRegularExpression(pattern:"^\\p{"+$0+"}$")}
    private static func base(_ scalar:Unicode.Scalar)->Bool {
        guard !marks.contains(scalar.value),CharacterSet.letters.contains(scalar) || scalar.value==0x3007 else{return false}
        let text=String(scalar)
        return script.firstMatch(in:text,range:NSRange(text.startIndex...,in:text)) != nil
    }
    static func component(_ character:String)->Bool {
        !character.isEmpty && character.unicodeScalars.allSatisfy{base($0) || marks.contains($0.value)}
    }
    static func containsJapanese(_ text:String)->Bool {text.unicodeScalars.contains(where:base)}
    static func preservesWritingSystems(_ source:String,_ target:String,allowUraConfusion:Bool=false)->Bool {
        let a=source.filter{!$0.isWhitespace},b=target.filter{!$0.isWhitespace}
        guard a.count==b.count else{return false}
        func system(_ glyph:Character)->Int? {
            guard let scalar=glyph.unicodeScalars.first(where:base)else{return nil}
            let text=String(scalar),range=NSRange(text.startIndex...,in:text)
            return systems.firstIndex{$0.firstMatch(in:text,range:range) != nil}
        }
        return zip(a,b).allSatisfy{old,new in old==new || (system(old) != nil && system(old)==system(new))
            || (allowUraConfusion && ((old=="う" && new=="ラ") || (old=="ラ" && new=="う")))}
    }
    static func onlyJapanese(_ text:String)->Bool {containsJapanese(text) && text.allSatisfy{component(String($0))}}
    static func ranges(in text:String)->[NSRange] {
        var start:String.Index?,result:[NSRange]=[]
        func append(_ end:String.Index){if let begin=start,containsJapanese(String(text[begin..<end])){result.append(NSRange(begin..<end,in:text))};start=nil}
        for index in text.indices {
            if component(String(text[index])){if start==nil{start=index}}else{append(index)}
        }
        append(text.endIndex);return result
    }
}

enum NWStudyTextFilter:String,CaseIterable,Identifiable {
    case japaneseOnly="japanese",unfiltered="unfiltered"
    static let preferenceKey="nw.study.targetFilter"
    static var current:Self {saved()}
    static func saved(in defaults:UserDefaults = .standard)->Self{Self(rawValue:defaults.string(forKey:preferenceKey) ?? "") ?? .japaneseOnly}
    var id:String{rawValue}
    var title:String{self == .japaneseOnly ? "Solo giapponese":"Senza filtro"}
    var explanation:String{self == .japaneseOnly ? "Seleziona solo hiragana, katakana e kanji. Numeri, altri alfabeti e simboli restano esclusi.":"Seleziona tutti gli elementi riconosciuti, inclusi numeri, altri alfabeti, punteggiatura e simboli."}
    func containsTarget(_ text:String)->Bool {
        self == .japaneseOnly ? NWJapaneseStudyText.containsJapanese(text):text.contains{component(String($0))}
    }
    func component(_ text:String)->Bool {
        if self == .japaneseOnly{return NWJapaneseStudyText.component(text)}
        return text.unicodeScalars.contains{!CharacterSet.whitespacesAndNewlines.contains($0) && !CharacterSet.controlCharacters.contains($0)}
    }
    func allowsTarget(_ text:String)->Bool{containsTarget(text) && text.allSatisfy{component(String($0))}}
    func ranges(in text:String)->[NSRange] {
        if self == .japaneseOnly{return NWJapaneseStudyText.ranges(in:text)}
        var start:String.Index?,result:[NSRange]=[]
        func append(_ end:String.Index){if let begin=start{result.append(NSRange(begin..<end,in:text))};start=nil}
        for index in text.indices{if component(String(text[index])){if start==nil{start=index}}else{append(index)}}
        append(text.endIndex);return result
    }
}
