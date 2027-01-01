// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-2.0-or-later
import SwiftUI
import UIKit
import WebKit

private final class WordPresentation:ObservableObject {
    @Published var data:[String:Any]=[:]
    var action:((String,NSDictionary)->Void)?
}
private func string(_ item:[String:Any],_ key:String)->String {item[key] as? String ?? ""}
private func rows(_ item:[String:Any],_ key:String)->[[String:Any]] {item[key] as? [[String:Any]] ?? []}
private func strings(_ item:[String:Any],_ key:String)->[String] {item[key] as? [String] ?? []}

private struct WordDetails:View {
    @ObservedObject var model:WordPresentation
    private let ink=Color(red:0.20,green:0.12,blue:0.33)
    private let accent=Color(red:0.40,green:0.28,blue:0.57)
    private var token:[String:Any]{model.data["token"] as? [String:Any] ?? [:]}
    var body:some View {
        ScrollView {
            VStack(alignment:.leading,spacing:20) {
                if (model.data["canGoBack"] as? Bool)==true {
                    Button {model.action?("previous",[:])} label:{Label("Vocabolo precedente",systemImage:"chevron.backward")}
                        .accessibilityIdentifier("nw.open.previous")
                }
                if model.data["loading"] as? Bool == true {ProgressView("Consulto il dizionario e il prontuario…")}
                let form=string(token,"formText"),compound=string(token,"compoundText")
                if !form.isEmpty || !compound.isEmpty {
                    block("FORMA E STRUTTURA",icon:"textformat.abc") {
                        if !form.isEmpty {Text(form).accessibilityIdentifier("nw.open.form")}
                        if !compound.isEmpty {Text(compound)}
                    }
                }
                ForEach(Array(rows(model.data,"entries").prefix(4).enumerated()),id:\.offset) { index,entry in
                    block("SIGNIFICATI",icon:"book.closed") {
                        Text(strings(entry,"kanji").joined(separator:"・")).font(.custom("HiraMinProN-W6",size:23))
                        Text(strings(entry,"readings").joined(separator:"・")).font(.custom("HiraMinProN-W3",size:18)).foregroundStyle(accent)
                        let senses=entry["senseGlosses"] as? [[String]] ?? []
                        let labels=entry["senseLabels"] as? [Any] ?? []
                        ForEach(Array(senses.enumerated()),id:\.offset) { number,sense in
                            HStack(alignment:.firstTextBaseline,spacing:10) {
                                Text(String(number+1)).font(.system(size:11,weight:.bold)).frame(width:23,height:23).background(accent.opacity(0.10),in:Circle())
                                Text(sense.joined(separator:"; ")).font(.custom("Georgia",size:18)).textSelection(.enabled)
                                    .accessibilityIdentifier("nw.open.sense.\(index).\(number)")
                            }
                            if labels.indices.contains(number),let language=labels[number] as? String {Text(language).font(.caption).foregroundStyle(.secondary)}
                        }
                        if senses.isEmpty {Text(strings(entry,"displayGlosses").joined(separator:"; ")).accessibilityIdentifier("nw.open.sense.\(index).0")}
                    }
                }
                ForEach(Array(rows(token,"readings").enumerated()),id:\.offset) { _,reading in
                    Button {model.action?("reading",reading as NSDictionary)} label:{
                        VStack(alignment:.leading,spacing:5){Text(string(reading,"head")).bold();Text(string(reading,"gloss")).font(.callout)}.frame(maxWidth:.infinity,alignment:.leading)
                    }.buttonStyle(.bordered).accessibilityLabel("Altra lettura: "+string(reading,"head"))
                }
                ForEach(Array(rows(model.data,"grammar").enumerated()),id:\.offset) { index,match in
                    if let rule=match["rule"] as? [String:Any] {
                        let languages=rule["text"] as? [String:[String:Any]] ?? [:]
                        let explanation=languages["it"] ?? languages["en"] ?? [:]
                        block("PRONTUARIO · "+string(rule,"level"),icon:"books.vertical") {
                            Text(string(rule,"pattern")).font(.custom("HiraMinProN-W6",size:23))
                            if !string(rule,"romaji").isEmpty {Text(string(rule,"romaji")).font(.caption).foregroundStyle(accent)}
                            if !explanation.isEmpty {
                                notion("Funzione",string(explanation,"does"),id:"nw.open.grammar.function.\(index)")
                                notion("Struttura",string(explanation,"form"),id:"nw.open.grammar.structure.\(index)")
                                notion("Nota",string(explanation,"note"),id:"nw.open.grammar.note.\(index)")
                                if let example=rule["example"] as? [String:Any] {
                                    notion("Esempio",string(example,"japanese"),id:"nw.open.grammar.example.\(index)")
                                    Text(string(example,"reading")).font(.caption)
                                    Text(string(explanation,"translation")).font(.callout)
                                }
                            } else {
                                ConnectedRule(rule:rule)
                            }
                            Button("Apri la lezione") {model.action?("lesson",rule as NSDictionary)}
                                .accessibilityIdentifier("nw.open.lesson.\(index)")
                        }
                    }
                }
                ForEach(Array(rows(model.data,"kanji").enumerated()),id:\.offset) { index,kanji in
                    block("KANJI",icon:"character.book.closed") {
                        HStack{Text(string(kanji,"character")).font(.custom("HiraMinProN-W6",size:34)).accessibilityIdentifier("nw.open.kanji.\(index)");Spacer();Text(string(kanji,"level")).font(.caption)}
                        Text(string(kanji,"meaning")).textSelection(.enabled)
                        Text("音: "+strings(kanji,"onyomi").joined(separator:"・")).foregroundStyle(accent)
                        Text("訓: "+strings(kanji,"kunyomi").joined(separator:"・"))
                        if let strokes=kanji["strokes"] as? Int {Text("Tratti: \(strokes)").font(.caption)}
                        Button("Studia il kanji in Wayfinder") {model.action?("kanji",kanji as NSDictionary)}
                    }
                }
                if !string(model.data,"message").isEmpty {Text(string(model.data,"message")).font(.callout).foregroundStyle(.secondary)}
                block("FRASE DEL GIOCO",icon:"text.quote") {
                    Text(string(model.data,"sentence")).textSelection(.enabled)
                    HStack {
                        Button(model.data["saved"] as? Bool == true ? "Frase salvata":"Salva frase",systemImage:"bookmark") {model.action?("save",[:])}.disabled(model.data["saved"] as? Bool == true)
                        Spacer()
                        Button("Analisi in Wayfinder",systemImage:"arrow.up.right") {model.action?("analysis",[:])}
                    }.font(.caption)
                }
            }.padding(.horizontal,18).padding(.vertical,12).frame(maxWidth:.infinity,alignment:.leading)
        }.accessibilityIdentifier("nw.open.definition")
            .font(.custom("Georgia",size:17)).foregroundStyle(ink).tint(accent).environment(\.colorScheme,.light)
    }
    @ViewBuilder private func notion(_ title:String,_ text:String,id:String)->some View {
        if !text.isEmpty {VStack(alignment:.leading,spacing:5){Text(title.uppercased()).font(.system(size:10,weight:.semibold)).tracking(1).foregroundStyle(accent);Text(text).textSelection(.enabled).accessibilityIdentifier(id)}}
    }
    private func block<Content:View>(_ title:String,icon:String,@ViewBuilder content:()->Content)->some View {
        VStack(alignment:.leading,spacing:10){Label(title,systemImage:icon).font(.system(size:10,weight:.bold)).tracking(1.1).foregroundStyle(accent);content()}
            .padding(16).frame(maxWidth:.infinity,alignment:.leading).background(.white.opacity(0.30),in:RoundedRectangle(cornerRadius:18))
            .overlay(RoundedRectangle(cornerRadius:18).stroke(.white.opacity(0.42),lineWidth:0.7))
    }
}

