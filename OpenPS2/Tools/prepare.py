#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import shutil,subprocess,json,plistlib
R=Path(__file__).resolve().parents[1];V=R/'Vendor/ARMSX2';I=V/'platforms/ios'
import sys
if '--switch' in sys.argv and sys.argv[sys.argv.index('--switch')+1:sys.argv.index('--switch')+2]==['off']:
    raise SystemExit('prepare.py: the no-Switch variant is not wired here yet')
subprocess.run(['python3',str(R/'Tools/license_manifest.py')],check=True)
if (R.parent/'GameLauncher/Sources/Design/PlayHome.swift').is_file():
    subprocess.run(['python3',str(R.parent/'UnifiedLauncher/Tools/prepare_native.py')],check=True)
for d in ['Generated','Resources','CMake']:(R/d).mkdir(exist_ok=True)
if not (R.parent/'Study/Sources/NWGameTextRecognition.swift').exists():
    for name in ['Generated/WayfinderRootView.swift','Generated/WayfinderGameScreenView.swift','Generated/WayfinderGamepadSettingsView.swift','Generated/NWOpenStudy.mm','Generated/NWJapaneseStudyText.swift','Generated/NWArchive.m','Resources/Info.plist.in','CMake/DocumentTypes.cmake','Vendor/libarchive/COPYING','Vendor/xz/COPYING.0BSD']:
        assert (R/name).exists(), 'Incomplete source snapshot: '+name
    for name in ['NWArchive.xcframework','NWLZMA.xcframework']:
        source=R.parent/'OpenPlayer/Vendor'/name
        assert source.is_dir(),'Build the archive libraries first: python3 OpenPlayer/Tools/build_archives.py'
        shutil.copytree(source,R/'Vendor'/name,dirs_exist_ok=True)
    print('Using the included source and resource snapshots.')
    raise SystemExit(0)

for name in ['NWOpenStudy.h','NWWayfinderLayout.h','NWOpenWordDetails.swift']:
 src=R.parent/'OpenPlayer/Sources'/name
 if not src.exists():assert (R/'Generated'/name).exists();continue
 text=src.read_text().replace('#import <Vision/Vision.h>','#import <Vision/Vision.h>\n#import <GameController/GameController.h>').replace('"NWOpenPlayer-Swift.h"','"ARMSX2iOS-Swift.h"').replace('?: @"PSP"','?: @"PS2"')
 if name=='NWOpenStudy.h':text=text.replace('void NW','FOUNDATION_EXPORT void NW')
 (R/'Generated'/name).write_text(text)
from swift_comments import copy_without_comments
for name in ['NWJapaneseStudyText.swift','NWGameTextRecognition.swift','NWStudyTextGeometry.swift']:
    copy_without_comments(R.parent/'Study/Sources'/name,R/'Generated'/name)
for name in ['WayfinderCompass.png']:
 shutil.copy2(R.parent/'OpenPlayer/Resources'/name,R/'Resources'/name)
shutil.copytree(R.parent/'OpenPlayer/Resources/WayfinderAssets.xcassets',R/'Resources/WayfinderAssets.xcassets',dirs_exist_ok=True)
shutil.copy2(V/'COPYING.GPLv3',R/'Resources/GPL-3.0.txt')
source=(I/'Swift/App/RootView.swift').read_text()
source=source.replace('@State private var showBootSplash = !AppState.shared.automaticGameStartupPending','@State private var showBootSplash = false')
source=source.replace('                MenuTabView(','                NWWayfinderMenu(',1)
needle='''                            gameplayHelpBanner.content != nil
                                && menuControllerInput.hasConnectedController
                    )'''
