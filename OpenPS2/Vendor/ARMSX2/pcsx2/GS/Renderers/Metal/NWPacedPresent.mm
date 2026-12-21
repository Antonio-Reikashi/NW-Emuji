// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "NWPacedPresent.h"
#include "NWFrameInterpolator.h"
#include "NWFrameTimeline.h"

#import <QuartzCore/QuartzCore.h>
#include <TargetConditionals.h>
#if TARGET_OS_OSX
#import <AppKit/AppKit.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

#if !__has_feature(objc_arc)
#error "NWPacedPresent.mm must be compiled with -fobjc-arc"
#endif

namespace {

constexpr int kSlots = 10;
constexpr uint64_t kMadeBit = 1ull << 63;
constexpr double kSettle = 0.004;

struct Identity {
	std::atomic<uint64_t> value{0};
};

struct Slot {
	id<MTLTexture> texture;
	std::shared_ptr<Identity> identity;
	double display = 0;
	uint64_t frame = 0;
	float phase = 1;
	uint64_t ready = 0;
	uint64_t order = 0;
	enum { Free, Queued, Showing } state = Free;
};

double Percentile(std::vector<double> v, double p) {
	if (v.empty())
		return 0;
	std::sort(v.begin(), v.end());
	return v[std::min(v.size() - 1, size_t(p * double(v.size())))];
}

struct Shared {
	std::mutex lock;
	Slot slots[kSlots];
	uint64_t orders = 0;
	id<MTLCommandQueue> queue;
	id<MTLSharedEvent> finished;
	double grid = 0;
	double transit = 0.025;
	double period = 1.0 / 30;
	double arrival = 0;

	uint64_t shown_identity = 0;
	double shown_at = 0;
	std::vector<double> spacing, ready_ms;
	NWPacedPresent::Statistics stats;
	double gpu_ms = 0;
	double cost = 0, waiting = 0;
	std::array<double, 32> recent_ready{};
	std::vector<std::pair<uint64_t, double>> changes;
	unsigned ready_count = 0;

	double MakeTime() const {
		const unsigned n = std::min<unsigned>(ready_count, recent_ready.size());
		return n ? std::min(Percentile({recent_ready.begin(), recent_ready.begin() + n}, 0.85) / 1000, 0.1) : 0.015;
	}

	void Displayed(double at, uint64_t identity) {
		stats.images++;
		if (identity == shown_identity)
			return;
		if (shown_at > 0 && at > shown_at && at - shown_at < 0.5)
			spacing.push_back((at - shown_at) * 1000);
		shown_identity = identity;
		shown_at = at;
		stats.distinct++;
	}
};

}

@interface NWPacedLink : NSObject
- (instancetype)initWithLayer:(CAMetalLayer *)layer shared:(std::shared_ptr<Shared>)shared period:(double)period;
- (void)setPeriod:(double)period;
- (void)stop;
@end

@implementation NWPacedLink {
	std::shared_ptr<Shared> _shared;
	CAMetalLayer *_layer;
	NSThread *_thread;
	CADisplayLink *_link;
	dispatch_semaphore_t _done;
	double _period;
	double _last;
	BOOL _finish;
}

- (instancetype)initWithLayer:(CAMetalLayer *)layer shared:(std::shared_ptr<Shared>)shared period:(double)period {
	if (!(self = [super init]))
		return nil;
	_layer = layer;
	_shared = shared;
	_period = period;
	_done = dispatch_semaphore_create(0);
#if TARGET_OS_OSX
	_link = [NSScreen.mainScreen displayLinkWithTarget:self selector:@selector(refresh:)];
#else
	_link = [CADisplayLink displayLinkWithTarget:self selector:@selector(refresh:)];
#endif
	_thread = [[NSThread alloc] initWithTarget:self selector:@selector(run) object:nil];
	_thread.name = @"FramePacing";
	_thread.qualityOfService = NSQualityOfServiceUserInteractive;
	[_thread start];
	return self;
}

static CAFrameRateRange Range(double period) {
	const float rate = float(std::round(1.0 / period));
	return CAFrameRateRangeMake(rate, rate, rate);
}

