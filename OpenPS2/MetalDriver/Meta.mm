// SPDX-License-Identifier: GPL-3.0-or-later
#include "nwvk.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>

namespace nwvk {
namespace {

constexpr char Source[] = "#include <metal_stdlib>\n"
#include "Meta.metal"
;

constexpr auto Color = VK_IMAGE_ASPECT_COLOR_BIT;
constexpr auto Depth = VK_IMAGE_ASPECT_DEPTH_BIT;
constexpr auto Stencil = VK_IMAGE_ASPECT_STENCIL_BIT;
constexpr auto Both = Depth | Stencil;

struct alignas(16) Region {
    float x{}, y{}, dx{}, dy{}, depth{};
    uint32_t mip{}, slice{}, layer{};
};
struct IndexInfo {
    uint64_t source, target;
    uint32_t count, width, restart, fan;
};
static_assert(sizeof(Region) == 32 && sizeof(IndexInfo) == 32);

enum class Numeric { Float, Signed, Unsigned, Depth, Stencil, Both, Invalid };

Numeric Classify(MTLPixelFormat pixel) {
    switch (pixel) {
    case MTLPixelFormatInvalid:
        return Numeric::Invalid;
    case MTLPixelFormatR8Uint: case MTLPixelFormatR16Uint: case MTLPixelFormatR32Uint:
    case MTLPixelFormatRG8Uint: case MTLPixelFormatRG16Uint: case MTLPixelFormatRG32Uint:
    case MTLPixelFormatRGBA8Uint: case MTLPixelFormatRGBA16Uint: case MTLPixelFormatRGBA32Uint:
    case MTLPixelFormatRGB10A2Uint:
        return Numeric::Unsigned;
    case MTLPixelFormatR8Sint: case MTLPixelFormatR16Sint: case MTLPixelFormatR32Sint:
    case MTLPixelFormatRG8Sint: case MTLPixelFormatRG16Sint: case MTLPixelFormatRG32Sint:
    case MTLPixelFormatRGBA8Sint: case MTLPixelFormatRGBA16Sint: case MTLPixelFormatRGBA32Sint:
        return Numeric::Signed;
    case MTLPixelFormatDepth16Unorm: case MTLPixelFormatDepth32Float:
        return Numeric::Depth;
    case MTLPixelFormatDepth32Float_Stencil8:
        return Numeric::Both;
    case MTLPixelFormatStencil8: case MTLPixelFormatX32_Stencil8:
        return Numeric::Stencil;
    default:
        return Numeric::Float;
    }
}

NSString* ColorSuffix(Numeric type) {
    if (type == Numeric::Float) return @"F";
    if (type == Numeric::Signed) return @"I";
    if (type == Numeric::Unsigned) return @"U";
    return nil;
}

bool Fits(NSUInteger available, NSUInteger start, NSUInteger size) {
    return start <= available && size <= available - start;
}

bool IntegralPixel(float value) {
    return value >= 0.f && value <= 65536.f && value == std::trunc(value);
}

using Render = id<MTLRenderPipelineState>;
using Compute = id<MTLComputePipelineState>;
using Texture = id<MTLTexture>;
using Encoder = id<MTLRenderCommandEncoder>;
using Key = std::tuple<std::array<MTLPixelFormat, MaxColors>, MTLPixelFormat, MTLPixelFormat,
                       uint32_t, bool, uint32_t, std::string>;

class Meta final : public MetaPipelines {
    id<MTLDevice> gpu;
    id<MTLLibrary> library;
    Compute fill, copy, indices;
    std::array<id<MTLDepthStencilState>, 4> states{};
    std::mutex lock;
    std::map<Key, Render> cache;

    Compute ComputeState(NSString* function) {
        auto fn = [library newFunctionWithName:function];
        if (!fn) return nil;
        NSError* error = nil;
        auto state = [gpu newComputePipelineStateWithFunction:fn error:&error];
        if (!state) Log("Meta compute %s: %s", function.UTF8String, error.localizedDescription.UTF8String);
        return state;
    }

    bool Supports(const Attachments& a, VkImageAspectFlags aspects, uint32_t color) {
        if (!a.samples || ![gpu supportsTextureSampleCount:a.samples]) return false;
        if (aspects == Color) {
            return color < MaxColors && ColorSuffix(Classify(a.colors[color])) != nil;
        }
        if (!aspects || (aspects & ~Both)) return false;
        if (aspects & Depth) {
            auto d = Classify(a.depth);
            if (d != Numeric::Depth && d != Numeric::Both) return false;
        }
        if (aspects & Stencil) {
            auto s = Classify(a.stencil);
            if (s != Numeric::Stencil && s != Numeric::Both) return false;
        }
        return true;
    }

