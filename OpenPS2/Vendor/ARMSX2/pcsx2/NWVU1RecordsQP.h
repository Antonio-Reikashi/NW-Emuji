// SPDX-License-Identifier: GPL-3.0-or-later
#if defined(NW_RQP_DECODE)
QPOp SelectQP(void(*leaf)()){
#define NW_RQP_LEAF(K) if(leaf==VU1MI_##K)return QPOp::K;
    NW_RQP_LEAF(DIV) NW_RQP_LEAF(SQRT) NW_RQP_LEAF(RSQRT)
    NW_RQP_LEAF(ESADD) NW_RQP_LEAF(ERSADD) NW_RQP_LEAF(ELENG) NW_RQP_LEAF(ERLENG)
    NW_RQP_LEAF(EATANxy) NW_RQP_LEAF(EATANxz) NW_RQP_LEAF(ESUM) NW_RQP_LEAF(ERCPR)
    NW_RQP_LEAF(ESQRT) NW_RQP_LEAF(ERSQRT) NW_RQP_LEAF(ESIN) NW_RQP_LEAF(EATAN) NW_RQP_LEAF(EEXP)
#undef NW_RQP_LEAF
    return QPOp::None;
}
#elif defined(NW_RQP_FAST)
template<bool Efu>
[[gnu::noinline,gnu::cold]] static void QPCold(NW_RF_ARGS){
    [[clang::musttail]] return PipeLeaf<Efu>(NW_RF_PASS);
}
#if defined(NW_NOJIT_FPU_AAPCS) && NW_NOJIT_FPU_AAPCS
namespace QPModel=EeFpuModel::Interpreter;
#else
namespace QPModel=EeFpuModel;
#endif
[[gnu::always_inline]] inline u32 QPAdd(u32 a,u32 b){return QPModel::AddSub(a,b,false).bits;}
[[gnu::always_inline]] inline u32 QPMul(u32 a,u32 b){return QPModel::Mul(a,b).bits;}
[[gnu::always_inline]] inline u32 QPSquareSum(u32 x,u32 y,u32 z){
    return QPAdd(QPAdd(QPMul(x,x),QPMul(y,y)),QPMul(z,z));
}
[[gnu::always_inline]] inline u32 QPRecip(u32 d){
    if(!(d&0x7f800000u))return (d&0x80000000u)|0x7fffffffu;
    return EeFpuModel::Divide(0x3f800000u,d);
}
template<QPOp O,bool Fused>
static void QPNumeric(NW_RF_ARGS){
    constexpr bool efu=unsigned(O)>=unsigned(QPOp::ESADD);
    constexpr bool vector=O==QPOp::ESADD||O==QPOp::ERSADD||O==QPOp::ELENG||
        O==QPOp::ERLENG||O==QPOp::ESUM||O==QPOp::EATANxy||O==QPOp::EATANxz;
    const auto* a=reinterpret_cast<const u32*>(reinterpret_cast<const u8*>(vu)+r->packet.operandOffset);
    const auto* b=reinterpret_cast<const u32*>(reinterpret_cast<const u8*>(vu)+r->packet.destinationOffset);
    const auto unusual=[](u32 x){const u32 e=x&0x7f800000u;return e==0||e==0x7f800000u;};
    bool cold;
    if constexpr(!efu) {
        cold=unusual(b[0]);
        if constexpr(O!=QPOp::SQRT)cold|=unusual(a[0]);
        if constexpr(O!=QPOp::DIV)cold|=bool(b[0]&0x80000000u);
    }else if constexpr(vector&&O!=QPOp::EATANxy&&O!=QPOp::EATANxz){
        const auto e=vandq_u32(vld1q_u32(a),vdupq_n_u32(0x7f800000u));
        const auto invalid=vorrq_u32(vceqq_u32(e,vdupq_n_u32(0)),vceqq_u32(e,vdupq_n_u32(0x7f800000u)));
        const uint32x4_t active={~0u,~0u,~0u,O==QPOp::ESUM?~0u:0u};
        cold=vmaxvq_u32(vandq_u32(invalid,active))!=0;
    }else {
        cold=unusual(a[0]);
        if constexpr(O==QPOp::EATANxy)cold|=unusual(a[1]);
        if constexpr(O==QPOp::EATANxz)cold|=unusual(a[2]);
    }
    if(cold){ [[clang::musttail]] return QPCold<efu>(NW_RF_PASS); }
    vu->cycle=c.base+r->cycleOff;vu->code=u32(r->aux);
    u32 value;
#if defined(NW_NOJIT_EE_DIV_MEMO_FILL) && NW_NOJIT_EE_DIV_MEMO_FILL
    if constexpr(O==QPOp::DIV)if(__builtin_expect(!EeFpuModel::DivFillState.load(std::memory_order_relaxed),0))EeFpuModel::DivMemoFill();
#endif
#if defined(NW_NOJIT_VU1_DIV_INLINE) && NW_NOJIT_VU1_DIV_INLINE
    if constexpr(O==QPOp::DIV)value=EeFpuModel::DivideInline(a[0],b[0]);
#else
    if constexpr(O==QPOp::DIV)value=EeFpuModel::Divide(a[0],b[0]);
#endif
    if constexpr(O==QPOp::SQRT)value=EeFpuModel::SqrtBits(b[0]);
    if constexpr(O==QPOp::RSQRT)value=EeFpuModel::RecipSqrt(a[0],b[0]);
    if constexpr(O==QPOp::ESADD)value=QPSquareSum(a[0],a[1],a[2]);
    if constexpr(O==QPOp::ERSADD)value=QPRecip(QPSquareSum(a[0],a[1],a[2]));
    if constexpr(O==QPOp::ELENG)value=EeFpuModel::SqrtBits(QPSquareSum(a[0],a[1],a[2]));
    if constexpr(O==QPOp::ERLENG)value=VuEfuModel::RecipLength(a[0],a[1],a[2]);
    if constexpr(O==QPOp::EATANxy)value=VuEfuModel::AtanRatio(a[0],a[1]);
    if constexpr(O==QPOp::EATANxz)value=VuEfuModel::AtanRatio(a[0],a[2]);
    if constexpr(O==QPOp::ESUM)value=QPAdd(QPAdd(QPAdd(a[0],a[1]),a[2]),a[3]);
    if constexpr(O==QPOp::ERCPR)value=QPRecip(a[0]);
    if constexpr(O==QPOp::ESQRT)value=EeFpuModel::SqrtBits(a[0]&0x7fffffffu);
    if constexpr(O==QPOp::ERSQRT)value=QPRecip(EeFpuModel::SqrtBits(a[0]&0x7fffffffu));
    if constexpr(O==QPOp::ESIN)value=VuEfuModel::Sin(a[0]);
    if constexpr(O==QPOp::EATAN)value=VuEfuModel::Atan(a[0]);
    if constexpr(O==QPOp::EEXP)value=VuEfuModel::Exp(a[0]);
    if constexpr(efu)vu->p.UL=value;
    else {
        live=Pack(u32(live),u32(live>>32)&~0x30u);vu->q.UL=value;
    }
    if constexpr(Fused){
        if constexpr(efu){
            vu->efu.enable=1;vu->efu.sCycle=c.base+r->cycleOff;vu->efu.Cycle=r->bytePC;
            vu->efu.reg.UL=value;c.pending|=2u;
        }else {
            vu->fdiv.enable=1;vu->fdiv.sCycle=c.base+r->cycleOff;vu->fdiv.Cycle=r->bytePC;
            vu->fdiv.reg.UL=value;vu->fdiv.statusflag=u32(live>>32);c.pending|=1u;
        }
        [[clang::musttail]] return Next(c,r+1,vu,memory,live,published);
    }
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#if defined(NW_NOJIT_VU1_DIV_TAIL) && NW_NOJIT_VU1_DIV_TAIL
template<bool Fused>
static void QPDivLean(NW_RF_ARGS){
    const u32 a=*reinterpret_cast<const u32*>(reinterpret_cast<const u8*>(vu)+r->packet.operandOffset);
    const u32 b=*reinterpret_cast<const u32*>(reinterpret_cast<const u8*>(vu)+r->packet.destinationOffset);
    const auto unusual=[](u32 x){const u32 e=x&0x7f800000u;return e==0||e==0x7f800000u;};
    u32 value;
    if(unusual(a)||unusual(b)||!EeFpuModel::DivideTry(a,b,value)){
        [[clang::musttail]] return QPNumeric<QPOp::DIV,Fused>(NW_RF_PASS);
    }
    live=Pack(u32(live),u32(live>>32)&~0x30u);vu->q.UL=value;
    if constexpr(Fused){
        vu->fdiv.enable=1;vu->fdiv.sCycle=c.base+r->cycleOff;vu->fdiv.Cycle=r->bytePC;
        vu->fdiv.reg.UL=value;vu->fdiv.statusflag=u32(live>>32);c.pending|=1u;
        [[clang::musttail]] return Next(c,r+1,vu,memory,live,published);
    }
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#endif
inline void BindQP(BuildRecord& r,void(*leaf)(),const Record* issue){
    const auto op=SelectQP(leaf);
    if(op==QPOp::None||(!issue&&(op==QPOp::ESADD||op==QPOp::ERSADD||op==QPOp::ELENG)))return;
    const u32 code=u32(r.aux);
    const unsigned fs=(code>>11)&31u,ft=(code>>16)&31u;
    const bool vector=op>=QPOp::ESADD&&op<=QPOp::ESUM;
    r.packet.operandOffset=u16(offsetof(VURegs,VF)+16*fs+(vector?0:4*((code>>21)&3u)));
    r.packet.destinationOffset=u16(offsetof(VURegs,VF)+16*ft+4*((code>>23)&3u));
    if(issue)r.bytePC=u32(issue->aux);
#define NW_RQP_BIND(K) case QPOp::K:r.handler=issue?QPNumeric<QPOp::K,true>:QPNumeric<QPOp::K,false>;break;
    switch(op){
        NW_RQP_BIND(DIV) NW_RQP_BIND(SQRT) NW_RQP_BIND(RSQRT)
        NW_RQP_BIND(ESADD) NW_RQP_BIND(ERSADD) NW_RQP_BIND(ELENG) NW_RQP_BIND(ERLENG)
        NW_RQP_BIND(EATANxy) NW_RQP_BIND(EATANxz) NW_RQP_BIND(ESUM) NW_RQP_BIND(ERCPR)
        NW_RQP_BIND(ESQRT) NW_RQP_BIND(ERSQRT) NW_RQP_BIND(ESIN) NW_RQP_BIND(EATAN) NW_RQP_BIND(EEXP)
        default:break;
    }
#undef NW_RQP_BIND
}
#if NWCACHED_CROSS_EXACT && NW_NOJIT_VU1_CROSS_WIDE && NW_NOJIT_VU1_CROSS_WIDE_LEAN
template<bool Subtract,bool Discard>
static void QPCross(NW_RF_ARGS){
    vu->cycle=c.base+r->cycleOff;vu->VIBackupCycles=Age(c,r->age);
    const auto& p=r->packet;auto& ac=Arithmetic(c);
    if(!ac.leanReady||ac.vu!=&VU1){ [[clang::musttail]] return UpperSlow<LK::None,false>(NW_RF_PASS); }
    const uint8x16_t si={4,5,6,7,8,9,10,11,0,1,2,3,255,255,255,255};
    const uint8x16_t ti={8,9,10,11,0,1,2,3,4,5,6,7,255,255,255,255};
    const auto a=vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(vld1q_u32(vu->VF[p.fs].UL)),si));
    const auto b=vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(vld1q_u32(vu->VF[p.ft].UL)),ti));
