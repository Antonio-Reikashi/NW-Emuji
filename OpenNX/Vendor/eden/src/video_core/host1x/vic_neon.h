// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <algorithm>

#include <arm_neon.h>

#include "common/common_types.h"
#include "video_core/host1x/vic.h"

namespace Tegra::Host1x::VicNeon {

inline void ReadRow(Pixel* out, const u8* luma, const u8* chroma_u, const u8* chroma_v, bool planar,
                    s32 width, u16 alpha) noexcept {
    const uint16x8_t a = vdupq_n_u16(alpha);
    s32 x = 0;
    for (; x + 16 <= width; x += 16) {
        const uint8x16_t y = vld1q_u8(luma + x);
        uint8x8x2_t uv;
        if (planar) {
            uv = {vld1_u8(chroma_u + x / 2), vld1_u8(chroma_v + x / 2)};
        } else {
            uv = vld2_u8(chroma_u + x);
        }
        const uint8x8x2_t u = vzip_u8(uv.val[0], uv.val[0]);
        const uint8x8x2_t v = vzip_u8(uv.val[1], uv.val[1]);
        const uint16x8x4_t low{vshll_n_u8(vget_low_u8(y), 2), vshll_n_u8(u.val[0], 2),
                               vshll_n_u8(v.val[0], 2), a};
        const uint16x8x4_t high{vshll_n_u8(vget_high_u8(y), 2), vshll_n_u8(u.val[1], 2),
                                vshll_n_u8(v.val[1], 2), a};
        vst4q_u16(&out[x].r, low);
        vst4q_u16(&out[x + 8].r, high);
    }
    for (; x < width; ++x) {
        const u8 u = planar ? chroma_u[x / 2] : chroma_u[x & ~1];
        const u8 v = planar ? chroma_v[x / 2] : chroma_u[(x & ~1) + 1];
        out[x] = {u16(luma[x] << 2), u16(u << 2), u16(v << 2), alpha};
    }
}

inline void TransformRow(Pixel* out, const Pixel* in, size_t width, const s32 (&matrix)[3][4],
                         s32 shift, s32 low, s32 high) noexcept {
    const int32x4_t right = vdupq_n_s32(-shift);
    const int32x4_t lo = vdupq_n_s32(low);
    const int32x4_t hi = vdupq_n_s32(high);
    const auto clamp = [&](int32x4_t v) { return vminq_s32(vmaxq_s32(v, lo), hi); };
    size_t x = 0;
    for (; x + 8 <= width; x += 8) {
        const uint16x8x4_t p = vld4q_u16(&in[x].r);
        const auto half = [&](auto widen, const s32* row) {
            int32x4_t v = vmulq_n_s32(widen(p.val[0]), row[0]);
            v = vmlaq_n_s32(v, widen(p.val[1]), row[1]);
            v = vmlaq_n_s32(v, widen(p.val[2]), row[2]);
            v = vaddq_s32(vshlq_s32(v, right), vdupq_n_s32(row[3]));
            return vmovn_s32(clamp(vshrq_n_s32(v, 8)));
        };
        const auto first = [](uint16x8_t v) { return vreinterpretq_s32_u32(vmovl_u16(vget_low_u16(v))); };
        const auto second = [](uint16x8_t v) { return vreinterpretq_s32_u32(vmovl_high_u16(v)); };
        uint16x8x4_t q;
        for (int channel = 0; channel < 3; ++channel) {
            q.val[channel] = vreinterpretq_u16_s16(
                vcombine_s16(half(first, matrix[channel]), half(second, matrix[channel])));
        }
        q.val[3] = vreinterpretq_u16_s16(vcombine_s16(vmovn_s32(clamp(first(p.val[3]))),
                                                      vmovn_s32(clamp(second(p.val[3])))));
        vst4q_u16(&out[x].r, q);
    }
    for (; x < width; ++x) {
        const Pixel p = in[x];
        const auto channel = [&](const s32* row) {
            const s32 v = (((p.r * row[0] + p.g * row[1] + p.b * row[2]) >> shift) + row[3]) >> 8;
            return u16(std::clamp(v, low, high));
        };
        out[x] = {channel(matrix[0]), channel(matrix[1]), channel(matrix[2]),
                  u16(std::clamp(s32(p.a), low, high))};
    }
}

inline void WriteLumaChromaRow(u8* luma, u8* chroma, const Pixel* in, size_t width) noexcept {
    size_t x = 0;
    for (; x + 16 <= width; x += 16) {
        const uint16x8x4_t a = vld4q_u16(&in[x].r);
        const uint16x8x4_t b = vld4q_u16(&in[x + 8].r);
        vst1q_u8(luma + x, vcombine_u8(vshrn_n_u16(a.val[0], 2), vshrn_n_u16(b.val[0], 2)));
        const uint16x8_t u = vuzp1q_u16(a.val[1], b.val[1]);
        const uint16x8_t v = vuzp1q_u16(a.val[2], b.val[2]);
        const uint8x8x2_t uv{vshrn_n_u16(u, 2), vshrn_n_u16(v, 2)};
        vst2_u8(chroma + x, uv);
    }
    for (; x < width; x += 2) {
        luma[x + 0] = u8(in[x + 0].r >> 2);
        luma[x + 1] = u8(in[x + 1].r >> 2);
        chroma[x + 0] = u8(in[x].g >> 2);
        chroma[x + 1] = u8(in[x].b >> 2);
    }
}

}
