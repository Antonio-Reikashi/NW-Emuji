// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#if NW_EXPERIMENTAL_ENGINE_SLICES
import SwiftUI
import UIKit
import GameController
import QuartzCore
import Metal
import CryptoKit
import MachO
import Darwin

struct NW3DSPlayer:UIViewControllerRepresentable {
    let game:NWAdditionalGame
    let closed:()->Void
    func makeUIViewController(context:Context)->NW3DSGameController{NW3DSGameController(game:game,closed:closed)}
    func updateUIViewController(_ controller:NW3DSGameController,context:Context){}
    static func dismantleUIViewController(_ controller:NW3DSGameController,coordinator:Void){controller.teardown()}
}
final class NW3DSMetalSurface:UIView {
    override class var layerClass:AnyClass{CAMetalLayer.self}
    var metal:CAMetalLayer{layer as! CAMetalLayer}
    override init(frame:CGRect){super.init(frame:frame);metal.device=MTLCreateSystemDefaultDevice();metal.pixelFormat = .bgra8Unorm;metal.framebufferOnly=false;metal.isOpaque=true;isUserInteractionEnabled=false;backgroundColor = .black}
    required init?(coder:NSCoder){fatalError()}
}
final class NW3DSScrollStage:UIScrollView {
    override func touchesShouldCancel(in view:UIView)->Bool{false}
}
struct NW3DSLayout {
    let viewport:CGRect
    let touch:CGRect
    let upper:CGRect
    let scrollFrame:CGRect
    let contentSize:CGSize
    let sideBySide:Bool
    let swapped:Bool
    var large:Int=20
    static func split(_ viewport:CGRect,swapped:Bool,large:Int=20)->(upper:CGRect,lower:CGRect){
        let p=Float(max(20,large))/20
        let lowerW=CGFloat(Int(320/p)),lowerH=CGFloat(Int(240/p)),totalW=400+lowerW
        let sx=viewport.width/totalW,sy=viewport.height/240
        let upperX:CGFloat=swapped ? lowerW:0,lowerX:CGFloat=swapped ? 0:400
        return (CGRect(x:viewport.minX+upperX*sx,y:viewport.minY,width:400*sx,height:viewport.height),
                CGRect(x:viewport.minX+lowerX*sx,y:viewport.minY+(240-lowerH)*sy,width:lowerW*sx,height:lowerH*sy))
    }
    init(size:CGSize,insets:UIEdgeInsets,physical:Bool,touchReserve:CGFloat=228,swapped wantsSwap:Bool=false){
        sideBySide=size.width>size.height;swapped=sideBySide && wantsSwap
        let aspect:CGFloat=sideBySide ? 3:5/6
        let available:CGRect
        if sideBySide {
            scrollFrame=CGRect(origin:.zero,size:size);contentSize=size
            let left=insets.left+(physical ? 128:170),right=insets.right+(physical ? 64:170)
            available=CGRect(x:left,y:insets.top+8,width:max(80,size.width-left-right),height:max(80,size.height-insets.top-insets.bottom-16))
        }else{
            let width=max(80,size.width-insets.left-insets.right),top=insets.top+52
            scrollFrame=CGRect(x:insets.left,y:top,width:width,height:max(1,size.height-top-insets.bottom))
            let screenHeight=width*6/5
            contentSize=CGSize(width:width,height:max(scrollFrame.height,screenHeight+(physical ? 0:10+touchReserve)))
            available=CGRect(x:0,y:0,width:width,height:screenHeight)
        }
        let width=min(available.width,available.height*aspect),height=width/aspect
        viewport=CGRect(x:available.midX-width/2,y:sideBySide ? available.midY-height/2:available.minY,width:width,height:height)
        let split=Self.split(viewport,swapped:swapped)
        touch=sideBySide ? split.lower : CGRect(x:viewport.minX+viewport.width*40/400,y:viewport.midY,width:viewport.width*320/400,height:viewport.height/2)
        upper=sideBySide ? split.upper : CGRect(x:viewport.minX,y:viewport.minY,width:viewport.width,height:viewport.height/2)
    }
}
#if NW_SHELL_CONTROLLERS
extension NW3DSLayout {
    init(shellViewport viewport:CGRect,size:CGSize,sideBySide:Bool,swapped wantsSwap:Bool=false,large:Int=20){
        self.viewport=viewport;self.sideBySide=sideBySide;swapped=sideBySide && wantsSwap;self.large=sideBySide ? large:20
        scrollFrame=CGRect(origin:.zero,size:size);contentSize=size
        let split=ShellSessionLayout.n3dsScreens(viewport,twentieths:self.large,swapped:swapped)
        touch=sideBySide ? split.lower : CGRect(x:viewport.minX+viewport.width*40/400,y:viewport.midY,width:viewport.width*320/400,height:viewport.height/2)
        upper=sideBySide ? split.upper : CGRect(x:viewport.minX,y:viewport.minY,width:viewport.width,height:viewport.height/2)
    }
}
#endif
struct NW3DSChromeLayout {
    let dock,back,pause,counter,study,status:CGRect
    init(size:CGSize,insets safe:UIEdgeInsets,physical:Bool){
        let portrait=size.height>size.width
        let top=safe.top+4
        dock=CGRect(x:safe.left+4,y:top,width:portrait ? size.width-safe.left-safe.right-8:physical ? 116:164,height:!portrait && physical ? 92:44)
        back=CGRect(x:safe.left+6,y:top,width:44,height:44)
        pause=CGRect(x:safe.left+54,y:top,width:44,height:44)
        counter=CGRect(x:safe.left+(!portrait && physical ? 12:104),y:top+(!portrait && physical ? 49:3),width:!portrait && physical ? 96:62,height:38)
        study=CGRect(x:size.width-safe.right-50,y:top,width:44,height:44)
        status=portrait ? CGRect(x:safe.left+174,y:top+2,width:max(1,size.width-safe.left-safe.right-230),height:40):CGRect(x:safe.left+8,y:top+(physical ? 100:50),width:physical ? 108:142,height:38)
    }
}
@MainActor final class NW3DSGameController:NWGameScreenController {
    private let game:NWAdditionalGame,closed:()->Void
    private var session:NW3DSSession?
    private let surface=NW3DSMetalSurface(),screen=UIImageView(),stylus=PlayNDSStylusSurface(),controls=NW3DSControls()
    private let scroll=NW3DSScrollStage(),stage=UIView(),dock=UIView()
    private let back=UIButton(type:.system),pause=UIButton(type:.system),study=UIButton(type:.custom),counter=UILabel(),status=UILabel()
    private var pads:[GCController]=[],observers:[NSObjectProtocol]=[]
    private var physical=false,paused=false,closing=false,studying=false,layoutSide:Bool?,layoutSwap:Bool?,layoutLarge:Int?,startedPortrait=false
    private var restarting=false
    private var dataDirectories:(system:URL,user:URL)?
    private var detectedControllers=0
#if NW_SHELL_CONTROLLERS
    private var shellSession:Shell3DSSession?
    private var chrome:ShellSessionChromeController?
    private var shellFrames=ShellChromeFrames()
    private var externalMirror:UIImageView?
    private let cover=ShellPictureCover()
    private weak var externalContainer:ShellExternalContainer?
    private var thermalScale:Int?
    private var stateNote:ShellStateNote?
    private let soundAtStart=UserDefaults.standard.string(forKey:NW3DSSettings.optionPrefix+"citra_audio_emulation") ?? "hle"
#endif
    private var latestGameFPS:Double?,latestSpeed:Double?,batteryPercent:Int?,batteryState=UIDevice.BatteryState.unknown
    private var priorBatteryMonitoring=false,batteryMonitoringConfigured=false,renderedCounterKey=""
    private var forceTouchForTesting:Bool{
#if targetEnvironment(simulator)
        ProcessInfo.processInfo.arguments.contains("--nw-3ds-force-touch")
#else
        false
#endif
    }
    private var benchmarkStart:TimeInterval?,benchmarkDuration:TimeInterval=0,benchmarkFinished=false
    private var benchmarkStartVI:UInt64?,benchmarkEndVI:UInt64?,benchmarkAutoA=false
    private var samples:[[String:Any]]=[]
    private var runID=UUID().uuidString,benchmarkLabel="unlabeled"
    private let runStartedAt=Date().timeIntervalSince1970
    private var appBinarySHA256="",engineBinarySHA256="",identityError:String?
    private var binaryIdentityReady=false
    private var binaryMetadata:[String:String]=[:]
    private enum RequestedRenderer:String{case automatic="auto",software,vulkan}
    private var requestedRenderer=RequestedRenderer.automatic,effectiveRenderer="pending",rendererSelectionSource="preference"
    private var rendererSelectionError:String?
    private var resolutionScale=1
    private var inputPlanName:String?,inputPlanSHA256="",inputPlanLabel="",inputPlanError:String?
    private var inputPlanEvents:[[String:NSNumber]]=[],inputPlanStopVI:UInt64=0
    private var benchmarkUserDataIsolated=false,systemDirectoryPath="",userDirectoryPath=""
    private var benchmarkArtifacts:[String:Any]=[:],cacheSeedID:String?,backgroundTask=UIBackgroundTaskIdentifier.invalid
    private struct PlanState:Decodable {
        let mask:UInt16
        let circleX:Double,circleY:Double,cstickX:Double,cstickY:Double
        var axes:[Double]{[circleX,circleY,cstickX,cstickY]}
        var neutral:Bool{mask==0 && axes.allSatisfy{$0==0}}
        func event(vi:UInt64)->[String:NSNumber]{["vi":NSNumber(value:vi),"mask":NSNumber(value:mask),"circleX":NSNumber(value:circleX),"circleY":NSNumber(value:circleY),"cstickX":NSNumber(value:cstickX),"cstickY":NSNumber(value:cstickY)]}
    }
    private struct PlanEvent:Decodable {
        let vi:UInt64
        let mask:UInt16
        let circleX:Double,circleY:Double,cstickX:Double,cstickY:Double
        var state:PlanState{PlanState(mask:mask,circleX:circleX,circleY:circleY,cstickX:cstickX,cstickY:cstickY)}
    }
    private struct InputPlan:Decodable {
        let schema:Int
        let label:String?
        let events:[PlanEvent]
        let initialInput:PlanState?
        let holdLastStateUntilNextEvent:Bool?
        let stopAtVI:UInt64?
    }
    private struct BinaryIdentity:Sendable{let app:String;let engine:String;let error:String?}
    init(game:NWAdditionalGame,closed:@escaping()->Void){self.game=game;self.closed=closed;super.init(nibName:nil,bundle:nil);modalPresentationStyle = .fullScreen}
    required init?(coder:NSCoder){fatalError()}
    override var supportedInterfaceOrientations:UIInterfaceOrientationMask{.allButUpsideDown}
    override func viewDidLoad(){
        super.viewDidLoad();view.backgroundColor = .black
#if NW_SHELL_CONTROLLERS
        ShellSessionLayout.n3dsLargeScreenSupported=NW3DSSession.largeScreenAvailable()
        ShellSessionLayout.n3dsLargeScreenMaximum=Int(NW3DSSession.largeScreenMaximum())
        ShellSessionLayout.n3dsSwapSupported=NW3DSSession.layoutSwapAvailable()
#endif
        scroll.delaysContentTouches=false;scroll.canCancelContentTouches=false;scroll.contentInsetAdjustmentBehavior = .never;scroll.showsVerticalScrollIndicator=false;scroll.showsHorizontalScrollIndicator=false
        view.addSubview(scroll);scroll.addSubview(stage)
        dock.backgroundColor=UIColor(red:0.12,green:0.105,blue:0.18,alpha:0.96);dock.layer.cornerRadius=20;dock.layer.borderWidth=0.7;dock.layer.borderColor=UIColor(red:0.8,green:0.73,blue:0.97,alpha:0.24).cgColor;view.addSubview(dock)
        surface.accessibilityIdentifier="nw.3ds.metal";stage.addSubview(surface)
        screen.contentMode = .scaleAspectFit;screen.layer.magnificationFilter = .nearest;screen.accessibilityIdentifier="nw.3ds.viewport";stage.addSubview(screen)
#if NW_SHELL_CONTROLLERS
        stage.addSubview(cover)
#endif
        stylus.accessibilityLabel="Touch screen Nintendo 3DS";stage.addSubview(stylus)
        stylus.changed={[weak self] x,y,down in
            guard let self else{return};let layout=self.makeLayout()
            let px=layout.touch.minX+CGFloat(x)*layout.touch.width,py=layout.touch.minY+CGFloat(y)*layout.touch.height
            self.session?.setTouchX((px-layout.viewport.minX)/max(1,layout.viewport.width),y:(py-layout.viewport.minY)/max(1,layout.viewport.height),down:down)
        }
        controls.input={[weak self] mask,x,y,cx,cy,source in self?.session?.setInputMask(mask,circleX:x,circleY:y,cstickX:cx,cstickY:cy,source:source)}
        stage.addSubview(controls)
        back.setImage(UIImage(systemName:"ellipsis"),for:.normal);back.accessibilityLabel=L("Menu partita 3DS");back.accessibilityIdentifier="nw.3ds.menu"
        back.menu=UIMenu(children:[UIAction(title:L("Grafica 3DS"),image:UIImage(systemName:"display")){[weak self] _ in self?.configureGraphics()},UIAction(title:L("Controller"),image:UIImage(systemName:"gamecontroller")){[weak self] _ in self?.configureController()},UIAction(title:L("Torna alla libreria"),image:UIImage(systemName:"chevron.backward")){[weak self] _ in self?.closeGame()}]);back.showsMenuAsPrimaryAction=true
        pause.setImage(UIImage(systemName:"pause"),for:.normal);pause.accessibilityLabel=L("Pausa");pause.accessibilityIdentifier="nw.3ds.pause";pause.addTarget(self,action:#selector(togglePause),for:.touchUpInside)
        study.setImage(UIImage(named:"WayfinderCompass"),for:.normal);study.imageView?.contentMode = .scaleAspectFit;study.accessibilityLabel=L("Studia con Nihon-go Wayfinder");study.accessibilityIdentifier="nw.3ds.study";study.addTarget(self,action:#selector(openStudy),for:.touchUpInside)
        for button in [back,pause,study]{button.tintColor=UIColor(red:0.9,green:0.85,blue:1,alpha:1);button.backgroundColor=UIColor(red:0.65,green:0.53,blue:0.88,alpha:0.10);button.layer.cornerRadius=15;button.setPreferredSymbolConfiguration(UIImage.SymbolConfiguration(pointSize:18,weight:.medium),forImageIn:.normal);view.addSubview(button)}
        counter.font=UIFont(name:"Georgia",size:12);counter.textColor=UIColor(red:0.87,green:0.94,blue:0.92,alpha:1);counter.numberOfLines=2;counter.text="— FPS\n— %";counter.accessibilityIdentifier="nw.3ds.metrics";view.addSubview(counter)
        status.font = .systemFont(ofSize:15);status.textColor = .white;status.numberOfLines=0;status.textAlignment = .center;status.isHidden=true;view.addSubview(status)
        for name in [Notification.Name.GCControllerDidConnect,.GCControllerDidDisconnect,.GCKeyboardDidConnect,.GCKeyboardDidDisconnect,.playHardwareMappingChanged,Notification.Name("NWPhysicalPadsChanged")]{observers.append(NotificationCenter.default.addObserver(forName:name,object:nil,queue:.main){[weak self] _ in Task{@MainActor in self?.connectControllers()}})}
        priorBatteryMonitoring=UIDevice.current.isBatteryMonitoringEnabled;UIDevice.current.isBatteryMonitoringEnabled=true;batteryMonitoringConfigured=true
        for name in [UIDevice.batteryLevelDidChangeNotification,UIDevice.batteryStateDidChangeNotification]{observers.append(NotificationCenter.default.addObserver(forName:name,object:nil,queue:.main){[weak self] _ in Task{@MainActor in self?.readBattery()}})}
        readBattery()
        observers.append(NotificationCenter.default.addObserver(forName:UIApplication.willResignActiveNotification,object:nil,queue:.main){[weak self] _ in Task{@MainActor in self?.checkpointInBackground()}})
        observers.append(NotificationCenter.default.addObserver(forName:UIApplication.didBecomeActiveNotification,object:nil,queue:.main){[weak self] _ in Task{@MainActor in self?.session?.setPaused(false,reason:"background")}})
        readBenchmarkArguments()
        let directories:(system:URL,user:URL)
        do{directories=try prepareDataDirectories();try loadInputPlanIfRequested()}
        catch{inputPlanError=error.localizedDescription;readBinaryMetadata();writeReport(state:"failed",error:error.localizedDescription,resetBenchmark:true);status.isHidden=false;status.text=error.localizedDescription;showError(error.localizedDescription);return}
        if !benchmarkUserDataIsolated{ShellCompress.recoverStates(of:[game.url],library:NWAdditionalLibrary.games().filter{$0.system == .n3ds}.map(\.url))}
        dataDirectories=directories
        let session=openSession(directories)
        if !inputPlanEvents.isEmpty,let error=session.configureBenchmarkInputPlan(inputPlanEvents,stopAtVI:inputPlanStopVI){inputPlanError=error}
        readBinaryMetadata();writeReport(state:"preparing-identity",resetBenchmark:true)
        NotificationCenter.default.post(name:Notification.Name("NWCollectionVisibilityChanged"),object:NSNumber(value:true));UserDefaults.standard.set(game.title,forKey:"nw.open.current-game")
#if NW_SHELL_CONTROLLERS
        view.backgroundColor=UIColor(ShellTheme.stage);scroll.backgroundColor = .clear
        installShellChrome()
#endif
        connectControllers()
#if NW_SHELL_CONTROLLERS
        chrome?.playBootIntro(under: controls) { [weak self] in
            guard let self, !self.closing else { return }
            self.prepareBinaryIdentityAndStart()
        }
#else
        prepareBinaryIdentityAndStart()
#endif
    }
    private func openSession(_ directories:(system:URL,user:URL))->NW3DSSession{
        let session=NW3DSSession(gameURL:game.url,systemDirectory:directories.system,saveDirectory:directories.user);self.session=session
        session.initialResolutionScale=UInt32(resolutionScale)
        session.requiresIsolatedStorage=benchmarkArmed
        session.benchmarkTracingEnabled=benchmarkArmed
        session.frameHandler={[weak self] frame in guard let self,!self.closing else{return};if let frame{self.screen.image=frame
#if NW_SHELL_CONTROLLERS
            self.externalMirror?.image=frame
#endif
            };self.status.isHidden=true}
        session.metricsHandler={[weak self] metrics in self?.receiveMetrics(metrics)}
        session.failureHandler={[weak self] message in guard let self,!self.closing else{return};self.session?.setPaused(true,reason:"failure");self.collectBenchmarkArtifacts(publish:false){self.writeReport(state:"failed",error:message);self.showError(message)}}
        if let start=benchmarkStartVI,let end=benchmarkEndVI{session.setBenchmarkStartVI(start,endVI:end)};session.setBenchmarkAutoA(benchmarkAutoA)
        return session
    }
    private func prepareBinaryIdentityAndStart(){
        let executable=Bundle.main.executableURL
        var engine:URL?
        for index in 0..<_dyld_image_count(){
            guard let name=_dyld_get_image_name(index) else{continue}
            let path=String(cString:name)
            if path.hasSuffix("/NW3DSEngine.framework/NW3DSEngine"){engine=URL(fileURLWithPath:path);break}
        }
        if let engine{binaryMetadata["engineImagePath"]=engine.path}
        if let executable{binaryMetadata["appImagePath"]=executable.path}
        let appURL=executable,engineURL=engine
        Task{[weak self] in
            let identity=await Task.detached(priority:.utility){Self.hashInstalledBinaries(app:appURL,engine:engineURL)}.value
            guard let self,!self.closing else{return}
            self.appBinarySHA256=identity.app;self.engineBinarySHA256=identity.engine;self.identityError=identity.error
            self.binaryIdentityReady=identity.app.count==64 && identity.engine.count==64
            if let invalid=self.rendererSelectionError ?? self.inputPlanError{self.effectiveRenderer="unavailable";self.status.isHidden=false;self.status.text=invalid;self.writeReport(state:"failed",error:invalid);self.showError(invalid);return}
            self.writeReport(state:"opening")
            self.session?.requiresMetal=self.requestedRenderer == .vulkan
            let layer=self.requestedRenderer == .software ? nil:self.surface.metal
            do{
                if let seedID=self.cacheSeedID{
                    guard self.benchmarkArmed else{throw NSError(domain:"NW3DSCacheSeed",code:1,userInfo:[NSLocalizedDescriptionKey:"La cache di prova richiede una misurazione esplicita."])}
                    let seed=try NW3DSCacheSeeds.install(seedID:seedID,gameFilename:self.game.filename,engineSHA:self.engineBinarySHA256,documentsURL:self.reportFolder,destinationUserURL:URL(fileURLWithPath:self.userDirectoryPath,isDirectory:true))
                    self.benchmarkArtifacts.merge(seed,uniquingKeysWith:{$1});self.benchmarkArtifacts["cacheSeedManifestSHA256"]=seed["shaderCacheSeedManifestSHA256"]
                }
                let progress=Timer.scheduledTimer(withTimeInterval:0.1,repeats:true){[weak self] _ in
                    MainActor.assumeIsolated{
                        guard let self,!self.closing else{return}
                        let state=NW3DSSession.prepareProgress()
                        guard let total=state["total"]?.intValue,total>0,let done=state["prepared"]?.intValue,state["preparing"]?.boolValue==true else{return}
#if !NW_SHELL_CONTROLLERS
                        self.status.isHidden=false;self.status.text=String(format:NSLocalizedString("Preparazione della grafica %lld/%lld",comment:"3DS boot: recorded shaders compiled so far / total"),Int64(done),Int64(total))
#else
                        _=(done,total)
#endif
                    }
                }
                defer{progress.invalidate()}
                self.applyOutputFilter()
#if NW_SHELL_CONTROLLERS
                self.cover.watch(ready:{[weak self] in (self?.session?.presentedFrames ?? 0)>0},holding:{[weak self] in
                    guard let session=self?.shellSession else{return true}
                    return session.pauseMenuVisible || session.editingPad || session.graphicsPreparation() != nil
                })
#endif
                try await self.session?.start(metalLayer:layer)
                guard !self.closing else{return}
                let metal=self.session?.usingMetal == true;self.effectiveRenderer=metal ? "vulkan":"software";self.screen.isHidden=metal;self.surface.isHidden = !metal;self.layoutSide=nil;self.view.setNeedsLayout();self.writeReport(state:"running")
#if targetEnvironment(simulator)
                self.runTapTestIfRequested()
#endif
            }catch{
                guard !self.closing else{return}
                self.effectiveRenderer="unavailable";self.status.isHidden=false;self.status.text=error.localizedDescription;self.writeReport(state:"failed",error:error.localizedDescription);self.showError(error.localizedDescription)
            }
        }
    }
    nonisolated private static func hashInstalledBinaries(app:URL?,engine:URL?)->BinaryIdentity{
        func digest(_ url:URL?)throws->String{
            guard let url else{throw NSError(domain:"NW3DSIdentity",code:1,userInfo:[NSLocalizedDescriptionKey:"Executable image path unavailable"])}
            let file=try FileHandle(forReadingFrom:url);defer{try? file.close()}
            var sha=SHA256()
            while let bytes=try file.read(upToCount:1024*1024),!bytes.isEmpty{sha.update(data:bytes)}
            return sha.finalize().map{String(format:"%02x",$0)}.joined()
        }
        var appHash="",engineHash="",issues:[String]=[]
        do{appHash=try digest(app)}catch{issues.append("App: "+error.localizedDescription)}
        do{engineHash=try digest(engine)}catch{issues.append("Engine: "+error.localizedDescription)}
        return BinaryIdentity(app:appHash,engine:engineHash,error:issues.isEmpty ? nil:issues.joined(separator:"; "))
    }
    private func readBinaryMetadata(){
        for(key,info) in [("appVersion","CFBundleShortVersionString"),("appBuild","CFBundleVersion"),("appBundleID","CFBundleIdentifier"),("hostEngineProfile","NWEngineProfile")]{
            if let value=Bundle.main.object(forInfoDictionaryKey:info) as? String{binaryMetadata[key]=value}
        }
        if let url=Bundle.main.url(forResource:"catalog",withExtension:"json"),let data=try? Data(contentsOf:url),let root=(try? JSONSerialization.jsonObject(with:data)) as? [String:Any],let engines=root["engines"] as? [[String:Any]],let azahar=engines.first(where:{$0["id"] as? String=="azahar"}){
            if let revision=azahar["revision"] as? String{binaryMetadata["engineSourceRevision"]=revision}
            if let source=azahar["source"] as? String{binaryMetadata["engineSourceURL"]=source}
        }
        if let folder=Bundle.main.privateFrameworksURL?.appendingPathComponent("NW3DSEngine.framework"),let framework=Bundle(url:folder){
            for(key,info) in [("engineBundleVersion","CFBundleShortVersionString"),("engineBundleBuild","CFBundleVersion"),("engineBundleID","CFBundleIdentifier")]{if let value=framework.object(forInfoDictionaryKey:info) as? String{binaryMetadata[key]=value}}
        }
    }
    private func makeLayout()->NW3DSLayout{
#if NW_SHELL_CONTROLLERS
        let size=view.bounds.size,sideBySide=size.width>size.height
        let frames=ShellSessionLayout.frames(size:size,safe:view.safeAreaInsets,aspect:sideBySide ? 3:5/6,physical:physical && shellSession?.editingPad != true,tallPicture:true,padHidden:padHiddenByUser,controller:physical && shellSession?.editingPad != true)
        return NW3DSLayout(shellViewport:frames.picture,size:size,sideBySide:sideBySide,swapped:Self.wantsSwap,large:frames.n3dsLarge)
#else
        NW3DSLayout(size:view.bounds.size,insets:view.safeAreaInsets,physical:physical,swapped:Self.wantsSwap)
#endif
    }
#if NW_SHELL_CONTROLLERS
    private var padHiddenByUser:Bool{!physical && (shellSession.map{!$0.padVisible && !$0.editingPad} ?? false)}
#endif
    static var wantsSwap:Bool{NW3DSGraphicsPreferences.topScreenRight && NW3DSSession.layoutSwapAvailable()}
    override var preferredInterfaceOrientationForPresentation:UIInterfaceOrientation{.portrait}
    override func viewDidAppear(_ animated:Bool){
        super.viewDidAppear(animated)
        if !startedPortrait{startedPortrait=true;view.window?.windowScene?.requestGeometryUpdate(.iOS(interfaceOrientations:simulatorStartOrientation ?? .portrait)){@Sendable _ in}}
    }
    private var simulatorStartOrientation:UIInterfaceOrientationMask?{
#if targetEnvironment(simulator)
        let args=ProcessInfo.processInfo.arguments
        return args.contains("--nw-landscape-left") ? .landscapeLeft:args.contains("--nw-landscape") ? .landscapeRight:nil
#else
        nil
#endif
    }
#if targetEnvironment(simulator)
    private func runTapTestIfRequested(){
        let args=ProcessInfo.processInfo.arguments
        guard let index=args.firstIndex(of:"--nw-3ds-tap-test"),index+1<args.count,let delay=Double(args[index+1]) else{return}
        let points:[(Double,Double)]=[(0.05,0.05),(0.5,0.5),(0.95,0.92),(0.25,0.75),(0.8,0.2),(0.02,0.98)]
        Task{@MainActor [weak self] in
            try? await Task.sleep(for:.seconds(max(1,delay)))
            var rows:[[String:Any]]=[]
            for (u,v) in points{
                guard let self,!self.closing,let session=self.session else{return}
                let layout=self.makeLayout()
                let inStage=CGPoint(x:layout.touch.minX+CGFloat(u)*layout.touch.width,y:layout.touch.minY+CGFloat(v)*layout.touch.height)
                let inView=self.stage.convert(inStage,to:self.view)
                let hit=self.view.hitTest(inView,with:nil)
                let local=self.stylus.convert(inView,from:self.view)
                self.stylus.changed?(Float(local.x/max(1,self.stylus.bounds.width)),Float(local.y/max(1,self.stylus.bounds.height)),self.stylus.bounds.contains(local))
                try? await Task.sleep(for:.milliseconds(350))
                let reading=await withCheckedContinuation{(done:CheckedContinuation<(Bool,UInt32,UInt32),Never>) in session.readTouch{pressed,x,y in done.resume(returning:(pressed,x,y))}}
                rows.append(["unit":[u,v],"viewPoint":[inView.x,inView.y],"hitView":hit.map{String(describing:type(of:$0))} ?? "none","hitIsStylus":hit === self.stylus,
                             "expected":[u*320,v*240],"pressed":reading.0,"actual":[reading.1,reading.2]])
                self.stylus.release()
                try? await Task.sleep(for:.milliseconds(250))
            }
            guard let self else{return}
            let layout=self.makeLayout()
            let report:[String:Any]=["schema":1,"points":rows,"viewport":[layout.viewport.minX,layout.viewport.minY,layout.viewport.width,layout.viewport.height],
                "lowerLCDRect":[layout.touch.minX,layout.touch.minY,layout.touch.width,layout.touch.height],
                "upperLCDRect":[layout.upper.minX,layout.upper.minY,layout.upper.width,layout.upper.height],
                "largeScreenTwentieths":layout.large,"screensSwapped":layout.swapped,"sideBySide":layout.sideBySide,
                "fitScreen":UserDefaults.standard.object(forKey:"nw.3ds.fit-screen") as? Bool ?? true,"canvas":[self.view.bounds.width,self.view.bounds.height]]
            if let data=try? JSONSerialization.data(withJSONObject:report,options:[.prettyPrinted,.sortedKeys]){try? data.write(to:self.reportFolder.appendingPathComponent("NW3DS-TapTest.json"),options:.atomic)}
        }
    }
#endif
    override func viewSafeAreaInsetsDidChange(){super.viewSafeAreaInsetsDidChange();view.setNeedsLayout()}
    override func viewDidLayoutSubviews(){
        super.viewDidLayoutSubviews();let safe=view.safeAreaInsets,size=view.bounds.size,portrait=size.height>size.width
        let layout=makeLayout()
        scroll.frame=layout.scrollFrame;scroll.contentSize=layout.contentSize;stage.frame=CGRect(origin:.zero,size:layout.contentSize)
        let maximumOffset=max(0,layout.contentSize.height-layout.scrollFrame.height)
        if scroll.contentOffset.y>maximumOffset{scroll.setContentOffset(CGPoint(x:0,y:maximumOffset),animated:false)}
        scroll.isScrollEnabled = !layout.sideBySide && layout.contentSize.height>layout.scrollFrame.height+0.5
        scroll.alwaysBounceVertical=false
#if NW_SHELL_CONTROLLERS
        shellFrames=ShellSessionLayout.frames(size:size,safe:safe,aspect:layout.sideBySide ? 3:5/6,physical:physical && shellSession?.editingPad != true,tallPicture:true,padHidden:padHiddenByUser,controller:physical && shellSession?.editingPad != true)
        controls.chrome=[shellFrames.chromeLeft,shellFrames.chromeRight,shellFrames.fastForward,shellFrames.liveBand,shellFrames.fps,shellFrames.battery].filter{!$0.isEmpty};controls.picture=shellFrames.padExclusion;controls.gamePicture=shellFrames.picture
        controls.frame=stage.bounds;controls.safeInsets=safe;controls.isHidden=physical && shellSession?.editingPad != true;controls.setNeedsLayout();controls.layoutIfNeeded()
        if externalContainer == nil || externalMirror != nil {surface.frame=layout.viewport}
        screen.frame=layout.viewport;stylus.frame=layout.touch;cover.frame=layout.viewport
#else
        controls.frame=stage.bounds;controls.safeInsets=portrait ? .zero:safe;controls.isHidden=physical;controls.setNeedsLayout();controls.layoutIfNeeded()
        surface.frame=layout.viewport;screen.frame=layout.viewport;stylus.frame=layout.touch
#endif
        if layoutSide != layout.sideBySide || layoutSwap != layout.swapped || layoutLarge != layout.large{
            layoutSide=layout.sideBySide;layoutSwap=layout.swapped;layoutLarge=layout.large;stylus.release();scroll.setContentOffset(.zero,animated:false)
            session?.setSideBySide(layout.sideBySide,swapped:layout.swapped,largeScreen:UInt32(layout.large))
        }
#if NW_SHELL_CONTROLLERS
        if externalContainer == nil || externalMirror != nil {
            surface.metal.contentsScale=view.window?.windowScene?.screen.scale ?? traitCollection.displayScale
            let pixels=CGSize(width:layout.viewport.width*surface.metal.contentsScale,height:layout.viewport.height*surface.metal.contentsScale)
            surface.metal.drawableSize=pixels;session?.resizeMetalWidth(UInt32(max(1,pixels.width)),height:UInt32(max(1,pixels.height)))
        } else { layoutExternal() }
        for item in [dock,back,pause,study,counter] as [UIView] { item.isHidden=true }
        status.frame=layout.viewport.insetBy(dx:12,dy:layout.viewport.height*0.3);status.font = .systemFont(ofSize:13)
        view.bringSubviewToFront(status)
        if let chrome{chrome.view.frame=view.bounds;chrome.layout(shellFrames, bootPicture: stage.convert(layout.upper, to: view), bootRadius: 0);view.bringSubviewToFront(chrome.view)}
#else
        surface.metal.contentsScale=view.window?.windowScene?.screen.scale ?? traitCollection.displayScale
        let pixels=CGSize(width:layout.viewport.width*surface.metal.contentsScale,height:layout.viewport.height*surface.metal.contentsScale)
        surface.metal.drawableSize=pixels;session?.resizeMetalWidth(UInt32(max(1,pixels.width)),height:UInt32(max(1,pixels.height)))
        let chrome=NW3DSChromeLayout(size:size,insets:safe,physical:physical)
        dock.frame=chrome.dock;back.frame=chrome.back;pause.frame=chrome.pause;counter.frame=chrome.counter;study.frame=chrome.study;status.frame=chrome.status
        status.font=UIFont(name:"Georgia",size:11)
        view.bringSubviewToFront(dock);for button in [back,pause,study]{view.bringSubviewToFront(button)};view.bringSubviewToFront(counter);view.bringSubviewToFront(status)
#endif
    }
    private func connectControllers(){
        for controller in pads{controller.extendedGamepad?.valueChangedHandler=nil};session?.releaseInputs();controls.releaseAll()
#if NW_SHELL_CONTROLLERS
        let detected=GCController.controllers().filter(ShellPhysicalPads.isReal)
#else
        let detected=GCController.controllers().filter{$0.extendedGamepad != nil}
#endif
        detectedControllers=detected.count
        pads=forceTouchForTesting ? []:detected;physical = !pads.isEmpty
#if NW_SHELL_CONTROLLERS
        if ShellPhysicalPads.keyboardHidesPad && !forceTouchForTesting{physical=true}
#endif
        let profile=NW3DSMapping.load(),session=session
        for(index,controller) in pads.enumerated(){
#if NW_SHELL_CONTROLLERS
            let turbo=ShellTurboLine{[weak gamepad=controller.extendedGamepad] in if let gamepad{gamepad.valueChangedHandler?(gamepad,gamepad.buttonA)}},turboKeys=ShellConsole.n3ds.mask(ShellConsole.n3ds.turboKeys)
#endif
            controller.extendedGamepad?.valueChangedHandler={[weak session] pad,_ in
            let pressed=profile.pressed(pad);var mask=NW3DSMapping.actions.reduce(UInt16(0)){value,action in let input=profile.button(for:action);return input != .none && pressed.contains(input) ? value|action.mask:value}
#if NW_SHELL_CONTROLLERS
            mask=turbo.filter(mask,keys:turboKeys)
#endif
            let dead=max(0.1,min(0.8,profile.deadzone));func axis(_ x:Float)->Float{abs(x)<dead ? 0:x}
            session?.setInputMask(mask,circleX:axis(pad.leftThumbstick.xAxis.value),circleY:-axis(pad.leftThumbstick.yAxis.value),cstickX:axis(pad.rightThumbstick.xAxis.value),cstickY:-axis(pad.rightThumbstick.yAxis.value),source:"pad-\(index)")
        }}
        view.setNeedsLayout()
    }
    @objc private func togglePause(){paused.toggle();controls.releaseAll();stylus.release();if benchmarkFinished && !paused{session?.setPaused(false,reason:"benchmark-complete");session?.setPaused(false,reason:"study");status.isHidden=true};session?.setPaused(paused,reason:"user");pause.setImage(UIImage(systemName:paused ? "play":"pause"),for:.normal)}
    private func configureController(){
        guard presentedViewController==nil else{return};controls.releaseAll();stylus.release();session?.setPaused(true,reason:"settings")
        let host=UIHostingController(rootView:NW3DSControllerSettings{[weak self] in self?.controls.reload();self?.connectControllers();self?.session?.setPaused(false,reason:"settings")});present(host,animated:true)
    }
    private func configureGraphics(){
        guard presentedViewController==nil else{return}
        controls.releaseAll();stylus.release();session?.setPaused(true,reason:"graphics-settings")
        let host=UIHostingController(rootView:NW3DSGraphicsSettings{[weak self] in
            guard let self else{return}
            self.resolutionScale=NW3DSGraphicsPreferences.resolutionScale
            self.session?.updateResolutionScale(UInt32(self.resolutionScale))
            self.view.setNeedsLayout()
            self.dismiss(animated:true){[weak self] in self?.session?.setPaused(false,reason:"graphics-settings");self?.writeReport(state:"running")}
        });present(host,animated:true)
    }
    @objc private func openStudy(){
        guard !studying,!closing,presentedViewController==nil,let session else{return};studying=true;controls.releaseAll();stylus.release()
        session.captureForStudy{[weak self] image,error in
            Task{@MainActor in
                guard let self,!self.closing else{return}
                if let image{NWOpenStudyPresent(self,image){[weak self] in self?.studying=false;self?.session?.setPaused(false,reason:"study")}}
                else{self.studying=false;self.session?.setPaused(false,reason:"study");self.showError(error?.localizedDescription ?? L("Nessun fotogramma disponibile."))}
            }
        }
    }
    private func receiveMetrics(_ metrics:[String:Any]){
        guard !closing else{return};let fps=metrics["gameFPS"] as? Double ?? 0,speed=metrics["speed"] as? Double ?? 0
        latestGameFPS=fps;latestSpeed=speed;renderCounter()
        var row=metrics;row["time"]=Date().timeIntervalSince1970
        let event=metrics["benchmarkEvent"] as? String ?? "sample"
        if event=="start"{samples=[];benchmarkStart=metrics["hostUptime"] as? Double}
        if !paused && !studying && !benchmarkFinished{
            if benchmarkStartVI==nil && benchmarkStart==nil{benchmarkStart=ProcessInfo.processInfo.systemUptime}
            if benchmarkStartVI != nil{
                if event=="start" || metrics["benchmarkIncluded"] as? Bool==true{samples.append(row)}
                else{samples=[row]}
            }else if benchmarkDuration>0{samples.append(row)}else{samples=[row]}
            if samples.count>1200{samples.removeFirst(samples.count-1200)}
        }
        writeReport(state:"running")
        let wallComplete=benchmarkStartVI==nil && benchmarkDuration>0 && benchmarkStart.map{ProcessInfo.processInfo.systemUptime-$0>=benchmarkDuration}==true
        if !benchmarkFinished && (event=="complete" || wallComplete){finishBenchmark()}
    }
    private func readBattery(){
        let device=UIDevice.current
        batteryPercent=device.batteryLevel>=0 && !ProcessInfo.processInfo.isiOSAppOnMac ? Int((device.batteryLevel*100).rounded()):nil
        batteryState=device.batteryState;renderCounter()
    }
    private func renderCounter(){
        let fpsText=latestGameFPS.map{String(format:"%.1f FPS",$0)} ?? "— FPS"
        let speed=latestSpeed.map{$0*100} ?? -1,tier=speed<0 ? 0:speed>=97 ? 1:speed>=85 ? 2:3
        let key="\(fpsText)|\(tier)|\(batteryPercent ?? -1)|\(batteryState.rawValue)"
        guard key != renderedCounterKey else{return};renderedCounterKey=key
        let color:UIColor=tier==1 ? UIColor(red:0.40,green:0.90,blue:0.52,alpha:1):tier==2 ? UIColor(red:1,green:0.78,blue:0.30,alpha:1):tier==3 ? UIColor(red:1,green:0.42,blue:0.38,alpha:1):.white
        let font=UIFont(name:"Georgia-Bold",size:11.5) ?? UIFont.systemFont(ofSize:11.5,weight:.semibold)
        let paragraph=NSMutableParagraphStyle();paragraph.alignment = .center
        let attrs:[NSAttributedString.Key:Any]=[.font:font,.foregroundColor:color,.paragraphStyle:paragraph]
        let text=NSMutableAttributedString(string:fpsText,attributes:attrs)
        if let percent=batteryPercent{
            let charging=batteryState == .charging || batteryState == .full,low=percent<=20 && batteryState != .charging
            let tint:UIColor=charging ? UIColor(red:0.45,green:0.92,blue:0.55,alpha:1):low ? UIColor(red:1,green:0.42,blue:0.38,alpha:1):UIColor(white:1,alpha:0.82)
            let symbol=charging ? "battery.100percent.bolt":percent<13 ? "battery.0percent":percent<38 ? "battery.25percent":percent<63 ? "battery.50percent":percent<88 ? "battery.75percent":"battery.100percent"
            text.append(NSAttributedString(string:"\n",attributes:attrs))
            if let glyph=UIImage(systemName:symbol,withConfiguration:UIImage.SymbolConfiguration(pointSize:11.5,weight:.semibold))?.withTintColor(tint,renderingMode:.alwaysOriginal){
                let attachment=NSTextAttachment(image:glyph);attachment.bounds=CGRect(x:0,y:-1.5,width:glyph.size.width,height:glyph.size.height);text.append(NSAttributedString(attachment:attachment))
            }
            text.append(NSAttributedString(string:"\u{2009}\(percent)%",attributes:[.font:font,.foregroundColor:tint,.paragraphStyle:paragraph]))
        }
        counter.attributedText=text
        counter.accessibilityLabel=L("FPS del gioco e batteria")
        counter.accessibilityValue=fpsText+(speed>=0 ? String(format:L("; velocità %.0f percento"),speed):"")+(batteryPercent.map{String(format:L("; batteria %lld percento"),Int64($0))} ?? L("; batteria non disponibile"))
    }
    private func finishBenchmark(){
        benchmarkFinished=true;paused=true;pause.setImage(UIImage(systemName:"play"),for:.normal);session?.setPaused(true,reason:"benchmark-complete")
        session?.captureForStudy{[weak self] image,_ in
            Task{@MainActor in
                guard let self,!self.closing else{return}
                if let image,let data=image.pngData(){try? data.write(to:self.reportFolder.appendingPathComponent("NW3DS-Benchmark-frame.png"),options:.atomic)}
                self.collectBenchmarkArtifacts(publish:true){self.writeReport(state:"benchmark-complete");self.status.text="Misurazione completata";self.status.isHidden=false}
            }
        }
    }
    private func collectBenchmarkArtifacts(publish:Bool,completion:@MainActor @escaping()->Void){
        guard benchmarkArmed,let session else{completion();return}
        session.finishBenchmarkArtifacts{[weak self] result in
            let payload=(try? JSONSerialization.data(withJSONObject:nwJSONSafe(result))) ?? Data("{}".utf8)
            Task{@MainActor in
                guard let self,!self.closing else{return}
                let result=(try? JSONSerialization.jsonObject(with:payload)) as? [String:Any] ?? [:]
                self.benchmarkArtifacts.merge(result,uniquingKeysWith:{$1})
                if let name=result["frameTraceFile"] as? String{
                    do{let file=try FileHandle(forReadingFrom:self.reportFolder.appendingPathComponent(name));defer{try? file.close()};var hash=SHA256();while let bytes=try file.read(upToCount:1024*1024),!bytes.isEmpty{hash.update(data:bytes)};self.benchmarkArtifacts["frameTraceSHA256"]=hash.finalize().map{String(format:"%02x",$0)}.joined()}
                    catch{self.benchmarkArtifacts["frameTraceError"]=error.localizedDescription}
                }
                if publish,(result["shaderCacheCheckpoint"] as? [String:Any])?["succeeded"] as? Bool==true{
                    do{
                        let published=try NW3DSCacheSeeds.publish(runID:self.runID,gameFilename:self.game.filename,engineSHA:self.engineBinarySHA256,userURL:URL(fileURLWithPath:self.userDirectoryPath,isDirectory:true),cacheCheckpointSucceeded:true)
                        self.benchmarkArtifacts["shaderCachePublication"]=published
                        self.benchmarkArtifacts["publishedCacheSeedManifestSHA256"]=published["shaderCacheSeedManifestSHA256"]
                        if self.cacheSeedID==nil{self.benchmarkArtifacts.merge(published,uniquingKeysWith:{$1});self.benchmarkArtifacts["cacheSeedManifestSHA256"]=published["shaderCacheSeedManifestSHA256"]}
                    }
                    catch{self.benchmarkArtifacts["cacheSeedPublishError"]=error.localizedDescription}
                }
                completion()
            }
        }
    }
    private func endBackgroundCheckpoint(){if backgroundTask != .invalid{UIApplication.shared.endBackgroundTask(backgroundTask);backgroundTask = .invalid}}
    private func checkpointInBackground(){
        guard let session else{return}
        controls.releaseAll();stylus.release();session.setPaused(true,reason:"background")
        guard backgroundTask == .invalid else{return}
        backgroundTask=UIApplication.shared.beginBackgroundTask(withName:"3DS shader checkpoint"){[weak self] in Task{@MainActor in self?.endBackgroundCheckpoint()}}
        session.checkpointShaderCache{[weak self] result in
            let payload=(try? JSONSerialization.data(withJSONObject:nwJSONSafe(result))) ?? Data("{}".utf8)
            Task{@MainActor in guard let self else{return};self.benchmarkArtifacts["backgroundShaderCacheCheckpoint"]=(try? JSONSerialization.jsonObject(with:payload)) as? [String:Any] ?? [:];self.endBackgroundCheckpoint()}
        }
    }
    private var reportFolder:URL{try? FileManager.default.createDirectory(at:NWStorage.diagnostics,withIntermediateDirectories:true);return NWStorage.diagnostics}
    private func readBenchmarkArguments(){
        let args=ProcessInfo.processInfo.arguments
        func argument(_ key:String)->String?{guard let i=args.firstIndex(of:key),i+1<args.count else{return nil};return args[i+1]}
        if let renderer=argument("--nw-3ds-renderer"){
            rendererSelectionSource="command-line"
            if let selected=RequestedRenderer(rawValue:renderer.lowercased()){requestedRenderer=selected}
            else{rendererSelectionError="Renderer 3DS non riconosciuto: usa auto, software oppure vulkan."}
        }else{requestedRenderer=UserDefaults.standard.string(forKey:"nw.3ds.renderer")=="software" ? .software:.automatic}
        resolutionScale=NW3DSGraphicsPreferences.resolutionScale
        if let raw=argument("--nw-3ds-resolution-scale"){
            if let value=Int(raw),NW3DSGraphicsPreferences.scales.contains(value){resolutionScale=value}
            else{rendererSelectionError="Risoluzione 3DS non valida: scegli una scala da1× a8×."}
        }
        if let value=argument("--nw-3ds-benchmark-seconds"),let seconds=Double(value),seconds.isFinite{benchmarkDuration=min(600,max(5,seconds))}
        if let first=argument("--nw-3ds-benchmark-start-vi").flatMap(UInt64.init),let last=argument("--nw-3ds-benchmark-end-vi").flatMap(UInt64.init),last>first,last<=1000000{benchmarkStartVI=first;benchmarkEndVI=last;benchmarkDuration=0}
        benchmarkAutoA=args.contains("--nw-3ds-benchmark-auto-a") && (benchmarkStartVI != nil || benchmarkDuration>0)
        if let value=argument("--nw-3ds-benchmark-id"),!value.isEmpty{runID=String(value.prefix(128))}
        if let value=argument("--nw-3ds-benchmark-label"),!value.isEmpty{benchmarkLabel=String(value.prefix(128))}
        inputPlanName=argument("--nw-3ds-input-plan")
        cacheSeedID=argument("--nw-3ds-cache-seed-id")
    }
    private var benchmarkArmed:Bool{benchmarkStartVI != nil || benchmarkDuration>0}
    private func prepareDataDirectories()throws->(system:URL,user:URL){
        let normal=NWStorage.n3dsEngine
        let root:URL
        if benchmarkArmed{
            let slug=UUID(uuidString:runID)?.uuidString.lowercased() ?? SHA256.hash(data:Data(runID.utf8)).map{String(format:"%02x",$0)}.joined()
            let parent=reportFolder.appendingPathComponent("3DS/Benchmarks",isDirectory:true)
            try FileManager.default.createDirectory(at:parent,withIntermediateDirectories:true)
            var fresh=parent.appendingPathComponent(slug,isDirectory:true)
            if FileManager.default.fileExists(atPath:fresh.path){fresh=parent.appendingPathComponent(slug+"-"+UUID().uuidString.lowercased(),isDirectory:true)}
            try FileManager.default.createDirectory(at:fresh,withIntermediateDirectories:false)
            root=fresh;benchmarkUserDataIsolated=true
        }else{root=normal}
        let system=root.appendingPathComponent("System",isDirectory:true),user=root.appendingPathComponent("User",isDirectory:true)
        systemDirectoryPath=system.path;userDirectoryPath=user.path
        return(system,user)
    }
    private func loadInputPlanIfRequested()throws{
        guard let name=inputPlanName else{return}
        func invalid(_ reason:String)->NSError{NSError(domain:"NW3DSInputPlan",code:1,userInfo:[NSLocalizedDescriptionKey:"Piano di input non valido: "+reason])}
        guard benchmarkArmed else{throw invalid("è necessaria una misurazione esplicita.")}
        guard !benchmarkAutoA else{throw invalid("scegli il piano oppure Auto A, non entrambi.")}
        guard !name.isEmpty,name.count<=200,name==URL(fileURLWithPath:name).lastPathComponent,
              !name.contains("/"),!name.contains("\\"),!name.contains(":"),name.rangeOfCharacter(from:.controlCharacters)==nil,
              name.lowercased().hasSuffix(".json") else{throw invalid("seleziona il nome di un JSON direttamente in Documenti.")}
        let documents=reportFolder.resolvingSymlinksInPath().standardizedFileURL
        let url=documents.appendingPathComponent(name)
        guard url.deletingLastPathComponent()==documents else{throw invalid("percorso esterno a Documenti.")}
        let descriptor=open(url.path,O_RDONLY|O_CLOEXEC|O_NOFOLLOW)
        guard descriptor>=0 else{throw invalid("il file non è leggibile oppure è un collegamento simbolico.")}
        let handle=FileHandle(fileDescriptor:descriptor,closeOnDealloc:true);defer{try? handle.close()}
        var attributes=stat()
        guard fstat(descriptor,&attributes)==0,(attributes.st_mode & S_IFMT)==S_IFREG,attributes.st_size>0,attributes.st_size<=1024*1024 else{throw invalid("è richiesto un file regolare fino a 1 MB.")}
        var data=Data()
        while let part=try handle.read(upToCount:65536),!part.isEmpty{
            guard data.count+part.count<=1024*1024 else{throw invalid("il file supera 1 MB.")};data.append(part)
        }
        let plan:InputPlan
        do{plan=try JSONDecoder().decode(InputPlan.self,from:data)}
        catch{throw invalid("JSON non leggibile o campi mancanti/non numerici.")}
        guard plan.schema==1,plan.events.count>0,plan.events.count<=1024,plan.holdLastStateUntilNextEvent != false else{throw invalid("schema o numero di eventi non supportato.")}
        if let stop=plan.stopAtVI{guard stop>0,stop<=1000000 else{throw invalid("VI finale fuori intervallo.")};inputPlanStopVI=stop}
        var previous:UInt64?
        if let initial=plan.initialInput{
            guard initial.axes.allSatisfy({$0.isFinite && abs($0)<=1}) else{throw invalid("assi iniziali fuori intervallo [-1, 1].")}
            if !initial.neutral,plan.events.first?.vi != 0{inputPlanEvents.append(initial.event(vi:0))}
        }
        for event in plan.events{
            guard event.vi<=1000000,previous.map({event.vi>$0}) != false,event.state.axes.allSatisfy({$0.isFinite && abs($0)<=1}) else{throw invalid("VI unici e crescenti, assi finiti in [-1, 1] richiesti.")}
            if inputPlanStopVI>0 && event.vi>inputPlanStopVI{throw invalid("un evento supera il VI finale del piano.")}
            inputPlanEvents.append(event.state.event(vi:event.vi));previous=event.vi
        }
        guard inputPlanEvents.count<=1024 else{throw invalid("troppi eventi, incluso lo stato iniziale.")}
        inputPlanSHA256=SHA256.hash(data:data).map{String(format:"%02x",$0)}.joined();inputPlanLabel=String((plan.label ?? name).prefix(128))
    }
    private func writeReport(state:String,error:String?=nil,resetBenchmark:Bool=false){
        let layout=makeLayout(),hud=[back.frame,pause.frame,study.frame,counter.frame]
        let visibleGame=stage.convert(layout.viewport,to:view).intersection(scroll.frame)
        var report:[String:Any]=["schema":1,"state":state,"game":game.filename,"system":"3ds","samples":samples,"renderer":session?.usingMetal == true ? "Vulkan / Metal":"Software","presentedFrames":session?.presentedFrames ?? 0,"benchmarkSeconds":benchmarkDuration,"paused":paused,"physicalController":physical,"hudOutsideGame":hud.allSatisfy{!$0.intersects(visibleGame)},"viewport":[layout.viewport.minX,layout.viewport.minY,layout.viewport.width,layout.viewport.height],"touchControlsOutsideGame":physical || controls.controlFrames.allSatisfy{!$0.intersects(layout.viewport)},"fpsMeaning":"GSP game submissions per wall second; VI and speed recorded separately; not UI refresh","retailGameplayVisuallyVerified":false]
        let controlFrames=controls.controlFrames,safe=view.safeAreaInsets
        report["upperLCDRect"]=[layout.upper.minX,layout.upper.minY,layout.upper.width,layout.upper.height]
        report["lowerLCDRect"]=[layout.touch.minX,layout.touch.minY,layout.touch.width,layout.touch.height]
        report["largeScreenTwentieths"]=layout.large;report["screensSwapped"]=layout.swapped
        report["fitScreen"]=UserDefaults.standard.object(forKey:"nw.3ds.fit-screen") as? Bool ?? true
        report["geometryCoordinateSpace"]="LCD/control rectangles are scroll-stage content; HUD overlap uses root visible clipped game"
        report["visibleGameRootRect"]=[visibleGame.minX,visibleGame.minY,visibleGame.width,visibleGame.height]
        report["scrollRequired"]=scroll.isScrollEnabled;report["scrollContentSize"]=[layout.contentSize.width,layout.contentSize.height]
        report["scrollVisibleFrame"]=[layout.scrollFrame.minX,layout.scrollFrame.minY,layout.scrollFrame.width,layout.scrollFrame.height]
        report["hudRootRects"]=hud.map{[$0.minX,$0.minY,$0.width,$0.height]}
        report["batteryPercent"]=batteryPercent ?? -1;report["batteryState"]=batteryState.rawValue
        report["touchControlsInsideContentBounds"]=controlFrames.allSatisfy{stage.bounds.contains($0)}
        let safeBounds=CGRect(x:safe.left,y:safe.top,width:view.bounds.width-safe.left-safe.right,height:view.bounds.height-safe.top-safe.bottom)
        report["touchControlsCount"]=controlFrames.count;report["touchControlsHidden"]=controls.isHidden
        report["touchControlsFrames"]=controlFrames.map{[$0.minX,$0.minY,$0.width,$0.height]}
        report["touchControlsVisibleBounds"]=[controls.bounds.minX,controls.bounds.minY,controls.bounds.width,controls.bounds.height]
        report["touchControlsWithinSafeBounds"]=controlFrames.allSatisfy{safeBounds.contains(stage.convert($0,to:view))}
        report["touchControlsIntersectionsWithGame"]=controlFrames.filter{$0.intersects(layout.viewport)}.count
        report["detectedControllerCount"]=detectedControllers;report["simulatorForceTouch"]=forceTouchForTesting
        let renderView:UIView=session?.usingMetal == true ? surface:screen
        var renderVisible=renderView.window != nil;var ancestor:UIView?=renderView
        while let current=ancestor{if current.isHidden || current.alpha<0.01 || current.bounds.isEmpty{renderVisible=false};ancestor=current.superview}
        report["renderViewVisibleInWindow"]=renderVisible;report["renderViewBounds"]=[renderView.bounds.width,renderView.bounds.height]
        report["safeAreaInsets"]=[safe.top,safe.left,safe.bottom,safe.right]
        report["canvasSize"]=[view.bounds.width,view.bounds.height]
        let unsupported=samples.compactMap{$0["unsupportedInstructions"] as? UInt64}.max() ?? 0
        report["unsupportedInstructions"]=unsupported
        report["benchmarkCPUValid"] = !samples.isEmpty && samples.allSatisfy{$0["benchmarkCPUValid"] as? Bool==true}
        if let latest=samples.last{for key in ["instructionDiagnosticsAvailable","lastUnsupportedPC","lastUnsupportedRaw","lastUnsupportedCore","lastUnsupportedThumb"]{report[key]=latest[key]}}
        report["benchmarkUserDataIsolated"]=benchmarkUserDataIsolated
        for (key,value) in benchmarkArtifacts{report[key]=value}
        report["GPUphaseInstrumentationActive"]=benchmarkArmed && session?.usingMetal == true
        if let storage=session?.storageDiagnostics{for (key,value) in storage{report[key]=value}}
        report["systemDirectory"]=systemDirectoryPath;report["userDirectory"]=userDirectoryPath
        if let name=inputPlanName{report["inputPlanName"]=name;report["inputPlanSHA256"]=inputPlanSHA256;report["inputPlanLabel"]=inputPlanLabel;report["inputPlanEventCount"]=inputPlanEvents.count;report["inputPlanStopVI"]=inputPlanStopVI;report["inputPlanUnits"]="completed VI count before RunFrame; normalized axes rounded to signed libretro units"}
        if let inputPlanError{report["inputPlanError"]=inputPlanError}
        report["requestedRenderer"]=requestedRenderer.rawValue;report["effectiveRenderer"]=effectiveRenderer;report["rendererSelectionSource"]=rendererSelectionSource
        report["requestedInternalResolutionScale"]=resolutionScale
        if let actual=samples.last?["internalResolutionScale"]{report["effectiveInternalResolutionScale"]=actual}
        report["runID"]=runID;report["benchmarkID"]=runID;report["benchmarkLabel"]=benchmarkLabel
        report["runStartedAt"]=runStartedAt;report["reportGeneratedAt"]=Date().timeIntervalSince1970
        report["appBinarySHA256"]=appBinarySHA256;report["engineBinarySHA256"]=engineBinarySHA256
        report["binaryIdentityReady"]=binaryIdentityReady;report["binaryMetadata"]=binaryMetadata
        if let identityError{report["binaryIdentityError"]=identityError}
        report["benchmarkMode"]=benchmarkStartVI==nil ? "wall-time":"fixed-guest-VI"
        report["benchmarkAutoA"]=benchmarkAutoA
        if benchmarkAutoA{report["benchmarkInputPlan"]="A pressed before RunFrame when completedVI % 120 is 100...102; released otherwise"}
        if let first=benchmarkStartVI,let last=benchmarkEndVI{report["requestedStartVI"]=first;report["requestedEndVI"]=last}
        if let error{report["error"]=error}
        if let data=try? JSONSerialization.data(withJSONObject:nwJSONSafe(report),options:[.prettyPrinted,.sortedKeys]){
            try? data.write(to:reportFolder.appendingPathComponent("NW3DS-Runtime.json"),options:.atomic)
            if resetBenchmark || state=="benchmark-complete"{try? data.write(to:reportFolder.appendingPathComponent("NW3DS-Benchmark.json"),options:.atomic)}
            if resetBenchmark{try? FileManager.default.removeItem(at:reportFolder.appendingPathComponent("NW3DS-Benchmark-frame.png"))}
        }
    }
    private func showError(_ text:String){guard presentedViewController==nil,!closing else{return};let alert=UIAlertController(title:"Nintendo 3DS",message:text,preferredStyle:.alert);alert.addAction(UIAlertAction(title:"OK",style:.default));present(alert,animated:true)}
#if NW_SHELL_CONTROLLERS
    fileprivate func restartGame(){
        guard !restarting,!closing,!benchmarkArmed,let running=session,let directories=dataDirectories else{return}
        restarting=true;controls.releaseAll();stylus.release();ShellFastForward.shared.stop()
        running.stop{Task{@MainActor [weak self] in
            guard let self else{return}
            self.restarting=false
            guard !self.closing else{return}
            self.latestGameFPS=nil;self.latestSpeed=nil
            _=self.openSession(directories)
            NWFrameGenMeter.reset()
            self.shellSession?.pauseMenuVisible=false
            self.connectControllers()
            self.prepareBinaryIdentityAndStart()
        }}
    }
#endif
    private func closeGame(){
        guard !closing,!restarting else{return};closing=true;controls.releaseAll();stylus.release()
#if NW_SHELL_CONTROLLERS
        let leaving=shellSession
        if let leaving{ShellSessionExit.shared.begin(leaving)}
#endif
        closed()
        let finished:@MainActor @Sendable()->Void={[self] in
            cleanup()
#if NW_SHELL_CONTROLLERS
            if let leaving{ShellSessionExit.shared.finish(leaving)}
#endif
        }
        if let session{session.stop{Task{@MainActor in finished()}}}else{finished()}
    }
    private func cleanup(){
#if NW_SHELL_CONTROLLERS
        if let shellSession{ShellSessionCenter.shared.end(shellSession)}
#endif
        for observer in observers{NotificationCenter.default.removeObserver(observer)};observers.removeAll();if batteryMonitoringConfigured{UIDevice.current.isBatteryMonitoringEnabled=priorBatteryMonitoring;batteryMonitoringConfigured=false};for pad in pads{pad.extendedGamepad?.valueChangedHandler=nil};pads.removeAll();NotificationCenter.default.post(name:Notification.Name("NWCollectionVisibilityChanged"),object:NSNumber(value:false))}
    func teardown(){cleanup();guard !closing else{return};closing=true;session?.stop{}}
}
#if NW_SHELL_CONTROLLERS
extension NW3DSGameController {
    fileprivate func installShellChrome(){
        let adapter=Shell3DSSession(controller:self,title:game.title)
        shellSession=adapter
        let controller=ShellSessionChromeController(session:adapter)
        addChild(controller);controller.view.frame=view.bounds;view.addSubview(controller.view);controller.didMove(toParent:self)
        chrome=controller
        observers.append(NotificationCenter.default.addObserver(forName:UIApplication.willResignActiveNotification,object:nil,queue:.main){[weak adapter] _ in
            MainActor.assumeIsolated{if let adapter,!adapter.editingPad{adapter.pauseMenuVisible=true}}
        })
        observers.append(NotificationCenter.default.addObserver(forName:ShellPadCustom.changed,object:nil,queue:.main){[weak self] _ in
            MainActor.assumeIsolated{self?.view.setNeedsLayout()}
        })
        ShellSessionCenter.shared.begin(adapter)
    }
    fileprivate var coreSession:NW3DSSession?{session}
    fileprivate func screenArea(lower:Bool)->(view:UIView,rect:CGRect){let layout=makeLayout();return (stage,lower ? layout.touch:layout.upper)}
    fileprivate var physicalConnected:Bool{physical}
    fileprivate var conventionsFile:ShellConventionFile{ShellConventionFile(url:game.url,inflate:nil)}
    fileprivate var fpsReading:ShellFPSReading{
        guard let fps=latestGameFPS else{return .unavailable}
        return .make(fps:fps,speedPercent:latestSpeed.map{$0*100})
    }
    fileprivate func menuPause(_ on:Bool){paused=on;controls.releaseAll();stylus.release();session?.setPaused(on,reason:"menu")}
    fileprivate func setSpeedMultiplier(_ multiplier:Int){session?.setSpeedMultiplier(UInt32(max(1,multiplier)))}
    fileprivate var presentedFrames:UInt64?{session?.presentedFrames}
    fileprivate func setEditing(_ on:Bool){
        controls.releaseAll();stylus.release();session?.setPaused(on,reason:"arrange")
        controls.editing=on;view.setNeedsLayout()
    }
    fileprivate func studyFromChrome(){openStudy()}
    fileprivate func closeFromMenu(){closeGame()}
    fileprivate func reloadControls(){controls.reload();connectControllers();view.setNeedsLayout()}
    private func applyOutputFilter(){
        let frameGen=NW3DSGraphicsPreferences.frameGenMode
        session?.setOutputFilter(UInt32(NW3DSGraphicsPreferences.outputFilter),flags:(NW3DSGraphicsPreferences.lcdColours ? 1:0)|(frameGen != 0 ? 2:0)|(frameGen == 2 ? 4:0))
    }
    fileprivate func applyGraphicsPreferences(){
        applyOutputFilter()
        resolutionScale=NW3DSGraphicsPreferences.resolutionScale
        session?.updateResolutionScale(UInt32(thermalScale.map{min($0,resolutionScale)} ?? resolutionScale))
        view.setNeedsLayout()
        writeReport(state:"running")
    }
    fileprivate func applyThermal(_ saving:Bool){
        thermalScale=saving ? 1:nil
        session?.updateResolutionScale(UInt32(saving ? min(1,resolutionScale):resolutionScale))
    }
    fileprivate func snapshot(_ done:@escaping @MainActor (UIImage?)->Void){
        guard let session else{done(nil);return}
        session.captureForStudy{[weak self] image,_ in
            Task{@MainActor in self?.session?.setPaused(false,reason:"study");done(image)}
        }
    }
    private var stateFolder:URL{
        (benchmarkUserDataIsolated ? URL(fileURLWithPath:userDirectoryPath,isDirectory:true).appendingPathComponent("States",isDirectory:true):NWStorage.states(.n3ds))
            .appendingPathComponent((game.filename as NSString).deletingPathExtension,isDirectory:true)
    }
    fileprivate var stateFiles:ShellStateFiles{ShellStateFiles(folder:stateFolder,prefix:"slot-",suffix:".cst")}
    private func stateURL(_ slot:Int)->URL{stateFiles.url(slot)}
    fileprivate func statePreviewURL(_ slot:Int)->URL{stateFolder.appendingPathComponent("slot-\(slot).png")}
    fileprivate var lastStateNote:ShellStateNote?{stateNote}
    private var soundNote:ShellStateNote?{
        let now=soundAtStart
        guard now != "hle" else{return nil}
        return .option(L("Emulazione audio"),L(now == "lle" ? "Precisa (LLE)":"Precisa su più core (LLE)"),L("Veloce (HLE, consigliata)"))
    }
    private func note(_ status:Int)->ShellStateNote?{
        if status == 0{return nil}
        if let soundNote{return soundNote}
        return status == -2 ? .notReady:ShellStateCheck.code(status,otherGame:.otherGame("")).note
    }
    fileprivate func saveState(slot:Int,_ done:@escaping @MainActor (Bool)->Void){
        guard let session,!closing else{done(false);return}
        session.saveState(to:stateURL(slot),previewURL:statePreviewURL(slot)){[weak self] status in
            MainActor.assumeIsolated{self?.stateNote=self?.note(status);done(status==0)}
        }
    }
    fileprivate func loadState(slot:Int,_ done:@escaping @MainActor (Bool)->Void){
        guard let session,!closing else{done(false);return}
        if let note=soundNote{stateNote=note;done(false);return}
        controls.releaseAll();stylus.release()
        session.loadState(from:stateURL(slot)){[weak self] status in
            MainActor.assumeIsolated{self?.stateNote=self?.note(status);done(status==0)}
        }
    }
    fileprivate func readStates(_ done:@escaping @MainActor ([Int:ShellStateLoad],[ShellForeignSlot])->Void){
        let files=stateFiles
        let named = !["3dsx","z3dsx","elf"].contains(game.url.pathExtension.lowercased())
        DispatchQueue.global(qos:.userInitiated).async{[weak self] in
            let slots=files.saved,others=named ? Self.strayStates(files):[]
            DispatchQueue.main.async{MainActor.assumeIsolated{self?.inspect(files,slots,others,done) ?? done([:],[])}}
        }
    }
    nonisolated private static func strayStates(_ files:ShellStateFiles)->[(name:String,number:Int,url:URL)]{
        let own=files.folder.lastPathComponent,root=files.folder.deletingLastPathComponent()
        return ((try? FileManager.default.contentsOfDirectory(atPath:root.path)) ?? []).sorted().filter{$0 != own}.flatMap{name in
            let other=ShellStateFiles(folder:root.appendingPathComponent(name,isDirectory:true),prefix:files.prefix,suffix:files.suffix)
            return other.saved.map{(name,$0,other.url($0))}
        }
    }
    private func inspect(_ files:ShellStateFiles,_ slots:[Int],_ others:[(name:String,number:Int,url:URL)],_ done:@escaping @MainActor ([Int:ShellStateLoad],[ShellForeignSlot])->Void){
        guard let session,!slots.isEmpty || !others.isEmpty else{done([:],[]);return}
        session.inspectStates(at:slots.map{files.url($0)}+others.map{$0.url}){[weak self] reported in
            let statuses=reported.map{$0.intValue}
            MainActor.assumeIsolated{
                var result:[Int:ShellStateLoad]=[:]
                for (slot,status) in zip(slots,statuses){
                    let load=ShellStateCheck.code(status,otherGame:.otherGame(""))
                    guard load.loadable else{result[slot]=load;continue}
                    result[slot]=self?.soundNote.map(ShellStateLoad.no) ?? load
                }
                let found=zip(others,statuses.dropFirst(slots.count)).compactMap{other,status->ShellForeignSlot? in
                    let note:ShellStateNote
                    switch status{
                    case 0,5:note = .otherFile(other.name)
                    case 4:note = .otherApp
                    default:return nil
                    }
                    return ShellForeignSlot(id:other.name+"/\(other.number)",number:other.number,label:ShellSlotMetadata.read(other.url).label,note:note)
                }
                done(result,found)
            }
        }
    }
    fileprivate func showStateNote(_ note:ShellStateNote,saving:Bool){
        var top:UIViewController=self;while let next=top.presentedViewController{top=next}
        let alert=UIAlertController(title:L(saving ? "Salva stato":"Carica stato"),message:note.text,preferredStyle:.alert)
        alert.addAction(UIAlertAction(title:L("OK"),style:.default))
        top.present(alert,animated:true)
    }
    fileprivate func attachExternal(_ container:ShellExternalContainer?){
        if let current=externalContainer,current !== container{
            current.onLayout=nil
            externalMirror?.removeFromSuperview();externalMirror=nil
            if surface.superview !== stage{surface.removeFromSuperview();stage.insertSubview(surface,at:0)}
            externalContainer=nil
        }
        if let container,externalContainer==nil{
            externalContainer=container
            if session?.usingMetal == true{
                surface.removeFromSuperview();container.addSubview(surface)
            }else{
                let mirror=UIImageView(image:screen.image);mirror.contentMode = .scaleAspectFit;mirror.layer.magnificationFilter = .nearest
                mirror.backgroundColor = .black;container.addSubview(mirror);externalMirror=mirror
            }
            container.onLayout={[weak self] _ in MainActor.assumeIsolated{self?.layoutExternal()}}
        }
        chrome?.model.externalPlaceholder=externalContainer != nil
        view.setNeedsLayout();layoutExternal()
    }
    private func layoutExternal(){
        guard let container=externalContainer else{return}
        let aspect:CGFloat=layoutSide == true ? ShellSessionLayout.n3dsAspect(layoutLarge ?? 20):5/6
        let rect=container.fit(aspect:aspect)
        if let mirror=externalMirror{mirror.frame=rect;return}
        guard surface.superview === container else{return}
        surface.frame=rect
        surface.metal.contentsScale=container.screenScale
        let pixels=CGSize(width:rect.width*container.screenScale,height:rect.height*container.screenScale)
        surface.metal.drawableSize=pixels;session?.resizeMetalWidth(UInt32(max(1,pixels.width)),height:UInt32(max(1,pixels.height)))
    }
}

@MainActor
@Observable
final class Shell3DSSession: ShellEmulatorSession {
    @ObservationIgnored private weak var controller: NW3DSGameController?
    let console = ShellConsole.n3ds
    let title: String
    static let quickSlot = 0
    func refreshGraphics() { controller?.applyGraphicsPreferences() }
    init(controller: NW3DSGameController, title: String) {
        self.controller = controller; self.title = title
        var capabilities: ShellSessionCapabilities = [.fastForward, .snapshot, .study, .restart, .arrangePad, .controllerSettings, .consoleSettings, .padToggle]
        if NW3DSSession.saveStatesAvailable() { capabilities.formUnion([.quickSave, .quickLoad, .saveSlots]) }
        self.capabilities = capabilities
    }
    let capabilities: ShellSessionCapabilities
    var pauseMenuVisible = false { didSet { if pauseMenuVisible != oldValue { controller?.menuPause(pauseMenuVisible) } } }
    var editingPad = false {
        didSet {
            guard editingPad != oldValue else { return }
            controller?.setEditing(editingPad)
            if editingPad { pauseMenuVisible = false }
        }
    }
    var controllerConnected: Bool { controller?.physicalConnected ?? false }
    var padVisible: Bool {
        get { ShellConsoleOptions(console: console).flag("visible", true) }
        set { ShellConsoleOptions(console: console).setPadVisible(newValue); controller?.reloadControls() }
    }
    func setFastForward(multiplier: Int, silent: Bool) { controller?.setSpeedMultiplier(multiplier) }
#if NW_TOOLS_DEV_IMPORT
    var devFrameCounter: UInt64? { controller?.presentedFrames }
#endif
    func manualSlots(_ ready: @escaping @MainActor (ShellManualSlots?) -> Void) {
        guard let host = controller else { ready(nil); return }
        let files = host.stateFiles
        host.readStates { states, others in
            ready(ShellManualSlots(files: files, save: host.saveState, load: host.loadState,
                                   nativePreview: { try? Data(contentsOf: files.url($0).deletingPathExtension().appendingPathExtension("png")) },
                                   check: { states[$0] ?? .yes },
                                   failure: { [weak host] _ in host?.lastStateNote ?? .unreadable },
                                   elsewhere: { others },
                                   companions: { [files.url($0).deletingPathExtension().appendingPathExtension("png")] },
                                   usualSize: 300 << 20))
        }
    }
    func quickSave(_ done: @escaping @MainActor (Bool) -> Void) {
        guard let controller else { done(false); return }
        controller.saveState(slot: Self.quickSlot) { [weak controller] ok in
            if !ok, let note = controller?.lastStateNote { controller?.showStateNote(note, saving: true) }
            done(ok)
        }
    }
    func quickLoad(_ done: @escaping @MainActor (Bool) -> Void) {
        guard let controller else { done(false); return }
        controller.loadState(slot: Self.quickSlot) { [weak controller] ok in
            if !ok, let note = controller?.lastStateNote { controller?.showStateNote(note, saving: false) }
            done(ok)
        }
    }
    func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        guard let controller else { done(nil); return }
        controller.snapshot(done)
    }
    var conventionsFile: ShellConventionFile? { controller?.conventionsFile }
    func study() { controller?.studyFromChrome() }
    func restart() { controller?.restartGame() }
    func quit() { controller?.closeFromMenu() }
    func readFPS() -> ShellFPSReading {
        if pauseMenuVisible || editingPad { return .paused }
        return controller?.fpsReading ?? .unavailable
    }
    func sheet(_ kind: ShellSessionSheet) -> AnyView? {
        let target = controller
        switch kind {
        case .controls:
            return AnyView(NW3DSControllerSettings { [weak target] in target?.reloadControls() })
        case .settings:
            return AnyView(ShellDismissing { [weak target] dismiss in NW3DSGraphicsSettings { target?.applyGraphicsPreferences(); dismiss() } })
        case .states: return AnyView(ShellManualSlotSheet(session: self, mode: .load))
        default:
            return nil
        }
    }
    func resetPadArrangement(landscape: Bool) {
        ShellPadCustom.reset(landscape: landscape, layout: ShellConsoleOptions(console: console).layout, console: console)
    }
    func attachExternal(_ container: ShellExternalContainer?) { controller?.attachExternal(container) }
    func applyThermal(_ mode: ShellThermal.Mode) { controller?.applyThermal(mode != .normal) }
    func graphicsPreparation() -> (prepared: Int, total: Int)? {
        let p = NW3DSSession.prepareProgress()
        return ShellGraphicsPreparation(["preparing": p["preparing"] ?? 0, "prepared": p["prepared"] ?? 0, "prepareTotal": p["total"] ?? 0])
    }
    func skipGraphicsPreparation() { NW3DSSession.skipPreparation() }
    func shaderWork() -> ShellShaderWork? {
        let builds = NW3DSSession.pipelineBuilds()
        return builds < 0 ? nil : ShellShaderWork(stamp: UInt64(builds))
    }
    func screenArea(lower: Bool) -> (view: UIView, rect: CGRect)? { controller?.screenArea(lower: lower) }
}

#endif
#endif
