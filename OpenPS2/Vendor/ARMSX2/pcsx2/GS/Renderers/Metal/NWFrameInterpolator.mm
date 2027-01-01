// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "NWFrameInterpolator.h"

#import <QuartzCore/QuartzCore.h>
#include <TargetConditionals.h>
#if defined(NW_NATIVE_METAL_CHECK) && !TARGET_OS_SIMULATOR && __has_include(<Metal/MTL4CommandBuffer.h>)
#define NW_FRAMEGEN_COMPUTE4 1
#include "NWFrameCompute4.h"
#else
#define NW_FRAMEGEN_COMPUTE4 0
#endif

#include "NWFrameTimeline.h"
#include "NWSystemInterpolation.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

#if !__has_feature(objc_arc)
#error "NWFrameInterpolator.mm must be compiled with -fobjc-arc"
#endif

namespace {

struct SearchUniform {
	int level, range, patch, neighbors;
	float lambda, zero_bias;
	int block, direction;
};
struct SynthUniform {
	float phase, static_epsilon, reject, keep_zero, cut_cost, cut_fraction;
	uint32_t block_cols, block_rows, block, pad;
	float consistency_px, consistency_rel, skip_fraction, glyph_edge;
	uint32_t mask_cols, mask_rows, mask_tile, mask_used;
};
struct VideoUniform {
	float phase;
	uint32_t still_pairs, mask_cols, mask_rows, mask_tile, mask_used, deghost, pad;
};
struct StillUniform {
	float static_epsilon, glyph_edge;
	uint32_t continues, pad;
};
struct GlobalUniform {
	int quant, radius, around;
	float min_share;
};

constexpr int kLevels = 8;
constexpr int kMaskTile = 8;
constexpr int kMaskBuffers = 3;
constexpr int kMaxRegions = 64;
#if NW_SYSTEM_INTERPOLATION
#ifndef NW_STILL_PAIRS
#define NW_STILL_PAIRS 3
#endif
constexpr uint32_t kStillPairs = NW_STILL_PAIRS;
#endif

struct Region {
	float x, y, w, h;
};

using CopyRegionsIMP = NSInteger (*)(id, SEL, float *, NSInteger, float *);
struct Protection {
	Class cls = nil;
	SEL sel = nullptr;
	CopyRegionsIMP copy = nullptr;
	Protection() {
		cls = NSClassFromString(@"NWFrameProtection");
		sel = NSSelectorFromString(@"copyRects:max:crop:");
		if (cls && [cls respondsToSelector:sel])
			copy = (CopyRegionsIMP)[cls methodForSelector:sel];
	}
	int Read(Region *out, int max, Region *crop) const {
		if (!copy)
			return 0;
		float c[4] = {0, 0, 1, 1};
		const NSInteger n = copy(cls, sel, &out->x, max, c);
		*crop = {c[0], c[1], c[2], c[3]};
		return (int)std::clamp<NSInteger>(n, 0, max);
	}
};
const Protection &AppProtection() {
	static const Protection protection;
	return protection;
}

using NoteFramesIMP = void (*)(id, SEL, NSInteger, NSInteger);
using NoteDisplayedIMP = void (*)(id, SEL, double);
using NoteIdentityIMP = void (*)(id, SEL, double, uint64_t);
using SuspendedIMP = BOOL (*)(id, SEL);
struct Meter {
	Class cls = nil;
	SEL sel = nullptr, displayedSel = nullptr, identitySel = nullptr, suspendedSel = nullptr;
	NoteFramesIMP note = nullptr;
	NoteDisplayedIMP displayed = nullptr;
	NoteIdentityIMP identity = nullptr;
	SuspendedIMP suspended = nullptr;
	Meter() {
		cls = NSClassFromString(@"NWFrameGenMeter");
		sel = NSSelectorFromString(@"noteGameFrames:generated:");
		displayedSel = NSSelectorFromString(@"noteDisplayedAt:");
		if (cls && [cls respondsToSelector:sel])
			note = (NoteFramesIMP)[cls methodForSelector:sel];
		if (cls && [cls respondsToSelector:displayedSel])
			displayed = (NoteDisplayedIMP)[cls methodForSelector:displayedSel];
		identitySel = NSSelectorFromString(@"noteDisplayedAt:identity:");
		if (cls && [cls respondsToSelector:identitySel])
			identity = (NoteIdentityIMP)[cls methodForSelector:identitySel];
		suspendedSel = NSSelectorFromString(@"suspended");
		if (cls && [cls respondsToSelector:suspendedSel])
			suspended = (SuspendedIMP)[cls methodForSelector:suspendedSel];
	}
};
const Meter &AppMeter() {
	static const Meter meter;
	return meter;
}

std::atomic<int> g_repeats{0};
std::atomic<double> g_repeatAt{0};

bool Hot() {
	static std::atomic<double> checked{-1};
	static std::atomic<bool> hot{false};
	const double now = CACurrentMediaTime();
	if (now - checked.load(std::memory_order_relaxed) > 0.5) {
		checked.store(now, std::memory_order_relaxed);
		hot.store(NSProcessInfo.processInfo.thermalState >= NSProcessInfoThermalStateSerious, std::memory_order_relaxed);
	}
	return hot.load(std::memory_order_relaxed);
}

}

void NWFrameInterpolator::NoteShown(int game, int generated) {
	const Meter &meter = AppMeter();
	if (generated > 0) {
		if (CACurrentMediaTime() - g_repeatAt.load(std::memory_order_relaxed) > 1.0)
			g_repeats.store(0, std::memory_order_relaxed);
		int pending = g_repeats.load(std::memory_order_relaxed);
		while (pending > 0) {
			const int take = std::min(pending, generated);
			if (g_repeats.compare_exchange_weak(pending, pending - take, std::memory_order_relaxed)) {
				generated -= take;
				break;
			}
		}
	}
	if (meter.note && (game > 0 || generated > 0))
		meter.note(meter.cls, meter.sel, game, generated);
}

void NWFrameInterpolator::NoteDisplayed(double at, uint64_t identity) {
	const Meter &meter = AppMeter();
	if (meter.identity)
		meter.identity(meter.cls, meter.identitySel, at, identity);
}

bool NWFrameInterpolator::Suspended() {
	const Meter &meter = AppMeter();
	return (meter.suspended && meter.suspended(meter.cls, meter.suspendedSel)) || Hot();
}

void NWFrameInterpolator::PresentAt(id<MTLCommandBuffer> cb, id<CAMetalDrawable> drawable, double at,
	const std::shared_ptr<NWPresentChain> &chain, double planned) {
	if (!cb || !drawable)
		return;
#if !TARGET_OS_SIMULATOR
	if (chain) {
		std::shared_ptr<NWPresentChain> keep = chain;
		[drawable addPresentedHandler:^(id<MTLDrawable> shown) {
			keep->NoteDisplayed(planned, shown.presentedTime);
		}];
	}
#else
	(void)planned;
#endif
	if (at > 0)
		[cb presentDrawable:drawable atTime:at];
	else
		[cb presentDrawable:drawable];
}

void NWFrameInterpolator::WatchDisplayed(id<CAMetalDrawable> drawable) {
#if TARGET_OS_SIMULATOR
	(void)drawable;
#else
	const Meter &meter = AppMeter();
	if (!meter.displayed || !drawable)
		return;
	[drawable addPresentedHandler:^(id<MTLDrawable> shown) {
		const Meter &m = AppMeter();
		m.displayed(m.cls, m.displayedSel, shown.presentedTime);
	}];
#endif
}