- (void)run {
	@autoreleasepool {
		_link.preferredFrameRateRange = Range(_period);
		[_link addToRunLoop:NSRunLoop.currentRunLoop forMode:NSDefaultRunLoopMode];
	}
	while (!_finish) {
		@autoreleasepool {
			[NSRunLoop.currentRunLoop runMode:NSDefaultRunLoopMode beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.5]];
		}
	}
	[_link invalidate];
	_link = nil;
	dispatch_semaphore_signal(_done);
}

- (void)applyPeriod:(NSNumber *)period {
	_period = period.doubleValue;
	_link.preferredFrameRateRange = Range(_period);
}

- (void)setPeriod:(double)period {
	[self performSelector:@selector(applyPeriod:) onThread:_thread withObject:@(period) waitUntilDone:NO];
}

- (void)finish {
	_finish = YES;
}

- (void)stop {
	[self performSelector:@selector(finish) onThread:_thread withObject:nil waitUntilDone:NO];
	dispatch_semaphore_wait(_done, dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC));
}

- (void)refresh:(CADisplayLink *)link {
	const double now = CACurrentMediaTime(), target = link.timestamp;
	if (target - _last < 0.75 * _period)
		return;
	_last = target;
	std::shared_ptr<Shared> s = _shared;
	Slot *pick = [self pick:target now:now];
	if (!pick)
		return;
	id<CAMetalDrawable> drawable = [_layer nextDrawable];
	id<MTLTexture> out = drawable.texture;
	std::lock_guard<std::mutex> guard(s->lock);
	if (!out || out.width != pick->texture.width || out.height != pick->texture.height ||
		out.pixelFormat != pick->texture.pixelFormat) {
		pick->state = Slot::Free;
		return;
	}
	id<MTLCommandBuffer> cb = [s->queue commandBuffer];
	cb.label = @"paced image";
	[cb encodeWaitForEvent:s->finished value:pick->ready];
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	[blit copyFromTexture:pick->texture toTexture:out];
	[blit endEncoding];
	std::shared_ptr<Identity> identity = pick->identity;
#if TARGET_OS_SIMULATOR
	[cb addCompletedHandler:^(id<MTLCommandBuffer>) {
		std::lock_guard<std::mutex> inner(s->lock);
		s->Displayed(target, identity->value.load());
		NWFrameInterpolator::NoteDisplayed(target, identity->value.load());
	}];
#else
	[drawable addPresentedHandler:^(id<MTLDrawable> shown) {
		const double at = shown.presentedTime;
		if (!(at > 0))
			return;
		std::lock_guard<std::mutex> inner(s->lock);
		s->transit += (std::clamp(at - target, 0.0, 0.1) - s->transit) * 0.1;
		s->Displayed(at, identity->value.load());
		NWFrameInterpolator::NoteDisplayed(at, identity->value.load());
	}];
#endif
	const int index = int(pick - s->slots);
	[cb addCompletedHandler:^(id<MTLCommandBuffer>) {
		std::lock_guard<std::mutex> inner(s->lock);
		s->slots[index].state = Slot::Free;
	}];
	[cb presentDrawable:drawable atTime:target + kSettle];
	[cb commit];
}

- (Slot *)pick:(double)target now:(double)now {
	std::shared_ptr<Shared> s = _shared;
	std::lock_guard<std::mutex> guard(s->lock);
	s->grid = target;
	Slot *pick = nullptr;
	for (Slot &slot : s->slots)
		if (slot.state == Slot::Queued && slot.display < target + 0.5 * s->period && (!pick || slot.order > pick->order))
			pick = &slot;
	if (!pick) {
		if (now - s->arrival < NWFrameTimeline::kStall)
			s->stats.late++;
		return nullptr;
	}
	for (Slot &slot : s->slots)
		if (slot.state == Slot::Queued && slot.order < pick->order)
			slot.state = Slot::Free;
	pick->state = Slot::Showing;
	if (s->finished.signaledValue < pick->ready)
		s->stats.waited++;
	return pick;
}
@end

