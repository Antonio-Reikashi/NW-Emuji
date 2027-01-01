// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWPSPEngine.h"
#import "ios/ViewController.h"
#import "ios/iOSCoreAudio.h"
#import <AVFoundation/AVFoundation.h>
#include "Common/System/NativeApp.h"
#include "Common/File/VFS/VFS.h"
#include "Core/Util/RecentFiles.h"
#include "Core/CmdLine.h"
#include "Core/Config.h"
#include "Core/Util/DarwinFileSystemServices.h"
#include "GPU/Common/FramebufferManagerCommon.h"
#include <atomic>
#include <mutex>
#include <string>

extern std::atomic<bool> g_nwPrepareActive, g_nwPrepareSkip, g_nwSaveCacheRequest;
extern std::atomic<int> g_nwPrepareDone, g_nwPrepareTotal;

static PPSSPPViewController *NWPSPController;
static NWOpenCoordinator *NWPSPCoordinator;
static BOOL NWPSPNativeReady;
static NSMutableArray *NWPSPHostObservers;
static BOOL NWPSPVisible;
static BOOL NWPSPReturning;
static std::atomic<uint64_t> NWPSPGeneration{0};
static std::mutex NWPSPBootLock;
static std::string NWPSPBootPath;
static uint64_t NWPSPBootGeneration=0;
static void NWPSPExpectBoot(const std::string &path,uint64_t generation) {
    std::lock_guard<std::mutex> guard(NWPSPBootLock);
    NWPSPBootPath=path;NWPSPBootGeneration=generation;
}
static std::string NWPSPExpectedBoot(uint64_t generation) {
    std::lock_guard<std::mutex> guard(NWPSPBootLock);
    return NWPSPBootGeneration==generation ? NWPSPBootPath : std::string();
}
extern "C" bool NWPSPHostAcceptsBoot(const char *path) {
    if(!path || !*path)return false;
    const std::string expected=NWPSPExpectedBoot(NWPSPGeneration.load());
    return !expected.empty() && expected==path;
}
static void NWPSPReceipt(NSString *state) {
    NSURL *url=NWDiagnosticsFile(@"WayfinderPSPDiagnostics.json");
    NSDictionary *record=@{@"state":state,@"engine":@"PPSSPP",@"embedded":@YES,@"gameRunning":@(PSP_IsInited()),@"cpuCore":@(g_Config.iCpuCore),@"jitAvailable":@(System_GetPropertyBool(SYSPROP_CAN_JIT))};
    [[NSJSONSerialization dataWithJSONObject:record options:NSJSONWritingPrettyPrinted error:nil] writeToURL:url atomically:YES];
}
static void NWPSPScheduleBootReceipt(uint64_t generation,NSTimeInterval delay) {
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)(delay*NSEC_PER_SEC)),dispatch_get_main_queue(),^{
        if(!NWPSPVisible || NWPSPReturning || NWPSPGeneration.load()!=generation)return;
        System_RunOnMainThread([generation]{
            if(NWPSPGeneration.load()!=generation)return;
            const std::string expected=NWPSPExpectedBoot(generation);
            const CoreParameter &running=PSP_CoreParameter();
            if(PSP_IsInited() && !expected.empty() && running.fileToStart!=Path(expected) && running.mountIso!=Path(expected)){
                NSLog(@"NWPSPBoot mismatch: requested %s, running %s",expected.c_str(),running.fileToStart.c_str());
                NWPSPReceipt(@"boot-mismatch");
                return;
            }
            if(PSP_IsInited())NSLog(@"NWPSPRunning %s",running.fileToStart.c_str());
            NWPSPReceipt(PSP_IsInited()?@"running":@"boot-pending");
        });
    });
}
static void NWPSPPollReturn(NSUInteger remaining) {
        System_RunOnMainThread([remaining]{
            const bool booting=PSP_IsBooting();
            if(booting)System_PostUIMessage(UIMessage::REQUEST_GAME_STOP);
            bool stopped=GetUIState()==UISTATE_MENU && PSP_GetBootState()==BootState::Off;
            dispatch_async(dispatch_get_main_queue(),^{
                if(stopped){
                    [NWPSPController willResignActive];iOSCoreAudioShutdown();NWPhysicalSessionEnabled=NO;NWRestoreControllerOwnership();NWPSPCoordinator.displayLink.paused=YES;
                    NWPSPVisible=NO;NWPSPReturning=NO;NWPSPReceipt(@"library");
                    [NWPSPController dismissViewControllerAnimated:YES completion:^{[NSNotificationCenter.defaultCenter postNotificationName:@"NWPSPVisibilityChanged" object:@NO];}];
                }else if(remaining>1 || booting){dispatch_after(dispatch_time(DISPATCH_TIME_NOW,50*NSEC_PER_MSEC),dispatch_get_main_queue(),^{NWPSPPollReturn(booting?remaining:remaining-1);});}
                else{NWPSPReturning=NO;NWPSPReceipt(@"stop-timeout");}
            });
        });
}
void NWPSPReturnToLibrary(void) {
    if(!NWPSPVisible || NWPSPReturning || NWPSPController.presentedViewController)return;
    NWPSPGeneration.fetch_add(1);
    NWPSPReturning=YES;[NWPSPCoordinator releaseKeys];NWReleasePhysicalKeys();
    System_RunOnMainThread([]{System_PostUIMessage(UIMessage::REQUEST_GAME_STOP);});
    NWPSPPollReturn(120);
}
extern "C" void NWPSPHostGameEnded(void) {
    dispatch_async(dispatch_get_main_queue(),^{if(NWPSPVisible && !NWPSPReturning)NWPSPReturnToLibrary();});
}
static bool NWPSPReadbackModeChosen();
static void NWPSPInitializeNative(void) {
    if(NWPSPNativeReady)return;
    static BOOL processInitialized=NO;
    if(!processInitialized){processInitialized=YES;NWPSPEmbeddedInitialize();}
    const char *argv[]={"wayfinder-psp"};CommandLineOptions options;options.Parse(1,argv);
    NSString *documents=NWMemoryStick();
    options.memStick=std::string(documents.UTF8String);
    NSString *assets=[[[NSBundle bundleForClass:NSClassFromString(@"PPSSPPViewController")] resourcePath] stringByAppendingPathComponent:@"assets"];
    NSString *cache=[NSSearchPathForDirectoriesInDomains(NSCachesDirectory,NSUserDomainMask,YES).firstObject stringByAppendingPathComponent:@"PSP"];
    [NSFileManager.defaultManager createDirectoryAtPath:cache withIntermediateDirectories:YES attributes:nil error:nil];
    NativeInit(1,argv,options,documents.UTF8String,assets.UTF8String,cache.UTF8String);
    NWPSPNativeReady=YES;
    FramebufferManagerCommon::SetReadbackModeChosenQuery(&NWPSPReadbackModeChosen);
    g_Config.iShowStatusFlags=0;
    g_Config.iSaveStateSlotCount=11;
}
static void NWPSPInitializeHost(void) {
    if(!NWPSPController){
        NWPhysicalSessionEnabled=YES;
        NWPSPInitializeNative();
        NWPSPController=[PPSSPPViewController new];[NWPSPController loadViewIfNeeded];
        NWPSPCoordinator=[NWOpenCoordinator new];NWPSPCoordinator.shownHome=YES;[NWPSPCoordinator attach:NWPSPController];
        UIButton *back=[UIButton buttonWithType:UIButtonTypeSystem];[back setImage:[UIImage systemImageNamed:@"square.grid.2x2"] forState:UIControlStateNormal];back.backgroundColor=[UIColor colorWithWhite:0.13 alpha:0.9];back.tintColor=UIColor.whiteColor;back.layer.cornerRadius=22;back.accessibilityIdentifier=@"nw.player.library";back.accessibilityLabel=@"Torna alla libreria";
        [back addAction:[UIAction actionWithHandler:^(__kindof UIAction *action){NWPSPReturnToLibrary();}] forControlEvents:UIControlEventTouchUpInside];back.tag=941;[NWPSPController.view addSubview:back];
        NWPSPHostObservers=[NSMutableArray array];
        [NWPSPHostObservers addObject:[NSNotificationCenter.defaultCenter addObserverForName:UIApplicationWillResignActiveNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){if(NWPSPVisible){g_nwSaveCacheRequest.store(true);[NWPSPCoordinator releaseKeys];[NWPSPController willResignActive];iOSCoreAudioShutdown();}}]];
        [NWPSPHostObservers addObject:[NSNotificationCenter.defaultCenter addObserverForName:UIApplicationDidBecomeActiveNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){if(NWPSPVisible){iOSCoreAudioInit();[NWPSPController didBecomeActive];}}]];
        void (^restartAudio)(void)=^{if(NWPSPVisible && UIApplication.sharedApplication.applicationState==UIApplicationStateActive){iOSCoreAudioShutdown();iOSCoreAudioInit();}};
        [NWPSPHostObservers addObject:[NSNotificationCenter.defaultCenter addObserverForName:AVAudioSessionInterruptionNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
            if([n.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue]==AVAudioSessionInterruptionTypeEnded)restartAudio();}]];
        [NWPSPHostObservers addObject:[NSNotificationCenter.defaultCenter addObserverForName:AVAudioSessionRouteChangeNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){
            const NSUInteger reason=[n.userInfo[AVAudioSessionRouteChangeReasonKey] unsignedIntegerValue];
            if(reason==AVAudioSessionRouteChangeReasonNewDeviceAvailable || reason==AVAudioSessionRouteChangeReasonOldDeviceUnavailable)restartAudio();}]];
        [NWPSPHostObservers addObject:[NSNotificationCenter.defaultCenter addObserverForName:AVAudioSessionMediaServicesWereResetNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n){restartAudio();}]];
    }
}
static void NWPSPReleaseExternalLayers(void);
void NWPSPShutdown(void) {
    if(![NSThread isMainThread] || NWPSPVisible || NWPSPReturning)return;
    if(NWPSPController && (NWPSPController.presentingViewController || NWPSPController.presentedViewController))return;
    if(!NWPSPController && !NWPSPNativeReady)return;
    NWPSPGeneration.fetch_add(1);
    for(id observer in NWPSPHostObservers)[NSNotificationCenter.defaultCenter removeObserver:observer];
    NWPSPHostObservers=nil;
    if(NWPSPCoordinator){
        [NWPSPCoordinator releaseKeys];[NWPSPCoordinator detach];NWPSPCoordinator=nil;
    }
    if(NWPSPController){
        [NWPSPController willResignActive];iOSCoreAudioShutdown();
        NWPhysicalSessionEnabled=NO;NWRestoreControllerOwnership();
        NWStatusBarHost=nil;
        [NWPSPController shutdown];
        NWPSPController=nil;
    }
    NWPSPReleaseExternalLayers();
    if(NWPSPNativeReady){
        NativeShutdown();
        g_recentFiles.StopThread();
        g_VFS.Clear();
        NWPSPNativeReady=NO;
    }
    NWPSPReceipt(@"shutdown");
}
static void NWPSPPresentHost(UIViewController *presenter,void (^ready)(void)) {
    NWPSPGeneration.fetch_add(1);
    NWPhysicalSessionEnabled=YES;
    [NSNotificationCenter.defaultCenter postNotificationName:@"NWPSPVisibilityChanged" object:@YES];
    for(GCController *controller in GCController.controllers){[NWPSPController setupController:controller];break;}
    NWPSPVisible=YES;NWPSPCoordinator.displayLink.paused=NO;NWPSPCoordinator.shownHome=YES;
    NWPSPController.modalPresentationStyle=UIModalPresentationFullScreen;
    [presenter presentViewController:NWPSPController animated:YES completion:^{
        iOSCoreAudioHold(false);iOSCoreAudioInit();[NWPSPController didBecomeActive];
        if(ready)ready();
    }];
    const uint64_t generation=NWPSPGeneration.load();
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)(NSEC_PER_SEC)),dispatch_get_main_queue(),^{
        if(!NWPSPVisible || NWPSPReturning || NWPSPGeneration.load()!=generation || NWPSPController.presentingViewController)return;
        NWPSPGeneration.fetch_add(1);
        NWPSPVisible=NO;NWPSPCoordinator.displayLink.paused=YES;NWPhysicalSessionEnabled=NO;NWRestoreControllerOwnership();
        NWPSPReceipt(@"present-refused");
        [NSNotificationCenter.defaultCenter postNotificationName:@"NWPSPVisibilityChanged" object:@NO];
    });
}
static void NWPSPPostBoot(const std::string &target,uint64_t generation,int attempts) {
    System_RunOnMainThread([target,generation,attempts]{
        if(generation!=NWPSPGeneration.load())return;
        if(PSP_GetBootState()!=BootState::Off || GetUIState()!=UISTATE_MENU){
            if(attempts<=0){NWPSPReceipt(@"boot-blocked");return;}
            System_PostUIMessage(UIMessage::REQUEST_GAME_STOP);
            NWPSPPostBoot(target,generation,attempts-1);
            return;
        }
        if(!NWPSPAllowSelectedCPU(NWPSPController)){NWPSPGeneration.fetch_add(1);NWPSPReceipt(@"boot-rejected-cpu");return;}
        NSLog(@"NWPSPBoot %s",target.c_str());
        System_PostUIMessage(UIMessage::REQUEST_GAME_BOOT,target);
    });
}
void NWPSPStartWithIntro(UIViewController *presenter, NSString *path, void (^intro)(void (^start)(void))) {
    if(![NSThread isMainThread] || NWPSPVisible || presenter.presentedViewController)return;
    NWPSPInitializeHost();
    if(!NWPSPAllowSelectedCPU(presenter)) {
        NWPhysicalSessionEnabled=NO;NWRestoreControllerOwnership();NWPSPReceipt(@"boot-rejected-cpu");return;
    }
    NWPSPPresentHost(presenter,^{
        const auto generation = NWPSPGeneration.load();
        const std::string target(path.UTF8String);
        void (^boot)(void) = ^{
            if (!NWPSPVisible || generation != NWPSPGeneration.load()) return;
            [NSUserDefaults.standardUserDefaults setObject:path.lastPathComponent forKey:@"nw.open.current-game"];
            NWPSPExpectBoot(target,generation);
            NWPSPPostBoot(target,generation,600);
            NWPSPReceipt(@"boot-requested");
            NWPSPScheduleBootReceipt(generation,2);NWPSPScheduleBootReceipt(generation,10);
        };
        if (intro) intro(boot); else boot();
    });
}
void NWPSPStart(UIViewController *presenter, NSString *path) {
    NWPSPStartWithIntro(presenter, path, nil);
}
void NWPSPConfigure(UIViewController *presenter) {
    if(![NSThread isMainThread] || NWPSPVisible || presenter.presentedViewController)return;
    NWPSPInitializeHost();
    NWPSPPresentHost(presenter,^{
        NWPSPReceipt(@"settings-without-game");
        NWPresentSettings(NWPSPController,^{NWPSPReturnToLibrary();});
    });
}

