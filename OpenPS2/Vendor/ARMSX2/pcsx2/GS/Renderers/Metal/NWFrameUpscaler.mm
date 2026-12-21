// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "NWFrameUpscaler.h"

#include <TargetConditionals.h>
#include <dlfcn.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

#if __has_include(<MetalFX/MetalFX.h>) && !TARGET_OS_SIMULATOR
#define NW_UPSCALE_METALFX 1
#import <MetalFX/MetalFX.h>
#else
#define NW_UPSCALE_METALFX 0
#endif

#if !__has_feature(objc_arc)
#error "NWFrameUpscaler.mm must be compiled with -fobjc-arc"
#endif

namespace {

const char *const kKernels = R"MSL(
#include <metal_stdlib>
using namespace metal;

struct NWUpUniform {
	float2 in_size;
	float2 out_size;
	float2 scale;
	float sharpness;
	float text_sharpness;
	uint mask_cols, mask_rows, mask_tile, mask_used;
	float2 detail;
};

static inline float nwup_luma(float3 c) { return dot(c, float3(0.25, 0.5, 0.25)); }

static inline float nwup_kernel(float d2) {
	if (d2 >= 4.0)
		return 0.0;
	const float w = 1.0 - 0.25 * d2;
	return (1.0 - d2) * w * w * (1.0 + d2 * (-0.50898 + 0.079254 * d2));
}

kernel void nwup_edge(texture2d<float, access::read> src [[texture(0)]],
                      texture2d<float, access::write> dst [[texture(1)]],
                      constant NWUpUniform &u [[buffer(0)]],
                      uint2 gid [[thread_position_in_grid]])
{
	if (gid.x >= uint(u.out_size.x) || gid.y >= uint(u.out_size.y))
		return;
	const float2 p = (float2(gid) + 0.5) * u.scale - 0.5;
	const float2 f = floor(p);
	const float2 t = p - f;
	const int2 base = int2(f) - 1;
	const int2 hi = int2(u.in_size) - 1;
	float4 c[4][4];
	float l[4][4];
	for (int y = 0; y < 4; y++)
		for (int x = 0; x < 4; x++) {
			const int2 q = clamp(base + int2(x, y), int2(0), hi);
			c[y][x] = src.read(uint2(q));
			l[y][x] = nwup_luma(c[y][x].rgb);
		}

	float jxx = 0.0, jxy = 0.0, jyy = 0.0;
	const float w4[2][2] = {{(1.0 - t.x) * (1.0 - t.y), t.x * (1.0 - t.y)}, {(1.0 - t.x) * t.y, t.x * t.y}};
	for (int j = 0; j < 2; j++)
		for (int i = 0; i < 2; i++) {
			const int x = i + 1, y = j + 1;
			const float gx = 0.5 * (l[y][x + 1] - l[y][x - 1]);
			const float gy = 0.5 * (l[y + 1][x] - l[y - 1][x]);
			jxx += w4[j][i] * gx * gx;
			jxy += w4[j][i] * gx * gy;
			jyy += w4[j][i] * gy * gy;
		}
	const float trace = jxx + jyy;
	const float spread = sqrt((jxx - jyy) * (jxx - jyy) + 4.0 * jxy * jxy);
	const float coherence = trace > 1e-7 ? spread / trace : 0.0;
	float2 across = float2(jxx - jyy + spread, 2.0 * jxy);
	const float len2 = dot(across, across);
	across = len2 > 1e-12 ? across * rsqrt(len2) : (jyy > jxx ? float2(0.0, 1.0) : float2(1.0, 0.0));
	const float2 along = float2(-across.y, across.x);
	const float strength = saturate(sqrt(trace) * 12.0);
	const float stretch = coherence * coherence * strength;
	const float sAcross = 1.0 + 0.2 * stretch;
	const float sAlong = 1.0 / (1.0 + 1.2 * stretch);

	float4 sum = 0.0;
	float wsum = 0.0;
	for (int y = 0; y < 4; y++)
		for (int x = 0; x < 4; x++) {
			const float2 d = float2(x - 1, y - 1) - t;
			const float a = dot(d, across) * sAcross;
			const float b = dot(d, along) * sAlong;
			const float w = nwup_kernel(a * a + b * b);
			sum += w * c[y][x];
			wsum += w;
		}
	float4 r = sum / max(wsum, 1e-4);
	if (u.detail.x > 0.0) {
		float gx[4], gy[4];
		for (int i = 0; i < 4; i++) {
			const float2 d = float2(i - 1) - t;
			gx[i] = exp(-d.x * d.x * u.detail.y);
			gy[i] = exp(-d.y * d.y * u.detail.y);
		}
		float4 soft = 0.0;
		float ssum = 0.0;
		for (int y = 0; y < 4; y++)
			for (int x = 0; x < 4; x++) {
				const float w = gy[y] * gx[x];
				soft += w * c[y][x];
				ssum += w;
			}
		r += u.detail.x * (r - soft / ssum);
	}
	const float4 lo = min(min(c[1][1], c[1][2]), min(c[2][1], c[2][2]));
	const float4 up = max(max(c[1][1], c[1][2]), max(c[2][1], c[2][2]));
	dst.write(clamp(r, lo, up), gid);
}

kernel void nwup_reduce(texture2d<float, access::read> src [[texture(0)]],
                        texture2d<float, access::write> dst [[texture(1)]],
                        constant NWUpUniform &u [[buffer(0)]],
                        uint2 gid [[thread_position_in_grid]])
{
	if (gid.x >= uint(u.out_size.x) || gid.y >= uint(u.out_size.y))
		return;
	const float2 a = float2(gid) * u.scale;
	const float2 b = a + u.scale;
	const int2 hi = int2(u.in_size) - 1;
	const int2 first = int2(floor(a));
	const int2 last = int2(ceil(b)) - 1;
	float4 sum = 0.0;
	float wsum = 0.0;
	for (int y = first.y; y <= last.y; y++) {
		const float wy = min(b.y, float(y + 1)) - max(a.y, float(y));
		for (int x = first.x; x <= last.x; x++) {
			const float w = wy * (min(b.x, float(x + 1)) - max(a.x, float(x)));
			sum += w * src.read(uint2(clamp(int2(x, y), int2(0), hi)));
			wsum += w;
		}
	}
	dst.write(sum / max(wsum, 1e-6), gid);
}

static inline float4 nwup_detail(texture2d<float, access::read> src, constant NWUpUniform &u,
                                 device const uchar *mask, uint2 gid)
{
	const int2 g = int2(gid);
	const int2 hi = int2(u.out_size) - 1;
	const float4 c = src.read(gid);
	const float3 n = src.read(uint2(clamp(g + int2(0, -1), int2(0), hi))).rgb;
	const float3 s = src.read(uint2(clamp(g + int2(0, 1), int2(0), hi))).rgb;
	const float3 e = src.read(uint2(clamp(g + int2(1, 0), int2(0), hi))).rgb;
	const float3 w = src.read(uint2(clamp(g + int2(-1, 0), int2(0), hi))).rgb;
	const float3 lo = min(c.rgb, min(min(n, s), min(e, w)));
	const float3 up = max(c.rgb, max(max(n, s), max(e, w)));
	float amount = u.sharpness;
	if (u.mask_used != 0) {
		const uint tx = min(gid.x / u.mask_tile, u.mask_cols - 1);
		const uint ty = min(gid.y / u.mask_tile, u.mask_rows - 1);
		if (mask[ty * u.mask_cols + tx] != 0)
			amount *= u.text_sharpness;
	}
	const float range = nwup_luma(up) - nwup_luma(lo);
	const float gain = amount * mix(1.0, 0.3, saturate(range * 2.5));
	const float3 detail = c.rgb - 0.25 * (n + s + e + w);
	return float4(clamp(c.rgb + gain * detail, lo, up), c.a);
}

kernel void nwup_sharpen(texture2d<float, access::read> src [[texture(0)]],
                         texture2d<float, access::write> dst [[texture(1)]],
                         constant NWUpUniform &u [[buffer(0)]],
                         device const uchar *mask [[buffer(1)]],
                         uint2 gid [[thread_position_in_grid]])
{
	if (gid.x < uint(u.out_size.x) && gid.y < uint(u.out_size.y))
		dst.write(nwup_detail(src, u, mask, gid), gid);
}

vertex float4 nwup_screen(uint index [[vertex_id]]) {
	return float4(float(index & 1u) * 2.0 - 1.0, float(index >> 1u) * 2.0 - 1.0, 0.0, 1.0);
}
fragment float4 nwup_output(float4 point [[position]], texture2d<float, access::read> src [[texture(0)]],
                            constant NWUpUniform &u [[buffer(0)]], device const uchar *mask [[buffer(1)]]) {
	return nwup_detail(src, u, mask, uint2(point.xy));
}
)MSL";

