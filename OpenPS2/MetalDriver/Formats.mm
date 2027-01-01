// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include "nwvk.h"

namespace nwvk {
namespace {

enum Capability : uint16_t {
    Sample = 1,
    Filter = 2,
    Write = 4,
    Color = 8,
    BlendCap = 16,
    Atomic = 32,
    Texel = 64,
    Compression = 128,
    Desktop = 256,
    Depth = 512,
    All = Sample | Filter | Write | Color | BlendCap | Texel,
    Integer = Sample | Write | Color | Texel,
};

struct Row {
    VkFormat format;
    FormatInfo info;
    uint16_t caps;
};

constexpr auto R = MTLTextureSwizzleRed;
constexpr auto G = MTLTextureSwizzleGreen;
constexpr auto B = MTLTextureSwizzleBlue;
constexpr auto A = MTLTextureSwizzleAlpha;
constexpr auto One = MTLTextureSwizzleOne;

Row Plain(VkFormat f, MTLPixelFormat p, MTLVertexFormat v, uint8_t bytes, uint16_t caps) {
    Row row{f, {}, caps};
    row.info.pixel = p;
    row.info.vertex = v;
    row.info.blockBytes = bytes;
    return row;
}

Row Swizzled(VkFormat f, MTLPixelFormat p, uint8_t bytes, MTLTextureSwizzle r, MTLTextureSwizzle g,
             MTLTextureSwizzle b, MTLTextureSwizzle a) {
    Row row = Plain(f, p, MTLVertexFormatInvalid, bytes, Sample | Filter);
    row.info.swizzle = MTLTextureSwizzleChannelsMake(r, g, b, a);
    row.info.swizzled = true;
    return row;
}

Row Block(VkFormat f, MTLPixelFormat p, uint8_t w, uint8_t h, uint8_t bytes, uint16_t extra = 0) {
    Row row = Plain(f, p, MTLVertexFormatInvalid, bytes, uint16_t(Sample | Filter | Compression | extra));
    row.info.blockWidth = w;
    row.info.blockHeight = h;
    return row;
}

Row DepthRow(VkFormat f, MTLPixelFormat p, uint8_t bytes, VkImageAspectFlags aspects) {
    Row row = Plain(f, p, MTLVertexFormatInvalid, bytes, uint16_t(Sample | Filter | Depth));
    row.info.aspects = aspects;
    return row;
}

constexpr auto NoVertex = MTLVertexFormatInvalid;
constexpr auto NoPixel = MTLPixelFormatInvalid;

std::vector<Row> Rows() {
    std::vector<Row> rows{
        Plain(VK_FORMAT_R4G4B4A4_UNORM_PACK16, MTLPixelFormatABGR4Unorm, NoVertex, 2, Sample | Filter | Color | BlendCap),
        Swizzled(VK_FORMAT_B4G4R4A4_UNORM_PACK16, MTLPixelFormatABGR4Unorm, 2, B, G, R, A),
        Swizzled(VK_FORMAT_A4R4G4B4_UNORM_PACK16, MTLPixelFormatABGR4Unorm, 2, G, B, A, R),
        Swizzled(VK_FORMAT_A4B4G4R4_UNORM_PACK16, MTLPixelFormatABGR4Unorm, 2, A, B, G, R),
        Plain(VK_FORMAT_R5G6B5_UNORM_PACK16, MTLPixelFormatB5G6R5Unorm, NoVertex, 2, Sample | Filter | Color | BlendCap),
        Swizzled(VK_FORMAT_B5G6R5_UNORM_PACK16, MTLPixelFormatB5G6R5Unorm, 2, B, G, R, A),
        Plain(VK_FORMAT_R5G5B5A1_UNORM_PACK16, MTLPixelFormatA1BGR5Unorm, NoVertex, 2, Sample | Filter | Color | BlendCap),
        Swizzled(VK_FORMAT_B5G5R5A1_UNORM_PACK16, MTLPixelFormatA1BGR5Unorm, 2, B, G, R, A),
        Plain(VK_FORMAT_A1R5G5B5_UNORM_PACK16, MTLPixelFormatBGR5A1Unorm, NoVertex, 2, Sample | Filter | Color | BlendCap),

        Plain(VK_FORMAT_R8_UNORM, MTLPixelFormatR8Unorm, MTLVertexFormatUCharNormalized, 1, All),
        Plain(VK_FORMAT_R8_SNORM, MTLPixelFormatR8Snorm, MTLVertexFormatCharNormalized, 1, All),
        Plain(VK_FORMAT_R8_UINT, MTLPixelFormatR8Uint, MTLVertexFormatUChar, 1, Integer),
        Plain(VK_FORMAT_R8_SINT, MTLPixelFormatR8Sint, MTLVertexFormatChar, 1, Integer),
        Plain(VK_FORMAT_R8_SRGB, MTLPixelFormatR8Unorm_sRGB, NoVertex, 1, Sample | Filter | Color | BlendCap),
        Plain(VK_FORMAT_R8G8_UNORM, MTLPixelFormatRG8Unorm, MTLVertexFormatUChar2Normalized, 2, All),
        Plain(VK_FORMAT_R8G8_SNORM, MTLPixelFormatRG8Snorm, MTLVertexFormatChar2Normalized, 2, All),
        Plain(VK_FORMAT_R8G8_UINT, MTLPixelFormatRG8Uint, MTLVertexFormatUChar2, 2, Integer),
        Plain(VK_FORMAT_R8G8_SINT, MTLPixelFormatRG8Sint, MTLVertexFormatChar2, 2, Integer),
        Plain(VK_FORMAT_R8G8_SRGB, MTLPixelFormatRG8Unorm_sRGB, NoVertex, 2, Sample | Filter | Color | BlendCap),
        Plain(VK_FORMAT_R8G8B8_UNORM, NoPixel, MTLVertexFormatUChar3Normalized, 3, 0),
        Plain(VK_FORMAT_R8G8B8_SNORM, NoPixel, MTLVertexFormatChar3Normalized, 3, 0),
        Plain(VK_FORMAT_R8G8B8_UINT, NoPixel, MTLVertexFormatUChar3, 3, 0),
        Plain(VK_FORMAT_R8G8B8_SINT, NoPixel, MTLVertexFormatChar3, 3, 0),
        Plain(VK_FORMAT_B8G8R8A8_UNORM, MTLPixelFormatBGRA8Unorm, MTLVertexFormatUChar4Normalized_BGRA, 4, All),
        Plain(VK_FORMAT_B8G8R8A8_SRGB, MTLPixelFormatBGRA8Unorm_sRGB, NoVertex, 4, Sample | Filter | Color | BlendCap),

        Plain(VK_FORMAT_A2R10G10B10_UNORM_PACK32, MTLPixelFormatBGR10A2Unorm, NoVertex, 4, All),
        Plain(VK_FORMAT_A2B10G10R10_UNORM_PACK32, MTLPixelFormatRGB10A2Unorm, MTLVertexFormatUInt1010102Normalized, 4, All),
        Plain(VK_FORMAT_A2B10G10R10_SNORM_PACK32, NoPixel, MTLVertexFormatInt1010102Normalized, 4, 0),
        Plain(VK_FORMAT_A2B10G10R10_UINT_PACK32, MTLPixelFormatRGB10A2Uint, NoVertex, 4, Integer),
        Plain(VK_FORMAT_B10G11R11_UFLOAT_PACK32, MTLPixelFormatRG11B10Float, MTLVertexFormatFloatRG11B10, 4, All),
        Plain(VK_FORMAT_E5B9G9R9_UFLOAT_PACK32, MTLPixelFormatRGB9E5Float, MTLVertexFormatFloatRGB9E5, 4, All),

        Plain(VK_FORMAT_R16_UNORM, MTLPixelFormatR16Unorm, MTLVertexFormatUShortNormalized, 2, All),
        Plain(VK_FORMAT_R16_SNORM, MTLPixelFormatR16Snorm, MTLVertexFormatShortNormalized, 2, All),
        Plain(VK_FORMAT_R16_UINT, MTLPixelFormatR16Uint, MTLVertexFormatUShort, 2, Integer),
        Plain(VK_FORMAT_R16_SINT, MTLPixelFormatR16Sint, MTLVertexFormatShort, 2, Integer),
        Plain(VK_FORMAT_R16_SFLOAT, MTLPixelFormatR16Float, MTLVertexFormatHalf, 2, All),
        Plain(VK_FORMAT_R16G16_UNORM, MTLPixelFormatRG16Unorm, MTLVertexFormatUShort2Normalized, 4, All),
        Plain(VK_FORMAT_R16G16_SNORM, MTLPixelFormatRG16Snorm, MTLVertexFormatShort2Normalized, 4, All),
        Plain(VK_FORMAT_R16G16_UINT, MTLPixelFormatRG16Uint, MTLVertexFormatUShort2, 4, Integer),
        Plain(VK_FORMAT_R16G16_SINT, MTLPixelFormatRG16Sint, MTLVertexFormatShort2, 4, Integer),
        Plain(VK_FORMAT_R16G16_SFLOAT, MTLPixelFormatRG16Float, MTLVertexFormatHalf2, 4, All),
        Plain(VK_FORMAT_R16G16B16_UNORM, NoPixel, MTLVertexFormatUShort3Normalized, 6, 0),
        Plain(VK_FORMAT_R16G16B16_SNORM, NoPixel, MTLVertexFormatShort3Normalized, 6, 0),
        Plain(VK_FORMAT_R16G16B16_UINT, NoPixel, MTLVertexFormatUShort3, 6, 0),
        Plain(VK_FORMAT_R16G16B16_SINT, NoPixel, MTLVertexFormatShort3, 6, 0),
        Plain(VK_FORMAT_R16G16B16_SFLOAT, NoPixel, MTLVertexFormatHalf3, 6, 0),
        Plain(VK_FORMAT_R16G16B16A16_UNORM, MTLPixelFormatRGBA16Unorm, MTLVertexFormatUShort4Normalized, 8, All),
        Plain(VK_FORMAT_R16G16B16A16_SNORM, MTLPixelFormatRGBA16Snorm, MTLVertexFormatShort4Normalized, 8, All),
        Plain(VK_FORMAT_R16G16B16A16_UINT, MTLPixelFormatRGBA16Uint, MTLVertexFormatUShort4, 8, Integer),
        Plain(VK_FORMAT_R16G16B16A16_SINT, MTLPixelFormatRGBA16Sint, MTLVertexFormatShort4, 8, Integer),
        Plain(VK_FORMAT_R16G16B16A16_SFLOAT, MTLPixelFormatRGBA16Float, MTLVertexFormatHalf4, 8, All),

        Plain(VK_FORMAT_R32_UINT, MTLPixelFormatR32Uint, MTLVertexFormatUInt, 4, Integer | Atomic),
        Plain(VK_FORMAT_R32_SINT, MTLPixelFormatR32Sint, MTLVertexFormatInt, 4, Integer | Atomic),
        Plain(VK_FORMAT_R32_SFLOAT, MTLPixelFormatR32Float, MTLVertexFormatFloat, 4, All),
        Plain(VK_FORMAT_R32G32_UINT, MTLPixelFormatRG32Uint, MTLVertexFormatUInt2, 8, Integer),
        Plain(VK_FORMAT_R32G32_SINT, MTLPixelFormatRG32Sint, MTLVertexFormatInt2, 8, Integer),
        Plain(VK_FORMAT_R32G32_SFLOAT, MTLPixelFormatRG32Float, MTLVertexFormatFloat2, 8, All),
        Plain(VK_FORMAT_R32G32B32_UINT, NoPixel, MTLVertexFormatUInt3, 12, 0),
        Plain(VK_FORMAT_R32G32B32_SINT, NoPixel, MTLVertexFormatInt3, 12, 0),
        Plain(VK_FORMAT_R32G32B32_SFLOAT, NoPixel, MTLVertexFormatFloat3, 12, 0),
        Plain(VK_FORMAT_R32G32B32A32_UINT, MTLPixelFormatRGBA32Uint, MTLVertexFormatUInt4, 16, Integer),
        Plain(VK_FORMAT_R32G32B32A32_SINT, MTLPixelFormatRGBA32Sint, MTLVertexFormatInt4, 16, Integer),
        Plain(VK_FORMAT_R32G32B32A32_SFLOAT, MTLPixelFormatRGBA32Float, MTLVertexFormatFloat4, 16, All),

        DepthRow(VK_FORMAT_D16_UNORM, MTLPixelFormatDepth16Unorm, 2, VK_IMAGE_ASPECT_DEPTH_BIT),
        DepthRow(VK_FORMAT_D32_SFLOAT, MTLPixelFormatDepth32Float, 4, VK_IMAGE_ASPECT_DEPTH_BIT),
        DepthRow(VK_FORMAT_D32_SFLOAT_S8_UINT, MTLPixelFormatDepth32Float_Stencil8, 4,
                 VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT),
        DepthRow(VK_FORMAT_S8_UINT, MTLPixelFormatStencil8, 1, VK_IMAGE_ASPECT_STENCIL_BIT),

        Block(VK_FORMAT_BC1_RGBA_UNORM_BLOCK, MTLPixelFormatBC1_RGBA, 4, 4, 8, Desktop),
        Block(VK_FORMAT_BC1_RGBA_SRGB_BLOCK, MTLPixelFormatBC1_RGBA_sRGB, 4, 4, 8, Desktop),
        Block(VK_FORMAT_BC2_UNORM_BLOCK, MTLPixelFormatBC2_RGBA, 4, 4, 16, Desktop),
        Block(VK_FORMAT_BC2_SRGB_BLOCK, MTLPixelFormatBC2_RGBA_sRGB, 4, 4, 16, Desktop),
        Block(VK_FORMAT_BC3_UNORM_BLOCK, MTLPixelFormatBC3_RGBA, 4, 4, 16, Desktop),
        Block(VK_FORMAT_BC3_SRGB_BLOCK, MTLPixelFormatBC3_RGBA_sRGB, 4, 4, 16, Desktop),
        Block(VK_FORMAT_BC4_UNORM_BLOCK, MTLPixelFormatBC4_RUnorm, 4, 4, 8, Desktop),
        Block(VK_FORMAT_BC4_SNORM_BLOCK, MTLPixelFormatBC4_RSnorm, 4, 4, 8, Desktop),
        Block(VK_FORMAT_BC5_UNORM_BLOCK, MTLPixelFormatBC5_RGUnorm, 4, 4, 16, Desktop),
        Block(VK_FORMAT_BC5_SNORM_BLOCK, MTLPixelFormatBC5_RGSnorm, 4, 4, 16, Desktop),
        Block(VK_FORMAT_BC6H_UFLOAT_BLOCK, MTLPixelFormatBC6H_RGBUfloat, 4, 4, 16, Desktop),
        Block(VK_FORMAT_BC6H_SFLOAT_BLOCK, MTLPixelFormatBC6H_RGBFloat, 4, 4, 16, Desktop),
        Block(VK_FORMAT_BC7_UNORM_BLOCK, MTLPixelFormatBC7_RGBAUnorm, 4, 4, 16, Desktop),
        Block(VK_FORMAT_BC7_SRGB_BLOCK, MTLPixelFormatBC7_RGBAUnorm_sRGB, 4, 4, 16, Desktop),
        Block(VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK, MTLPixelFormatETC2_RGB8, 4, 4, 8),
        Block(VK_FORMAT_ETC2_R8G8B8_SRGB_BLOCK, MTLPixelFormatETC2_RGB8_sRGB, 4, 4, 8),
        Block(VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK, MTLPixelFormatETC2_RGB8A1, 4, 4, 8),
        Block(VK_FORMAT_ETC2_R8G8B8A1_SRGB_BLOCK, MTLPixelFormatETC2_RGB8A1_sRGB, 4, 4, 8),
        Block(VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK, MTLPixelFormatEAC_RGBA8, 4, 4, 16),
        Block(VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK, MTLPixelFormatEAC_RGBA8_sRGB, 4, 4, 16),
        Block(VK_FORMAT_EAC_R11_UNORM_BLOCK, MTLPixelFormatEAC_R11Unorm, 4, 4, 8),
        Block(VK_FORMAT_EAC_R11_SNORM_BLOCK, MTLPixelFormatEAC_R11Snorm, 4, 4, 8),
        Block(VK_FORMAT_EAC_R11G11_UNORM_BLOCK, MTLPixelFormatEAC_RG11Unorm, 4, 4, 16),
        Block(VK_FORMAT_EAC_R11G11_SNORM_BLOCK, MTLPixelFormatEAC_RG11Snorm, 4, 4, 16),
    };

    for (auto [format, pixel] : {std::pair{VK_FORMAT_BC1_RGB_UNORM_BLOCK, MTLPixelFormatBC1_RGBA},
                                 std::pair{VK_FORMAT_BC1_RGB_SRGB_BLOCK, MTLPixelFormatBC1_RGBA_sRGB}}) {
        Row row = Block(format, pixel, 4, 4, 8, Desktop);
        row.info.swizzle = MTLTextureSwizzleChannelsMake(R, G, B, One);
        row.info.swizzled = true;
        rows.push_back(row);
    }

    struct Rgba8 {
        VkFormat plain, packed;
        MTLPixelFormat pixel;
        MTLVertexFormat vertex;
        uint16_t caps;
    };
    for (const Rgba8& f : {
             Rgba8{VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_A8B8G8R8_UNORM_PACK32, MTLPixelFormatRGBA8Unorm, MTLVertexFormatUChar4Normalized, All},
             Rgba8{VK_FORMAT_R8G8B8A8_SNORM, VK_FORMAT_A8B8G8R8_SNORM_PACK32, MTLPixelFormatRGBA8Snorm, MTLVertexFormatChar4Normalized, All},
             Rgba8{VK_FORMAT_R8G8B8A8_UINT, VK_FORMAT_A8B8G8R8_UINT_PACK32, MTLPixelFormatRGBA8Uint, MTLVertexFormatUChar4, Integer},
             Rgba8{VK_FORMAT_R8G8B8A8_SINT, VK_FORMAT_A8B8G8R8_SINT_PACK32, MTLPixelFormatRGBA8Sint, MTLVertexFormatChar4, Integer},
             Rgba8{VK_FORMAT_R8G8B8A8_SRGB, VK_FORMAT_A8B8G8R8_SRGB_PACK32, MTLPixelFormatRGBA8Unorm_sRGB, NoVertex, Sample | Filter | Color | BlendCap},
         }) {
        rows.push_back(Plain(f.plain, f.pixel, f.vertex, 4, f.caps));
        rows.push_back(Plain(f.packed, f.pixel, f.vertex, 4, f.caps));
    }

    static constexpr uint8_t sizes[14][2] = {{4, 4}, {5, 4}, {5, 5}, {6, 5}, {6, 6}, {8, 5}, {8, 6},
                                             {8, 8}, {10, 5}, {10, 6}, {10, 8}, {10, 10}, {12, 10}, {12, 12}};
    static constexpr MTLPixelFormat linear[14] = {
        MTLPixelFormatASTC_4x4_LDR, MTLPixelFormatASTC_5x4_LDR, MTLPixelFormatASTC_5x5_LDR,
        MTLPixelFormatASTC_6x5_LDR, MTLPixelFormatASTC_6x6_LDR, MTLPixelFormatASTC_8x5_LDR,
        MTLPixelFormatASTC_8x6_LDR, MTLPixelFormatASTC_8x8_LDR, MTLPixelFormatASTC_10x5_LDR,
        MTLPixelFormatASTC_10x6_LDR, MTLPixelFormatASTC_10x8_LDR, MTLPixelFormatASTC_10x10_LDR,
        MTLPixelFormatASTC_12x10_LDR, MTLPixelFormatASTC_12x12_LDR};
    static constexpr MTLPixelFormat srgb[14] = {
        MTLPixelFormatASTC_4x4_sRGB, MTLPixelFormatASTC_5x4_sRGB, MTLPixelFormatASTC_5x5_sRGB,
        MTLPixelFormatASTC_6x5_sRGB, MTLPixelFormatASTC_6x6_sRGB, MTLPixelFormatASTC_8x5_sRGB,
        MTLPixelFormatASTC_8x6_sRGB, MTLPixelFormatASTC_8x8_sRGB, MTLPixelFormatASTC_10x5_sRGB,
        MTLPixelFormatASTC_10x6_sRGB, MTLPixelFormatASTC_10x8_sRGB, MTLPixelFormatASTC_10x10_sRGB,
        MTLPixelFormatASTC_12x10_sRGB, MTLPixelFormatASTC_12x12_sRGB};
    for (int i = 0; i < 14; ++i) {
        const auto base = VK_FORMAT_ASTC_4x4_UNORM_BLOCK + i * 2;
        rows.push_back(Block(VkFormat(base), linear[i], sizes[i][0], sizes[i][1], 16));
        rows.push_back(Block(VkFormat(base + 1), srgb[i], sizes[i][0], sizes[i][1], 16));
    }
    return rows;
}

const std::unordered_map<int, Row>& Table() {
    static const auto* table = [] {
        auto* map = new std::unordered_map<int, Row>;
        for (Row& row : Rows()) map->emplace(int(row.format), row);
        return map;
    }();
    return *table;
}

uint16_t Caps(id<MTLDevice> device, VkFormat format) noexcept {
    const auto it = Table().find(format);
    if (it == Table().end()) return 0;
    if ((it->second.caps & Desktop) && !device.supportsBCTextureCompression) return 0;
    return it->second.caps;
}

constexpr VkFormatFeatureFlags2 Transfer =
    VK_FORMAT_FEATURE_2_TRANSFER_SRC_BIT | VK_FORMAT_FEATURE_2_TRANSFER_DST_BIT;

}

const FormatInfo& Format(VkFormat format) noexcept {
    static const FormatInfo none;
    const auto it = Table().find(format);
    return it == Table().end() ? none : it->second.info;
}

VkFormatFeatureFlags2 OptimalFeatures(id<MTLDevice> device, VkFormat format) noexcept {
    const auto caps = Caps(device, format);
    if (!(caps & Sample)) return 0;
    VkFormatFeatureFlags2 out = VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_BIT | Transfer | VK_FORMAT_FEATURE_2_BLIT_SRC_BIT;
    if (caps & Filter) out |= VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    if (caps & Write)
        out |= VK_FORMAT_FEATURE_2_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_2_STORAGE_READ_WITHOUT_FORMAT_BIT |
               VK_FORMAT_FEATURE_2_STORAGE_WRITE_WITHOUT_FORMAT_BIT;
    if (caps & Atomic) out |= VK_FORMAT_FEATURE_2_STORAGE_IMAGE_ATOMIC_BIT;
    if (caps & Color) out |= VK_FORMAT_FEATURE_2_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_2_BLIT_DST_BIT;
    if (caps & BlendCap) out |= VK_FORMAT_FEATURE_2_COLOR_ATTACHMENT_BLEND_BIT;
    if (caps & Depth) {
        const auto& info = Format(format);
        out |= VK_FORMAT_FEATURE_2_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_2_BLIT_DST_BIT;
        if (info.depth()) out |= VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_DEPTH_COMPARISON_BIT;
        else out &= ~VK_FORMAT_FEATURE_2_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
    }
    return out;
}

VkFormatFeatureFlags2 LinearFeatures(id<MTLDevice> device, VkFormat format) noexcept {
    const auto caps = Caps(device, format);
    if (!(caps & Sample) || (caps & (Depth | Compression))) return 0;
    return OptimalFeatures(device, format) &
           ~(VK_FORMAT_FEATURE_2_COLOR_ATTACHMENT_BIT | VK_FORMAT_FEATURE_2_COLOR_ATTACHMENT_BLEND_BIT |
             VK_FORMAT_FEATURE_2_BLIT_DST_BIT);
}

VkFormatFeatureFlags2 BufferFeatures(id<MTLDevice> device, VkFormat format) noexcept {
    const auto caps = Caps(device, format);
    VkFormatFeatureFlags2 out = 0;
    if (Format(format).vertex != MTLVertexFormatInvalid) out |= VK_FORMAT_FEATURE_2_VERTEX_BUFFER_BIT;
    if (caps & Texel) {
        out |= VK_FORMAT_FEATURE_2_UNIFORM_TEXEL_BUFFER_BIT | VK_FORMAT_FEATURE_2_STORAGE_READ_WITHOUT_FORMAT_BIT |
               VK_FORMAT_FEATURE_2_STORAGE_WRITE_WITHOUT_FORMAT_BIT;
        if (caps & Write) out |= VK_FORMAT_FEATURE_2_STORAGE_TEXEL_BUFFER_BIT;
        if (caps & Atomic) out |= VK_FORMAT_FEATURE_2_STORAGE_TEXEL_BUFFER_ATOMIC_BIT;
    }
    return out;
}

}