private struct ConnectedRule:View {
    let rule:[String:Any]
    @State private var height:CGFloat=340
    @State private var revision=0
    @State private var account=false
    private var url:URL {
        var url=URLComponents(string:"https://www.nihongowayfinder.com/grammar/rules")!
        url.queryItems=[URLQueryItem(name:"rule",value:string(rule,"id")),URLQueryItem(name:"q",value:string(rule,"pattern"))]
        return url.url!
    }
    var body:some View {
        VStack(alignment:.leading,spacing:10) {
            Text("Il tuo prontuario Wayfinder").font(.caption).foregroundStyle(.secondary)
            RuleWeb(url:url,ruleID:string(rule,"id"),height:{if $0.isFinite {height=$0}}).frame(height:height).id(revision)
            Button("Prontuario completo e accesso account"){account=true}
                .accessibilityIdentifier("nw.open.connected-rule")
        }.sheet(isPresented:$account,onDismiss:{revision+=1}) {
            NavigationStack{RuleWeb(url:url,ruleID:nil,height:{_ in}).ignoresSafeArea(edges:.bottom)
                .navigationTitle("Nihon-go Wayfinder").navigationBarTitleDisplayMode(.inline)
                .toolbar{ToolbarItem(placement:.confirmationAction){Button("Torna allo studio"){account=false}}}}
        }
    }
}
private struct RuleWeb:UIViewRepresentable {
    let url:URL
    let ruleID:String?
    let height:(CGFloat)->Void
    func makeCoordinator()->Coordinator{Coordinator(self)}
    func makeUIView(context:Context)->WKWebView {
        let configuration=WKWebViewConfiguration();configuration.websiteDataStore = .default()
        if let ruleID,let data=try? JSONSerialization.data(withJSONObject:["grammar-rule-"+ruleID]),let quoted=String(data:data,encoding:.utf8) {
            let script="""
            if(location.origin==='https://www.nihongowayfinder.com'){
              const id=\(quoted)[0];let last=0;
              const focus=()=>{
                const card=document.querySelector('[data-testid="'+id+'"]');if(!card)return;
                if(!document.querySelector('[data-testid="'+id+'-body"]')){const toggle=card.querySelector('[aria-expanded="false"]');if(toggle)toggle.click();}
                if(!document.getElementById('nw-player-rule')){const style=document.createElement('style');style.id='nw-player-rule';style.textContent='html,body{background:transparent!important}body{visibility:hidden!important}[data-testid="'+id+'"],[data-testid="'+id+'"] *{visibility:visible!important}[data-testid="'+id+'"]{position:fixed!important;inset:0 auto auto 0!important;width:100%!important;max-width:none!important;margin:0!important;box-sizing:border-box!important}';document.head.appendChild(style);}
                for(let p=card.parentElement;p;p=p.parentElement){p.style.transform='none';p.style.overflow='visible';}
                const size=Math.ceil(card.scrollHeight)+12;if(size!==last){last=size;window.webkit.messageHandlers.nwRuleHeight.postMessage(size);}
              };focus();setInterval(focus,800);
            }
            """
            configuration.userContentController.addUserScript(WKUserScript(source:script,injectionTime:.atDocumentEnd,forMainFrameOnly:true))
            configuration.userContentController.add(context.coordinator,name:"nwRuleHeight")
        }
        let view=WKWebView(frame:.zero,configuration:configuration);view.isOpaque=false;view.backgroundColor = .clear;view.scrollView.backgroundColor = .clear;view.load(URLRequest(url:url));return view
    }
    func updateUIView(_ view:WKWebView,context:Context){}
    static func dismantleUIView(_ view:WKWebView,coordinator:Coordinator){view.stopLoading();view.configuration.userContentController.removeScriptMessageHandler(forName:"nwRuleHeight")}
    final class Coordinator:NSObject,WKScriptMessageHandler {
        let owner:RuleWeb
        init(_ owner:RuleWeb){self.owner=owner}
        func userContentController(_ controller:WKUserContentController,didReceive message:WKScriptMessage){
            guard message.frameInfo.isMainFrame,message.frameInfo.securityOrigin.protocol=="https",message.frameInfo.securityOrigin.host=="www.nihongowayfinder.com",let value=message.body as? Double,value.isFinite else{return}
            owner.height(max(100,min(1600,CGFloat(value))))
        }
    }
}

@objc(NWPSPOpenWordDetailsController) public final class NWPSPOpenWordDetailsController:UIViewController {
    private let model=WordPresentation()
    private var host:UIHostingController<WordDetails>?
    @objc public static func make(_ action:@escaping(String,NSDictionary)->Void)->NWPSPOpenWordDetailsController {
        let controller=NWPSPOpenWordDetailsController();controller.model.action=action;return controller
    }
    @objc public func update(_ data:NSDictionary){model.data=data as? [String:Any] ?? [:]}
    public override func viewDidLoad(){
        super.viewDidLoad();view.backgroundColor = .clear
        let host=UIHostingController(rootView:WordDetails(model:model));self.host=host;host.view.backgroundColor = .clear;addChild(host);view.addSubview(host.view);host.didMove(toParent:self)
    }
    public override func viewDidLayoutSubviews(){super.viewDidLayoutSubviews();host?.view.frame=view.bounds}
}