struct UpUniform {
	float in_w, in_h, out_w, out_h, scale_x, scale_y;
	float sharpness, text_sharpness;
	uint32_t mask_cols, mask_rows, mask_tile, mask_used;
	float detail_amount, detail_spread;
};

constexpr int kRing = 3;
constexpr int kMaskTile = 16;
constexpr int kMaxRegions = 64;
constexpr int kRetireCalls = 8;
constexpr float kTextSharpness = 0.35f;
constexpr float kPlainDetail = 2.0f;
constexpr float kPlainSpread = 0.5f;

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

using BoolIMP = BOOL (*)(id, SEL);
using FloatIMP = float (*)(id, SEL);
struct Control {
	Class cls = nil;
	SEL activeSel = nullptr, sharpSel = nullptr;
	BoolIMP active = nullptr;
	FloatIMP sharp = nullptr;
	Control() {
		cls = NSClassFromString(@"NWEmujiUpscale");
		activeSel = NSSelectorFromString(@"active");
		sharpSel = NSSelectorFromString(@"sharpness");
		if (cls && [cls respondsToSelector:activeSel])
			active = (BoolIMP)[cls methodForSelector:activeSel];
		if (cls && [cls respondsToSelector:sharpSel])
			sharp = (FloatIMP)[cls methodForSelector:sharpSel];
	}
};
const Control &AppControl() {
	static const Control control;
	return control;
}

