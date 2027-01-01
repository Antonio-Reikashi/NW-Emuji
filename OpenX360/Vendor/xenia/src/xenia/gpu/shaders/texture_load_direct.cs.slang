/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2026 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#if SHADING_LANGUAGE_MSL_XE

#include "endian.xesli"
#include "pixel_formats.xesli"
#include "texture_address.xesli"

struct XeTextureLoadDirectConstants {
  uint is_tiled_3d_endian_scale;
  uint guest_offset;
  uint guest_pitch_aligned;
  uint guest_z_stride_block_rows_aligned;
  uint size_blocks_x;
  uint size_blocks_y;
  uint size_blocks_z;
  uint padding0;
  uint host_offset;
  uint host_pitch;
  uint height_texels;
  uint slice;
  uint padding1[4];
};

static uint XeTextureLoadDirectAddress(
    constant XeTextureLoadDirectConstants& c, uint2 p, uint bpb_log2) {
  uint address;
  if ((c.is_tiled_3d_endian_scale & 1u) == 0u) {
    address = (p.x + c.guest_pitch_aligned * p.y) << bpb_log2;
  } else {
    address = uint(XenosTextureTiledAddress2D(
        int2(p), c.guest_pitch_aligned >> XENOS_TEXTURE_MACRO_TILE_WIDTH_LOG2,
        bpb_log2));
  }
  return address + c.guest_offset;
}

#define XE_TEXTURE_LOAD_DIRECT_PROLOGUE(bpb_log2)                        \
  if (p.x >= c.size_blocks_x || p.y >= c.size_blocks_y) {                \
    return;                                                              \
  }                                                                      \
  uint endian = (c.is_tiled_3d_endian_scale >> 2u) & 3u;                 \
  uint address = XeTextureLoadDirectAddress(c, p, bpb_log2);

kernel void load_8bpb(constant XeTextureLoadDirectConstants& c [[buffer(0)]],
                      device const uint* source [[buffer(2)]],
                      texture2d_array<uint, access::write> dest [[texture(0)]],
                      uint2 p [[thread_position_in_grid]]) {
  XE_TEXTURE_LOAD_DIRECT_PROLOGUE(0u)
  (void)endian;
  uint word = source[address >> 2u];
  dest.write(uint4((word >> ((address & 3u) << 3u)) & 0xFFu, 0u, 0u, 0u), p,
             c.slice);
}

kernel void load_16bpb(constant XeTextureLoadDirectConstants& c [[buffer(0)]],
                       device const uint* source [[buffer(2)]],
                       texture2d_array<uint, access::write> dest [[texture(0)]],
                       uint2 p [[thread_position_in_grid]]) {
  XE_TEXTURE_LOAD_DIRECT_PROLOGUE(1u)
  uint word = XeEndianSwap16(source[address >> 2u], endian);
  dest.write(uint4((word >> ((address & 2u) << 3u)) & 0xFFFFu, 0u, 0u, 0u), p,
             c.slice);
}

kernel void load_32bpb(constant XeTextureLoadDirectConstants& c [[buffer(0)]],
                       device const uint* source [[buffer(2)]],
                       texture2d_array<uint, access::write> dest [[texture(0)]],
                       uint2 p [[thread_position_in_grid]]) {
  XE_TEXTURE_LOAD_DIRECT_PROLOGUE(2u)
  dest.write(uint4(XeEndianSwap32(source[address >> 2u], endian), 0u, 0u, 0u),
             p, c.slice);
}

kernel void load_64bpb(constant XeTextureLoadDirectConstants& c [[buffer(0)]],
                       device const uint2* source [[buffer(2)]],
                       texture2d_array<uint, access::write> dest [[texture(0)]],
                       uint2 p [[thread_position_in_grid]]) {
  XE_TEXTURE_LOAD_DIRECT_PROLOGUE(3u)
  uint2 blocks = XeEndianSwap32(source[address >> 3u], endian);
  dest.write(uint4(blocks, 0u, 0u), p, c.slice);
}

kernel void load_128bpb(constant XeTextureLoadDirectConstants& c [[buffer(0)]],
                        device const uint4* source [[buffer(2)]],
                        texture2d_array<uint, access::write> dest [[texture(0)]],
                        uint2 p [[thread_position_in_grid]]) {
  XE_TEXTURE_LOAD_DIRECT_PROLOGUE(4u)
  dest.write(XeEndianSwap32(source[address >> 4u], endian), p, c.slice);
}

kernel void load_depth_unorm(
    constant XeTextureLoadDirectConstants& c [[buffer(0)]],
    device const uint* source [[buffer(2)]],
    texture2d_array<uint, access::write> dest [[texture(0)]],
    uint2 p [[thread_position_in_grid]]) {
  XE_TEXTURE_LOAD_DIRECT_PROLOGUE(2u)
  uint block = XeEndianSwap32(source[address >> 2u], endian);
  float4 depth = XeUNorm24To32(uint4(block >> 8u, 0u, 0u, 0u));
  dest.write(uint4(as_type<uint>(depth.x), 0u, 0u, 0u), p, c.slice);
}

kernel void load_depth_float(
    constant XeTextureLoadDirectConstants& c [[buffer(0)]],
    device const uint* source [[buffer(2)]],
    texture2d_array<uint, access::write> dest [[texture(0)]],
    uint2 p [[thread_position_in_grid]]) {
  XE_TEXTURE_LOAD_DIRECT_PROLOGUE(2u)
  uint block = XeEndianSwap32(source[address >> 2u], endian);
  uint4 depth = XeFloat20e4To32(uint4(block >> 8u, 0u, 0u, 0u));
  dest.write(uint4(depth.x, 0u, 0u, 0u), p, c.slice);
}

#endif
