// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#if NW_NOJIT_VU1_FAST_BLEND_STORE
#include <arm_neon.h>
#endif

namespace NWVU1IPC {
#if NW_NOJIT_VU1_FLAGS_SHORT
inline std::uint64_t Flags(std::uint64_t live,unsigned mac,unsigned cause){
    return (live&0x00000FC0FFFF0000ull)|mac|(std::uint64_t(cause*0x41u)<<32);
}
#endif
#if NW_NOJIT_VU1_FAST_BLEND_STORE
inline void Blend(std::uint32_t* dst,uint32x4_t bits,uint32x4_t mask){
    asm volatile("":"+w"(mask));
    vst1q_u32(dst,vbslq_u32(mask,bits,vld1q_u32(dst)));
}
inline void Copy(std::uint32_t* dst,const std::uint32_t* src,unsigned m){
    if(!m)return;
    const auto bits=vld1q_u32(src);
    if(m==15){vst1q_u32(dst,bits);return;}
    const uint32x4_t mask={m&8?~0u:0u,m&4?~0u:0u,m&2?~0u:0u,m&1?~0u:0u};
    Blend(dst,bits,mask);
}
#endif
}
