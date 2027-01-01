// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-2.0-or-later
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "NWPSPModule-Swift.h"
#if defined(NW_UNIFIED_ENGINE)
#import "NWWayfinderLayout.h"
#else
#import "NWPSPOpenStudy.h"
#endif
#import "NWPSPNativeSettings.h"
#include "NWPSPPresentationPolicy.h"
#import "NWArchive.h"
#import "ios/ViewController.h"
#import "ios/Controls.h"
#import <objc/runtime.h>
#include "ios/AppDelegate.h"
#include "Core/Core.h"
#include "Core/System.h"
#include "Core/Config.h"
#include "Core/KeyMap.h"
#include "Common/System/NativeApp.h"
#include "Core/Screenshot.h"
#include "Core/HLE/sceCtrl.h"
#include "Common/File/Path.h"
#include "Common/System/System.h"
#include "NWPSPBootPolicy.h"
#include <map>
#include <algorithm>

static_assert((int)CPUCore::INTERPRETER==0 && (int)CPUCore::JIT==1 && (int)CPUCore::IR_INTERPRETER==2 && (int)CPUCore::JIT_IR==3);
static BOOL NWPSPAllowSelectedCPU(UIViewController *presenter) {
#if NW_SIDELOAD_JIT
    if(g_Config.iCpuCore!=(int)CPUCore::INTERPRETER)
        g_Config.iCpuCore=System_GetPropertyBool(SYSPROP_CAN_JIT)?(int)CPUCore::JIT_IR:(int)CPUCore::IR_INTERPRETER;
#endif
    const auto decision=NWPSPBootCPUDecision(g_Config.iCpuCore,System_GetPropertyBool(SYSPROP_CAN_JIT));
    if(decision==NWPSPBootDecision::Allowed)return YES;
    NSLog(@"PSP boot rejected: CPUCore=%d JIT available=%d",g_Config.iCpuCore,System_GetPropertyBool(SYSPROP_CAN_JIT));
    dispatch_async(dispatch_get_main_queue(),^{
        if(!presenter.view.window || presenter.presentedViewController)return;
        NSString *message=decision==NWPSPBootDecision::JitUnavailable?@"Il JIT PSP non è disponibile in questa sessione. Scegli Interprete o Interprete IR nelle impostazioni PSP.":@"Il tipo di CPU PSP selezionato non è valido. Scegli una modalità supportata nelle impostazioni PSP.";
        UIAlertController *alert=[UIAlertController alertControllerWithTitle:@"Avvio PSP" message:message preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
        [presenter presentViewController:alert animated:YES completion:nil];
    });
    return NO;
}

static NSURL *NWGames(void){
    NSURL *documents=[NSFileManager.defaultManager URLsForDirectory:NSDocumentDirectory inDomains:NSUserDomainMask].firstObject;
    NSURL *folder=[[documents URLByAppendingPathComponent:@"Games" isDirectory:YES] URLByAppendingPathComponent:@"PSP" isDirectory:YES];[NSFileManager.defaultManager createDirectoryAtURL:folder withIntermediateDirectories:YES attributes:nil error:nil];return folder;
}
static NSURL *NWApplicationSupport(NSString *path){
    NSURL *support=[NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask].firstObject;
    NSURL *folder=[support URLByAppendingPathComponent:path isDirectory:YES];[NSFileManager.defaultManager createDirectoryAtURL:folder withIntermediateDirectories:YES attributes:nil error:nil];return folder;
}
static NSString *NWMemoryStick(void){return NWApplicationSupport(@"Engines/PSP").path;}
static NSURL *NWDiagnosticsFile(NSString *name){return [NWApplicationSupport(@"Diagnostics") URLByAppendingPathComponent:name];}
@interface NWPSPOpenSavedControllerElement:NSObject
@property GCControllerElement *element;
@property(copy) id handler;
@property GCSystemGestureState gesture;
@end
@implementation NWPSPOpenSavedControllerElement @end
static NSMutableArray<NWPSPOpenSavedControllerElement *> *NWSavedControllerElements;
static BOOL NWPhysicalSessionEnabled=YES;
static __weak UIViewController *NWStatusBarHost;
static void NWCaptureControllerOwnership(GCController *controller){
    if(!NWSavedControllerElements)NWSavedControllerElements=[NSMutableArray new];
    NSMutableSet *elements=[controller.physicalInputProfile.allElements mutableCopy];
    for(GCControllerDirectionPad *pad in controller.physicalInputProfile.dpads.allValues){
        [elements addObjectsFromArray:@[pad.up,pad.down,pad.left,pad.right,pad.xAxis,pad.yAxis]];
    }
    for(GCControllerElement *element in elements){
        BOOL saved=NO;for(NWPSPOpenSavedControllerElement *record in NWSavedControllerElements)if(record.element==element){saved=YES;break;}
        if(saved)continue;
        NWPSPOpenSavedControllerElement *record=[NWPSPOpenSavedControllerElement new];record.element=element;record.gesture=element.preferredSystemGestureState;
        if([element isKindOfClass:GCControllerButtonInput.class])record.handler=((GCControllerButtonInput *)element).valueChangedHandler;
        else if([element isKindOfClass:GCControllerAxisInput.class])record.handler=((GCControllerAxisInput *)element).valueChangedHandler;
        [NWSavedControllerElements addObject:record];
    }
}
static void NWRestoreControllerOwnership(void){
    for(GCController *controller in GCController.controllers)ShutdownController(controller);
    for(NWPSPOpenSavedControllerElement *record in NWSavedControllerElements){
        record.element.preferredSystemGestureState=record.gesture;
        if([record.element isKindOfClass:GCControllerButtonInput.class])((GCControllerButtonInput *)record.element).valueChangedHandler=(GCControllerButtonValueChangedHandler)record.handler;
        else if([record.element isKindOfClass:GCControllerAxisInput.class])((GCControllerAxisInput *)record.element).valueChangedHandler=(GCControllerAxisValueChangedHandler)record.handler;
    }
    [NWSavedControllerElements removeAllObjects];
}
@interface PPSSPPViewController(NWPSPOpenPhysicalOwnership)
- (void)nw_wayfinderSetupController:(GCController *)controller;
- (BOOL)nw_wayfinderPrefersStatusBarHidden;
- (void)nw_wayfinderControllerConnected:(NSNotification *)notification;
- (void)nw_wayfinderControllerDisconnected:(NSNotification *)notification;
@end
@implementation PPSSPPViewController(NWPSPOpenPhysicalOwnership)
+ (void)load{
    Method original=class_getInstanceMethod(self,@selector(setupController:));
    Method replacement=class_getInstanceMethod(self,@selector(nw_wayfinderSetupController:));
    if(original && replacement)method_exchangeImplementations(original,replacement);
    original=class_getInstanceMethod(self,NSSelectorFromString(@"controllerDidConnect:"));replacement=class_getInstanceMethod(self,@selector(nw_wayfinderControllerConnected:));
    if(original && replacement)method_exchangeImplementations(original,replacement);
    original=class_getInstanceMethod(self,NSSelectorFromString(@"controllerDidDisconnect:"));replacement=class_getInstanceMethod(self,@selector(nw_wayfinderControllerDisconnected:));
    if(original && replacement)method_exchangeImplementations(original,replacement);
    original=class_getInstanceMethod(self,@selector(prefersStatusBarHidden));replacement=class_getInstanceMethod(self,@selector(nw_wayfinderPrefersStatusBarHidden));
    if(original && replacement)method_exchangeImplementations(original,replacement);
}
- (BOOL)nw_wayfinderPrefersStatusBarHidden{UIViewController *host=NWStatusBarHost;return host?host.prefersStatusBarHidden:[self nw_wayfinderPrefersStatusBarHidden];}
- (void)nw_wayfinderSetupController:(GCController *)controller{
    if(!NWPhysicalSessionEnabled)return;
    NWCaptureControllerOwnership(controller);[self nw_wayfinderSetupController:controller];
}
- (void)nw_wayfinderControllerConnected:(NSNotification *)notification{if(NWPhysicalSessionEnabled)[self nw_wayfinderControllerConnected:notification];}
- (void)nw_wayfinderControllerDisconnected:(NSNotification *)notification{if(NWPhysicalSessionEnabled)[self nw_wayfinderControllerDisconnected:notification];}
@end

static void NWReleasePhysicalKeys(void){
    const InputKeyCode buttons[]={NKCODE_BUTTON_1,NKCODE_BUTTON_2,NKCODE_BUTTON_3,NKCODE_BUTTON_4,NKCODE_BUTTON_L1,NKCODE_BUTTON_R1,NKCODE_BUTTON_THUMBL,NKCODE_BUTTON_THUMBR,NKCODE_BUTTON_SELECT,NKCODE_BUTTON_START,NKCODE_DPAD_UP,NKCODE_DPAD_DOWN,NKCODE_DPAD_LEFT,NKCODE_DPAD_RIGHT,NKCODE_HOME};
    for(auto code:buttons){KeyInput event;event.deviceId=DEVICE_ID_PAD_0;event.keyCode=code;event.flags=KeyInputFlags::UP;NativeKey(event);}
    const InputAxis axes[]={JOYSTICK_AXIS_X,JOYSTICK_AXIS_Y,JOYSTICK_AXIS_Z,JOYSTICK_AXIS_RZ,JOYSTICK_AXIS_LTRIGGER,JOYSTICK_AXIS_RTRIGGER};
    for(auto axis:axes){AxisInput event;event.deviceId=DEVICE_ID_PAD_0;event.axisId=axis;event.value=0;NativeAxis(&event,1);}
}
static int NWPSPAction(NSString *name){
    NSDictionary *actions=@{@"cross":@(CTRL_CROSS),@"circle":@(CTRL_CIRCLE),@"square":@(CTRL_SQUARE),@"triangle":@(CTRL_TRIANGLE),@"l":@(CTRL_LTRIGGER),@"r":@(CTRL_RTRIGGER),@"select":@(CTRL_SELECT),@"start":@(CTRL_START),@"up":@(CTRL_UP),@"down":@(CTRL_DOWN),@"left":@(CTRL_LEFT),@"right":@(CTRL_RIGHT)};
    return [actions[name] intValue];
}
static void NWApplyPhysicalPreferences(void){
    NSUserDefaults *defaults=NSUserDefaults.standardUserDefaults;
    NSDictionary *stored=[defaults dictionaryForKey:@"nw.psp.controller.mapping"] ?: @{};
    float deadzone=[defaults objectForKey:@"nw.psp.controller.deadzone"] ? [defaults floatForKey:@"nw.psp.controller.deadzone"]:0.08f;
    bool invertX=[defaults boolForKey:@"nw.psp.controller.invertX"],invertY=[defaults boolForKey:@"nw.psp.controller.invertY"];
    System_RunOnMainThread([stored,deadzone,invertX,invertY]{
        struct Binding{const char *name;InputMapping input;const char *fallback;};
        const Binding bindings[]={
            {"a",{DEVICE_ID_PAD_0,NKCODE_BUTTON_2},"cross"},{"b",{DEVICE_ID_PAD_0,NKCODE_BUTTON_3},"circle"},
            {"x",{DEVICE_ID_PAD_0,NKCODE_BUTTON_4},"square"},{"y",{DEVICE_ID_PAD_0,NKCODE_BUTTON_1},"triangle"},
            {"l1",{DEVICE_ID_PAD_0,NKCODE_BUTTON_L1},"l"},{"r1",{DEVICE_ID_PAD_0,NKCODE_BUTTON_R1},"r"},
            {"l2",{DEVICE_ID_PAD_0,JOYSTICK_AXIS_LTRIGGER,1},"none"},{"r2",{DEVICE_ID_PAD_0,JOYSTICK_AXIS_RTRIGGER,1},"none"},
            {"options",{DEVICE_ID_PAD_0,NKCODE_BUTTON_SELECT},"select"},{"menu",{DEVICE_ID_PAD_0,NKCODE_BUTTON_START},"start"},
            {"l3",{DEVICE_ID_PAD_0,NKCODE_BUTTON_THUMBL},"none"},{"r3",{DEVICE_ID_PAD_0,NKCODE_BUTTON_THUMBR},"none"},
            {"up",{DEVICE_ID_PAD_0,NKCODE_DPAD_UP},"up"},{"down",{DEVICE_ID_PAD_0,NKCODE_DPAD_DOWN},"down"},
            {"left",{DEVICE_ID_PAD_0,NKCODE_DPAD_LEFT},"left"},{"right",{DEVICE_ID_PAD_0,NKCODE_DPAD_RIGHT},"right"}};
        size_t count=0;const auto *keys=KeyMap::GetMappableKeys(&count);
        for(size_t k=0;k<count;k++){
            std::vector<KeyMap::MultiInputMapping> mappings;KeyMap::InputMappingsFromPspButton(keys[k].key,&mappings,false);
            for(int i=(int)mappings.size()-1;i>=0;i--){
                bool controlled=false;
                for(const auto &input:mappings[i].mappings){
                    if(input.deviceId!=DEVICE_ID_PAD_0 && input.deviceId!=DEVICE_ID_ANY)continue;
                    for(const auto &binding:bindings)if(input==binding.input)controlled=true;
                    if(input.IsAxis()){int sign=0;int axis=input.Axis(&sign);if(axis==JOYSTICK_AXIS_X || axis==JOYSTICK_AXIS_Y)controlled=true;}
                }
                if(controlled)KeyMap::DeleteNthMapping(keys[k].key,i);
            }
        }
        for(const auto &binding:bindings){
            id candidate=stored[@(binding.name)];NSString *action=[candidate isKindOfClass:NSString.class] ? candidate:@(binding.fallback);
            int target=NWPSPAction(action);if(target)KeyMap::SetInputMapping(target,KeyMap::MultiInputMapping(binding.input),false);
        }
        for(auto axis:{JOYSTICK_AXIS_X,JOYSTICK_AXIS_Y}){
            bool invert=axis==JOYSTICK_AXIS_X?invertX:invertY;int minKey=axis==JOYSTICK_AXIS_X?VIRTKEY_AXIS_X_MIN:VIRTKEY_AXIS_Y_MIN;int maxKey=axis==JOYSTICK_AXIS_X?VIRTKEY_AXIS_X_MAX:VIRTKEY_AXIS_Y_MAX;
            int minimumDirection=axis==JOYSTICK_AXIS_Y?1:-1;if(invert)minimumDirection=-minimumDirection;
            KeyMap::SetInputMapping(minKey,KeyMap::MultiInputMapping(InputMapping(DEVICE_ID_PAD_0,axis,minimumDirection)),false);
            KeyMap::SetInputMapping(maxKey,KeyMap::MultiInputMapping(InputMapping(DEVICE_ID_PAD_0,axis,-minimumDirection)),false);
        }
        g_Config.fAnalogDeadzone=std::clamp(deadzone,0.0f,0.5f);g_Config.bAnalogIsCircular=true;KeyMap::UpdateNativeMenuKeys();g_Config.Save("Wayfinder physical controller");
    });
}

#if defined(NW_HOST_FRONTEND)
static void NWPresentSettings(UIViewController *presenter, void(^onClose)(void)=nil){if(onClose)onClose();}
#else
static BOOL NWSettingsPending=NO;
static NWPSPSettingsController *NWCurrentPSPSettings;
static UIButton *NWNativeSettingsReturn;
static NSTimer *NWNativeSettingsTimer;
static void NWPresentSettings(UIViewController *presenter, void(^onClose)(void)=nil){
    if(NWSettingsPending || NWCurrentPSPSettings || presenter.presentedViewController){if(onClose)onClose();return;}
    NWSettingsPending=YES;
    System_RunOnMainThread([presenter,onClose]{
        BOOL ownsPause=NO;
        if(GetUIState()==UISTATE_INGAME && !Core_IsStepping()){Core_Break(BreakReason::UIPause);ownsPause=Core_IsStepping();}
        dispatch_async(dispatch_get_main_queue(),^{
            __weak UIViewController *weakPresenter=presenter;
            void (^finish)(void)=^{
                [NWNativeSettingsTimer invalidate];NWNativeSettingsTimer=nil;
                [NWNativeSettingsReturn removeFromSuperview];NWNativeSettingsReturn=nil;
                void (^clean)(void)=^{
                    NWCurrentPSPSettings=nil;NWSettingsPending=NO;
                    System_RunOnMainThread([ownsPause,onClose]{
                        if(ownsPause && Core_IsStepping() && Core_BreakReason()==BreakReason::UIPause)Core_Resume();
                        if(onClose)dispatch_async(dispatch_get_main_queue(),onClose);
                    });
                };
                if(weakPresenter.presentedViewController==NWCurrentPSPSettings)[weakPresenter dismissViewControllerAnimated:YES completion:clean];else clean();
            };
            [NWPSPNativeSettings open:^(NSDictionary *schema,NSString *error){
                if(error || !weakPresenter.view.window || weakPresenter.presentedViewController){
                    if(error){if(weakPresenter.view.window && !weakPresenter.presentedViewController){UIAlertController *alert=[UIAlertController alertControllerWithTitle:@"Impostazioni PSP" message:error preferredStyle:UIAlertControllerStyleAlert];[alert addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:^(UIAlertAction *a){dispatch_async(dispatch_get_main_queue(),finish);}]];[weakPresenter presentViewController:alert animated:YES completion:nil];}else finish();}
                    else [NWPSPNativeSettings command:@"close" values:@{} completion:^(NSDictionary *,NSString *,BOOL){}];
                    return;
                }
                NWSettingsPending=NO;
                NWCurrentPSPSettings=(NWPSPSettingsController *)[NWPSPSettingsController make:schema action:^(NSString *action,NSDictionary *values){
#if !defined(NW_UNIFIED_ENGINE)
                    if([action isEqualToString:@"service"]){NWPSPOpenServiceSettings(NWCurrentPSPSettings);return;}
                    if([action isEqualToString:@"service-check"]){NWPSPOpenServiceVerify(NWCurrentPSPSettings);return;}
#endif
                    [NWPSPNativeSettings command:action values:values completion:^(NSDictionary *updated,NSString *message,BOOL nativePanel){
                        [NWCurrentPSPSettings update:updated error:message];
                        if(nativePanel && weakPresenter.presentedViewController==NWCurrentPSPSettings){
                            [weakPresenter dismissViewControllerAnimated:YES completion:^{
                                NWNativeSettingsReturn=[UIButton buttonWithType:UIButtonTypeSystem];
                                [NWNativeSettingsReturn setTitle:@"Torna all’elenco" forState:UIControlStateNormal];
                                NWNativeSettingsReturn.titleLabel.font=[UIFont fontWithName:@"Georgia" size:14];
                                NWNativeSettingsReturn.backgroundColor=UIColor.secondarySystemBackgroundColor;
                                NWNativeSettingsReturn.layer.cornerRadius=12;NWNativeSettingsReturn.accessibilityIdentifier=@"nw.psp.native.return";
                                NWNativeSettingsReturn.frame=CGRectMake(20,weakPresenter.view.safeAreaInsets.top+8,170,40);
                                [NWNativeSettingsReturn addAction:[UIAction actionWithHandler:^(__kindof UIAction *a){
                                    if(!weakPresenter.presentedViewController){
                                        [NWPSPNativeSettings command:@"page" values:@{@"page":updated[@"page"] ?: @""} completion:^(NSDictionary *fresh,NSString *error,BOOL native){
                                            [NWCurrentPSPSettings update:fresh error:error];
                                            if(fresh && !native && NWCurrentPSPSettings && !weakPresenter.presentedViewController){
                                                [NWNativeSettingsTimer invalidate];NWNativeSettingsTimer=nil;[NWNativeSettingsReturn removeFromSuperview];NWNativeSettingsReturn=nil;
                                                [weakPresenter presentViewController:NWCurrentPSPSettings animated:YES completion:nil];
                                            }
                                        }];
                                    }
                                }] forControlEvents:UIControlEventTouchUpInside];
                                [weakPresenter.view addSubview:NWNativeSettingsReturn];
                                NWNativeSettingsReturn.enabled=NO;
                                NWNativeSettingsTimer=[NSTimer scheduledTimerWithTimeInterval:0.2 repeats:YES block:^(NSTimer *t){[NWPSPNativeSettings nativeRootVisible:^(BOOL visible){NWNativeSettingsReturn.enabled=visible;NWNativeSettingsReturn.hidden=!visible;}];}];
                                if([action isEqualToString:@"native"])[NWPSPNativeSettings command:@"activate-native" values:values completion:^(NSDictionary *state,NSString *message,BOOL native){[NWCurrentPSPSettings update:state error:message];}];
                            }];
                        }
                    }];
                }];
                NWCurrentPSPSettings.modalPresentationStyle=UIModalPresentationFullScreen;
                [presenter presentViewController:NWCurrentPSPSettings animated:YES completion:nil];
            } closed:finish];
        });
    });
}
#endif
#if !defined(NW_HOST_FRONTEND)
@interface NWPSPOpenHome:UIViewController<UITableViewDataSource,UITableViewDelegate,UIDocumentPickerDelegate>
@property UITableView *table;
@property NSArray<NSURL *> *games;
@property(copy) void (^play)(NSURL *);
@property UILabel *status;
@end
@implementation NWPSPOpenHome
- (void)viewDidLoad{
    [super viewDidLoad];self.view.backgroundColor=UIColor.systemBackgroundColor;self.title=@"Nihon-go Games Wayfinder";
    self.navigationItem.leftBarButtonItem=[[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"plus"] style:UIBarButtonItemStylePlain target:self action:@selector(importGames)];
    self.navigationItem.rightBarButtonItem=[[UIBarButtonItem alloc] initWithImage:[UIImage systemImageNamed:@"slider.horizontal.3"] style:UIBarButtonItemStylePlain target:self action:@selector(options)];
    self.navigationItem.rightBarButtonItem.accessibilityIdentifier=@"nw.open.settings";
    UINavigationBarAppearance *appearance=[UINavigationBarAppearance new];[appearance configureWithDefaultBackground];appearance.titleTextAttributes=@{NSFontAttributeName:[UIFont fontWithName:@"Georgia" size:17]};appearance.largeTitleTextAttributes=@{NSFontAttributeName:[UIFont fontWithName:@"Georgia" size:30]};self.navigationController.navigationBar.standardAppearance=appearance;self.navigationController.navigationBar.scrollEdgeAppearance=appearance;
    self.table=[[UITableView alloc] initWithFrame:CGRectZero style:UITableViewStyleInsetGrouped];self.table.dataSource=self;self.table.delegate=self;self.table.accessibilityIdentifier=@"nw.open.library";[self.view addSubview:self.table];
    UIView *header=[[UIView alloc] initWithFrame:CGRectMake(0,0,self.view.bounds.size.width,290)];
    UIImageView *banner=[[UIImageView alloc] initWithImage:[UIImage imageNamed:@"AdventureGarden.png"]];banner.tag=900;banner.contentMode=UIViewContentModeScaleAspectFill;banner.clipsToBounds=YES;banner.frame=CGRectMake(16,8,header.bounds.size.width-32,230);banner.layer.cornerRadius=24;[header addSubview:banner];
    UIView *shade=[[UIView alloc] initWithFrame:banner.bounds];shade.autoresizingMask=UIViewAutoresizingFlexibleWidth|UIViewAutoresizingFlexibleHeight;shade.backgroundColor=[UIColor colorWithWhite:0 alpha:0.26];[banner addSubview:shade];
    UIImageView *logo=[[UIImageView alloc] initWithImage:[UIImage imageNamed:@"WayfinderCompass.png"]];logo.frame=CGRectMake(18,28,62,62);logo.layer.shadowColor=UIColor.whiteColor.CGColor;logo.layer.shadowRadius=12;logo.layer.shadowOpacity=0.6;[banner addSubview:logo];
    UILabel *title=[UILabel new];title.text=@"Nihon-go\nGames Wayfinder";title.numberOfLines=2;title.font=[UIFont fontWithName:@"Georgia" size:25];title.textColor=UIColor.whiteColor;title.frame=CGRectMake(94,24,banner.bounds.size.width-108,80);title.layer.shadowColor=UIColor.blackColor.CGColor;title.layer.shadowOpacity=0.9;title.layer.shadowRadius=8;[banner addSubview:title];
    UILabel *slogan=[UILabel new];slogan.text=@"Find your way through Japanese games";slogan.font=[UIFont fontWithName:@"Georgia" size:12];slogan.textColor=UIColor.whiteColor;slogan.frame=CGRectMake(18,184,banner.bounds.size.width-36,28);slogan.autoresizingMask=UIViewAutoresizingFlexibleWidth;[banner addSubview:slogan];
    self.status=[UILabel new];self.status.text=@"I tuoi giochi PSP · motore PPSSPP";self.status.font=[UIFont fontWithName:@"Georgia" size:12];self.status.textColor=UIColor.secondaryLabelColor;self.status.frame=CGRectMake(24,246,header.bounds.size.width-48,36);self.status.autoresizingMask=UIViewAutoresizingFlexibleWidth;[header addSubview:self.status];self.table.tableHeaderView=header;
    [self reloadGames];
}
- (void)viewDidLayoutSubviews{[super viewDidLayoutSubviews];self.table.frame=self.view.bounds;UIView *header=self.table.tableHeaderView;if(header.bounds.size.width!=self.view.bounds.size.width){CGRect frame=header.frame;frame.size.width=self.view.bounds.size.width;header.frame=frame;self.table.tableHeaderView=header;}[header viewWithTag:900].frame=CGRectMake(16,8,self.table.bounds.size.width-32,230);}
- (void)viewWillAppear:(BOOL)animated{[super viewWillAppear:animated];[self reloadGames];}
- (void)reloadGames{
    NSMutableArray *games=[NSMutableArray new];NSDirectoryEnumerator *enumerator=[NSFileManager.defaultManager enumeratorAtURL:NWGames() includingPropertiesForKeys:@[NSURLIsRegularFileKey] options:NSDirectoryEnumerationSkipsHiddenFiles errorHandler:nil];
    for(NSURL *file in enumerator){NSNumber *regular=nil;[file getResourceValue:&regular forKey:NSURLIsRegularFileKey error:nil];if(regular.boolValue && [@[@"iso",@"cso",@"chd",@"pbp",@"elf"] containsObject:file.pathExtension.lowercaseString])[games addObject:file];}
    self.games=[games sortedArrayUsingComparator:^NSComparisonResult(NSURL *a,NSURL *b){return [a.lastPathComponent localizedStandardCompare:b.lastPathComponent];}];[self.table reloadData];
}
- (NSInteger)tableView:(UITableView *)table numberOfRowsInSection:(NSInteger)section{return MAX(1,self.games.count);}
- (UITableViewCell *)tableView:(UITableView *)table cellForRowAtIndexPath:(NSIndexPath *)index{
    UITableViewCell *cell=[[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:nil];
    cell.detailTextLabel.font=[UIFont fontWithName:@"Georgia" size:12];cell.textLabel.font=[UIFont fontWithName:@"Georgia" size:18];cell.textLabel.numberOfLines=2;cell.imageView.image=[UIImage systemImageNamed:@"gamecontroller"];cell.tintColor=[UIColor colorWithRed:0.58 green:0.42 blue:0.77 alpha:1];
    if(!self.games.count){cell.textLabel.text=@"Porta qui la tua prossima avventura";cell.detailTextLabel.text=@"Aggiungi ISO, CSO, CHD, PBP o archivi da File.";}else{NSURL *url=self.games[index.row];cell.textLabel.text=url.URLByDeletingPathExtension.lastPathComponent;cell.detailTextLabel.text=@"PSP · Tocca per giocare";cell.accessoryType=UITableViewCellAccessoryDisclosureIndicator;cell.accessibilityIdentifier=[@"nw.open.game." stringByAppendingString:url.lastPathComponent];}
    return cell;
}
- (void)tableView:(UITableView *)table didSelectRowAtIndexPath:(NSIndexPath *)index{[table deselectRowAtIndexPath:index animated:YES];if(self.games.count){self.play(self.games[index.row]);}else{[self importGames];}}
- (void)importGames{
    UIDocumentPickerViewController *picker=[[UIDocumentPickerViewController alloc] initForOpeningContentTypes:@[UTTypeData] asCopy:NO];picker.allowsMultipleSelection=YES;picker.delegate=self;[self presentViewController:picker animated:YES completion:nil];
}
- (void)documentPicker:(UIDocumentPickerViewController *)controller didPickDocumentsAtURLs:(NSArray<NSURL *> *)urls{
    self.status.text=@"Aggiungo i giochi…";
    dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),^{
        NSUInteger copied=0;NSMutableArray *errors=[NSMutableArray new];
        for(NSURL *url in urls){BOOL scoped=[url startAccessingSecurityScopedResource];NSError *error=nil;
            NSString *ext=url.pathExtension.lowercaseString;
            NSURL *temporary=[[NSURL fileURLWithPath:NSTemporaryDirectory()] URLByAppendingPathComponent:NSUUID.UUID.UUIDString isDirectory:YES];
            NSMutableArray<NWPSPArchiveMember *> *members=[NSMutableArray new];
            if([@[@"zip",@"7z",@"rar",@"tar",@"gz",@"gzip",@"bz2",@"bzip2",@"xz",@"lzma",@"tgz",@"tbz",@"tbz2",@"txz"] containsObject:ext]){
                [NSFileManager.defaultManager createDirectoryAtURL:temporary withIntermediateDirectories:YES attributes:nil error:&error];
                if(!error){NSArray *found=[NWPSPArchiveReader extract:url into:temporary error:&error];if(found)[members addObjectsFromArray:found];}
                if(!error && !members.count)[errors addObject:[url.lastPathComponent stringByAppendingString:@": nessuna immagine PSP presente."]];
                for(NWPSPArchiveMember *member in members){if(!member.temporaryURL)continue;NSURL *target=[NWGames() URLByAppendingPathComponent:member.name];if(![NSFileManager.defaultManager fileExistsAtPath:target.path] && [NSFileManager.defaultManager copyItemAtURL:member.temporaryURL toURL:target error:&error])copied++;if(error)break;}
            }else if([@[@"iso",@"cso",@"chd",@"pbp",@"elf"] containsObject:ext]){
                NSURL *target=[NWGames() URLByAppendingPathComponent:url.lastPathComponent];if(![NSFileManager.defaultManager fileExistsAtPath:target.path] && [NSFileManager.defaultManager copyItemAtURL:url toURL:target error:&error])copied++;
            }else{[errors addObject:[url.lastPathComponent stringByAppendingString:@": formato non supportato."]];}
            if(error)[errors addObject:error.localizedDescription];
            [NSFileManager.defaultManager removeItemAtURL:temporary error:nil];
            if(scoped)[url stopAccessingSecurityScopedResource];
        }
        dispatch_async(dispatch_get_main_queue(),^{[self reloadGames];self.status.text=[NSString stringWithFormat:@"%lu giochi aggiunti",(unsigned long)copied];if(errors.count){UIAlertController *alert=[UIAlertController alertControllerWithTitle:@"Importazione" message:[errors componentsJoinedByString:@"\n"] preferredStyle:UIAlertControllerStyleAlert];[alert addAction:[UIAlertAction actionWithTitle:@"Va bene" style:UIAlertActionStyleDefault handler:nil]];[self presentViewController:alert animated:YES completion:nil];}});
    });
}
- (void)options{NWPresentSettings(self);}

