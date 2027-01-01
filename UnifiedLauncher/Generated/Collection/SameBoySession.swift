import Foundation
import UIKit
import AVFoundation

private final class NativeCoreStorage {
    let pointer:OpaquePointer
    @MainActor init(rom:URL,saves:URL,system:GameSystem)throws {
#if NW_EMUJI_RETRO
        if system.isComputer {
            pointer=try Self.computer(rom,saves:saves,system:system)
            return
        }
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
                guard missing.isEmpty else{throw LibraryFailure("Manca il firmware per %@: %@.",system.title,missing.joined(separator:", "))}
                firmware=installed
            }
#else
            guard missing.isEmpty else{throw LibraryFailure("Importa prima i firmware di %@ nelle impostazioni: %@.",system.title,missing.joined(separator:", "))}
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
#if NW_EMUJI_RETRO
    @MainActor private static func computer(_ rom:URL,saves:URL,system:GameSystem)throws->OpaquePointer {
        guard NWComputers.available(system) else {throw LibraryFailure("%@ non è disponibile in questa versione.",system.title)}
        guard let media=NWComputerSet.media(rom) else {throw LibraryFailure("I dischi di questo gioco sono incompleti. Importa di nuovo i suoi file: i salvataggi vengono conservati.")}
        let id=rom.deletingPathExtension().lastPathComponent
        let options=NWComputerOptions.current(system,game:id)
        let written=saves.appendingPathComponent("disks",isDirectory:true)
        try FileManager.default.createDirectory(at:written,withIntermediateDirectories:true)
        let support=try NWComputerFirmware.support(system)
        var problem:Int32=0
        let core:OpaquePointer? = system.rawValue.withCString {name in id.withCString {identity in media.path.withCString {disk in
            support.path.withCString {files in written.path.withCString {own in options.model.withCString {model in
                var setup=NWComputerSetup(system:name,identity:identity,media:disk,support:files,writable:own,model:model,fastLoad:options.fastLoad,ntsc:options.ntsc)
                return NWGBCreateComputer(&setup,&problem)
            }}}
        }}}
        if let core {return core}
        let detail=NWComputers.lastError(system)
        switch Int(problem) {
        case NWComputerNeedsROM:
            throw LibraryFailure("Per avviare questo gioco manca un file di sistema: %@ (%@). Copialo dal tuo computer e aggiungilo in Impostazioni › Computer › %@ › File di sistema.",NWComputerFirmware.needed(system,detail),system.title,system.title)
        case NWComputerUnsupported:throw LibraryFailure("Questo gioco non funziona con il modello scelto. Prova un altro modello nelle impostazioni di %@.",system.title)
        case NWComputerMissing:throw LibraryFailure("Manca uno dei dischi di questo gioco. Importa di nuovo i suoi file: i salvataggi vengono conservati.")
        default:throw LibraryFailure("Uno dei dischi di questo gioco è danneggiato.")
        }
    }
#endif
}
struct ResumeFailure:LocalizedError {
    let problem:Int
    var errorDescription:String? {NSLocalizedString("La sospensione non è compatibile con il core o il firmware attuale. Usa «Avvia dall'inizio»; il salvataggio della cartuccia rimane disponibile.",comment:"")}
}
final class EmulationLane: @unchecked Sendable {
    private let queue:DispatchQueue?
    private let thread:LaneThread?
    init(label:String,dedicated:Bool) {
        if dedicated {thread=LaneThread(label:label);queue=nil}
        else {thread=nil;queue=DispatchQueue(label:label,qos:.userInteractive)}
    }
    func async(_ work:@escaping @Sendable ()->Void) {
        if let thread {thread.async(work)} else {queue?.async(execute:work)}
    }
    func sync<T>(_ work:()->T)->T {
        guard let thread else {return queue!.sync(execute:work)}
        return withoutActuallyEscaping(work) { escaping in
            let box=LaneResult(escaping)
            let done=DispatchSemaphore(value:0)
            thread.async {box.run();done.signal()}
            done.wait()
            return box.value!
        }
    }
    func makeTimer(_ handler:@escaping @Sendable ()->Void)->LaneTimer {
        if let thread {return LaneTimer(thread:thread,handler:handler)}
        let source=DispatchSource.makeTimerSource(queue:queue)
        source.setEventHandler(handler:handler)
        return LaneTimer(source:source)
    }
}
private final class LaneMeter: @unchecked Sendable {
    private let lock=NSLock()
    private var frames:UInt64=0
    private var rate=0.0
    func publish(_ frames:UInt64,_ rate:Double) {lock.lock();self.frames=frames;self.rate=rate;lock.unlock()}
    var latest:(frames:UInt64,rate:Double) {lock.lock();defer{lock.unlock()};return (frames,rate)}
}
private final class LaneResult<T>: @unchecked Sendable {
    var work:(()->T)?
    var value:T?
    init(_ work:@escaping ()->T) {self.work=work}
    func run() {value=work?();work=nil}
}
final class LaneTimer: @unchecked Sendable {
    private let source:DispatchSourceTimer?
    private let thread:LaneThread?
    private let handler:(@Sendable ()->Void)?
    fileprivate init(source:DispatchSourceTimer) {self.source=source;thread=nil;handler=nil}
    fileprivate init(thread:LaneThread,handler:@escaping @Sendable ()->Void) {source=nil;self.thread=thread;self.handler=handler}
    func run(after delay:Double,every interval:Double) {
        if let source {source.schedule(deadline:.now()+delay,repeating:interval,leeway:.milliseconds(1))}
        else if let handler {thread?.arm(after:delay,every:interval,handler:handler)}
    }
    func park() {
        if let source {source.schedule(deadline:.distantFuture)} else {thread?.park()}
    }
    func resume() {source?.resume()}
    func cancel() {
        if let source {source.cancel()} else {thread?.disarm()}
    }
}
final class LaneThread: @unchecked Sendable {
    private final class State: @unchecked Sendable {
        let condition=NSCondition()
        var work:[@Sendable ()->Void]=[]
        var next=0
        var handler:(@Sendable ()->Void)?
        var interval:UInt64=0
        var due:UInt64=0
        var armed=false
        var exit=false
    }
    private let state=State()
    init(label:String) {
        let state=self.state
        let thread=Thread {LaneThread.loop(state)}
        thread.name=label
        thread.qualityOfService = .userInteractive
        thread.stackSize=8<<20
        thread.start()
    }
    deinit {
        state.condition.lock();state.exit=true;state.condition.signal();state.condition.unlock()
    }
    func async(_ work:@escaping @Sendable ()->Void) {
        state.condition.lock();state.work.append(work);state.condition.signal();state.condition.unlock()
    }
    fileprivate func arm(after delay:Double,every interval:Double,handler:@escaping @Sendable ()->Void) {
        state.condition.lock()
        state.handler=handler
        state.interval=UInt64(max(interval,0.001)*1e9)
        state.due=DispatchTime.now().uptimeNanoseconds+UInt64(max(delay,0)*1e9)
        state.armed=true
        state.condition.signal();state.condition.unlock()
    }
    fileprivate func park() {
        state.condition.lock();state.armed=false;state.condition.signal();state.condition.unlock()
    }
    fileprivate func disarm() {
        state.condition.lock();state.armed=false;state.handler=nil;state.condition.signal();state.condition.unlock()
    }
    private static func loop(_ state:State) {
        state.condition.lock()
        while true {
            if state.next<state.work.count {
                let work=state.work[state.next];state.next+=1
                if state.next==state.work.count {state.work.removeAll(keepingCapacity:true);state.next=0}
                state.condition.unlock()
                autoreleasepool {work()}
                state.condition.lock()
                continue
            }
            if state.exit {break}
            if state.armed,let handler=state.handler {
                let now=DispatchTime.now().uptimeNanoseconds
                if now>=state.due {
                    let missed=(now-state.due)/state.interval
                    state.due+=(missed+1)*state.interval
                    state.condition.unlock()
                    autoreleasepool {handler()}
                    state.condition.lock()
                    continue
                }
                _=state.condition.wait(until:Date(timeIntervalSinceNow:Double(state.due-now)/1e9))
            } else {
                state.condition.wait()
            }
        }
        state.condition.unlock()
    }
}
final class EmulationSession: @unchecked Sendable {
    private let queue=EmulationLane(label:"wayfinder.sameboy",dedicated:UserDefaults.standard.object(forKey:"nw.retro.emulationThread") as? Bool ?? true)
    private let audioQueue=DispatchQueue(label:"wayfinder.audio",qos:.userInitiated)
    private let storage:NativeCoreStorage
    private let saves:URL
    private var timer:LaneTimer?
    private var scheduledRate=0.0
    private var pauses:Set<String>=[]
    private var inputs:[String:UInt16]=[:]
    private var analogOwner:String?
    private var stickInputs:[String:(CGPoint,CGPoint)]=[:]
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
    private var everyPicture=false
    private var shownImage:UIImage?
    private let engine=AVAudioEngine()
    private var audioNode:AVAudioSourceNode?
#if NW_EMUJI_RETRO
    let discs:[URL]
    private var disc=1
    private var pendingDisc:(number:Int,closeAt:UInt64)?
    private var deck:NWComputerDeck?
    private var optionsObserver:NSObjectProtocol?
    private let identity:String
    private let system:GameSystem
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
        storage=try NativeCoreStorage(rom:rom,saves:saves,system:system)
#if NW_EMUJI_RETRO
        discs = system == .ps1 ? NWPS1Set.layouts(rom) : system.isComputer ? NWComputerSet.disks(rom) : []
        self.system=system
        identity=rom.deletingPathExtension().lastPathComponent
        if system.isComputer {
            deck=NWComputerDeck(NWComputerControls(system:system,options:.current(system,game:identity)))
            optionsObserver=NotificationCenter.default.addObserver(forName:NWComputerOptions.changed,object:nil,queue:nil) { [weak self] _ in self?.optionsChanged() }
        }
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
    private let meter=LaneMeter()
    deinit {
        timer?.cancel();engine.stop()
#if NW_EMUJI_RETRO
        if let optionsObserver {NotificationCenter.default.removeObserver(optionsObserver)}
#endif
    }
    func start() {
        startAudio()
        queue.async { [weak self] in
            guard let self,!self.stopped,self.timer==nil else{return}
            let timer=self.queue.makeTimer { [weak self] in self?.tick() }
            self.scheduledRate=NWGBFrameRate(self.storage.pointer)
            self.meter.publish(NWGBFrameCount(self.storage.pointer),self.scheduledRate)
            self.timer=timer;self.schedule();timer.resume()
            NWGBAudioMute(self.storage.pointer,!self.pauses.isEmpty || self.framesPerTick>1)
            if !self.pauses.isEmpty {self.audioQueue.async{[weak self] in self?.engine.pause()}}
        }
    }
    private func schedule(after delay:Double=0) {
        guard let timer else{return}
        if pauses.isEmpty {timer.run(after:delay,every:1/scheduledRate)}
        else {timer.park()}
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
            let now=DispatchTime.now().uptimeNanoseconds
#if NW_EMUJI_RETRO
            if deck != nil {
                let last=done+1==framesPerTick || now>late
                computerStep()
                NWGBFrameDraw(storage.pointer,last)
                if last {break} else {continue}
            }
#endif
            if done>0,now>late {break}
            if keyFrames>0 {keyFrames-=1}
            else if let key=typedKey {NWGBKeyboard(storage.pointer,key,false);typedKey=nil;keyFrames=3}
            else if !typedKeys.isEmpty {let key=typedKeys.removeFirst();typedKey=key;NWGBKeyboard(storage.pointer,key,true);keyFrames=8}
            NWGBFrame(storage.pointer)
        }
#if NW_EMUJI_RETRO
        if let pending=pendingDisc,NWGBFrameCount(storage.pointer)>=pending.closeAt {closeTray()}
#endif
        let currentRate=NWGBFrameRate(storage.pointer)
        meter.publish(NWGBFrameCount(storage.pointer),currentRate)
        if currentRate>40 && currentRate<100 && abs(currentRate-scheduledRate)>0.1 {
            scheduledRate=currentRate;schedule(after:1/currentRate)
        }
        let changed=pictureChanged()
        if changed && (repeats==0 || !everyPicture || shownImage==nil) {shownImage=image(shownPixels)}
        if changed || everyPicture,let frame=shownImage {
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
        inputs.removeAll();analogOwner=nil;analogPosition = .zero;stickInputs.removeAll()
#if NW_EMUJI_RETRO
        if deck != nil {
            deck?.release();NWGBKeyboard(storage.pointer,"",false);NWGBMouse(storage.pointer,0,0,0)
            for port in 0..<2 {NWGBJoystick(storage.pointer,UInt32(port),0)}
        }
#endif
    }
#if NW_EMUJI_RETRO
    private func computerStep() {
        guard let step=deck?.step() else {return}
        for port in 0..<2 {NWGBJoystick(storage.pointer,UInt32(port),step.joystick[port])}
        for key in step.up {NWGBKeyboard(storage.pointer,key,false)}
        for key in step.down {NWGBKeyboard(storage.pointer,key,true)}
        if NWComputers.hasMouse(system) {NWGBMouse(storage.pointer,Int32(step.dx),Int32(step.dy),step.buttons)}
    }
    private func optionsChanged() {
        queue.async { [weak self] in
            guard let self,!self.stopped else {return}
            self.deck?.use(NWComputerControls(system:self.system,options:.current(self.system,game:self.identity)))
        }
    }
    private func input(_ change:@escaping @Sendable (inout NWComputerDeck)->Void) {
        queue.async { [weak self] in
            guard let self,!self.stopped,self.pauses.isEmpty,self.deck != nil else {return}
            change(&self.deck!)
        }
    }
    func setKeys(_ keys:Set<String>,source:String) {input {$0.keys(keys,source:source)}}
    func moveMouse(_ x:Double,_ y:Double) {input {$0.move(x,y)}}
    func driftMouse(_ x:Double,_ y:Double) {input {$0.drift(x,y)}}
    func clickMouse(_ buttons:UInt32,source:String) {input {$0.click(buttons,source:source)}}
    func resetComputer(cold:Bool) {
        queue.async { [weak self] in
            guard let self,!self.stopped,self.deck != nil else {return}
            self.clearInputState();NWGBReset(self.storage.pointer,cold)
        }
    }
    var busy:Bool {queue.sync{!stopped && NWGBBusy(storage.pointer)}}
    var pictureAspect:Double? {
        guard system.isComputer else {return nil}
        return queue.sync{NWGBAspect(storage.pointer)}
    }
#endif
    func releaseInputs(){
        queue.async{[weak self] in guard let self,!self.stopped else{return};self.clearInputState();self.typedKeys=[];self.typedKey=nil;NWGBKeyboard(self.storage.pointer,"",false);NWGBKeys(self.storage.pointer,0);NWGBTouch(self.storage.pointer,0,0,false)}
    }
    func typeKeys(_ keys:[String]) {queue.async{[weak self] in guard let self,!self.stopped else{return};self.typedKeys=Array(keys.prefix(256))}}
    func touch(_ x:Float,_ y:Float,down:Bool){queue.async{[weak self] in guard let self,!self.stopped else{return};NWGBTouch(self.storage.pointer,x,y,down && self.pauses.isEmpty)}}
    func ndsLayout(horizontal:Bool,swapped:Bool){queue.async{[weak self] in guard let self,!self.stopped else{return};NWGBTouch(self.storage.pointer,0,0,false);NWGBNDSLayout(self.storage.pointer,horizontal,swapped)}}
    func keyboard(_ key:String,down:Bool){queue.async{[weak self] in guard let self,!self.stopped else{return};NWGBKeyboard(self.storage.pointer,key,down && self.pauses.isEmpty)}}
    func sticks(_ left:CGPoint,_ right:CGPoint,source:String) {
        queue.async { [weak self] in
            guard let self,!self.stopped,self.pauses.isEmpty else{return}
            self.stickInputs[source]=left == .zero && right == .zero ? nil:(left,right)
            func strongest(_ side:(CGPoint,CGPoint)->CGPoint)->CGPoint {
                self.stickInputs.values.map{side($0.0,$0.1)}.max{hypot($0.x,$0.y)<hypot($1.x,$1.y)} ?? .zero
            }
            func axis(_ value:CGFloat)->Int16 { value.isFinite ? Int16(min(1,max(-1,value))*32767):0 }
            let l=strongest{first,_ in first},r=strongest{_,second in second}
            NWGBSticks(self.storage.pointer,axis(l.x),axis(l.y),axis(r.x),axis(r.y))
        }
    }
    var analogMode:Bool {NWGBAnalogMode(storage.pointer)}
    func setAnalogMode(_ on:Bool,_ done:(@Sendable @MainActor () -> Void)?=nil) {
        queue.async { [weak self] in
            guard let self,!self.stopped else{return}
            _=NWGBSetAnalogMode(self.storage.pointer,on)
            if let done {DispatchQueue.main.async{MainActor.assumeIsolated{done()}}}
        }
    }
    func keys(_ mask:UInt16,source:String,analog:CGPoint?=nil) {
        queue.async { [weak self] in
            guard let self,!self.stopped,self.pauses.isEmpty else{return}
            self.inputs[source]=mask
#if NW_EMUJI_RETRO
            if self.deck != nil {self.deck?.pad(mask,source:source);return}
#endif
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
    func resolution(_ scale:Int) {queue.async{NWGBSetResolution(UInt32(max(1,scale)))}}
    func handEveryPicture(_ on:Bool) {queue.async{[weak self] in self?.everyPicture=on}}
    func setSpeedMultiplier(_ multiplier:Int) {
        queue.async { [weak self] in
            guard let self,!self.stopped else{return}
            self.framesPerTick=min(10,max(1,multiplier))
            NWGBAudioMute(self.storage.pointer,!self.pauses.isEmpty || self.framesPerTick>1)
        }
    }
    var nominalRate:Double {meter.latest.rate}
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
                    context.cgContext.interpolationQuality = image.size.width>480 ? .high : .none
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
            if self.system.isComputer {
                if NWGBInsert(self.storage.pointer,0,self.discs[number-1].path)==0 {self.disc=number}
                else {self.report(LibraryFailure("Il disco scelto non è leggibile: è rimasto quello di prima."))}
                return
            }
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
        if system.isComputer {
            if number != disc {guard NWGBInsert(storage.pointer,0,discs[number-1].path)==0 else{return false}}
            disc=number
            return true
        }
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
        } catch {report(LibraryFailure(NSLocalizedString("Audio non disponibile: ",comment:"")+error.localizedDescription))}
    }
    func advanceForTesting(_ frames:Int)->UIImage? {queue.sync{if !stopped && pauses.isEmpty{for _ in 0..<frames{NWGBFrame(storage.pointer)};meter.publish(NWGBFrameCount(storage.pointer),NWGBFrameRate(storage.pointer))};return image()}}
    var frameCount:UInt64 {meter.latest.frames}
}
typealias SameBoySession=EmulationSession