assert needle in source
source=source.replace('@State private var menuControllerInput = MenuControllerInputRouter()', '@State private var menuControllerInput = MenuControllerInputRouter()\n    @State private var nwPSPVisible=false')
source=source.replace('private var menuScreenActive: Bool {', 'private var menuScreenActive: Bool {\n        if nwPSPVisible{return false}')
source=source.replace('        .onChange(of: menuScreenActive) { _, active in', '        .onReceive(NotificationCenter.default.publisher(for:Notification.Name("NWPSPVisibilityChanged"))){event in\n            nwPSPVisible=(event.object as? NSNumber)?.boolValue ?? false\n            if nwPSPVisible{menuControllerInput.stop()}else{menuControllerInput.start();menuControllerInput.setMenuActive(menuScreenActive)}\n        }\n        .onChange(of: menuScreenActive) { _, active in')
(R/'Generated/WayfinderRootView.swift').write_text('// SPDX-License-Identifier: GPL-3.0-or-later\n'+source)
bridge=(I/'Bridge/ARMSX2-Bridging-Header.h').read_text()+'\n#import "NWOpenStudy.h"\n#import "NWPS2Study.h"\n#import "NWPSPEngine.h"\n#import "NWJIT.h"\n#if __has_include("NWCollectionCore.h")\n#import "NWCollectionCore.h"\n#endif\n#if __has_include("NWSideloadJIT.h")\n#import "NWSideloadJIT.h"\n#endif\n'
import sys
sys.path.insert(0,str(R.parent/'UnifiedLauncher/Tools'))
from collection_routing import adapt as adapt_collection_routing
source=adapt_collection_routing(source)
(R/'Generated/WayfinderRootView.swift').write_text('// SPDX-License-Identifier: GPL-3.0-or-later\n'+source)
(R/'Generated/Wayfinder-Bridging-Header.h').write_text(bridge+'\n#import "NWArchive.h"\n#import "NWArchiveTree.h"\n')
p=I/'scripts/build-ios-core.sh';source=p.read_text().replace('-DARMSX2_IOS_DSYM=ON','-DARMSX2_IOS_DSYM=OFF\n\t-DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON');source=__import__('re').sub(r'(\"\$CORE\" --target armsx2_core_libs)(?: --parallel 2)*',r'\1 --parallel 2',source);p.write_text(source)
p=I/'CMakeLists.txt';source=p.read_text();line='\ninclude("${CMAKE_CURRENT_SOURCE_DIR}/../../../../CMake/Integrate.cmake")\n'
source=source.replace('\ninclude("'+str(R/'CMake/Integrate.cmake')+'")\n','\n')
if line not in source:p.write_text(source+line)
info=plistlib.loads((I/'Info.plist.in').read_bytes());info['CFBundleShortVersionString']='1.0.1';info['CFBundleVersion']='185';info['CFBundleIcons']={'CFBundlePrimaryIcon':{'CFBundleIconName':'WayfinderIcon'}};info.pop('CFBundleIconFiles',None);info['NSLocalNetworkUsageDescription']="Serve solo ed esclusivamente per AirPlay e la condivisione dello schermo: la TV riceve dall'iPhone il video e l'audio del gioco tramite la rete Wi-Fi.";info['NSAppTransportSecurity']={'NSAllowsLocalNetworking':True};info['NSCameraUsageDescription']="Serve solo quando un gioco usa la fotocamera della console (PSP, PS Vita, EyeToy per PS2): l'immagine arriva al gioco, non viene mai salvata né inviata.";info['NSMicrophoneUsageDescription']="Serve solo quando un gioco usa il microfono della console (ad esempio i giochi PSP e PS Vita con comandi vocali): l'audio arriva al gioco, non viene mai registrato né inviato.";info['NSLocationWhenInUseUsageDescription']="Serve solo ai giochi PSP che usano l'accessorio GPS: la posizione arriva al gioco mentre lo usi e non viene mai salvata né inviata.";info['NSMotionUsageDescription']='Serve per i comandi di movimento (giroscopio e accelerometro) nei giochi che li usano e, se la attivi, per controllare lo stick inclinando il telefono.';info['NSPhotoLibraryAddUsageDescription']='Serve solo quando scegli di salvare uno screenshot di gioco nella libreria Foto.';info['NSBluetoothAlwaysUsageDescription']='Serve solo per collegare i controller di gioco Bluetooth: i comandi arrivano al gioco e nulla viene salvato né inviato.'
info.pop('LSApplicationQueriesSchemes',None)
info['CFBundleLocalizations']=[l for l in info['CFBundleLocalizations'] if l in {l for s in json.loads((R/'Resources/InfoPlist.xcstrings').read_text())['strings'].values() for l in s.get('localizations',{})}]
info['ITSAppUsesNonExemptEncryption']=False
info['UIRequiredDeviceCapabilities']=['arm64','iphone-ipad-minimum-performance-a12']
if isinstance(info.get('CFBundleIcons~ipad'),dict):info['CFBundleIcons~ipad'].pop('CFBundleAlternateIcons',None)
info['NWEngineProfile']='@NW_PLAYER_ENGINE_PROFILE@'
info['CFBundleName']='@ARMSX2_DISPLAY_NAME@'
info['NWAppName']='NW-Emuji'
info['WKAppBoundDomains']=['www.nihongowayfinder.com']
info['LSApplicationCategoryType']='public.app-category.games'
info['UIAppFonts']=['SourceSerif4-Regular.ttf']
info.pop('UIUserInterfaceStyle',None)
info['CFBundleURLTypes']=[{'CFBundleURLName':'NW-Emuji','CFBundleURLSchemes':['nwplay','nwpsp','nwps2']}]
import document_types
problems=document_types.check()
assert not problems,'document types differ from the importers:\n  '+'\n  '.join(problems)
(R/'CMake/DocumentTypes.cmake').write_text(document_types.cmake())
for key in ['UTImportedTypeDeclarations','UTExportedTypeDeclarations']:info.pop(key,None)
info['CFBundleDocumentTypes']='@NW_DOCUMENT_TYPES_PLIST@'
info['UTImportedTypeDeclarations']='@NW_IMPORTED_TYPES_PLIST@'
info['UTExportedTypeDeclarations']='@NW_EXPORTED_TYPES_PLIST@'
info['LSSupportsOpeningDocumentsInPlace']=True
info['UISupportsDocumentBrowser']=False
info['UIRequiresFullScreen']=False
info['UISupportedInterfaceOrientations~ipad']=['UIInterfaceOrientationPortrait','UIInterfaceOrientationPortraitUpsideDown','UIInterfaceOrientationLandscapeLeft','UIInterfaceOrientationLandscapeRight']
text=plistlib.dumps(info).decode();anchor='\t<key>NWEngineProfile</key>\n';assert text.count(anchor)==1
for name in ['NW_DOCUMENT_TYPES_PLIST','NW_IMPORTED_TYPES_PLIST','NW_EXPORTED_TYPES_PLIST']:
    placeholder='\t<string>@'+name+'@</string>\n';assert text.count(placeholder)==1
    text=text.replace(placeholder,'\t<array>\n@'+name+'@\t</array>\n')