MTLPixelFormat PlainFormat(MTLPixelFormat format) {
	switch (format) {
	case MTLPixelFormatBGRA8Unorm_sRGB: return MTLPixelFormatBGRA8Unorm;
	case MTLPixelFormatRGBA8Unorm_sRGB: return MTLPixelFormatRGBA8Unorm;
	default: return format;
	}
}

[[maybe_unused]] bool PathForcedToEdge() {
	const char *path = getenv("NW_UPSCALE_PATH");
	return path && std::strcmp(path, "edge") == 0;
}

}

struct NWFrameUpscaler::Impl {
	std::atomic<int> state{0};
	id<MTLComputePipelineState> edge, sharpen, reduce;
	id<MTLRenderPipelineState> screen[2];
	id<MTLLibrary> library;
#if defined(NW_NATIVE_METAL_CHECK) && defined(NW_METAL_PRESENT)
	std::vector<uint8_t> spatialTiles;
#endif
	id<MTLDevice> device;
	bool metalfxSupported = false;

	MTLPixelFormat format = MTLPixelFormatInvalid;
	NSUInteger inW = 0, inH = 0, outW = 0, outH = 0;
	id<MTLTexture> input, inputView;
	id<MTLTexture> mid, midView;
	id<MTLTexture> ring[kRing], ringView[kRing];
	int ringIndex = 0;
#if NW_UPSCALE_METALFX
	id<MTLFXSpatialScaler> scaler;
#endif
	bool useMetalFX = false;
	bool plain = false;
	const char *path = "none";

	std::vector<std::pair<int, id>> retired;
	id<MTLBuffer> mask[kRing];
	int maskIndex = 0, maskCols = 0, maskRows = 0;
	std::vector<uint8_t> tiles;
	std::vector<Region> hints;
	bool layerMapped = false;
	Region layer = {0, 0, 1, 1};

	double statsStart = 0.0;
	int statsCalls = 0;