struct NWPacedPresent::Impl {
	std::shared_ptr<Shared> shared = std::make_shared<Shared>();
	NWFrameTimeline line;
	NWPacedLink *link;
	CAMetalLayer *layer;
	id<MTLDevice> device;
	double now = 0, period = 1.0 / 30;
	uint64_t frame = 0, event = 0, images = 0;
	bool paced = false, restart = false;
	int level = 0;
	double level_since = 0, checked = 0, stats_since = 0;

	void Budget(double interval);
	Slot *Reserve(MTLPixelFormat format, NSUInteger width, NSUInteger height);
};

NWPacedPresent::NWPacedPresent() : impl_(new Impl()) {}

NWPacedPresent::~NWPacedPresent() {
	Stop();
	delete impl_;
}

void NWPacedPresent::Stop() {
	Impl &d = *impl_;
	if (d.link) {
		[d.link stop];
		d.link = nil;
	}
	d.paced = false;
	d.line.Reset();
	std::lock_guard<std::mutex> guard(d.shared->lock);
	for (Slot &slot : d.shared->slots)
		if (slot.state == Slot::Queued)
			slot.state = Slot::Free;
	d.shared->grid = 0;
}

void NWPacedPresent::Impl::Budget(double interval) {
	if (now - checked < 1.0)
		return;
	checked = now;
	double cost, waiting;
	{
		std::lock_guard<std::mutex> guard(shared->lock);
		cost = shared->cost;
		waiting = shared->waiting;
	}
	if (!(interval > 0))
		return;
	const double share = cost / (interval * 1000);
	const bool limited = waiting > 0.6 * interval * 1000;
	const auto heat = NSProcessInfo.processInfo.thermalState;
	const double allowed = heat >= NSProcessInfoThermalStateSerious ? 0.06 : limited ? 0.08 : 0.25;
	if (share > allowed && level < 2 && now - level_since > 3.0) {
		level++;
		level_since = now;
	} else if (level > 0 && now - level_since > 30.0 && !(limited && level == 2 && share > 0.5 * allowed)) {
		level--;
		level_since = now;
	}
}

bool NWPacedPresent::Take(double now, double period, CAMetalLayer *layer, NWFrameInterpolator &core, bool instead) {
	Impl &d = *impl_;
	if (layer != d.layer) {
		Stop();
		d.layer = layer;
	}
	if (instead)
		d.level = 0;
	else
		d.Budget(d.line.Interval());
	if (d.level >= 1 && period < 1.0 / 45)
		period *= 2;
	d.line.SetPeriod(period);
	{
		std::vector<std::pair<uint64_t, double>> changes;
		{
			std::lock_guard<std::mutex> guard(d.shared->lock);
			changes.swap(d.shared->changes);
		}
		for (const auto &[number, change] : changes)
			d.line.NoteChange(number, change);
	}
	const auto arrival = d.line.Arrive(now);
	d.now = now;
	d.frame = arrival.frame;
	d.restart = arrival.restart;
	if (d.restart)
		core.Reset();
	const bool wanted = layer && d.line.Paced() && d.level < 2;
	if (wanted && !d.shared->queue) {
		d.device = layer.device;
		d.shared->queue = [d.device newCommandQueue];
		d.shared->queue.label = @"paced presentation";
		d.shared->finished = [d.device newSharedEvent];
	}
	if (wanted && !d.shared->queue)
		return false;
	if (wanted && !d.link) {
		d.shared->period = d.period = period;
		d.link = [[NWPacedLink alloc] initWithLayer:layer shared:d.shared period:period];
	} else if (!wanted && d.link) {
		const auto line = d.line;
		Stop();
		d.line = line;
	} else if (d.link && period != d.period) {
		d.period = period;
		[d.link setPeriod:period];
		std::lock_guard<std::mutex> guard(d.shared->lock);
		d.shared->period = period;
	}
	d.paced = d.link != nil;
	std::lock_guard<std::mutex> guard(d.shared->lock);
	d.shared->stats.frames++;
	d.shared->arrival = now;
	return d.paced;
}