    Render PipelineFor(const Attachments& a, uint32_t color, NSString* name) {
        Key key{a.colors, a.depth, a.stencil, a.samples, a.layered, color, name.UTF8String};
        std::scoped_lock guard{lock};
        if (auto match = cache.find(key); match != cache.end()) return match->second;
        auto descriptor = [MTLRenderPipelineDescriptor new];
        descriptor.vertexFunction = [library newFunctionWithName:a.layered ? @"nwMetaLayer" : @"nwMetaVertex"];
        NSError* error = nil;
        if (color < MaxColors && [name hasPrefix:@"nwClear"]) {
            auto constants = [MTLFunctionConstantValues new];
            auto index = static_cast<uint16_t>(color);
            [constants setConstantValue:&index type:MTLDataTypeUShort atIndex:0];
            descriptor.fragmentFunction = [library newFunctionWithName:name constantValues:constants error:&error];
        } else {
            descriptor.fragmentFunction = [library newFunctionWithName:name];
        }
        if (!descriptor.vertexFunction || !descriptor.fragmentFunction) {
            Log("Meta function %s unavailable", name.UTF8String);
            return nil;
        }
        descriptor.inputPrimitiveTopology = MTLPrimitiveTopologyClassTriangle;
        descriptor.rasterSampleCount = a.samples;
        descriptor.depthAttachmentPixelFormat = a.depth;
        descriptor.stencilAttachmentPixelFormat = a.stencil;
        for (uint32_t i = 0; i < MaxColors; ++i) {
            auto target = descriptor.colorAttachments[i];
            target.pixelFormat = a.colors[i];
            target.writeMask = i == color ? MTLColorWriteMaskAll : MTLColorWriteMaskNone;
        }
        auto state = [gpu newRenderPipelineStateWithDescriptor:descriptor error:&error];
        if (!state) {
            Log("Meta render %s: %s", name.UTF8String, error.localizedDescription.UTF8String);
            return nil;
        }
        cache.emplace(std::move(key), state);
        return state;
    }

    void Bind(Encoder enc, Render pipeline, VkImageAspectFlags aspects,
              MTLScissorRect area, uint32_t stencilReference, const Region& r, bool layered) {
        [enc setRenderPipelineState:pipeline];
        [enc setDepthStencilState:states[(aspects & Both) >> 1]];
        [enc setStencilReferenceValue:stencilReference];
        [enc setCullMode:MTLCullModeNone];
        [enc setTriangleFillMode:MTLTriangleFillModeFill];
        [enc setDepthBias:0 slopeScale:0 clamp:0];
        [enc setVisibilityResultMode:MTLVisibilityResultModeDisabled offset:0];
        [enc setViewport:MTLViewport{double(area.x), double(area.y), double(area.width), double(area.height), 0, 1}];
        [enc setScissorRect:area];
        if (layered) [enc setVertexBytes:&r length:sizeof(r) atIndex:0];
    }

    static void Dispatch(id<MTLComputeCommandEncoder> enc, Compute state, NSUInteger count) {
        auto width = std::min<NSUInteger>(256, state.maxTotalThreadsPerThreadgroup);
        [enc dispatchThreads:MTLSizeMake(count, 1, 1) threadsPerThreadgroup:MTLSizeMake(width, 1, 1)];
    }

public:
    explicit Meta(id<MTLDevice> device) : gpu(device) {}

    bool Init() {
        auto options = [MTLCompileOptions new];
        options.mathMode = MTLMathModeSafe;
        options.preserveInvariance = YES;
        options.languageVersion = MTLLanguageVersion3_2;
        NSError* error = nil;
        library = [gpu newLibraryWithSource:[NSString stringWithUTF8String:Source] options:options error:&error];
        if (!library) {
            Log("Meta library: %s", error.localizedDescription.UTF8String);
            return false;
        }
        fill = ComputeState(@"nwFill");
        copy = ComputeState(@"nwCopy");
        indices = ComputeState(@"nwIndices");
        if (!fill || !copy || !indices) return false;
        auto stencil = [MTLStencilDescriptor new];
        stencil.stencilCompareFunction = MTLCompareFunctionAlways;
        stencil.depthStencilPassOperation = MTLStencilOperationReplace;
        stencil.writeMask = 255;
        for (size_t i = 0; i < states.size(); ++i) {
            auto ds = [MTLDepthStencilDescriptor new];
            ds.depthCompareFunction = MTLCompareFunctionAlways;
            ds.depthWriteEnabled = (i & 1) != 0;
            if (i & 2) ds.frontFaceStencil = ds.backFaceStencil = stencil;
            states[i] = [gpu newDepthStencilStateWithDescriptor:ds];
            if (!states[i]) return false;
        }
        return true;
    }

