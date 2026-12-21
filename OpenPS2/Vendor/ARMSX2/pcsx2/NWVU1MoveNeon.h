// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#if defined(NW_NOJIT_VU1_MOVE_NEON) && NW_NOJIT_VU1_MOVE_NEON
#if NW_NOJIT_VU1_FAST_BLEND_STORE
#include "NWVU1IPC.h"
#endif
namespace NWVU1MoveNeon {
template<bool Rotate,unsigned M>
[[gnu::always_inline]] inline void Run(VURegs& v,u32 code){
    const unsigned fs=(code>>11)&31,ft=(code>>16)&31;
    auto bits=vld1q_u32(v.VF[fs].UL);
    if constexpr(Rotate)bits=vextq_u32(bits,bits,1);
    const uint32x4_t mask={M&8?~0u:0u,M&4?~0u:0u,M&2?~0u:0u,M&1?~0u:0u};
#if NW_NOJIT_VU1_FAST_BLEND_STORE
    if constexpr(M==15)vst1q_u32(v.VF[ft].UL,bits);
    else if constexpr(M)NWVU1IPC::Blend(v.VF[ft].UL,bits,mask);
#else
    vst1q_u32(v.VF[ft].UL,vbslq_u32(mask,bits,vld1q_u32(v.VF[ft].UL)));
#endif
}
}
#endif