#include "Core/Config.h"
#include "Core/ConfigSettings.h"
#include "Core/ELF/ParamSFO.h"
#include "Common/Data/Format/IniFile.h"
#include "Common/System/System.h"
#include <algorithm>
#include <cmath>
#include <vector>
namespace {
enum class NWPSPKind { Int, Bool, Float };
struct NWPSPOption {
    const char *name; void *value; NWPSPKind kind; float minimum; float maximum;
    bool gpu = false;
    bool restart = false;
    void *mirror = nullptr;
};
static std::vector<NWPSPOption> NWPSPOptions() {
    auto &c=g_Config;
    using K=NWPSPKind;
    return {
        {"internalResolution", &c.iInternalResolution, K::Int, 0, 5, true},
        {"textureFiltering", &c.iTexFiltering, K::Int, 1, 4, true},
        {"smart2DFiltering", &c.bSmart2DTexFiltering, K::Bool, 0, 1, true},
        {"anisotropy", &c.iAnisotropyLevel, K::Int, 0, 4, true},
        {"msaa", &c.iMultiSampleLevel, K::Int, 0, 2, true},
        {"textureUpscaleLevel", &c.iTexScalingLevel, K::Int, 1, 3, true},
        {"textureUpscaleType", &c.iTexScalingType, K::Int, 0, 3, true},
        {"deposterize", &c.bTexDeposterize, K::Bool, 0, 1, true},
        {"displayFilter", &c.displayLayoutLandscape.iDisplayFilter, K::Int, 1, 2, true, false, &c.displayLayoutPortrait.iDisplayFilter},
        {"skipBufferEffects", &c.bSkipBufferEffects, K::Bool, 0, 1, true},
        {"lowerResolutionEffects", &c.iBloomHack, K::Int, 0, 3, true},
        {"skipGPUReadbacks", &c.iSkipGPUReadbackMode, K::Int, 0, 2, true},
        {"lensFlareOcclusion", &c.iDepthRasterMode, K::Int, 0, 3, true},
        {"hardwareTransform", &c.bHardwareTransform, K::Bool, 0, 1, true},
        {"replaceTextures", &c.bReplaceTextures, K::Bool, 0, 1, true},
        {"saveNewTextures", &c.bSaveNewTextures, K::Bool, 0, 1, true},
        {"replacementLoadSpeed", &c.iReplacementTextureLoadSpeed, K::Int, 0, 3, true},
        {"frameSkip", &c.iFrameSkip, K::Int, 0, 4, false},
        {"autoFrameSkip", &c.bAutoFrameSkip, K::Bool, 0, 1, false},
        {"renderDuplicateFrames", &c.bRenderDuplicateFrames, K::Bool, 0, 1, false},
        {"frameInterpolation", &c.bNWFrameInterpolation, K::Bool, 0, 1, false},
        {"frameInterpolationTarget", &c.iNWFrameInterpolationTarget, K::Int, 30, 60, false},
        {"frameInterpolationReduceLoad", &c.bNWFrameInterpolationReduceLoad, K::Bool, 0, 1, false},
        {"limit30", &c.iLimitFrameRateTo30, K::Int, 0, 2, false},
        {"altSpeed", &c.iAltSpeedPercent1, K::Int, -1, 1000, false},
        {"cpuClock", &c.iLockedCPUSpeed, K::Int, 0, 1000, false, true},
        {"sound", &c.bEnableSound, K::Bool, 0, 1, false},
        {"gameVolume", &c.iGameVolume, K::Int, 0, 100, false},
        {"reverbVolume", &c.iReverbVolume, K::Int, 0, 200, false},
        {"altSpeedVolume", &c.iAltSpeedVolume, K::Int, 0, 100, false},
        {"audioSync", &c.iAudioPlaybackMode, K::Int, 0, 1, false},
        {"fillAudioGaps", &c.bFillAudioGaps, K::Bool, 0, 1, false},
        {"audioMixWithOthers", &c.bAudioMixWithOthers, K::Bool, 0, 1, false},
        {"audioRespectSilent", &c.bAudioRespectSilentMode, K::Bool, 0, 1, false},
        {"separateSASThread", &c.bSeparateSASThread, K::Bool, 0, 1, false, true},
        {"language", &c.iLanguage, K::Int, -1, 11, false, true},
        {"confirmButton", &c.iButtonPreference, K::Int, 0, 1, false, true},
        {"dateFormat", &c.iDateFormat, K::Int, 0, 2, false, true},
        {"timeFormat", &c.iTimeFormat, K::Int, 0, 1, false, true},
        {"pspModel", &c.iPSPModel, K::Int, 0, 1, false, true},
        {"cheats", &c.bEnableCheats, K::Bool, 0, 1, false, true},
        {"autoLoadState", &c.iAutoLoadSaveState, K::Int, 0, 13, false, true},
        {"analogDeadzone", &c.fAnalogDeadzone, K::Float, 0, 0.5f, false},
        {"analogSensitivity", &c.fAnalogSensitivity, K::Float, 0.2f, 2, false},
        {"fastMemory", &c.bFastMemory, K::Bool, 0, 1, false, true},
        {"ioTiming", &c.iIOTimingMethod, K::Int, 0, 3, false, true},
        {"funcReplacements", &c.bFuncReplacements, K::Bool, 0, 1, false, true},
        {"forceLagSync", &c.bForceLagSync, K::Bool, 0, 1, false},
        {"dayLightSavings", &c.bDayLightSavings, K::Bool, 0, 1, false, true},
    };
}
static NSNumber *NWPSPBox(const NWPSPOption &o, const void *value) {
    switch(o.kind){
    case NWPSPKind::Int: return @(*(const int *)value);
    case NWPSPKind::Bool: return @(*(const bool *)value ? 1 : 0);
    default: return @(*(const float *)value);
    }
}
static const ConfigSettingRef *NWPSPRef(const NWPSPOption &o) { return Config::FindSetting(o.value); }
static bool NWPSPDefaultBool(const ConfigSettingRef *ref) {
    std::vector<char> scratch(ref->block->Size(),0);
    ref->setting->RestoreToDefault((ConfigBlock *)scratch.data(),false);
    return *(const bool *)ref->setting->GetVoidPtr((const ConfigBlock *)scratch.data());
}
static bool NWPSPPerGame(const NWPSPOption &o) { const auto *ref=NWPSPRef(o); return ref && ref->setting->PerGame(); }
static std::string NWPSPRunningGameID() {
    if(!PSP_IsInited() || !g_paramSFO.IsValid())return "";
    return g_paramSFO.GetDiscID();
}
static NSNumber *NWPSPGlobalValue(const NWPSPOption &o, IniFile &ini) {
    const auto *ref=NWPSPRef(o);
    if(!ref)return NWPSPBox(o,o.value);
    const Section *section=ini.GetSection(ref->section);
    const std::string key(ref->setting->IniKey());
    switch(o.kind){
    case NWPSPKind::Int: {
        int v=Config::GetDefaultValueInt((const int *)o.value);
        if(section)section->Get(key,&v);
        return @(v);
    }
    case NWPSPKind::Bool: {
        bool v=NWPSPDefaultBool(ref);
        if(section)section->Get(key,&v);
        return @(v ? 1 : 0);
    }
    default: {
        float v=Config::GetDefaultValueFloat((const float *)o.value);
        if(section)section->Get(key,&v);
        return @(v);
    }
    }
}
static void NWPSPStore(const NWPSPOption &o, void *value, double v) {
    switch(o.kind){
    case NWPSPKind::Int: *(int *)value=(int)lround(v); break;
    case NWPSPKind::Bool: *(bool *)value=v!=0; break;
    default: *(float *)value=(float)v; break;
    }
}
static void NWPSPAfterChange(const NWPSPOption &o) {
    const auto *ref=NWPSPRef(o);
    if(ref && ref->setting->Info().onChanged)ref->setting->Info().onChanged();
    if(o.gpu)System_PostUIMessage(UIMessage::GPU_CONFIG_CHANGED);
    g_Config.iShowStatusFlags=0;
}
}