@end
#endif

@interface NWPSPOpenCoordinator:NSObject
@property(weak) UIViewController *host;
@property UIViewController *controls;
@property UIView *gameViewport;
@property UIButton *study;
@property UIButton *menu;
@property UIViewController *hostChrome;
@property (copy) void (^hostLayout)(CGRect viewport, BOOL playing, BOOL physical);
@property CGRect hostViewport;
- (void)releaseKeys;
- (void)detach;
- (void)hostButtons:(uint32_t)bits;
- (void)hostAnalogX:(float)x y:(float)y;
@property CADisplayLink *displayLink;
@property BOOL shownHome;
@property BOOL wasPlaying;
@property BOOL physicalMode;
@property BOOL nativePresentation;
@property BOOL capturing;
@property NSUInteger captureRevision;
@property CGRect previousBounds;
@property UIEdgeInsets previousInsets;
@end
@implementation NWPSPOpenCoordinator {
    NSMutableArray *_observers;
    std::map<std::string,uint16_t> _sources;
    uint32_t _previousButtons;
    uint32_t _hostButtons;
}
- (void)attach:(UIViewController *)host{
    self.host=host;__weak NWPSPOpenCoordinator *weak=self;
    _observers=[NSMutableArray array];NSNotificationCenter *center=NSNotificationCenter.defaultCenter;
    for(NSNotificationName name in @[GCControllerDidConnectNotification,GCControllerDidDisconnectNotification,UIApplicationDidBecomeActiveNotification]){
        [_observers addObject:[center addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *notification){
            NWPSPOpenCoordinator *coordinator=weak;if(!coordinator || !NWPhysicalSessionEnabled)return;[coordinator releaseKeys];NWReleasePhysicalKeys();
        }]];
    }
    [_observers addObject:[center addObserverForName:UIApplicationWillResignActiveNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *notification){if(NWPhysicalSessionEnabled){[weak releaseKeys];NWReleasePhysicalKeys();}}]];
    [_observers addObject:[center addObserverForName:@"NWPSPControllerPreferencesChanged" object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *notification){
        if(!NWPhysicalSessionEnabled)return;[weak releaseKeys];NWReleasePhysicalKeys();NWApplyPhysicalPreferences();
    }]];
    [_observers addObject:[center addObserverForName:@"NWPSPPresentationChanged" object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *notification){
        [weak releaseKeys];NWReleasePhysicalKeys();
        System_RunOnMainThread([]{System_PostUIMessage(UIMessage::RECREATE_VIEWS);});
    }]];
    self.gameViewport=[UIView new];self.gameViewport.userInteractionEnabled=NO;self.gameViewport.isAccessibilityElement=YES;self.gameViewport.accessibilityTraits=UIAccessibilityTraitImage;self.gameViewport.accessibilityIdentifier=@"nw.open.frame";self.gameViewport.accessibilityLabel=@"Schermo del gioco PSP";[host.view addSubview:self.gameViewport];
    self.controls=[NWPSPOpenControlsController make:^(uint16_t mask,NSString *source){[weak keys:mask source:source];} analog:^(float x,float y){if(GetUIState()==UISTATE_INGAME)__CtrlSetAnalogXY(CTRL_STICK_LEFT,x,y);}];
    [host addChildViewController:self.controls];[host.view addSubview:self.controls.view];[self.controls didMoveToParentViewController:host];
    self.study=[UIButton buttonWithType:UIButtonTypeCustom];[self.study setImage:[UIImage imageNamed:@"WayfinderCompass.png"] forState:UIControlStateNormal];self.study.imageView.contentMode=UIViewContentModeScaleAspectFit;self.study.accessibilityLabel=@"Studia con Wayfinder";self.study.accessibilityIdentifier=@"nw.open.study";[self.study addTarget:self action:@selector(studyGame) forControlEvents:UIControlEventTouchUpInside];[host.view addSubview:self.study];
    self.menu=[UIButton buttonWithType:UIButtonTypeSystem];[self.menu setImage:[UIImage systemImageNamed:@"ellipsis"] forState:UIControlStateNormal];self.menu.tintColor=UIColor.whiteColor;self.menu.backgroundColor=[UIColor colorWithWhite:0.13 alpha:0.9];self.menu.layer.cornerRadius=22;self.menu.accessibilityLabel=@"Impostazioni PSP";self.menu.accessibilityIdentifier=@"nw.open.menu";[self.menu addTarget:self action:@selector(openMenu) forControlEvents:UIControlEventTouchUpInside];[host.view addSubview:self.menu];
    self.displayLink=[CADisplayLink displayLinkWithTarget:self selector:@selector(update)];self.displayLink.preferredFrameRateRange=CAFrameRateRangeMake(10,30,20);[self.displayLink addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
}
- (void)detach{
    [self.displayLink invalidate];self.displayLink=nil;
    for(id observer in _observers)[NSNotificationCenter.defaultCenter removeObserver:observer];
    _observers=nil;
    UIViewController *chrome=self.hostChrome;
    if(chrome){[chrome willMoveToParentViewController:nil];[chrome.view removeFromSuperview];[chrome removeFromParentViewController];}
    self.hostChrome=nil;self.hostLayout=nil;
}
- (void)keys:(uint16_t)mask source:(NSString *)source{
    if(GetUIState()!=UISTATE_INGAME)return;_sources[source.UTF8String]=mask;uint16_t all=0;for(auto entry:_sources)all|=entry.second;
    const uint32_t mapping[]={CTRL_RIGHT,CTRL_LEFT,CTRL_UP,CTRL_DOWN,CTRL_CIRCLE,CTRL_CROSS,CTRL_SELECT,CTRL_START,CTRL_LTRIGGER,CTRL_RTRIGGER,CTRL_TRIANGLE,CTRL_SQUARE};
    uint32_t bits=0;for(int i=0;i<12;i++)if(all&(1<<i))bits|=mapping[i];__CtrlUpdateButtons(bits,(_previousButtons & ~bits));_previousButtons=bits;
}
- (void)releaseKeys{__CtrlUpdateButtons(0,_previousButtons|_hostButtons);__CtrlSetAnalogXY(0,0,0);_previousButtons=0;_hostButtons=0;_sources.clear();}
- (void)hostButtons:(uint32_t)bits{
    if(GetUIState()!=UISTATE_INGAME)bits=0;
    if(bits==_hostButtons)return;
    __CtrlUpdateButtons(bits&~_hostButtons,_hostButtons&~bits);_hostButtons=bits;
}
- (void)hostAnalogX:(float)x y:(float)y{if(GetUIState()==UISTATE_INGAME)__CtrlSetAnalogXY(CTRL_STICK_LEFT,x,y);}
- (void)update{
    UIViewController *host=self.host;if(!host){[self.displayLink invalidate];return;}
    BOOL playing=GetUIState()==UISTATE_INGAME;
    if(playing && !self.wasPlaying){NWReleasePhysicalKeys();}
    BOOL physical=[NWPSPOpenControlsController hidesTouchForController];
    if(physical!=self.physicalMode)[self releaseKeys];
    BOOL native=[NSUserDefaults.standardUserDefaults boolForKey:@"nw.psp.presentation.native"];
    const BOOL settings=NWPSPReadPresentation().settings;
    id padVisible=[NSUserDefaults.standardUserDefaults objectForKey:@"nw.pad.psp.visible"];
    const BOOL padHidden=[padVisible isKindOfClass:NSNumber.class] && ![padVisible boolValue];
    const BOOL hosted=self.hostChrome!=nil;
    const BOOL hostPad=hosted && !CGRectIsEmpty(self.hostViewport);
    if(playing && g_Config.iShowStatusFlags)g_Config.iShowStatusFlags=0;
    self.controls.view.hidden=settings || !playing || physical || native || padHidden || hostPad;
    self.gameViewport.hidden=settings || !playing;self.study.hidden=settings || !playing || hosted;self.menu.hidden=settings || hosted;
    [host.view viewWithTag:941].hidden=settings || hosted;
    CGRect bounds=host.view.bounds;UIEdgeInsets safe=host.view.window.safeAreaInsets;
    NWWayfinderGameGeometry layout=NWWayfinderGameLayout(bounds.size,safe,480.0/272.0,physical);
    self.menu.frame=layout.menu;self.study.frame=layout.study;
    [host.view viewWithTag:941].frame=layout.library;
    BOOL changed=!CGRectEqualToRect(bounds,self.previousBounds) || !UIEdgeInsetsEqualToEdgeInsets(safe,self.previousInsets);
    if(changed || playing!=self.wasPlaying || physical!=self.physicalMode || native!=self.nativePresentation){
        self.previousBounds=bounds;self.previousInsets=safe;self.controls.view.frame=bounds;
        if(playing){
            self.gameViewport.frame=layout.viewport;

        }
    }
    if(self.hostChrome){
        UIView *chrome=self.hostChrome.view;
        if(chrome.superview!=host.view){[host addChildViewController:self.hostChrome];[host.view addSubview:chrome];[self.hostChrome didMoveToParentViewController:host];}
        if(!CGRectEqualToRect(chrome.frame,bounds))chrome.frame=bounds;
        if(host.view.subviews.lastObject!=chrome)[host.view bringSubviewToFront:chrome];
        chrome.hidden=settings;
        if(self.hostLayout)self.hostLayout(self.gameViewport.frame,playing,physical);
    }
    const BOOL hostPicture=self.hostChrome!=nil && !CGRectIsEmpty(self.hostViewport);
    CGRect composition=hostPicture?self.hostViewport:[NWPSPOpenControlsController viewport:bounds.size insets:safe];
    if(hostPicture && playing)self.gameViewport.frame=composition;
    CGFloat base=MIN(bounds.size.width,bounds.size.height*480/272);
    NWPSPSetPresentation(native,playing,base>0 && bounds.size.height>0,base>0?composition.size.width/base:1,bounds.size.height>0?CGRectGetMidY(composition)/bounds.size.height:0.5,bounds.size.width>0?CGRectGetMidX(composition)/bounds.size.width:0.5,bounds.size.width>0?composition.size.width/bounds.size.width:0,bounds.size.height>0?composition.size.height/bounds.size.height:0,bounds.size.height>0?bounds.size.width/bounds.size.height:0);
    if(native!=self.nativePresentation)System_RunOnMainThread([]{System_PostUIMessage(UIMessage::RECREATE_VIEWS);});
    self.nativePresentation=native;
    const auto output=NWPSPReadPresentation();
    if(playing && output.outputValid && ((bounds.size.width>bounds.size.height)==(output.canvasW>output.canvasH)))
        self.gameViewport.frame=CGRectMake(output.outputX*bounds.size.width,output.outputY*bounds.size.height,output.outputW*bounds.size.width,output.outputH*bounds.size.height);
    if(!self.shownHome && GetUIState()==UISTATE_MENU && !host.presentedViewController){self.shownHome=YES;[self showHome];}
    if(self.wasPlaying && !playing)[self releaseKeys];self.wasPlaying=playing;self.physicalMode=physical;
}
- (void)showHome{
#if !defined(NW_UNIFIED_ENGINE)
    if([NSProcessInfo.processInfo.arguments containsObject:@"--uitesting-wayfinder-structure"]){NWPSPOpenStudyPreview(self.host);return;}
#endif
#if !defined(NW_HOST_FRONTEND)
    if(self.host.presentedViewController)return;NWPSPOpenHome *home=[NWPSPOpenHome new];__weak NWPSPOpenCoordinator *weak=self;
    home.play=^(NSURL *url){[NSUserDefaults.standardUserDefaults setObject:url.lastPathComponent forKey:@"nw.open.current-game"];[weak.host dismissViewControllerAnimated:YES completion:^{System_RunOnMainThread([url,host=weak.host]{if(!NWPSPAllowSelectedCPU(host))return;System_PostUIMessage(UIMessage::REQUEST_GAME_BOOT,std::string(url.path.UTF8String));});}];};
    UINavigationController *navigation=[[UINavigationController alloc] initWithRootViewController:home];navigation.modalPresentationStyle=UIModalPresentationFullScreen;[self.host presentViewController:navigation animated:NO completion:nil];
#endif
}
- (void)openMenu{
    if(self.host.presentedViewController)return;[self releaseKeys];NWReleasePhysicalKeys();NWPresentSettings(self.host);
}

