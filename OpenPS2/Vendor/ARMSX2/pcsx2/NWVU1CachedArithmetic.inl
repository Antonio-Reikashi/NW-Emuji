// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NW_NOJIT_VU1_CACHED_ARITHMETIC
#define NW_NOJIT_VU1_CACHED_ARITHMETIC 0
#endif
#ifndef NWCACHED_CROSS_EXACT
#define NWCACHED_CROSS_EXACT 0
#endif
#if NW_NOJIT_VU1_CACHED_ARITHMETIC
#if !defined(NW_NOJIT_VU1_OWNED_CONTEXT) || !NW_NOJIT_VU1_OWNED_CONTEXT
#error Cached arithmetic requires VU1 lease-owned context.
#endif
#if !defined(NW_NOJIT_VU_NORMAL_PROFILE) || !NW_NOJIT_VU_NORMAL_PROFILE || !defined(NW_NOJIT_VU_NORMAL_FULLMASK) || !NW_NOJIT_VU_NORMAL_FULLMASK || !defined(NW_NOJIT_VU_NORMAL_KNOWNMASK) || !NW_NOJIT_VU_NORMAL_KNOWNMASK
#error Cached arithmetic requires the existing bounded Normal, FullMask and KnownMask providers.
#endif
#if !defined(__aarch64__) || !defined(__ARM_NEON)
#error Cached arithmetic is currently ARM64/NEON only.
#endif
#ifndef NW_VU1_CACHED_ARITHMETIC_DECLARED
#define NW_VU1_CACHED_ARITHMETIC_DECLARED
#include <cstdint>
#include "NWVU1ArithCounters.h"
#ifndef NW_NOJIT_VU_SCOPED_NORMAL
#define NW_NOJIT_VU_SCOPED_NORMAL 0
#endif
#if NW_NOJIT_VU_SCOPED_NORMAL
#include "../../../StaticArithmetic/NWStaticVuScopedNormal.h"
#endif
#include "../../../StaticArithmetic/NWStaticVuNormalProfile.h"
struct VURegs;
union VECTOR;
namespace NWVU1CachedArithmetic {
enum class Op : std::uint8_t { Add, Subtract, Multiply, Madd, Msub
#if NWCACHED_CROSS_EXACT
    , CrossMul, CrossMsub
#endif
#if defined(NW_NOJIT_VU1_UPPER_MISC_PACKETS) && NW_NOJIT_VU1_UPPER_MISC_PACKETS
    , Max, Mini, Ftoi0, Ftoi4, Ftoi12, Ftoi15, Itof0, Itof4, Itof12, Itof15, Abs, Clip
#endif
};
enum class Destination : std::uint8_t { VF, ACC };
enum class Broadcast : std::uint8_t { None, X, Y, Z, W, I, Q };
enum class Route : std::uint8_t { Normal, Legacy, Rejected
#if NWCACHED_CROSS_EXACT
    , Exact
#endif
};
struct Packet;
struct Context {
    VURegs* vu{};
    VECTOR* discarded{};
    const NWStaticVuNormalProfile::Policy* policy{};
    bool normalEligible{};
    bool admitted{};
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
    bool leanReady{};
#endif
#if defined(NW_NOJIT_VU1_SCHEDULED_FLAGS2) && NW_NOJIT_VU1_SCHEDULED_FLAGS2
    void* flags2User{};
    void(*flags2Recover)(void*){};
#endif
#if defined(NW_NOJIT_VU1_STATIC_FLAGS) && NW_NOJIT_VU1_STATIC_FLAGS
    void* staticFlagsUser{};
    void(*staticFlagsRecover)(void*){};
#endif
#if NW_NOJIT_VU_SCOPED_NORMAL
    const NWStaticVuScopedNormal::Scope* scopedNormal{};
#endif
};
using Handler=Route (*)(Context&,const Packet&);
using Legacy=void (*)();
struct Packet {
    Handler execute{};
    Legacy legacy{};
    std::uint32_t originalCode{};
    std::uint8_t fs{},ft{},fd{},guestMask{};
    Op op{};
    Destination destination{};
    Broadcast broadcast{};
#if NWCACHED_CROSS_EXACT
    std::uint8_t activeMask{};
#endif
#if defined(NW_NOJIT_VU1_LEAN_ARITH) && NW_NOJIT_VU1_LEAN_ARITH
    std::uint16_t operandOffset{}, destinationOffset{};
#endif
};
bool Prepare(std::uint32_t upper,Legacy originalLeaf,Packet& output);
Context Begin(VURegs& vu);
Route Execute(Context&,const Packet&);
#if NW_NOJIT_VU_SCOPED_NORMAL
bool PrepareScopedRegion(std::span<const Legacy>,NWStaticVuScopedNormal::Region&);
#endif
}
#endif
#ifdef NW_VU1_CACHED_ARITHMETIC_PROVIDER
#ifndef NW_VU1_CACHED_ARITHMETIC_DEFINED
#define NW_VU1_CACHED_ARITHMETIC_DEFINED
#include "NWVU1OwnedContext.h"
#include "NWVU1UpperMisc.h"
#include "NWVUFlagCommit.h"
#include "NWVU1SlowClass.h"
#include "../../../StaticArithmetic/NWStaticVuNormalFullMask.h"
#include "../../../StaticArithmetic/NWStaticVuNormalKnownMask.h"
#ifndef NW_NOJIT_VU_NORMAL_ALLMASKS
#define NW_NOJIT_VU_NORMAL_ALLMASKS 1
#endif
#include "../../../StaticArithmetic/NWStaticVuNormalAllMasks.h"
#if NWCACHED_CROSS_EXACT
#include "NWVU1CachedCrossExact.inl"
#endif
namespace NWVU1CachedArithmetic {
namespace {
static std::uint32_t CaptureBroadcast(const Context& c, const Packet& p) {
    switch(p.broadcast) {
        case Broadcast::X: case Broadcast::Y: case Broadcast::Z: case Broadcast::W:
            return c.vu->VF[p.ft].UL[unsigned(p.broadcast)-1];
        case Broadcast::I: return c.vu->VI[REG_I].UL;
        case Broadcast::Q: return c.vu->VI[REG_Q].UL;
        default: return 0;
    }
}
#if defined(NW_NOJIT_VU1_LEAN_ARITH) && NW_NOJIT_VU1_LEAN_ARITH
__attribute__((noinline,cold))
#endif
static Route Refused(Context& c,const Packet& p) {
#if NW_NOJIT_VU1_ARITH_COUNTERS
    NWVU1ArithCounters::Hit(unsigned(p.op),p.guestMask,NWVU1ArithCounters::Refused);
#endif
#if NW_NOJIT_VU1_SLOW_CLASS_STATS
    {
        const bool bc=p.broadcast!=Broadcast::None;
        const std::uint32_t word=CaptureBroadcast(c,p);
        NWVU1SlowClass::Classify(false,c.normalEligible,unsigned(p.op),p.guestMask&15u,c.vu->VF[p.fs].UL,
            bc?&word:c.vu->VF[p.ft].UL,bc,(p.op==Op::Madd||p.op==Op::Msub)?c.vu->ACC.UL:nullptr);
    }
#endif
#if defined(NW_NOJIT_VU1_STATIC_FLAGS) && NW_NOJIT_VU1_STATIC_FLAGS
    if(c.staticFlagsRecover)c.staticFlagsRecover(c.staticFlagsUser);
#endif
#if defined(NW_NOJIT_VU1_SCHEDULED_FLAGS2) && NW_NOJIT_VU1_SCHEDULED_FLAGS2
    if(c.flags2Recover)c.flags2Recover(c.flags2User);
#endif
    struct Restore {bool active=nw_vu_normal.active;~Restore(){nw_vu_normal.active=active;}} restore;
    nw_vu_normal.active=false;
#if defined(NW_NOJIT_VU1_LEAN5) && NW_NOJIT_VU1_LEAN5
    c.vu->code=p.originalCode;
#endif
    p.legacy();
    return Route::Legacy;
}
#if (defined(NW_NOJIT_VU1_STATIC_FLAGS) && NW_NOJIT_VU1_STATIC_FLAGS) || (defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS)
[[gnu::noinline,gnu::cold]]
#endif
static Route LegacyOnly(Context& c,const Packet& p) {
#if NW_NOJIT_VU1_ARITH_COUNTERS
    NWVU1ArithCounters::Hit(unsigned(p.op),p.guestMask,NWVU1ArithCounters::LegacyOnly);
#endif
#if NW_NOJIT_VU1_SLOW_CLASS_STATS
    {
        const bool bc=p.broadcast!=Broadcast::None;
        const std::uint32_t word=CaptureBroadcast(c,p);
        NWVU1SlowClass::Classify(true,c.normalEligible,unsigned(p.op),p.guestMask&15u,c.vu->VF[p.fs].UL,
            bc?&word:c.vu->VF[p.ft].UL,bc,(p.op==Op::Madd||p.op==Op::Msub)?c.vu->ACC.UL:nullptr);
    }
#endif
#if defined(NW_NOJIT_VU1_STATIC_FLAGS) && NW_NOJIT_VU1_STATIC_FLAGS
    if(c.staticFlagsRecover)c.staticFlagsRecover(c.staticFlagsUser);
#endif
#if defined(NW_NOJIT_VU1_SCHEDULED_FLAGS2) && NW_NOJIT_VU1_SCHEDULED_FLAGS2
    if(c.flags2Recover)c.flags2Recover(c.flags2User);
#endif
#if defined(NW_NOJIT_VU1_LEAN5) && NW_NOJIT_VU1_LEAN5
    c.vu->code=p.originalCode;
#endif
    p.legacy();
    return Route::Legacy;
}
template<unsigned M>
static void Commit(Context& c,const Packet& p,const NWStaticVuNormalProfile::Result& r) {
    auto& v=*c.vu;
    VECTOR* d=p.destination==Destination::ACC?&v.ACC:p.fd?&v.VF[p.fd]:c.discarded;
#if defined(NW_NOJIT_VU_BULK_MAC_COMMIT) && NW_NOJIT_VU_BULK_MAC_COMMIT
    const auto flags=NWVUFlagCommit::FromNormalFlags(r.macFlagSZ,r.statusCauseSZ,
        v.macflag,v.statusflag);
    if constexpr(M&8) d->UL[0]=r.bits[0];
    if constexpr(M&4) d->UL[1]=r.bits[1];
    if constexpr(M&2) d->UL[2]=r.bits[2];
    if constexpr(M&1) d->UL[3]=r.bits[3];
    v.macflag=flags.mac;
    v.statusflag=flags.status;
#else
    if constexpr(M&8) d->UL[0]=VU_MACx_UPDATE(&v,r.bits[0],false,false); else VU_MACx_CLEAR(&v);
    if constexpr(M&4) d->UL[1]=VU_MACy_UPDATE(&v,r.bits[1],false,false); else VU_MACy_CLEAR(&v);
    if constexpr(M&2) d->UL[2]=VU_MACz_UPDATE(&v,r.bits[2],false,false); else VU_MACz_CLEAR(&v);
    if constexpr(M&1) d->UL[3]=VU_MACw_UPDATE(&v,r.bits[3],false,false); else VU_MACw_CLEAR(&v);
    VU_STAT_UPDATE(&v,0);
#endif
}
#if defined(NW_NOJIT_VU1_LEAN_ARITH) && NW_NOJIT_VU1_LEAN_ARITH
#if !defined(NW_NOJIT_VU_NORMAL_WIDE) || !NW_NOJIT_VU_NORMAL_WIDE || !defined(NW_NOJIT_VU_BULK_MAC_COMMIT) || !NW_NOJIT_VU_BULK_MAC_COMMIT
#error Lean arithmetic requires the wide Normal domain and bulk MAC commit.
#endif
static_assert(sizeof(Packet)==32,"Lean arithmetic must fit Packet padding");
static_assert(offsetof(VURegs,ACC)<0xffffu &&
    offsetof(VURegs,VI)+sizeof(((VURegs*)nullptr)->VI)<0xffffu,
    "Lean arithmetic offsets must fit uint16_t");
static inline uint32x4_t LeanRank(uint32x4_t words) {
    const auto magnitude=vshlq_n_u32(words,1);
    return vbicq_u32(vsubq_u32(magnitude,vdupq_n_u32(0x01000000)),
                     vceqq_u32(magnitude,vdupq_n_u32(0)));
}
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
template<unsigned M> [[gnu::noinline,gnu::cold]]
static Route LeanDecide(Context& c,const Packet& p){
    if(!c.normalEligible){ [[clang::musttail]] return Refused(c,p); }
    if constexpr(M==15||M==14||M==1){ [[clang::musttail]] return Refused(c,p); }
    else { [[clang::musttail]] return LegacyOnly(c,p); }
}
template<Op O,unsigned M,bool BC,bool Discard=false>
#else
template<Op O,unsigned M,bool BC>
#endif
static Route ApplyLean(Context& c,const Packet& p) {
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
    if(!c.leanReady){ [[clang::musttail]] return LeanDecide<M>(c,p); }
#if defined(NW_NOJIT_VU1_NORMAL_ADDSUB) && NW_NOJIT_VU1_NORMAL_ADDSUB
    if constexpr(O==Op::Add||O==Op::Subtract)
        if(c.policy->addSubGamefix){ [[clang::musttail]] return Refused(c,p); }
#endif
#else
    if(!c.normalEligible) { [[clang::musttail]] return Refused(c,p); }
    if(!NWStaticVuNormalAllMasks::EnabledInThisBuild()||
       !NWStaticVuNormalAllMasks::Detail::Permitted(*c.policy)) {
        if constexpr(M==15||M==14||M==1) { [[clang::musttail]] return Refused(c,p); }
        else { [[clang::musttail]] return LegacyOnly(c,p); }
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
        if constexpr(M==15||M==14||M==1) { [[clang::musttail]] return Refused(c,p); }
        else { [[clang::musttail]] return LegacyOnly(c,p); }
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
    return Route::Normal;
}
#endif
template<Op O,unsigned M>
static Route Apply(Context& c,const Packet& p) {
    if(!c.normalEligible) return Refused(c,p);
    const auto a=vld1q_u32(c.vu->VF[p.fs].UL);
    const auto b=p.broadcast==Broadcast::None?vld1q_u32(c.vu->VF[p.ft].UL):vdupq_n_u32(CaptureBroadcast(c,p));
    const auto acc=vld1q_u32(c.vu->ACC.UL);
    NWStaticVuNormalProfile::Result r;
    bool accepted;
#define CHOOSE(NAME) (M==15?NWStaticVuNormalFullMask::Try##NAME##Full(*c.policy,a,b,r):M==14?NWStaticVuNormalKnownMask::Try##NAME##XYZ(*c.policy,a,b,r):NWStaticVuNormalKnownMask::Try##NAME##W(*c.policy,a,b,r))
#define CHOOSE_ACC(NAME) (M==15?NWStaticVuNormalFullMask::Try##NAME##FinalFull(*c.policy,acc,a,b,r):M==14?NWStaticVuNormalKnownMask::Try##NAME##FinalXYZ(*c.policy,acc,a,b,r):NWStaticVuNormalKnownMask::Try##NAME##FinalW(*c.policy,acc,a,b,r))
#if defined(NW_NOJIT_VU_NORMAL_WIDE) && NW_NOJIT_VU_NORMAL_WIDE
    if constexpr(false) {
#else
    if constexpr(M==15||M==14||M==1) {
#endif
#if NW_NOJIT_VU_SCOPED_NORMAL
        if(c.scopedNormal&&c.scopedNormal->Allowed()) {
#define SCOPED_CHOOSE(NAME) (M==15?NWStaticVuScopedNormal::Try##NAME##Full(*c.scopedNormal,a,b,r):M==14?NWStaticVuScopedNormal::Try##NAME##XYZ(*c.scopedNormal,a,b,r):NWStaticVuScopedNormal::Try##NAME##W(*c.scopedNormal,a,b,r))
#define SCOPED_CHOOSE_ACC(NAME) (M==15?NWStaticVuScopedNormal::Try##NAME##FinalFull(*c.scopedNormal,acc,a,b,r):M==14?NWStaticVuScopedNormal::Try##NAME##FinalXYZ(*c.scopedNormal,acc,a,b,r):NWStaticVuScopedNormal::Try##NAME##FinalW(*c.scopedNormal,acc,a,b,r))
            if constexpr(O==Op::Add) accepted=SCOPED_CHOOSE(Add);
            else if constexpr(O==Op::Subtract) accepted=SCOPED_CHOOSE(Subtract);
            else if constexpr(O==Op::Multiply) accepted=SCOPED_CHOOSE(Multiply);
            else if constexpr(O==Op::Madd) accepted=SCOPED_CHOOSE_ACC(Madd);
            else accepted=SCOPED_CHOOSE_ACC(Msub);
#undef SCOPED_CHOOSE
#undef SCOPED_CHOOSE_ACC
        } else {
#endif
        if constexpr(O==Op::Add) accepted=CHOOSE(Add);
        else if constexpr(O==Op::Subtract) accepted=CHOOSE(Subtract);
        else if constexpr(O==Op::Multiply) accepted=CHOOSE(Multiply);
        else if constexpr(O==Op::Madd) accepted=CHOOSE_ACC(Madd);
        else accepted=CHOOSE_ACC(Msub);
#if NW_NOJIT_VU_SCOPED_NORMAL
        }
#endif
    } else {
        if constexpr(O==Op::Add) accepted=NWStaticVuNormalAllMasks::TryAdd<M>(*c.policy,a,b,r);
        else if constexpr(O==Op::Subtract) accepted=NWStaticVuNormalAllMasks::TrySubtract<M>(*c.policy,a,b,r);
        else if constexpr(O==Op::Multiply) accepted=NWStaticVuNormalAllMasks::TryMultiply<M>(*c.policy,a,b,r);
        else if constexpr(O==Op::Madd) accepted=NWStaticVuNormalAllMasks::TryMaddFinal<M>(*c.policy,acc,a,b,r);
        else accepted=NWStaticVuNormalAllMasks::TryMsubFinal<M>(*c.policy,acc,a,b,r);
    }
#undef CHOOSE
#undef CHOOSE_ACC
    if(!accepted) {
        if constexpr(M==15||M==14||M==1) return Refused(c,p);
        else return LegacyOnly(c,p);
    }
    Commit<M>(c,p,r);
    return Route::Normal;
}
#if NWCACHED_CROSS_EXACT
template<bool Subtract>
#if defined(NW_NOJIT_VU1_CROSS_WIDE_LEAN) && NW_NOJIT_VU1_CROSS_WIDE_LEAN
[[gnu::noinline,gnu::cold]]
#endif
static Route ApplyCross(Context& c,const Packet& p){
#if defined(NW_NOJIT_VU1_SCHEDULED_FLAGS2) && NW_NOJIT_VU1_SCHEDULED_FLAGS2
    if(c.vu!=&VU1||!c.discarded){
        if(c.flags2Recover)c.flags2Recover(c.flags2User);
        return Route::Rejected;
    }
#else
    if(c.vu!=&VU1||!c.discarded)return Route::Rejected;
#endif
    if(!NWVU1CachedCrossExact::TryExecute<Subtract>(*c.vu,*c.discarded,p.fs,p.ft,p.fd,p.activeMask)){
#if defined(NW_NOJIT_VU1_SCHEDULED_FLAGS2) && NW_NOJIT_VU1_SCHEDULED_FLAGS2
        if(c.flags2Recover)c.flags2Recover(c.flags2User);
#endif
#if defined(NW_NOJIT_VU1_LEAN5) && NW_NOJIT_VU1_LEAN5
        c.vu->code=p.originalCode;
#endif
        p.legacy();
        return Route::Legacy;
    }
    return Route::Exact;
}
#if defined(NW_NOJIT_VU1_CROSS_WIDE) && NW_NOJIT_VU1_CROSS_WIDE
#if defined(NW_NOJIT_VU1_CROSS_WIDE_LEAN) && NW_NOJIT_VU1_CROSS_WIDE_LEAN
template<bool Subtract,unsigned M,bool Discard=false>
static Route ApplyCrossWide(Context& c,const Packet& p){
    static_assert((M&1u)==0u,"W lane stays on the exact cross path");
#define NW_CROSS_FALLBACK() do { \
    NW_CROSS_COUNT(CrossFallback); \
    [[clang::musttail]] return ApplyCross<Subtract>(c,p); \
}while(false)
#if NW_NOJIT_VU1_ARITH_COUNTERS
#define NW_CROSS_COUNT(E) NWVU1ArithCounters::Hit(unsigned(p.op),M,NWVU1ArithCounters::E)
#else
#define NW_CROSS_COUNT(E) ((void)0)
#endif
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
    if(!c.leanReady||c.vu!=&VU1)NW_CROSS_FALLBACK();
#else
    if(!c.normalEligible||c.vu!=&VU1||!NWStaticVuNormalAllMasks::EnabledInThisBuild()||!NWStaticVuNormalAllMasks::Detail::Permitted(*c.policy))NW_CROSS_FALLBACK();
#endif
    auto& v=*c.vu;
    const uint8x16_t si={4,5,6,7,8,9,10,11,0,1,2,3,255,255,255,255};
    const uint8x16_t ti={8,9,10,11,0,1,2,3,4,5,6,7,255,255,255,255};
    const auto active=NWStaticVuNormalAllMasks::Detail::ActiveLanes<NWStaticVuNormalAllMasks::ActiveMask<M>()>();
    const auto a=vandq_u32(vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(vld1q_u32(v.VF[p.fs].UL)),si)),active);
    const auto b=vandq_u32(vreinterpretq_u32_u8(vqtbl1q_u8(vreinterpretq_u8_u32(vld1q_u32(v.VF[p.ft].UL)),ti)),active);
    auto rank=vmaxq_u32(LeanRank(a),LeanRank(b));
    uint32x4_t acc{};
    if constexpr(Subtract){acc=vandq_u32(vld1q_u32(v.ACC.UL),active);rank=vmaxq_u32(rank,LeanRank(acc));}
    if(vmaxvq_u32(rank)>0xfdffffffu)NW_CROSS_FALLBACK();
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
    auto* d=Discard?c.discarded->UL:reinterpret_cast<u32*>(reinterpret_cast<u8*>(&v)+p.destinationOffset);
    if constexpr(M&8)vst1q_lane_u32(d,bits,0);
    if constexpr(M&4)vst1q_lane_u32(d+1,bits,1);
    if constexpr(M&2)vst1q_lane_u32(d+2,bits,2);
    v.macflag=flags.mac;v.statusflag=flags.status;
    NW_CROSS_COUNT(CrossAccept);
#undef NW_CROSS_FALLBACK
#undef NW_CROSS_COUNT
    return Route::Normal;
}
#else
template<bool Subtract,unsigned M>
static Route ApplyCrossWide(Context& c,const Packet& p){
    static_assert((M&1u)==0u,"W lane stays on the exact cross path");
    if(!c.normalEligible||c.vu!=&VU1||!NWStaticVuNormalAllMasks::Detail::Permitted(*c.policy))
        {
#if NW_NOJIT_VU1_ARITH_COUNTERS
            NWVU1ArithCounters::Hit(unsigned(p.op),p.guestMask,NWVU1ArithCounters::CrossFallback);
#endif
            return ApplyCross<Subtract>(c,p);
        }
    auto& v=*c.vu;
    const std::uint32_t* s=v.VF[p.fs].UL;
    const std::uint32_t* q=v.VF[p.ft].UL;
    const uint32x4_t a={s[1],s[2],s[0],0u};
    const uint32x4_t b={q[2],q[0],q[1],0u};
    NWStaticVuNormalProfile::Result r;
    bool accepted;
    if constexpr(Subtract)
        accepted=NWStaticVuNormalAllMasks::TryMsubFinal<M>(*c.policy,vld1q_u32(v.ACC.UL),a,b,r);
    else
        accepted=NWStaticVuNormalAllMasks::TryMultiply<M>(*c.policy,a,b,r);
    if(!accepted)
        {
#if NW_NOJIT_VU1_ARITH_COUNTERS
            NWVU1ArithCounters::Hit(unsigned(p.op),p.guestMask,NWVU1ArithCounters::CrossFallback);
#endif
            return ApplyCross<Subtract>(c,p);
        }
    Commit<M>(c,p,r);
#if NW_NOJIT_VU1_ARITH_COUNTERS
    NWVU1ArithCounters::Hit(unsigned(p.op),M,NWVU1ArithCounters::CrossAccept);
#endif
    return Route::Normal;
}
#endif
template<bool Subtract>
static void SelectCross(Packet& p){
    switch(p.guestMask){
    case 14:
#if defined(NW_NOJIT_VU1_CROSS_WIDE_LEAN) && NW_NOJIT_VU1_CROSS_WIDE_LEAN
        p.execute=p.destinationOffset==0xffffu?ApplyCrossWide<Subtract,14,true>:ApplyCrossWide<Subtract,14,false>;
#else
        p.execute=ApplyCrossWide<Subtract,14>;
#endif
        break;
    case 12:
#if defined(NW_NOJIT_VU1_CROSS_WIDE_LEAN) && NW_NOJIT_VU1_CROSS_WIDE_LEAN
        p.execute=p.destinationOffset==0xffffu?ApplyCrossWide<Subtract,12,true>:ApplyCrossWide<Subtract,12,false>;
#else
        p.execute=ApplyCrossWide<Subtract,12>;
#endif
        break;
    case 10:
#if defined(NW_NOJIT_VU1_CROSS_WIDE_LEAN) && NW_NOJIT_VU1_CROSS_WIDE_LEAN
        p.execute=p.destinationOffset==0xffffu?ApplyCrossWide<Subtract,10,true>:ApplyCrossWide<Subtract,10,false>;
#else
        p.execute=ApplyCrossWide<Subtract,10>;
#endif
        break;
    case 8:
#if defined(NW_NOJIT_VU1_CROSS_WIDE_LEAN) && NW_NOJIT_VU1_CROSS_WIDE_LEAN
        p.execute=p.destinationOffset==0xffffu?ApplyCrossWide<Subtract,8,true>:ApplyCrossWide<Subtract,8,false>;
#else
        p.execute=ApplyCrossWide<Subtract,8>;
#endif
        break;
    case 6:
#if defined(NW_NOJIT_VU1_CROSS_WIDE_LEAN) && NW_NOJIT_VU1_CROSS_WIDE_LEAN
        p.execute=p.destinationOffset==0xffffu?ApplyCrossWide<Subtract,6,true>:ApplyCrossWide<Subtract,6,false>;
#else
        p.execute=ApplyCrossWide<Subtract,6>;
#endif
        break;
    case 4:
#if defined(NW_NOJIT_VU1_CROSS_WIDE_LEAN) && NW_NOJIT_VU1_CROSS_WIDE_LEAN
        p.execute=p.destinationOffset==0xffffu?ApplyCrossWide<Subtract,4,true>:ApplyCrossWide<Subtract,4,false>;
#else
        p.execute=ApplyCrossWide<Subtract,4>;
#endif
        break;
    case 2:
#if defined(NW_NOJIT_VU1_CROSS_WIDE_LEAN) && NW_NOJIT_VU1_CROSS_WIDE_LEAN
        p.execute=p.destinationOffset==0xffffu?ApplyCrossWide<Subtract,2,true>:ApplyCrossWide<Subtract,2,false>;
#else
        p.execute=ApplyCrossWide<Subtract,2>;
#endif
        break;
    default:p.execute=ApplyCross<Subtract>;break;
    }
}
#endif
#endif
template<Op O>static void Select(Packet& p) {
#if defined(NW_NOJIT_VU1_LEAN_ARITH) && NW_NOJIT_VU1_LEAN_ARITH
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
#define NW_LEAN_MASK(M) case M:if(p.destinationOffset==0xffffu)p.execute=p.broadcast==Broadcast::None?ApplyLean<O,M,false,true>:ApplyLean<O,M,true,true>;else p.execute=p.broadcast==Broadcast::None?ApplyLean<O,M,false,false>:ApplyLean<O,M,true,false>;break;
#else
#define NW_LEAN_MASK(M) case M:p.execute=p.broadcast==Broadcast::None?ApplyLean<O,M,false>:ApplyLean<O,M,true>;break;
#endif
    switch(p.guestMask) {
    NW_LEAN_MASK(15) NW_LEAN_MASK(14) NW_LEAN_MASK(1)
#if NW_NOJIT_VU_NORMAL_ALLMASKS
    NW_LEAN_MASK(2) NW_LEAN_MASK(3) NW_LEAN_MASK(4) NW_LEAN_MASK(5)
    NW_LEAN_MASK(6) NW_LEAN_MASK(7) NW_LEAN_MASK(8) NW_LEAN_MASK(9)
    NW_LEAN_MASK(10) NW_LEAN_MASK(11) NW_LEAN_MASK(12) NW_LEAN_MASK(13)
#endif
    default:p.execute=LegacyOnly;break;
    }
#undef NW_LEAN_MASK
#else
    switch(p.guestMask) {
    case 15:p.execute=Apply<O,15>;break;case 14:p.execute=Apply<O,14>;break;case 1:p.execute=Apply<O,1>;break;
#if NW_NOJIT_VU_NORMAL_ALLMASKS
#define NW_CACHED_MASK(M) case M:p.execute=Apply<O,M>;break;
    NW_CACHED_MASK(2) NW_CACHED_MASK(3) NW_CACHED_MASK(4) NW_CACHED_MASK(5)
    NW_CACHED_MASK(6) NW_CACHED_MASK(7) NW_CACHED_MASK(8) NW_CACHED_MASK(9)
    NW_CACHED_MASK(10) NW_CACHED_MASK(11) NW_CACHED_MASK(12) NW_CACHED_MASK(13)
#undef NW_CACHED_MASK
#endif
    default:p.execute=LegacyOnly;break;
    }
#endif
}
#if defined(NW_NOJIT_VU1_UPPER_MISC_PACKETS) && NW_NOJIT_VU1_UPPER_MISC_PACKETS
static Route MiscNop(Context&,const Packet& p){
#if NW_NOJIT_VU1_ARITH_COUNTERS
    NWVU1ArithCounters::Hit(unsigned(p.op),p.guestMask,NWVU1ArithCounters::MiscAccept);
#endif
    return Route::Normal;
}
template<Op O,unsigned M,bool BC>
static Route ApplyMisc(Context& c,const Packet& p){
    NWVU1UpperMisc::Run<O,M,BC>(*c.vu,p);
#if NW_NOJIT_VU1_ARITH_COUNTERS
    NWVU1ArithCounters::Hit(unsigned(O),M,NWVU1ArithCounters::MiscAccept);
#endif
    return Route::Normal;
}
template<Op O,unsigned M>static Handler MiscHandler(const Packet& p){
    if constexpr(O==Op::Max||O==Op::Mini)
        return p.broadcast==Broadcast::None?ApplyMisc<O,M,false>:ApplyMisc<O,M,true>;
    else return ApplyMisc<O,M,false>;
}
template<Op O>static void SelectMisc(Packet& p){
    if constexpr(O!=Op::Clip){if(!p.fd||!p.guestMask){p.execute=MiscNop;return;}}
#define NW_MISC_MASK(M) case M:p.execute=MiscHandler<O,M>(p);break;
    switch(p.guestMask){
    NW_MISC_MASK(0) NW_MISC_MASK(1) NW_MISC_MASK(2) NW_MISC_MASK(3)
    NW_MISC_MASK(4) NW_MISC_MASK(5) NW_MISC_MASK(6) NW_MISC_MASK(7)
    NW_MISC_MASK(8) NW_MISC_MASK(9) NW_MISC_MASK(10) NW_MISC_MASK(11)
    NW_MISC_MASK(12) NW_MISC_MASK(13) NW_MISC_MASK(14) NW_MISC_MASK(15)
    }
#undef NW_MISC_MASK
}
#endif
struct Mapping {Legacy legacy;Op op;Destination destination;Broadcast broadcast;};
static const Mapping mappings[]={
#if defined(NW_NOJIT_VU1_UPPER_MISC_PACKETS) && NW_NOJIT_VU1_UPPER_MISC_PACKETS
    {VU1MI_MAX,Op::Max,Destination::VF,Broadcast::None},
    {VU1MI_MAXx,Op::Max,Destination::VF,Broadcast::X},
    {VU1MI_MAXy,Op::Max,Destination::VF,Broadcast::Y},
    {VU1MI_MAXz,Op::Max,Destination::VF,Broadcast::Z},
    {VU1MI_MAXw,Op::Max,Destination::VF,Broadcast::W},
    {VU1MI_MAXi,Op::Max,Destination::VF,Broadcast::I},
    {VU1MI_MINI,Op::Mini,Destination::VF,Broadcast::None},
    {VU1MI_MINIx,Op::Mini,Destination::VF,Broadcast::X},
    {VU1MI_MINIy,Op::Mini,Destination::VF,Broadcast::Y},
    {VU1MI_MINIz,Op::Mini,Destination::VF,Broadcast::Z},
    {VU1MI_MINIw,Op::Mini,Destination::VF,Broadcast::W},
    {VU1MI_MINIi,Op::Mini,Destination::VF,Broadcast::I},
    {VU1MI_FTOI0,Op::Ftoi0,Destination::VF,Broadcast::None},
    {VU1MI_FTOI4,Op::Ftoi4,Destination::VF,Broadcast::None},
    {VU1MI_FTOI12,Op::Ftoi12,Destination::VF,Broadcast::None},
    {VU1MI_FTOI15,Op::Ftoi15,Destination::VF,Broadcast::None},
    {VU1MI_ITOF0,Op::Itof0,Destination::VF,Broadcast::None},
    {VU1MI_ITOF4,Op::Itof4,Destination::VF,Broadcast::None},
    {VU1MI_ITOF12,Op::Itof12,Destination::VF,Broadcast::None},
    {VU1MI_ITOF15,Op::Itof15,Destination::VF,Broadcast::None},
    {VU1MI_ABS,Op::Abs,Destination::VF,Broadcast::None},
    {VU1MI_CLIP,Op::Clip,Destination::VF,Broadcast::None},
#endif
#if NWCACHED_CROSS_EXACT
    {VU1MI_OPMULA,Op::CrossMul,Destination::ACC,Broadcast::None},
    {VU1MI_OPMSUB,Op::CrossMsub,Destination::VF,Broadcast::None},
#endif
    {VU1MI_ADD,Op::Add,Destination::VF,Broadcast::None},
    {VU1MI_ADDx,Op::Add,Destination::VF,Broadcast::X},
    {VU1MI_ADDy,Op::Add,Destination::VF,Broadcast::Y},
    {VU1MI_ADDz,Op::Add,Destination::VF,Broadcast::Z},
    {VU1MI_ADDw,Op::Add,Destination::VF,Broadcast::W},
    {VU1MI_ADDi,Op::Add,Destination::VF,Broadcast::I},
    {VU1MI_ADDq,Op::Add,Destination::VF,Broadcast::Q},
    {VU1MI_ADDA,Op::Add,Destination::ACC,Broadcast::None},
    {VU1MI_ADDAx,Op::Add,Destination::ACC,Broadcast::X},
    {VU1MI_ADDAy,Op::Add,Destination::ACC,Broadcast::Y},
    {VU1MI_ADDAz,Op::Add,Destination::ACC,Broadcast::Z},
    {VU1MI_ADDAw,Op::Add,Destination::ACC,Broadcast::W},
    {VU1MI_ADDAi,Op::Add,Destination::ACC,Broadcast::I},
    {VU1MI_ADDAq,Op::Add,Destination::ACC,Broadcast::Q},
    {VU1MI_SUB,Op::Subtract,Destination::VF,Broadcast::None},
    {VU1MI_SUBx,Op::Subtract,Destination::VF,Broadcast::X},
    {VU1MI_SUBy,Op::Subtract,Destination::VF,Broadcast::Y},
    {VU1MI_SUBz,Op::Subtract,Destination::VF,Broadcast::Z},
    {VU1MI_SUBw,Op::Subtract,Destination::VF,Broadcast::W},
    {VU1MI_SUBi,Op::Subtract,Destination::VF,Broadcast::I},
    {VU1MI_SUBq,Op::Subtract,Destination::VF,Broadcast::Q},
    {VU1MI_SUBA,Op::Subtract,Destination::ACC,Broadcast::None},
    {VU1MI_SUBAx,Op::Subtract,Destination::ACC,Broadcast::X},
    {VU1MI_SUBAy,Op::Subtract,Destination::ACC,Broadcast::Y},
    {VU1MI_SUBAz,Op::Subtract,Destination::ACC,Broadcast::Z},
    {VU1MI_SUBAw,Op::Subtract,Destination::ACC,Broadcast::W},
    {VU1MI_SUBAi,Op::Subtract,Destination::ACC,Broadcast::I},
    {VU1MI_SUBAq,Op::Subtract,Destination::ACC,Broadcast::Q},
    {VU1MI_MUL,Op::Multiply,Destination::VF,Broadcast::None},
    {VU1MI_MULx,Op::Multiply,Destination::VF,Broadcast::X},
    {VU1MI_MULy,Op::Multiply,Destination::VF,Broadcast::Y},
    {VU1MI_MULz,Op::Multiply,Destination::VF,Broadcast::Z},
    {VU1MI_MULw,Op::Multiply,Destination::VF,Broadcast::W},
    {VU1MI_MULi,Op::Multiply,Destination::VF,Broadcast::I},
    {VU1MI_MULq,Op::Multiply,Destination::VF,Broadcast::Q},
    {VU1MI_MULA,Op::Multiply,Destination::ACC,Broadcast::None},
    {VU1MI_MULAx,Op::Multiply,Destination::ACC,Broadcast::X},
    {VU1MI_MULAy,Op::Multiply,Destination::ACC,Broadcast::Y},
    {VU1MI_MULAz,Op::Multiply,Destination::ACC,Broadcast::Z},
    {VU1MI_MULAw,Op::Multiply,Destination::ACC,Broadcast::W},
    {VU1MI_MULAi,Op::Multiply,Destination::ACC,Broadcast::I},
    {VU1MI_MULAq,Op::Multiply,Destination::ACC,Broadcast::Q},
    {VU1MI_MADD,Op::Madd,Destination::VF,Broadcast::None},
    {VU1MI_MADDx,Op::Madd,Destination::VF,Broadcast::X},
    {VU1MI_MADDy,Op::Madd,Destination::VF,Broadcast::Y},
    {VU1MI_MADDz,Op::Madd,Destination::VF,Broadcast::Z},
    {VU1MI_MADDw,Op::Madd,Destination::VF,Broadcast::W},
    {VU1MI_MADDi,Op::Madd,Destination::VF,Broadcast::I},
    {VU1MI_MADDq,Op::Madd,Destination::VF,Broadcast::Q},
    {VU1MI_MADDA,Op::Madd,Destination::ACC,Broadcast::None},
    {VU1MI_MADDAx,Op::Madd,Destination::ACC,Broadcast::X},
    {VU1MI_MADDAy,Op::Madd,Destination::ACC,Broadcast::Y},
    {VU1MI_MADDAz,Op::Madd,Destination::ACC,Broadcast::Z},
    {VU1MI_MADDAw,Op::Madd,Destination::ACC,Broadcast::W},
    {VU1MI_MADDAi,Op::Madd,Destination::ACC,Broadcast::I},
    {VU1MI_MADDAq,Op::Madd,Destination::ACC,Broadcast::Q},
    {VU1MI_MSUB,Op::Msub,Destination::VF,Broadcast::None},
    {VU1MI_MSUBx,Op::Msub,Destination::VF,Broadcast::X},
    {VU1MI_MSUBy,Op::Msub,Destination::VF,Broadcast::Y},
    {VU1MI_MSUBz,Op::Msub,Destination::VF,Broadcast::Z},
    {VU1MI_MSUBw,Op::Msub,Destination::VF,Broadcast::W},
    {VU1MI_MSUBi,Op::Msub,Destination::VF,Broadcast::I},
    {VU1MI_MSUBq,Op::Msub,Destination::VF,Broadcast::Q},
    {VU1MI_MSUBA,Op::Msub,Destination::ACC,Broadcast::None},
    {VU1MI_MSUBAx,Op::Msub,Destination::ACC,Broadcast::X},
    {VU1MI_MSUBAy,Op::Msub,Destination::ACC,Broadcast::Y},
    {VU1MI_MSUBAz,Op::Msub,Destination::ACC,Broadcast::Z},
    {VU1MI_MSUBAw,Op::Msub,Destination::ACC,Broadcast::W},
    {VU1MI_MSUBAi,Op::Msub,Destination::ACC,Broadcast::I},
    {VU1MI_MSUBAq,Op::Msub,Destination::ACC,Broadcast::Q},
};
}
bool Prepare(std::uint32_t upper,Legacy originalLeaf,Packet& output) {
    if(!originalLeaf) return false;
    for(const auto& row:mappings) if(row.legacy==originalLeaf) {
        Packet p;p.originalCode=upper;p.fs=(upper>>11)&31;p.ft=(upper>>16)&31;p.fd=(upper>>6)&31;p.guestMask=(upper>>21)&15;
#if NWCACHED_CROSS_EXACT
        p.activeMask=((p.guestMask&8)>>3)|((p.guestMask&4)>>1)|((p.guestMask&2)<<1)|((p.guestMask&1)<<3);
#endif
        p.legacy=originalLeaf;p.op=row.op;p.destination=row.destination;p.broadcast=row.broadcast;
#if defined(NW_NOJIT_VU1_UPPER_MISC_PACKETS) && NW_NOJIT_VU1_UPPER_MISC_PACKETS
        if(p.op>=Op::Ftoi0&&p.op<=Op::Abs)p.fd=p.ft;
#endif
#if defined(NW_NOJIT_VU1_LEAN_ARITH) && NW_NOJIT_VU1_LEAN_ARITH
        p.operandOffset=p.ft*sizeof(VECTOR);
        if(p.broadcast>=Broadcast::X&&p.broadcast<=Broadcast::W)
            p.operandOffset+=(unsigned(p.broadcast)-1)*sizeof(std::uint32_t);
        else if(p.broadcast==Broadcast::I) p.operandOffset=offsetof(VURegs,VI)+REG_I*sizeof(((VURegs*)nullptr)->VI[0]);
        else if(p.broadcast==Broadcast::Q) p.operandOffset=offsetof(VURegs,VI)+REG_Q*sizeof(((VURegs*)nullptr)->VI[0]);
        p.destinationOffset=p.destination==Destination::ACC?offsetof(VURegs,ACC):
            p.fd?p.fd*sizeof(VECTOR):0xffffu;
#endif
        switch(p.op) {case Op::Add:Select<Op::Add>(p);break;case Op::Subtract:Select<Op::Subtract>(p);break;case Op::Multiply:Select<Op::Multiply>(p);break;case Op::Madd:Select<Op::Madd>(p);break;case Op::Msub:Select<Op::Msub>(p);break;
#if NWCACHED_CROSS_EXACT
#if defined(NW_NOJIT_VU1_CROSS_WIDE) && NW_NOJIT_VU1_CROSS_WIDE
        case Op::CrossMul:SelectCross<false>(p);break;
        case Op::CrossMsub:SelectCross<true>(p);break;
#else
        case Op::CrossMul:p.execute=ApplyCross<false>;break;
        case Op::CrossMsub:p.execute=ApplyCross<true>;break;
#endif
#endif
#if defined(NW_NOJIT_VU1_UPPER_MISC_PACKETS) && NW_NOJIT_VU1_UPPER_MISC_PACKETS
        case Op::Max:SelectMisc<Op::Max>(p);break;
        case Op::Mini:SelectMisc<Op::Mini>(p);break;
        case Op::Ftoi0:SelectMisc<Op::Ftoi0>(p);break;
        case Op::Ftoi4:SelectMisc<Op::Ftoi4>(p);break;
        case Op::Ftoi12:SelectMisc<Op::Ftoi12>(p);break;
        case Op::Ftoi15:SelectMisc<Op::Ftoi15>(p);break;
        case Op::Itof0:SelectMisc<Op::Itof0>(p);break;
        case Op::Itof4:SelectMisc<Op::Itof4>(p);break;
        case Op::Itof12:SelectMisc<Op::Itof12>(p);break;
        case Op::Itof15:SelectMisc<Op::Itof15>(p);break;
        case Op::Abs:SelectMisc<Op::Abs>(p);break;
        case Op::Clip:SelectMisc<Op::Clip>(p);break;
#endif
        }
        output=p;return true;
    }
    return false;
}
Context Begin(VURegs& vu) {
    if(&vu!=&VU1||!NWVU1OwnedContext::HeldByCurrentThread()) return {};
    return {&vu,&RDzero,&nw_vu_normal.policy,
        nw_vu_normal.active&&nw_vu_normal.eligible,true
#if defined(NW_NOJIT_VU1_LEAN_TRIMS) && NW_NOJIT_VU1_LEAN_TRIMS
        ,nw_vu_normal.active&&nw_vu_normal.eligible&&NWStaticVuNormalAllMasks::EnabledInThisBuild()&&
            NWStaticVuNormalAllMasks::Detail::Permitted(nw_vu_normal.policy)
#endif
    };
}
Route Execute(Context& context,const Packet& packet) {
#if defined(NW_NOJIT_VU1_SCHEDULED_FLAGS2) && NW_NOJIT_VU1_SCHEDULED_FLAGS2
    if(!context.admitted||!packet.execute) {
        if(context.flags2Recover)context.flags2Recover(context.flags2User);
        return Route::Rejected;
    }
#else
    if(!context.admitted||!packet.execute) return Route::Rejected;
#endif
    return packet.execute(context,packet);
}
#if NW_NOJIT_VU_SCOPED_NORMAL
#include "NWVU1ScopedWhitelist.inl"
#endif
}
#endif
#endif
#endif