static NSString *NWPSPReadbackChoiceKey(const std::string &game) {
    return game.empty() ? @"nw.psp.readback-mode-chosen" : [@"nw.psp.readback-mode-chosen." stringByAppendingString:@(game.c_str())];
}
static bool NWPSPReadbackModeChosen() {
    NSUserDefaults *defaults=NSUserDefaults.standardUserDefaults;
    const std::string game=NWPSPRunningGameID();
    if(!game.empty() && g_Config.IsGameSpecific() && [defaults boolForKey:NWPSPReadbackChoiceKey(game)])return true;
    return [defaults boolForKey:NWPSPReadbackChoiceKey("")];
}
NSDictionary<NSString *, NSNumber *> *NWPSPConfigValues(void) {
    return NWPSPConfigValuesForScope(NO);
}

NSDictionary<NSString *, NSNumber *> *NWPSPConfigValuesForScope(BOOL global) {
    if(![NSThread isMainThread])return @{};
    NWPSPInitializeNative();
    NSMutableDictionary *values=[NSMutableDictionary dictionary];
    const bool fromIni=global && g_Config.IsGameSpecific();
    IniFile ini;
    if(fromIni)ini.Load(g_Config.IniFilename());
    for(const auto &option:NWPSPOptions())
        values[@(option.name)]=fromIni && NWPSPPerGame(option) ? NWPSPGlobalValue(option,ini) : NWPSPBox(option,option.value);
    return values;
}