	void Retire(id object) {
		if (object)
			retired.emplace_back(kRetireCalls, object);
	}
	void Age() {
		for (auto &r : retired)
			r.first--;
		retired.erase(std::remove_if(retired.begin(), retired.end(), [](const auto &r) { return r.first <= 0; }), retired.end());
	}
	id<MTLTexture> Make(NSUInteger w, NSUInteger h, MTLTextureUsage usage) {
		MTLTextureDescriptor *desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:format width:w height:h mipmapped:NO];
		desc.usage = usage | (PlainFormat(format) != format ? MTLTextureUsagePixelFormatView : 0);
		desc.storageMode = MTLStorageModePrivate;
		return [device newTextureWithDescriptor:desc];
	}
	id<MTLTexture> View(id<MTLTexture> t) {
		const MTLPixelFormat plain = PlainFormat(format);
		return plain == format ? t : [t newTextureViewWithPixelFormat:plain];
	}
	bool Allocate(MTLPixelFormat pixelFormat, NSUInteger iw, NSUInteger ih, NSUInteger ow, NSUInteger oh);
	bool AllocatePlain(MTLPixelFormat pixelFormat, NSUInteger iw, NSUInteger ih, NSUInteger ow, NSUInteger oh);
	bool AllocateRing();
	bool Enlarge(id<MTLCommandBuffer> cb, id<MTLTexture> source, MTLOrigin origin, MTLSize size, NSUInteger width, NSUInteger height, UpUniform *u);
	id<MTLTexture> Direct(id<MTLTexture> source, MTLOrigin origin, MTLSize size);
	void Count(MTLSize size, const UpUniform &u);
	bool BuildMask();
	bool FillMask(std::vector<uint8_t> &cells, NSUInteger w, NSUInteger h);
};

NWFrameUpscaler::NWFrameUpscaler() : impl_(new Impl()) {}

NWFrameUpscaler::~NWFrameUpscaler() {
	while (impl_->state.load() == 1)
		[NSThread sleepForTimeInterval:0.005];
	delete impl_;
}

bool NWFrameUpscaler::Requested() {
	const Control &c = AppControl();
	return c.active && c.active(c.cls, c.activeSel);
}

float NWFrameUpscaler::RequestedSharpness() {
	const Control &c = AppControl();
	return c.sharp ? std::clamp(c.sharp(c.cls, c.sharpSel), 0.0f, 1.0f) : 0.5f;
}

bool NWFrameUpscaler::Ready(id<MTLDevice> device) {
	Impl *d = impl_;
	int expected = 0;
	if (device && d->state.compare_exchange_strong(expected, 1)) {
		d->device = device;
		dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
			MTLCompileOptions *options = [MTLCompileOptions new];
			options.languageVersion = MTLLanguageVersion2_4;
			NSError *error = nil;
			id<MTLLibrary> library = [device newLibraryWithSource:@(kKernels) options:options error:&error];
			if (!library)
				NSLog(@"Emuji-Upscale: kernels unavailable: %@", error);
			auto make = [&](NSString *name) -> id<MTLComputePipelineState> {
				id<MTLFunction> fn = [library newFunctionWithName:name];
				return fn ? [device newComputePipelineStateWithFunction:fn error:nil] : nil;
			};
			d->edge = library ? make(@"nwup_edge") : nil;
			d->sharpen = library ? make(@"nwup_sharpen") : nil;
			d->reduce = library ? make(@"nwup_reduce") : nil;
			d->library = library;
			for (int i = 0; library && i < 2; i++) {
				MTLRenderPipelineDescriptor *desc = [MTLRenderPipelineDescriptor new];
				desc.vertexFunction = [library newFunctionWithName:@"nwup_screen"];
				desc.fragmentFunction = [library newFunctionWithName:@"nwup_output"];
				desc.colorAttachments[0].pixelFormat = i ? MTLPixelFormatRGBA8Unorm : MTLPixelFormatBGRA8Unorm;
				d->screen[i] = [device newRenderPipelineStateWithDescriptor:desc error:nil];
			}
#if NW_UPSCALE_METALFX
			if (@available(iOS 16.0, macOS 13.0, *)) {
				dlopen("/System/Library/Frameworks/MetalFX.framework/MetalFX", RTLD_LAZY);
				Class descriptor = NSClassFromString(@"MTLFXSpatialScalerDescriptor");
				d->metalfxSupported = descriptor && !PathForcedToEdge() &&
					[descriptor respondsToSelector:@selector(supportsDevice:)] && [descriptor supportsDevice:device];
			}
#endif
			for (int i = 0; i < kRing; i++)
				d->mask[i] = [device newBufferWithLength:4096 options:MTLResourceStorageModeShared | MTLResourceCPUCacheModeWriteCombined];
			d->state.store(d->edge && d->sharpen ? 2 : 3);
		});
	}
	return d->state.load() == 2;
}

