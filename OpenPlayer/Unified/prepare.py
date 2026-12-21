#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
R=Path(__file__).resolve().parents[1];U=R/'Unified';G=U/'Generated';G.mkdir(exist_ok=True)
if (R.parent/'GameLauncher/Sources/Player/ControllerLayout.swift').exists():
 import sys
 sys.path.insert(0,str(R/'Tools'))
 from controller_art import prepare_controller
 prepare_controller(R)

def _read_vendor(path):
 with path.open(newline='') as file:return file.read()
def _write_vendor(path,text):
 with path.open('w',newline='') as file:file.write(text)

for name in ['NWOpenPlayer.mm','NWWayfinderLayout.h','NWOpenWordDetails.swift','NWOpenOCR.swift','ControllerSupport.swift','NWPSPSettings.swift','NWPSPBootPolicy.h','NWPSPNativeSettings.h','NWPSPNativeSettings.mm','NWPSPPresentationPolicy.h']:
 text=(R/'Sources'/name).read_text().replace('NWOpenPlayer-Swift.h','NWPSPModule-Swift.h')
 if name=='NWOpenPlayer.mm':
  text=text[:text.index('@interface NWOpenBootstrap:')]+(U/'Embedded.inc').read_text()
  text=text.replace('UIViewController *host=self.host;if(!host){','UIViewController *host=self.host;if(!host){')
 text=text.replace('NWOpen','NWPSPOpen').replace('NWArchive','NWPSPArchive').replace('"NWPSPArchive.h"','"NWArchive.h"')
 (G/name).write_text(text)
for name in ['NWArchive.h','NWArchive.m']:
 (G/name).write_text((R/'Generated'/name).read_text().replace('NWArchive','NWPSPArchive').replace('"NWPSPArchive.h"','"NWArchive.h"'))
p=R/'Vendor/ppsspp/CMakeLists.txt';text=_read_vendor(p)
needle='add_executable(${TargetBin} MACOSX_BUNDLE ${NativeAssets} ${BigFontAssets} ${UIImages} ${AssetCatalog} ${SHADER_FILES} ${THEME_FILE} ${DEBUGGER_FILES} ${WEB_UPLOAD_FILES} ${FLASH0_FILES} ${LANG_FILES} ${NativeAppSource} "ios/Launch Screen.storyboard")'
if 'NW_UNIFIED_ENGINE' not in text:
 assert needle in text
 text=text.replace(needle,'if(NW_UNIFIED_ENGINE)\n                add_library(${TargetBin} SHARED ${NativeAssets} ${NativeAppSource})\n            else()\n                '+needle+'\n            endif()',1)
 text=text.replace('# packaging and code signing\nif(IOS AND NOT LIBRETRO)','# packaging and code signing\nif(IOS AND NOT LIBRETRO AND NOT NW_UNIFIED_ENGINE)',1)
 _write_vendor(p,text)

p=R/'Vendor/ppsspp/UI/GameSettingsScreen.cpp';text=_read_vendor(p)
if 'NWPSPObserveNativeSettingsSave' not in text:
 needle='\tif (!g_Config.Save("GameSettingsScreen::onFinish")) {'
 assert needle in text
 text=text.replace(needle,''' const bool nativeSettingsSaved = g_Config.Save("GameSettingsScreen::onFinish");
#if defined(NW_WAYFINDER_PRESENTATION)
 extern void NWPSPObserveNativeSettingsSave(bool);
 NWPSPObserveNativeSettingsSave(nativeSettingsSaved);
#endif
 if (!nativeSettingsSaved) {''',1)
 _write_vendor(p,text)

p=R/'Vendor/ppsspp/ios/iOSCoreAudio.mm';text=_read_vendor(p)
if 'NWPSPAudioTapped' not in text:
 needle='\t\tNativeMix(output, inNumberFrames, SAMPLE_RATE, nullptr);\n'
 assert needle in text
 text=text.replace(needle,needle+'#if defined(NW_WAYFINDER_PRESENTATION)\n\t\textern void NWPSPAudioTapped(short *output, unsigned frames, unsigned rate, unsigned long long hostTime);\n\t\tNWPSPAudioTapped(output, inNumberFrames, SAMPLE_RATE, inTimeStamp ? inTimeStamp->mHostTime : 0);\n#endif\n',1)
 _write_vendor(p,text)

p=R/'Vendor/ppsspp/GPU/Common/PresentationCommon.cpp';text=_read_vendor(p)
if 'NWPSPComposeDisplay' not in text:
 text=text.replace('#include <algorithm>','#include <algorithm>\n#if defined(NW_WAYFINDER_PRESENTATION)\n#include "NWPSPPresentationPolicy.h"\n#endif',1)
 needle='void CalculateDisplayOutputRect(const DisplayLayoutConfig &config, FRect *rc, float origW, float origH, const FRect &screenFrame, int rotation, DeviceOrientation outputOrientation) {'
 assert needle in text
 text=text.replace(needle,needle.replace('&config','&storedConfig')+'''
#if defined(NW_WAYFINDER_PRESENTATION)
 const auto config = NWPSPComposeDisplay(storedConfig);
#else
 const auto &config = storedConfig;
#endif
''',1)
 _write_vendor(p,text)