    bool Fill(id<MTLComputeCommandEncoder> enc, id<MTLBuffer> buffer, NSUInteger offset,
              NSUInteger bytes, uint32_t value) override {
        if (enc.device != gpu || buffer.device != gpu || ((offset | bytes) & 3) ||
            !Fits(buffer.length, offset, bytes) || bytes / 4 > UINT32_MAX) return false;
        if (!bytes) return true;
        [enc setComputePipelineState:fill];
        [enc setBuffer:buffer offset:offset atIndex:0];
        [enc setBytes:&value length:sizeof(value) atIndex:1];
        Dispatch(enc, fill, bytes / 4);
        return true;
    }

    bool Copy(id<MTLComputeCommandEncoder> enc, id<MTLBuffer> source, NSUInteger sourceOffset, id<MTLBuffer> target,
              NSUInteger targetOffset, NSUInteger bytes) override {
        if (enc.device != gpu || source.device != gpu || target.device != gpu || ((sourceOffset | targetOffset | bytes) & 3) ||
            !Fits(source.length, sourceOffset, bytes) || !Fits(target.length, targetOffset, bytes) || bytes / 4 > UINT32_MAX) return false;
        if (!bytes) return true;
        [enc setComputePipelineState:copy];
        [enc setBuffer:source offset:sourceOffset atIndex:0];
        [enc setBuffer:target offset:targetOffset atIndex:1];
        Dispatch(enc, copy, bytes / 4);
        return true;
    }

    bool ExpandIndices(id<MTLComputeCommandEncoder> enc, id<MTLBuffer> source, NSUInteger sourceOffset,
                       VkIndexType type, uint32_t count, bool fan, bool restart, id<MTLBuffer> output,
                       NSUInteger outputOffset) override {
        uint32_t width = type == VK_INDEX_TYPE_UINT8_EXT ? 1 : type == VK_INDEX_TYPE_UINT16 ? 2 :
                         type == VK_INDEX_TYPE_UINT32 ? 4 : 0;
        if (!width || (!fan && width != 1) || enc.device != gpu || source.device != gpu ||
            output.device != gpu || sourceOffset % width || outputOffset % (fan ? 4 : 2)) return false;
        const NSUInteger n = fan ? count > 2 ? count - 2 : 0 : count;
        const NSUInteger srcBytes = NSUInteger(count) * width;
        const NSUInteger dstBytes = n * (fan ? 12 : 2);
        if ((fan && n > UINT32_MAX / 3) || !Fits(source.length, sourceOffset, srcBytes) ||
            !Fits(output.length, outputOffset, dstBytes)) return false;
        if (!n) return true;
        if (source == output && sourceOffset < outputOffset + dstBytes &&
            outputOffset < sourceOffset + srcBytes) return false;
        IndexInfo arg{sourceOffset, outputOffset, count, width, restart, fan};
        [enc setComputePipelineState:indices];
        [enc setBuffer:source offset:0 atIndex:0];
        [enc setBuffer:output offset:0 atIndex:1];
        [enc setBytes:&arg length:sizeof(arg) atIndex:2];
        Dispatch(enc, indices, n);
        return true;
    }