struct NWFrameInterpolator::Impl {
	id<MTLComputePipelineState> luma, down, gain, search, refine, refineDir, median, global, cut, confidence, synth, settle;
	id<MTLBuffer> tally;
	id<MTLBuffer> state;
	bool ready = false;
	id<MTLDevice> device;

	int w = 0, h = 0, base = 0, block = 8, bw = 0, bh = 0;
	MTLPixelFormat format = MTLPixelFormatInvalid;
	id<MTLTexture> frames[2];
	id<MTLTexture> pyramid[2][kLevels];
	bool pyramidValid[2] = {};
	id<MTLTexture> field[2];
	id<MTLTexture> forward, backward;
	id<MTLTexture> out;
	int latest = -1;
	int count = 0;

	id<MTLBuffer> mask[kMaskBuffers];
	int maskIndex = 0, maskCols = 0, maskRows = 0;
	std::vector<uint8_t> tiles;
	std::vector<Region> hints[2];
	std::vector<Region> pending;
	bool pendingSet = false;
	bool layerMapped = false;
	bool maskUsed = false;
	bool systemAllowed = true, systemUsed = false;
	bool systemReady = false, userSystem = true, deghost = true;
#if NW_SYSTEM_INTERPOLATION
	std::shared_ptr<NWSystemInterpolation::Session> session;
	id<MTLComputePipelineState> toVideo, videoSmall, videoCut, videoStill, fromVideo;
	NWSystemInterpolation::Picture *video[2] = {};
	id<MTLTexture> small[2];
	id<MTLTexture> still[2];
	uint64_t pushes = 0, counted = 0, prepared = 0;
	std::array<NWSystemInterpolation::Picture *, 9> made{};
	id<MTLCommandQueue> systemQueue;
	id<MTLSharedEvent> systemEvent;
	uint64_t systemSequence = 0;
	bool OpenSystem();
	void CloseSystem();
	void ForgetVideo(int slot);
	void ForgetMade();
	bool ToVideo(id<MTLCommandBuffer> cb, int slot);
	void EncodeShot(id<MTLCommandBuffer> cb);
	bool MakePlace(id<MTLCommandBuffer> cb, int place);
	void EncodeFromVideo(id<MTLCommandBuffer> cb, float phase, NWSystemInterpolation::Picture *picture);
	template <class Body> bool OnSystemQueue(id<MTLCommandBuffer> producer, Body &&body);
	bool ShotWithSystem(id<MTLCommandBuffer> producer);
	bool SynthesizeWithSystem(id<MTLCommandBuffer> producer, float phase);
	bool MakeWithSystem(id<MTLCommandQueue> queue, NWFrameInterpolator &owner, const float *phases, int count,
		void (^each)(id<MTLCommandBuffer>, int, id<MTLTexture>, id<MTLBuffer>), void (^commit)(id<MTLCommandBuffer>, bool));
#endif
	Region layer = {0, 0, 1, 1};

	void Allocate(id<MTLDevice> device, int width, int height, MTLPixelFormat pixelFormat);
	template <class E> void EncodePyramid(E &enc, int slot);
	template <class E> void Motion(E &enc);
	template <class E> void Synthesis(E &enc, SynthUniform su);
#if NW_FRAMEGEN_COMPUTE4
	std::shared_ptr<NWFrameCompute::State> compute;
#endif
	void EnsureMotion(id<MTLCommandBuffer> cb);
	void WatchRepeats(id<MTLCommandBuffer> cb, id<MTLBuffer> verdict);
	SynthUniform Synth(float phase) const {
		const float scale = float(1 << base);
		return {phase, 1.5f / 255.0f, 0.12f, 0.06f, 0.08f, 0.5f, (uint32_t)bw, (uint32_t)bh, (uint32_t)block, 0,
			1.5f * scale, 0.25f, 0.30f, 0.35f, (uint32_t)maskCols, (uint32_t)maskRows, (uint32_t)kMaskTile, 0};
	}
	bool BuildMask(bool publish = true);
	void Mark(const Region &r);
};

NWFrameInterpolator::NWFrameInterpolator() : impl_(new Impl()) {}

NWFrameInterpolator::~NWFrameInterpolator() {
#if NW_SYSTEM_INTERPOLATION
	impl_->CloseSystem();
#endif
	delete impl_;
}

bool NWFrameInterpolator::Prepare(id<MTLDevice> device, id<MTLLibrary> library) {
	Impl &d = *impl_;
	if (d.ready)
		return true;
	if (!device)
		return false;
	if (!library) {
		if (@available(macOS 26.0, iOS 26.0, *)) {
			library = [device newDefaultLibrary];
		} else if (NSString *path = [NSBundle.mainBundle pathForResource:@"NWShaders18" ofType:@"metallib"]) {
			library = [device newLibraryWithURL:[NSURL fileURLWithPath:path] error:nil];
		}
	}
	if (!library || ![library newFunctionWithName:@"fg_confidence"])
		return false;
	auto make = [&](NSString *name) -> id<MTLComputePipelineState> {
		id<MTLFunction> fn = [library newFunctionWithName:name];
		if (!fn)
			return nil;
		NSError *error = nil;
		id<MTLComputePipelineState> p = [device newComputePipelineStateWithFunction:fn error:&error];
		if (!p)
			NSLog(@"Frame interpolation: %@ unavailable: %@", name, error);
		return p;
	};
	d.luma = make(@"fg_luma_full");
	d.down = make(@"fg_luma_down");
	d.gain = make(@"fg_gain");
	d.search = make(@"fg_search");
	d.refine = make(@"fg_refine");
	d.refineDir = make(@"fg_refine_dir");
	d.median = make(@"fg_median");
	d.global = make(@"fg_global");
	d.cut = make(@"fg_scene_cut");
	d.confidence = make(@"fg_confidence");
	d.synth = make(@"fg_synthesize");
	d.settle = make(@"fg_settle");
#if NW_SYSTEM_INTERPOLATION
	d.toVideo = make(@"fg_to_video");
	d.videoSmall = make(@"fg_video_small");
	d.videoCut = make(@"fg_video_cut");
	d.videoStill = make(@"fg_video_still");
	d.fromVideo = make(@"fg_from_video");
#endif
	d.state = [device newBufferWithLength:64 options:MTLResourceStorageModePrivate];
	d.device = device;
	NSUserDefaults *defaults = NSUserDefaults.standardUserDefaults;
	d.userSystem = ![defaults objectForKey:@"nw.framegen.system"] || [defaults boolForKey:@"nw.framegen.system"];
	d.systemAllowed = d.systemAllowed && d.userSystem;
	d.deghost = ![defaults objectForKey:@"nw.framegen.deghost"] || [defaults boolForKey:@"nw.framegen.deghost"];
	NWPresentChainEnabled().store(![defaults objectForKey:@"nw.framegen.paced"] || [defaults boolForKey:@"nw.framegen.paced"],
		std::memory_order_relaxed);
	d.ready = d.luma && d.down && d.gain && d.search && d.refine && d.refineDir && d.median && d.global && d.cut && d.confidence &&
		d.synth && d.settle && d.state;
	AppProtection();
	return d.ready;
}

bool NWFrameInterpolator::Ready() const {
	return impl_->ready;
}