#if NW_NOJIT_VU1_FAST_UPPER2
    {
        const auto* k=NWVU1Upper2::Base();
        const auto active=vld1q_u32(k->active[NWVU1Upper2::Slot(14)]);
        uint32x4_t acc{};
        if constexpr(Subtract)acc=vandq_u32(vld1q_u32(vu->ACC.UL),active);
        if(!NWVU1Upper2::Admit<Subtract>(a,b,acc)){ [[clang::musttail]] return UpperSlow<LK::None,false>(NW_RF_PASS); }
        auto value=vmulq_f32(vreinterpretq_f32_u32(a),vreinterpretq_f32_u32(b));
        if constexpr(Subtract){asm volatile("":"+w"(value));value=vsubq_f32(vreinterpretq_f32_u32(acc),value);}
        NWVU1Upper2::Commit<14>(k,value,Discard?ac.discarded->UL:reinterpret_cast<u32*>(reinterpret_cast<u8*>(vu)+p.destinationOffset),live);
        [[clang::musttail]] return Next(NW_RF_PASS);
    }
#endif
    auto rank=vmaxq_u32(LeanRank(a),LeanRank(b));uint32x4_t acc{};
    if constexpr(Subtract){
        const uint32x4_t active={~0u,~0u,~0u,0};
        acc=vandq_u32(vld1q_u32(vu->ACC.UL),active);rank=vmaxq_u32(rank,LeanRank(acc));
    }
    if(vmaxvq_u32(rank)>0xfdffffffu){ [[clang::musttail]] return UpperSlow<LK::None,false>(NW_RF_PASS); }
    auto value=vmulq_f32(vreinterpretq_f32_u32(a),vreinterpretq_f32_u32(b));
    if constexpr(Subtract){asm volatile("":"+w"(value));value=vsubq_f32(vreinterpretq_f32_u32(acc),value);}
    const auto bits=vreinterpretq_u32_f32(value);
    const auto zero=vceqq_u32(vshlq_n_u32(bits,1),vdupq_n_u32(0));
    const auto sign=vreinterpretq_u32_s32(vshrq_n_s32(vreinterpretq_s32_u32(bits),31));
    const uint32x4_t weights={0x88u,0x44u,0x22u,0};
    const unsigned mac=vaddvq_u32(vandq_u32(vsliq_n_u32(zero,sign,4),weights));
    const unsigned cause=((mac&15u)?1u:0u)|((mac&240u)?2u:0u);