(R/'Resources/Info.plist.in').write_text(text.replace(anchor,'\t<key>NWDecryptedOnly</key>\n\t<@NW_DECRYPTED_ONLY_PLIST@/>\n\t<key>NWSwitch</key>\n\t<@NW_SWITCH_PLIST@/>\n'+anchor))
print('Prepared the PS2 app sources.')

p=I/'Runtime/SceneDelegate.mm';text=p.read_text()
marker='    ARMSX2ApplyJITScriptProtocol("start-vm-thread");'
if 'DarwinMisc::iPSX2_FORCE_EE_INTERP = 1;' not in text:
    text=text.replace(marker,marker+'\n    DarwinMisc::iPSX2_FORCE_EE_INTERP = 1;')
    p.write_text(text)
from jit_policy import apply as apply_jit_policy
apply_jit_policy(R)
from store_policy import apply as apply_store_policy
apply_store_policy(R)
from nojit_policy import apply as apply_nojit_policy
apply_nojit_policy(R)
from frontend_policy import apply as apply_frontend_policy
apply_frontend_policy(R)
p=I/'Swift/Controls/ControllerGlyphs.swift';text=p.read_text()
if 'wayfinderFaceLetter' not in text and 'wayfinderFaceKind' not in text:
    needle='    var body: some View {\n        if skin == .crispVector {'
    replacement='''    private var wayfinderFaceLetter:String? {
        if fileName.contains("cross_button"){return "A"}
        if fileName.contains("circle_button"){return "B"}
        if fileName.contains("square_button"){return "X"}
        if fileName.contains("triangle_button"){return "Y"}
        return nil
    }
    var body: some View {
        if let letter=wayfinderFaceLetter {
            ZStack {
                Circle().fill(LinearGradient(colors:[Color(red:0.82,green:0.76,blue:0.94).opacity(0.38),Color(red:0.96,green:0.80,blue:0.86).opacity(0.20)],startPoint:.topLeading,endPoint:.bottomTrailing))
                Circle().stroke(fallbackColor.opacity(0.55),lineWidth:1.2)
                Text(letter).font(.custom("Georgia-Bold",size:fallbackFontSize)).foregroundStyle(fallbackColor)
            }
        } else if skin == .crispVector {'''
    assert needle in text;text=text.replace(needle,replacement,1);p.write_text(text)