p=R/'Vendor/ppsspp/GPU/Common/PresentationCommon.cpp';text=_read_vendor(p)
if 'NWPSPRecordOutputRect' not in text:
 start=text.index('void CalculateDisplayOutputRect(const DisplayLayoutConfig &storedConfig')
 end=text.index('\n}\n',start)
 text=text[:end]+'''\n#if defined(NW_WAYFINDER_PRESENTATION)
 NWPSPRecordOutputRect(rc->x, rc->y, rc->w, rc->h, g_display.pixel_xres, g_display.pixel_yres, rotation);
#endif
'''+text[end:]
 _write_vendor(p,text)

p=R/'Vendor/ppsspp/GPU/Common/PresentationCommon.cpp';text=_read_vendor(p)
if 'NWPSPConstrainOutputRect' not in text:
 needle=' NWPSPRecordOutputRect(rc->x, rc->y, rc->w, rc->h, g_display.pixel_xres, g_display.pixel_yres, rotation);'
 assert text.count(needle)==1
 text=text.replace(needle,' NWPSPConstrainOutputRect(rc->x, rc->y, rc->w, rc->h, g_display.pixel_xres, g_display.pixel_yres);\n'+needle,1)
 _write_vendor(p,text)


p=R/'Vendor/ppsspp/GPU/Common/PresentationCommon.cpp';text=_read_vendor(p)
if 'nwPrimaryOutput' not in text:
 old=' const auto config = NWPSPComposeDisplay(storedConfig);'
 assert text.count(old)==1
 text=text.replace(old,""" const bool nwPrimaryOutput = screenFrame.x == 0.0f && screenFrame.y == 0.0f && (int)screenFrame.w == g_display.pixel_xres && (int)screenFrame.h == g_display.pixel_yres;
 const auto config = nwPrimaryOutput ? NWPSPComposeDisplay(storedConfig) : storedConfig;""",1)
 old=""" NWPSPConstrainOutputRect(rc->x, rc->y, rc->w, rc->h, g_display.pixel_xres, g_display.pixel_yres);
 NWPSPRecordOutputRect(rc->x, rc->y, rc->w, rc->h, g_display.pixel_xres, g_display.pixel_yres, rotation);"""
 assert text.count(old)==1
 text=text.replace(old,""" if (nwPrimaryOutput) {
  NWPSPConstrainOutputRect(rc->x, rc->y, rc->w, rc->h, g_display.pixel_xres, g_display.pixel_yres);
  NWPSPRecordOutputRect(rc->x, rc->y, rc->w, rc->h, g_display.pixel_xres, g_display.pixel_yres, rotation);
 }""",1)
 _write_vendor(p,text)

p=R/'Vendor/ppsspp/GPU/Common/PresentationCommon.cpp';text=_read_vendor(p)
if 'NWPSPRenderZoom' not in text:
 old='\tint zoom = g_Config.iInternalResolution;\n\tif (zoom == 0 || firstSSAAFilterLevel >= 2) {'
 assert text.count(old)==1
 text=text.replace(old,'#if defined(NW_WAYFINDER_PRESENTATION)\n\tint zoom = NWPSPRenderZoom(g_Config.iInternalResolution);\n#else\n\tint zoom = g_Config.iInternalResolution;\n#endif\n\tif (zoom == 0 || firstSSAAFilterLevel >= 2) {',1)
 _write_vendor(p,text)

p=R/'Vendor/ppsspp/UI/GamepadEmu.cpp';text=_read_vendor(p)
if 'NWPSPHideNativeTouch' not in text:
 pos=text.index('#include ')
 text=text[:pos]+'#if defined(NW_WAYFINDER_PRESENTATION)\n#include "NWPSPPresentationPolicy.h"\n#endif\n'+text[pos:]
 needle='if (!g_Config.bShowTouchControls) {'
 assert needle in text
 text=text.replace(needle,'''if (!g_Config.bShowTouchControls
#if defined(NW_WAYFINDER_PRESENTATION)
 || NWPSPHideNativeTouch()
#endif
 ) {''',1)
 _write_vendor(p,text)
p=R/'Vendor/ppsspp/Common/UI/PopupScreens.h';text=_read_vendor(p)
if 'PrepareNativeChoices' not in text:
 needle='\tint NumChoices() const { return numChoices_; }'
 assert needle in text
 text=text.replace(needle,needle+'''
 void PrepareNativeChoices() {
  if (!callbackExecuted_ && preOpenCallback_) { preOpenCallback_(this); callbackExecuted_ = true; }
 }
 std::string_view NativeChoiceText(int index) const { return TranslateChoice(index); }
''',1)
 _write_vendor(p,text)
