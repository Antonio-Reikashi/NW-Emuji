// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-2.0-or-later
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#import "NWOpenPlayer-Swift.h"
#if defined(NW_UNIFIED_ENGINE)
#import "NWWayfinderLayout.h"
#else
#import "NWOpenStudy.h"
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
@interface NWOpenSavedControllerElement:NSObject
@property GCControllerElement *element;
@property(copy) id handler;
@property GCSystemGestureState gesture;
@end
@implementation NWOpenSavedControllerElement @end
static NSMutableArray<NWOpenSavedControllerElement *> *NWSavedControllerElements;
static BOOL NWPhysicalSessionEnabled=YES;
static __weak UIViewController *NWStatusBarHost;
static void NWCaptureControllerOwnership(GCController *controller){
    if(!NWSavedControllerElements)NWSavedControllerElements=[NSMutableArray new];
    NSMutableSet *elements=[controller.physicalInputProfile.allElements mutableCopy];
    for(GCControllerDirectionPad *pad in controller.physicalInputProfile.dpads.allValues){
        [elements addObjectsFromArray:@[pad.up,pad.down,pad.left,pad.right,pad.xAxis,pad.yAxis]];
    }
    for(GCControllerElement *element in elements){
        BOOL saved=NO;for(NWOpenSavedControllerElement *record in NWSavedControllerElements)if(record.element==element){saved=YES;break;}
        if(saved)continue;
        NWOpenSavedControllerElement *record=[NWOpenSavedControllerElement new];record.element=element;record.gesture=element.preferredSystemGestureState;
        if([element isKindOfClass:GCControllerButtonInput.class])record.handler=((GCControllerButtonInput *)element).valueChangedHandler;
        else if([element isKindOfClass:GCControllerAxisInput.class])record.handler=((GCControllerAxisInput *)element).valueChangedHandler;
        [NWSavedControllerElements addObject:record];
    }
}
static void NWRestoreControllerOwnership(void){
    for(GCController *controller in GCController.controllers)ShutdownController(controller);
    for(NWOpenSavedControllerElement *record in NWSavedControllerElements){
        record.element.preferredSystemGestureState=record.gesture;
        if([record.element isKindOfClass:GCControllerButtonInput.class])((GCControllerButtonInput *)record.element).valueChangedHandler=(GCControllerButtonValueChangedHandler)record.handler;
        else if([record.element isKindOfClass:GCControllerAxisInput.class])((GCControllerAxisInput *)record.element).valueChangedHandler=(GCControllerAxisValueChangedHandler)record.handler;
    }
    [NWSavedControllerElements removeAllObjects];
}
@interface PPSSPPViewController(NWOpenPhysicalOwnership)
- (void)nw_wayfinderSetupController:(GCController *)controller;
- (BOOL)nw_wayfinderPrefersStatusBarHidden;
- (void)nw_wayfinderControllerConnected:(NSNotification *)notification;
- (void)nw_wayfinderControllerDisconnected:(NSNotification *)notification;
@end
@implementation PPSSPPViewController(NWOpenPhysicalOwnership)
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
                    if([action isEqualToString:@"service"]){NWOpenServiceSettings(NWCurrentPSPSettings);return;}
                    if([action isEqualToString:@"service-check"]){NWOpenServiceVerify(NWCurrentPSPSettings);return;}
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
@interface NWOpenHome:UIViewController<UITableViewDataSource,UITableViewDelegate,UIDocumentPickerDelegate>
@property UITableView *table;
@property NSArray<NSURL *> *games;
@property(copy) void (^play)(NSURL *);
@property UILabel *status;
@end
@implementation NWOpenHome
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
            NSMutableArray<NWArchiveMember *> *members=[NSMutableArray new];
            if([@[@"zip",@"7z",@"rar",@"tar",@"gz",@"gzip",@"bz2",@"bzip2",@"xz",@"lzma",@"tgz",@"tbz",@"tbz2",@"txz"] containsObject:ext]){
                [NSFileManager.defaultManager createDirectoryAtURL:temporary withIntermediateDirectories:YES attributes:nil error:&error];
                if(!error){NSArray *found=[NWArchiveReader extract:url into:temporary error:&error];if(found)[members addObjectsFromArray:found];}
                if(!error && !members.count)[errors addObject:[url.lastPathComponent stringByAppendingString:@": nessuna immagine PSP presente."]];
                for(NWArchiveMember *member in members){if(!member.temporaryURL)continue;NSURL *target=[NWGames() URLByAppendingPathComponent:member.name];if(![NSFileManager.defaultManager fileExistsAtPath:target.path] && [NSFileManager.defaultManager copyItemAtURL:member.temporaryURL toURL:target error:&error])copied++;if(error)break;}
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

@interface NWOpenCoordinator:NSObject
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
@implementation NWOpenCoordinator {
    NSMutableArray *_observers;
    std::map<std::string,uint16_t> _sources;
    uint32_t _previousButtons;
    uint32_t _hostButtons;
}
- (void)attach:(UIViewController *)host{
    self.host=host;__weak NWOpenCoordinator *weak=self;
    _observers=[NSMutableArray array];NSNotificationCenter *center=NSNotificationCenter.defaultCenter;
    for(NSNotificationName name in @[GCControllerDidConnectNotification,GCControllerDidDisconnectNotification,UIApplicationDidBecomeActiveNotification]){
        [_observers addObject:[center addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *notification){
            NWOpenCoordinator *coordinator=weak;if(!coordinator || !NWPhysicalSessionEnabled)return;[coordinator releaseKeys];NWReleasePhysicalKeys();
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
    self.controls=[NWOpenControlsController make:^(uint16_t mask,NSString *source){[weak keys:mask source:source];} analog:^(float x,float y){if(GetUIState()==UISTATE_INGAME)__CtrlSetAnalogXY(CTRL_STICK_LEFT,x,y);}];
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
    BOOL physical=[NWOpenControlsController hidesTouchForController];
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
    CGRect composition=hostPicture?self.hostViewport:[NWOpenControlsController viewport:bounds.size insets:safe];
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
    if([NSProcessInfo.processInfo.arguments containsObject:@"--uitesting-wayfinder-structure"]){NWOpenStudyPreview(self.host);return;}
#endif
#if !defined(NW_HOST_FRONTEND)
    if(self.host.presentedViewController)return;NWOpenHome *home=[NWOpenHome new];__weak NWOpenCoordinator *weak=self;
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
    NSString *path=[NSTemporaryDirectory() stringByAppendingPathComponent:[NSUUID.UUID.UUIDString stringByAppendingPathExtension:@"png"]];__weak NWOpenCoordinator *weak=self;
    System_RunOnMainThread([weak,path,revision]{
    ScheduleScreenshot(Path(path.UTF8String),ScreenshotFormat::PNG,ScreenshotType::Display,1280,[weak,path,revision](ScreenshotResult result){
        BOOL ownsPause=NO;
        if(result==ScreenshotResult::Success && GetUIState()==UISTATE_INGAME && !Core_IsStepping()){
            Core_Break(BreakReason::UIPause);ownsPause=Core_IsStepping();
        }
        dispatch_async(dispatch_get_main_queue(),^{
            NWOpenCoordinator *self=weak;
            void (^resume)(void)=^{if(ownsPause)System_RunOnMainThread([]{if(Core_IsStepping() && Core_BreakReason()==BreakReason::UIPause)Core_Resume();});};
            if(!self || revision!=self.captureRevision){resume();[NSFileManager.defaultManager removeItemAtPath:path error:nil];return;}
            self.capturing=NO;
            UIImage *image=[UIImage imageWithContentsOfFile:path];[NSFileManager.defaultManager removeItemAtPath:path error:nil];
            if(!image || self.host.presentedViewController){resume();return;}
#if defined(NW_UNIFIED_ENGINE)
            resume();
#else
            NWOpenStudyPresent(self.host,image,resume);
#endif
        });
    });
    });
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW,8*NSEC_PER_SEC),dispatch_get_main_queue(),^{
        NWOpenCoordinator *self=weak;if(!self || !self.capturing || revision!=self.captureRevision)return;
        self.capturing=NO;self.captureRevision++;
        if(self.host.presentedViewController || UIApplication.sharedApplication.applicationState!=UIApplicationStateActive)return;
        UIAlertController *alert=[UIAlertController alertControllerWithTitle:@"Fotogramma non disponibile" message:@"Il gioco resta utilizzabile. Riprendi e tocca nuovamente Wayfinder per riprovare." preferredStyle:UIAlertControllerStyleAlert];
        [alert addAction:[UIAlertAction actionWithTitle:@"Riprendi" style:UIAlertActionStyleCancel handler:nil]];[self.host presentViewController:alert animated:YES completion:nil];
    });
}
@end
@interface NWOpenBootstrap:NSObject @end
@implementation NWOpenBootstrap
+ (void)load{
    [NSNotificationCenter.defaultCenter addObserverForName:UIWindowDidBecomeVisibleNotification object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *notification){
        UIWindow *window=notification.object;UIViewController *host=window.rootViewController;
        if(![host isKindOfClass:NSClassFromString(@"PPSSPPViewController")])return;
        static NWOpenCoordinator *coordinator=nil;if(coordinator)return;coordinator=[NWOpenCoordinator new];[coordinator attach:host];
#if !defined(NW_UNIFIED_ENGINE)
        if([NSProcessInfo.processInfo.arguments containsObject:@"--wayfinder-check-service"])NWOpenServiceCheck();
#endif
    }];
}
@end

#include "Core/Config.h"
#include "Common/System/System.h"
#include <algorithm>
#include <vector>
namespace {
struct NWPSPOption { const char *name; int *intValue; bool *boolValue; int minimum; int maximum; bool gpu; int *mirrorInt = nullptr; bool *mirrorBool = nullptr; };
static std::vector<NWPSPOption> NWPSPOptions() {
    return {
        {"internalResolution", &g_Config.iInternalResolution, nullptr, 1, 5, true},
        {"textureFiltering", &g_Config.iTexFiltering, nullptr, 1, 4, true},
        {"anisotropy", &g_Config.iAnisotropyLevel, nullptr, 0, 4, true},
        {"displayFilter", &g_Config.displayLayoutLandscape.iDisplayFilter, nullptr, 1, 2, true, &g_Config.displayLayoutPortrait.iDisplayFilter},
        {"stretch", nullptr, &g_Config.displayLayoutLandscape.bDisplayStretch, 0, 1, true, nullptr, &g_Config.displayLayoutPortrait.bDisplayStretch},
        {"frameSkip", &g_Config.iFrameSkip, nullptr, 0, 3, false},
        {"autoFrameSkip", nullptr, &g_Config.bAutoFrameSkip, 0, 1, false},
        {"sound", nullptr, &g_Config.bEnableSound, 0, 1, false},
        {"gameVolume", &g_Config.iGameVolume, nullptr, 0, 100, false},
        {"language", &g_Config.iLanguage, nullptr, 0, 11, false},
        {"confirmButton", &g_Config.iButtonPreference, nullptr, 0, 1, false},
        {"touchControls", nullptr, &g_Config.bShowTouchControls, 0, 1, false},
        {"touchOpacity", &g_Config.iTouchButtonOpacity, nullptr, 0, 100, false},
        {"haptics", nullptr, &g_Config.bHapticFeedback, 0, 1, false},
    };
}
}

NSDictionary<NSString *, NSNumber *> *NWPSPConfigValues(void) {
    if(![NSThread isMainThread])return @{};
    NWPSPInitializeHost();
    NSMutableDictionary *values=[NSMutableDictionary dictionary];
    for(const auto &option:NWPSPOptions())
        values[@(option.name)]=option.intValue?@(*option.intValue):@(*option.boolValue ? 1 : 0);
    return values;
}

BOOL NWPSPConfigSet(NSString *key, NSNumber *value) {
    if(![NSThread isMainThread] || !key || !value)return NO;
    NWPSPInitializeHost();
    for(const auto &option:NWPSPOptions()) {
        if(![key isEqualToString:@(option.name)])continue;
        const int v=std::clamp(value.intValue,option.minimum,option.maximum);
        if(option.intValue)*option.intValue=v; else *option.boolValue=v!=0;
        if(option.mirrorInt)*option.mirrorInt=v;
        if(option.mirrorBool)*option.mirrorBool=v!=0;
        g_Config.Save("Wayfinder Play settings");
        if(option.gpu)System_PostUIMessage(UIMessage::GPU_CONFIG_CHANGED);
        return YES;
    }
    return NO;
}
