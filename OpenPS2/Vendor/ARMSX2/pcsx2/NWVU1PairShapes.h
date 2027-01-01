// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_PAIR_SHAPES
#define NW_NOJIT_VU1_PAIR_SHAPES 0
#endif
#if NW_NOJIT_VU1_PAIR_SHAPES
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
namespace NWVU1PairShapes {
using Word=std::uint64_t;
constexpr unsigned Capacity=4096;
struct Counter {std::atomic<Word> key{0},count{0};};
inline std::array<Counter,Capacity> counters{};
inline Counter overflow{};
inline std::atomic<Word> pending{0},bounded{0};
inline Counter* Register(Word key){
    key+=1;unsigned s=unsigned((key^(key>>32))*0x9e3779b97f4a7c15ULL)>>20;
    for(unsigned n=0;n<Capacity;++n,s=(s+1)&(Capacity-1)){
        auto& c=counters[s&(Capacity-1)];const Word old=c.key.load(std::memory_order_acquire);
        if(old==key)return &c;
        if(!old){c.key.store(key,std::memory_order_release);return &c;}
    }
    return &overflow;
}
inline void Increment(std::atomic<Word>& n){n.store(n.load(std::memory_order_relaxed)+1,std::memory_order_relaxed);}
inline void Hit(Counter* n,unsigned p,bool b){
    if(n)Increment(n->count);
    if(p)Increment(pending);
    if(b)Increment(bounded);
}
inline Word Key(unsigned upper,unsigned lower,unsigned op,unsigned bc,
    unsigned retired,unsigned kind,unsigned enqueue){
    const unsigned u=(upper&63)>=60?(upper&2047):(upper&63);
    const unsigned l=(lower>>25)==0x40?((lower>>25)|((lower&2047)<<7)):(lower>>25);
    return Word(u)|(Word((upper>>21)&15)<<11)|(Word(bc)<<15)|
        (Word(l)<<18)|(Word((lower>>21)&15)<<36)|(Word(retired)<<40)|
        (Word(kind)<<43)|(Word(enqueue&3)<<46)|(Word(op)<<48);
}
struct Sample {std::array<Word,Capacity> counts{};Word overflow{},pending{},bounded{};};
inline Sample Read(){
    Sample s;for(unsigned i=0;i<Capacity;++i)s.counts[i]=counters[i].count.load(std::memory_order_relaxed);
    s.overflow=overflow.count.load(std::memory_order_relaxed);
    s.pending=pending.load(std::memory_order_relaxed);s.bounded=bounded.load(std::memory_order_relaxed);return s;
}
template<class Emit> inline void Report(Word from,Word to,const Sample& b,const Sample& e,Emit emit){
    std::array<unsigned,Capacity> order{};Word total=0;
    for(unsigned i=0;i<Capacity;++i){order[i]=i;total+=e.counts[i]-b.counts[i];}
    std::sort(order.begin(),order.end(),[&](unsigned x,unsigned y){
        const auto dx=e.counts[x]-b.counts[x],dy=e.counts[y]-b.counts[y];return dx==dy?x<y:dx>dy;});
    Word cumulative=0;unsigned coverage90=0;
    for(unsigned i:order){if(cumulative*10>=total*9)break;cumulative+=e.counts[i]-b.counts[i];++coverage90;}
    emit("@@NW_STATIC_FRAME_VU1_SHAPES@@ from=%llu to=%llu pairs=%llu overflow=%llu pending=%llu bounded=%llu shapes90=%u",
        from,to,total,e.overflow-b.overflow,e.pending-b.pending,e.bounded-b.bounded,coverage90);
    cumulative=0;
    for(unsigned rank=0;rank<40;++rank){const unsigned i=order[rank];const Word n=e.counts[i]-b.counts[i];if(!n)break;
        const Word k=counters[i].key.load(std::memory_order_acquire)-1;cumulative+=n;
        emit("@@NW_STATIC_FRAME_VU1_SHAPE@@ from=%llu to=%llu rank=%u upper=0x%x op=%u M=%u BC=%u lower=0x%x LM=%u R=%u K=%u E=%u count=%llu share=%.6f cumulative=%.6f",
            from,to,rank+1,unsigned(k&2047),unsigned(k>>48),unsigned((k>>11)&15),unsigned((k>>15)&7),
            unsigned((k>>18)&0x3ffff),unsigned((k>>36)&15),unsigned((k>>40)&7),unsigned((k>>43)&7),unsigned((k>>46)&3),
            n,total?double(n)/total:0.,total?double(cumulative)/total:0.);
    }
}
}
#endif