#if !NW_NOJIT_VU1_FLAGS_SHORT
    const auto flags=NWVUFlagCommit::FromNormalFlags(mac,cause,u32(live),u32(live>>32));
#endif
    auto* d=Discard?ac.discarded->UL:reinterpret_cast<u32*>(reinterpret_cast<u8*>(vu)+p.destinationOffset);
#if NW_NOJIT_VU1_FAST_BLEND_STORE
    const uint32x4_t blendXYZ={~0u,~0u,~0u,0};
    NWVU1IPC::Blend(d,bits,blendXYZ);
#else
    vst1q_lane_u32(d,bits,0);vst1q_lane_u32(d+1,bits,1);vst1q_lane_u32(d+2,bits,2);
#endif
#if NW_NOJIT_VU1_FLAGS_SHORT
    live=NWVU1IPC::Flags(live,mac,cause);
#else
    live=Pack(flags.mac,flags.status);
#endif
#if NW_NOJIT_VU1_ARITH_COUNTERS
    NWVU1ArithCounters::Hit(unsigned(p.op),14,NWVU1ArithCounters::CrossAccept);
#endif
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
template<Op O,unsigned M,bool BC,bool Discard>
[[gnu::noinline]] static void QPPrepared(NW_RF_ARGS) {
    vu->cycle=c.base+r->cycleOff;vu->VIBackupCycles=Age(c,r->age);
    if(!Arithmetic(c).leanReady){ [[clang::musttail]] return UpperSlow<LK::None,false>(NW_RF_PASS); }
#if NW_NOJIT_VU1_FAST_UPPER2
    {
        auto* v=reinterpret_cast<u8*>(vu);
        const auto& p=r->packet;
        if(!NWVU1Upper2::Run<unsigned(O),M,BC>(reinterpret_cast<const u32*>(v+r->bytePC),
            reinterpret_cast<const u32*>(v+p.operandOffset),vu->ACC.UL,
            Discard?Arithmetic(c).discarded->UL:reinterpret_cast<u32*>(v+p.destinationOffset),live)){
            [[clang::musttail]] return UpperSlow<LK::None,false>(NW_RF_PASS);
        }
        [[clang::musttail]] return Next(NW_RF_PASS);
    }
#endif
    auto& v=*vu;
    const auto& p=r->packet;
    const auto* source=reinterpret_cast<const std::uint32_t*>(
        reinterpret_cast<const unsigned char*>(&v)+p.operandOffset);
    const auto active=NWStaticVuNormalAllMasks::Detail::ActiveLanes<
        NWStaticVuNormalAllMasks::ActiveMask<M>()>();
    const auto a=vandq_u32(vld1q_u32(reinterpret_cast<const u32*>(reinterpret_cast<const u8*>(vu)+r->bytePC)),active);
    const auto b=vandq_u32(BC?vld1q_dup_u32(source):vld1q_u32(source),active);
    auto rank=vmaxq_u32(LeanRank(a),LeanRank(b));
    uint32x4_t acc{};
    if constexpr(O==Op::Madd||O==Op::Msub) {
        acc=vandq_u32(vld1q_u32(v.ACC.UL),active);
        rank=vmaxq_u32(rank,LeanRank(acc));
    }
    if(vmaxvq_u32(rank)>0xfdffffffu) {
        if constexpr(M==15||M==14||M==1) { [[clang::musttail]] return UpperSlow<LK::None,false>(NW_RF_PASS); }
        else { [[clang::musttail]] return UpperSlow<LK::None,false>(NW_RF_PASS); }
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
#if !NW_NOJIT_VU1_FLAGS_SHORT
    const auto flags=NWVUFlagCommit::FromNormalFlags(mac,cause,u32(live),u32(live>>32));
#endif
    auto* d=Discard?Arithmetic(c).discarded->UL:reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(&v)+p.destinationOffset);
    if constexpr(M==15) vst1q_u32(d,bits);
    else {
#if NW_NOJIT_VU1_FAST_BLEND_STORE
        if constexpr(M)NWVU1IPC::Blend(d,bits,active);
#else
        if constexpr(M&8) vst1q_lane_u32(d,bits,0);
        if constexpr(M&4) vst1q_lane_u32(d+1,bits,1);
        if constexpr(M&2) vst1q_lane_u32(d+2,bits,2);
        if constexpr(M&1) vst1q_lane_u32(d+3,bits,3);
#endif
    }
#if NW_NOJIT_VU1_FLAGS_SHORT
    live=NWVU1IPC::Flags(live,mac,cause);
#else
    live=Pack(flags.mac,flags.status);
#endif
#if NW_NOJIT_VU1_ARITH_COUNTERS
    NWVU1ArithCounters::Hit(unsigned(O),M,NWVU1ArithCounters::LeanAccept);
#endif
    [[clang::musttail]] return Next(NW_RF_PASS);
}