void NWFrameInterpolator::Impl::Allocate(id<MTLDevice> device, int width, int height, MTLPixelFormat pixelFormat) {
	w = width;
	h = height;
	format = pixelFormat;
	base = w <= 1000 ? 0 : (w <= 2000 ? 1 : (w <= 4000 ? 2 : 3));
	block = 8 << base;
	bw = (w + block - 1) / block;
	bh = (h + block - 1) / block;
	auto tex = [&](MTLPixelFormat f, int tw, int th, MTLTextureUsage usage) {
		MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:f width:std::max(1, tw) height:std::max(1, th) mipmapped:NO];
		desc.usage = usage;
		desc.storageMode = MTLStorageModePrivate;
		return [device newTextureWithDescriptor:desc];
	};
	const MTLTextureUsage rw = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
	for (int s = 0; s < 2; s++) {
		frames[s] = tex(format, w, h, MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget);
		for (int l = 0; l < kLevels; l++)
			pyramid[s][l] = l <= base + 3 ? tex(MTLPixelFormatR16Float, w >> l, h >> l, rw) : nil;
		pyramidValid[s] = false;
	}
	field[0] = tex(MTLPixelFormatRGBA32Float, bw, bh, rw);
	field[1] = tex(MTLPixelFormatRGBA32Float, bw, bh, rw);
	forward = tex(MTLPixelFormatRGBA32Float, bw, bh, rw);
	backward = tex(MTLPixelFormatRGBA32Float, bw, bh, rw);
	out = tex(format, w, h, rw | MTLTextureUsageRenderTarget);
	tally = [device newBufferWithLength:(size_t)bw * bh * 8 options:MTLResourceStorageModePrivate];
	maskCols = (w + kMaskTile - 1) / kMaskTile;
	maskRows = (h + kMaskTile - 1) / kMaskTile;
	tiles.assign((size_t)maskCols * maskRows, 0);
	for (int i = 0; i < kMaskBuffers; i++)
		mask[i] = [device newBufferWithLength:std::max<size_t>(16, tiles.size()) options:MTLResourceStorageModeShared | MTLResourceCPUCacheModeWriteCombined];
	latest = -1;
	count = 0;
}

void NWFrameInterpolator::Impl::Mark(const Region &r) {
	const int x0 = std::max(0, (int)std::floor(r.x * w / kMaskTile) - 1);
	const int y0 = std::max(0, (int)std::floor(r.y * h / kMaskTile) - 1);
	const int x1 = std::min(maskCols - 1, (int)std::ceil((r.x + r.w) * w / kMaskTile));
	const int y1 = std::min(maskRows - 1, (int)std::ceil((r.y + r.h) * h / kMaskTile));
	for (int y = y0; y <= y1; y++)
		if (x1 >= x0)
			std::memset(&tiles[(size_t)y * maskCols + x0], 1, (size_t)(x1 - x0 + 1));
}

bool NWFrameInterpolator::Impl::BuildMask(bool publish) {
	Region found[kMaxRegions], crop = {0, 0, 1, 1};
	const int n = AppProtection().Read(found, kMaxRegions, &crop);
	if (n == 0 && hints[0].empty() && hints[1].empty())
		return false;
	std::fill(tiles.begin(), tiles.end(), 0);
	bool any = false;
	auto add = [&](Region r) {
		if (!(r.w > 0 && r.h > 0) || r.x >= 1 || r.y >= 1 || r.x + r.w <= 0 || r.y + r.h <= 0)
			return;
		Mark(r);
		any = true;
	};
	for (int i = 0; i < 2; i++)
		for (const Region &r : hints[i])
			add(r);
	for (int i = 0; i < n; i++) {
		Region r = found[i];
		if (layerMapped) {
			r = {crop.x + r.x * crop.w, crop.y + r.y * crop.h, r.w * crop.w, r.h * crop.h};
			if (layer.w <= 0 || layer.h <= 0)
				continue;
			r = {(r.x - layer.x) / layer.w, (r.y - layer.y) / layer.h, r.w / layer.w, r.h / layer.h};
		}
		add(r);
	}
	if (!any || !publish)
		return any;
	maskIndex = (maskIndex + 1) % kMaskBuffers;
	std::memcpy(mask[maskIndex].contents, tiles.data(), tiles.size());
	return true;
}