NSDictionary<NSString *, id> *NWPSPConfigInfo(void) {
    if(![NSThread isMainThread])return @{};
    NWPSPInitializeNative();
    NSMutableArray *perGame=[NSMutableArray array],*restart=[NSMutableArray array];
    NSMutableDictionary *defaults=[NSMutableDictionary dictionary];
    for(const auto &option:NWPSPOptions()){
        if(NWPSPPerGame(option))[perGame addObject:@(option.name)];
        if(option.restart)[restart addObject:@(option.name)];
        const auto *ref=NWPSPRef(option);
        if(!ref)continue;
        if(option.kind==NWPSPKind::Float)defaults[@(option.name)]=@(Config::GetDefaultValueFloat((const float *)option.value));
        else if(option.kind==NWPSPKind::Int)defaults[@(option.name)]=@(Config::GetDefaultValueInt((const int *)option.value));
        else defaults[@(option.name)]=@(NWPSPDefaultBool(ref) ? 1 : 0);
    }
    const std::string game=NWPSPRunningGameID();
    return @{@"game":@(game.c_str()),
             @"title":@(PSP_IsInited() && g_paramSFO.IsValid() ? g_paramSFO.GetValueString("TITLE").c_str() : ""),
             @"gameProfile":@(!game.empty() && g_Config.HasGameConfig(game)),
             @"perGame":perGame,@"restart":restart,@"defaults":defaults};
}

