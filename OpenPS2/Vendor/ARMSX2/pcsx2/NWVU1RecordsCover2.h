// SPDX-License-Identifier: GPL-3.0-or-later
#if defined(NW_RC2_DECLARE)
enum class Cover2 : u8 { None,LQ,SQ,FCSET,RINIT,RGET,RNEXT,RXOR,External,Nop };
Cover2 SelectCover2(void(*)(),u32);
#elif defined(NW_RC2_DECODE)
Cover2 SelectCover2(void(*leaf)(),u32 code){
#if defined(NW_NOJIT_VU1_LOWER128) && NW_NOJIT_VU1_LOWER128
#define NW_RC2_MEM(K) if(leaf==VU1MI_##K||leaf==NWVU1GetLower128Leaf(VU1MI_##K,code))return Cover2::K;
#else
#define NW_RC2_MEM(K) if(leaf==VU1MI_##K)return Cover2::K;
#endif
    NW_RC2_MEM(LQ) NW_RC2_MEM(SQ)
#undef NW_RC2_MEM
#define NW_RC2_OP(K) if(leaf==VU1MI_##K)return Cover2::K;
    NW_RC2_OP(FCSET) NW_RC2_OP(RINIT) NW_RC2_OP(RGET)
    NW_RC2_OP(RNEXT) NW_RC2_OP(RXOR)
#undef NW_RC2_OP
    if(leaf==VU1MI_XTOP||leaf==VU1MI_XITOP)return Cover2::External;
#if defined(NW_NOJIT_VU1_INT_LOWERS) && NW_NOJIT_VU1_INT_LOWERS
    if(leaf==NWVU1IntNopLeaf)return Cover2::Nop;
#endif
    return Cover2::None;
}
#elif defined(NW_RC2_V1)
static void Cover2Exact(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    const auto& a=*static_cast<const Action*>(r->body);
    c.vu->cycle=c.base+r->cycleOff;c.vu->VIBackupCycles=Age(c,r->age);
    c.vu->code=a.lower;a.lowerLeaf();
    [[clang::musttail]] return Next(c,cursor);
}
#else
template<Cover2 K,bool Canonical=true,unsigned Mask=16>
static void Cover2Run(NW_RF_ARGS){
    if constexpr(Canonical){
        vu->cycle=c.base+r->cycleOff;vu->VIBackupCycles=Age(c,r->age);
        vu->code=NW_VU1_RUN_CODE(r);
    }
    if constexpr(K==Cover2::LQ||K==Cover2::SQ){
        if constexpr(K==Cover2::LQ){
            if(!r->packet.ft){[[clang::musttail]] return Next(NW_RF_PASS);}
        }
        const auto base=*reinterpret_cast<const u16*>(reinterpret_cast<const u8*>(vu)+r->packet.operandOffset);
        auto* mem=reinterpret_cast<u32*>(memory+((u32(base)*16u+u32(r->aux))&0x3fffu));
        auto* vf=reinterpret_cast<u32*>(reinterpret_cast<u8*>(vu)+r->packet.destinationOffset);
        const u8 mask=Mask<16?u8(Mask):r->packet.guestMask;
#if NW_NOJIT_VU1_FAST_BLEND_STORE
        if constexpr(K==Cover2::LQ)NWVU1FastLower::CopyMaskedVF(vf,mem,mask);
#else
        if constexpr(K==Cover2::LQ)NWVU1FastLower::CopyMasked(vf,mem,mask);
#endif
        else NWVU1FastLower::CopyMasked(mem,vf,mask);
    }else if constexpr(K==Cover2::FCSET){
        vu->clipflag=u32(r->aux);
    }else if constexpr(K==Cover2::RINIT||K==Cover2::RXOR){
        const auto src=*reinterpret_cast<const u32*>(reinterpret_cast<const u8*>(vu)+r->packet.operandOffset);
        const u32 value=K==Cover2::RXOR?vu->VI[REG_R].UL^src:src;
        vu->VI[REG_R].UL=0x3f800000u|(value&0x7fffffu);
    }else if constexpr(K==Cover2::RGET||K==Cover2::RNEXT){
        if(r->packet.ft){
            u32 value=vu->VI[REG_R].UL;
            if constexpr(K==Cover2::RNEXT){
                value=((value<<1)^((value>>4)&1u)^((value>>22)&1u));
                value=0x3f800000u|(value&0x7fffffu);vu->VI[REG_R].UL=value;
            }
            auto* vf=reinterpret_cast<u32*>(reinterpret_cast<u8*>(vu)+r->packet.destinationOffset);
            const u32 words[4]={value,value,value,value};
            NWVU1FastLower::CopyMasked(vf,words,r->packet.guestMask);
        }
    }else if constexpr(K==Cover2::External){
        WholePacket(c,r).legacy();
    }
    [[clang::musttail]] return Next(NW_RF_PASS);
}
inline bool BindCover2(BuildRecord& r,void(*leaf)(),u32 code){
    const auto kind=SelectCover2(leaf,code);
    r.packet.originalCode=code;r.packet.legacy=leaf;
#if defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS
    r.ialuCycle=code;
#endif
    const unsigned fs=(code>>11)&31u,ft=(code>>16)&31u;
    r.packet.ft=ft;r.packet.guestMask=(code>>21)&15u;
    r.aux=code&0xffffffu;
#define NW_RC2_BIND(K) case Cover2::K:r.handler=Cover2Run<Cover2::K>;break;
    switch(kind){
        NW_RC2_BIND(LQ) NW_RC2_BIND(SQ) NW_RC2_BIND(FCSET)
        NW_RC2_BIND(RINIT) NW_RC2_BIND(RGET) NW_RC2_BIND(RNEXT)
        NW_RC2_BIND(RXOR) NW_RC2_BIND(External) NW_RC2_BIND(Nop)
        default:return false;
    }
#undef NW_RC2_BIND
    r.packet.destinationOffset=u16(offsetof(VURegs,VF)+ft*16u);
    r.packet.operandOffset=u16(offsetof(VURegs,VF)+fs*16u+((code>>21)&3u)*4u);
    if(kind==Cover2::LQ||kind==Cover2::SQ){
        const bool load=kind==Cover2::LQ;
        r.packet.destinationOffset=u16(offsetof(VURegs,VF)+(load?ft:fs)*16u);
        r.packet.operandOffset=u16(offsetof(VURegs,VI)+((load?fs:ft)&15u)*sizeof(VURegs::VI[0]));
        r.aux=u32((s32(code<<21)>>21)*16);
    }
    return true;
}
#endif
