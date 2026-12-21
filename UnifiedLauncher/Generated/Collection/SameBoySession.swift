import Foundation
import UIKit
import AVFoundation

private final class NativeCoreStorage {
    let pointer:OpaquePointer
    @MainActor init(rom:URL,system:GameSystem)throws {
#if NW_EMUJI_RETRO
#if !NW_NATIVE_N64
        if system == .n64 {
            throw LibraryFailure("Il core Nintendo 64 è disponibile nella build di sviluppo.")
        }
#endif
        if system == .ps1 {
            let branded = ShellBrandIntro.enabled && !UIAccessibility.isVoiceOverRunning
                ? Bundle.main.url(forResource: "openbios", withExtension: "bin") : nil
            let firmware = branded ?? Bundle.main.url(forResource: "openbios-unbranded", withExtension: "bin")
            guard let bios = firmware,
                  let core = NWGBCreatePS1(rom.appendingPathComponent("layout.txt").path, bios.path) else {
                throw LibraryFailure("Il motore non riesce ad aprire il disco PlayStation.")
            }
            pointer = core
            return
        }
#endif
#if NW_EMUJI_RETRO
        if rom.pathExtension.lowercased()=="zip" {
            var info=nwrp_info(),bytes:UnsafeMutablePointer<UInt8>?,size=0
            guard nwrp_load(rom.path,NWRetroPack.extensions,NWRetroPack.memoryLimit(system),&bytes,&size,&info)==NWRP_OK,let bytes else {
                throw LibraryFailure("Il file compresso di questo gioco è danneggiato o troppo grande. Decomprimilo o importa di nuovo la ROM originale.")
            }
            NWSetMemoryROM(rom.path,bytes,size)
        }
        defer {NWClearMemoryROM()}
#endif
        let result:OpaquePointer?
        if let kind=system.classicKind,kind>=3 {
            let installed=try PlayFirmwareStore.directory()
            let missing=PlayFirmwareStore.missing(for:system)
            let firmware:URL
#if NW_EMUJI_RETRO
            if (system == .msx || system == .msx2), !missing.isEmpty,
               let replacement=Bundle.main.url(
                   forResource:system == .msx ? "msx-bios":"msx2-bios", withExtension:"bin", subdirectory:"CBIOS") {
                firmware=replacement.deletingLastPathComponent()
            } else {
                guard missing.isEmpty else{throw LibraryFailure("Manca il firmware per \(system.title): \(missing.joined(separator:", ")).")}
                firmware=installed
            }
#else
            guard missing.isEmpty else{throw LibraryFailure("Importa prima i firmware di \(system.title) nelle impostazioni: \(missing.joined(separator:", ")).")}
            firmware=installed
#endif
            result=NWGBCreateRetro(rom.path,kind,firmware.path)
        }
        else if [.nes,.sms,.gg].contains(system) {result=NWGBCreateClassic(rom.path,system == .nes ? 0:system == .sms ? 1:2)}
        else if system == .snes {
            guard let boards=Bundle.main.url(forResource:"SNES-Boards",withExtension:"bml") else{throw LibraryFailure("Le descrizioni delle cartucce SNES non sono disponibili.")}
            result=NWGBCreateSNES(rom.path,boards.path)
        }else if system == .gba {result=NWGBCreateGBA(rom.path)}
        else {
            guard let boot=Bundle.main.url(forResource:system == .gbc ? "cgb_boot_fast" : "dmg_boot",withExtension:"bin") else {throw LibraryFailure("Firmware libero del core non disponibile.")}
            result=NWGBCreate(rom.path,boot.path,system == .gbc)
        }
        guard let pointer=result else {throw LibraryFailure(system.classicKind.map{$0>=3 && $0 != 13} == true ? String(cString:NWClassicLastError()):"Il core non riesce ad aprire questa cartuccia; il titolo potrebbe non essere compatibile.")}
        self.pointer=pointer
    }
    deinit {NWGBDestroy(pointer)}
}
struct ResumeFailure:LocalizedError {
    let problem:Int
    var errorDescription:String? {"La sospensione non è compatibile con il core o il firmware attuale. Usa «Avvia dall'inizio»; il salvataggio della cartuccia rimane disponibile."}
}
final class EmulationSession: @unchecked Sendable {
    private let queue=DispatchQueue(label:"wayfinder.sameboy",qos:.userInteractive)
    private let audioQueue=DispatchQueue(label:"wayfinder.audio",qos:.userInitiated)
    private let storage:NativeCoreStorage
    private let saves:URL
    private var timer:DispatchSourceTimer?
    private var scheduledRate=0.0
    private var pauses:Set<String>=[]
    private var inputs:[String:UInt16]=[:]
    private var analogOwner:String?
    private var analogPosition = CGPoint.zero
    private var stopped=false
    private var typedKeys:[String]=[]
    private var typedKey:String?
    private var keyFrames=0
    private var framesPerTick=1
    private var lastBatterySave=Date()
    private var shownPixels=Data()
    private var shownSize=(0,0)
    private var repeats=0
    private var shownAt=DispatchTime(uptimeNanoseconds:0)
    private let mixes:Bool
    private let engine=AVAudioEngine()
    private var audioNode:AVAudioSourceNode?
#if NW_EMUJI_RETRO
    let discs:[URL]
    private var disc=1
    private var pendingDisc:(number:Int,closeAt:UInt64)?
#endif
    var onFrame:((UIImage)->Void)?
    var onError:((String)->Void)?
    var onFirstFrame:(()->Void)?
    @MainActor convenience init(rom:URL,saves:URL,color:Bool,resume:Bool)throws {
        try self.init(rom:rom,saves:saves,system:color ? .gbc : .gb,resume:resume)
    }
    @MainActor init(rom:URL,saves:URL,system:GameSystem,resume:Bool)throws {
        self.saves=saves
        mixes=[.gb,.gbc,.gba,.gg,.ws,.wsc,.nds].contains(system)
        try FileManager.default.createDirectory(at:saves,withIntermediateDirectories:true)
        storage=try NativeCoreStorage(rom:rom,system:system)
#if NW_EMUJI_RETRO
        discs = system == .ps1 ? NWPS1Set.layouts(rom) : []
#endif
        let battery=saves.appendingPathComponent("battery.sav")
        if FileManager.default.fileExists(atPath:battery.path) {
            guard NWGBBatteryLoad(storage.pointer,battery.path)==0 else {throw LibraryFailure("Il salvataggio della cartuccia non è leggibile. È stato conservato.")}
        }
        if resume {
            let state=saves.appendingPathComponent("resume.state")
            if FileManager.default.fileExists(atPath:state.path),!insertDisc(for:state) || NWGBStateLoad(storage.pointer,state.path) != 0 {
                throw ResumeFailure(problem:stateProblem(0))
            }
        }
    }
    deinit {timer?.cancel();engine.stop()}
    func start() {
        startAudio()
        queue.async { [weak self] in
            guard let self,!self.stopped,self.timer==nil else{return}
            let timer=DispatchSource.makeTimerSource(queue:self.queue)
            self.scheduledRate=NWGBFrameRate(self.storage.pointer)
            timer.setEventHandler { [weak self] in self?.tick() }
            self.timer=timer;self.schedule();timer.resume()
            NWGBAudioMute(self.storage.pointer,!self.pauses.isEmpty || self.framesPerTick>1)
            if !self.pauses.isEmpty {self.audioQueue.async{[weak self] in self?.engine.pause()}}
        }
    }
    private func schedule(after delay:Double=0) {
        guard let timer else{return}
        if pauses.isEmpty {timer.schedule(deadline:.now()+delay,repeating:1/scheduledRate,leeway:.milliseconds(1))}
        else {timer.schedule(deadline:.distantFuture)}
    }
    private func pausesChanged(from wasPaused:Bool) {
        NWGBAudioMute(storage.pointer,!pauses.isEmpty || framesPerTick>1)
        guard wasPaused == pauses.isEmpty else{return}
        schedule()
        if pauses.isEmpty {shownPixels=Data();startAudio()}
        else {audioQueue.async{[weak self] in self?.engine.pause()}}
    }
    private func tick() {
        guard !stopped,pauses.isEmpty else{return}
        let late=framesPerTick>1 ? DispatchTime.now().uptimeNanoseconds+16_000_000:UInt64.max
        for done in 0..<framesPerTick {
            if done>0,DispatchTime.now().uptimeNanoseconds>late {break}
            if keyFrames>0 {keyFrames-=1}
            else if let key=typedKey {NWGBKeyboard(storage.pointer,key,false);typedKey=nil;keyFrames=3}
            else if !typedKeys.isEmpty {let key=typedKeys.removeFirst();typedKey=key;NWGBKeyboard(storage.pointer,key,true);keyFrames=8}
            NWGBFrame(storage.pointer)
        }
#if NW_EMUJI_RETRO
        if let pending=pendingDisc,NWGBFrameCount(storage.pointer)>=pending.closeAt {closeTray()}
#endif
        let currentRate=NWGBFrameRate(storage.pointer)
        if currentRate>40 && currentRate<100 && abs(currentRate-scheduledRate)>0.1 {
            scheduledRate=currentRate;schedule(after:1/currentRate)
        }
        if pictureChanged(),let frame=image(shownPixels) {
            let first=NWGBFrameCount(storage.pointer)==1
            DispatchQueue.main.async { [weak self] in
                self?.onFrame?(frame);if first{self?.onFirstFrame?()}
            }
        }
        if Date().timeIntervalSince(lastBatterySave)>15 {
            lastBatterySave=Date()
            do {try persistBattery()}catch{report(error)}
        }
    }
    private func pictureChanged()->Bool {
        let size=(Int(NWGBWidth(storage.pointer)),Int(NWGBHeight(storage.pointer))),count=size.0*size.1*4
        guard let pixels=NWGBPixels(storage.pointer) else{return false}
        let now=DispatchTime.now()
        if size == shownSize,shownPixels.count==count,shownPixels.withUnsafeBytes({memcmp($0.baseAddress!,pixels,count)==0}) {
            repeats+=1
            if repeats>(mixes ? 1:0),now.uptimeNanoseconds-shownAt.uptimeNanoseconds<500_000_000 {return false}
        }else{
            repeats=0;shownSize=size;shownPixels=Data(bytes:pixels,count:count)
        }
        shownAt=now
        return true
    }
    private func image(_ ready:Data?=nil)->UIImage? {
        let width=Int(NWGBWidth(storage.pointer)),height=Int(NWGBHeight(storage.pointer))
        guard let pixels=NWGBPixels(storage.pointer),
              let provider=CGDataProvider(data:(ready ?? Data(bytes:pixels,count:width*height*4)) as CFData),
              let cg=CGImage(width:width,height:height,bitsPerComponent:8,bitsPerPixel:32,bytesPerRow:width*4,space:CGColorSpaceCreateDeviceRGB(),bitmapInfo:CGBitmapInfo(rawValue:CGImageAlphaInfo.premultipliedLast.rawValue),provider:provider,decode:nil,shouldInterpolate:false,intent:.defaultIntent) else{return nil}
        return UIImage(cgImage:cg)
    }
    private func clearInputState(){
        inputs.removeAll();analogOwner=nil;analogPosition = .zero
    }
    func releaseInputs(){
        queue.async{[weak self] in guard let self,!self.stopped else{return};self.clearInputState();self.typedKeys=[];self.typedKey=nil;NWGBKeyboard(self.storage.pointer,"",false);NWGBKeys(self.storage.pointer,0);NWGBTouch(self.storage.pointer,0,0,false)}
    }
    func typeKeys(_ keys:[String]) {queue.async{[weak self] in guard let self,!self.stopped else{return};self.typedKeys=Array(keys.prefix(256))}}
    func touch(_ x:Float,_ y:Float,down:Bool){queue.async{[weak self] in guard let self,!self.stopped else{return};NWGBTouch(self.storage.pointer,x,y,down && self.pauses.isEmpty)}}
    func ndsLayout(horizontal:Bool,swapped:Bool){queue.async{[weak self] in guard let self,!self.stopped else{return};NWGBTouch(self.storage.pointer,0,0,false);NWGBNDSLayout(self.storage.pointer,horizontal,swapped)}}
    func keyboard(_ key:String,down:Bool){queue.async{[weak self] in guard let self,!self.stopped else{return};NWGBKeyboard(self.storage.pointer,key,down && self.pauses.isEmpty)}}
    func keys(_ mask:UInt16,source:String,analog:CGPoint?=nil) {
        queue.async { [weak self] in
            guard let self,!self.stopped,self.pauses.isEmpty else{return}
            self.inputs[source]=mask
#if NW_NATIVE_N64
            if let analog,analog != .zero || self.analogOwner == source {
                self.analogOwner = analog == .zero ? nil:source
                self.analogPosition = analog
            }
#endif
            NWGBKeys(self.storage.pointer,self.inputs.values.reduce(0,|))
#if NW_NATIVE_N64
            if analog != nil {
                func axis(_ value:CGFloat)->Int16 { value.isFinite ? Int16(min(1,max(-1,value))*32767):0 }
                NWGBAnalog(self.storage.pointer,axis(self.analogPosition.x),axis(self.analogPosition.y))
            }
#endif
        }
    }
    func pause(_ reason:String,on:Bool) {
        queue.async { [weak self] in
            guard let self,!self.stopped else{return}
            let wasPaused = !self.pauses.isEmpty
            if on {self.pauses.insert(reason);self.typedKeys=[];self.typedKey=nil;self.keyFrames=0;self.clearInputState();NWGBKeys(self.storage.pointer,0);NWGBTouch(self.storage.pointer,0,0,false);NWGBKeyboard(self.storage.pointer,"",false)}
            else {self.pauses.remove(reason)}
            self.pausesChanged(from:wasPaused)
        }
    }
    func setSpeedMultiplier(_ multiplier:Int) {
        queue.async { [weak self] in
            guard let self,!self.stopped else{return}
            self.framesPerTick=min(10,max(1,multiplier))
            NWGBAudioMute(self.storage.pointer,!self.pauses.isEmpty || self.framesPerTick>1)
        }
    }
    var nominalRate:Double {queue.sync{NWGBFrameRate(storage.pointer)}}
    func captureForStudy()async throws->UIImage {
        try await withCheckedThrowingContinuation { continuation in
            queue.async { [weak self] in
                guard let self,!self.stopped,let image=self.image() else {continuation.resume(throwing:LibraryFailure("Nessun fotogramma disponibile."));return}
                let wasPaused = !self.pauses.isEmpty
                self.pauses.insert("study");self.clearInputState()
                NWGBKeys(self.storage.pointer,0);self.pausesChanged(from:wasPaused)
                let format=UIGraphicsImageRendererFormat();format.scale=1;format.opaque=true
                let width=CGFloat(NWGBWidth(self.storage.pointer)),height=CGFloat(NWGBHeight(self.storage.pointer))
                let size=CGSize(width:960,height:960*height/width)
                let enlarged=UIGraphicsImageRenderer(size:size,format:format).image{context in
                    context.cgContext.interpolationQuality = .none
                    image.draw(in:CGRect(origin:.zero,size:size))
                }
                continuation.resume(returning:enlarged)
            }
        }
    }
    func saveCheckpoint()async throws {
        try await withCheckedThrowingContinuation { (continuation:CheckedContinuation<Void,Error>) in
            queue.async { [weak self] in
                guard let self,!self.stopped else {continuation.resume(throwing:LibraryFailure("Il gioco è chiuso."));return}
                do{try self.persistAll();continuation.resume()}catch{continuation.resume(throwing:error)}
            }
        }
    }
    func saveQuickState(slot: Int? = nil)async throws {
        let filename = slot.map { "slot-\($0).state" } ?? "quick.state"
        try await withCheckedThrowingContinuation { (continuation:CheckedContinuation<Void,Error>) in
            queue.async { [weak self] in
                guard let self,!self.stopped else {continuation.resume(throwing:LibraryFailure("Il gioco è chiuso."));return}
                do{try self.persistBattery();try self.atomicSave(filename){NWGBStateSave(self.storage.pointer,$0)};continuation.resume()}catch{continuation.resume(throwing:error)}
            }
        }
    }
    private func stateName(_ slot:Int)->String {slot == 0 ? "resume.state" : "slot-\(slot).state"}
    func stateProblem(_ slot:Int)->Int {
        let state=saves.appendingPathComponent(stateName(slot))
#if NW_EMUJI_RETRO
        if discs.count>1,let text=try? String(contentsOf:state.appendingPathExtension("disc"),encoding:.utf8),
           let number=Int(text.trimmingCharacters(in:.whitespacesAndNewlines)),number>0,!discs.indices.contains(number-1) {return -number}
#endif
        return Int(NWGBStateCheck(storage.pointer,state.path))
    }
    func loadQuickState(slot: Int? = nil)async throws->Bool {
        let filename = slot.map(stateName) ?? "quick.state"
        return
        try await withCheckedThrowingContinuation { (continuation:CheckedContinuation<Bool,Error>) in
            queue.async { [weak self] in
                guard let self,!self.stopped else {continuation.resume(throwing:LibraryFailure("Il gioco è chiuso."));return}
                let state=self.saves.appendingPathComponent(filename)
                guard FileManager.default.fileExists(atPath:state.path) else {continuation.resume(returning:false);return}
                self.clearInputState();self.typedKeys=[];self.typedKey=nil;self.keyFrames=0
                NWGBKeys(self.storage.pointer,0);NWGBTouch(self.storage.pointer,0,0,false)
                guard self.insertDisc(for:state),NWGBStateLoad(self.storage.pointer,state.path)==0 else {continuation.resume(throwing:LibraryFailure("Il punto rapido non è compatibile con il core attuale."));return}
                continuation.resume(returning:true)
            }
        }
    }
    func currentFrame()async->UIImage? {
        await withCheckedContinuation { continuation in queue.async { [weak self] in continuation.resume(returning:self?.image()) } }
    }
    func background() {pause("background",on:true);queue.async{[weak self] in do{try self?.persistAll()}catch{self?.report(error)}}}
    func foreground() {
        pause("background",on:false)
        queue.async{[weak self] in guard let self,!self.stopped,self.pauses.isEmpty else{return};self.startAudio()}
    }
    func stop()async throws {
        audioQueue.async{[weak self] in self?.engine.stop()}
        try await withCheckedThrowingContinuation { (continuation:CheckedContinuation<Void,Error>) in
            queue.async { [weak self] in
                guard let self else{continuation.resume();return}
                self.timer?.cancel();self.timer=nil
                self.stopped=true;NWGBAudioMute(self.storage.pointer,true)
                self.audioQueue.async{[weak self] in self?.engine.stop()}
                do{try self.persistAll();continuation.resume()}catch{continuation.resume(throwing:error)}
            }
        }
    }
    private func atomicSave(_ name:String,allowBusy:Bool=false,save:(String)->Int32)throws {
        let target=saves.appendingPathComponent(name)
        let temporary=saves.appendingPathComponent(name+".pending")
#if NW_EMUJI_RETRO
        let state=name.hasSuffix(".state")
        if state,pendingDisc != nil {closeTray()}
#endif
        let result = save(temporary.path)
        if allowBusy && result == -2 { return }
        guard result==0 else{throw LibraryFailure("Impossibile scrivere il salvataggio.")}
        if FileManager.default.fileExists(atPath:temporary.path),rename(temporary.path,target.path) != 0 {throw LibraryFailure("Impossibile completare il salvataggio.")}
#if NW_EMUJI_RETRO
        if state,discs.count>1 {try Data("\(disc)\n".utf8).write(to:target.appendingPathExtension("disc"),options:.atomic)}
#endif
    }
#if NW_EMUJI_RETRO
    var currentDisc:Int {queue.sync{pendingDisc?.number ?? disc}}
    func changeDisc(_ number:Int) {
        queue.async { [weak self] in
            guard let self,!self.stopped,self.discs.indices.contains(number-1),number != (self.pendingDisc?.number ?? self.disc) else{return}
            if self.pendingDisc == nil {guard NWGBOpenTray(self.storage.pointer)==0 else{return}}
            let second=UInt64(max(1,NWGBFrameRate(self.storage.pointer).rounded()))
            self.pendingDisc=(number,NWGBFrameCount(self.storage.pointer)+second)
        }
    }
    private func closeTray() {
        guard let pending=pendingDisc else{return}
        pendingDisc=nil
        if NWGBCloseTray(storage.pointer,discs[pending.number-1].path)==0 {disc=pending.number}
        else {report(LibraryFailure("Il disco scelto non è leggibile: è rimasto quello di prima."))}
    }
    private func insertDisc(for state:URL)->Bool {
        guard discs.count>1 else{return true}
        let text=(try? String(contentsOf:state.appendingPathExtension("disc"),encoding:.utf8)) ?? "1"
        guard let number=Int(text.trimmingCharacters(in:.whitespacesAndNewlines)),discs.indices.contains(number-1) else{return false}
        pendingDisc=nil
        if number==disc && !NWGBTrayOpen(storage.pointer) {return true}
        if !NWGBTrayOpen(storage.pointer) {guard NWGBOpenTray(storage.pointer)==0 else{return false}}
        guard NWGBCloseTray(storage.pointer,discs[number-1].path)==0 else{return false}
        disc=number
        return true
    }
#else
    private func insertDisc(for state:URL)->Bool {true}
#endif
    private func persistBattery()throws {try atomicSave("battery.sav"){NWGBBatterySave(storage.pointer,$0)}}
    private func persistAll()throws {
        try persistBattery()
        try atomicSave("resume.state", allowBusy: true){NWGBStateSave(storage.pointer,$0)}
        if let png=image()?.pngData(){try png.write(to:saves.appendingPathComponent("preview.png"),options:.atomic)}
    }
    private func report(_ error:Error) {DispatchQueue.main.async{[weak self] in self?.onError?(error.localizedDescription)}}
    private func startAudio() {
        #if !targetEnvironment(simulator)
        audioQueue.async{[weak self] in self?.configureAudio()}
        #endif
    }
    private func configureAudio() {
        do {
            let audio=AVAudioSession.sharedInstance()
            try audio.setCategory(.playback,mode:.default)
            try audio.setPreferredSampleRate(48000)
            try audio.setActive(true)
            if audioNode==nil {
                let format=AVAudioFormat(standardFormatWithSampleRate:48000,channels:2)!
                let storage=self.storage
                let node=AVAudioSourceNode(format:format){_,_,count,list in
                    let buffers=UnsafeMutableAudioBufferListPointer(list)
                    guard buffers.count==2,let left=buffers[0].mData?.assumingMemoryBound(to:Float.self),let right=buffers[1].mData?.assumingMemoryBound(to:Float.self) else{return noErr}
                    NWGBAudioRead(storage.pointer,left,right,count)
                    return noErr
                }
                engine.attach(node);engine.connect(node,to:engine.mainMixerNode,format:format);audioNode=node
            }
            if !engine.isRunning {NWGBAudioDrop(storage.pointer);try engine.start()}
        } catch {report(LibraryFailure("Audio non disponibile: "+error.localizedDescription))}
    }
    func advanceForTesting(_ frames:Int)->UIImage? {queue.sync{if !stopped && pauses.isEmpty{for _ in 0..<frames{NWGBFrame(storage.pointer)}};return image()}}
    var frameCount:UInt64 {queue.sync{NWGBFrameCount(storage.pointer)}}
}
typealias SameBoySession=EmulationSession