BOOL NWPSPConfigSetForScope(NSString *key, NSNumber *value, BOOL global) {
    if(![NSThread isMainThread] || !key || !value)return NO;
    NWPSPInitializeNative();
    for(const auto &option:NWPSPOptions()) {
        if(![key isEqualToString:@(option.name)])continue;
        const double v=std::clamp(value.doubleValue,(double)option.minimum,(double)option.maximum);
        const std::string game=NWPSPRunningGameID();
        const bool perGame=NWPSPPerGame(option);
        if(!global && perGame && !game.empty() && !g_Config.IsGameSpecific()){
            g_Config.CreateGameConfig(game);
            g_Config.SaveGameConfig(game,g_paramSFO.GetValueString("TITLE"));
        }
        if(option.value==&g_Config.iSkipGPUReadbackMode){
            const bool gameScope=!global && perGame && !game.empty();
            [NSUserDefaults.standardUserDefaults setBool:YES forKey:NWPSPReadbackChoiceKey(gameScope ? game : std::string())];
            if(!(global && perGame && g_Config.IsGameSpecific()))FramebufferManagerCommon::SetAutoReadbackSwitchAllowed(false);
        }
        if(global && perGame && g_Config.IsGameSpecific()){
            const auto *ref=NWPSPRef(option);
            if(!ref)return NO;
            IniFile ini;ini.Load(g_Config.IniFilename());
            Section *section=ini.GetOrCreateSection(ref->section);
            const std::string iniKey(ref->setting->IniKey());
            switch(option.kind){
            case NWPSPKind::Int: section->Set(iniKey,(int)lround(v)); break;
            case NWPSPKind::Bool: section->Set(iniKey,v!=0); break;
            default: section->Set(iniKey,(float)v); break;
            }
            return ini.Save(g_Config.IniFilename());
        }
        NWPSPStore(option,option.value,v);
        if(option.mirror)NWPSPStore(option,option.mirror,v);
        NWPSPAfterChange(option);
        g_Config.Save("Wayfinder Play settings");
        return YES;
    }
    return NO;
}

void NWPSPSetUpscaleResolution(int scale) {
    if(![NSThread isMainThread])return;
    const int zoom=scale>0 ? std::clamp(scale,1,10) : 0;
    if(NWPSPRenderZoomOverride.exchange(zoom)!=zoom)System_PostUIMessage(UIMessage::GPU_CONFIG_CHANGED);
}