for name in ['NWArchive.xcframework','NWLZMA.xcframework']:
    source=R.parent/'OpenPlayer/Vendor'/name
    if source.exists():shutil.copytree(source,R/'Vendor'/name,dirs_exist_ok=True)
for name in ['libarchive','xz']:
    source=R.parent/'GameLauncher/Vendor'/name
    if source.exists() and not (R/'Vendor'/name).exists():shutil.copytree(source,R/'Vendor'/name,ignore=shutil.ignore_patterns('.git','build','Build'))
archive=(R.parent/'GameLauncher/Sources/Library/NWArchive.m').read_text()
archive=archive.replace('@[@"gb",@"gbc",@"gba",@"sfc",@"smc",@"nes",@"sms",@"gg"]','@[@"iso",@"cso",@"chd",@"pbp",@"elf",@"img",@"bin",@"cue",@"mdf",@"zso",@"rom",@"rom0",@"rom1",@"rom2",@"erom",@"nvm",@"mec"]')
archive=archive.replace('128*1024*1024','(9ll*1024*1024*1024)').replace('32*1024*1024','(9ll*1024*1024*1024)').replace('32ull*1024*1024','9ull*1024*1024*1024').replace('512ull*1024*1024','16ull*1024*1024*1024').replace('512 MB','64 GB')
import sys
sys.path.insert(0,str(R.parent/'OpenPlayer/Tools'))
from archive_source import adapt_archive
archive=adapt_archive(archive,68719476736,68719476736)
archive=archive.replace('#include <xlocale.h>\n','#include <xlocale.h>\n#include <sys/mount.h>\n',1)
room_function='''static uint64_t NWArchiveRoom(NSURL *directory) {
    struct statfs volume;
    uint64_t room=statfs(directory.fileSystemRepresentation,&volume)==0?(uint64_t)volume.f_bavail*(uint64_t)volume.f_bsize:0;
    NSNumber *important=[directory resourceValuesForKeys:@[NSURLVolumeAvailableCapacityForImportantUsageKey] error:nil][NSURLVolumeAvailableCapacityForImportantUsageKey];
    return MAX(room,important?important.unsignedLongLongValue:0);
}
'''
assert archive.count('@implementation NWArchiveReader\n')==1
archive=archive.replace('@implementation NWArchiveReader\n',room_function+'@implementation NWArchiveReader\n',1)
room_check='''        if(cartridge || disc) {
            if(declared>0 && NWArchiveRoom(directory)<(uint64_t)declared+536870912ull){failure=@"Spazio libero insufficiente per estrarre l'archivio. Libera spazio sul dispositivo e riprova.";break;}
'''
assert archive.count('        if(cartridge || disc) {\n')==1
archive=archive.replace('        if(cartridge || disc) {\n',room_check,1)
archive=archive.replace('@"mec"] containsObject:extension]', '@"mec",@"cci",@"cxi",@"app",@"3dsx",@"vpk",@"wua",@"wuhb",@"rvz",@"wia",@"gcm",@"gcz",@"ciso",@"dol",@"3ds",@"nup",@"znup",@"nro",@"nso"] containsObject:extension]')
(R/'Generated/NWArchive.m').write_text('// SPDX-License-Identifier: GPL-3.0-or-later\n'+archive)
shutil.copy2(R.parent/'GameLauncher/Sources/Library/NWArchive.h',R/'Generated/NWArchive.h')
import runpy
runpy.run_path(str(R/'Tools/archive_progress.py'))['adapt'](R)
generated=(R/'Generated/NWArchive.m').read_text()
write_check='''            if(output && progress)progress.completedUnitCount+=(int64_t)count;
            if(output && (bytes>>26)!=((bytes-(uint64_t)count)>>26)) {
                if(NWArchiveRoom(directory)<536870912ull) {
                    failure=@"Spazio libero insufficiente per estrarre l'archivio. Libera spazio sul dispositivo e riprova.";break;
                }
            }
'''
assert generated.count('            if(output && progress)progress.completedUnitCount+=(int64_t)count;\n')==1
generated=generated.replace('            if(output && progress)progress.completedUnitCount+=(int64_t)count;\n',write_check,1)
(R/'Generated/NWArchive.m').write_text(generated)
from localized_messages import objc_failures
p=R/'Generated/NWArchive.m';p.write_text(objc_failures(p.read_text()))
for name in ['libarchive-BSD.txt','XZ-0BSD.txt']:shutil.copy2(R.parent/'GameLauncher/Resources'/name,R/'Resources'/name)
shutil.copy2(R.parent/'OpenPlayer/Tools/build_archives.py',R/'Tools/build_archives.py')
p=R/'Generated/Wayfinder-Bridging-Header.h'
if '#import "NWArchive.h"' not in p.read_text():p.write_text(p.read_text()+'\n#import "NWArchive.h"\n')
if '#import "NWArchiveTree.h"' not in p.read_text():p.write_text(p.read_text()+'#import "NWArchiveTree.h"\n')

