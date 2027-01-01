// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWOfficialApple.h"
#include "NWOfficialVitaInternal.h"
#include "NWOfficialLifecycleState.h"
#include "NWOfficialInputHooks.h"
#import <GameController/GameController.h>
#import <AVFoundation/AVFoundation.h>
#import <CoreMotion/CoreMotion.h>
#include <cmath>

namespace nwvita::official {
bool apple_main_thread() { return NSThread.isMainThread; }
bool apple_application_active() {
    return UIApplication.sharedApplication.applicationState == UIApplicationStateActive;
}

std::function<void()> watch_import_background(std::function<void()> cancel) {
    NSCAssert(NSThread.isMainThread, @"Import lifecycle belongs to main");
    NSMutableArray<id> *tokens = [NSMutableArray array];
    for (NSNotificationName name in @[UIApplicationWillResignActiveNotification, UIApplicationDidEnterBackgroundNotification]) {
        [tokens addObject:[NSNotificationCenter.defaultCenter addObserverForName:name object:nil
            queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *) { cancel(); }]];
    }
    return [tokens] {
        for (id token in tokens) [NSNotificationCenter.defaultCenter removeObserver:token];
    };
}
void dispatch_import_worker(std::function<void()> work) {
    static dispatch_queue_t queue = dispatch_queue_create("com.nihongowayfinder.vita.package-import",
        dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
    dispatch_async(queue, ^{ work(); });
}
void dispatch_main_callback(std::function<void()> callback, bool synchronous) {
    if (NSThread.isMainThread) callback();
    else if (synchronous) dispatch_sync(dispatch_get_main_queue(), ^{ callback(); });
    else dispatch_async(dispatch_get_main_queue(), ^{ callback(); });
}
}

NSNotificationName const NWOfficialSessionEventNotification = @"NWOfficialVitaSessionEvent";

NWOfficialInput NWOfficialReadControllerInput(void) {
    NSCAssert(NSThread.isMainThread, @"Controller snapshots belong to the main thread");
    NWOfficialInput input{};
    input.struct_size = sizeof(input);
    GCExtendedGamepad *pad = nil;
    for (GCController *controller in GCController.controllers) {
        if (controller.extendedGamepad) { pad = controller.extendedGamepad; break; }
    }
    if (!pad) return input;
    pad = [pad capture];
    const auto set = [&](GCControllerButtonInput *button, uint32_t mask) {
        if (button.isPressed) input.buttons |= mask;
    };
    set(pad.buttonA, 0x4000);
    set(pad.buttonB, 0x2000);
    set(pad.buttonX, 0x8000);
    set(pad.buttonY, 0x1000);
    set(pad.dpad.up, 0x10); set(pad.dpad.right, 0x20);
    set(pad.dpad.down, 0x40); set(pad.dpad.left, 0x80);
    set(pad.leftShoulder, 0x100); set(pad.rightShoulder, 0x200);
    set(pad.buttonMenu, 0x08); set(pad.buttonOptions, 0x01);
    input.buttons_extended = input.buttons & ~(0x100u | 0x200u);
    if (pad.leftShoulder.isPressed) input.buttons_extended |= 0x400;
    if (pad.rightShoulder.isPressed) input.buttons_extended |= 0x800;
    if (pad.leftTrigger.isPressed) input.buttons_extended |= 0x100;
    if (pad.rightTrigger.isPressed) input.buttons_extended |= 0x200;
    if (pad.leftThumbstickButton.isPressed) input.buttons_extended |= 0x02;
    if (pad.rightThumbstickButton.isPressed) input.buttons_extended |= 0x04;
    input.left_x = pad.leftThumbstick.xAxis.value;
    input.left_y = -pad.leftThumbstick.yAxis.value;
    input.right_x = pad.rightThumbstick.xAxis.value;
    input.right_y = -pad.rightThumbstick.yAxis.value;
    return input;
}

static constexpr NSTimeInterval kSessionPollInterval = 0.25, kMotionPollInterval = 1.0 / 60.0;