    bool Clear(Encoder enc, const Attachments& a, VkImageAspectFlags aspects, uint32_t color,
               const VkClearValue& value, const VkClearRect& rect) override {
        const auto& off = rect.rect.offset;
        const auto& size = rect.rect.extent;
        if (enc.device != gpu || !Supports(a, aspects, color) || off.x < 0 || off.y < 0 ||
            size.width > 65536 || size.height > 65536 ||
            uint32_t(off.x) > 65536 - size.width || uint32_t(off.y) > 65536 - size.height ||
            rect.layerCount > 65536 || rect.baseArrayLayer > 65536 - rect.layerCount ||
            (!a.layered && (rect.baseArrayLayer || rect.layerCount > 1))) return false;
        if (!size.width || !size.height || !rect.layerCount) return true;
        NSString* name = nil;
        uint32_t reference = 0;
        std::array<uint32_t, 4> data{};
        if (aspects == Color) {
            name = [@"nwClear" stringByAppendingString:ColorSuffix(Classify(a.colors[color]))];
            std::memcpy(data.data(), &value.color, sizeof(data));
        } else {
            color = MaxColors;
            name = aspects & Depth ? @"nwClearDepth" : @"nwClearStencil";
            if (aspects & Depth) std::memcpy(data.data(), &value.depthStencil.depth, sizeof(float));
            if (aspects & Stencil) reference = value.depthStencil.stencil & 255u;
        }
        auto state = PipelineFor(a, color, name);
        if (!state) return false;
        Region r{};
        r.layer = rect.baseArrayLayer;
        Bind(enc, state, aspects, {NSUInteger(off.x), NSUInteger(off.y), size.width, size.height},
             reference, r, a.layered);
        if (aspects != Stencil) [enc setFragmentBytes:data.data() length:sizeof(data) atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3 instanceCount:rect.layerCount];
        return true;
    }

