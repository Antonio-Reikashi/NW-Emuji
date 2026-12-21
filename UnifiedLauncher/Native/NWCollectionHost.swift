// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
import SwiftUI
import UIKit
import GameController
import CryptoKit

struct NWCollectionPlayer:UIViewControllerRepresentable {
    let game:LibraryGame
    let rom:URL
    let saves:URL
    let resume:Bool
    let closed:()->Void
    func makeUIViewController(context:Context)->NWCollectionGameController {
        NWCollectionGameController(game:game,rom:rom,saves:saves,resume:resume,closed:closed)
    }
    func updateUIViewController(_ controller:NWCollectionGameController,context:Context){}
    static func dismantleUIViewController(_ controller:NWCollectionGameController,coordinator:Void){controller.teardown()}
}

#if NW_SHELL_CONTROLLERS
typealias NWGameScreenController=ShellGameScreenController
#else
class NWGameScreenController:UIViewController{
    override var prefersStatusBarHidden:Bool{true}
    override var prefersHomeIndicatorAutoHidden:Bool{true}
}
#endif

@MainActor final class NWCollectionGameController:NWGameScreenController {
    private let game:LibraryGame,rom:URL,saves:URL,restore:Bool,closed:()->Void
    private var session:EmulationSession?
    private let screen=NWRetroScreen(),stylus=PlayNDSStylusSurface()
    private var controls:UIHostingController<TouchControls>?
#if NW_SHELL_CONTROLLERS
    private let shellPad = ShellPadView()
    private var console: ShellConsole { ShellConsole(rawValue:game.system.rawValue) ?? .gb }
    private var shellSession: ShellRetroSession?
    private var shellFrames = ShellChromeFrames()
    private var chrome: ShellSessionChromeController?
    fileprivate var latestFPS: Double?
    fileprivate var nominalRate: Double?
    private var externalScreen: UIImageView?
    private let cover = ShellPictureCover()
    private var shownImage = false
    fileprivate var slotDirectory: URL { saves }
    fileprivate var coreSession: EmulationSession? { session }
    fileprivate var physicalConnected: Bool { physical }
#endif
    private let back=UIButton(type:.system),pause=UIButton(type:.system),study=UIButton(type:.custom),settings=UIButton(type:.system),save=UIButton(type:.system)
    private let fps=UILabel()
    private var observers:[NSObjectProtocol]=[]
    private var pads:[GCController]=[]
    private var startupError: String?
    private var ndsDisplayKey:String?
    private var physical=false,paused=false,closing=false,studying=false
    private var framesAtSample:UInt64=0,lastTick=CFAbsoluteTimeGetCurrent()
#if targetEnvironment(simulator)
    private var labStarted=false
#endif
    init(game:LibraryGame,rom:URL,saves:URL,resume:Bool,closed:@escaping()->Void){
        self.game=game;self.rom=rom;self.saves=saves;restore=resume;self.closed=closed
        super.init(nibName:nil,bundle:nil);modalPresentationStyle = .fullScreen
    }
    required init?(coder:NSCoder){fatalError("init(coder:) has not been implemented")}
    override var supportedInterfaceOrientations:UIInterfaceOrientationMask{.allButUpsideDown}
    override var shouldAutorotate:Bool{true}
    override func viewSafeAreaInsetsDidChange(){super.viewSafeAreaInsetsDidChange();view.setNeedsLayout()}
    override func viewDidLoad(){
        super.viewDidLoad();view.backgroundColor = .black
        screen.system=game.system;screen.look=NWRetroLook.current(game.system,game:game.id);view.addSubview(screen)
        stylus.changed={[weak self] x,y,down in self?.session?.touch(x,y,down:down)}
        if game.system == .nds {view.addSubview(stylus)}
        configure(back,"chevron.backward","Libreria",#selector(closeGame))
        configure(pause,"pause","Pausa",#selector(togglePause))
        configure(settings,"slider.horizontal.3","Controller",#selector(configureController))
        configure(save,"bookmark","Salva",#selector(saveGame))
        if game.system == .msx || game.system == .msx2 {
            back.removeTarget(self,action:#selector(closeGame),for:.touchUpInside)
            back.setImage(UIImage(systemName:"ellipsis"),for:.normal);back.accessibilityLabel="Menu partita"
            back.menu=UIMenu(children:[UIAction(title:L("Tastiera MSX"),image:UIImage(systemName:"keyboard")){[weak self] _ in self?.showMSXKeyboard()},UIAction(title:L("Torna alla libreria"),image:UIImage(systemName:"chevron.backward")){[weak self] _ in self?.closeGame()}])
            back.showsMenuAsPrimaryAction=true
        }
        study.setImage(UIImage(named:"WayfinderCompass"),for:.normal);study.imageView?.contentMode = .scaleAspectFit
        study.accessibilityLabel="Studia con Nihon-go Wayfinder";study.accessibilityIdentifier="nw.collection.study"
        study.addTarget(self,action:#selector(openStudy),for:.touchUpInside);view.addSubview(study)
        fps.textColor = .white;fps.font=UIFont(name:"Georgia",size:11);fps.text="— VI/s";view.addSubview(fps)
#if NW_SHELL_CONTROLLERS
        for button in [back,pause,settings,save,study] { button.isHidden=true }
        fps.isHidden=true
        view.backgroundColor=UIColor(ShellTheme.stage)
        screen.backgroundColor = .black;screen.layer.cornerRadius=14;screen.layer.cornerCurve = .continuous;screen.clipsToBounds=true
#endif
        do{
            let session=try EmulationSession(rom:rom,saves:saves,system:game.system,resume:restore);self.session=session
            session.onFrame={[weak self] image in
                guard let self,!self.closing else{return};let changed=self.screen.image?.size != image.size;self.screen.image=image
#if NW_SHELL_CONTROLLERS
                self.shownImage=true
#endif
                if changed{self.view.setNeedsLayout()}
                let now=CFAbsoluteTimeGetCurrent(),elapsed=now-self.lastTick
                if elapsed>=1{let frame=self.session?.frameCount ?? self.framesAtSample;let rate=Double(frame-self.framesAtSample)/elapsed;self.fps.text=String(format:"%.1f VI/s",rate);self.framesAtSample=frame;self.lastTick=now
#if NW_SHELL_CONTROLLERS
                    self.latestFPS=rate;self.nominalRate=self.session?.nominalRate
#endif
                }
#if NW_SHELL_CONTROLLERS
                self.externalScreen?.image=image
#endif
#if targetEnvironment(simulator)
                self.runSimulatorProbeIfRequested()
#endif
            }
            session.onError={[weak self] text in self?.showError(text)}
#if NW_SHELL_CONTROLLERS
            shellPad.console=console
            shellPad.input = { [weak self] raw,left,_ in
                guard let self else { return }
                let analog = self.game.system == .n64 ? CGPoint(x:left.x,y:left.y):nil
                self.session?.keys(self.console.mask(raw),source:"shell-touch",analog:analog)
            }
            shellPad.keyboardRequested = { [weak self] in self?.showMSXKeyboard() }
            view.insertSubview(shellPad,aboveSubview:stylus.superview == nil ? screen:stylus)
            cover.layer.cornerRadius=14;cover.layer.cornerCurve = .continuous
            view.insertSubview(cover,aboveSubview:screen)
#else
            let c=UIHostingController(rootView:touchControls());c.view.backgroundColor = .clear
            addChild(c);view.insertSubview(c.view,aboveSubview:stylus.superview == nil ? screen:stylus);c.didMove(toParent:self);controls=c
#endif
            for name in [Notification.Name.GCControllerDidConnect,.GCControllerDidDisconnect,.GCKeyboardDidConnect,.GCKeyboardDidDisconnect,.playHardwareMappingChanged,Notification.Name("NWPhysicalPadsChanged")] {
                observers.append(NotificationCenter.default.addObserver(forName:name,object:nil,queue:.main){[weak self] _ in Task{@MainActor in self?.connectControllers()}})
            }
            observers.append(NotificationCenter.default.addObserver(forName:UIApplication.willResignActiveNotification,object:nil,queue:.main){[weak self] _ in Task{@MainActor [weak self] in self?.releaseTouch();self?.session?.background()}})
            observers.append(NotificationCenter.default.addObserver(forName:UIApplication.didBecomeActiveNotification,object:nil,queue:.main){[weak self] _ in Task{@MainActor [weak self] in self?.session?.foreground()}})
            NotificationCenter.default.post(name:Notification.Name("NWCollectionVisibilityChanged"),object:NSNumber(value:true))
            UserDefaults.standard.set(game.title,forKey:"nw.open.current-game")
#if NW_SHELL_CONTROLLERS
            installShellChrome()
#endif
            connectControllers()
#if NW_SHELL_CONTROLLERS
            if game.system != .ps1, let chrome {
                chrome.playBootIntro(under: shellPad) { [weak self] in
                    guard let self, !self.closing else { return }
                    self.watchFirstImage()
                    self.session?.start()
                }
            } else { watchFirstImage(); session.start() }
#else
            session.start()
#endif
        } catch {
#if NW_SHELL_CONTROLLERS
            if let failure = error as? ResumeFailure {
                let note = ShellRetroSession.load(failure.problem, console).note ?? .unreadable
                startupError = L("Il gioco non può riprendere da dove eri.") + " " + note.text + "\n\n" + L("Per giocare, tieni premuto il gioco nella libreria e scegli «Avvia dall’inizio»: il suo salvataggio c'è ancora.")
                return
            }
#endif
            startupError = error.localizedDescription
        }
    }
    override func viewDidAppear(_ animated: Bool) {
        super.viewDidAppear(animated)
        if let message = startupError {
            startupError = nil
            showError(message)
        }
    }
    override func viewDidLayoutSubviews(){
        super.viewDidLayoutSubviews()
        let size=view.bounds.size,safe=view.safeAreaInsets,portrait=size.height>size.width
        let aspect = game.system.rawValue == "ps1" ? game.system.aspect :
            screen.aspect(fallback:game.system.aspect)
#if NW_SHELL_CONTROLLERS
        let editing=shellSession?.editingPad == true
        let padHidden = !editing && !physical && shellSession?.padVisible == false
        let frames: ShellChromeFrames
        if console == .ps1 {
            let options=ShellConsoleOptions(console:console)
            frames=ShellChromeFrames(ShellPadGeometry.frames(size:size,safe:safe,layout:options.layout,userScale:options.scale,controller:physical && !editing,
                                                             padHidden:padHidden,console:console),size:size,safe:safe)
        } else {
            frames=ShellSessionLayout.frames(size:size,safe:safe,aspect:aspect,physical:physical && !editing,tallPicture:game.system == .nds,
                                             padHidden:padHidden,controller:physical && !editing,deck:ShellSessionLayout.retroDeck)
        }
        shellFrames=frames
        screen.frame=frames.picture
        cover.frame=frames.picture
        shellPad.frame=view.bounds;shellPad.safe=safe;shellPad.pictureOverride=frames.padExclusion;shellPad.session=frames;shellPad.gamePicture=frames.picture
        shellPad.isHidden=shellSession?.editingPad != true && physical
        chrome?.view.frame=view.bounds;chrome?.layout(frames)
        layoutExternal()
#else
        screen.frame=GamePlayerLayout.viewport(size,aspect:aspect,insets:NWStudyInsets(top:safe.top,left:safe.left,bottom:safe.bottom,right:safe.right),physicalController:physical)
#endif
#if NW_SHELL_CONTROLLERS
#else
        controls?.view.frame=view.bounds;controls?.view.isHidden=physical
        controls?.rootView=touchControls()
#endif
        if game.system == .nds {
            let horizontal=UserDefaults.standard.string(forKey:"nw.play.nds.layout")=="side" || (UserDefaults.standard.string(forKey:"nw.play.nds.layout") != "stacked" && !portrait)
            let swapped=UserDefaults.standard.bool(forKey:"nw.play.nds.swap")
            let key="\(horizontal)-\(swapped)"
            if ndsDisplayKey != key {ndsDisplayKey=key;stylus.release();session?.ndsLayout(horizontal:horizontal,swapped:swapped)}
            stylus.frame=PlayNDSScreenLayout(viewport:screen.frame,horizontal:horizontal,swapped:swapped).touch
        }
        let top=safe.top+30
        for (index,button) in [back,pause,save,settings,study].enumerated(){
            let center=portrait ? CGPoint(x:safe.left+30+CGFloat(index)*(size.width-safe.left-safe.right-60)/4,y:top):
                CGPoint(x:index<3 ? safe.left+28+CGFloat(index)*52:size.width-safe.right-28-CGFloat(index-3)*52,y:top)
            button.frame=CGRect(x:center.x-23,y:center.y-23,width:46,height:46)
        }
        fps.frame=portrait ? CGRect(x:safe.left+30,y:safe.top+54,width:110,height:18):CGRect(x:safe.left+8,y:top+30,width:148,height:20)
#if NW_SHELL_CONTROLLERS
        if console == .ps1 {
            shellPad.reserved=padHidden ? [screen.frame,frames.chromeLeft,frames.chromeRight,frames.fastForward].filter{!$0.isEmpty} : []
        } else {
            shellPad.reserved=[screen.frame,frames.chromeLeft,frames.chromeRight,frames.fastForward,frames.padExclusion].filter{!$0.isEmpty}
        }
        if let chrome { view.bringSubviewToFront(chrome.view) }
#else
        view.bringSubviewToFront(study)
#endif
    }
    private func touchControls()->TouchControls {
        let s=view.safeAreaInsets
        return TouchControls(system:game.system,insets:NWStudyInsets(top:s.top,left:s.left,bottom:s.bottom,right:s.right)){[weak self] mask,source in
            if source=="keyboard"{if mask != 0{self?.showMSXKeyboard()};return}
            self?.session?.keys(mask,source:source)
        }
    }
    private func configure(_ button:UIButton,_ symbol:String,_ label:String,_ action:Selector){
        button.setImage(UIImage(systemName:symbol),for:.normal);button.tintColor = .white
        button.accessibilityLabel=label;button.addTarget(self,action:action,for:.touchUpInside);view.addSubview(button)
    }
    private func connectControllers(){
        for controller in pads{controller.extendedGamepad?.valueChangedHandler=nil}
        session?.releaseInputs()
#if NW_SHELL_CONTROLLERS
        shellPad.releaseAll();shellPad.reload()
        pads=GCController.controllers().filter(ShellPhysicalPads.isReal)
#else
        pads=GCController.controllers().filter{$0.extendedGamepad != nil}
#endif
        physical = !pads.isEmpty
#if NW_SHELL_CONTROLLERS
        if ShellPhysicalPads.keyboardHidesPad{physical=true}
#endif
        let profile=PlayHardwareProfile.load(game.system)
        let system=game.system,session=session
        for (index,controller) in pads.enumerated(){
            guard let pad=controller.extendedGamepad else{continue}
#if NW_SHELL_CONTROLLERS
            let turbo=ShellTurboLine{[weak pad] in if let pad{pad.valueChangedHandler?(pad,pad.buttonA)}},turboKeys=console.mask(console.turboKeys)
#endif
            pad.valueChangedHandler={[weak session] pad,_ in
                let n64 = system == .n64
                var mask = profile.mask(for:profile.pressed(pad,useStickAsDpad:!n64),system:system)
#if NW_SHELL_CONTROLLERS
                mask = turbo.filter(mask,keys:turboKeys)
#endif
                let analog = n64 ? CGPoint(x:CGFloat(pad.leftThumbstick.xAxis.value),y:-CGFloat(pad.leftThumbstick.yAxis.value)):nil
                if n64 {
                    let stick = pad.rightThumbstick
                    if stick.yAxis.value > profile.deadzone { mask |= 1024 }
                    if stick.yAxis.value < -profile.deadzone { mask |= 2048 }
                    if stick.xAxis.value < -profile.deadzone { mask |= 4096 }
                    if stick.xAxis.value > profile.deadzone { mask |= 8192 }
                }
                session?.keys(mask,source:"pad-\(index)",analog:analog)
            }
        }
        view.setNeedsLayout()
    }
    private func releaseTouch() {
#if NW_SHELL_CONTROLLERS
        shellPad.releaseAll()
#endif
        stylus.release()
    }
    @objc private func togglePause(){releaseTouch();paused.toggle();session?.pause("user",on:paused);pause.setImage(UIImage(systemName:paused ? "play":"pause"),for:.normal);fps.text=paused ? "Pausa":"— VI/s";framesAtSample=session?.frameCount ?? 0;lastTick=CFAbsoluteTimeGetCurrent()}
    @objc private func saveGame(){Task{do{try await session?.saveCheckpoint()}catch{showError(error.localizedDescription)}}}
    @objc private func configureController(){
        guard presentedViewController==nil else{return};session?.pause("settings",on:true)
#if NW_SHELL_CONTROLLERS
        shellPad.releaseAll()
        let host=UIHostingController(rootView:NavigationStack { ShellConsoleControllerSettings(console:console) }.onDisappear { [weak self] in self?.connectControllers();self?.session?.pause("settings",on:false) })
#else
        let host=UIHostingController(rootView:PlayGameControllerSettings(system:game.system){[weak self] in self?.connectControllers();self?.session?.pause("settings",on:false)})
#endif
        present(host,animated:true)
    }
    private func showMSXKeyboard(){
        guard presentedViewController==nil,game.system == .msx || game.system == .msx2 else{return}
        session?.pause("keyboard",on:true)
        let panel=UIHostingController(rootView:PlayMSXKeyboard{[weak self] commands in
            self?.dismiss(animated:true){self?.session?.pause("keyboard",on:false);self?.session?.typeKeys(commands)}
        })
        panel.modalPresentationStyle = .fullScreen;present(panel,animated:true)
    }
    @objc private func openStudy(){
        guard !studying,!closing,presentedViewController==nil,let session else{return};releaseTouch();studying=true
        Task{[self] in
            do{
                let image=try await session.captureForStudy()
                NWOpenStudyPresent(self,image){[weak self] in self?.studying=false;self?.session?.pause("study",on:false);self?.lastTick=CFAbsoluteTimeGetCurrent();self?.framesAtSample=self?.session?.frameCount ?? 0}
            }catch{studying=false;session.pause("study",on:false);showError(error.localizedDescription)}
        }
    }
    @objc private func closeGame(){
        guard !closing else{return};closing=true
        Task{
            do{try await session?.stop();cleanup();closed()}
            catch{closing=false;showError(error.localizedDescription)}
        }
    }
    private func cleanup(){
        releaseTouch()
#if NW_SHELL_CONTROLLERS
        if let shellSession { ShellSessionCenter.shared.end(shellSession) }
#endif
        for observer in observers{NotificationCenter.default.removeObserver(observer)};observers.removeAll()
        for pad in pads{pad.extendedGamepad?.valueChangedHandler=nil};pads.removeAll()
        NotificationCenter.default.post(name:Notification.Name("NWCollectionVisibilityChanged"),object:NSNumber(value:false))
    }
    func teardown(){
        cleanup();guard !closing else{return};closing=true
        let session=session;Task{try? await session?.stop()}
    }
    private func showError(_ text:String){
        guard presentedViewController==nil else{return}
        let alert=UIAlertController(title:game.title,message:text,preferredStyle:.alert)
        alert.addAction(UIAlertAction(title:"OK",style:.default){[weak self] _ in
            if self?.session == nil { self?.closed() }
        })
        present(alert,animated:true)
    }
#if targetEnvironment(simulator)
    private func runSimulatorProbeIfRequested(){
        let args=ProcessInfo.processInfo.arguments
        let firmwareBoot = game.system == .ps1 || game.system == .msx || game.system == .msx2
        let minimumFrames = firmwareBoot ? 600 : 120
        let requestedFrames = args.firstIndex(of: "--nw-unified-smoke-frames").flatMap { index in
            args.indices.contains(index + 1) ? Int(args[index + 1]) : nil
        } ?? minimumFrames
        guard !labStarted,let i=args.firstIndex(of:"--nw-unified-smoke-game"),i+1<args.count,args[i+1]==game.id,
              let session,session.frameCount >= min(1_800, max(minimumFrames, requestedFrames)) else{return}
        labStarted=true
        Task{[self] in
            let folder=FileManager.default.urls(for:.documentDirectory,in:.userDomainMask)[0]
            var receipt:[String:Any]=["system":game.system.rawValue,"game":game.id,"commercialGame":false,"restored":restore]
            do{
                if let buttonIndex=args.firstIndex(of:"--nw-unified-smoke-buttons"),args.indices.contains(buttonIndex+1){
                    for button in args[buttonIndex+1].split(separator:",").prefix(8).compactMap({UInt16($0)}){
                        session.keys(button,source:"simulator-probe")
                        _=session.advanceForTesting(4)
                        session.keys(0,source:"simulator-probe")
                        _=session.advanceForTesting(24)
                    }
                }
                let image=try await session.captureForStudy(),before=session.frameCount
                _=session.advanceForTesting(4);let parked=session.frameCount
                session.pause("study",on:false);_ = session.advanceForTesting(4);let advanced=session.frameCount
                session.pause("probe-complete",on:true)
                try await session.saveCheckpoint()
                guard let png=image.pngData(),let raw=image.cgImage?.dataProvider?.data else{throw LibraryFailure("Il probe non ha un’immagine.")}
                let pixels=raw as Data;var colors=Set<UInt32>()
                pixels.withUnsafeBytes{bytes in
                    let b=bytes.bindMemory(to:UInt8.self)
                    for p in stride(from:0,to:b.count-3,by:4){colors.insert(UInt32(b[p])|UInt32(b[p+1])<<8|UInt32(b[p+2])<<16)}
                }
                let hud=[back,pause,save,settings,study].map(\.frame)
#if NW_SHELL_CONTROLLERS
                let clear=[shellFrames.chromeLeft,shellFrames.chromeRight].allSatisfy{!$0.intersects(screen.frame)}
#else
                let clear=hud.allSatisfy{!$0.intersects(screen.frame)}
#endif
                var attached=screen.window != nil;var ancestor:UIView?=screen
                while let node=ancestor{if node.isHidden || node.alpha<0.01 || node.bounds.isEmpty{attached=false};ancestor=node.superview}
                let viewport=screen.convert(screen.bounds,to:nil)
                receipt.merge(["frames":before,"pauseStopsCore":parked==before,"resumeAdvancesCore":advanced>=parked+4,"uniqueColors":colors.count,"hudOutsideGame":clear,"visibleInWindow":attached,"viewport":[viewport.minX,viewport.minY,viewport.width,viewport.height],"resumeStateWritten":FileManager.default.fileExists(atPath:saves.appendingPathComponent("resume.state").path),"frameSHA256":SHA256.hash(data:png).map{String(format:"%02x",$0)}.joined(),"passed":parked==before && advanced>=parked+4 && colors.count>=4 && clear && attached]){_,new in new}
                try png.write(to:folder.appendingPathComponent("NWUnifiedSmoke-"+game.system.rawValue+".png"),options:.atomic)
            }catch{receipt["passed"]=false;receipt["error"]=error.localizedDescription}
            if let data=try? JSONSerialization.data(withJSONObject:nwJSONSafe(receipt),options:[.sortedKeys]){try? data.write(to:folder.appendingPathComponent("NWUnifiedSmoke-result.json"),options:.atomic)}
        }
    }
#endif
    isolated deinit{for observer in observers{NotificationCenter.default.removeObserver(observer)}}
}

#if NW_SHELL_CONTROLLERS
extension NWCollectionGameController {
    fileprivate func installShellChrome() {
        let adapter=ShellRetroSession(controller:self,console:console,title:game.title)
        shellSession=adapter
        let controller=ShellSessionChromeController(session:adapter)
        addChild(controller);controller.view.frame=view.bounds;view.addSubview(controller.view);controller.didMove(toParent:self)
        chrome=controller
        observers.append(NotificationCenter.default.addObserver(forName:UIApplication.willResignActiveNotification,object:nil,queue:.main){[weak adapter] _ in
            MainActor.assumeIsolated { if let adapter,!adapter.editingPad { adapter.pauseMenuVisible=true } }
        })
        ShellSessionCenter.shared.begin(adapter)
    }
    fileprivate func watchFirstImage(){
        shownImage=false
        cover.watch(ready:{[weak self] in self?.shownImage ?? true},holding:{[weak self] in
            guard let session=self?.shellSession else{return true}
            return session.pauseMenuVisible || session.editingPad
        })
    }
    fileprivate func menuPause(_ on:Bool){releaseTouch();session?.pause("menu",on:on);framesAtSample=session?.frameCount ?? 0;lastTick=CFAbsoluteTimeGetCurrent()}
    fileprivate func setEditing(_ on:Bool){
        releaseTouch();session?.pause("arrange",on:on);framesAtSample=session?.frameCount ?? 0;lastTick=CFAbsoluteTimeGetCurrent()
        shellPad.editing=on;view.setNeedsLayout()
    }
    fileprivate func studyFromChrome(){openStudy()}
    fileprivate func closeFromMenu(){closeGame()}
    fileprivate func reloadControls(){connectControllers();view.setNeedsLayout()}
    fileprivate func attachExternal(_ container:ShellExternalContainer?){
        if let externalScreen,externalScreen.superview !== container{externalScreen.removeFromSuperview();self.externalScreen=nil}
        if let container,externalScreen==nil{
            let mirror=UIImageView(image:screen.image);mirror.contentMode = .scaleAspectFit;mirror.layer.magnificationFilter = .nearest
            mirror.backgroundColor = .black;container.addSubview(mirror);externalScreen=mirror
            container.onLayout={[weak self] _ in MainActor.assumeIsolated{self?.layoutExternal()}}
        }
        chrome?.model.externalPlaceholder=externalScreen != nil && game.system != .nds
        screen.alpha=chrome?.model.externalPlaceholder == true ? 0:1
        layoutExternal()
    }
    private func layoutExternal(){
        guard let mirror=externalScreen,let container=mirror.superview as? ShellExternalContainer else{return}
        let aspect = game.system.rawValue == "ps1" ? game.system.aspect :
            screen.aspect(fallback:game.system.aspect)
        mirror.frame=container.fit(aspect:aspect)
    }
}

@MainActor
@Observable
final class ShellRetroSession: ShellEmulatorSession {
    @ObservationIgnored private weak var controller: NWCollectionGameController?
    let console: ShellConsole
    let title: String
    init(controller: NWCollectionGameController, console: ShellConsole, title: String) {
        self.controller = controller; self.console = console; self.title = title
    }
    var capabilities: ShellSessionCapabilities {
        let base: ShellSessionCapabilities = [.quickSave, .quickLoad, .saveSlots, .fastForward, .snapshot, .study, .arrangePad, .controllerSettings, .consoleSettings, .padToggle]
        return (controller?.coreSession?.discs.count ?? 0) > 1 ? base.union(.discChange) : base
    }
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
        set { ShellConsoleOptions(console: console).setPadVisible(newValue); controller?.view.setNeedsLayout() }
    }
    nonisolated static func load(_ problem: Int, _ console: ShellConsole) -> ShellStateLoad {
        if problem < 0 { return .no(.missingDisc(-problem)) }
        let hasBIOS = [ShellConsole.ws, .wsc, .msx, .msx2].contains(console)
        return ShellStateCheck.code(problem, otherGame: hasBIOS ? .changedGameOrBIOS : .changedGame)
    }
    func manualSlots(_ ready: @escaping @MainActor (ShellManualSlots?) -> Void) {
        guard let host = controller, let core = host.coreSession else { ready(nil); return }
        let files = ShellSaveConsoleLibrary.retroStateFiles(host.slotDirectory)
        ready(ShellManualSlots(files: files, save: { slot, done in
            Task { do { try await core.saveQuickState(slot: slot); done(true) } catch { done(false) } }
        }, load: { slot, done in Task { done((try? await core.loadQuickState(slot: slot)) ?? false) } },
            check: { [console] in Self.load(core.stateProblem($0), console) },
            failure: { [console] in Self.load(core.stateProblem($0), console).note ?? .unreadable },
            companions: { [files.url($0).appendingPathExtension("disc")] }, usualSize: 16 << 20))
    }
    func setFastForward(multiplier: Int, silent: Bool) { controller?.coreSession?.setSpeedMultiplier(multiplier) }
#if NW_TOOLS_DEV_IMPORT
    var devFrameCounter: UInt64? { controller?.coreSession?.frameCount }
#endif
    func quickSave(_ done: @escaping @MainActor (Bool) -> Void) {
        let core = controller?.coreSession
        Task { @MainActor in
            do { try await core?.saveQuickState(); done(core != nil) } catch { done(false) }
        }
    }
    func quickLoad(_ done: @escaping @MainActor (Bool) -> Void) {
        let core = controller?.coreSession
        Task { @MainActor in done((try? await core?.loadQuickState()) ?? false) }
    }
    func snapshot(_ done: @escaping @MainActor (UIImage?) -> Void) {
        let core = controller?.coreSession
        Task { @MainActor in done(await core?.currentFrame()) }
    }
    func study() { controller?.studyFromChrome() }
    func restart() {}
    func quit() { pauseMenuVisible = false; controller?.closeFromMenu() }
    func readFPS() -> ShellFPSReading {
        if pauseMenuVisible || editingPad { return .paused }
        guard let fps = controller?.latestFPS else { return .unavailable }
        let nominal = controller?.nominalRate ?? 0
        return .make(fps: fps, speedPercent: nominal > 1 ? fps / nominal * 100 : nil)
    }
    func sheet(_ kind: ShellSessionSheet) -> AnyView? {
        let target = controller
        switch kind {
        case .controls:
            return AnyView(NavigationStack { ShellConsoleControllerSettings(console: console) }.onDisappear { [weak target] in target?.reloadControls() })
        case .settings:
            guard let system = GameSystem(rawValue: console.rawValue) else { return nil }
            return AnyView(ShellSheetFrame(title: LocalizedStringKey(console.title)) {
                ShellForm {
                    ShellRetroMappingSection(system: system)
                    if system == .nds { ShellNDSScreensSection() }
                }
            }.onDisappear { [weak target] in target?.reloadControls() })
        case .disc:
            guard let core = controller?.coreSession, core.discs.count > 1 else { return nil }
            return AnyView(ShellRetroDiscPicker(count: core.discs.count, current: core.currentDisc) { [weak self] number in
                core.changeDisc(number)
                self?.pauseMenuVisible = false
            })
        default:
            return nil
        }
    }
    func resetPadArrangement(landscape: Bool) {
        ShellPadCustom.reset(landscape: landscape, layout: ShellConsoleOptions(console: console).layout, console: console)
    }
    func attachExternal(_ container: ShellExternalContainer?) { controller?.attachExternal(container) }
    func applyThermal(_ mode: ShellThermal.Mode) {}
}

extension ShellRetroSession: ShellDiagnosticsGameSource {
    var diagnosticsGameID: String? { nil }
    var diagnosticsGameFile: URL? { controller?.diagnosticsGameFile }
}
extension NWCollectionGameController {
    var diagnosticsGameFile: URL { rom }
}
struct ShellRetroDiscPicker: View {
    let count: Int
    let current: Int
    let choose: (Int) -> Void
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        ShellSheetFrame(title: "Cambia disco") {
            ShellForm {
                Section {
                    ForEach(1...count, id: \.self) { number in
                        Button {
                            dismiss()
                            choose(number)
                        } label: {
                            ShellValueRow { Label(L("Disco %ld", number), systemImage: "opticaldisc") } value: {
                                if number == current { Text("Nel lettore") }
                            }
                        }
                        .disabled(number == current)
                    }
                } footer: {
                    ShellFootnote(L("Il lettore resta aperto per circa un secondo, come sulla console. Salvataggi e scheda di memoria sono gli stessi per tutti i dischi."))
                }
            }
        }
    }
}

#endif