p=R/'Vendor/ppsspp/Common/UI/PopupScreens.cpp';text=_read_vendor(p)
needle='''\tif (!callbackExecuted_ && preOpenCallback_) {
\t\tpreOpenCallback_(this);
\t\tcallbackExecuted_ = true;
\t}'''
if needle in text:
 text=text.replace(needle,'\tPrepareNativeChoices();',1)
 _write_vendor(p,text)
p=R/'Vendor/ppsspp/ios/main.mm';text=_read_vendor(p)
if 'NWPSPEmbeddedInitialize' not in text:
 text=text.replace('int main(int argc, char *argv[]) {','#if defined(NW_UNIFIED_ENGINE)\nextern "C" void NWPSPEmbeddedInitialize(void) {\n    TimeInit();version = [[[UIDevice currentDevice] systemVersion] UTF8String];\n    if(1 != sscanf(version.c_str(), "%d", &g_iosVersionMajor))g_iosVersionMajor=26;\n    g_jitAvailable=false;g_logManager.EnableOutput(LogOutput::Stdio);PROFILE_INIT();\n}\n#endif\n\nint main(int argc, char *argv[]) {',1)
 text=text.replace('SystemRequestType::EXIT_APP:\n','SystemRequestType::EXIT_APP:\n#if defined(NW_UNIFIED_ENGINE)\n        return false;\n#endif\n',1)
 _write_vendor(p,text)
print('Prepared the PSP framework sources.')

p=R/'Vendor/ppsspp/Core/Instance.cpp';text=_read_vendor(p)
if 'PPSSPP_ID = 1;\n#else' not in text:
 for signature,body in [
  ('int GetInstancePeerCount()', '\treturn 1;'),
  ('void InitInstanceCounter()', '\tPPSSPP_ID = 1;'),
  ('void ShutdownInstanceCounter()', '\treturn;')]:
  start=text.index(signature+' {');first=start+len(signature+' {');end=text.index('\n}',first)
  original=text[first:end]
  text=text[:first]+'''
#if defined(NW_UNIFIED_ENGINE) && PPSSPP_PLATFORM(IOS)
'''+body+'\n#else'+original+'\n#endif'+text[end:]
 _write_vendor(p,text)

p=R/'Vendor/ppsspp/UI/GameSettingsScreen.h';text=_read_vendor(p)
if 'VisitNativeSettingsPages' not in text:
 text=text.replace('\tvoid OpenDeveloperTools();','\tvoid OpenDeveloperTools();\n\tvoid VisitNativeSettingsPages(const std::function<void(const char *, std::string_view, const char *, const char *, I18NCat, std::function<void(SettingsPage *)>)> &visit);',1)
 _write_vendor(p,text)
p=R/'Vendor/ppsspp/UI/GameSettingsScreen.cpp';text=_read_vendor(p)
if 'GameSettingsScreen::VisitNativeSettingsPages' not in text:
 start=text.index('void GameSettingsScreen::CreateTabs() {')
 end=text.index('\nvoid GameSettingsScreen::dialogFinished',start)
 body=text[start:end].replace('void GameSettingsScreen::CreateTabs() {','void GameSettingsScreen::VisitNativeSettingsPages(const std::function<void(const char *, std::string_view, const char *, const char *, I18NCat, std::function<void(SettingsPage *)>)> &visit) {',1)
 old='AddSettingsTab(def.tag, T(I18NCat::MAINSETTINGS, def.title), def.icon ? ImageID(def.icon) : ImageID::invalid(), def.cat, build, def.helpTag);'
 assert old in body
 body=body.replace(old,'visit(def.tag, T(I18NCat::MAINSETTINGS, def.title), def.icon, def.helpTag, def.cat, build);',1)
 wrapper='''void GameSettingsScreen::CreateTabs() {
 VisitNativeSettingsPages([this](const char *tag, std::string_view title, const char *icon, const char *helpTag, I18NCat cat, std::function<void(SettingsPage *)> build) {
  AddSettingsTab(tag, title, icon ? ImageID(icon) : ImageID::invalid(), cat, build, helpTag);
 });
}
'''
 text=text[:start]+body+'\n'+wrapper+text[end:]
 _write_vendor(p,text)
p=R/'Vendor/ppsspp/UI/SettingsPagesDialogScreen.h';text=_read_vendor(p)
if 'OpenNativeSettingsPath' not in text:
 needle='\tvoid OpenPage(const char *tabTag, const char *linkKey);'
 assert needle in text
 text=text.replace(needle,needle+'''
 void OpenNativeSettingsPath(const char *tag, const std::vector<int> &path, int item) {
  for (int i = 0; i < (int)settingsTabs_.size(); ++i)
   if (settingsTabs_[i].tag == tag) { GoToPage(i, path, item); return; }
 }
''',1)
 _write_vendor(p,text)

import sys
sys.path.insert(0,str(U))
from host_frontend import apply as apply_host_frontend
apply_host_frontend(R)
sys.path.insert(0,str(R.parent/'OpenPS2/Tools'))
if (R.parent/'OpenPS2/Tools/source_comments.py').is_file():
    from source_comments import clean_tree
    for folder in (R/'Generated',R/'Unified/Generated'):
        if folder.is_dir():clean_tree(folder)