@implementation NWOfficialHostLifecycle {
    NWOfficialVita *_host;
    __weak UIView *_gameView;
    NSMutableArray<id> *_observers;
    nwvita::official::LifecycleState _state;
    nwvita::official::IdleTimerLease _idleTimer;
    CMMotionManager *_motionManager;
    NSTimer *_motionTimer;
    NSTimeInterval _motionInterval;
    NWOfficialSessionEventType _lastSessionEvent;
}
- (instancetype)initWithHost:(NWOfficialVita *)host gameView:(UIView *)view {
    NSCAssert(NSThread.isMainThread, @"Native lifecycle belongs to the main thread");
    if ((self = [super init])) {
        _host = host;
        _gameView = view;
        _state.reconcile(nwvita::official::apple_application_active(),
            !view.window.windowScene || view.window.windowScene.activationState == UISceneActivationStateForegroundActive);
        _observers = [NSMutableArray array];
        _motionManager = [[CMMotionManager alloc] init];
        _motionManager.deviceMotionUpdateInterval = 1.0 / 60.0;
        NSNotificationCenter *center = NSNotificationCenter.defaultCenter;
        __weak NWOfficialHostLifecycle *weakSelf = self;
        for (NSNotificationName name in @[UIApplicationWillResignActiveNotification,
                UIApplicationDidEnterBackgroundNotification, UIApplicationDidBecomeActiveNotification,
                UISceneWillDeactivateNotification, UISceneDidEnterBackgroundNotification, UISceneDidActivateNotification]) {
            [_observers addObject:[center addObserverForName:name object:nil queue:NSOperationQueue.mainQueue
                usingBlock:^(NSNotification *notification) {
                    NWOfficialHostLifecycle *strongSelf = weakSelf;
                    if (!strongSelf) return;
                    if ([notification.object isKindOfClass:UIScene.class]
                        && notification.object != strongSelf->_gameView.window.windowScene) return;
                    if ([notification.object isKindOfClass:UIScene.class])
                        strongSelf->_state.sceneChanged([notification.name isEqual:UISceneDidActivateNotification]);
                    else
                        strongSelf->_state.applicationChanged([notification.name isEqual:UIApplicationDidBecomeActiveNotification]);
                    [strongSelf recoverAudioIfForeground];
                    [strongSelf synchronizeSession];
                }]];
        }
        [_observers addObject:[center addObserverForName:AVAudioSessionInterruptionNotification
            object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *notification) {
                NWOfficialHostLifecycle *strongSelf = weakSelf;
                if (!strongSelf) return;
                strongSelf->_state.audioChanged([notification.userInfo[AVAudioSessionInterruptionTypeKey] unsignedIntegerValue]
                    == AVAudioSessionInterruptionTypeBegan);
                if (!strongSelf->_state.audioInterrupted && strongSelf->_state.foreground())
                    [AVAudioSession.sharedInstance setActive:YES error:nil];
                [strongSelf synchronizeSession];
            }]];
        [self scheduleMotionPoll:kSessionPollInterval];
    }
    return self;
}
- (void)scheduleMotionPoll:(NSTimeInterval)interval {
    if (_motionTimer && _motionInterval == interval) return;
    [_motionTimer invalidate];
    __weak NWOfficialHostLifecycle *weakSelf = self;
    _motionTimer = [NSTimer timerWithTimeInterval:interval repeats:YES block:^(NSTimer *) {
        [weakSelf pollMotion];
    }];
    if (interval > kMotionPollInterval) _motionTimer.tolerance = interval / 4;
    [NSRunLoop.mainRunLoop addTimer:_motionTimer forMode:NSRunLoopCommonModes];
    _motionInterval = interval;
}
- (void)pollMotion {
    if (!_host) return;
    NWOfficialSessionEvent event{}; event.struct_size = sizeof(event);
    if (NWOfficialVitaPollSession(_host, &event) == NW_OFFICIAL_OK) {
        if (event.type != NW_OFFICIAL_SESSION_NO_EVENT && event.type != _lastSessionEvent) {
            _lastSessionEvent = event.type;
            [NSNotificationCenter.defaultCenter postNotificationName:NWOfficialSessionEventNotification object:self
                userInfo:@{@"type": @(event.type), @"exitCode": @(event.exit_code),
                    @"titleID": [NSString stringWithUTF8String:event.title_id] ?: @""}];
            if (!_host) return;
        } else _lastSessionEvent = event.type;
    }
    const BOOL active = nwvita::official::native_motion_poll_allowed(_host) && !_state.backgroundPause()
        && UIApplication.sharedApplication.applicationState == UIApplicationStateActive
        && nwvita::official::native_motion_sampling();
    if (!active) {
        if (_motionManager.deviceMotionActive) [_motionManager stopDeviceMotionUpdates];
        [self scheduleMotionPoll:kSessionPollInterval];
        return;
    }
    [self scheduleMotionPoll:kMotionPollInterval];
    NWOfficialMotionInput input{}; input.struct_size = sizeof(input);
    if (_motionManager.deviceMotionAvailable) {
        if (!_motionManager.deviceMotionActive) [_motionManager startDeviceMotionUpdates];
        CMDeviceMotion *motion = _motionManager.deviceMotion;
        if (!motion) return;
        input.available = 1;
        input.timestamp_us = static_cast<uint64_t>(std::llround(motion.timestamp * 1000000.0));
        input.acceleration_g[0] = motion.gravity.x + motion.userAcceleration.x;
        input.acceleration_g[1] = motion.gravity.y + motion.userAcceleration.y;
        input.acceleration_g[2] = motion.gravity.z + motion.userAcceleration.z;
        input.angular_velocity_radians[0] = motion.rotationRate.x;
        input.angular_velocity_radians[1] = motion.rotationRate.y;
        input.angular_velocity_radians[2] = motion.rotationRate.z;
        switch (_gameView.window.windowScene.interfaceOrientation) {
        case UIInterfaceOrientationLandscapeLeft: input.rotation = NW_OFFICIAL_ROTATION_90; break;
        case UIInterfaceOrientationPortraitUpsideDown: input.rotation = NW_OFFICIAL_ROTATION_180; break;
        case UIInterfaceOrientationLandscapeRight: input.rotation = NW_OFFICIAL_ROTATION_270; break;
        default: input.rotation = NW_OFFICIAL_ROTATION_0; break;
        }
    }
    NWOfficialVitaSubmitMotion(_host, &input);
}
- (void)synchronizeSession {
    NSCAssert(NSThread.isMainThread, @"Synchronize lifecycle on the main thread");
    if (!_host) return;
    _state.synchronize([&](bool paused) { NWOfficialVitaSetPause(_host, NW_OFFICIAL_PAUSE_BACKGROUND, paused); });
    [self updateIdleTimer];
}
- (void)reconcileForPlayerResume {
    NSCAssert(NSThread.isMainThread, @"Reconcile on the main thread");
    if (!_host) return;
    UIScene *scene = _gameView.window.windowScene;
    _state.reconcile(nwvita::official::apple_application_active(),
        !scene || scene.activationState == UISceneActivationStateForegroundActive);
    if (_state.foreground() && _state.audioInterrupted) {
        [AVAudioSession.sharedInstance setActive:YES error:nil];
        _state.audioInterrupted = false;
    }
    [self synchronizeSession];
}
- (NWOfficialResult)resume {
    NSCAssert(NSThread.isMainThread, @"Resume on the main thread");
    if (!_host) return NW_OFFICIAL_INVALID_STATE;
    UIScene *scene = _gameView.window.windowScene;
    _state.reconcile(nwvita::official::apple_application_active(),
        !scene || scene.activationState == UISceneActivationStateForegroundActive);
    [self recoverAudioIfForeground];
    [self synchronizeSession];
    NWOfficialVitaSetPause(_host, NW_OFFICIAL_PAUSE_MENU, NO);
    const auto result = NWOfficialVitaSetPause(_host, NW_OFFICIAL_PAUSE_USER, NO);
    [self updateIdleTimer];
    return result;
}
- (void)recoverAudioIfForeground {
    if (_state.foreground() && _state.audioInterrupted
        && [AVAudioSession.sharedInstance setActive:YES error:nil]) _state.audioInterrupted = false;
}
- (void)updateIdleTimer {
    NWOfficialStatus status{}; status.struct_size = sizeof(status);
    const BOOL prevent = _host && NWOfficialVitaGetStatus(_host, &status) == NW_OFFICIAL_OK
        && _state.preventIdle(status.running, status.paused);
    const BOOL current = UIApplication.sharedApplication.idleTimerDisabled;
    const BOOL desired = _idleTimer.update(prevent, current);
    if (current != desired) UIApplication.sharedApplication.idleTimerDisabled = desired;
}
- (void)invalidate {
    NSCAssert(NSThread.isMainThread, @"Invalidate lifecycle on the main thread");
    _host = nullptr;
    [self updateIdleTimer];
    [_motionTimer invalidate]; _motionTimer = nil;
    [_motionManager stopDeviceMotionUpdates];
    for (id observer in _observers) [NSNotificationCenter.defaultCenter removeObserver:observer];
    [_observers removeAllObjects];
}
- (void)dealloc {
    if (_idleTimer.owns) UIApplication.sharedApplication.idleTimerDisabled = _idleTimer.update(false, true);
    [_motionTimer invalidate];
    [_motionManager stopDeviceMotionUpdates];
    for (id observer in _observers) [NSNotificationCenter.defaultCenter removeObserver:observer];
}
@end