void NWFrameInterpolator::Push(id<MTLCommandBuffer> cb, id<MTLTexture> source, MTLOrigin origin, MTLSize size) {
	Impl &d = *impl_;
	if (!d.ready || !source || size.width == 0 || size.height == 0)
		return;
	if ((int)size.width != d.w || (int)size.height != d.h || source.pixelFormat != d.format)
		d.Allocate(cb.device, (int)size.width, (int)size.height, source.pixelFormat);
	const int slot = d.latest < 0 ? 0 : (d.latest ^ 1);
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	blit.label = @"frame interpolation: keep";
	[blit copyFromTexture:source sourceSlice:0 sourceLevel:0 sourceOrigin:origin sourceSize:MTLSizeMake(size.width, size.height, 1)
		toTexture:d.frames[slot] destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
	[blit endEncoding];
	d.pyramidValid[slot] = false;
#if NW_SYSTEM_INTERPOLATION
	d.ForgetVideo(slot);
	d.ForgetMade();
	d.pushes++;
#endif
	d.systemReady = false;
	d.count = d.latest < 0 ? 1 : 2;
	d.latest = slot;
	d.hints[0].swap(d.hints[1]);
	d.hints[1].clear();
	if (d.pendingSet)
		d.hints[1].swap(d.pending);
	d.pending.clear();
	d.pendingSet = false;
}

void NWFrameInterpolator::SetProtectedRegions(const float *xywh, int count) {
	Impl &d = *impl_;
	d.pending.clear();
	for (int i = 0; i < count && i < kMaxRegions; i++)
		d.pending.push_back({xywh[i * 4], xywh[i * 4 + 1], xywh[i * 4 + 2], xywh[i * 4 + 3]});
	d.pendingSet = true;
}

void NWFrameInterpolator::SetLayerRegion(float x, float y, float width, float height) {
	Impl &d = *impl_;
	d.layerMapped = true;
	d.layer = {x, y, width, height};
}

bool NWFrameInterpolator::HasPair() const {
	return impl_->count >= 2;
}

namespace {
struct ClassicEncoder {
	id<MTLComputeCommandEncoder> enc;
	void Texture(unsigned index, id<MTLTexture> tex) { [enc setTexture:tex atIndex:index]; }
	void Buffer(unsigned index, id<MTLBuffer> buf) { [enc setBuffer:buf offset:0 atIndex:index]; }
	template <typename T> void Constant(unsigned index, const T &value) {
		[enc setBytes:&value length:sizeof(value) atIndex:index];
	}
	void Mask(id<MTLBuffer> mask, const std::vector<uint8_t> &, bool) { Buffer(2, mask); }
	void Barrier(MTLBarrierScope scope) { [enc memoryBarrierWithScope:scope]; }
	void Threads(id<MTLComputePipelineState> kernel, MTLSize grid, MTLSize group) {
		[enc setComputePipelineState:kernel];
		[enc dispatchThreads:grid threadsPerThreadgroup:group];
	}
	void Groups(id<MTLComputePipelineState> kernel, MTLSize grid, MTLSize group) {
		[enc setComputePipelineState:kernel];
		[enc dispatchThreadgroups:grid threadsPerThreadgroup:group];
	}
};
template <class E>
void Dispatch2D(E &enc, id<MTLComputePipelineState> p, NSUInteger w, NSUInteger h) {
	enc.Threads(p, MTLSizeMake(w, h, 1), MTLSizeMake(8, 8, 1));
}
}

template <class E>
void NWFrameInterpolator::Impl::EncodePyramid(E &enc, int slot) {
	enc.Texture(0, frames[slot]);
	enc.Texture(1, pyramid[slot][0]);
	Dispatch2D(enc, luma, w, h);
	for (int l = 1; l <= base + 3; l++) {
		enc.Barrier(MTLBarrierScopeTextures);
		enc.Texture(0, pyramid[slot][l - 1]);
		enc.Texture(1, pyramid[slot][l]);
		Dispatch2D(enc, down, pyramid[slot][l].width, pyramid[slot][l].height);
	}
	pyramidValid[slot] = true;
}

void NWFrameInterpolator::Estimate(id<MTLCommandBuffer> cb) {
	Impl &d = *impl_;
	if (!d.ready || d.count < 2)
		return;
#if NW_SYSTEM_INTERPOLATION
	if (d.ShotWithSystem(cb)) {
		d.systemReady = true;
		return;
	}
#endif
	d.systemReady = false;
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	[blit fillBuffer:d.state range:NSMakeRange(0, 64) value:0];
	[blit endEncoding];

	id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
	enc.label = @"frame interpolation: motion";
	ClassicEncoder adapter{enc};
	d.Motion(adapter);
	[enc endEncoding];
}

template <class E>
void NWFrameInterpolator::Impl::Motion(E &enc) {
	Impl &d = *this;
	const int curr = d.latest, prev = d.latest ^ 1;
	if (!d.pyramidValid[prev])
		d.EncodePyramid(enc, prev);
	d.EncodePyramid(enc, curr);
	enc.Barrier(MTLBarrierScopeTextures);

	const int base = d.base;
	enc.Texture(0, d.pyramid[prev][base + 3]);
	enc.Texture(1, d.pyramid[curr][base + 3]);
	enc.Buffer(0, d.state);
	enc.Threads(d.gain, MTLSizeMake(256, 1, 1), MTLSizeMake(256, 1, 1));
	enc.Barrier(MTLBarrierScopeBuffers);

	auto search = [&](id<MTLComputePipelineState> p, const SearchUniform &u, int src) {
		enc.Texture(0, d.pyramid[prev][u.level]);
		enc.Texture(1, d.pyramid[curr][u.level]);
		enc.Texture(2, d.field[src]);
		enc.Texture(3, d.field[src ^ 1]);
		enc.Constant(0, u);
		enc.Buffer(1, d.state);
		enc.Groups(p, MTLSizeMake(d.bw, d.bh, 1), MTLSizeMake(32, 1, 1));
		enc.Barrier(MTLBarrierScopeTextures);
	};
	auto global = [&](id<MTLTexture> f, const GlobalUniform &g) {
		enc.Texture(0, f);
		enc.Buffer(0, d.state);
		enc.Constant(1, g);
		enc.Threads(d.global, MTLSizeMake(1024, 1, 1), MTLSizeMake(1024, 1, 1));
		enc.Barrier(MTLBarrierScopeBuffers);
	};

	search(d.search, {base + 3, 4, 4, -1, 0.004f, 0.004f, d.block, 0}, 1);
	search(d.search, {base + 2, 1, 4, 1, 0.004f, 0.004f, d.block, 0}, 0);
	search(d.search, {base + 1, 1, 6, 1, 0.004f, 0.004f, d.block, 0}, 1);
	global(d.field[0], {4, 16, 0, 0.10f});
	search(d.refine, {base, 1, 10, 1, 0.002f, 0.003f, d.block, 0}, 0);
	enc.Texture(0, d.field[1]);
	enc.Texture(1, d.field[0]);
	Dispatch2D(enc, d.median, d.bw, d.bh);
	enc.Barrier(MTLBarrierScopeTextures);
	global(d.field[0], {1, 4, 1, 0.05f});

	for (int direction = 1; direction >= -1; direction -= 2) {
		const SearchUniform u = {base, 1, 10, 1, 0.002f, 0.003f, d.block, direction};
		enc.Texture(0, d.pyramid[prev][base]);
		enc.Texture(1, d.pyramid[curr][base]);
		enc.Texture(2, d.field[0]);
		enc.Texture(3, direction > 0 ? d.forward : d.backward);
		enc.Constant(0, u);
		enc.Buffer(1, d.state);
		enc.Groups(d.refineDir, MTLSizeMake(d.bw, d.bh, 1), MTLSizeMake(32, 1, 1));
	}
	enc.Barrier(MTLBarrierScopeTextures);

	const SynthUniform su = d.Synth(0.5f);
	enc.Texture(0, d.field[0]);
	enc.Buffer(0, d.state);
	enc.Constant(1, su);
	enc.Threads(d.cut, MTLSizeMake(256, 1, 1), MTLSizeMake(256, 1, 1));

	enc.Texture(0, d.field[0]);
	enc.Texture(1, d.forward);
	enc.Texture(2, d.backward);
	enc.Constant(0, su);
	enc.Buffer(1, d.state);
	Dispatch2D(enc, d.confidence, d.bw, d.bh);
}

void NWFrameInterpolator::Impl::EnsureMotion(id<MTLCommandBuffer> cb) {
	if (!systemReady)
		return;
	systemReady = false;
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	[blit fillBuffer:state range:NSMakeRange(0, 64) value:0];
	[blit endEncoding];
	id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
	enc.label = @"frame interpolation: motion";
	ClassicEncoder adapter{enc};
	Motion(adapter);
	[enc endEncoding];
}

void NWFrameInterpolator::Impl::WatchRepeats(id<MTLCommandBuffer> cb, id<MTLBuffer> verdict) {
	if (!verdict)
		return;
	[cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
		if (done.status != MTLCommandBufferStatusCompleted || !NWFrameInterpolator::Repeats(verdict))
			return;
		g_repeats.fetch_add(1, std::memory_order_relaxed);
		g_repeatAt.store(CACurrentMediaTime(), std::memory_order_relaxed);
	}];
}

void NWFrameInterpolator::Synthesize(id<MTLCommandBuffer> cb, float phase, bool protect) {
	Impl &d = *impl_;
	d.systemUsed = false;
	if (!d.ready || d.count < 2)
		return;
#if NW_SYSTEM_INTERPOLATION
	if (d.systemReady && d.SynthesizeWithSystem(cb, phase)) {
		d.systemUsed = true;
		if (protect)
			d.WatchRepeats(cb, CopyVerdict(cb));
		return;
	}
#endif
	d.EnsureMotion(cb);
	SynthUniform su = d.Synth(phase);
	if (protect)
		d.maskUsed = d.BuildMask();
	su.mask_used = d.maskUsed ? 1 : 0;
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	[blit fillBuffer:d.tally range:NSMakeRange(0, d.tally.length) value:0];
	[blit endEncoding];
	id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
	enc.label = @"frame interpolation: synthesis";
	ClassicEncoder adapter{enc};
	d.Synthesis(adapter, su);
	[enc endEncoding];
	if (protect)
		d.WatchRepeats(cb, CopyVerdict(cb));
}