BOOL NWPSPConfigSet(NSString *key, NSNumber *value) {
    if(![NSThread isMainThread])return NO;
    NWPSPInitializeNative();
    return NWPSPConfigSetForScope(key,value,!g_Config.IsGameSpecific());
}

static std::string NWPSPCleanNickname(NSString *value) {
    NSString *trimmed=[value stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet] ?: @"";
    NSMutableString *kept=[NSMutableString string];
    __block NSUInteger count=0,bytes=0;
    [trimmed enumerateSubstringsInRange:NSMakeRange(0,trimmed.length) options:NSStringEnumerationByComposedCharacterSequences
                             usingBlock:^(NSString *piece,NSRange,NSRange,BOOL *stop){
        const NSUInteger size=[piece lengthOfBytesUsingEncoding:NSUTF8StringEncoding];
        if(count==32 || bytes+size>127){*stop=YES;return;}
        [kept appendString:piece];++count;bytes+=size;
    }];
    return kept.length ? std::string(kept.UTF8String) : std::string("Emuji");
}

NSString *NWPSPConfigNicknameForScope(BOOL global) {
    if(![NSThread isMainThread])return @"";
    NWPSPInitializeNative();
    if(global && g_Config.IsGameSpecific()){
        const auto *ref=Config::FindSetting(&g_Config.sNickName);
        IniFile ini;ini.Load(g_Config.IniFilename());
        std::string value="Emuji";
        if(ref)if(const Section *section=ini.GetSection(ref->section))section->Get(ref->setting->IniKey(),&value);
        if(value=="PPSSPP")value="Emuji";
        return @(value.c_str());
    }
    return @(g_Config.sNickName.c_str());
}

BOOL NWPSPConfigSetNicknameForScope(NSString *nickname, BOOL global) {
    if(![NSThread isMainThread] || !nickname)return NO;
    NWPSPInitializeNative();
    const std::string value=NWPSPCleanNickname(nickname);
    const std::string game=NWPSPRunningGameID();
    if(!global && !game.empty() && !g_Config.IsGameSpecific()){
        g_Config.CreateGameConfig(game);
        g_Config.SaveGameConfig(game,g_paramSFO.GetValueString("TITLE"));
    }
    if(global && g_Config.IsGameSpecific()){
        const auto *ref=Config::FindSetting(&g_Config.sNickName);
        if(!ref)return NO;
        IniFile ini;ini.Load(g_Config.IniFilename());
        ini.GetOrCreateSection(ref->section)->Set(ref->setting->IniKey(),std::string_view(value));
        return ini.Save(g_Config.IniFilename());
    }
    g_Config.sNickName=value;
    g_Config.iShowStatusFlags=0;
    g_Config.Save("Wayfinder Play settings");
    return YES;
}

BOOL NWPSPConfigDeleteGameProfile(void) {
    if(![NSThread isMainThread])return NO;
    const std::string game=NWPSPRunningGameID();
    if(game.empty() || !g_Config.HasGameConfig(game))return NO;
    g_Config.DeleteGameConfig(game);
    [NSUserDefaults.standardUserDefaults removeObjectForKey:NWPSPReadbackChoiceKey(game)];
    if(g_Config.IsGameSpecific())g_Config.UnloadGameConfig();
    g_Config.iShowStatusFlags=0;
    System_PostUIMessage(UIMessage::GPU_CONFIG_CHANGED);
    return YES;
}

#import <QuartzCore/CAMetalLayer.h>
#include "Core/SaveState.h"
#include "Core/HLE/sceUmd.h"
#include "Core/HW/Display.h"
#include "Common/GPU/thin3d.h"
#include <map>
#include <string>

void NWPSPSetHostChrome(UIViewController *chrome, void (^layout)(CGRect viewport, BOOL playing, BOOL physical)) {
    if(![NSThread isMainThread])return;
    if(!NWPSPController && !chrome)return;
    NWPSPInitializeHost();
    UIViewController *old=NWPSPCoordinator.hostChrome;
    if(old && old!=chrome){[old willMoveToParentViewController:nil];[old.view removeFromSuperview];[old removeFromParentViewController];}
    NWPSPCoordinator.hostChrome=chrome;NWPSPCoordinator.hostLayout=layout;
    [NWPSPCoordinator releaseKeys];NWPSPCoordinator.hostViewport=CGRectZero;
    NWStatusBarHost=chrome;[NWPSPController setNeedsStatusBarAppearanceUpdate];
}

void NWPSPSetHostViewport(CGRect viewport) {
    if(![NSThread isMainThread] || !NWPSPCoordinator)return;
    if(CGRectEqualToRect(NWPSPCoordinator.hostViewport,viewport))return;
    NWPSPCoordinator.hostViewport=viewport;
    NativeWakeFrameLoop();
}

void NWPSPSetButtons(uint32_t buttons) {
    if(![NSThread isMainThread] || !NWPSPCoordinator || !NWPSPVisible)return;
    [NWPSPCoordinator hostButtons:buttons];
}

void NWPSPSetAnalog(float x, float y) {
    if(![NSThread isMainThread] || !NWPSPCoordinator || !NWPSPVisible)return;
    [NWPSPCoordinator hostAnalogX:x y:y];
}

static std::atomic<NWPSPAudioTapFunction> NWPSPAudioTap{nullptr};

