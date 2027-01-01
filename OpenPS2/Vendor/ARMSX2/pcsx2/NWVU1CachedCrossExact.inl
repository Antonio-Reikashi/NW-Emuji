// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NWCACHED_CROSS_EXACT
#define NWCACHED_CROSS_EXACT 0
#endif
#if NWCACHED_CROSS_EXACT
#include <cstdint>
#include "NWStaticVuFpu.h"
#include "NWVUFlagCommit.h"
namespace NWVU1CachedCrossExact {
template<bool Subtract>
inline bool TryExecute(VURegs&v,VECTOR&discarded,unsigned fs,unsigned ft,unsigned fd,unsigned active){
    std::uint64_t fpcr;asm volatile("mrs %0,fpcr":"=r"(fpcr));
    if(fpcr&((0x1full<<8)|(1ull<<15)))return false;
    std::uint32_t a[4]={v.VF[fs].UL[1],v.VF[fs].UL[2],v.VF[fs].UL[0],v.VF[fs].UL[3]};
    std::uint32_t b[4]={v.VF[ft].UL[2],v.VF[ft].UL[0],v.VF[ft].UL[1],0};
    std::uint32_t acc[4]={v.ACC.UL[0],v.ACC.UL[1],v.ACC.UL[2],v.ACC.UL[3]};
    for(unsigned i=0;i<4;++i)if(!(active&(1u<<i)))a[i]=b[i]=acc[i]=0;
    NWStaticVuFpu::Result4 result;
    if constexpr(Subtract)result=NWStaticVuFpu::MulAccumulate4(acc,a,b,true,15).result;
    else result=NWStaticVuFpu::Mul4(a,b,15);
    const auto committed=NWVUFlagCommit::Compute(result.bits,result.overflow,result.underflow,result.sticky,
        std::uint8_t(active),v.macflag,v.statusflag);
    VECTOR*dst;
    if constexpr(Subtract)dst=fd?&v.VF[fd]:&discarded;
    else dst=&v.ACC;
    for(unsigned i=0;i<4;++i)if(active&(1u<<i))dst->UL[i]=committed.bits[i];
    v.macflag=committed.mac;v.statusflag=committed.status;return true;
}
}
#endif