template <class E>
void NWFrameInterpolator::Impl::Synthesis(E &enc, SynthUniform su) {
	Impl &d = *this;
	enc.Texture(0, d.frames[d.latest ^ 1]);
	enc.Texture(1, d.frames[d.latest]);
	enc.Texture(2, d.field[0]);
	enc.Texture(3, d.out);
	enc.Texture(4, d.forward);
	enc.Texture(5, d.backward);
	enc.Constant(0, su);
	enc.Buffer(1, d.state);
	enc.Mask(d.mask[d.maskIndex], d.tiles, su.mask_used != 0);
	enc.Buffer(3, d.tally);
	Dispatch2D(enc, d.synth, d.w, d.h);
	enc.Barrier(MTLBarrierScopeBuffers | MTLBarrierScopeTextures);
	Dispatch2D(enc, d.settle, d.w, d.h);
}

#if NW_SYSTEM_INTERPOLATION
void NWFrameInterpolator::Impl::ForgetVideo(int slot) {
	if (video[slot])
		video[slot]->uses.fetch_sub(1);
	video[slot] = nullptr;
}

void NWFrameInterpolator::Impl::CloseSystem() {
	ForgetMade();
	ForgetVideo(0);
	ForgetVideo(1);
	session.reset();
	small[0] = small[1] = still[0] = still[1] = nil;
	counted = 0;
}

bool NWFrameInterpolator::Impl::OpenSystem() {
	if (!systemAllowed || !toVideo || !videoSmall || !videoCut || !videoStill || !fromVideo)
		return false;
	const auto [videoW, videoH] = NWSystemInterpolation::Session::Fit(w, h);
	if (session && (session->width != videoW || session->height != videoH))
		CloseSystem();
	if (!session) {
		session = std::make_shared<NWSystemInterpolation::Session>();
		session->width = videoW;
		session->height = videoH;
		std::shared_ptr<NWSystemInterpolation::Session> opening = session;
		id<MTLDevice> gpu = device;
		dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
			@autoreleasepool { opening->Open(gpu); }
		});
	}
	return session->state.load(std::memory_order_acquire) == 1;
}

bool NWFrameInterpolator::Impl::ToVideo(id<MTLCommandBuffer> cb, int slot) {
	if (video[slot])
		return true;
	NWSystemInterpolation::Picture *picture = NWSystemInterpolation::Session::Idle(session->sources);
	if (!picture)
		return false;
	picture->uses.fetch_add(1);
	video[slot] = picture;
	if (!small[slot]) {
		MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR16Float
			width:(session->width + 15) / 16 height:(session->height + 15) / 16 mipmapped:NO];
		desc.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
		desc.storageMode = MTLStorageModePrivate;
		small[slot] = [device newTextureWithDescriptor:desc];
	}
	ClassicEncoder enc{[cb computeCommandEncoder]};
	enc.enc.label = @"frame interpolation: to video";
	enc.Texture(0, frames[slot]);
	enc.Texture(1, picture->luma);
	enc.Texture(2, picture->chroma);
	Dispatch2D(enc, toVideo, (session->width + 1) / 2, (session->height + 1) / 2);
	enc.Barrier(MTLBarrierScopeTextures);
	enc.Texture(0, picture->luma);
	enc.Texture(1, small[slot]);
	Dispatch2D(enc, videoSmall, small[slot].width, small[slot].height);
	[enc.enc endEncoding];
	return true;
}

void NWFrameInterpolator::Impl::EncodeShot(id<MTLCommandBuffer> cb) {
	const int before = latest ^ 1, after = latest;
	ClassicEncoder enc{[cb computeCommandEncoder]};
	enc.enc.label = @"frame interpolation: shot and still parts";
	enc.Texture(0, small[before]);
	enc.Texture(1, small[after]);
	enc.Buffer(0, state);
	enc.Threads(videoCut, MTLSizeMake(256, 1, 1), MTLSizeMake(256, 1, 1));
	if (counted != pushes) {
		bool fresh = false;
		for (id<MTLTexture> __strong &t : still)
			if (!t || (int)t.width != w || (int)t.height != h) {
				MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatR8Uint width:w height:h mipmapped:NO];
				desc.usage = MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite;
				desc.storageMode = MTLStorageModePrivate;
				t = [device newTextureWithDescriptor:desc];
				fresh = true;
			}
		const StillUniform u = {1.5f / 255.0f, 0.35f, !fresh && counted && counted + 1 == pushes ? 1u : 0u, 0};
		std::swap(still[0], still[1]);
		enc.Texture(0, frames[before]);
		enc.Texture(1, frames[after]);
		enc.Texture(2, still[0]);
		enc.Texture(3, still[1]);
		enc.Constant(0, u);
		Dispatch2D(enc, videoStill, w, h);
		counted = pushes;
	}
	[enc.enc endEncoding];
}

void NWFrameInterpolator::Impl::ForgetMade() {
	for (int k = 1; k < 8; k++)
		if (made[k])
			made[k]->uses.fetch_sub(1);
	made = {};
	prepared = 0;
}

template <class Body>
bool NWFrameInterpolator::Impl::OnSystemQueue(id<MTLCommandBuffer> producer, Body &&body) {
	if (!systemQueue) {
		systemQueue = [device newCommandQueue];
		systemQueue.label = @"frame interpolation: system";
		systemEvent = [device newSharedEvent];
	}
	if (!systemQueue || !systemEvent || !producer)
		return false;
	const uint64_t before = ++systemSequence, after = ++systemSequence;
	id<MTLSharedEvent> event = systemEvent;
	id<MTLCommandBuffer> gate = [systemQueue commandBuffer];
	id<MTLCommandBuffer> work = [systemQueue commandBuffer];
	if (!gate || !work) {
		event.signaledValue = std::max<uint64_t>(event.signaledValue, after);
		return false;
	}
	gate.label = @"frame interpolation: wait for frames";
	work.label = @"frame interpolation: system";
	[gate encodeWaitForEvent:event value:before];
	[gate commit];
	const bool ok = body(work);
	[work encodeSignalEvent:event value:after];
	[work addCompletedHandler:^(id<MTLCommandBuffer> done) {
		if (done.status == MTLCommandBufferStatusError && event.signaledValue < after)
			event.signaledValue = after;
	}];
	[work commit];
	[producer encodeSignalEvent:event value:before];
	[producer encodeWaitForEvent:event value:after];
	[producer addCompletedHandler:^(id<MTLCommandBuffer> done) {
		if (done.status == MTLCommandBufferStatusError && event.signaledValue < before)
			event.signaledValue = before;
	}];
	return ok;
}

bool NWFrameInterpolator::Impl::ShotWithSystem(id<MTLCommandBuffer> producer) {
	if (!systemAllowed || count < 2 || !OpenSystem() || session->Fineness(0.014) == 0)
		return false;
	if (prepared == pushes && made[0] && made[8])
		return true;
	const int before = latest ^ 1, after = latest;
	return OnSystemQueue(producer, [&](id<MTLCommandBuffer> cb) {
		if (!ToVideo(cb, before) || !ToVideo(cb, after))
			return false;
		for (NWSystemInterpolation::Picture *p : {video[before], video[after]})
			NWSystemInterpolation::Session::Use(session, p, cb);
		EncodeShot(cb);
		ForgetMade();
		made[0] = video[before];
		made[8] = video[after];
		prepared = pushes;
		session->pairs++;
		return true;
	});
}

