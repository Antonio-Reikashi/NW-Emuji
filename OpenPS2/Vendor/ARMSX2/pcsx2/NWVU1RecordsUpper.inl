// SPDX-License-Identifier: GPL-3.0-or-later
static inline uint32x4_t LeanRank(uint32x4_t words) {
    const auto magnitude=vshlq_n_u32(words,1);
    return vbicq_u32(vsubq_u32(magnitude,vdupq_n_u32(0x01000000)),
                     vceqq_u32(magnitude,vdupq_n_u32(0)));
}
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
template<Op O,unsigned M,bool BC,bool Discard=false>
#else
template<Op O,unsigned M,bool BC>
#endif
[[gnu::noinline]] static void Upper(Context& context,const C::Record* cursor) {
    const auto* r=reinterpret_cast<const Record*>(cursor);
    auto& c=Arithmetic(context);
    const auto& p=*static_cast<const Packet*>(r->body);
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
    if(!c.leanReady) { [[clang::musttail]] return UpperSlow(context,cursor); }
#if defined(NW_NOJIT_VU1_NORMAL_ADDSUB) && NW_NOJIT_VU1_NORMAL_ADDSUB
    if constexpr(O==Op::Add||O==Op::Subtract)
        if(c.policy->addSubGamefix) { [[clang::musttail]] return UpperSlow(context,cursor); }
#endif
#else
    if(!c.normalEligible) { [[clang::musttail]] return UpperSlow(context,cursor); }
    if(!NWStaticVuNormalAllMasks::EnabledInThisBuild()||
       !NWStaticVuNormalAllMasks::Detail::Permitted(*c.policy)) {
        if constexpr(M==15||M==14||M==1) { [[clang::musttail]] return UpperSlow(context,cursor); }
        else { [[clang::musttail]] return UpperSlow(context,cursor); }
    }
#endif
    auto& v=*c.vu;
    const auto* source=reinterpret_cast<const std::uint32_t*>(
        reinterpret_cast<const unsigned char*>(&v)+p.operandOffset);
    const auto active=NWStaticVuNormalAllMasks::Detail::ActiveLanes<
        NWStaticVuNormalAllMasks::ActiveMask<M>()>();
    const auto a=vandq_u32(vld1q_u32(v.VF[p.fs].UL),active);
    const auto b=vandq_u32(BC?vld1q_dup_u32(source):vld1q_u32(source),active);
    auto rank=vmaxq_u32(LeanRank(a),LeanRank(b));
    uint32x4_t acc{};
    if constexpr(O==Op::Madd||O==Op::Msub) {
        acc=vandq_u32(vld1q_u32(v.ACC.UL),active);
        rank=vmaxq_u32(rank,LeanRank(acc));
    }
    if(vmaxvq_u32(rank)>0xfdffffffu) {
        if constexpr(M==15||M==14||M==1) { [[clang::musttail]] return UpperSlow(context,cursor); }
        else { [[clang::musttail]] return UpperSlow(context,cursor); }
    }
    float32x4_t value;
    if constexpr(O==Op::Add) value=vaddq_f32(vreinterpretq_f32_u32(a),vreinterpretq_f32_u32(b));
    else if constexpr(O==Op::Subtract) value=vsubq_f32(vreinterpretq_f32_u32(a),vreinterpretq_f32_u32(b));
    else {
        value=vmulq_f32(vreinterpretq_f32_u32(a),vreinterpretq_f32_u32(b));
        if constexpr(O==Op::Madd||O==Op::Msub) {
            asm volatile("":"+w"(value));
            if constexpr(O==Op::Madd) value=vaddq_f32(vreinterpretq_f32_u32(acc),value);
            else value=vsubq_f32(vreinterpretq_f32_u32(acc),value);
        }
    }
    const auto bits=vreinterpretq_u32_f32(value);
    const auto zero=vceqq_u32(vshlq_n_u32(bits,1),vdupq_n_u32(0));
    const auto sign=vreinterpretq_u32_s32(vshrq_n_s32(vreinterpretq_s32_u32(bits),31));
    const uint32x4_t weights={M&8?0x88u:0u,M&4?0x44u:0u,M&2?0x22u:0u,M&1?0x11u:0u};
    const auto sz=vsliq_n_u32(zero,sign,4);
    const unsigned mac=vaddvq_u32(vandq_u32(sz,weights));
    const unsigned cause=((mac&15u)?1u:0u)|((mac&240u)?2u:0u);
    const auto flags=NWVUFlagCommit::FromNormalFlags(mac,cause,v.macflag,v.statusflag);
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
    auto* d=Discard?c.discarded->UL:
        reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(&v)+p.destinationOffset);
#else
    auto* d=p.destinationOffset==0xffffu?c.discarded->UL:
        reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(&v)+p.destinationOffset);
#endif
    if constexpr(M==15) vst1q_u32(d,bits);
    else {
        if constexpr(M&8) vst1q_lane_u32(d,bits,0);
        if constexpr(M&4) vst1q_lane_u32(d+1,bits,1);
        if constexpr(M&2) vst1q_lane_u32(d+2,bits,2);
        if constexpr(M&1) vst1q_lane_u32(d+3,bits,3);
    }
    v.macflag=flags.mac;v.statusflag=flags.status;
#if NW_NOJIT_VU1_ARITH_COUNTERS
    NWVU1ArithCounters::Hit(unsigned(O),M,NWVU1ArithCounters::LeanAccept);
#endif
    [[clang::musttail]] return Next(context,cursor);
}