Slot *NWPacedPresent::Impl::Reserve(MTLPixelFormat format, NSUInteger width, NSUInteger height) {
	Slot *slot = nullptr;
	for (Slot &candidate : shared->slots)
		if (candidate.state == Slot::Free && (!slot || candidate.order < slot->order))
			slot = &candidate;
	if (!slot)
		return nullptr;
	if (!slot->texture || slot->texture.width != width || slot->texture.height != height || slot->texture.pixelFormat != format) {
		MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:width height:height mipmapped:NO];
		desc.usage = MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
		desc.storageMode = MTLStorageModePrivate;
		slot->texture = [device newTextureWithDescriptor:desc];
	}
	return slot->texture ? slot : nullptr;
}

void NWPacedPresent::Keep(id<MTLCommandBuffer> cb, NWFrameInterpolator &core, id<MTLTexture> frame, MTLSize size) {
	Impl &d = *impl_;
	core.Push(cb, frame, MTLOriginMake(0, 0, 0), size);
	std::shared_ptr<Shared> s = d.shared;
	const double taken = d.now;
	[cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
		const double waited = std::max(0.0, done.GPUEndTime - taken) * 1000;
		std::lock_guard<std::mutex> guard(s->lock);
		s->waiting += (waited - s->waiting) * 0.1;
	}];
	if (d.paced)
		return;
	NWFrameInterpolator::NoteDisplayed(d.now, d.frame);
	std::lock_guard<std::mutex> guard(s->lock);
	s->Displayed(d.now, d.frame);
}

