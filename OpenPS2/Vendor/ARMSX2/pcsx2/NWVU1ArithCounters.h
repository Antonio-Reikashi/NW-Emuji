// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_ARITH_COUNTERS
#define NW_NOJIT_VU1_ARITH_COUNTERS 0
#endif
#if NW_NOJIT_VU1_ARITH_COUNTERS
#include <array>
#include <atomic>
#include <cstdint>
namespace NWVU1ArithCounters {
using Word=std::uint64_t;
enum Event {LeanAccept,Refused,LegacyOnly,CrossAccept,CrossFallback,MiscAccept,Events};
constexpr unsigned Ops=32;
#define NW_VU1_COUNTER_UPPERS(X) X(ABS) \
    X(ADD) \
    X(ADDi) \
    X(ADDq) \
    X(ADDx) \
    X(ADDy) \
    X(ADDz) \
    X(ADDw) \
    X(ADDA) \
    X(ADDAi) \
    X(ADDAq) \
    X(ADDAx) \
    X(ADDAy) \
    X(ADDAz) \
    X(ADDAw) \
    X(SUB) \
    X(SUBi) \
    X(SUBq) \
    X(SUBx) \
    X(SUBy) \
    X(SUBz) \
    X(SUBw) \
    X(SUBA) \
    X(SUBAi) \
    X(SUBAq) \
    X(SUBAx) \
    X(SUBAy) \
    X(SUBAz) \
    X(SUBAw) \
    X(MUL) \
    X(MULi) \
    X(MULq) \
    X(MULx) \
    X(MULy) \
    X(MULz) \
    X(MULw) \
    X(MULA) \
    X(MULAi) \
    X(MULAq) \
    X(MULAx) \
    X(MULAy) \
    X(MULAz) \
    X(MULAw) \
    X(MADD) \
    X(MADDi) \
    X(MADDq) \
    X(MADDx) \
    X(MADDy) \
    X(MADDz) \
    X(MADDw) \
    X(MADDA) \
    X(MADDAi) \
    X(MADDAq) \
    X(MADDAx) \
    X(MADDAy) \
    X(MADDAz) \
    X(MADDAw) \
    X(MSUB) \
    X(MSUBi) \
    X(MSUBq) \
    X(MSUBx) \
    X(MSUBy) \
    X(MSUBz) \
    X(MSUBw) \
    X(MSUBA) \
    X(MSUBAi) \
    X(MSUBAq) \
    X(MSUBAx) \
    X(MSUBAy) \
    X(MSUBAz) \
    X(MSUBAw) \
    X(MAX) \
    X(MAXi) \
    X(MAXx) \
    X(MAXy) \
    X(MAXz) \
    X(MAXw) \
    X(MINI) \
    X(MINIi) \
    X(MINIx) \
    X(MINIy) \
    X(MINIz) \
    X(MINIw) \
    X(OPMULA) \
    X(OPMSUB) \
    X(FTOI0) \
    X(FTOI4) \
    X(FTOI12) \
    X(FTOI15) \
    X(ITOF0) \
    X(ITOF4) \
    X(ITOF12) \
    X(ITOF15) \
    X(CLIP)
#define NW_COUNTER_ENUM(N) N,
enum Leaf {NW_VU1_COUNTER_UPPERS(NW_COUNTER_ENUM) MOVE,MR32,Leaves};
#undef NW_COUNTER_ENUM
#define NW_COUNTER_NAME(N) #N,
inline constexpr const char* leafNames[]={NW_VU1_COUNTER_UPPERS(NW_COUNTER_NAME) "MOVE","MR32"};
#undef NW_COUNTER_NAME
inline constexpr const char* eventNames[]={"lean_accept","refused","legacy_only","cross_accept","cross_fallback","misc_accept"};
inline std::array<std::atomic<Word>,Ops*16*Events> arithmetic{};
inline std::array<std::atomic<Word>,Leaves> leaves{};
inline void Increment(std::atomic<Word>& n){n.store(n.load(std::memory_order_relaxed)+1,std::memory_order_relaxed);}
inline void Hit(unsigned op,unsigned mask,Event event){Increment(arithmetic[(op*16+mask)*Events+event]);}
inline void HitLeaf(Leaf leaf){Increment(leaves[leaf]);}
struct Sample {std::array<Word,Ops*16*Events> arithmetic{};std::array<Word,Leaves> leaves{};};
inline Sample Read(){
    Sample s;for(unsigned i=0;i<s.arithmetic.size();++i)s.arithmetic[i]=arithmetic[i].load(std::memory_order_relaxed);
    for(unsigned i=0;i<Leaves;++i)s.leaves[i]=leaves[i].load(std::memory_order_relaxed);return s;
}
template<class Emit> inline void Report(Word from,Word to,const Sample& b,const Sample& e,Emit emit){
    for(unsigned op=0;op<Ops;++op)for(unsigned m=0;m<16;++m)for(unsigned k=0;k<Events;++k){
        const auto i=(op*16+m)*Events+k;const auto n=e.arithmetic[i]-b.arithmetic[i];if(!n)continue;
        emit("@@NW_STATIC_FRAME_VU1_ARITH@@ from=%llu to=%llu op=%u M=%u event=%s count=%llu per_frame=%.3f",
            from,to,op,m,eventNames[k],n,to>from?double(n)/double(to-from):0.);
    }
    for(unsigned i=0;i<Leaves;++i){const auto n=e.leaves[i]-b.leaves[i];if(!n)continue;
        emit("@@NW_STATIC_FRAME_VU1_LEAF@@ from=%llu to=%llu kind=%s leaf=%s count=%llu per_frame=%.3f",
            from,to,i<MOVE?"legacy_upper":"lower",leafNames[i],n,to>from?double(n)/double(to-from):0.);
    }
}
}
#endif
