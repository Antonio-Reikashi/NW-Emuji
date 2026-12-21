// SPDX-License-Identifier: GPL-3.0+

#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>

#include <algorithm>
#include <cmath>

#include "common/Console.h"
#include "common/HostSys.h"
#include "pcsx2/GS/GS.h"
#include "pcsx2/PerformanceMetrics.h"
#include "pcsx2/VMManager.h"

#if __has_feature(objc_arc) == 0
#error NWPowerHint.mm must be compiled with -fobjc-arc
#endif

#ifndef NW_IOS_GAME_FRAME_RATE_HINT
#define NW_IOS_GAME_FRAME_RATE_HINT 0
#endif
#ifndef NW_IOS_THERMAL_LOG
#define NW_IOS_THERMAL_LOG 0
#endif
#ifndef NW_IOS_HEAT_PIN30
#define NW_IOS_HEAT_PIN30 0
#endif
#define NW_HINT_LINK (NW_IOS_GAME_FRAME_RATE_HINT || NW_IOS_HEAT_PIN30)

[[maybe_unused]] static const char* NWThermalName(NSProcessInfoThermalState s)
{
	switch (s)
	{
		case NSProcessInfoThermalStateNominal: return "nominal";
		case NSProcessInfoThermalStateFair: return "fair";
		case NSProcessInfoThermalStateSerious: return "serious";
		case NSProcessInfoThermalStateCritical: return "critical";
	}
	return "unknown";
}

@interface NWPowerHint : NSObject
@end

@implementation NWPowerHint
{
	CADisplayLink* _link;
	NSTimer* _timer;
	float _requested;
	int _lowSamples;
	BOOL _observing;
	BOOL _heatCap;
	u64 _lastPresents;
	CFTimeInterval _lastSampleTime;
	u64 _tickPresents;
	u64 _logTicks;
	CFTimeInterval _lastLogTime;
	CFTimeInterval _lastRateDecision;
	float _presentFps;
	__weak UIScreen* _screen;
}