inline void BindQPUpper(BuildRecord& r){
    const auto& p=r.packet;
#if NWCACHED_CROSS_EXACT && NW_NOJIT_VU1_CROSS_WIDE && NW_NOJIT_VU1_CROSS_WIDE_LEAN
    if(p.guestMask==14){
        if(p.op==Op::CrossMul)r.handler=p.destinationOffset==0xffffu?QPCross<false,true>:QPCross<false,false>;
        if(p.op==Op::CrossMsub)r.handler=p.destinationOffset==0xffffu?QPCross<true,true>:QPCross<true,false>;
    }
#endif
#define NW_RQP_UPPER(O,M) if(p.op==Op::O&&p.guestMask==M){r.bytePC=offsetof(VURegs,VF)+16*p.fs; \
    r.handler=p.broadcast==Broadcast::None?(p.destinationOffset==0xffffu?QPPrepared<Op::O,M,false,true>:QPPrepared<Op::O,M,false,false>): \
        (p.destinationOffset==0xffffu?QPPrepared<Op::O,M,true,true>:QPPrepared<Op::O,M,true,false>);}
#define NW_RQP_MASKS(O) NW_RQP_UPPER(O,2) NW_RQP_UPPER(O,3) NW_RQP_UPPER(O,4) NW_RQP_UPPER(O,5) \
    NW_RQP_UPPER(O,6) NW_RQP_UPPER(O,8) NW_RQP_UPPER(O,9) NW_RQP_UPPER(O,10) NW_RQP_UPPER(O,11) NW_RQP_UPPER(O,12) NW_RQP_UPPER(O,13)
#if NW_NOJIT_VU_NORMAL_ALLMASKS
#if defined(NW_NOJIT_VU1_NORMAL_ADDSUB) && NW_NOJIT_VU1_NORMAL_ADDSUB
    if(!NWVU1NormalExactAddSub())
#endif
    {NW_RQP_MASKS(Add)}
    NW_RQP_MASKS(Multiply)
#endif
#undef NW_RQP_MASKS
#undef NW_RQP_UPPER
}
#endif
#else
#ifndef NW_VU1_RECORDS_QP_DECLARED
#define NW_VU1_RECORDS_QP_DECLARED
#include "EeFpuModel.h"
#include "VuEfuModel.h"
namespace NWVU1Records {
enum class QPOp : u8 { None,DIV,SQRT,RSQRT,ESADD,ERSADD,ELENG,ERLENG,EATANxy,EATANxz,ESUM,
    ERCPR,ESQRT,ERSQRT,ESIN,EATAN,EEXP };
QPOp SelectQP(void(*)());
}
#endif
#endif