void NWPSPSetPaused(BOOL paused) {
    if(![NSThread isMainThread] || !NWPSPController || !NWPSPVisible)return;
    if(paused){[NWPSPCoordinator releaseKeys];NWReleasePhysicalKeys();}
    id quiet=[NSUserDefaults.standardUserDefaults objectForKey:@"nw.pause.quietLinks"];
    if(![quiet isKindOfClass:NSNumber.class] || [quiet boolValue])NWPSPCoordinator.displayLink.paused=paused;
    static NSUInteger request=0;const NSUInteger current=++request;
    if(!paused)iOSCoreAudioHold(false);
    else dispatch_after(dispatch_time(DISPATCH_TIME_NOW,(int64_t)(0.25*NSEC_PER_SEC)),dispatch_get_main_queue(),^{
        if(request==current && !NWPSPAudioTap.load(std::memory_order_acquire))iOSCoreAudioHold(true);
    });
    System_RunOnMainThread([paused]{
        if(GetUIState()!=UISTATE_INGAME)return;
        if(paused){if(!Core_IsStepping())Core_Break(BreakReason::UIPause);}
        else if(Core_IsStepping() && Core_BreakReason()==BreakReason::UIPause)Core_Resume();
    });
}

void NWPSPStateDirectory(void (^completion)(NSString *firstState)) {
    if (!NWPSPController || !NWPSPVisible) { completion(nil); return; }
    System_RunOnMainThread([completion] {
        NSString *file = nil;
        if (PSP_IsInited()) {
            const auto prefix = SaveState::GetGamePrefix(g_paramSFO);
            auto path = SaveState::GenerateSaveSlotPath(prefix, 0, "ppst");
            file = [NSString stringWithUTF8String:path.ToString().c_str()];
        }
        dispatch_async(dispatch_get_main_queue(), ^{ completion(file); });
    });
}

void NWPSPSaveSlot(NSInteger slot, BOOL load, void (^completion)(BOOL ok)) {
    void (^done)(BOOL)=[completion copy];
    void (^finish)(BOOL)=^(BOOL ok){dispatch_async(dispatch_get_main_queue(),^{if(done)done(ok);});};
    if(!NWPSPController || !NWPSPVisible){finish(NO);return;}
    if (slot < 0 || slot > 999999) { finish(NO); return; }
    const int index = (int)slot;
    System_RunOnMainThread([index,load,finish]{
        if(GetUIState()!=UISTATE_INGAME || !PSP_IsInited()){finish(NO);return;}
        const std::string prefix=SaveState::GetGamePrefix(g_paramSFO);
        auto callback=[finish](SaveState::Status status,std::string_view,std::string_view){finish(status!=SaveState::Status::FAILURE);};
        if(load){
            if(!SaveState::HasSaveInSlot(prefix,index)){finish(NO);return;}
            SaveState::LoadSlot(prefix,index,callback);
        }else{
            SaveState::SaveSlot(prefix,index,callback);
        }
    });
}

BOOL NWPSPCanSwapUMD(void) {
    return NWPSPController && NWPSPVisible && PSP_IsInited() && getUMDReplacePermit() ? YES : NO;
}

void NWPSPSwapUMD(NSString *path, void (^completion)(BOOL ok)) {
    void (^done)(BOOL)=[completion copy];
    void (^finish)(BOOL)=^(BOOL ok){dispatch_async(dispatch_get_main_queue(),^{if(done)done(ok);});};
    if(!NWPSPController || !NWPSPVisible || !path || ![[NSFileManager defaultManager] isReadableFileAtPath:path]){finish(NO);return;}
    const std::string file=path.UTF8String;
    System_RunOnMainThread([file,finish]{
        if(GetUIState()!=UISTATE_INGAME || !PSP_IsInited() || !getUMDReplacePermit()){finish(NO);return;}
        __UmdReplace(Path(file));
        finish(YES);
    });
}

static std::atomic<bool> g_nwHeldSilence{false};
void NWPSPSetSpeed(int multiplier, BOOL silent) {
    if(!NWPSPController)return;
    if(multiplier>1 && silent)g_nwHeldSilence.store(true,std::memory_order_relaxed);
    System_RunOnMainThread([multiplier]{
        auto &core=PSP_CoreParameter();
        core.fastForward=false;
        if(multiplier>1){
            core.analogFpsLimit=60*multiplier;
            core.fpsLimit=FPSLimit::ANALOG;
            return;
        }
        core.fpsLimit=FPSLimit::NORMAL;
        System_AudioClear();
        g_nwHeldSilence.store(false,std::memory_order_relaxed);
    });
}

NSDictionary<NSString *, NSNumber *> *NWPSPReadSpeed(void) {
    if(!NWPSPController || !NWPSPVisible || !PSP_IsInited())return @{};
    float vps=0,fps=0,actual=0;__DisplayGetFPS(&vps,&fps,&actual);
    const BOOL paused=Core_IsStepping();
    float ax=0,ay=0;__CtrlPeekAnalog(CTRL_STICK_LEFT,&ax,&ay);
    return @{@"fps":@(actual),@"vps":@(vps),@"speed":@(vps>0?vps/59.94f*100.0f:0),@"paused":@(paused),@"vblanks":@(__DisplayGetNumVblanks()),
             @"buttons":@(__CtrlPeekButtons()),@"analogX":@(ax),@"analogY":@(ay)};
}

NSDictionary<NSString *, NSNumber *> *NWPSPGraphicsPreparation(void) {
    return @{@"preparing":@(g_nwPrepareActive.load()),@"prepared":@(g_nwPrepareDone.load()),@"prepareTotal":@(g_nwPrepareTotal.load())};
}

void NWPSPSkipGraphicsPreparation(void) {
    if(g_nwPrepareActive.load())g_nwPrepareSkip.store(true);
}