- (void)attachToScreen:(UIScreen*)screen
{
	_screen = screen;
#if NW_IOS_THERMAL_LOG
	if (!_observing)
	{
		[[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(thermalChanged:)
		                                             name:NSProcessInfoThermalStateDidChangeNotification object:nil];
		_observing = YES;
		[self logThermal:"attach"];
	}
#elif NW_IOS_HEAT_PIN30
	if (!_observing)
	{
		[[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(thermalChanged:)
		                                             name:NSProcessInfoThermalStateDidChangeNotification object:nil];
		_observing = YES;
	}
#endif
#if NW_HINT_LINK
	if (_link)
		[self detachLink];
	_link = screen ? [screen displayLinkWithTarget:self selector:@selector(tick:)] :
	                 [CADisplayLink displayLinkWithTarget:self selector:@selector(tick:)];
	_link.paused = YES;
	[_link addToRunLoop:[NSRunLoop mainRunLoop] forMode:NSRunLoopCommonModes];
#else
	(void)screen;
#endif
	_requested = 0.0f;
	_lowSamples = 0;
	_lastPresents = PerformanceMetrics::GetPresentCount();
	_tickPresents = _lastPresents;
	_lastSampleTime = CACurrentMediaTime();
	_lastLogTime = _lastSampleTime;
	_lastRateDecision = 0;
	_logTicks = 0;
	_presentFps = 0.0f;
	if (!_timer)
	{
		_timer = [NSTimer timerWithTimeInterval:0.5 target:self selector:@selector(evaluate:) userInfo:nil repeats:YES];
		_timer.tolerance = 0.1;
		[[NSRunLoop mainRunLoop] addTimer:_timer forMode:NSRunLoopCommonModes];
	}
	[self evaluate:nil];
}

- (void)detachLink
{
	[_link invalidate];
	_link = nil;
	_requested = 0.0f;
	_lowSamples = 0;
}

- (void)detach
{
	[_timer invalidate];
	_timer = nil;
	[self detachLink];
	[self setHeatCap:NO];
	if (_observing)
	{
		[[NSNotificationCenter defaultCenter] removeObserver:self name:NSProcessInfoThermalStateDidChangeNotification object:nil];
		_observing = NO;
	}
}

- (void)request:(float)hz reason:(const char*)reason
{
#if NW_HINT_LINK
	if (!_link || hz == _requested)
		return;
	_link.preferredFrameRateRange = CAFrameRateRangeMake(hz, hz, hz);
	_requested = hz;
	_tickPresents = PerformanceMetrics::GetPresentCount();
	Console.WriteLn("@@NW_DISPLAY_HINT@@ requested_hz=%.0f reason=%s present_fps=%.2f internal_fps=%.2f heat_cap=%d", hz, reason,
		_presentFps, PerformanceMetrics::GetInternalFPS(), _heatCap ? 1 : 0);
#else
	(void)hz;
	(void)reason;
#endif
}

- (void)tick:(CADisplayLink*)link
{
	++_logTicks;
#if NW_IOS_GAME_FRAME_RATE_HINT == 2
	if (_requested == 30.0f && !_heatCap)
	{
		const u64 now = PerformanceMetrics::GetPresentCount();
		const u64 delta = now - _tickPresents;
		_tickPresents = now;
		if (delta >= 2)
		{
			_lowSamples = 0;
			[self request:60.0f reason:"tick_burst"];
		}
	}
#endif
}

- (void)setHeatCap:(BOOL)on
{
#if NW_IOS_HEAT_PIN30
	if (on == _heatCap)
		return;
	if (on)
	{
		if (GSGetMaxPresentFps() != 0)
			return;
		const u64 interval = static_cast<u64>(std::llround(static_cast<double>(GetTickFrequency()) / 30.0));
		GSSetMaxPresentFps(30, interval, 30000);
		_heatCap = YES;
	}
	else
	{
		if (GSGetMaxPresentFps() == 30 && GSGetMaxPresentMilliFps() == 30000)
			GSSetMaxPresentFps(0, 0, 0);
		_heatCap = NO;
	}
	Console.WriteLn("@@NW_HEAT_CAP@@ active=%d", _heatCap ? 1 : 0);
#else
	(void)on;
#endif
}

- (void)evaluate:(NSTimer*)timer
{
	const CFTimeInterval now = CACurrentMediaTime();
	const u64 presents = PerformanceMetrics::GetPresentCount();
	const double dt = now - _lastSampleTime;
	if (dt > 0.05)
	{
		_presentFps = static_cast<float>(static_cast<double>(presents - _lastPresents) / dt);
		_lastPresents = presents;
		_lastSampleTime = now;
	}
	const bool running = VMManager::HasValidVM() && VMManager::GetState() == VMState::Running;

#if NW_IOS_HEAT_PIN30
	const NSProcessInfoThermalState thermal = [[NSProcessInfo processInfo] thermalState];
	if (running && thermal >= NSProcessInfoThermalStateSerious)
		[self setHeatCap:YES];
	else if (!running || thermal <= NSProcessInfoThermalStateFair)
		[self setHeatCap:NO];
#endif

#if NW_HINT_LINK
	if (_link)
	{
		if (!running)
		{
			_link.paused = YES;
			_requested = 0.0f;
			_lowSamples = 0;
		}
		else
		{
			float want = NW_IOS_GAME_FRAME_RATE_HINT ? 60.0f : 0.0f;
#if NW_IOS_GAME_FRAME_RATE_HINT == 3
			want = _requested > 0.0f ? _requested : 60.0f;
			if (now - _lastRateDecision >= 1.0)
			{
				const float game = PerformanceMetrics::GetInternalFPS();
				if (game > 0.0f && game < 0.56f * 60.0f)
					want = 30.0f;
				else if (game > 0.64f * 60.0f)
					want = 60.0f;
				_lastRateDecision = now;
			}
#elif NW_IOS_GAME_FRAME_RATE_HINT >= 2
			if (_presentFps > 0.0f && _presentFps <= 31.5f)
				_lowSamples = std::min(_lowSamples + 1, 1000);
			else
				_lowSamples = 0;
			if (_requested == 30.0f)
				want = (_presentFps > 32.0f) ? 60.0f : 30.0f;
			else if (_lowSamples >= 4)
				want = 30.0f;
#endif
			if (_heatCap)
				want = 30.0f;
			if (want > 0.0f)
			{
				[self request:want reason:_heatCap ? "heat" : "sample"];
				_link.paused = NO;
			}
			else
			{
				_link.paused = YES;
				_requested = 0.0f;
			}
		}
	}
#endif

#if NW_IOS_THERMAL_LOG
	if (now - _lastLogTime >= 5.0)
	{
		const double span = now - _lastLogTime;
		const NSProcessInfoThermalState t = [[NSProcessInfo processInfo] thermalState];
		Console.WriteLn("@@NW_DISPLAY@@ running=%d requested_hz=%.0f link_hz=%.2f present_fps=%.2f internal_fps=%.2f thermal=%d name=%s low_power=%d heat_cap=%d max_hz=%ld",
			running ? 1 : 0, _requested, span > 0 ? static_cast<double>(_logTicks) / span : 0.0, _presentFps,
			PerformanceMetrics::GetInternalFPS(), static_cast<int>(t), NWThermalName(t),
			[[NSProcessInfo processInfo] isLowPowerModeEnabled] ? 1 : 0, _heatCap ? 1 : 0,
			static_cast<long>(_screen ? _screen.maximumFramesPerSecond : 0));
		_logTicks = 0;
		_lastLogTime = now;
	}
#endif
}

- (void)logThermal:(const char*)reason
{
#if NW_IOS_THERMAL_LOG
	const NSProcessInfoThermalState s = [[NSProcessInfo processInfo] thermalState];
	Console.WriteLn("@@NW_THERMAL@@ state=%d name=%s reason=%s low_power=%d", static_cast<int>(s), NWThermalName(s), reason,
		[[NSProcessInfo processInfo] isLowPowerModeEnabled] ? 1 : 0);
#else
	(void)reason;
#endif
}

- (void)thermalChanged:(NSNotification*)note
{
	dispatch_async(dispatch_get_main_queue(), ^{
		[self logThermal:"change"];
		[self evaluate:nil];
	});
}
@end

static NWPowerHint* s_nwPowerHint = nil;

extern "C" void NWPowerHintAttach(UIView* view)
{
	if (!s_nwPowerHint)
		s_nwPowerHint = [[NWPowerHint alloc] init];
	[s_nwPowerHint attachToScreen:view.window.screen];
}

extern "C" void NWPowerHintDetach(void)
{
	[s_nwPowerHint detach];
}
