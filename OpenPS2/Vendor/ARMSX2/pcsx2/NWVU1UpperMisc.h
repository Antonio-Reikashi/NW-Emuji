// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#if defined(NW_NOJIT_VU1_UPPER_MISC_PACKETS) && NW_NOJIT_VU1_UPPER_MISC_PACKETS
namespace NWVU1UpperMisc {
using NWVU1CachedArithmetic::Op;
using NWVU1CachedArithmetic::Packet;
#if defined(NW_NOJIT_VU1_FUSED_UARCH) && NW_NOJIT_VU1_FUSED_UARCH
template<Op O,unsigned M,bool BC,class Prepared=Packet>
[[gnu::always_inline]] inline void Run(VURegs& v,const Prepared& p){
    const auto* fs=[&](){
        if constexpr(requires{p.fsOffset;})return reinterpret_cast<const u32*>(reinterpret_cast<const u8*>(&v)+p.fsOffset);
        else return v.VF[p.fs].UL;
    }();
#elif defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS
template<Op O,unsigned M,bool BC,class Prepared=Packet>
[[gnu::always_inline]] inline void Run(VURegs& v,const Prepared& p){
#else
template<Op O,unsigned M,bool BC>
[[gnu::always_inline]] inline void Run(VURegs& v,const Packet& p){
#endif
    if constexpr(O==Op::Clip){
#if defined(NW_NOJIT_VU1_FUSED_UARCH) && NW_NOJIT_VU1_FUSED_UARCH
        const u32 w=[&](){
            if constexpr(requires{p.ftOffset;})return reinterpret_cast<const u32*>(reinterpret_cast<const u8*>(&v)+p.ftOffset)[3];
            else return v.VF[p.ft].UL[3];
        }();
#else
        const u32 w=v.VF[p.ft].UL[3];
#endif
        const s32 limit=(w&0x7f800000u)?w&0x7fffffffu:0x007fffffu;
#if defined(NW_NOJIT_VU1_FUSED_UARCH) && NW_NOJIT_VU1_FUSED_UARCH
        const auto a=vld1q_u32(fs);
#else
        const auto a=vld1q_u32(v.VF[p.fs].UL);
#endif
        const auto pos=vcgtq_s32(vreinterpretq_s32_u32(a),vdupq_n_s32(limit));
        const auto neg=vcgtq_s32(vreinterpretq_s32_u32(veorq_u32(a,vdupq_n_u32(0x80000000u))),vdupq_n_s32(limit));
        const uint32x4_t pw={1,4,16,0},nw={2,8,32,0};
        const u32 flags=vaddvq_u32(vorrq_u32(vandq_u32(pos,pw),vandq_u32(neg,nw)));
        v.clipflag=((v.clipflag<<6)|flags)&0x00ffffffu;
    }else{
#if defined(NW_NOJIT_VU1_FUSED_UARCH) && NW_NOJIT_VU1_FUSED_UARCH
        auto a=vld1q_u32(fs);
#else
        auto a=vld1q_u32(v.VF[p.fs].UL);
#endif
        uint32x4_t bits;
        if constexpr(O==Op::Max||O==Op::Mini){
            const auto* source=reinterpret_cast<const u32*>(reinterpret_cast<const u8*>(&v)+p.operandOffset);
            const auto b=BC?vld1q_dup_u32(source):vld1q_u32(source);
            const auto lo=vreinterpretq_u32_s32(vminq_s32(vreinterpretq_s32_u32(a),vreinterpretq_s32_u32(b)));
            const auto hi=vreinterpretq_u32_s32(vmaxq_s32(vreinterpretq_s32_u32(a),vreinterpretq_s32_u32(b)));
            const auto bothNegative=vreinterpretq_u32_s32(vshrq_n_s32(vreinterpretq_s32_u32(vandq_u32(a,b)),31));
            if constexpr(O==Op::Max)bits=vbslq_u32(bothNegative,lo,hi);
            else bits=vbslq_u32(bothNegative,hi,lo);
        }else if constexpr(O==Op::Abs){
            bits=vandq_u32(a,vdupq_n_u32(0x7fffffffu));
        }else{
            const uint32x4_t active={M&8?~0u:0u,M&4?~0u:0u,M&2?~0u:0u,M&1?~0u:0u};
            a=vandq_u32(a,active);
            constexpr bool toInt=O>=Op::Ftoi0&&O<=Op::Ftoi15;
            constexpr unsigned shift=O==Op::Ftoi4||O==Op::Itof4?4:O==Op::Ftoi12||O==Op::Itof12?12:O==Op::Ftoi15||O==Op::Itof15?15:0;
            if constexpr(toInt){
                auto value=vreinterpretq_f32_u32(a);
                if constexpr(shift)value=vmulq_f32(value,vreinterpretq_f32_u32(vdupq_n_u32(0x3f800000u+(shift<<23))));
                const auto scaled=vreinterpretq_u32_f32(value);
                const auto saturate=vcgeq_u32(vandq_u32(scaled,vdupq_n_u32(0x7f800000u)),vdupq_n_u32(0x4f000000u));
                const auto sign=vreinterpretq_u32_s32(vshrq_n_s32(vreinterpretq_s32_u32(scaled),31));
                const auto saturated=veorq_u32(vdupq_n_u32(0x7fffffffu),sign);
                const auto convert=vreinterpretq_f32_u32(vbicq_u32(scaled,saturate));
                bits=vbslq_u32(saturate,saturated,vreinterpretq_u32_s32(vcvtq_s32_f32(convert)));
            }else{
                auto value=vcvtq_f32_s32(vreinterpretq_s32_u32(a));
                asm volatile("":"+w"(value));
                if constexpr(shift)value=vmulq_f32(value,vreinterpretq_f32_u32(vdupq_n_u32(0x3f800000u-(shift<<23))));
                bits=vreinterpretq_u32_f32(value);
            }
        }
        auto* d=reinterpret_cast<u32*>(reinterpret_cast<u8*>(&v)+p.destinationOffset);
        if constexpr(M==15)vst1q_u32(d,bits);
        else{
            if constexpr(M&8)vst1q_lane_u32(d,bits,0);
            if constexpr(M&4)vst1q_lane_u32(d+1,bits,1);
            if constexpr(M&2)vst1q_lane_u32(d+2,bits,2);
            if constexpr(M&1)vst1q_lane_u32(d+3,bits,3);
        }
    }
}
}
#endif