source=(I/'Swift/Gameplay/GameScreenView.swift').read_text()
needle='''            Group {
                if isLandscape {'''
replacement='''            Group {
                if externalControllerConnected && settings.autoHideVirtualPadWhenControllerConnected {
                    wayfinderPhysicalControllerSurface(geo:geo,screen:screen)
                } else if isLandscape {'''
assert source.count(needle)==1
source=source.replace(needle,replacement,1)
needle='    // MARK: - Layout Views\n'
replacement='''    private func wayfinderPhysicalControllerSurface(geo:GeometryProxy,screen:CGSize)->some View {
        let insets=UIEdgeInsets(top:geo.safeAreaInsets.top,left:geo.safeAreaInsets.leading,bottom:geo.safeAreaInsets.bottom,right:geo.safeAreaInsets.trailing)
        let frame=NWWayfinderPS2ControllerLayout.viewport(screen,insets:insets)
        return ZStack(alignment:.topLeading){
            Color.black
            PhoneGameSurface().frame(width:frame.width,height:frame.height)
                .position(x:frame.midX,y:frame.midY)
                .accessibilityElement(children:.ignore)
                .accessibilityLabel(Text("Game display"))
                .accessibilityAddTraits(.isImage)
            menuButton().position(x:NWWayfinderGameLayout(screen,insets,4/3,true).menu.midX,y:NWWayfinderGameLayout(screen,insets,4/3,true).menu.midY)
                .gameplayLaunchChrome(visible:appState.gameplayLaunchControlsVisible)
        }.ignoresSafeArea()
    }

'''+needle
assert needle in source;source=source.replace(needle,replacement,1)
needle='''                    let padInsets = landscapePadInsets(geo, screen: screen)
                    // Landscape: full-screen layout so pad coordinates match the layout editor.'''