bool NWFrameInterpolator::Impl::MakePlace(id<MTLCommandBuffer> cb, int place) {
	using NWSystemInterpolation::Picture;
	using NWSystemInterpolation::Session;
	if (made[place])
		return true;
	const int step = place & -place, from = place - step, to = place + step;
	if (!MakePlace(cb, from) || !MakePlace(cb, to))
		return false;
	Picture *into = Session::Idle(session->results);
	if (!into || !session->Middle(cb, *made[from], from, *made[to], to, *into))
		return false;
	for (Picture *p : {made[from], made[to], into})
		Session::Use(session, p, cb);
	into->uses.fetch_add(1);
	made[place] = into;
	return true;
}

void NWFrameInterpolator::Impl::EncodeFromVideo(id<MTLCommandBuffer> cb, float phase, NWSystemInterpolation::Picture *picture) {
	const int before = latest ^ 1, after = latest;
	NWSystemInterpolation::Session::Use(session, picture, cb);
	const VideoUniform u = {phase, kStillPairs, (uint32_t)maskCols, (uint32_t)maskRows, (uint32_t)kMaskTile, maskUsed ? 1u : 0u, deghost ? 1u : 0u, 0};
	ClassicEncoder enc{[cb computeCommandEncoder]};
	enc.enc.label = @"frame interpolation: from video";
	enc.Texture(0, frames[before]);
	enc.Texture(1, frames[after]);
	enc.Texture(2, picture->luma);
	enc.Texture(3, picture->chroma);
	enc.Texture(4, out);
	enc.Texture(5, still[1]);
	enc.Constant(0, u);
	enc.Buffer(1, state);
	enc.Buffer(2, mask[maskIndex]);
	Dispatch2D(enc, fromVideo, w, h);
	[enc.enc endEncoding];
}

bool NWFrameInterpolator::Impl::SynthesizeWithSystem(id<MTLCommandBuffer> producer, float phase) {
	using NWSystemInterpolation::Session;
	if (!session || session->state.load(std::memory_order_acquire) != 1 || prepared != pushes || !made[0] || !made[8] || !still[1])
		return false;
	const int fineness = session->Fineness(0.014);
	if (fineness == 0)
		return false;
	const int place = Session::Place(phase, fineness);
	maskUsed = BuildMask();
	return OnSystemQueue(producer, [&](id<MTLCommandBuffer> cb) {
		const std::shared_ptr<Session> keep = session;
		const bool fresh = !made[place];
		if (!MakePlace(cb, place))
			return false;
		int nearest = 0;
		for (int k = 1; k <= 8; k++)
			if (made[k] && std::abs(k - place) < std::abs(nearest - place))
				nearest = k;
		EncodeFromVideo(cb, phase, made[nearest]);
		[cb addCompletedHandler:^(id<MTLCommandBuffer> done) {
			const double gpu = done.GPUEndTime - done.GPUStartTime;
			if (!fresh || done.status != MTLCommandBufferStatusCompleted || !(gpu > 0) || gpu > 0.2)
				return;
			const double old = keep->cost.load(std::memory_order_relaxed);
			keep->cost.store(old + (gpu - old) * 0.1, std::memory_order_relaxed);
		}];
		return true;
	});
}

bool NWFrameInterpolator::Impl::MakeWithSystem(id<MTLCommandQueue> queue, NWFrameInterpolator &owner, const float *phases,
	int count, void (^each)(id<MTLCommandBuffer>, int, id<MTLTexture>, id<MTLBuffer>), void (^commit)(id<MTLCommandBuffer>, bool)) {
	using NWSystemInterpolation::Picture;
	using NWSystemInterpolation::Session;
	if (count > Session::kMost || !OpenSystem())
		return false;
	const int fineness = session->Fineness(0.014);
	if (fineness == 0)
		return false;
	const int before = latest ^ 1, after = latest;
	id<MTLCommandBuffer> cb = [queue commandBuffer];
	cb.label = @"images: to video";
	if (!ToVideo(cb, before) || !ToVideo(cb, after)) {
		commit(cb, true);
		return false;
	}
	for (Picture *p : {video[before], video[after]})
		Session::Use(session, p, cb);
	EncodeShot(cb);
	id<MTLBuffer> verdict = owner.CopyVerdict(cb);
	maskUsed = BuildMask();
	Session::Time(session, cb, false);
	commit(cb, true);

	std::array<Picture *, 9> at{};
	at[0] = video[before];
	at[8] = video[after];
	session->pairs++;
	std::function<bool(int)> make = [&](int place) {
		if (at[place])
			return true;
		const int step = place & -place, from = place - step, to = place + step;
		if (!make(from) || !make(to))
			return false;
		Picture *into = Session::Idle(session->results);
		id<MTLCommandBuffer> middle = [queue commandBuffer];
		middle.label = @"images: system interpolation";
		if (!into || !session->Middle(middle, *at[from], from, *at[to], to, *into))
			return false;
		for (Picture *p : {at[from], at[to], into})
			Session::Use(session, p, middle);
		into->uses.fetch_add(1);
		Session::Time(session, middle, true);
		commit(middle, false);
		at[place] = into;
		return true;
	};
	for (int i = 0; i < count; i++) {
		const int place = Session::Place(phases[i], i == 0 ? fineness : 3);
		make(place);
		int nearest = 0;
		for (int k = 1; k <= 8; k++)
			if (at[k] && std::abs(k - place) < std::abs(nearest - place))
				nearest = k;
		cb = [queue commandBuffer];
		cb.label = @"images: from video";
		Session::Use(session, at[nearest], cb);
		const VideoUniform u = {phases[i], kStillPairs, (uint32_t)maskCols, (uint32_t)maskRows, (uint32_t)kMaskTile, maskUsed ? 1u : 0u, deghost ? 1u : 0u, 0};
		ClassicEncoder enc{[cb computeCommandEncoder]};
		enc.enc.label = @"frame interpolation: from video";
		enc.Texture(0, frames[before]);
		enc.Texture(1, frames[after]);
		enc.Texture(2, at[nearest]->luma);
		enc.Texture(3, at[nearest]->chroma);
		enc.Texture(4, out);
		enc.Texture(5, still[1]);
		enc.Constant(0, u);
		enc.Buffer(1, state);
		enc.Buffer(2, mask[maskIndex]);
		Dispatch2D(enc, fromVideo, w, h);
		[enc.enc endEncoding];
		each(cb, i, out, verdict);
		Session::Time(session, cb, false);
		commit(cb, true);
	}
	for (int k = 1; k < 8; k++)
		if (at[k])
			at[k]->uses.fetch_sub(1);
	return true;
}
#endif

void NWFrameInterpolator::AllowSystem(bool allow) {
	Impl &d = *impl_;
	allow = allow && d.userSystem;
	d.systemAllowed = allow;
#if NW_SYSTEM_INTERPOLATION
	if (!allow)
		d.CloseSystem();
#endif
}

bool NWFrameInterpolator::UsedSystem() const {
	return impl_->systemUsed;
}