void NWPacedPresent::Produce(id<MTLCommandQueue> queue, NWFrameInterpolator &core,
	bool (^finish)(id<MTLCommandBuffer>, id<MTLTexture>, id<MTLTexture>)) {
	Impl &d = *impl_;
	if (!d.paced)
		return;
	std::shared_ptr<Shared> s = d.shared;
	double grid, lead;
	{
		std::lock_guard<std::mutex> guard(s->lock);
		grid = s->grid > 0 ? s->grid : d.now;
		lead = s->MakeTime();
	}
	std::vector<NWFrameTimeline::Image> images, between;
	d.line.Plan(d.now, grid, lead, [&](const NWFrameTimeline::Image &image) { images.push_back(image); });

	const CGSize target = d.layer.drawableSize;
	const MTLPixelFormat format = d.layer.pixelFormat;
	const double taken = d.now;
	auto cost = std::make_shared<double>(0);
	auto longest = std::make_shared<double>(0);
	auto commit = [s, cost](id<MTLCommandBuffer> cb, bool drawn) {
		if (drawn)
			[cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
				const double gpu = std::max(0.0, done.GPUEndTime - done.GPUStartTime) * 1000;
				std::lock_guard<std::mutex> guard(s->lock);
				s->gpu_ms += gpu;
				*cost += gpu;
			}];
		[cb commit];
	};
	auto offer = [&](id<MTLCommandBuffer> cb, const NWFrameTimeline::Image &image, id<MTLTexture> picture,
					 std::shared_ptr<Identity> identity) {
		if (!picture)
			return;
		Slot *slot;
		uint64_t ready;
		{
			std::lock_guard<std::mutex> guard(s->lock);
			slot = d.Reserve(format, NSUInteger(target.width), NSUInteger(target.height));
			if (!slot)
				return;
			slot->state = Slot::Showing;
			slot->identity = identity;
			slot->display = image.display;
			slot->frame = image.frame;
			slot->phase = image.phase;
			slot->ready = ready = ++d.event;
			slot->order = ++s->orders;
		}
		bool drawn = true;
		if (finish)
			drawn = finish(cb, picture, slot->texture);
		else if (picture.width == slot->texture.width && picture.height == slot->texture.height && picture.pixelFormat == format)
			NWFrameInterpolator::Copy(cb, picture, slot->texture, MTLOriginMake(0, 0, 0));
		else
			drawn = false;
		[cb encodeSignalEvent:s->finished value:ready];
		std::lock_guard<std::mutex> guard(s->lock);
		slot->state = drawn ? Slot::Queued : Slot::Free;
	};
	auto real = [&](const NWFrameTimeline::Image &image) {
		std::shared_ptr<Identity> identity = std::make_shared<Identity>();
		const bool older = image.phase <= 0 && core.HasPair();
		identity->value = older ? image.frame - 1 : image.frame;
		id<MTLCommandBuffer> cb = [queue commandBuffer];
		cb.label = @"images: real frame";
		offer(cb, image, older ? core.Previous() : core.Latest(), identity);
		commit(cb, true);
	};

	std::vector<float> phases;
	for (const auto &image : images)
		if (image.phase > 0 && image.phase < 1 && core.HasPair()) {
			between.push_back(image);
			phases.push_back(image.phase);
		}
	if (!images.empty() && images.front().phase <= 0)
		real(images.front());
	if (!phases.empty()) {
		const auto *list = &between;
		const auto *give = &offer;
		const auto *send = &commit;
		uint64_t *numbers = &d.images;
		core.Make(queue, phases.data(), int(phases.size()),
			^(id<MTLCommandBuffer> cb, int index, id<MTLTexture> picture, id<MTLBuffer> verdict) {
				const NWFrameTimeline::Image &image = (*list)[size_t(index)];
				const uint64_t nearest = image.phase < 0.5f ? image.frame - 1 : image.frame;
				std::shared_ptr<Identity> identity = std::make_shared<Identity>();
				identity->value = kMadeBit | ++*numbers;
				const uint64_t number = index == 0 ? image.frame : 0;
				const double later = image.display - (*list)[0].display;
				[cb addCompletedHandler:^(id<MTLCommandBuffer>) {
					const double ready = CACurrentMediaTime() - taken - later;
					std::lock_guard<std::mutex> guard(s->lock);
					*longest = std::max(*longest, ready);
					if (number)
						s->changes.emplace_back(number, NWFrameInterpolator::Change(verdict));
					if (!NWFrameInterpolator::Repeats(verdict))
						return;
					identity->value = nearest;
					s->stats.repeats++;
				}];
				(*give)(cb, image, picture, identity);
			},
			^(id<MTLCommandBuffer> cb, bool drawn) { (*send)(cb, drawn); });
	}
	if (!images.empty() && (images.back().phase >= 1 || (images.back().phase > 0 && !core.HasPair())))
		real(images.back());

	const bool made = !phases.empty();
	id<MTLCommandBuffer> last = [queue commandBuffer];
	last.label = @"images: done";
	[last addCompletedHandler:^(id<MTLCommandBuffer>) {
		std::lock_guard<std::mutex> guard(s->lock);
		s->cost += (*cost - s->cost) * 0.1;
		const double ready = *longest * 1000;
		if (made && ready > 0 && ready < 250) {
			s->ready_ms.push_back(ready);
			s->recent_ready[s->ready_count++ % s->recent_ready.size()] = ready;
		}
	}];
	[last commit];

	std::lock_guard<std::mutex> guard(s->lock);
	s->stats.made += unsigned(phases.size());
	s->stats.delay = (d.line.Delay() + s->transit) * 1000;
	s->stats.lead = lead * 1000;
	s->stats.transit = s->transit * 1000;
	s->stats.level = d.level;
	s->stats.steps = d.line.Steps();
	if (made)
		s->stats.system = core.UsedSystem();
}

bool NWPacedPresent::Affordable() const {
	return impl_->level < 2;
}

int NWPacedPresent::Level() const {
	return impl_->level;
}

NWPacedPresent::Statistics NWPacedPresent::TakeStatistics() {
	Impl &d = *impl_;
	const double now = CACurrentMediaTime();
	std::lock_guard<std::mutex> guard(d.shared->lock);
	Shared &s = *d.shared;
	Statistics out = s.stats;
	out.spacing_p50 = Percentile(s.spacing, 0.5);
	out.spacing_p95 = Percentile(s.spacing, 0.95);
	out.spacing_max = Percentile(s.spacing, 1.0);
	out.ready_p95 = Percentile(s.ready_ms, 0.95);
	out.gpu_per_second = d.stats_since > 0 ? s.gpu_ms / std::max(0.001, now - d.stats_since) : 0;
	out.level = d.level;
	d.stats_since = now;
	s.stats = {};
	s.spacing.clear();
	s.ready_ms.clear();
	s.gpu_ms = 0;
	return out;
}
