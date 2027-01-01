// SPDX-License-Identifier: GPL-3.0-or-later
#if defined(NW_RFL_DECODE)
FlagLower SelectFlagLower(void(*leaf)(),u32 code){
#define NW_RFL_FLAG(K) if(leaf==VU1MI_##K)return FlagLower::K;
    NW_RFL_FLAG(FSAND) NW_RFL_FLAG(FSEQ) NW_RFL_FLAG(FSOR) NW_RFL_FLAG(FSSET)
    NW_RFL_FLAG(FMAND) NW_RFL_FLAG(FMEQ) NW_RFL_FLAG(FMOR)
    NW_RFL_FLAG(FCAND) NW_RFL_FLAG(FCEQ) NW_RFL_FLAG(FCOR) NW_RFL_FLAG(FCGET)
#undef NW_RFL_FLAG
#if defined(NW_NOJIT_VU1_LOWER128) && NW_NOJIT_VU1_LOWER128
#define NW_RFL_MEM(K) if(leaf==VU1MI_##K||leaf==NWVU1GetLower128Leaf(VU1MI_##K,code))return FlagLower::K;
#else
#define NW_RFL_MEM(K) if(leaf==VU1MI_##K)return FlagLower::K;
#endif
    NW_RFL_MEM(LQI) NW_RFL_MEM(SQI) NW_RFL_MEM(LQD) NW_RFL_MEM(SQD)
#undef NW_RFL_MEM
    return FlagLower::None;
}
#elif defined(NW_RFL_V1)
static void FlagLowerExact(Context& c,const C::Record* cursor){
    const auto* r=reinterpret_cast<const Record*>(cursor);
    const auto& a=*static_cast<const Action*>(r->body);
    c.vu->cycle=c.base+r->cycleOff;c.vu->VIBackupCycles=Age(c,r->age);
    c.vu->code=a.lower;a.lowerLeaf();
    [[clang::musttail]] return Next(c,cursor);
}
#else
template<FlagLower K>
static void FlagLowerRun(NW_RF_ARGS){
    vu->cycle=c.base+r->cycleOff;vu->VIBackupCycles=Age(c,r->age);
    vu->code=NW_VU1_RUN_CODE(r);
    constexpr bool load=K==FlagLower::LQI||K==FlagLower::LQD;
    constexpr bool store=K==FlagLower::SQI||K==FlagLower::SQD;
    if constexpr(load||store){
        constexpr bool decrement=K==FlagLower::LQD||K==FlagLower::SQD;
        auto& vi=*reinterpret_cast<u16*>(reinterpret_cast<u8*>(vu)+u16(r->aux));
        auto* vf=reinterpret_cast<u32*>(reinterpret_cast<u8*>(vu)+u16(r->aux>>16));
        const unsigned reg=r->packet.fs;
        NWVU1FastLower::BackupVI(*vu,reg);
        const u16 stepped=u16(vi-unsigned(decrement));
        if constexpr(decrement){if(r->packet.fd)vi=stepped;}
        auto* mem=reinterpret_cast<u32*>(memory+((u32(stepped)*16)&0x3fffu));
        if constexpr(load){
#if NW_NOJIT_VU1_FAST_BLEND_STORE
            if(r->packet.ft)NWVU1FastLower::CopyMaskedVF(vf,mem,r->packet.guestMask);
#else
            if(r->packet.ft)NWVU1FastLower::CopyMasked(vf,mem,r->packet.guestMask);
#endif
        }else NWVU1FastLower::CopyMasked(mem,vf,r->packet.guestMask);
        if constexpr(!decrement){if(r->packet.fd)++vi;}
    }else if constexpr(K==FlagLower::FSSET){
        live=Pack(u32(live),(u32(r->aux)&0xfc0u)|(u32(live>>32)&0x3fu));
    }else {
        u16 value;
        const unsigned dest=r->packet.ft;
        if(dest){
            if constexpr(K==FlagLower::FSAND)value=(u32(published>>32)&0xfffu)&u32(r->aux);
            if constexpr(K==FlagLower::FSEQ)value=(u32(published>>32)&0xfffu)==u32(r->aux);
            if constexpr(K==FlagLower::FSOR)value=(u32(published>>32)&0xfffu)|u32(r->aux);
            if constexpr(K==FlagLower::FMAND)value=vu->VI[r->packet.fs].US[0]&u16(published);
            if constexpr(K==FlagLower::FMEQ)value=vu->VI[r->packet.fs].US[0]==u16(published);
            if constexpr(K==FlagLower::FMOR)value=vu->VI[r->packet.fs].US[0]|u16(published);
            if constexpr(K==FlagLower::FCAND)value=((vu->VI[REG_CLIP_FLAG].UL&0xffffffu)&u32(r->aux))!=0;
            if constexpr(K==FlagLower::FCEQ)value=(vu->VI[REG_CLIP_FLAG].UL&0xffffffu)==u32(r->aux);
            if constexpr(K==FlagLower::FCOR)value=((vu->VI[REG_CLIP_FLAG].UL&0xffffffu)|u32(r->aux))==0xffffffu;
            if constexpr(K==FlagLower::FCGET)value=vu->VI[REG_CLIP_FLAG].UL&0xfffu;
            vu->VI[dest].US[0]=value;
        }
    }
    [[clang::musttail]] return Next(NW_RF_PASS);
}
inline bool BindFlagLower(BuildRecord& r,void(*leaf)(),u32 code){
    const auto kind=SelectFlagLower(leaf,code);
    r.packet.originalCode=code;
#if defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS
    r.ialuCycle=code;
#endif
    r.packet.fs=(code>>11)&15u;r.packet.ft=(code>>16)&15u;
    r.aux=(((code>>21)&1u)<<11)|(code&0x7ffu);
#define NW_RFL_BIND(K) case FlagLower::K:r.handler=FlagLowerRun<FlagLower::K>;break;
    switch(kind){
        NW_RFL_BIND(FSAND) NW_RFL_BIND(FSEQ) NW_RFL_BIND(FSOR) NW_RFL_BIND(FSSET)
        NW_RFL_BIND(FMAND) NW_RFL_BIND(FMEQ) NW_RFL_BIND(FMOR) NW_RFL_BIND(FCGET)
        case FlagLower::FCAND:r.handler=FlagLowerRun<FlagLower::FCAND>;r.packet.ft=1;r.aux=code&0xffffffu;break;
        case FlagLower::FCEQ:r.handler=FlagLowerRun<FlagLower::FCEQ>;r.packet.ft=1;r.aux=code&0xffffffu;break;
        case FlagLower::FCOR:r.handler=FlagLowerRun<FlagLower::FCOR>;r.packet.ft=1;r.aux=code&0xffffffu;break;
        NW_RFL_BIND(LQI) NW_RFL_BIND(SQI) NW_RFL_BIND(LQD) NW_RFL_BIND(SQD)
        default:return false;
    }
#undef NW_RFL_BIND
    if(kind==FlagLower::LQI||kind==FlagLower::SQI||kind==FlagLower::LQD||kind==FlagLower::SQD){
        const bool load=kind==FlagLower::LQI||kind==FlagLower::LQD;
        const unsigned fs=(code>>11)&31u,ft=(code>>16)&31u;
        const unsigned reg=(load?fs:ft)&15u;
        r.packet.fs=reg;r.packet.ft=ft;r.packet.guestMask=(code>>21)&15u;
        r.packet.fd=kind==FlagLower::LQD?reg!=0:(load?fs:ft)!=0;
        r.aux=u64(offsetof(VURegs,VI)+reg*sizeof(VURegs::VI[0]))|
            (u64(offsetof(VURegs,VF)+(load?ft:fs)*16u)<<16);
    }
    return true;
}
#endif