bool NWFrameUpscaler::Impl::Allocate(MTLPixelFormat pixelFormat, NSUInteger iw, NSUInteger ih, NSUInteger ow, NSUInteger oh) {
	const bool sameFormat = pixelFormat == format;
	if (!sameFormat || iw != inW || ih != inH) {
		Retire(input);
		Retire(inputView);
		format = pixelFormat;
		inW = iw;
		inH = ih;
		input = inputView = nil;
	}
	if (!sameFormat || ow != outW || oh != outH || !mid) {
		outW = ow;
		outH = oh;
		for (int i = 0; i < kRing; i++) {
			Retire(ring[i]);
			Retire(ringView[i]);
			ring[i] = ringView[i] = nil;
		}
		maskCols = (int)((ow + kMaskTile - 1) / kMaskTile);
		maskRows = (int)((oh + kMaskTile - 1) / kMaskTile);
		tiles.assign((size_t)maskCols * maskRows, 0);
		if ((size_t)mask[0].length < tiles.size())
			for (int i = 0; i < kRing; i++) {
				Retire(mask[i]);
				mask[i] = [device newBufferWithLength:tiles.size() options:MTLResourceStorageModeShared | MTLResourceCPUCacheModeWriteCombined];
			}
		Retire(mid);
		Retire(midView);
		mid = nil;
	}
	useMetalFX = false;
#if NW_UPSCALE_METALFX
	if (@available(iOS 16.0, macOS 13.0, *)) {
		if (metalfxSupported) {
			const bool rebuild = !scaler || scaler.inputWidth != iw || scaler.inputHeight != ih || scaler.outputWidth != ow ||
				scaler.outputHeight != oh || scaler.colorTextureFormat != pixelFormat;
			if (rebuild) {
				Retire(scaler);
				scaler = nil;
				MTLFXSpatialScalerDescriptor *desc = [[NSClassFromString(@"MTLFXSpatialScalerDescriptor") alloc] init];
				desc.inputWidth = iw;
				desc.inputHeight = ih;
				desc.outputWidth = ow;
				desc.outputHeight = oh;
				desc.colorTextureFormat = pixelFormat;
				desc.outputTextureFormat = pixelFormat;
				desc.colorProcessingMode = MTLFXSpatialScalerColorProcessingModePerceptual;
				scaler = [desc newSpatialScalerWithDevice:device];
				Retire(mid);
				Retire(midView);
				mid = nil;
				if (!scaler)
					NSLog(@"Emuji-Upscale: no spatial scaler for %lux%lu -> %lux%lu", (unsigned long)iw, (unsigned long)ih,
						(unsigned long)ow, (unsigned long)oh);
			}
			if (scaler) {
				if (!mid) {
					mid = Make(ow, oh, scaler.outputTextureUsage | MTLTextureUsageShaderRead);
					midView = mid ? View(mid) : nil;
				}
				useMetalFX = mid != nil;
			}
		}
	}
#endif
	if (!useMetalFX && !mid) {
		mid = Make(ow, oh, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
		midView = mid ? View(mid) : nil;
	}
	return mid && midView;
}

bool NWFrameUpscaler::Impl::AllocatePlain(MTLPixelFormat pixelFormat, NSUInteger iw, NSUInteger ih, NSUInteger ow, NSUInteger oh) {
	if (pixelFormat != format || iw != inW || ih != inH) {
		Retire(input);
		Retire(inputView);
		input = inputView = nil;
	}
	if (pixelFormat != format || ow != outW || oh != outH)
		for (int i = 0; i < kRing; i++) {
			Retire(ring[i]);
			Retire(ringView[i]);
			ring[i] = ringView[i] = nil;
		}
	format = pixelFormat;
	inW = iw;
	inH = ih;
	outW = ow;
	outH = oh;
	useMetalFX = false;
	return AllocateRing();
}

bool NWFrameUpscaler::Impl::AllocateRing() {
	for (int i = 0; i < kRing; i++) {
		if (!ring[i])
			ring[i] = Make(outW, outH, MTLTextureUsageShaderRead | MTLTextureUsageShaderWrite);
		if (ring[i] && !ringView[i])
			ringView[i] = View(ring[i]);
		if (!ringView[i])
			return false;
	}
	return true;
}

id<MTLTexture> NWFrameUpscaler::Impl::Direct(id<MTLTexture> source, MTLOrigin origin, MTLSize size) {
	MTLTextureUsage needed = MTLTextureUsageShaderRead;
#if NW_UPSCALE_METALFX
	if (@available(iOS 16.0, macOS 13.0, *))
		if (useMetalFX)
			needed |= scaler.colorTextureUsage;
#endif
	const bool whole = origin.x == 0 && origin.y == 0 && source.width == size.width && source.height == size.height;
	if (!whole || source.textureType != MTLTextureType2D || source.mipmapLevelCount != 1 || source.sampleCount != 1 ||
		source.framebufferOnly || source.parentTexture || source.storageMode != MTLStorageModePrivate ||
		PlainFormat(source.pixelFormat) != source.pixelFormat || (source.usage & needed) != needed)
		return nil;
	return source;
}

void NWFrameUpscaler::Impl::Count(MTLSize size, const UpUniform &u) {
	const double now = CFAbsoluteTimeGetCurrent();
	if (statsStart == 0.0)
		statsStart = now;
	statsCalls++;
	if (now - statsStart < 5.0)
		return;
	fprintf(stdout, "NWUPSCALE path=%s in=%lux%lu out=%lux%lu calls_per_s=%.1f text=%u\n", path, (unsigned long)size.width,
		(unsigned long)size.height, (unsigned long)outW, (unsigned long)outH, statsCalls / (now - statsStart), u.mask_used);
	fflush(stdout);
	statsStart = now;
	statsCalls = 0;
}

static void Mark(std::vector<uint8_t> &tiles, NSUInteger outW, NSUInteger outH, const Region &r) {
	const int maskCols = int((outW + kMaskTile - 1) / kMaskTile);
	const int maskRows = int((outH + kMaskTile - 1) / kMaskTile);
	const int x0 = std::max(0, (int)std::floor(r.x * outW / kMaskTile));
	const int y0 = std::max(0, (int)std::floor(r.y * outH / kMaskTile));
	const int x1 = std::min(maskCols - 1, (int)std::ceil((r.x + r.w) * outW / kMaskTile));
	const int y1 = std::min(maskRows - 1, (int)std::ceil((r.y + r.h) * outH / kMaskTile));
	for (int y = y0; y <= y1; y++)
		if (x1 >= x0)
			std::memset(&tiles[(size_t)y * maskCols + x0], 1, (size_t)(x1 - x0 + 1));
}

bool NWFrameUpscaler::Impl::FillMask(std::vector<uint8_t> &cells, NSUInteger w, NSUInteger h) {
	Region found[kMaxRegions], crop = {0, 0, 1, 1};
	const int n = AppProtection().Read(found, kMaxRegions, &crop);
	if (n == 0 && hints.empty())
		return false;
	cells.assign(((w + kMaskTile - 1) / kMaskTile) * ((h + kMaskTile - 1) / kMaskTile), 0);
	bool any = false;
	auto add = [&](Region r) {
		if (!(r.w > 0 && r.h > 0) || r.x >= 1 || r.y >= 1 || r.x + r.w <= 0 || r.y + r.h <= 0)
			return;
		Mark(cells, w, h, r);
		any = true;
	};
	for (const Region &r : hints)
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
	return any;
}

bool NWFrameUpscaler::Impl::BuildMask() {
	if (!FillMask(tiles, outW, outH))
		return false;
	maskIndex = (maskIndex + 1) % kRing;
	std::memcpy(mask[maskIndex].contents, tiles.data(), tiles.size());
	return true;
}

void NWFrameUpscaler::SetProtectedRegions(const float *xywh, int count) {
	Impl &d = *impl_;
	d.hints.clear();
	for (int i = 0; i < count && i < kMaxRegions; i++)
		d.hints.push_back({xywh[i * 4], xywh[i * 4 + 1], xywh[i * 4 + 2], xywh[i * 4 + 3]});
}

void NWFrameUpscaler::SetPlainEnlargement(bool plain) {
	Impl &d = *impl_;
	if (d.plain != plain)
		Reset();
	d.plain = plain;
}

void NWFrameUpscaler::SetLayerRegion(float x, float y, float width, float height) {
	Impl &d = *impl_;
	d.layerMapped = true;
	d.layer = {x, y, width, height};
}

#if defined(NW_NATIVE_METAL_CHECK) && defined(NW_METAL_PRESENT)
NWMetal::Submission NWFrameUpscaler::PrepareSpatial(id<MTLCommandQueue> queue, id<MTLTexture> source,
	id<MTLTexture> output, NWMetal::Timeline sync, NSURL *testURL) {
	Impl &d = *impl_;
	if (d.state.load() != 2 || !d.metalfxSupported || !source || !output ||
		d.device != queue.device || output.width > 16384 || output.height > 16384)
		return {};
	const bool masked = d.FillMask(d.spatialTiles, output.width, output.height);
	const NWMetal::Spatial config{d.library, RequestedSharpness(), kTextSharpness, kMaskTile,
		masked ? d.spatialTiles.data() : nullptr, masked ? d.spatialTiles.size() : 0};
	return NWMetal::prepareSpatial(queue, source, output, sync, config, testURL);
}
#endif

static void Dispatch2D(id<MTLComputeCommandEncoder> enc, id<MTLComputePipelineState> p, NSUInteger w, NSUInteger h) {
	[enc setComputePipelineState:p];
	[enc dispatchThreads:MTLSizeMake(w, h, 1) threadsPerThreadgroup:MTLSizeMake(8, 8, 1)];
}

bool NWFrameUpscaler::Impl::Enlarge(id<MTLCommandBuffer> cb, id<MTLTexture> source, MTLOrigin origin, MTLSize size,
	NSUInteger width, NSUInteger height, UpUniform *u) {
	path = "none";
	if (!cb || !source || state.load() != 2 || size.width == 0 || size.height == 0)
		return false;
	const bool reducing = plain && width < size.width && height < size.height;
	if ((!reducing && (width <= size.width || height <= size.height)) || (reducing && !reduce) || width > 16384 ||
		height > 16384)
		return false;
	Age();
	if (plain ? !AllocatePlain(source.pixelFormat, size.width, size.height, width, height)
			  : !Allocate(source.pixelFormat, size.width, size.height, width, height))
		return false;

	id<MTLTexture> from = Direct(source, origin, size), fromView = from;
	if (!from) {
		if (!input) {
			MTLTextureUsage usage = MTLTextureUsageShaderRead;
#if NW_UPSCALE_METALFX
			if (@available(iOS 16.0, macOS 13.0, *))
				if (useMetalFX)
					usage |= scaler.colorTextureUsage;
#endif
			input = Make(size.width, size.height, usage);
			inputView = input ? View(input) : nil;
		}
		if (!inputView)
			return false;
		id<MTLBlitCommandEncoder> blit = [cb blitCommandEncoder];
		blit.label = @"Emuji-Upscale: input";
		[blit copyFromTexture:source sourceSlice:0 sourceLevel:0 sourceOrigin:origin sourceSize:MTLSizeMake(size.width, size.height, 1)
			toTexture:input destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
		[blit endEncoding];
		from = input;
		fromView = inputView;
	}

	*u = {(float)size.width, (float)size.height, (float)width, (float)height, (float)size.width / (float)width,
		(float)size.height / (float)height, RequestedSharpness(), kTextSharpness, (uint32_t)maskCols, (uint32_t)maskRows,
		(uint32_t)kMaskTile, 0, plain && !reducing ? kPlainDetail * RequestedSharpness() : 0.0f, kPlainSpread};
	u->mask_used = !plain && BuildMask() ? 1 : 0;

#if NW_UPSCALE_METALFX
	if (@available(iOS 16.0, macOS 13.0, *)) {
		if (useMetalFX) {
			scaler.colorTexture = from;
			scaler.outputTexture = mid;
			scaler.inputContentWidth = size.width;
			scaler.inputContentHeight = size.height;
			[scaler encodeToCommandBuffer:cb];
			scaler.colorTexture = nil;
			path = "metalfx";
			return true;
		}
	}
#endif
	if (plain)
		ringIndex = (ringIndex + 1) % kRing;
	id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
	enc.label = @"Emuji-Upscale: enlarge";
	[enc setTexture:fromView atIndex:0];
	[enc setTexture:plain ? ringView[ringIndex] : midView atIndex:1];
	[enc setBytes:u length:sizeof(*u) atIndex:0];
	Dispatch2D(enc, reducing ? reduce : edge, width, height);
	[enc endEncoding];
	path = reducing ? "reduce" : "edge";
	return true;
}

id<MTLTexture> NWFrameUpscaler::Upscale(id<MTLCommandBuffer> cb, id<MTLTexture> source, MTLOrigin origin, MTLSize size,
	NSUInteger width, NSUInteger height) {
	Impl &d = *impl_;
	UpUniform u;
	if (!d.Enlarge(cb, source, origin, size, width, height, &u))
		return nil;
	if (d.plain) {
		d.Count(size, u);
		return d.ring[d.ringIndex];
	}
	if (!d.AllocateRing())
		return nil;
	d.ringIndex = (d.ringIndex + 1) % kRing;
	id<MTLComputeCommandEncoder> enc = [cb computeCommandEncoder];
	enc.label = @"Emuji-Upscale: sharpen";
	[enc setTexture:d.midView atIndex:0];
	[enc setTexture:d.ringView[d.ringIndex] atIndex:1];
	[enc setBytes:&u length:sizeof(u) atIndex:0];
	[enc setBuffer:d.mask[d.maskIndex] offset:0 atIndex:1];
	Dispatch2D(enc, d.sharpen, width, height);
	[enc endEncoding];
	d.Count(size, u);
	return d.ring[d.ringIndex];
}

bool NWFrameUpscaler::UpscaleInto(id<MTLCommandBuffer> cb, id<MTLTexture> source, MTLOrigin origin, MTLSize size,
	id<MTLTexture> target) {
	Impl &d = *impl_;
	if (!source || !target || target.pixelFormat != source.pixelFormat || d.state.load() != 2 ||
		target.textureType != MTLTextureType2D || (target.usage && !(target.usage & MTLTextureUsageRenderTarget)))
		return false;
	id<MTLRenderPipelineState> pipeline = target.pixelFormat == MTLPixelFormatBGRA8Unorm ? d.screen[0] :
		target.pixelFormat == MTLPixelFormatRGBA8Unorm ? d.screen[1] : nil;
	UpUniform u;
	if (!pipeline || d.plain || !d.Enlarge(cb, source, origin, size, target.width, target.height, &u))
		return false;
	MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor new];
	pass.colorAttachments[0].texture = target;
	pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
	pass.colorAttachments[0].storeAction = MTLStoreActionStore;
	id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass];
	enc.label = @"Emuji-Upscale: sharpen";
	[enc setRenderPipelineState:pipeline];
	[enc setFragmentTexture:d.mid atIndex:0];
	[enc setFragmentBytes:&u length:sizeof(u) atIndex:0];
	[enc setFragmentBuffer:d.mask[d.maskIndex] offset:0 atIndex:1];
	[enc drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
	[enc endEncoding];
	d.Count(size, u);
	return true;
}

const char *NWFrameUpscaler::Path() const {
	return impl_->path;
}

void NWFrameUpscaler::Reset() {
	Impl &d = *impl_;
	for (int i = 0; i < kRing; i++) {
		d.Retire(d.ring[i]);
		d.Retire(d.ringView[i]);
		d.ring[i] = d.ringView[i] = nil;
	}
	d.Retire(d.input);
	d.Retire(d.inputView);
	d.Retire(d.mid);
	d.Retire(d.midView);
	d.input = d.inputView = d.mid = d.midView = nil;
#if NW_UPSCALE_METALFX
	if (@available(iOS 16.0, macOS 13.0, *)) {
		d.Retire(d.scaler);
		d.scaler = nil;
	}
#endif
	d.format = MTLPixelFormatInvalid;
	d.inW = d.inH = d.outW = d.outH = 0;
	d.hints.clear();
}
