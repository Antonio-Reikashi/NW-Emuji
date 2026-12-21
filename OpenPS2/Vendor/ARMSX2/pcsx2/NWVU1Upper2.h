// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <arm_neon.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include "NWVU1IPC.h"

namespace NWVU1Upper2 {
using u8=std::uint8_t;using u32=std::uint32_t;using u64=std::uint64_t;
enum : unsigned {Add=0,Subtract=1,Multiply=2,Madd=3,Msub=4};
struct alignas(64) Tables {
    u64 flags[256];
    u32 weights[16][4];
    u32 active[16][4];
};
constexpr unsigned Slot(unsigned m){return m;}
constexpr Tables Make(){
    Tables t{};
    for(unsigned m=0;m<16;++m)for(unsigned lane=0;lane<4;++lane){
        const bool on=(m&(8u>>lane))!=0;
        t.weights[m][lane]=on?(0x88u>>lane):0u;
        t.active[m][lane]=on?~0u:0u;
    }
    for(unsigned mac=0;mac<256;++mac){
        const u64 cause=((mac&15u)?1u:0u)|((mac&240u)?2u:0u);
        t.flags[mac]=u64(mac)|((cause*0x41u)<<32);
    }
    return t;
}
alignas(64) static constexpr Tables K=Make();

[[gnu::always_inline]] inline uint32x4_t Key(uint32x4_t w){
    const int32x4_t m=vreinterpretq_s32_u32(vshlq_n_u32(w,1));
    return vsubq_u32(vreinterpretq_u32_s32(vabsq_s32(m)),vdupq_n_u32(1));
}
[[gnu::always_inline]] inline uint32x4_t Rank(uint32x4_t words){
    const auto magnitude=vshlq_n_u32(words,1);
    return vbicq_u32(vsubq_u32(magnitude,vdupq_n_u32(0x01000000)),
                     vceqq_u32(magnitude,vdupq_n_u32(0)));
}
[[gnu::always_inline]] inline const Tables* Base(){
    const Tables* k=&K;
    asm("":"+r"(k));
    return k;
}
[[gnu::always_inline]] inline uint32x4_t ZeroMask(float32x4_t value){
    uint32x4_t zero;
    asm("fcmeq %0.4s, %1.4s, #0.0":"=w"(zero):"w"(value));
    return zero;
}
[[gnu::always_inline]] inline u64 Flags(const Tables* k,float32x4_t value,uint32x4_t weights,u64 live){
    const auto zero=ZeroMask(value);
    const auto sign=vcltzq_s32(vreinterpretq_s32_f32(value));
    const unsigned mac=vaddvq_u32(vandq_u32(vsliq_n_u32(zero,sign,4),weights));
    return (live&0x00000FC0FFFF0000ull)|k->flags[mac];
}
template<unsigned M>
[[gnu::always_inline]] inline void Store(u32* d,uint32x4_t bits,uint32x4_t active){
    if constexpr(M==15)vst1q_u32(d,bits);
    else {
#if defined(NW_NOJIT_VU1_FAST_BLEND_STORE) && NW_NOJIT_VU1_FAST_BLEND_STORE
        NWVU1IPC::Blend(d,bits,active);
#else
        (void)active;
        if constexpr((M&8)!=0)vst1q_lane_u32(d,bits,0);
        if constexpr((M&4)!=0)vst1q_lane_u32(d+1,bits,1);
        if constexpr((M&2)!=0)vst1q_lane_u32(d+2,bits,2);
        if constexpr((M&1)!=0)vst1q_lane_u32(d+3,bits,3);
#endif
    }
}
#if defined(NW_NOJIT_VU1_ADMIT_SKIP) && NW_NOJIT_VU1_ADMIT_SKIP
template<bool Acc,unsigned Known=0>
[[gnu::always_inline]] inline bool Admit(uint32x4_t a,uint32x4_t b,uint32x4_t acc){
    constexpr bool A=!(Known&1u),B=!(Known&2u),C=Acc&&!(Known&4u);
    if constexpr(!A&&!B&&!C)return true;
    else {
        uint32x4_t key;
        if constexpr(A)key=Key(a);
        if constexpr(B){if constexpr(A)key=vminq_u32(key,Key(b));else key=Key(b);}
        if constexpr(C){if constexpr(A||B)key=vminq_u32(key,Key(acc));else key=Key(acc);}
        if(__builtin_expect(vminvq_u32(key)<0x01000000u,0)){
            uint32x4_t rank=vdupq_n_u32(0);
            if constexpr(A)rank=vmaxq_u32(rank,Rank(a));
            if constexpr(B)rank=vmaxq_u32(rank,Rank(b));
            if constexpr(C)rank=vmaxq_u32(rank,Rank(acc));
            if(vmaxvq_u32(rank)>0xfdffffffu)return false;
        }
        return true;
    }
}
#else
template<bool Acc>
[[gnu::always_inline]] inline bool Admit(uint32x4_t a,uint32x4_t b,uint32x4_t acc){
    uint32x4_t key=vminq_u32(Key(a),Key(b));
    if constexpr(Acc)key=vminq_u32(key,Key(acc));
    if(__builtin_expect(vminvq_u32(key)<0x01000000u,0)){
        auto rank=vmaxq_u32(Rank(a),Rank(b));
        if constexpr(Acc)rank=vmaxq_u32(rank,Rank(acc));
        if(vmaxvq_u32(rank)>0xfdffffffu)return false;
    }
    return true;
}
#endif
template<unsigned M,bool Skip=false,bool Dead=false>
[[gnu::always_inline]] inline void Commit(const Tables* k,float32x4_t value,u32* d,u64& live){
    if constexpr(!Skip)Store<M>(d,vreinterpretq_u32_f32(value),vld1q_u32(k->active[Slot(M)]));
    if constexpr(Dead){
        if(__builtin_expect((live&(0xC0ull<<32))==(0xC0ull<<32),1))return;
    }
    live=Flags(k,value,vld1q_u32(k->weights[Slot(M)]),live);
}
#if defined(NW_NOJIT_VU1_UPPER_LAZY_BASE) && NW_NOJIT_VU1_UPPER_LAZY_BASE
[[gnu::always_inline]] inline bool StickyZS(u64 live){
    asm goto("tbz %x0, #38, %l[clear]\n\ttbz %x0, #39, %l[clear]"::"r"(live)::clear);
    return true;
clear:
    return false;
}
template<unsigned M,bool Skip=false,bool Dead=false>
[[gnu::always_inline]] inline void CommitLazy(float32x4_t value,u32* d,u64& live){
    if constexpr(!Skip){
        if constexpr(M==15)vst1q_u32(d,vreinterpretq_u32_f32(value));
        else Store<M>(d,vreinterpretq_u32_f32(value),vld1q_u32(Base()->active[Slot(M)]));
    }
    if constexpr(Dead){
        if(__builtin_expect(StickyZS(live),1))return;
    }
    const Tables* k=Base();
    live=Flags(k,value,vld1q_u32(k->weights[Slot(M)]),live);
}
#endif
#if defined(NW_NOJIT_VU1_ADMIT_SKIP) && NW_NOJIT_VU1_ADMIT_SKIP
template<unsigned O,unsigned M,bool BC,bool Skip=false,bool Dead=false,unsigned Known=0>
#else
template<unsigned O,unsigned M,bool BC,bool Skip=false,bool Dead=false>
#endif
[[gnu::always_inline]] inline bool Run(const u32* fs,const u32* operand,const u32* accp,u32* d,u64& live){
    static_assert(M>=1&&M<=15);
    constexpr bool Acc=O==Madd||O==Msub;
    constexpr bool ByElement=BC&&O!=Add&&O!=Subtract;
#if !(defined(NW_NOJIT_VU1_UPPER_LAZY_BASE) && NW_NOJIT_VU1_UPPER_LAZY_BASE)
    const Tables* k=Base();
#endif
    constexpr u32 A0=(M&8)?~0u:0u,A1=(M&4)?~0u:0u,A2=(M&2)?~0u:0u,A3=(M&1)?~0u:0u;
    const uint32x4_t active={A0,A1,A2,A3};
    uint32x4_t a=vld1q_u32(fs);
    if constexpr(M!=15)a=vandq_u32(a,active);
    uint32x4_t b;
    if constexpr(ByElement)b=vsetq_lane_u32(*operand,vdupq_n_u32(0),0);
    else if constexpr(BC)b=vld1q_dup_u32(operand);
    else {b=vld1q_u32(operand);if constexpr(M!=15)b=vandq_u32(b,active);}
    uint32x4_t acc{};
    if constexpr(Acc){acc=vld1q_u32(accp);if constexpr(M!=15)acc=vandq_u32(acc,active);}
#if defined(NW_NOJIT_VU1_ADMIT_SKIP) && NW_NOJIT_VU1_ADMIT_SKIP
    if(!Admit<Acc,Known>(a,b,acc))return false;
#else
    if(!Admit<Acc>(a,b,acc))return false;
#endif
    const auto fa=vreinterpretq_f32_u32(a),fb=vreinterpretq_f32_u32(b);
    float32x4_t value;
    if constexpr(O==Add)value=vaddq_f32(fa,fb);
    else if constexpr(O==Subtract)value=vsubq_f32(fa,fb);
    else {
        if constexpr(ByElement)value=vmulq_laneq_f32(fa,fb,0);
        else value=vmulq_f32(fa,fb);
        if constexpr(Acc){
            asm volatile("":"+w"(value));
            if constexpr(O==Madd)value=vaddq_f32(vreinterpretq_f32_u32(acc),value);
            else value=vsubq_f32(vreinterpretq_f32_u32(acc),value);
        }
    }
#if defined(NW_NOJIT_VU1_UPPER_LAZY_BASE) && NW_NOJIT_VU1_UPPER_LAZY_BASE
    CommitLazy<M,Skip,Dead>(value,d,live);
#else
    Commit<M,Skip,Dead>(k,value,d,live);
#endif
    return true;
}
template<unsigned Kind>
[[gnu::always_inline]] inline u64 Publish(const u32* slotMac,u64 published){
    u64 s;std::memcpy(&s,slotMac,8);
    constexpr u64 keep=(Kind&2u)?0x30ull<<32:0xFF0ull<<32;
    constexpr u64 take=(Kind&2u)?0x00000FCFFFFFFFFFull:0x000003CFFFFFFFFFull;
    return (s&take)|(published&keep);
}
[[gnu::always_inline]] inline void MemoryFields(const u64& packed,std::uint16_t field[3]){
    std::memcpy(field,&packed,3*sizeof(std::uint16_t));
}
}
