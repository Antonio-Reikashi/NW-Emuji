/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#include "xenia/gpu/edram_dump_shader.h"

#include <initializer_list>
#include <vector>

#include "third_party/glslang/SPIRV/GLSL.std.450.h"

#include "xenia/base/assert.h"
#include "xenia/base/math.h"
#include "xenia/gpu/draw_util.h"
#include "xenia/gpu/edram_sample_layout_spirv.h"
#include "xenia/gpu/spirv_builder.h"
#include "xenia/gpu/spirv_compatibility.h"
#include "xenia/gpu/spirv_shader_translator.h"
#include "xenia/gpu/xenos.h"

namespace xe {
namespace gpu {

namespace {

// Positions of the fields the direct resolve store reads out of the packed
// draw_util::Resolve* structures, the same ones resolve.xesli unpacks, derived
// from the widths their bitfields are declared with.
constexpr uint32_t kResolveEdramInfoBaseTilesShift =
    xenos::kEdramPitchTilesBits + xenos::kMsaaSamplesBits + 1;
constexpr uint32_t kResolveEdramInfoFormatShift =
    kResolveEdramInfoBaseTilesShift + xenos::kEdramBaseTilesBits;
constexpr uint32_t kResolveEdramInfoFillHalfPixelOffsetShift =
    kResolveEdramInfoFormatShift + xenos::kRenderTargetFormatBits + 1;

constexpr uint32_t kResolveCoordinateInfoOffsetXShift = 0;
constexpr uint32_t kResolveCoordinateInfoOffsetYShift = 4;
constexpr uint32_t kResolveCoordinateInfoWidthShift = 5;
constexpr uint32_t kResolveCoordinateInfoWidthBits =
    xenos::kResolveSizeBits - xenos::kResolveAlignmentPixelsLog2;

constexpr uint32_t kResolveDestInfoEndianBits = 3;
constexpr uint32_t kResolveDestInfoIsArrayShift = 3;
constexpr uint32_t kResolveDestInfoSliceShift = 4;
constexpr uint32_t kResolveDestInfoSwapShift = 24;

constexpr uint32_t kResolveDestCoordinateInfoPitchBits =
    xenos::kTexture2DCubeMaxWidthHeightLog2 + 2 -
    xenos::kTextureTileWidthHeightLog2;
constexpr uint32_t kResolveDestCoordinateInfoHeightShift =
    kResolveDestCoordinateInfoPitchBits;
constexpr uint32_t kResolveDestCoordinateInfoOffsetXShift =
    2 * kResolveDestCoordinateInfoPitchBits;
constexpr uint32_t kResolveDestCoordinateInfoOffsetYShift =
    kResolveDestCoordinateInfoOffsetXShift + 7 -
    xenos::kResolveAlignmentPixelsLog2;
constexpr uint32_t kResolveDestCoordinateInfoSampleSelectShift =
    kResolveDestCoordinateInfoOffsetYShift + 7 -
    xenos::kResolveAlignmentPixelsLog2;

// XENOS_TEXTURE_MACRO_TILE_HEIGHT_3D_LOG2 in texture_address.xesli.
constexpr uint32_t kTextureMacroTileHeight3DLog2 = 4;

// XenosTextureTiledAddressCombine in texture_address.xesli.
constexpr uint32_t CombineTiledAddress(uint32_t outer_inner_bytes,
                                       uint32_t bank, uint32_t pipe,
                                       uint32_t y_lsb) {
  return (y_lsb << 4) | (pipe << 6) | (bank << 11) | (outer_inner_bytes & 0xF) |
         (((outer_inner_bytes >> 4) & 0x1) << 5) |
         (((outer_inner_bytes >> 5) & 0x7) << 8) |
         (outer_inner_bytes >> 8 << 12);
}

// XenosTextureTiledAddressXInMacroXor - the byte step for x pixels along X,
// which is not x << bytes_per_block_log2 because the tiled layout interleaves.
constexpr uint32_t TiledAddressXInMacroXor(uint32_t x,
                                           uint32_t bytes_per_block_log2) {
  return CombineTiledAddress((x & 0x7) << bytes_per_block_log2, 0,
                             (x >> 3) & 0x3, 0);
}

// XeniaTextureResolutionScaledGroupBlocksLog2 in texture_address.xesli - the
// host blocks a resolution-scaled group holds, sized so runs along X stay at
// least as contiguous as guest tiling makes them.
constexpr uint32_t ResolutionScaledGroupBlocksXLog2(
    uint32_t bytes_per_block_log2) {
  return bytes_per_block_log2 >= 3 ? 5 - bytes_per_block_log2 : 4;
}
constexpr uint32_t ResolutionScaledGroupBlocksYLog2(
    uint32_t bytes_per_block_log2) {
  return 3 - (bytes_per_block_log2 < 2 ? bytes_per_block_log2 : 2);
}

void ConvertResolvePixel(SpirvBuilder& b, spv::Id glsl, EdramDumpShaderKey key,
                         const spv::Id (&samples)[4][2], spv::Id bias,
                         spv::Id swap, spv::Id* packed) {
  using Id = spv::Id;
  using RT = xenos::ColorRenderTargetFormat;
  using Tex = xenos::TextureFormat;
  using Number = xenos::SurfaceNumberFormat;
  Id u = b.makeUintType(32), f = b.makeFloatType(32);
  Id i = b.makeIntType(32), boolean = b.makeBoolType();
  auto uc = [&](uint32_t x) { return b.makeUintConstant(x); };
  auto fc = [&](float x) { return b.makeFloatConstant(x); };
  auto add = [&](Id a, Id c) { return b.createBinOp(spv::OpIAdd, u, a, c); };
  auto mul = [&](Id a, Id c) { return b.createBinOp(spv::OpIMul, u, a, c); };
  auto shl = [&](Id a, uint32_t n) {
    return b.createBinOp(spv::OpShiftLeftLogical, u, a, uc(n));
  };
  auto shr = [&](Id a, uint32_t n) {
    return b.createBinOp(spv::OpShiftRightLogical, u, a, uc(n));
  };
  auto field = [&](Id a, uint32_t start, uint32_t width) {
    return b.createTriOp(spv::OpBitFieldUExtract, u, a, uc(start), uc(width));
  };
  auto umin = [&](Id a, uint32_t limit) {
    return b.createBinBuiltinCall(u, glsl, GLSLstd450UMin, a, uc(limit));
  };
  auto below = [&](Id a, uint32_t limit, Id low, Id high) {
    return b.createTriOp(spv::OpSelect, u,
                         b.createBinOp(spv::OpULessThan, boolean, a, uc(limit)),
                         low, high);
  };
  auto to_float = [&](Id a) {
    return b.createUnaryOp(spv::OpConvertUToF, f, a);
  };
  auto scale = [&](Id a, Id factor) {
    return b.createBinOp(spv::OpFMul, f, a, factor);
  };
  auto swap_rb = [&](Id* rgba, Id type) {
    Id red = rgba[0];
    rgba[0] = b.createTriOp(spv::OpSelect, type, swap, rgba[2], red);
    rgba[2] = b.createTriOp(spv::OpSelect, type, swap, red, rgba[2]);
  };
  auto insert = [&](Id word, Id value, uint32_t offset, uint32_t bits) {
    return b.createQuadOp(spv::OpBitFieldInsert, u, word, value, uc(offset),
                          uc(bits));
  };
  const uint32_t count = 1u << key.average_log2;
  if (key.unorm10_average) {
    bool rgba8 = key.resolve_format == RT::k_8_8_8_8;
    Id channels[4];
    for (uint32_t c = 0; c < 4; ++c) {
      Id sum = uc(0);
      for (uint32_t s = 0; s < count; ++s) {
        Id word = samples[s][0];
        Id code;
        if (rgba8) {
          Id byte = field(word, 8 * c, 8);
          code = add(shl(byte, 2), shr(byte, 6));
        } else {
          code = c == 3 ? mul(shr(word, 30), uc(341)) : field(word, 10 * c, 10);
        }
        sum = add(sum, code);
      }
      uint32_t bits = rgba8 ? 8 : (c == 3 ? 2 : 10);
      channels[c] = shr(sum, key.average_log2 + 10 - bits);
    }
    swap_rb(channels, u);
    packed[0] = channels[0];
    for (uint32_t c = 1; c < 4; ++c) {
      packed[0] = insert(packed[0], channels[c], (rgba8 ? 8 : 10) * c,
                         rgba8 ? 8 : (c == 3 ? 2 : 10));
    }
    return;
  }

  auto linear_code = [&](Id c) {
    Id slope =
        below(c, 64, uc(1), below(c, 96, uc(2), below(c, 192, uc(4), uc(8))));
    Id offset = below(c, 64, uc(0),
                      below(c, 96, uc(64), below(c, 192, uc(256), uc(1024))));
    Id code = b.createBinOp(spv::OpISub, u, mul(c, slope), offset);
    return add(code, shr(mul(code, slope), 10));
  };
  auto gamma_average = [&](Id sum) {
    Id m = shr(b.createUnaryOp(spv::OpConvertFToU, u, sum), key.average_log2);
    Id code = below(m, 64, m,
                    below(m, 128, shr(add(m, uc(64)), 1),
                          below(m, 512, shr(add(m, uc(256)), 2),
                                shr(add(m, uc(1024)), 3))));
    Id n = linear_code(umin(code, 255));
    Id normalized = add(add(shl(n, 14), shl(n, 4)), shr(n, 6));
    return scale(to_float(below(n, 1023, normalized, uc(1u << 24))),
                 fc(1.0f / 16777216.0f));
  };

  Id rgba[4];
  for (uint32_t s = 0; s < count; ++s) {
    const Id* words = samples[s];
    Id pixel[4] = {fc(0), fc(0), fc(0), fc(0)};
    switch (key.resolve_format) {
      case RT::k_8_8_8_8:
      case RT::k_8_8_8_8_GAMMA:
        for (uint32_t c = 0; c < 4; ++c) {
          Id byte = field(words[0], 8 * c, 8);
          pixel[c] = key.decode_pwl_gamma && c < 3
                         ? to_float(linear_code(byte))
                         : scale(to_float(byte), fc(1.0f / 255.0f));
        }
        break;
      case RT::k_2_10_10_10:
      case RT::k_2_10_10_10_AS_10_10_10_10:
      case RT::k_2_10_10_10_FLOAT:
      case RT::k_2_10_10_10_FLOAT_AS_16_16_16_16:
        for (uint32_t c = 0; c < 3; ++c) {
          pixel[c] =
              key.resolve_format == RT::k_2_10_10_10 ||
                      key.resolve_format == RT::k_2_10_10_10_AS_10_10_10_10
                  ? scale(to_float(field(words[0], c * 10, 10)),
                          fc(1.0f / 1023.0f))
                  : SpirvShaderTranslator::Float7e3To32(b, words[0], c * 10,
                                                        false, glsl);
        }
        pixel[3] = scale(to_float(shr(words[0], 30)), fc(1.0f / 3.0f));
        break;
      case RT::k_16_16:
      case RT::k_16_16_16_16:
        for (uint32_t c = 0; c < (key.resolve_format == RT::k_16_16 ? 2u : 4u);
             ++c) {
          Id fixed =
              b.createTriOp(spv::OpBitFieldSExtract, i,
                            b.createUnaryOp(spv::OpBitcast, i, words[c / 2]),
                            uc(16 * (c & 1)), uc(16));
          pixel[c] = scale(b.createUnaryOp(spv::OpConvertSToF, f, fixed),
                           fc(1.0f / 1024.0f));
        }
        break;
      case RT::k_16_16_FLOAT:
      case RT::k_16_16_16_16_FLOAT:
        for (uint32_t j = 0;
             j < (key.resolve_format == RT::k_16_16_FLOAT ? 1u : 2u); ++j) {
          Id pair = b.createUnaryBuiltinCall(
              b.makeVectorType(f, 2), glsl, GLSLstd450UnpackHalf2x16, words[j]);
          pixel[2 * j] = b.createCompositeExtract(pair, f, 0);
          pixel[2 * j + 1] = b.createCompositeExtract(pair, f, 1);
        }
        break;
      default:
        pixel[0] = b.createUnaryOp(spv::OpBitcast, f, words[0]);
        if (key.resolve_format == RT::k_32_32_FLOAT) {
          pixel[1] = b.createUnaryOp(spv::OpBitcast, f, words[1]);
        }
        break;
    }
    for (uint32_t c = 0; c < 4; ++c) {
      rgba[c] =
          s ? b.createNoContractionBinOp(spv::OpFAdd, f, rgba[c], pixel[c])
            : pixel[c];
    }
  }
  Id weight = count == 1 ? bias : scale(bias, fc(1.0f / count));
  for (uint32_t c = 0; c < 4; ++c) {
    rgba[c] = key.decode_pwl_gamma && c < 3
                  ? scale(gamma_average(rgba[c]), bias)
                  : scale(rgba[c], weight);
  }
  swap_rb(rgba, f);

  auto fixed = [&](Id value, uint32_t bits) {
    uint32_t mask = (1u << bits) - 1;
    auto clamp = [&](float lo, float hi) {
      return b.createTriBuiltinCall(f, glsl, GLSLstd450NClamp, value, fc(lo),
                                    fc(hi));
    };
    if (key.dest_number == Number::kSignedRepeatingFraction ||
        key.dest_number == Number::kSignedInteger) {
      float limit = float(mask >> 1);
      Id scaled = key.dest_number == Number::kSignedInteger
                      ? clamp(-limit - 1, limit)
                      : scale(clamp(-1, 1), fc(limit));
      Id offset = b.createTriOp(
          spv::OpSelect, f,
          b.createBinOp(spv::OpFOrdGreaterThanEqual, boolean, value, fc(0)),
          fc(0.5f), fc(-0.5f));
      return b.createUnaryOp(
          spv::OpBitcast, u,
          b.createUnaryOp(
              spv::OpConvertFToS, i,
              b.createNoContractionBinOp(spv::OpFAdd, f, scaled, offset)));
    }
    if (key.dest_number == Number::kUnsignedInteger) {
      return b.createUnaryOp(
          spv::OpConvertFToU, u,
          b.createBinOp(spv::OpFAdd, f, clamp(0, float(mask)), fc(0.5f)));
    }
    Id raw = b.createUnaryOp(spv::OpBitcast, u, clamp(0, 1));
    Id mantissa = add(field(raw, 0, 23), uc(0x800000));
    Id shift = b.createBinOp(spv::OpISub, u, uc(137), field(raw, 23, 8));
    Id product = add(mul(shr(mantissa, 12), uc(mask)),
                     shr(mul(field(mantissa, 0, 12), uc(mask)), 12));
    Id twice =
        b.createBinOp(spv::OpShiftRightLogical, u, product, umin(shift, 31));
    return shr(add(twice, uc(1)), 1);
  };
  auto pack = [&](std::initializer_list<uint32_t> widths) {
    uint32_t offset = 0, c = 0;
    for (uint32_t width : widths) {
      Id& word = packed[offset / 32];
      word = insert(offset % 32 ? word : uc(0), fixed(rgba[c++], width),
                    offset % 32, width);
      offset += width;
    }
  };
  switch (key.dest_format) {
    case Tex::k_8_8_8_8:
    case Tex::k_8_8_8_8_A:
    case Tex::k_8_8_8_8_AS_16_16_16_16:
      pack({8, 8, 8, 8});
      break;
    case Tex::k_2_10_10_10:
    case Tex::k_2_10_10_10_AS_16_16_16_16:
      pack({10, 10, 10, 2});
      break;
    case Tex::k_10_11_11:
    case Tex::k_10_11_11_AS_16_16_16_16:
      pack({11, 11, 10});
      break;
    case Tex::k_11_11_10:
    case Tex::k_11_11_10_AS_16_16_16_16:
      pack({10, 11, 11});
      break;
    case Tex::k_16_16_EDRAM:
    case Tex::k_16_16:
      pack({16, 16});
      break;
    case Tex::k_16_16_16_16_EDRAM:
    case Tex::k_16_16_16_16:
      pack({16, 16, 16, 16});
      break;
    case Tex::k_16_16_FLOAT:
    case Tex::k_16_16_16_16_FLOAT:
      for (uint32_t j = 0; j <= key.dest_is_64bpp; ++j) {
        std::vector<Id> pair{rgba[j * 2], rgba[j * 2 + 1]};
        packed[j] = b.createUnaryBuiltinCall(
            u, glsl, GLSLstd450PackHalf2x16,
            b.createCompositeConstruct(b.makeVectorType(f, 2), pair));
      }
      break;
    default:
      for (uint32_t j = 0; j <= key.dest_is_64bpp; ++j) {
        packed[j] = b.createUnaryOp(spv::OpBitcast, u, rgba[j]);
      }
      break;
  }
}

}  // namespace

void EdramDumpShaderKey::SetFullCopy(
    const draw_util::ResolveCopyShaderConstants& constants, bool dest_64bpp) {
  using RT = xenos::ColorRenderTargetFormat;
  using Tex = xenos::TextureFormat;
  using Select = xenos::CopySampleSelect;
  const auto& copy = constants.dest_relative;
  const auto& dest = copy.dest_info;
  const auto select = copy.dest_coordinate_info.copy_sample_select;
  full_copy = 1;
  dest_is_64bpp = dest_64bpp;
  resolve_format = RT(copy.edram_info.format);
  dest_format = Tex(dest.copy_dest_format);
  dest_number = dest.copy_dest_number;
  average_log2 = select == Select::k0123 ? 2 : select >= Select::k01 ? 1 : 0;
  decode_pwl_gamma =
      resolve_format == RT::k_8_8_8_8_GAMMA && copy.edram_info.decode_pwl_gamma;
  unorm10_average =
      average_log2 && average_log2 == uint32_t(copy.edram_info.msaa_samples) &&
      dest_number == xenos::SurfaceNumberFormat::kUnsignedRepeatingFraction &&
      !dest.copy_dest_exp_bias &&
      ((resolve_format == RT::k_8_8_8_8 && dest_format == Tex::k_8_8_8_8) ||
       (resolve_format == RT::k_2_10_10_10 &&
        dest_format == Tex::k_2_10_10_10));
}

std::vector<uint32_t> BuildEdramDumpShaderSpirv(
    EdramDumpShaderKey key, const EdramDumpShaderOptions& options) {
  bool draw_resolution_scaled =
      options.resolution_scale_x > 1 || options.resolution_scale_y > 1;

  if (key.full_copy &&
      (!key.direct_resolve || key.is_depth || draw_resolution_scaled ||
       key.average_log2 + key.resolve_msaa_log2_delta >
           uint32_t(key.msaa_samples) ||
       (key.average_log2 && key.resolve_msaa_log2_delta))) {
    return {};
  }
  std::vector<spv::Id> id_vector_temp;

  SpirvBuilder builder(options.spirv_version,
                       (SpirvShaderTranslator::kSpirvMagicToolId << 16) | 1,
                       nullptr);
  spv::Id ext_inst_glsl_std_450 = builder.import("GLSL.std.450");
  builder.addCapability(spv::CapabilityShader);
  builder.setMemoryModel(spv::AddressingModelLogical, spv::MemoryModelGLSL450);
  builder.setSource(spv::SourceLanguageUnknown, 0);

  spv::Id type_void = builder.makeVoidType();
  spv::Id type_int = builder.makeIntType(32);
  spv::Id type_int2 = builder.makeVectorType(type_int, 2);
  spv::Id type_uint = builder.makeUintType(32);
  spv::Id type_uint2 = builder.makeVectorType(type_uint, 2);
  spv::Id type_uint3 = builder.makeVectorType(type_uint, 3);
  spv::Id type_uint4 = builder.makeVectorType(type_uint, 4);
  spv::Id type_float = builder.makeFloatType(32);
  spv::Id type_bool = builder.makeBoolType();

  // Bindings.
  // Destination buffer - EDRAM in whole samples, or the resolve destination
  // in the 16-byte blocks a direct resolve's runs of pixels store as.
  bool format_is_64bpp = !key.is_depth && xenos::IsColorRenderTargetFormat64bpp(
                                              key.GetColorFormat());
  id_vector_temp.clear();
  id_vector_temp.push_back(builder.makeRuntimeArray(
      key.direct_resolve ? type_uint4
                         : (format_is_64bpp ? type_uint2 : type_uint)));
  // Storage buffers have std430 packing, no padding to 4-component vectors.
  builder.addDecoration(id_vector_temp.back(), spv::DecorationArrayStride,
                        key.direct_resolve
                            ? sizeof(uint32_t) * 4
                            : (sizeof(uint32_t) << uint32_t(format_is_64bpp)));
  spv::Id type_dest = builder.makeStructType(
      id_vector_temp, key.direct_resolve ? "XeResolveDest" : "XeEdram");
  builder.addMemberName(type_dest, 0,
                        key.direct_resolve ? "resolve_dest" : "edram");
  builder.addMemberDecoration(type_dest, 0, spv::DecorationNonReadable);
  builder.addMemberDecoration(type_dest, 0, spv::DecorationOffset, 0);
  // Block since SPIR-V 1.3, but since SPIR-V 1.0 is generated, it's
  // BufferBlock.
  builder.addDecoration(type_dest, spv::DecorationBufferBlock);
  // StorageBuffer since SPIR-V 1.3, but since SPIR-V 1.0 is generated, it's
  // Uniform.
  spv::Id dest_buffer = builder.createVariable(
      spv::NoPrecision, spv::StorageClassUniform, type_dest,
      key.direct_resolve ? "xe_resolve_dest" : "xe_edram");
  builder.addDecoration(dest_buffer, spv::DecorationDescriptorSet,
                        options.descriptor_set_dest);
  builder.addDecoration(dest_buffer, spv::DecorationBinding, 0);
  bool texture_output = key.direct_resolve && key.texture_output;
  spv::Id texture_dest = spv::NoResult;
  if (texture_output) {
    builder.addCapability(spv::Capability::StorageImageWriteWithoutFormat);
    builder.addCapability(spv::Capability::ImageQuery);
    texture_dest = builder.createVariable(
        spv::NoPrecision, spv::StorageClassUniformConstant,
        builder.makeImageType(type_uint, spv::Dim2D, false, false, false, 2,
                              spv::ImageFormatUnknown),
        "xe_resolve_texture");
    builder.addDecoration(texture_dest, spv::DecorationDescriptorSet,
                          options.descriptor_set_dest);
    builder.addDecoration(texture_dest, spv::DecorationBinding, 1);
    builder.addDecoration(texture_dest, spv::DecorationNonReadable);
  }
  spv::Id texture_raw_dest = spv::NoResult;
  if (texture_output && key.is_depth) {
    texture_raw_dest = builder.createVariable(
        spv::NoPrecision, spv::StorageClassUniformConstant,
        builder.makeImageType(type_uint, spv::Dim2D, false, false, false, 2,
                              spv::ImageFormatUnknown),
        "xe_resolve_texture_raw");
    builder.addDecoration(texture_raw_dest, spv::DecorationDescriptorSet,
                          options.descriptor_set_dest);
    builder.addDecoration(texture_raw_dest, spv::DecorationBinding, 2);
    builder.addDecoration(texture_raw_dest, spv::DecorationNonReadable);
  }
  // Color or depth source.
  bool source_is_multisampled = key.msaa_samples != xenos::MsaaSamples::k1X;
  bool source_is_uint;
  if (key.is_depth) {
    source_is_uint = false;
  } else {
    source_is_uint = options.source_is_uint;
  }
  spv::Id source_component_type = source_is_uint ? type_uint : type_float;
  spv::Id source_texture = builder.createVariable(
      spv::NoPrecision, spv::StorageClassUniformConstant,
      builder.makeImageType(source_component_type, spv::Dim2D, false, false,
                            source_is_multisampled, 1, spv::ImageFormatUnknown),
      "xe_edram_dump_source");
  builder.addDecoration(source_texture, spv::DecorationDescriptorSet,
                        options.descriptor_set_source);
  builder.addDecoration(source_texture, spv::DecorationBinding, 0);
  // Stencil source.
  spv::Id source_stencil_texture = spv::NoResult;
  if (key.is_depth) {
    source_stencil_texture = builder.createVariable(
        spv::NoPrecision, spv::StorageClassUniformConstant,
        builder.makeImageType(type_uint, spv::Dim2D, false, false,
                              source_is_multisampled, 1,
                              spv::ImageFormatUnknown),
        "xe_edram_dump_stencil");
    builder.addDecoration(source_stencil_texture, spv::DecorationDescriptorSet,
                          options.descriptor_set_source);
    builder.addDecoration(source_stencil_texture, spv::DecorationBinding, 1);
  }
  // Push constants. The direct resolve ones are declared but unreferenced in
  // the dump shaders, which costs nothing but keeps one layout for both.
  static const char* const kPushConstantNames[] = {
      "pitches",
      "offsets",
      "resolve_edram_info",
      "resolve_coordinate_info",
      "resolve_dest_info",
      "resolve_dest_coordinate_info",
      "resolve_dest_base",
      "resolve_height_div_8",
      "resolve_dispatch_tile",
      "resolve_texture_offset_y",
  };
  static_assert(
      xe::countof(kPushConstantNames) == kEdramDumpShaderPushConstantCount,
      "Every push constant needs a name in the shader");
  id_vector_temp.clear();
  id_vector_temp.reserve(kEdramDumpShaderPushConstantCount);
  for (uint32_t i = 0; i < kEdramDumpShaderPushConstantCount; ++i) {
    id_vector_temp.push_back(type_uint);
  }
  spv::Id type_push_constants =
      builder.makeStructType(id_vector_temp, "XeEdramDumpPushConstants");
  for (uint32_t i = 0; i < kEdramDumpShaderPushConstantCount; ++i) {
    builder.addMemberName(type_push_constants, i, kPushConstantNames[i]);
    builder.addMemberDecoration(type_push_constants, i, spv::DecorationOffset,
                                int(sizeof(uint32_t) * i));
  }
  builder.addDecoration(type_push_constants, spv::DecorationBlock);
  spv::Id push_constants = builder.createVariable(
      spv::NoPrecision, spv::StorageClassPushConstant, type_push_constants,
      "xe_edram_dump_push_constants");

  // gl_GlobalInvocationID input.
  spv::Id input_global_invocation_id =
      builder.createVariable(spv::NoPrecision, spv::StorageClassInput,
                             type_uint3, "gl_GlobalInvocationID");
  builder.addDecoration(input_global_invocation_id, spv::DecorationBuiltIn,
                        static_cast<int>(spv::BuiltIn::GlobalInvocationId));

  // Begin the main function.
  std::vector<spv::Id> main_param_types;
  std::vector<std::vector<spv::Decoration>> main_precisions;
  spv::Block* main_entry;
  spv::Function* main_function =
      builder.makeFunctionEntry(spv::NoPrecision, type_void, "main",
                                main_param_types, main_precisions, &main_entry);

  auto load_push_constant = [&](EdramDumpShaderPushConstant constant) {
    id_vector_temp.clear();
    id_vector_temp.push_back(builder.makeIntConstant(int(constant)));
    return builder.createLoad(
        builder.createAccessChain(spv::StorageClassPushConstant, push_constants,
                                  id_vector_temp),
        spv::NoPrecision);
  };
  auto extract = [&](spv::Id source, uint32_t offset, uint32_t count) {
    return builder.createTriOp(spv::OpBitFieldUExtract, type_uint, source,
                               builder.makeUintConstant(offset),
                               builder.makeUintConstant(count));
  };
  auto shift_left = [&](spv::Id value, uint32_t amount) {
    return builder.createBinOp(spv::OpShiftLeftLogical, type_uint, value,
                               builder.makeUintConstant(amount));
  };
  auto shift_right = [&](spv::Id value, uint32_t amount) {
    return builder.createBinOp(spv::OpShiftRightLogical, type_uint, value,
                               builder.makeUintConstant(amount));
  };
  auto bitwise_and = [&](spv::Id value, uint32_t mask) {
    return builder.createBinOp(spv::OpBitwiseAnd, type_uint, value,
                               builder.makeUintConstant(mask));
  };
  auto bitwise_or = [&](spv::Id a, spv::Id b) {
    return builder.createBinOp(spv::OpBitwiseOr, type_uint, a, b);
  };
  auto add = [&](spv::Id a, spv::Id b) {
    return builder.createBinOp(spv::OpIAdd, type_uint, a, b);
  };
  auto multiply = [&](spv::Id a, spv::Id b) {
    return builder.createBinOp(spv::OpIMul, type_uint, a, b);
  };
  // The scale is a compile-time constant, so this and the group addressing it
  // feeds drop out entirely at 1x.
  auto scale_up = [&](spv::Id value, uint32_t scale) {
    return scale > 1 ? multiply(value, builder.makeUintConstant(scale)) : value;
  };
  auto divide_down = [&](spv::Id value, uint32_t scale) {
    return scale > 1 ? builder.createBinOp(spv::OpUDiv, type_uint, value,
                                           builder.makeUintConstant(scale))
                     : value;
  };
  auto equals = [&](spv::Id value, uint32_t constant) {
    return builder.createBinOp(spv::OpIEqual, type_bool, value,
                               builder.makeUintConstant(constant));
  };

  // For now, as the exact addressing in 64bpp render targets relatively to
  // 32bpp is unknown, treating 64bpp tiles as storing 40x16 samples rather than
  // 80x16 for simplicity of addressing into the texture.

  // Split the destination sample index into the 32bpp tile and the
  // 32bpp-tile-relative sample index.
  // Note that division by non-power-of-two constants will include a 4-cycle
  // 32*32 multiplication on AMD, even though so many bits are not needed for
  // the sample position - however, if an OpUnreachable path is inserted for the
  // case when the position has upper bits set, for some reason, the code for it
  // is not eliminated when compiling the shader for AMD via RenderDoc on
  // Windows, as of June 2022.
  spv::Id global_invocation_id =
      builder.createLoad(input_global_invocation_id, spv::NoPrecision);

  // Loads one source sample and packs it into one or two 32-bit integers, in
  // the render target's own EDRAM bit layout. The only part the dump and the
  // direct resolve share - they address their sources and destinations
  // completely differently.
  auto load_and_pack = [&](spv::Id source_pixel_x, spv::Id source_pixel_y,
                           spv::Id source_sample_id, spv::Id(&packed)[2]) {
    spv::Builder::TextureParameters source_texture_parameters = {};
    source_texture_parameters.sampler =
        builder.createLoad(source_texture, spv::NoPrecision);
    id_vector_temp.clear();
    id_vector_temp.push_back(
        builder.createUnaryOp(spv::OpBitcast, type_int, source_pixel_x));
    id_vector_temp.push_back(
        builder.createUnaryOp(spv::OpBitcast, type_int, source_pixel_y));
    source_texture_parameters.coords =
        builder.createCompositeConstruct(type_int2, id_vector_temp);
    if (source_is_multisampled) {
      source_texture_parameters.sample =
          builder.createUnaryOp(spv::OpBitcast, type_int, source_sample_id);
    } else {
      source_texture_parameters.lod = builder.makeIntConstant(0);
    }
    spv::Id source_vec4 = builder.createTextureCall(
        spv::NoPrecision, builder.makeVectorType(source_component_type, 4),
        false, true, false, false, false, source_texture_parameters,
        spv::ImageOperandsMaskNone);
    if (key.is_depth) {
      source_texture_parameters.sampler =
          builder.createLoad(source_stencil_texture, spv::NoPrecision);
      spv::Id source_stencil = builder.createCompositeExtract(
          builder.createTextureCall(
              spv::NoPrecision, builder.makeVectorType(type_uint, 4), false,
              true, false, false, false, source_texture_parameters,
              spv::ImageOperandsMaskNone),
          type_uint, 0);
      spv::Id source_depth32 =
          builder.createCompositeExtract(source_vec4, type_float, 0);
      switch (key.GetDepthFormat()) {
        case xenos::DepthRenderTargetFormat::kD24S8: {
          // Round to the nearest even integer. This seems to be the correct
          // conversion, adding +0.5 and rounding towards zero results in red
          // instead of black in the 4D5307E6 clear shader.
          packed[0] = builder.createUnaryOp(
              spv::OpConvertFToU, type_uint,
              builder.createUnaryBuiltinCall(
                  type_float, ext_inst_glsl_std_450, GLSLstd450RoundEven,
                  builder.createBinOp(
                      spv::OpFMul, type_float, source_depth32,
                      builder.makeFloatConstant(float(0xFFFFFF)))));
        } break;
        case xenos::DepthRenderTargetFormat::kD24FS8: {
          packed[0] = SpirvShaderTranslator::PreClampedDepthTo20e4(
              builder, source_depth32,
              !options.depth_float24_convert_in_pixel_shader &&
                  options.depth_float24_round,
              true, ext_inst_glsl_std_450);
        } break;
      }
      packed[0] = builder.createQuadOp(
          spv::OpBitFieldInsert, type_uint, source_stencil, packed[0],
          builder.makeUintConstant(8), builder.makeUintConstant(24));
    } else {
      switch (key.GetColorFormat()) {
        case xenos::ColorRenderTargetFormat::k_8_8_8_8:
        case xenos::ColorRenderTargetFormat::k_8_8_8_8_GAMMA: {
          // k_8_8_8_8_GAMMA is stored as linear in the unorm16 host render
          // target, so encode RGB linear -> gamma before packing (alpha stays
          // linear). Reaching the gamma resource format implies
          // gamma_render_target_as_unorm16.
          bool is_gamma = key.GetColorFormat() ==
                          xenos::ColorRenderTargetFormat::k_8_8_8_8_GAMMA;
          spv::Id unorm_round_offset = builder.makeFloatConstant(0.5f);
          spv::Id unorm_scale = builder.makeFloatConstant(255.0f);
          spv::Id source_red =
              builder.createCompositeExtract(source_vec4, type_float, 0);
          if (is_gamma) {
            source_red = SpirvShaderTranslator::LinearToPWLGamma(
                &builder, source_red, true, ext_inst_glsl_std_450);
          }
          packed[0] = builder.createUnaryOp(
              spv::OpConvertFToU, type_uint,
              builder.createBinOp(spv::OpFAdd, type_float,
                                  builder.createBinOp(spv::OpFMul, type_float,
                                                      source_red, unorm_scale),
                                  unorm_round_offset));
          spv::Id component_width = builder.makeUintConstant(8);
          for (uint32_t i = 1; i < 4; ++i) {
            spv::Id source_component =
                builder.createCompositeExtract(source_vec4, type_float, i);
            if (is_gamma && i < 3) {
              source_component = SpirvShaderTranslator::LinearToPWLGamma(
                  &builder, source_component, true, ext_inst_glsl_std_450);
            }
            packed[0] = builder.createQuadOp(
                spv::OpBitFieldInsert, type_uint, packed[0],
                builder.createUnaryOp(
                    spv::OpConvertFToU, type_uint,
                    builder.createBinOp(
                        spv::OpFAdd, type_float,
                        builder.createBinOp(spv::OpFMul, type_float,
                                            source_component, unorm_scale),
                        unorm_round_offset)),
                builder.makeUintConstant(8 * i), component_width);
          }
        } break;
        case xenos::ColorRenderTargetFormat::k_2_10_10_10:
        case xenos::ColorRenderTargetFormat::k_2_10_10_10_AS_10_10_10_10: {
          spv::Id unorm_round_offset = builder.makeFloatConstant(0.5f);
          spv::Id unorm_scale_rgb = builder.makeFloatConstant(1023.0f);
          packed[0] = builder.createUnaryOp(
              spv::OpConvertFToU, type_uint,
              builder.createBinOp(
                  spv::OpFAdd, type_float,
                  builder.createBinOp(spv::OpFMul, type_float,
                                      builder.createCompositeExtract(
                                          source_vec4, type_float, 0),
                                      unorm_scale_rgb),
                  unorm_round_offset));
          spv::Id width_rgb = builder.makeUintConstant(10);
          spv::Id unorm_scale_a = builder.makeFloatConstant(3.0f);
          spv::Id width_a = builder.makeUintConstant(2);
          for (uint32_t i = 1; i < 4; ++i) {
            packed[0] = builder.createQuadOp(
                spv::OpBitFieldInsert, type_uint, packed[0],
                builder.createUnaryOp(
                    spv::OpConvertFToU, type_uint,
                    builder.createBinOp(
                        spv::OpFAdd, type_float,
                        builder.createBinOp(
                            spv::OpFMul, type_float,
                            builder.createCompositeExtract(source_vec4,
                                                           type_float, i),
                            i == 3 ? unorm_scale_a : unorm_scale_rgb),
                        unorm_round_offset)),
                builder.makeUintConstant(10 * i), i == 3 ? width_a : width_rgb);
          }
        } break;
        case xenos::ColorRenderTargetFormat::k_2_10_10_10_FLOAT:
        case xenos::ColorRenderTargetFormat::
            k_2_10_10_10_FLOAT_AS_16_16_16_16: {
          // Float16 has a wider range for both color and alpha, also NaNs -
          // clamp and convert.
          spv::Id components[4];
          for (uint32_t i = 0; i < 4; ++i) {
            components[i] =
                builder.createCompositeExtract(source_vec4, type_float, i);
          }
          packed[0] = SpirvShaderTranslator::ColorTo7e3Packed(
              builder, components, 4,
              key.GetColorFormat() == xenos::ColorRenderTargetFormat::
                                          k_2_10_10_10_FLOAT_AS_16_16_16_16,
              ext_inst_glsl_std_450);
        } break;
        case xenos::ColorRenderTargetFormat::k_16_16:
        case xenos::ColorRenderTargetFormat::k_16_16_16_16:
        case xenos::ColorRenderTargetFormat::k_16_16_FLOAT:
        case xenos::ColorRenderTargetFormat::k_16_16_16_16_FLOAT: {
          // All 64bpp formats, and all 16 bits per component formats, are
          // represented as integers in ownership transfer for safe handling of
          // NaN encodings and -32768 / -32767.
          // TODO(Triang3l): Handle the case when that's not true (no
          // multisampled sampled images, no 16-bit UNORM, no cross-packing
          // 32bpp aliasing on a portability subset device or a 64bpp format
          // where that wouldn't help anyway).
          spv::Id component_offset_width = builder.makeUintConstant(16);
          for (uint32_t i = 0; i <= uint32_t(format_is_64bpp); ++i) {
            packed[i] = builder.createQuadOp(
                spv::OpBitFieldInsert, type_uint,
                builder.createCompositeExtract(source_vec4, type_uint, 2 * i),
                builder.createCompositeExtract(source_vec4, type_uint,
                                               2 * i + 1),
                component_offset_width, component_offset_width);
          }
        } break;
        // Float32 is transferred as uint32 to preserve NaN encodings. However,
        // multisampled sampled image support is optional in Vulkan.
        case xenos::ColorRenderTargetFormat::k_32_FLOAT:
        case xenos::ColorRenderTargetFormat::k_32_32_FLOAT: {
          for (uint32_t i = 0; i <= uint32_t(format_is_64bpp); ++i) {
            spv::Id& packed_ref = packed[i];
            packed_ref = builder.createCompositeExtract(
                source_vec4, source_component_type, i);
            if (!source_is_uint) {
              packed_ref =
                  builder.createUnaryOp(spv::OpBitcast, type_uint, packed_ref);
            }
          }
        } break;
      }
    }
  };

  // Tile geometry and the per-dispatch constants, shared by both paths.
  // native_layout means the destination - the EDRAM buffer when dumping, the
  // resolve destination when resolving directly - is the plain 1x1 layout,
  // which is what a fully native resolve writes whatever the draw scale is.
  uint32_t layout_scale_x = key.native_layout ? 1 : options.resolution_scale_x;
  uint32_t layout_scale_y = key.native_layout ? 1 : options.resolution_scale_y;
  // Whether the destination is the group-packed resolution-scaled layout, the
  // host bytes of a guest block packed together after it.
  bool dest_scaled = !key.native_layout && draw_resolution_scaled;
  uint32_t tile_width =
      (xenos::kEdramTileWidthSamples >> uint32_t(format_is_64bpp)) *
      layout_scale_x;
  uint32_t tile_height = xenos::kEdramTileHeightSamples * layout_scale_y;
  spv::Id const_tile_width = builder.makeUintConstant(tile_width);
  spv::Id const_tile_height = builder.makeUintConstant(tile_height);
  spv::Id const_uint_0 = builder.makeUintConstant(0);
  spv::Id const_edram_pitch_tiles_bits =
      builder.makeUintConstant(xenos::kEdramPitchTilesBits);
  spv::Id const_edram_base_tiles_bits_plus_2 =
      builder.makeUintConstant(xenos::kEdramBaseTilesBits + 2);
  spv::Id pitches_constant =
      load_push_constant(kEdramDumpShaderPushConstantPitches);
  spv::Id offsets_constant =
      load_push_constant(kEdramDumpShaderPushConstantOffsets);

  if (!key.direct_resolve) {
    spv::Id rectangle_sample_x =
        builder.createCompositeExtract(global_invocation_id, type_uint, 0);
    spv::Id rectangle_tile_index_x = builder.createBinOp(
        spv::OpUDiv, type_uint, rectangle_sample_x, const_tile_width);
    spv::Id tile_sample_x = builder.createBinOp(
        spv::OpUMod, type_uint, rectangle_sample_x, const_tile_width);
    spv::Id rectangle_sample_y =
        builder.createCompositeExtract(global_invocation_id, type_uint, 1);
    spv::Id rectangle_tile_index_y = builder.createBinOp(
        spv::OpUDiv, type_uint, rectangle_sample_y, const_tile_height);
    spv::Id tile_sample_y = builder.createBinOp(
        spv::OpUMod, type_uint, rectangle_sample_y, const_tile_height);

    // Get the tile index in the EDRAM relative to the dump rectangle base tile.
    spv::Id dest_pitch_tiles = builder.createTriOp(
        spv::OpBitFieldUExtract, type_uint, pitches_constant, const_uint_0,
        const_edram_pitch_tiles_bits);
    spv::Id rectangle_tile_index = builder.createBinOp(
        spv::OpIAdd, type_uint,
        builder.createBinOp(spv::OpIMul, type_uint, dest_pitch_tiles,
                            rectangle_tile_index_y),
        rectangle_tile_index_x);
    // Add the base tile in the dispatch to the dispatch-local tile index, not
    // wrapping yet so in case of a wraparound, the address relative to the base
    // in the image after subtraction of the base won't be negative.
    spv::Id edram_tile_index_non_wrapped = builder.createBinOp(
        spv::OpIAdd, type_uint,
        builder.createTriOp(spv::OpBitFieldUExtract, type_uint,
                            offsets_constant, const_uint_0,
                            const_edram_base_tiles_bits_plus_2),
        rectangle_tile_index);

    // Combine the tile sample index and the tile index, wrapping the tile
    // addressing, into the EDRAM sample index. A direct resolve never touches
    // EDRAM - and the depth column swap below would only be undone again by the
    // resolve copy's own addressing, so it drops out entirely.
    spv::Id edram_sample_address = spv::NoResult;
    {
      edram_sample_address = builder.createBinOp(
          spv::OpIAdd, type_uint,
          builder.createBinOp(
              spv::OpIMul, type_uint,
              builder.makeUintConstant(tile_width * tile_height),
              builder.createBinOp(
                  spv::OpBitwiseAnd, type_uint, edram_tile_index_non_wrapped,
                  builder.makeUintConstant(xenos::kEdramTileCount - 1))),
          builder.createBinOp(
              spv::OpIAdd, type_uint,
              builder.createBinOp(spv::OpIMul, type_uint, const_tile_width,
                                  tile_sample_y),
              tile_sample_x));
      if (key.is_depth) {
        // Swap 40-sample columns in the depth buffer in the destination address
        // to get the final address of the sample in the EDRAM.
        uint32_t tile_width_half = tile_width >> 1;
        edram_sample_address = builder.createUnaryOp(
            spv::OpBitcast, type_uint,
            builder.createBinOp(
                spv::OpIAdd, type_int,
                builder.createUnaryOp(spv::OpBitcast, type_int,
                                      edram_sample_address),
                builder.createTriOp(
                    spv::OpSelect, type_int,
                    builder.createBinOp(
                        spv::OpULessThan, builder.makeBoolType(), tile_sample_x,
                        builder.makeUintConstant(tile_width_half)),
                    builder.makeIntConstant(int32_t(tile_width_half)),
                    builder.makeIntConstant(-int32_t(tile_width_half)))));
      }
    }

    // Get the linear tile index within the source texture.
    spv::Id source_tile_index = builder.createBinOp(
        spv::OpISub, type_uint, edram_tile_index_non_wrapped,
        builder.createTriOp(
            spv::OpBitFieldUExtract, type_uint, offsets_constant,
            const_edram_base_tiles_bits_plus_2,
            builder.makeUintConstant(xenos::kEdramBaseTilesBits)));
    // Split the linear tile index in the source texture into X and Y in tiles.
    spv::Id source_pitch_tiles = builder.createTriOp(
        spv::OpBitFieldUExtract, type_uint, pitches_constant,
        const_edram_pitch_tiles_bits, const_edram_pitch_tiles_bits);
    spv::Id source_tile_index_y = builder.createBinOp(
        spv::OpUDiv, type_uint, source_tile_index, source_pitch_tiles);
    spv::Id source_tile_index_x = builder.createBinOp(
        spv::OpUMod, type_uint, source_tile_index, source_pitch_tiles);
    // Combine the source tile offset and the sample index within the tile.
    spv::Id source_sample_x = builder.createBinOp(
        spv::OpIAdd, type_uint,
        builder.createBinOp(spv::OpIMul, type_uint, const_tile_width,
                            source_tile_index_x),
        tile_sample_x);
    spv::Id source_sample_y = builder.createBinOp(
        spv::OpIAdd, type_uint,
        builder.createBinOp(spv::OpIMul, type_uint, const_tile_height,
                            source_tile_index_y),
        tile_sample_y);
    // Get the source pixel coordinate and the sample index within the pixel.
    spv::Id source_pixel_x = source_sample_x, source_pixel_y = source_sample_y;
    spv::Id source_sample_id = spv::NoResult;
    if (source_is_multisampled) {
      // source_sample_x/y hold the canonical sample coordinates within the
      // EDRAM layout, with the subpixel offsets of the single sampled view
      // when the layout is scaled. With a native source and a scaled layout,
      // all the scaled sample slots covering one guest sample receive its
      // value.
      bool source_scaled = !key.source_scale_native;
      uint32_t source_scale_x = source_scaled ? layout_scale_x : 1;
      uint32_t source_scale_y = source_scaled ? layout_scale_y : 1;
      CanonicalSampleCoords canonical;
      canonical.u_guest = source_sample_x;
      canonical.v_guest = source_sample_y;
      canonical.sub_x = spv::NoResult;
      canonical.sub_y = spv::NoResult;
      if (layout_scale_x > 1) {
        spv::Id const_layout_scale_x = builder.makeUintConstant(layout_scale_x);
        canonical.u_guest = builder.createBinOp(
            spv::OpUDiv, type_uint, source_sample_x, const_layout_scale_x);
        if (source_scale_x > 1) {
          canonical.sub_x = builder.createBinOp(
              spv::OpUMod, type_uint, source_sample_x, const_layout_scale_x);
        }
      }
      if (layout_scale_y > 1) {
        spv::Id const_layout_scale_y = builder.makeUintConstant(layout_scale_y);
        canonical.v_guest = builder.createBinOp(
            spv::OpUDiv, type_uint, source_sample_y, const_layout_scale_y);
        if (source_scale_y > 1) {
          canonical.sub_y = builder.createBinOp(
              spv::OpUMod, type_uint, source_sample_y, const_layout_scale_y);
        }
      }
      DecanonicalizeSample(builder, type_uint, key.msaa_samples,
                           options.msaa_2x_attachments_supported, canonical,
                           source_scale_x, source_scale_y, source_pixel_x,
                           source_pixel_y, source_sample_id);
    } else if (key.source_scale_native && dest_scaled) {
      // Native single sampled source dumped to the scaled EDRAM layout.
      // Duplicate each pixel into all the scaled sample slots covering it.
      source_pixel_x = builder.createBinOp(
          spv::OpUDiv, type_uint, source_pixel_x,
          builder.makeUintConstant(options.resolution_scale_x));
      source_pixel_y = builder.createBinOp(
          spv::OpUDiv, type_uint, source_pixel_y,
          builder.makeUintConstant(options.resolution_scale_y));
    }

    spv::Id packed[2] = {};
    load_and_pack(source_pixel_x, source_pixel_y, source_sample_id, packed);
    // Write the packed value to the EDRAM buffer.
    spv::Id store_value = packed[0];
    if (format_is_64bpp) {
      id_vector_temp.clear();
      id_vector_temp.push_back(packed[0]);
      id_vector_temp.push_back(packed[1]);
      store_value =
          builder.createCompositeConstruct(type_uint2, id_vector_temp);
    }
    id_vector_temp.clear();
    // The only SSBO structure member.
    id_vector_temp.push_back(builder.makeIntConstant(0));
    id_vector_temp.push_back(
        builder.createUnaryOp(spv::OpBitcast, type_int, edram_sample_address));
    // StorageBuffer since SPIR-V 1.3, but since SPIR-V 1.0 is generated, it's
    // Uniform.
    builder.createStore(store_value,
                        builder.createAccessChain(spv::StorageClassUniform,
                                                  dest_buffer, id_vector_temp));
  } else {
    // One thread writes a run of destination pixels, the run being what the
    // guest texture layout stores contiguously - so the loads land on
    // consecutive source texels and the stores are whole 16-byte blocks,
    // rather than one scattered dword per invocation.
    bool dest_64bpp = key.full_copy ? key.dest_is_64bpp : format_is_64bpp;
    uint32_t pixels_per_store =
        kEdramDumpShaderResolvePixelsPerStore >> uint32_t(dest_64bpp);
    uint32_t pixels_per_thread = key.full_copy
                                     ? kEdramDumpShaderFullCopyPixelsPerThread
                                     : pixels_per_store * 2;

    spv::Id resolve_edram_info =
        load_push_constant(kEdramDumpShaderPushConstantResolveEdramInfo);
    spv::Id resolve_coordinate_info =
        load_push_constant(kEdramDumpShaderPushConstantResolveCoordinateInfo);
    spv::Id resolve_dest_info =
        load_push_constant(kEdramDumpShaderPushConstantResolveDestInfo);
    spv::Id resolve_dest_coordinate_info = load_push_constant(
        kEdramDumpShaderPushConstantResolveDestCoordinateInfo);

    // Where this thread's run of pixels is. The dispatch covers one tile
    // rectangle of one render target's ownership, so the tile it starts at
    // comes in rather than being divided back out of a linear index.
    const auto resolve_msaa = xenos::MsaaSamples(
        uint32_t(key.msaa_samples) - key.resolve_msaa_log2_delta);
    uint32_t msaa_x_log2 = uint32_t(resolve_msaa >= xenos::MsaaSamples::k4X);
    uint32_t msaa_y_log2 = uint32_t(resolve_msaa >= xenos::MsaaSamples::k2X);
    uint32_t tile_pixels_x = tile_width >> msaa_x_log2;
    uint32_t tile_pixels_y = tile_height >> msaa_y_log2;
    spv::Id dispatch_tile =
        load_push_constant(kEdramDumpShaderPushConstantResolveDispatchTile);
    spv::Id run_x = multiply(
        builder.createCompositeExtract(global_invocation_id, type_uint, 0),
        builder.makeUintConstant(pixels_per_thread));
    spv::Id run_y =
        builder.createCompositeExtract(global_invocation_id, type_uint, 1);

    // The tile this run falls in, and its position within it. A run never
    // crosses a tile edge - the tile is a whole number of runs wide and the
    // dispatch starts on a tile boundary. Neither axis can be reduced to a
    // shift and a mask: tiles aren't a power of two pixels wide, and an odd
    // resolution scale makes them not a power of two tall either. Both counts
    // are compile-time constants, so this is a shift and a mask again wherever
    // it can be.
    spv::Id run_tile_x = builder.createBinOp(
        spv::OpUDiv, type_uint, run_x, builder.makeUintConstant(tile_pixels_x));
    spv::Id run_tile_y = builder.createBinOp(
        spv::OpUDiv, type_uint, run_y, builder.makeUintConstant(tile_pixels_y));
    spv::Id tile_x =
        add(extract(dispatch_tile, 0, xenos::kEdramPitchTilesBits), run_tile_x);
    spv::Id tile_y = add(extract(dispatch_tile, xenos::kEdramPitchTilesBits,
                                 xenos::kEdramPitchTilesBits),
                         run_tile_y);
    spv::Id pixel_in_tile_x = builder.createBinOp(
        spv::OpUMod, type_uint, run_x, builder.makeUintConstant(tile_pixels_x));
    spv::Id pixel_in_tile_y = builder.createBinOp(
        spv::OpUMod, type_uint, run_y, builder.makeUintConstant(tile_pixels_y));

    // The destination pixel, relative to the resolve rectangle. The first tile
    // starts before it when the rectangle is offset within the tile, and those
    // pixels wrap around to fail the width comparison.
    // dest_x/dest_y are host pixels because the tile geometry above is, so
    // every guest-pixel quantity they're compared or combined with is scaled.
    spv::Id resolve_offset_x =
        scale_up(shift_left(extract(resolve_coordinate_info,
                                    kResolveCoordinateInfoOffsetXShift, 4),
                            xenos::kResolveAlignmentPixelsLog2),
                 layout_scale_x);
    spv::Id resolve_offset_y =
        scale_up(shift_left(extract(resolve_coordinate_info,
                                    kResolveCoordinateInfoOffsetYShift, 1),
                            xenos::kResolveAlignmentPixelsLog2),
                 layout_scale_y);
    spv::Id dest_x = builder.createBinOp(
        spv::OpISub, type_uint,
        add(multiply(tile_x, builder.makeUintConstant(tile_pixels_x)),
            pixel_in_tile_x),
        resolve_offset_x);
    spv::Id dest_y = builder.createBinOp(
        spv::OpISub, type_uint,
        add(multiply(tile_y, builder.makeUintConstant(tile_pixels_y)),
            pixel_in_tile_y),
        resolve_offset_y);
    spv::Id write_condition = builder.createBinOp(
        spv::OpLogicalAnd, type_bool,
        builder.createBinOp(
            spv::OpULessThan, type_bool, dest_x,
            scale_up(shift_left(extract(resolve_coordinate_info,
                                        kResolveCoordinateInfoWidthShift,
                                        kResolveCoordinateInfoWidthBits),
                                xenos::kResolveAlignmentPixelsLog2),
                     layout_scale_x)),
        builder.createBinOp(
            spv::OpULessThan, type_bool, dest_y,
            scale_up(
                shift_left(load_push_constant(
                               kEdramDumpShaderPushConstantResolveHeightDiv8),
                           xenos::kResolveAlignmentPixelsLog2),
                layout_scale_y)));

    // The half-pixel offset fill hack, which the scaled copy shaders apply and
    // a direct resolve has to reproduce: the first surely covered host column
    // and row are stretched into the gap the D3D9 half-pixel offset leaves on
    // the left and top sides of the resolve area. Expressed as a bias on the
    // source position, since the destination position is what's covered - and
    // the band is at most half the scale wide, so only the first few pixels of
    // a run can fall in it.
    uint32_t fill_extent_x = dest_scaled ? layout_scale_x >> 1 : 0;
    uint32_t fill_extent_y = dest_scaled ? layout_scale_y >> 1 : 0;
    spv::Id fill_bias_y = spv::NoResult;
    std::vector<spv::Id> fill_bias_x(fill_extent_x);
    if (fill_extent_x || fill_extent_y) {
      spv::Id fill_enabled = builder.createBinOp(
          spv::OpINotEqual, type_bool,
          bitwise_and(resolve_edram_info,
                      uint32_t(1) << kResolveEdramInfoFillHalfPixelOffsetShift),
          const_uint_0);
      // How far past a destination coordinate the fill source sits, 0 outside
      // the band. Unwritten pixels wrap around to huge values, which take the
      // same zero branch as anything past it.
      auto fill_bias = [&](spv::Id dest_coordinate, uint32_t fill_extent) {
        spv::Id fill_offset = builder.createTriOp(
            spv::OpSelect, type_uint, fill_enabled,
            builder.makeUintConstant(fill_extent), const_uint_0);
        return builder.createTriOp(
            spv::OpSelect, type_uint,
            builder.createBinOp(spv::OpULessThan, type_bool, dest_coordinate,
                                fill_offset),
            builder.createBinOp(spv::OpISub, type_uint, fill_offset,
                                dest_coordinate),
            const_uint_0);
      };
      if (fill_extent_y) {
        fill_bias_y = fill_bias(dest_y, fill_extent_y);
      }
      for (uint32_t i = 0; i < fill_extent_x; ++i) {
        fill_bias_x[i] =
            fill_bias(i ? add(dest_x, builder.makeUintConstant(i)) : dest_x,
                      fill_extent_x);
      }
    }

    spv::Id sample_select =
        extract(resolve_dest_coordinate_info,
                kResolveDestCoordinateInfoSampleSelectShift, 3);
    if (key.average_log2) {
      sample_select = builder.createTriOp(
          spv::OpSelect, type_uint,
          equals(sample_select, uint32_t(xenos::CopySampleSelect::k23)),
          builder.makeUintConstant(2), const_uint_0);
    }
    // The same tile within the source render target, which has its own base
    // and pitch. The dispatch's first tile comes in non-wrapped, so a tail
    // wrapped around the end of EDRAM or a render target in the next period
    // is addressed like in a dump.
    spv::Id source_tile_index = add(
        builder.createBinOp(
            spv::OpISub, type_uint,
            extract(offsets_constant, 0, xenos::kEdramBaseTilesBits + 2),
            extract(offsets_constant, xenos::kEdramBaseTilesBits + 2,
                    xenos::kEdramBaseTilesBits)),
        add(multiply(extract(pitches_constant, 0, xenos::kEdramPitchTilesBits),
                     run_tile_y),
            run_tile_x));
    spv::Id source_pitch_tiles = builder.createTriOp(
        spv::OpBitFieldUExtract, type_uint, pitches_constant,
        const_edram_pitch_tiles_bits, const_edram_pitch_tiles_bits);

    spv::Id source_pixel_x = add(
        multiply(builder.makeUintConstant(tile_pixels_x),
                 builder.createBinOp(spv::OpUMod, type_uint, source_tile_index,
                                     source_pitch_tiles)),
        pixel_in_tile_x);
    spv::Id source_pixel_y = add(
        multiply(builder.makeUintConstant(tile_pixels_y),
                 builder.createBinOp(spv::OpUDiv, type_uint, source_tile_index,
                                     source_pitch_tiles)),
        pixel_in_tile_y);
    if (fill_bias_y != spv::NoResult) {
      source_pixel_y = add(source_pixel_y, fill_bias_y);
    }
    // A native render target feeding a scaled destination has one texel per
    // guest pixel, so every host pixel covering it reads the same one. X is
    // divided per pixel of the run below, after the run offset is added.
    bool source_native_in_scaled_dest = key.source_scale_native && dest_scaled;
    if (source_native_in_scaled_dest) {
      source_pixel_y = divide_down(source_pixel_y, options.resolution_scale_y);
    }
    spv::Id source_sample_id = spv::NoResult;
    spv::Id alternate_sample_id = spv::NoResult;
    if (key.resolve_msaa_log2_delta) {
      assert_false(dest_scaled);
      bool resolve_1x = resolve_msaa == xenos::MsaaSamples::k1X;
      spv::Id row_bit = spv::NoResult;
      if (resolve_1x) {
        row_bit = bitwise_and(source_pixel_y, 2);
        source_pixel_y = builder.createQuadOp(
            spv::OpBitFieldInsert, type_uint, source_pixel_y,
            shift_right(source_pixel_y, 2), builder.makeUintConstant(1),
            builder.makeUintConstant(31));
      }
      if (key.msaa_samples == xenos::MsaaSamples::k4X) {
        source_pixel_x = shift_right(source_pixel_x, 1);
        source_sample_id = resolve_1x ? row_bit : bitwise_and(sample_select, 1);
        alternate_sample_id = bitwise_or(
            source_sample_id, builder.makeUintConstant(resolve_1x ? 1 : 2));
      } else {
        source_pixel_x = bitwise_or(source_pixel_x, row_bit);
        source_sample_id = builder.makeUintConstant(
            draw_util::GetD3D10SampleIndexForGuest2xMSAA(
                0, options.msaa_2x_attachments_supported));
        alternate_sample_id = builder.makeUintConstant(
            draw_util::GetD3D10SampleIndexForGuest2xMSAA(
                1, options.msaa_2x_attachments_supported));
      }
    } else if (source_is_multisampled) {
      if (key.msaa_samples >= xenos::MsaaSamples::k4X) {
        // The guest 4x sample numbering matches the host one, bit 0 horizontal
        // and bit 1 vertical, so the selected sample passes through.
        source_sample_id = bitwise_and(sample_select, 3);
      } else {
        // 2x MSAA source texture sample index - convert from the guest to the
        // Vulkan standard sample locations.
        source_sample_id = builder.createTriOp(
            spv::OpSelect, type_uint,
            builder.createBinOp(spv::OpINotEqual, type_bool,
                                bitwise_and(sample_select, 1), const_uint_0),
            builder.makeUintConstant(
                draw_util::GetD3D10SampleIndexForGuest2xMSAA(
                    1, options.msaa_2x_attachments_supported)),
            builder.makeUintConstant(
                draw_util::GetD3D10SampleIndexForGuest2xMSAA(
                    0, options.msaa_2x_attachments_supported)));
      }
    }

    SpirvBuilder::IfBuilder if_write(write_condition,
                                     spv::SelectionControlMaskNone, builder);

    spv::Id bias = spv::NoResult, full_swap = spv::NoResult;
    if (key.full_copy) {
      spv::Id exponent = builder.createTriOp(
          spv::OpBitFieldSExtract, type_int,
          builder.createUnaryOp(spv::OpBitcast, type_int, resolve_dest_info),
          builder.makeUintConstant(16), builder.makeUintConstant(6));
      bias = builder.createUnaryOp(
          spv::OpBitcast, type_float,
          shift_left(
              add(builder.createUnaryOp(spv::OpBitcast, type_uint, exponent),
                  builder.makeUintConstant(127)),
              23));
      full_swap = builder.createBinOp(
          spv::OpINotEqual, type_bool,
          bitwise_and(resolve_dest_info, 1u << kResolveDestInfoSwapShift),
          const_uint_0);
    }

    // Dense dwords - one per pixel at 32bpp, two at 64bpp - so that four of
    // them are exactly one 16-byte store either way.
    uint32_t dwords_per_pixel = uint32_t(dest_64bpp) + 1;
    std::vector<spv::Id> run_packed(size_t(pixels_per_thread) *
                                    dwords_per_pixel);
    for (uint32_t i = 0; i < pixels_per_thread; ++i) {
      uint32_t dx = i;
      spv::Id sample_id = source_sample_id;
      if (key.resolve_msaa_log2_delta) {
        dx = key.msaa_samples == xenos::MsaaSamples::k4X
                 ? ((i >> 2) << 1) | (i & 1)
                 : i & ~2u;
        if (i & 2) {
          sample_id = alternate_sample_id;
        }
      }
      spv::Id pixel_x = dx ? add(source_pixel_x, builder.makeUintConstant(dx))
                           : source_pixel_x;
      if (i < fill_extent_x) {
        pixel_x = add(pixel_x, fill_bias_x[i]);
      }
      if (source_native_in_scaled_dest) {
        pixel_x = divide_down(pixel_x, options.resolution_scale_x);
      }
      spv::Id samples[4][2] = {};
      load_and_pack(pixel_x, source_pixel_y, sample_id, samples[0]);
      spv::Id* pixel = &run_packed[i * dwords_per_pixel];
      if (key.full_copy) {
        for (uint32_t s = 1; s < (1u << key.average_log2); ++s) {
          spv::Id next =
              key.msaa_samples == xenos::MsaaSamples::k2X
                  ? builder.makeUintConstant(
                        draw_util::GetD3D10SampleIndexForGuest2xMSAA(
                            1, options.msaa_2x_attachments_supported))
                  : bitwise_or(sample_id, builder.makeUintConstant(s));
          load_and_pack(pixel_x, source_pixel_y, next, samples[s]);
        }
        ConvertResolvePixel(builder, ext_inst_glsl_std_450, key, samples, bias,
                            full_swap, pixel);
      } else {
        for (uint32_t j = 0; j < dwords_per_pixel; ++j) {
          pixel[j] = samples[0][j];
        }
      }
    }

    spv::Id dest_swap = spv::NoResult, swap_8888 = spv::NoResult;
    spv::Id swap_2101010 = spv::NoResult, swap_64bpp = spv::NoResult;
    if (!key.full_copy) {
      // Red/blue swap, keyed on the resolve's format rather than the render
      // target's - the round trip packs in the render target's layout and swaps
      // in the resolve's, and the two differ when a surface is being aliased.
      dest_swap = builder.createBinOp(
          spv::OpINotEqual, type_bool,
          bitwise_and(resolve_dest_info, uint32_t(1)
                                             << kResolveDestInfoSwapShift),
          const_uint_0);
      spv::Id edram_format =
          extract(resolve_edram_info, kResolveEdramInfoFormatShift,
                  xenos::kRenderTargetFormatBits);
      auto format_is =
          [&](std::initializer_list<xenos::ColorRenderTargetFormat> formats) {
            spv::Id result = spv::NoResult;
            for (xenos::ColorRenderTargetFormat format : formats) {
              spv::Id is_format = equals(edram_format, uint32_t(format));
              result = result == spv::NoResult
                           ? is_format
                           : builder.createBinOp(spv::OpLogicalOr, type_bool,
                                                 result, is_format);
            }
            return result;
          };
      swap_8888 = format_is({xenos::ColorRenderTargetFormat::k_8_8_8_8,
                             xenos::ColorRenderTargetFormat::k_8_8_8_8_GAMMA});
      swap_2101010 = format_is(
          {xenos::ColorRenderTargetFormat::k_2_10_10_10,
           xenos::ColorRenderTargetFormat::k_2_10_10_10_FLOAT,
           xenos::ColorRenderTargetFormat::k_2_10_10_10_AS_10_10_10_10,
           xenos::ColorRenderTargetFormat::k_2_10_10_10_FLOAT_AS_16_16_16_16});
      swap_64bpp = builder.createBinOp(
          spv::OpLogicalAnd, type_bool, dest_swap,
          format_is({xenos::ColorRenderTargetFormat::k_16_16_16_16,
                     xenos::ColorRenderTargetFormat::k_16_16_16_16_FLOAT}));
    }
    // XeEndianSwap64, neither of which handles 8in128, so no invocation ever
    // needs a neighbour's dwords.
    spv::Id endian = extract(resolve_dest_info, 0, kResolveDestInfoEndianBits);
    spv::Id is_8in64 = equals(endian, uint32_t(xenos::Endian128::k8in64));
    if (dest_64bpp) {
      // XeEndianSwap64 exchanges the dwords for 8in64, then swaps as 8in32.
      endian = builder.createTriOp(
          spv::OpSelect, type_uint, is_8in64,
          builder.makeUintConstant(uint32_t(xenos::Endian128::k8in32)), endian);
    }
    // XeEndianSwap32.
    spv::Id endian_is_8in32 =
        equals(endian, uint32_t(xenos::Endian128::k8in32));
    spv::Id swap_bytes_in_16 = builder.createBinOp(
        spv::OpLogicalOr, type_bool,
        equals(endian, uint32_t(xenos::Endian128::k8in16)), endian_is_8in32);
    spv::Id swap_halves_in_32 = builder.createBinOp(
        spv::OpLogicalOr, type_bool, endian_is_8in32,
        equals(endian, uint32_t(xenos::Endian128::k16in32)));

    std::vector<spv::Id> texture_texels(texture_output ? run_packed.size()
                                                       : 0);
    for (uint32_t i = 0; i < pixels_per_thread; ++i) {
      spv::Id* pixel = &run_packed[i * dwords_per_pixel];
      if (!key.full_copy && !dest_64bpp) {
        // XeResolveSwapRedBlue_8_8_8_8 / XeResolveSwapRedBlue_2_10_10_10.
        spv::Id swapped_8888 =
            bitwise_or(bitwise_or(bitwise_and(pixel[0], ~uint32_t(0xFF00FF)),
                                  shift_left(bitwise_and(pixel[0], 0xFF), 16)),
                       bitwise_and(shift_right(pixel[0], 16), 0xFF));
        spv::Id swapped_2101010 =
            bitwise_or(bitwise_or(bitwise_and(pixel[0], ~uint32_t(0x3FF003FF)),
                                  shift_left(bitwise_and(pixel[0], 0x3FF), 20)),
                       bitwise_and(shift_right(pixel[0], 20), 0x3FF));
        pixel[0] = builder.createTriOp(
            spv::OpSelect, type_uint, dest_swap,
            builder.createTriOp(
                spv::OpSelect, type_uint, swap_8888, swapped_8888,
                builder.createTriOp(spv::OpSelect, type_uint, swap_2101010,
                                    swapped_2101010, pixel[0])),
            pixel[0]);
      } else if (!key.full_copy) {
        // XeResolveSwap4PixelsRedBlue64bpp - the low halves of the two
        // dwords.
        spv::Id swapped_0 = bitwise_or(bitwise_and(pixel[0], ~uint32_t(0xFFFF)),
                                       bitwise_and(pixel[1], 0xFFFF));
        spv::Id swapped_1 = bitwise_or(bitwise_and(pixel[1], ~uint32_t(0xFFFF)),
                                       bitwise_and(pixel[0], 0xFFFF));
        spv::Id red_blue_0 = builder.createTriOp(
            spv::OpSelect, type_uint, swap_64bpp, swapped_0, pixel[0]);
        spv::Id red_blue_1 = builder.createTriOp(
            spv::OpSelect, type_uint, swap_64bpp, swapped_1, pixel[1]);
        pixel[0] = red_blue_0;
        pixel[1] = red_blue_1;
      }
      if (dest_64bpp) {
        spv::Id low = pixel[0];
        pixel[0] = builder.createTriOp(spv::OpSelect, type_uint, is_8in64,
                                       pixel[1], low);
        pixel[1] = builder.createTriOp(spv::OpSelect, type_uint, is_8in64, low,
                                       pixel[1]);
      }
      if (texture_output) {
        for (uint32_t j = 0; j < dwords_per_pixel; ++j) {
          texture_texels[i * dwords_per_pixel + j] = pixel[j];
        }
      }
      for (uint32_t j = 0; j <= uint32_t(dest_64bpp); ++j) {
        spv::Id value = pixel[j];
        value = builder.createTriOp(
            spv::OpSelect, type_uint, swap_bytes_in_16,
            bitwise_or(shift_left(bitwise_and(value, 0x00FF00FF), 8),
                       shift_right(bitwise_and(value, 0xFF00FF00), 8)),
            value);
        value = builder.createTriOp(
            spv::OpSelect, type_uint, swap_halves_in_32,
            bitwise_or(shift_left(value, 16), shift_right(value, 16)), value);
        pixel[j] = value;
      }
    }

    // XeResolveDestPixelAddress for the start of the run, then
    // XeResolveLocalXAddressXor to step to the second block - within a run,
    // consecutive pixels are consecutive in both layouts, but in the tiled one
    // the two halves are not adjacent.
    spv::Id tiled_x = add(
        dest_x,
        scale_up(shift_left(extract(resolve_dest_coordinate_info,
                                    kResolveDestCoordinateInfoOffsetXShift, 4),
                            xenos::kResolveAlignmentPixelsLog2),
                 layout_scale_x));
    spv::Id tiled_y = add(
        dest_y,
        scale_up(shift_left(extract(resolve_dest_coordinate_info,
                                    kResolveDestCoordinateInfoOffsetYShift, 4),
                            xenos::kResolveAlignmentPixelsLog2),
                 layout_scale_y));
    uint32_t bytes_per_block_log2 = 2 + uint32_t(dest_64bpp);
    spv::Id texture_x = tiled_x;
    spv::Id texture_y =
        texture_output
            ? add(tiled_y,
                  load_push_constant(
                      kEdramDumpShaderPushConstantResolveTextureOffsetY))
            : tiled_y;
    // XeniaTextureGetResolutionScaledAddressing. A scaled destination tiles
    // whole guest groups, and packs the host bytes covering a guest group
    // together after its tiled address - so the tiled maths below runs on the
    // guest group origin, and what's left of the position becomes a byte
    // offset within the group. The run of pixels a thread stores stays inside
    // one host group: it starts group-aligned and is no wider than the group.
    spv::Id host_byte_offset_in_guest_group = spv::NoResult;
    if (dest_scaled) {
      uint32_t group_blocks_x_log2 =
          ResolutionScaledGroupBlocksXLog2(bytes_per_block_log2);
      uint32_t group_blocks_y_log2 =
          ResolutionScaledGroupBlocksYLog2(bytes_per_block_log2);
      spv::Id host_group_x = shift_right(tiled_x, group_blocks_x_log2);
      spv::Id host_group_y = shift_right(tiled_y, group_blocks_y_log2);
      spv::Id guest_group_x = divide_down(host_group_x, layout_scale_x);
      spv::Id guest_group_y = divide_down(host_group_y, layout_scale_y);
      spv::Id host_group_in_guest_x =
          builder.createBinOp(spv::OpISub, type_uint, host_group_x,
                              scale_up(guest_group_x, layout_scale_x));
      spv::Id host_group_in_guest_y =
          builder.createBinOp(spv::OpISub, type_uint, host_group_y,
                              scale_up(guest_group_y, layout_scale_y));
      // Host groups are column-major within a guest group.
      spv::Id host_group_index =
          add(scale_up(host_group_in_guest_x, layout_scale_y),
              host_group_in_guest_y);
      uint32_t group_width_bytes_log2 =
          group_blocks_x_log2 + bytes_per_block_log2;
      uint32_t group_blocks_x_mask = (uint32_t(1) << group_blocks_x_log2) - 1;
      uint32_t group_blocks_y_mask = (uint32_t(1) << group_blocks_y_log2) - 1;
      host_byte_offset_in_guest_group = bitwise_or(
          bitwise_or(shift_left(host_group_index,
                                group_width_bytes_log2 + group_blocks_y_log2),
                     shift_left(bitwise_and(tiled_y, group_blocks_y_mask),
                                group_width_bytes_log2)),
          shift_left(bitwise_and(tiled_x, group_blocks_x_mask),
                     bytes_per_block_log2));
      tiled_x = shift_left(guest_group_x, group_blocks_x_log2);
      tiled_y = shift_left(guest_group_y, group_blocks_y_log2);
    }
    spv::Id dest_pitch_macro_tiles = extract(
        resolve_dest_coordinate_info, 0, kResolveDestCoordinateInfoPitchBits);
    // XenosTextureTiledAddressCombine.
    auto combine = [&](spv::Id outer_inner_bytes, spv::Id bank, spv::Id pipe,
                       spv::Id y_lsb) {
      spv::Id address =
          bitwise_or(bitwise_or(shift_left(y_lsb, 4), shift_left(pipe, 6)),
                     shift_left(bank, 11));
      address = bitwise_or(address, bitwise_and(outer_inner_bytes, 0xF));
      address = bitwise_or(
          address,
          shift_left(bitwise_and(shift_right(outer_inner_bytes, 4), 0x1), 5));
      address = bitwise_or(
          address,
          shift_left(bitwise_and(shift_right(outer_inner_bytes, 5), 0x7), 8));
      return bitwise_or(address,
                        shift_left(shift_right(outer_inner_bytes, 8), 12));
    };
    // XenosTextureTiledAddress2D.
    spv::Id outer_blocks_2d = shift_left(
        add(multiply(shift_right(tiled_y, 5), dest_pitch_macro_tiles),
            shift_right(tiled_x, 5)),
        6);
    spv::Id inner_blocks_2d =
        bitwise_or(shift_left(bitwise_and(shift_right(tiled_y, 1), 0x7), 3),
                   bitwise_and(tiled_x, 0x7));
    spv::Id outer_inner_bytes_2d = shift_left(
        bitwise_or(outer_blocks_2d, inner_blocks_2d), bytes_per_block_log2);
    spv::Id address_2d =
        combine(outer_inner_bytes_2d, bitwise_and(shift_right(tiled_y, 4), 0x1),
                builder.createBinOp(
                    spv::OpBitwiseXor, type_uint,
                    bitwise_and(shift_right(tiled_x, 3), 0x3),
                    shift_left(bitwise_and(shift_right(tiled_y, 3), 0x1), 1)),
                bitwise_and(tiled_y, 1));
    // XenosTextureTiledAddress3D, for array destinations.
    spv::Id dest_slice =
        extract(resolve_dest_info, kResolveDestInfoSliceShift, 3);
    spv::Id dest_slice_pitch_macro_tiles = shift_left(
        extract(resolve_dest_coordinate_info,
                kResolveDestCoordinateInfoHeightShift,
                kResolveDestCoordinateInfoPitchBits),
        xenos::kTextureTileWidthHeightLog2 - kTextureMacroTileHeight3DLog2);
    spv::Id outer_blocks_3d = shift_left(
        add(multiply(add(multiply(shift_right(dest_slice, 2),
                                  dest_slice_pitch_macro_tiles),
                         shift_right(tiled_y, kTextureMacroTileHeight3DLog2)),
                     dest_pitch_macro_tiles),
            shift_right(tiled_x, 5)),
        7);
    spv::Id inner_blocks_3d = bitwise_or(
        bitwise_or(shift_left(bitwise_and(dest_slice, 0x3), 5),
                   shift_left(bitwise_and(shift_right(tiled_y, 1), 0x3), 3)),
        bitwise_and(tiled_x, 0x7));
    spv::Id outer_inner_bytes_3d = shift_left(
        bitwise_or(outer_blocks_3d, inner_blocks_3d), bytes_per_block_log2);
    spv::Id bank_3d =
        bitwise_and(builder.createBinOp(spv::OpBitwiseXor, type_uint,
                                        shift_right(tiled_y, 3),
                                        shift_right(dest_slice, 2)),
                    0x1);
    spv::Id address_3d =
        combine(outer_inner_bytes_3d, bank_3d,
                builder.createBinOp(spv::OpBitwiseXor, type_uint,
                                    bitwise_and(shift_right(tiled_x, 3), 0x3),
                                    shift_left(bank_3d, 1)),
                bitwise_and(tiled_y, 1));
    spv::Id dest_address = builder.createTriOp(
        spv::OpSelect, type_uint,
        builder.createBinOp(
            spv::OpINotEqual, type_bool,
            bitwise_and(resolve_dest_info, uint32_t(1)
                                               << kResolveDestInfoIsArrayShift),
            const_uint_0),
        address_3d, address_2d);
    if (dest_scaled) {
      dest_address =
          add(scale_up(dest_address, layout_scale_x * layout_scale_y),
              host_byte_offset_in_guest_group);
    } else {
      dest_address =
          add(dest_address,
              load_push_constant(kEdramDumpShaderPushConstantResolveDestBase));
    }

    for (uint32_t block = 0; block < pixels_per_thread / pixels_per_store;
         ++block) {
      spv::Id block_address =
          block ? add(dest_address,
                      builder.makeUintConstant(
                          dest_scaled
                              ? pixels_per_store << bytes_per_block_log2
                              : TiledAddressXInMacroXor(pixels_per_store,
                                                        bytes_per_block_log2)))
                : dest_address;
      spv::Id block_index = shift_right(block_address, 4);
      // Four dwords either way - four 32bpp pixels, or two 64bpp ones.
      uint32_t first_dword = block * pixels_per_store * dwords_per_pixel;
      id_vector_temp.clear();
      for (uint32_t i = 0; i < 4; ++i) {
        id_vector_temp.push_back(run_packed[first_dword + i]);
      }
      spv::Id block_value =
          builder.createCompositeConstruct(type_uint4, id_vector_temp);
      id_vector_temp.clear();
      // The only SSBO structure member.
      id_vector_temp.push_back(builder.makeIntConstant(0));
      id_vector_temp.push_back(
          builder.createUnaryOp(spv::OpBitcast, type_int, block_index));
      builder.createStore(
          block_value, builder.createAccessChain(spv::StorageClassUniform,
                                                 dest_buffer, id_vector_temp));
    }
    if (texture_output) {
      spv::Id texture_image = builder.createLoad(texture_dest, spv::NoPrecision);
      spv::Id texture_size = builder.createUnaryOp(
          spv::OpBitcast, type_uint2,
          builder.createUnaryOp(spv::OpImageQuerySize, type_int2,
                                texture_image));
      spv::Id texture_width =
          builder.createCompositeExtract(texture_size, type_uint, 0);
      spv::Id texture_y_inside = builder.createBinOp(
          spv::OpULessThan, type_bool, texture_y,
          builder.createCompositeExtract(texture_size, type_uint, 1));
      spv::Id texture_raw_image = spv::NoResult;
      spv::Id texture_raw_width = spv::NoResult;
      spv::Id texture_raw_y_inside = spv::NoResult;
      if (texture_raw_dest != spv::NoResult) {
        texture_raw_image =
            builder.createLoad(texture_raw_dest, spv::NoPrecision);
        spv::Id texture_raw_size = builder.createUnaryOp(
            spv::OpBitcast, type_uint2,
            builder.createUnaryOp(spv::OpImageQuerySize, type_int2,
                                  texture_raw_image));
        texture_raw_width =
            builder.createCompositeExtract(texture_raw_size, type_uint, 0);
        texture_raw_y_inside = builder.createBinOp(
            spv::OpULessThan, type_bool, texture_y,
            builder.createCompositeExtract(texture_raw_size, type_uint, 1));
      }
      for (uint32_t i = 0; i < pixels_per_thread; ++i) {
        spv::Id x =
            i ? add(texture_x, builder.makeUintConstant(i)) : texture_x;
        SpirvBuilder::IfBuilder if_inside(
            builder.createBinOp(
                spv::OpLogicalAnd, type_bool, texture_y_inside,
                builder.createBinOp(spv::OpULessThan, type_bool, x,
                                    texture_width)),
            spv::SelectionControlMaskNone, builder);
        id_vector_temp.clear();
        id_vector_temp.push_back(x);
        id_vector_temp.push_back(texture_y);
        spv::Id coordinates = builder.createUnaryOp(
            spv::OpBitcast, type_int2,
            builder.createCompositeConstruct(type_uint2, id_vector_temp));
        spv::Id texel_low = texture_texels[i * dwords_per_pixel];
        if (key.is_depth) {
          spv::Id depth_24 = shift_right(texel_low, 8);
          if (xenos::DepthRenderTargetFormat(key.resource_format) ==
              xenos::DepthRenderTargetFormat::kD24FS8) {
            spv::Id mantissa = bitwise_and(depth_24, 0xFFFFF);
            spv::Id exponent = shift_right(depth_24, 20);
            spv::Id leading_zeros = builder.createBinOp(
                spv::OpISub, type_uint, builder.makeUintConstant(20),
                builder.createUnaryOp(
                    spv::OpBitcast, type_uint,
                    builder.createUnaryBuiltinCall(
                        type_int, ext_inst_glsl_std_450, GLSLstd450FindUMsb,
                        mantissa)));
            spv::Id denormalized = builder.createBinOp(
                spv::OpIEqual, type_bool, exponent, const_uint_0);
            exponent = builder.createTriOp(
                spv::OpSelect, type_uint, denormalized,
                builder.createBinOp(spv::OpISub, type_uint,
                                    builder.makeUintConstant(1),
                                    leading_zeros),
                exponent);
            mantissa = builder.createTriOp(
                spv::OpSelect, type_uint, denormalized,
                bitwise_and(builder.createBinOp(spv::OpShiftLeftLogical,
                                                type_uint, mantissa,
                                                leading_zeros),
                            0xFFFFF),
                mantissa);
            texel_low = builder.createTriOp(
                spv::OpSelect, type_uint,
                builder.createBinOp(spv::OpINotEqual, type_bool, depth_24,
                                    const_uint_0),
                bitwise_or(shift_left(add(exponent,
                                          builder.makeUintConstant(112)),
                                      23),
                           shift_left(mantissa, 3)),
                const_uint_0);
          } else {
            texel_low = builder.createUnaryOp(
                spv::OpBitcast, type_uint,
                builder.createBinOp(
                    spv::OpFMul, type_float,
                    builder.createUnaryOp(
                        spv::OpConvertUToF, type_float,
                        add(depth_24, shift_right(depth_24, 23))),
                    builder.makeFloatConstant(1.0f / 16777216.0f)));
          }
        }
        id_vector_temp.clear();
        id_vector_temp.push_back(texel_low);
        id_vector_temp.push_back(dest_64bpp
                                     ? texture_texels[i * dwords_per_pixel + 1]
                                     : const_uint_0);
        id_vector_temp.push_back(const_uint_0);
        id_vector_temp.push_back(const_uint_0);
        spv::Id texel =
            builder.createCompositeConstruct(type_uint4, id_vector_temp);
        id_vector_temp.clear();
        id_vector_temp.push_back(texture_image);
        id_vector_temp.push_back(coordinates);
        id_vector_temp.push_back(texel);
        builder.createNoResultOp(spv::OpImageWrite, id_vector_temp);
        if_inside.makeEndIf();
        if (texture_raw_image != spv::NoResult) {
          SpirvBuilder::IfBuilder if_raw_inside(
              builder.createBinOp(
                  spv::OpLogicalAnd, type_bool, texture_raw_y_inside,
                  builder.createBinOp(spv::OpULessThan, type_bool, x,
                                      texture_raw_width)),
              spv::SelectionControlMaskNone, builder);
          id_vector_temp.clear();
          id_vector_temp.push_back(x);
          id_vector_temp.push_back(texture_y);
          spv::Id raw_coordinates = builder.createUnaryOp(
              spv::OpBitcast, type_int2,
              builder.createCompositeConstruct(type_uint2, id_vector_temp));
          id_vector_temp.clear();
          id_vector_temp.push_back(texture_texels[i * dwords_per_pixel]);
          id_vector_temp.push_back(const_uint_0);
          id_vector_temp.push_back(const_uint_0);
          id_vector_temp.push_back(const_uint_0);
          spv::Id texel_raw_vector =
              builder.createCompositeConstruct(type_uint4, id_vector_temp);
          id_vector_temp.clear();
          id_vector_temp.push_back(texture_raw_image);
          id_vector_temp.push_back(raw_coordinates);
          id_vector_temp.push_back(texel_raw_vector);
          builder.createNoResultOp(spv::OpImageWrite, id_vector_temp);
          if_raw_inside.makeEndIf();
        }
      }
    }
    if_write.makeEndIf();
  }

  // End the main function and make it the entry point.
  builder.leaveFunction();
  builder.addExecutionMode(
      main_function, spv::ExecutionModeLocalSize,
      key.direct_resolve ? kEdramDumpShaderResolveThreadsPerGroupX
                         : kEdramDumpShaderSamplesPerGroupX,
      key.direct_resolve ? kEdramDumpShaderResolveThreadsPerGroupY
                         : kEdramDumpShaderSamplesPerGroupY,
      1);
  spv::Instruction* entry_point = builder.addEntryPoint(
      spv::ExecutionModelGLCompute, main_function, "main");
  // Bindings only need to be added to the entry point's interface starting
  // with SPIR-V 1.4 - emitting 1.0 here, so only inputs / outputs.
  entry_point->addIdOperand(input_global_invocation_id);

  // Serialize the shader code.
  std::vector<unsigned int> shader_code;
  builder.dump(shader_code);
  return std::vector<uint32_t>(shader_code.begin(), shader_code.end());
}

}  // namespace gpu
}  // namespace xe
