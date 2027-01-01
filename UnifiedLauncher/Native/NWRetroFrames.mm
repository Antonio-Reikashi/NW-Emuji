// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWRetroFrames.h"
#import "NWFrameInterpolator.h"
#include <algorithm>
#include <cmath>

@implementation NWRetroFrames {
	NWFrameInterpolator _maker;
	BOOL _active, _engaged;
	unsigned _sinceNew, _cadence, _hold;
	NSUInteger _width, _height;
	double _average, _engagedAt;
}

- (instancetype)init {
	if ((self = [super init])) {
		_cadence = 1;
		_hold = 1;
	}
	return self;
}

- (void)reset {
	if (!_active)
		return;
	_maker.Reset();
	_active = _engaged = _generated = NO;
	_sinceNew = 0;
	_cadence = 1;
	_average = 0;
}

- (id<MTLTexture>)next:(id<MTLTexture>)frame changed:(BOOL)changed to30:(BOOL)to30 commands:(id<MTLCommandBuffer>)commands {
	_generated = NO;
	if (NWFrameInterpolator::Suspended() || !_maker.Prepare(frame.device)) {
		[self reset];
		return nil;
	}
	if (_active && (frame.width != _width || frame.height != _height))
		[self reset];
	_active = YES;
	_width = frame.width;
	_height = frame.height;
	const unsigned hold = to30 ? 2 : 1;
	if (hold != _hold) {
		_hold = hold;
		_average = 0;
		_engaged = NO;
	}
	id<MTLTexture> shown = nil;
	if (changed) {
		if (_sinceNew > 15) {
			_average = 0;
			_engaged = NO;
		} else if (_sinceNew > 0) {
			_average = _average > 0 ? _average + (double(_sinceNew) - _average) * 0.25 : double(_sinceNew);
		}
		const double images = _average / _hold, now = CACurrentMediaTime();
		const BOOL was = _engaged;
		if (!_engaged && images > 1.6)
			_engaged = YES;
		else if (_engaged && (images < 1.15 || (images < 1.3 && now - _engagedAt > 1.0)))
			_engaged = NO;
		if (_engaged != was)
			_engagedAt = now;
		_cadence = _engaged ? unsigned(std::clamp(std::lround(images), 2L, 3L)) : 1;
		_sinceNew = 0;
		_maker.Push(commands, frame, MTLOriginMake(0, 0, 0), MTLSizeMake(frame.width, frame.height, 1));
		if (_cadence >= 2 && _maker.HasPair()) {
			_maker.Estimate(commands);
			_maker.Synthesize(commands, 1.f / float(_cadence));
			shown = _maker.Output();
			_generated = shown != nil;
		}
	} else if (_engaged && _cadence >= 2 && _maker.HasPair() && _sinceNew / _hold < _cadence - 1) {
		if (_sinceNew % _hold == 0) {
			_maker.Synthesize(commands, float(_sinceNew / _hold + 1) / float(_cadence));
			_generated = YES;
		}
		shown = _maker.Output();
	}
	++_sinceNew;
	return shown;
}

- (BOOL)push:(id<MTLTexture>)frame commands:(id<MTLCommandBuffer>)commands {
	if (!_maker.Prepare(frame.device))
		return NO;
	if (_active && (frame.width != _width || frame.height != _height))
		[self reset];
	_active = YES;
	_width = frame.width;
	_height = frame.height;
	_maker.Push(commands, frame, MTLOriginMake(0, 0, 0), MTLSizeMake(frame.width, frame.height, 1));
	if (_maker.HasPair())
		_maker.Estimate(commands);
	return YES;
}

- (id<MTLTexture>)pictureAt:(float)phase commands:(id<MTLCommandBuffer>)commands {
	if (!_active || !_maker.HasPair())
		return nil;
	if (phase <= 0.02f)
		return _maker.Previous();
	if (phase >= 0.98f)
		return _maker.Latest();
	_maker.Synthesize(commands, phase);
	return _maker.Output();
}

+ (BOOL)suspended {
	return NWFrameInterpolator::Suspended();
}

+ (void)noteGame:(BOOL)game generated:(BOOL)generated {
	NWFrameInterpolator::NoteShown(game ? 1 : 0, generated ? 1 : 0);
}

@end