void NWPSPCaptureFrame(void (^completion)(UIImage *image)) {
    void (^done)(UIImage *)=[completion copy];
    if(!NWPSPController || !NWPSPVisible){if(done)done(nil);return;}
    NSString *path=[NSTemporaryDirectory() stringByAppendingPathComponent:[NSUUID.UUID.UUIDString stringByAppendingPathExtension:@"png"]];
    __block BOOL delivered=NO;
    void (^deliver)(UIImage *)=^(UIImage *image){dispatch_async(dispatch_get_main_queue(),^{if(delivered)return;delivered=YES;if(done)done(image);});};
    System_RunOnMainThread([path,deliver]{
        if(GetUIState()!=UISTATE_INGAME){deliver(nil);return;}
        const bool wasPaused=Core_IsStepping() && Core_BreakReason()==BreakReason::UIPause;
        if(wasPaused)Core_Resume();
        ScheduleScreenshot(Path(path.UTF8String),ScreenshotFormat::PNG,ScreenshotType::Display,1280,[path,deliver,wasPaused](ScreenshotResult result){
            if(wasPaused && !Core_IsStepping())Core_Break(BreakReason::UIPause);
            UIImage *image=result==ScreenshotResult::Success?[UIImage imageWithContentsOfFile:path]:nil;
            [NSFileManager.defaultManager removeItemAtPath:path error:nil];
            deliver(image);
        });
    });
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,6*NSEC_PER_SEC),dispatch_get_main_queue(),^{deliver(nil);});
}

void NWPSPStudy(void) {
    if(![NSThread isMainThread] || !NWPSPVisible)return;
    [NWPSPCoordinator studyGame];
}

void NWPSPReset(void) {
    if(!NWPSPController || !NWPSPVisible)return;
    [NWPSPCoordinator releaseKeys];NWReleasePhysicalKeys();
    System_RunOnMainThread([]{if(Core_IsStepping() && Core_BreakReason()==BreakReason::UIPause)Core_Resume();System_PostUIMessage(UIMessage::REQUEST_GAME_RESET);});
}

void NWPSPOpenSettings(void) {
    if(![NSThread isMainThread] || !NWPSPVisible)return;
    [NWPSPCoordinator openMenu];
}

static std::map<int,void *> NWPSPExternalLayers;
static void NWPSPReleaseExternalLayers(void) {
    for(auto &entry:NWPSPExternalLayers)if(entry.second)CFRelease(entry.second);
    NWPSPExternalLayers.clear();
}
int NWPSPAddExternalOutput(CAMetalLayer *layer, int width, int height) {
    if(![NSThread isMainThread] || !NWPSPController || !layer || width<=0 || height<=0)return 0;
    Draw::SwapchainDesc desc{};
    desc.winsys=WINDOWSYSTEM_METAL_EXT;
    void *retained=(void *)CFBridgingRetain(layer);
    desc.data1=retained;desc.width=width;desc.height=height;desc.tag="WayfinderExternal";
    const int output=Native_AddOutput(OutputRole::Game,desc);
    if(output)NWPSPExternalLayers[output]=retained;else CFRelease(retained);
    return output;
}

void NWPSPResizeExternalOutput(int output, int width, int height) {
    if(output>0 && width>0 && height>0)Native_ResizeOutput(output,width,height);
}

void NWPSPRemoveExternalOutput(int output) {
    if(output<=0)return;
    auto found=NWPSPExternalLayers.find(output);
    void *layer=found==NWPSPExternalLayers.end()?nullptr:found->second;
    if(found!=NWPSPExternalLayers.end())NWPSPExternalLayers.erase(found);
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0),^{if(Native_RemoveOutputAndWait(output) && layer)CFRelease(layer);});
}

void NWPSPSetAudioTap(NWPSPAudioTapFunction tap) {
    NWPSPAudioTap.store(tap, std::memory_order_release);
    if (tap) dispatch_async(dispatch_get_main_queue(), ^{ iOSCoreAudioHold(false); });
}
bool NWPSPStreaming() { return NWPSPAudioTap.load(std::memory_order_relaxed) != nullptr; }
void NWPSPAudioTapped(short *output, unsigned frames, unsigned rate, unsigned long long hostTime) {
    if (output && g_nwHeldSilence.load(std::memory_order_relaxed)) memset(output, 0, size_t(frames) * 2 * sizeof(short));
    if (NWPSPAudioTapFunction tap = NWPSPAudioTap.load(std::memory_order_acquire)) tap(output, frames, 2, rate, hostTime);
}

#include "GPU/GPU.h"
#include "Common/GPU/Metal/MetalPacing.h"
extern std::atomic<uint64_t> g_nwStallCount, g_nwStallUs;
NSDictionary<NSString *, NSNumber *> *NWPSPReadDiagnostics(void) {
    if(!NWPSPController || !NWPSPVisible || !PSP_IsInited())return @{};
    MetalWaitStats waits{};
    MetalGetWaitStats(&waits);
    return @{@"pipelines":@(gpuStats.totals.numPipelinesCreated),@"flips":@(gpuStats.totals.numFlips),
             @"pipelineStalls":@(g_nwStallCount.load(std::memory_order_relaxed)),@"pipelineStallUs":@(g_nwStallUs.load(std::memory_order_relaxed)),
             @"frameSlotWaitUs":@(waits.frameWaitUs),@"frames":@(waits.frames),
             @"syncWaits":@(waits.syncWaits),@"syncWaitUs":@(waits.syncWaitUs),
             @"drawableWaitUs":@(waits.drawableWaitUs),@"drawables":@(waits.drawables),@"noDrawable":@(waits.noDrawable)};
}

#if NW_SIDELOAD_JIT
extern "C" __attribute__((visibility("default"))) BOOL NWPSPUsesJIT(void) {
    if(!PSP_IsInited())return NO;
    const CPUCore core=PSP_CoreParameter().cpuCore;
    return core==CPUCore::JIT || core==CPUCore::JIT_IR;
}
#endif