void NWFrameInterpolator::Make(id<MTLCommandQueue> queue, const float *phases, int count,
	void (^each)(id<MTLCommandBuffer>, int, id<MTLTexture>, id<MTLBuffer>), void (^commit)(id<MTLCommandBuffer>, bool)) {
	Impl &d = *impl_;
	d.systemUsed = false;
	if (!d.ready || d.count < 2 || count <= 0)
		return;
#if NW_SYSTEM_INTERPOLATION
	if (d.MakeWithSystem(queue, *this, phases, count, each, commit)) {
		d.systemUsed = true;
		return;
	}
#endif
	id<MTLCommandBuffer> cb = [queue commandBuffer];
	cb.label = @"images: block search";
	Estimate(cb);
	id<MTLBuffer> verdict = CopyVerdict(cb);
	for (int i = 0; i < count; i++) {
		Synthesize(cb, phases[i], i == 0);
		each(cb, i, d.out, verdict);
	}
	commit(cb, true);
}

#if defined(NW_NATIVE_METAL_CHECK)
uint64_t NWFrameInterpolator::Completed4() const {
#if NW_FRAMEGEN_COMPUTE4
	return impl_->compute ? impl_->compute->completed.load(std::memory_order_relaxed) : 0;
#else
	return 0;
#endif
}

bool NWFrameInterpolator::Interpolate4(id<MTLCommandBuffer> producer, float phase, bool estimate) {
#if NW_FRAMEGEN_COMPUTE4
	if (@available(macOS 26.0, iOS 26.0, *)) {
		Impl &d = *impl_;
#if NW_SYSTEM_INTERPOLATION
		if (d.systemAllowed && d.OpenSystem() && d.session->Fineness(0.014) > 0)
			return false;
#endif
		if (!d.ready || !HasPair() || !producer || producer.device != d.device ||
			producer.status != MTLCommandBufferStatusNotEnqueued || !producer.retainedReferences ||
			!(phase >= 0 && phase <= 1) || !d.state || !d.tally || !d.out)
			return false;
		if (!d.compute) {
			if (![d.device supportsFamily:MTLGPUFamilyMetal4])
				return false;
			d.compute = std::make_shared<NWFrameCompute::Pool>();
		}
		auto pool = std::static_pointer_cast<NWFrameCompute::Pool>(d.compute);
		auto slot = pool->Take(d.device, d.tiles.size());
		if (!slot)
			return false;

		auto residency = slot->residency;
		auto hold = [&](id<MTLResource> resource) {
			if (!resource)
				return false;
			[slot->retained addObject:resource];
			[residency addAllocation:resource];
			return true;
		};
		bool valid = hold(d.state) && hold(d.tally) && hold(slot->data) &&
			hold(d.out) && hold(d.forward) && hold(d.backward);
		for (int i = 0; i < 2; ++i) {
			valid = valid && hold(d.frames[i]) && hold(d.field[i]);
			for (int level = 0; level <= d.base + 3; ++level)
				valid = valid && hold(d.pyramid[i][level]);
		}
		if (!valid) {
			slot->Release();
			return false;
		}
		[slot->retained addObjectsFromArray:@[d.luma, d.down, d.gain, d.search, d.refine, d.refineDir,
			d.median, d.global, d.cut, d.confidence, d.synth, d.settle]];
		[residency commit];
		auto command = slot->commands;
		[command beginCommandBufferWithAllocator:slot->allocator];
		[command useResidencySet:residency];
		auto enc = [command computeCommandEncoder];
		if (!enc) {
			[command endCommandBuffer];
			slot->Release();
			return false;
		}
		enc.label = @"FrameGen motion and synthesis";
		[enc setArgumentTable:slot->arguments];
		if (estimate)
			[enc fillBuffer:d.state range:NSMakeRange(0, d.state.length) value:0];
		[enc fillBuffer:d.tally range:NSMakeRange(0, d.tally.length) value:0];
		[enc barrierAfterEncoderStages:MTLStageBlit beforeEncoderStages:MTLStageDispatch
			visibilityOptions:MTL4VisibilityOptionDevice];
		NWFrameCompute::Encoder adapter{*slot, enc};
		if (estimate) {
			d.Motion(adapter);
			adapter.Barrier(MTLBarrierScopeBuffers | MTLBarrierScopeTextures);
		}
		auto uniform = d.Synth(phase);
		uniform.mask_used = d.BuildMask(false);
		d.Synthesis(adapter, uniform);
		[enc endEncoding];
		[command endCommandBuffer];

		auto event = slot->event;
		const uint64_t before = ++slot->sequence, after = ++slot->sequence;
		[producer encodeSignalEvent:event value:before];
		[producer encodeWaitForEvent:event value:after];
		[producer addCompletedHandler:^(id<MTLCommandBuffer> finished) {
			if (finished.status == MTLCommandBufferStatusError) {
				pool->failed.store(true, std::memory_order_release);
				if (event.signaledValue < before)
					event.signaledValue = before;
			}
		}];
		auto session = [NSUserDefaults.standardUserDefaults volatileDomainForName:@"NWMetalSession"];
		NSString *source = session[@"source"];
		NSNumber *started = session[@"started"];
		auto options = [MTL4CommitOptions new];
		[options addFeedbackHandler:^(id<MTL4CommitFeedback> result) {
			if (result.error) {
				pool->failed.store(true, std::memory_order_release);
				if (event.signaledValue < after)
					event.signaledValue = after;
				NSLog(@"FrameGen Metal 4: %@", result.error);
			} else {
				const auto count = pool->completed.fetch_add(1, std::memory_order_relaxed) + 1;
				if (source && started && (count == 1 || count % 30 == 0)) {
					dispatch_async(dispatch_get_main_queue(), ^{
						[NSNotificationCenter.defaultCenter postNotificationName:@"NWMetalStage"
							object:nil userInfo:@{@"source":source, @"started":started,
							@"kind":@"framegen", @"api":@4, @"completed":@(count)}];
					});
				}
			}
			slot->Release();
		}];
		id<MTL4CommandBuffer> list[] = {command};
		[pool->queue waitForEvent:event value:before];
		[pool->queue commit:list count:1 options:options];
		[pool->queue signalEvent:event value:after];
		return true;
	}
#endif
	return false;
}
#endif

id<MTLTexture> NWFrameInterpolator::Output() const {
	return impl_->out;
}

id<MTLTexture> NWFrameInterpolator::Latest() const {
	return impl_->latest >= 0 ? impl_->frames[impl_->latest] : nil;
}

id<MTLTexture> NWFrameInterpolator::Previous() const {
	return impl_->count >= 2 ? impl_->frames[impl_->latest ^ 1] : nil;
}

namespace {
struct Verdict {
	float gain;
	uint32_t cut;
	int32_t global[2];
	uint32_t global_ok;
	float change;
	uint32_t unconfirmed, pad2;
	uint32_t blocks;
	float skip_fraction;
};
}

id<MTLBuffer> NWFrameInterpolator::CopyVerdict(id<MTLCommandBuffer> cb) {
	Impl &d = *impl_;
	id<MTLBuffer> out = [d.device newBufferWithLength:sizeof(Verdict) options:MTLResourceStorageModeShared];
	auto *verdict = static_cast<Verdict *>(out.contents);
	if (!verdict)
		return nil;
	verdict->blocks = uint32_t(d.bw * d.bh);
	verdict->skip_fraction = d.Synth(0.5f).skip_fraction;
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	[blit copyFromBuffer:d.state sourceOffset:0 toBuffer:out destinationOffset:0 size:offsetof(Verdict, blocks)];
	[blit endEncoding];
	return out;
}

