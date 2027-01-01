// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#import "NWFrameGenMeter.h"
#import "NWDiagnostics.h"
#import <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

namespace {
constexpr int kSlots = 15;
constexpr double kSlot = 0.1;
struct Meter {
	std::mutex lock;
	long long slot[kSlots] = {};
	unsigned game[kSlots] = {};
	unsigned generated[kSlots] = {};
	unsigned displayed[kSlots] = {};
	double first = 0, last = 0, lastDisplayed = 0, lastDisplayedAt = 0, lastIdentified = 0;
	uint64_t identity = 0;

	void Advance(long long now) {
		const int i = (int)(now % kSlots);
		if (slot[i] != now) {
			slot[i] = now;
			game[i] = generated[i] = displayed[i] = 0;
		}
	}
};
std::atomic<bool> g_suspended{false};
Meter &Shared() {
	static Meter meter;
	return meter;
}
}

@implementation NWFrameGenMeter

+ (void)noteGameFrames:(NSInteger)game generated:(NSInteger)generated {
	if (game <= 0 && generated <= 0)
		return;
	if (game > 0)
		NWDiagFrame();
	const double now = CACurrentMediaTime();
	const long long tick = (long long)(now / kSlot);
	Meter &m = Shared();
	std::lock_guard<std::mutex> guard(m.lock);
	m.Advance(tick);
	const int i = (int)(tick % kSlots);
	if (m.first <= 0)
		m.first = now;
	m.game[i] += (unsigned)std::max<NSInteger>(0, game);
	m.generated[i] += (unsigned)std::max<NSInteger>(0, generated);
	m.last = now;
}

+ (void)noteDisplayedAt:(double)presentedTime {
	if (presentedTime <= 0)
		return;
	const double now = CACurrentMediaTime();
	const long long tick = (long long)(now / kSlot);
	Meter &m = Shared();
	std::lock_guard<std::mutex> guard(m.lock);
	if (std::fabs(presentedTime - m.lastDisplayedAt) < 0.002)
		return;
	m.lastDisplayedAt = presentedTime;
	m.Advance(tick);
	m.displayed[(int)(tick % kSlots)]++;
	m.lastDisplayed = now;
}

+ (void)noteDisplayedAt:(double)presentedTime identity:(uint64_t)identity {
	Meter &m = Shared();
	{
		std::lock_guard<std::mutex> guard(m.lock);
		m.lastIdentified = CACurrentMediaTime();
		if (identity == m.identity) {
			m.lastDisplayed = m.lastIdentified;
			return;
		}
		m.identity = identity;
	}
	[self noteDisplayedAt:presentedTime];
}

+ (BOOL)readGameRate:(double *)game shownRate:(double *)shown {
	const double now = CACurrentMediaTime();
	const long long tick = (long long)(now / kSlot);
	Meter &m = Shared();
	std::lock_guard<std::mutex> guard(m.lock);
	if (m.last <= 0 || now - m.last > 0.5 || now - m.first < 1.0)
		return NO;
	unsigned g = 0, n = 0, d = 0;
	for (long long t = tick - 10; t < tick; t++) {
		const int i = (int)(((t % kSlots) + kSlots) % kSlots);
		if (m.slot[i] != t)
			continue;
		g += m.game[i];
		n += m.generated[i];
		d += m.displayed[i];
	}
	if (game)
		*game = g;
	if (shown) {
		const bool displayed = now - m.lastDisplayed < 0.5;
		const bool identified = now - m.lastIdentified < 0.5;
		*shown = identified ? d : displayed ? std::min(d, g + n) : g + n;
	}
	return g > 0;
}

+ (void)setSuspended:(BOOL)suspended {
	g_suspended.store(suspended, std::memory_order_relaxed);
	[self reset];
}

+ (BOOL)suspended {
	return g_suspended.load(std::memory_order_relaxed);
}

+ (void)reset {
	Meter &m = Shared();
	std::lock_guard<std::mutex> guard(m.lock);
	for (int i = 0; i < kSlots; i++) {
		m.slot[i] = 0;
		m.game[i] = m.generated[i] = m.displayed[i] = 0;
	}
	m.first = m.last = m.lastDisplayed = m.lastDisplayedAt = m.lastIdentified = 0;
	m.identity = 0;
}

@end