replacement='''                    let padInsets = landscapePadInsets(geo, screen: screen)
                    let nwInsets=UIEdgeInsets(top:geo.safeAreaInsets.top,left:geo.safeAreaInsets.leading,bottom:geo.safeAreaInsets.bottom,right:geo.safeAreaInsets.trailing)
                    let nwFrame=NWWayfinderPS2ControllerLayout.viewport(screen,insets:nwInsets)'''
assert source.count(needle)==1;source=source.replace(needle,replacement,1)
needle='''                        PhoneGameSurface()
                            .onTapGesture'''
replacement='''                        PhoneGameSurface()
                            .frame(width:nwFrame.width,height:nwFrame.height)
                            .position(x:nwFrame.midX,y:nwFrame.midY)
                            .onTapGesture'''
assert source.count(needle)==1;source=source.replace(needle,replacement,1)
needle='''                        menuButtonOverlay(isLandscape: true)
                            .padding(padInsets)'''
replacement='''                        Group {
                            if !menuButtonHidden || menuButtonRevealed {
                                menuButton()
                                    .position(x:NWWayfinderGameLayout(screen,nwInsets,4/3,false).menu.midX,y:NWWayfinderGameLayout(screen,nwInsets,4/3,false).menu.midY)
                            }
                        }'''
assert source.count(needle)==1;source=source.replace(needle,replacement,1)
needle='''                    VStack(spacing: 0) {
                        // The deck ignores the bottom inset, so it runs to the foot of the window.
                        let deckHeight = screen.height - geo.safeAreaInsets.top'''
replacement='''                    VStack(spacing: 0) {
                        Color.black.frame(height:72)
                        let deckHeight = max(0,screen.height - geo.safeAreaInsets.top - 72)'''
assert source.count(needle)==1;source=source.replace(needle,replacement,1)
needle='''                    .overlay(alignment: .topTrailing) {
                        if !menuButtonHidden || menuButtonRevealed {
                            menuButtonCluster()
                                .padding(.top, 8)
                                .padding(.trailing, 4)'''
replacement='''                    .overlay(alignment: .topLeading) {
                        if !menuButtonHidden || menuButtonRevealed {
                            menuButton()
                                .padding(.top, 8)
                                .padding(.leading, 8)'''
assert source.count(needle)==1;source=source.replace(needle,replacement,1)
needle='        .overlay {\n            runtimeQuickMenuOverlay\n        }'
assert needle in source
source=source.replace(needle,'        .overlay {\n            if overlayRoute == .hidden { NWPS2StudyRail() }\n        }\n'+needle,1)
(R/'Generated/WayfinderGameScreenView.swift').write_text('// SPDX-License-Identifier: GPL-3.0-or-later\n'+source)
source=(I/'Swift/Controls/GamepadSettingsView.swift').read_text()
for old,new in [('"Cross"','"A · inferiore"'),('"Circle"','"B · destro"'),('"Square"','"X · sinistro"'),('"Triangle"','"Y · superiore"'),('"A / Cross"','"A · inferiore"'),('"B / Circle"','"B · destro"'),('"X / Square"','"X · sinistro"'),('"Y / Triangle"','"Y · superiore"'),('"Guide / PS"','"Home"')]:source=source.replace(old,new)
source=source.replace('.font(.body)', '.font(.custom("Georgia",size:16))').replace('.font(.caption)', '.font(.custom("Georgia",size:12))').replace('.font(.footnote)', '.font(.custom("Georgia",size:13))')
(R/'Generated/WayfinderGamepadSettingsView.swift').write_text('// SPDX-License-Identifier: GPL-3.0-or-later\n'+source)
from controller_art import prepare_controller
prepare_controller(R)
from source_comments import clean_tree
clean_tree(R/'Generated')