    bool ResolveDepthStencil(Encoder enc, const Attachments& a, Texture source, VkImageAspectFlags aspects,
                             VkResolveModeFlagBits depthMode, const BlitRegion& r) override {
        if (enc.device != gpu || source.device != gpu || a.samples != 1 || !aspects || (aspects & ~Both) ||
            !Supports(a, aspects, 0) || source.framebufferOnly || source.storageMode == MTLStorageModeMemoryless ||
            source.sampleCount < 2 || (source.usage && !(source.usage & MTLTextureUsageShaderRead)) ||
            r.srcLevel != 0 || !IntegralPixel(r.srcX0) || !IntegralPixel(r.srcY0) ||
            !IntegralPixel(r.srcX1) || !IntegralPixel(r.srcY1) || !IntegralPixel(r.dstX0) ||
            !IntegralPixel(r.dstY0) || !IntegralPixel(r.dstX1) || !IntegralPixel(r.dstY1)) return false;
        const float width = r.srcX1 - r.srcX0;
        const float height = r.srcY1 - r.srcY0;
        if (width <= 0 || height <= 0 || width != r.dstX1 - r.dstX0 || height != r.dstY1 - r.dstY0 ||
            r.srcX1 > source.width || r.srcY1 > source.height) return false;
        const bool array = source.textureType == MTLTextureType2DMultisampleArray;
        if ((!array && source.textureType != MTLTextureType2DMultisample) ||
            r.srcSlice >= (array ? source.arrayLength : 1)) return false;

        const bool combined = source.pixelFormat == MTLPixelFormatDepth32Float_Stencil8;
        if (!combined && source.pixelFormat != MTLPixelFormatDepth32Float) return false;
        if ((aspects & Depth) && a.depth != MTLPixelFormatDepth32Float &&
            a.depth != MTLPixelFormatDepth32Float_Stencil8) return false;
        uint32_t mode = 0;
        if (aspects & Depth) {
            switch (depthMode) {
            case VK_RESOLVE_MODE_SAMPLE_ZERO_BIT: break;
            case VK_RESOLVE_MODE_MIN_BIT: mode = 1; break;
            case VK_RESOLVE_MODE_MAX_BIT: mode = 2; break;
            default: return false;
            }
        } else if (depthMode != VK_RESOLVE_MODE_NONE && depthMode != VK_RESOLVE_MODE_SAMPLE_ZERO_BIT) {
            return false;
        }
        Texture stencil = nil;
        if (aspects & Stencil) {
            if (!combined || (source.usage && !(source.usage & MTLTextureUsagePixelFormatView))) return false;
            stencil = [source newTextureViewWithPixelFormat:MTLPixelFormatX32_Stencil8];
            if (!stencil) return false;
        }
        NSString* variant = aspects == Both ? @"Both" : aspects == Depth ? @"Depth" : @"Stencil";
        auto state = PipelineFor(a, MaxColors, [NSString stringWithFormat:@"nwResolve%@%@", variant,
                                                 array ? @"Array" : @"2D"]);
        if (!state) return false;
        const std::array<uint32_t, 6> params{uint32_t(r.srcX0), uint32_t(r.srcY0), uint32_t(r.dstX0),
                                             uint32_t(r.dstY0), r.srcSlice, mode};
        MTLScissorRect area{NSUInteger(r.dstX0), NSUInteger(r.dstY0), NSUInteger(width), NSUInteger(height)};
        Bind(enc, state, aspects, area, 0, {}, a.layered);
        [enc setFragmentTexture:aspects == Stencil ? stencil : source atIndex:0];
        if (aspects == Both) [enc setFragmentTexture:stencil atIndex:1];
        [enc setFragmentBytes:params.data() length:sizeof(params) atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        return true;
    }

    bool Blit(Encoder enc, const Attachments& a, Texture source, VkImageAspectFlags aspects,
              bool linear, const BlitRegion& r) override {
        if (enc.device != gpu || source.device != gpu || !Supports(a, aspects, 0) ||
            source.framebufferOnly || source.sampleCount != 1 || r.srcLevel >= source.mipmapLevelCount ||
            (source.usage && !(source.usage & MTLTextureUsageShaderRead)) ||
            !IntegralPixel(r.dstX0) || !IntegralPixel(r.dstY0) ||
            !IntegralPixel(r.dstX1) || !IntegralPixel(r.dstY1)) return false;
        const auto width = std::max<NSUInteger>(1, source.width >> r.srcLevel);
        const auto height = std::max<NSUInteger>(1, source.height >> r.srcLevel);
        if (!(r.srcX0 >= 0 && r.srcX0 <= width && r.srcX1 >= 0 && r.srcX1 <= width &&
              r.srcY0 >= 0 && r.srcY0 <= height && r.srcY1 >= 0 && r.srcY1 <= height)) return false;
        if (r.dstX0 == r.dstX1 || r.dstY0 == r.dstY1) return true;
        NSString* shape;
        switch (source.textureType) {
        case MTLTextureType2D:
            if (r.srcSlice) return false;
            shape = @"2D";
            break;
        case MTLTextureType2DArray:
            if (r.srcSlice >= source.arrayLength) return false;
            shape = @"Array";
            break;
        case MTLTextureType3D:
            if (aspects != Color || r.srcSlice || !(r.srcDepth >= 0 && r.srcDepth <= 1)) return false;
            shape = @"3D";
            break;
        default: return false;
        }
        Texture first = source, second = nil;
        auto kind = Classify(source.pixelFormat);
        NSString* variant;
        if (aspects == Color) {
            if (kind != Classify(a.colors[0]) || (linear && kind != Numeric::Float)) return false;
            variant = linear ? @"L" : ColorSuffix(kind);
        } else {
            if (linear || ((aspects & Depth) && kind != Numeric::Depth && kind != Numeric::Both) ||
                ((aspects & Stencil) && kind != Numeric::Stencil && kind != Numeric::Both)) return false;
            variant = aspects == Both ? @"Both" : aspects == Depth ? @"Depth" : @"Stencil";
            if ((aspects & Stencil) && kind == Numeric::Both) {
                if (source.usage && !(source.usage & MTLTextureUsagePixelFormatView)) return false;
                auto view = [source newTextureViewWithPixelFormat:MTLPixelFormatX32_Stencil8];
                if (!view) return false;
                if (aspects == Both) second = view;
                else first = view;
            }
        }
        auto state = PipelineFor(a, aspects == Color ? 0 : MaxColors,
                                 [NSString stringWithFormat:@"nwBlit%@%@", variant, shape]);
        if (!state) return false;
        const float dx = (r.srcX1 - r.srcX0) / (r.dstX1 - r.dstX0);
        const float dy = (r.srcY1 - r.srcY0) / (r.dstY1 - r.dstY0);
        Region params{r.srcX0 - dx * r.dstX0, r.srcY0 - dy * r.dstY0, dx, dy,
                      source.textureType == MTLTextureType3D ? r.srcDepth : 0.f, r.srcLevel, r.srcSlice, 0};
        MTLScissorRect area{NSUInteger(std::min(r.dstX0, r.dstX1)), NSUInteger(std::min(r.dstY0, r.dstY1)),
                            NSUInteger(std::abs(r.dstX1 - r.dstX0)), NSUInteger(std::abs(r.dstY1 - r.dstY0))};
        Bind(enc, state, aspects, area, 0, params, a.layered);
        [enc setFragmentTexture:first atIndex:0];
        if (second) [enc setFragmentTexture:second atIndex:1];
        [enc setFragmentBytes:&params length:sizeof(params) atIndex:0];
        [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
        return true;
    }
};
}

std::unique_ptr<MetaPipelines> MetaPipelines::Create(Device& device) {
    if (!device.mtl) return {};
    auto result = std::make_unique<Meta>(device.mtl);
    if (!result->Init()) return {};
    return result;
}
}