bool NWFrameInterpolator::Repeats(id<MTLBuffer> verdict) {
	const auto *v = static_cast<const Verdict *>(verdict.contents);
	return v && (v->cut != 0 || float(v->unconfirmed) > v->skip_fraction * float(v->blocks));
}

float NWFrameInterpolator::Change(id<MTLBuffer> verdict) {
	const auto *v = static_cast<const Verdict *>(verdict.contents);
	return v && v->cut == 0 ? v->change : 0;
}

void NWFrameInterpolator::Copy(id<MTLCommandBuffer> cb, id<MTLTexture> image, id<MTLTexture> target, MTLOrigin origin) {
	if (!image || !target)
		return;
	id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
	blit.label = @"frame interpolation: copy";
	[blit copyFromTexture:image sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0) sourceSize:MTLSizeMake(image.width, image.height, 1)
		toTexture:target destinationSlice:0 destinationLevel:0 destinationOrigin:origin];
	[blit endEncoding];
}

void NWFrameInterpolator::Reset() {
	impl_->latest = -1;
	impl_->count = 0;
	impl_->systemReady = false;
	impl_->hints[0].clear();
	impl_->hints[1].clear();
#if NW_SYSTEM_INTERPOLATION
	impl_->ForgetMade();
	impl_->counted = 0;
#endif
}

struct NWDeferredPresentShared {
	std::mutex lock;
	id<MTLTexture> target;
	id<MTLCommandQueue> queue;
	CAMetalLayer *layer = nil;
	double minimum = 0.0, scheduledAt = 0.0, presentAt = 0.0, planned = 0.0;
	std::shared_ptr<NWPresentChain> chain;
	bool pending = false, countDisplayed = true;
	uint64_t generation = 0;
	double waitMs = 0.0, waitMaxMs = 0.0;
	int waits = 0;

	void Present() {
		pending = false;
		CAMetalLayer *l = layer;
		id<MTLTexture> image = target;
		if (!l || !image || !queue)
			return;
		const double start = CACurrentMediaTime();
		id<CAMetalDrawable> drawable = [l nextDrawable];
		const double ms = (CACurrentMediaTime() - start) * 1000.0;
		waitMs += ms;
		waitMaxMs = std::max(waitMaxMs, ms);
		waits++;
		if (!drawable)
			return;
		id<MTLTexture> out = drawable.texture;
		if (out.width != image.width || out.height != image.height || out.pixelFormat != image.pixelFormat)
			return;
		id<MTLCommandBuffer> cb = [queue commandBuffer];
		cb.label = @"real frame";
		id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
		[blit copyFromTexture:image toTexture:out];
		[blit endEncoding];
		if (countDisplayed)
			NWFrameInterpolator::WatchDisplayed(drawable);
		if (presentAt > 0)
			NWFrameInterpolator::PresentAt(cb, drawable, presentAt, chain, planned);
		else
#if TARGET_OS_SIMULATOR
			[cb presentDrawable:drawable atTime:scheduledAt + minimum];
#else
			[cb presentDrawable:drawable afterMinimumDuration:minimum];
#endif
		[cb commit];
	}
};

struct NWDeferredPresent::State {
	std::shared_ptr<NWDeferredPresentShared> shared = std::make_shared<NWDeferredPresentShared>();
	dispatch_queue_t presenter = dispatch_queue_create("nw.framegen.real", dispatch_queue_attr_make_with_qos_class(
		DISPATCH_QUEUE_SERIAL, QOS_CLASS_USER_INTERACTIVE, 0));
};

NWDeferredPresent::NWDeferredPresent() : state_(new State()) {}

NWDeferredPresent::~NWDeferredPresent() {
	Cancel();
	delete state_;
}

id<MTLTexture> NWDeferredPresent::Target(id<MTLDevice> device, CAMetalLayer *layer) {
	NWDeferredPresentShared &s = *state_->shared;
	std::lock_guard<std::mutex> guard(s.lock);
	const CGSize size = layer.drawableSize;
	const NSUInteger width = (NSUInteger)size.width, height = (NSUInteger)size.height;
	if (!device || width == 0 || height == 0)
		return nil;
	if (!s.target || s.target.width != width || s.target.height != height || s.target.pixelFormat != layer.pixelFormat) {
		MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:layer.pixelFormat
			width:width height:height mipmapped:NO];
		desc.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
		desc.storageMode = MTLStorageModePrivate;
		s.target = [device newTextureWithDescriptor:desc];
		s.target.label = @"real frame";
	}
	return s.target;
}

void NWDeferredPresent::Schedule(id<MTLCommandQueue> queue, CAMetalLayer *layer, double delay, double minimum) {
	std::shared_ptr<NWDeferredPresentShared> shared = state_->shared;
	uint64_t generation;
	{
		std::lock_guard<std::mutex> guard(shared->lock);
		shared->queue = queue;
		shared->layer = layer;
		shared->minimum = minimum;
		shared->presentAt = shared->planned = 0;
		shared->chain.reset();
		shared->scheduledAt = CACurrentMediaTime();
		shared->pending = true;
		generation = ++shared->generation;
	}
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(std::max(0.0, delay) * 1e9)), state_->presenter, ^{
		std::lock_guard<std::mutex> guard(shared->lock);
		if (shared->pending && shared->generation == generation)
			shared->Present();
	});
}

void NWDeferredPresent::ScheduleAt(id<MTLCommandQueue> queue, CAMetalLayer *layer, double delay, double at,
	const std::shared_ptr<NWPresentChain> &chain, double planned) {
	std::shared_ptr<NWDeferredPresentShared> shared = state_->shared;
	uint64_t generation;
	{
		std::lock_guard<std::mutex> guard(shared->lock);
		shared->queue = queue;
		shared->layer = layer;
		shared->minimum = 0;
		shared->presentAt = at;
		shared->planned = planned;
		shared->chain = chain;
		shared->scheduledAt = CACurrentMediaTime();
		shared->pending = true;
		generation = ++shared->generation;
	}
	dispatch_after(dispatch_time(DISPATCH_TIME_NOW, (int64_t)(std::max(0.0, delay) * 1e9)), state_->presenter, ^{
		std::lock_guard<std::mutex> guard(shared->lock);
		if (shared->pending && shared->generation == generation)
			shared->Present();
	});
}

void NWDeferredPresent::Flush() {
	NWDeferredPresentShared &s = *state_->shared;
	std::lock_guard<std::mutex> guard(s.lock);
	if (s.pending)
		s.Present();
}

void NWDeferredPresent::Cancel() {
	NWDeferredPresentShared &s = *state_->shared;
	std::lock_guard<std::mutex> guard(s.lock);
	s.pending = false;
	s.generation++;
	s.layer = nil;
}

void NWDeferredPresent::SetCountDisplayed(bool count) {
	NWDeferredPresentShared &s = *state_->shared;
	std::lock_guard<std::mutex> guard(s.lock);
	s.countDisplayed = count;
}

double NWDeferredPresent::TakeWaitMs(int *count, double *maxMs) {
	NWDeferredPresentShared &s = *state_->shared;
	std::lock_guard<std::mutex> guard(s.lock);
	const double total = s.waitMs;
	if (count)
		*count = s.waits;
	if (maxMs)
		*maxMs = s.waitMaxMs;
	s.waitMs = s.waitMaxMs = 0.0;
	s.waits = 0;
	return total;
}