- (void)studyGame{
    if(self.capturing || self.host.presentedViewController || GetUIState()!=UISTATE_INGAME)return;self.capturing=YES;[self releaseKeys];NWReleasePhysicalKeys();
    NSUInteger revision=++self.captureRevision;
    NSString *path=[NSTemporaryDirectory() stringByAppendingPathComponent:[NSUUID.UUID.UUIDString stringByAppendingPathExtension:@"png"]];__weak NWPSPOpenCoordinator *weak=self;
    System_RunOnMainThread([weak,path,revision]{
    ScheduleScreenshot(Path(path.UTF8String),ScreenshotFormat::PNG,ScreenshotType::Display,1280,[weak,path,revision](ScreenshotResult result){
        BOOL ownsPause=NO;
        if(result==ScreenshotResult::Success && GetUIState()==UISTATE_INGAME && !Core_IsStepping()){
            Core_Break(BreakReason::UIPause);ownsPause=Core_IsStepping();
        }
        dispatch_async(dispatch_get_main_queue(),^{
            NWPSPOpenCoordinator *self=weak;
            void (^resume)(void)=^{if(ownsPause)System_RunOnMainThread([]{if(Core_IsStepping() && Core_BreakReason()==BreakReason::UIPause)Core_Resume();});};
            if(!self || revision!=self.captureRevision){resume();[NSFileManager.defaultManager removeItemAtPath:path error:nil];return;}
            self.capturing=NO;
            UIImage *image=[UIImage imageWithContentsOfFile:path];[NSFileManager.defaultManager removeItemAtPath:path error:nil];
            if(!image || self.host.presentedViewController){resume();return;}
#if defined(NW_UNIFIED_ENGINE)
            resume();
#else
            NWPSPOpenStudyPresent(self.host,image,resume);
#endif
        });
    });
    });
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,8*NSEC_PER_SEC),dispatch_get_main_queue(),^{
        NWPSPOpenCoordinator *self=weak;if(!self || !self.capturing || revision!=self.captureRevision)return;
        self.capturing=NO;self.captureRevision++;
        if(self.host.presentedViewController || UIApplication.sharedApplication.applicationState!=UIApplicationStateActive)return;
        UIAlertController *alert=[UIAlertController alertControllerWithTitle:@"Fotogramma non disponibile" message:@"Il gioco resta utilizzabile. Riprendi e tocca nuovamente Wayfinder per riprovare." preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"Riprendi" style:UIAlertActionStyleCancel handler:nil]];[self.host presentViewController:alert animated:YES completion:nil];
    });
}
@end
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
static NWPSPOpenCoordinator *NWPSPCoordinator;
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
        NWPSPCoordinator=[NWPSPOpenCoordinator new];NWPSPCoordinator.shownHome=YES;[NWPSPCoordinator attach:NWPSPController];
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
