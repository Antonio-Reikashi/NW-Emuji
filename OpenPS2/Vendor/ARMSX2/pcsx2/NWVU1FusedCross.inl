// SPDX-License-Identifier: GPL-3.0-or-later
template<bool Subtract,unsigned M,bool Discard=false>
[[gnu::noinline]] static void UpperCross(C::Context& context,const C::Record* r){
#if NW_NOJIT_VU1_FUSED_UARCH
    const auto& p=r->hot;
    if(!context.uarchReady||context.vu!=&VU1){ [[clang::musttail]] return UpperSlow(context,r); }
    auto& v=*context.vu;
#else
    auto& c=Arithmetic(context);
    const auto& p=static_cast<const Action*>(r->action)->arithmetic;
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
    if(!c.leanReady||c.vu!=&VU1){ [[clang::musttail]] return UpperSlow(context,r); }
#else
    if(!c.normalEligible||c.vu!=&VU1||!NWStaticVuNormalAllMasks::EnabledInThisBuild()||!NWStaticVuNormalAllMasks::Detail::Permitted(*c.policy)){
        [[clang::musttail]] return UpperSlow(context,r);
    }
#endif
    auto& v=*c.vu;
#endif
    const uint8x16_t si={4,5,6,7,8,9,10,11,0,1,2,3,255,255,255,255};
    const uint8x16_t ti={8,9,10,11,0,1,2,3,4,5,6,7,255,255,255,255};
    const auto active=NWStaticVuNormalAllMasks::Detail::ActiveLanes<NWStaticVuNormalAllMasks::ActiveMask<M>()>();
#if NW_NOJIT_VU1_FUSED_UARCH
    const auto* fs=reinterpret_cast<const u32*>(reinterpret_cast<const u8*>(&v)+p.fsOffset);
    const auto* ft=reinterpret_cast<const u32*>(reinterpret_cast<const u8*>(&v)+p.ftOffset);
    const auto a=vandq_u32(vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(vld1q_u32(fs)),si)),active);
    const auto b=vandq_u32(vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(vld1q_u32(ft)),ti)),active);
#else
    const auto a=vandq_u32(vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(vld1q_u32(v.VF[p.fs].UL)),si)),active);
    const auto b=vandq_u32(vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(vld1q_u32(v.VF[p.ft].UL)),ti)),active);
#endif
    auto rank=vmaxq_u32(LeanRank(a),LeanRank(b));
    uint32x4_t acc{};
    if constexpr(Subtract){acc=vandq_u32(vld1q_u32(v.ACC.UL),active);rank=vmaxq_u32(rank,LeanRank(acc));}
    if(vmaxvq_u32(rank)>0xfdffffffu){ [[clang::musttail]] return UpperSlow(context,r); }
    auto value=vmulq_f32(vreinterpretq_f32_u32(a),vreinterpretq_f32_u32(b));
    if constexpr(Subtract){
        asm volatile("":"+w"(value));
        value=vsubq_f32(vreinterpretq_f32_u32(acc),value);
    }
    const auto bits=vreinterpretq_u32_f32(value);
    const auto zero=vceqq_u32(vshlq_n_u32(bits,1),vdupq_n_u32(0));
    const auto sign=vreinterpretq_u32_s32(vshrq_n_s32(vreinterpretq_s32_u32(bits),31));
    const uint32x4_t weights={M&8?0x88u:0u,M&4?0x44u:0u,M&2?0x22u:0u,0};
    const unsigned mac=vaddvq_u32(vandq_u32(vsliq_n_u32(zero,sign,4),weights));
    const unsigned cause=((mac&15u)?1u:0u)|((mac&240u)?2u:0u);
    const auto flags=NWVUFlagCommit::FromNormalFlags(mac,cause,v.macflag,v.statusflag);
    auto* d=(Discard||p.destinationOffset==0xffffu)?
#if NW_NOJIT_VU1_FUSED_UARCH
        context.uarchDiscarded->UL
#else
        c.discarded->UL
#endif
:reinterpret_cast<u32*>(reinterpret_cast<u8*>(&v)+p.destinationOffset);
    if constexpr(M&8)vst1q_lane_u32(d,bits,0);
    if constexpr(M&4)vst1q_lane_u32(d+1,bits,1);
    if constexpr(M&2)vst1q_lane_u32(d+2,bits,2);
    v.macflag=flags.mac;v.statusflag=flags.status;
#if NW_NOJIT_VU1_ARITH_COUNTERS
#if NW_NOJIT_VU1_FUSED_UARCH
    NWVU1ArithCounters::Hit(unsigned(static_cast<const Action*>(r->action)->arithmetic.op),M,NWVU1ArithCounters::CrossAccept);
#else
    NWVU1ArithCounters::Hit(unsigned(p.op),M,NWVU1ArithCounters::CrossAccept);
#endif
#endif
#if NW_NOJIT_VU1_FUSED_UARCH
    [[clang::musttail]] return r->hot.lower(context,r);
#else
    [[clang::musttail]] return static_cast<const Action*>(r->action)->lowerTail(context,r);
#endif
}
