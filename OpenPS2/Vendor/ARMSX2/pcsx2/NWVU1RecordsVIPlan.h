// SPDX-License-Identifier: GPL-3.0-or-later
#if defined(NW_RVP_DECLARE)
enum class VIPlanKind : u8 { None,IADDIU,ISUBIU,IADDI,IADD,ISUB,IAND,IOR,
    MTIR,ILW,ILWR,LQI,SQI,LQD,SQD };
VIPlanKind SelectVIPlanStep(void(*)(),u32);
#elif defined(NW_RVP_DECODE)
VIPlanKind SelectVIPlanStep(void(*leaf)(),u32 code){
#if defined(NW_NOJIT_VU1_LOWER128) && NW_NOJIT_VU1_LOWER128
#define NW_RVP_STEP(K) if(leaf==VU1MI_##K||leaf==NWVU1GetLower128Leaf(VU1MI_##K,code))return VIPlanKind::K;
#else
#define NW_RVP_STEP(K) if(leaf==VU1MI_##K)return VIPlanKind::K;
#endif
    NW_RVP_STEP(LQI) NW_RVP_STEP(SQI) NW_RVP_STEP(LQD) NW_RVP_STEP(SQD)
#undef NW_RVP_STEP
    return VIPlanKind::None;
}
#else
#if defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS
using VICycle=u64;
#else
using VICycle=u8;
#endif
constexpr int VIPartialSource(int unknown,int fallback){return 16+unknown*4+fallback;}
template<int Source>
[[gnu::always_inline]] inline void PlannedVIBackup(VURegs& v,unsigned reg){
    if constexpr(Source==-2||Source==-3||Source==-4||Source==-5)return;
    else if constexpr(Source==-1)NWVU1FastLower::BackupVI(v,reg);
    else if constexpr(Source>=16){
        constexpr int unknown=(Source-16)/4,fallback=(Source-16)%4;
        const u16 cur=v.VI[reg].US[0];
        const u8 now=u8(v.cycle);
        u16 old=fallback?v.VIWrites[fallback-1].old:cur;
        if(v.VIWrites[2].reg==reg&&u8(now-v.VIWrites[2].cyc)<=3)old=v.VIWrites[2].old;
        else if constexpr(unknown==2){
            if(v.VIWrites[1].reg==reg&&u8(now-v.VIWrites[1].cyc)<=3)old=v.VIWrites[1].old;
        }
        NW_VI_PUSH(v,cur,reg,now);
        v.VIBackupCycles=NWVU1FastLower::kBackupWindow;
        v.VIRegNumber=reg;v.VIOldValue=old;
    }
    else {
        const u16 cur=v.VI[reg].US[0];
        u16 old=cur;
        if constexpr(Source>=1&&Source<=3)old=v.VIWrites[Source-1].old;
        if constexpr(Source==4)std::memset(v.VIWrites,0,sizeof v.VIWrites);
        NW_VI_PUSH(v,cur,reg,u8(v.cycle));
        v.VIBackupCycles=NWVU1FastLower::kBackupWindow;
        v.VIRegNumber=reg;v.VIOldValue=old;
    }
}
#if defined(NW_NOJIT_VU1_VI_WRITER_LEAN) && NW_NOJIT_VU1_VI_WRITER_LEAN
template<VIPlanKind K,int Source>
[[gnu::always_inline]] inline bool VIHeaderCycle(const FastRecord* r){
    if constexpr(Source==-3||Source==-4||Source==-5)return false;
    else if constexpr(Source!=-2)return true;
    else return (r->packet.fs&1u)!=0;
}
template<VIPlanKind K>
[[gnu::always_inline]] inline bool VIHeaderCode(const FastRecord* r){
    if constexpr(K==VIPlanKind::LQI||K==VIPlanKind::SQI||K==VIPlanKind::LQD||K==VIPlanKind::SQD)return (r->packet.fs&2u)!=0;
    else return false;
}
[[gnu::always_inline]] inline void PlannedFullBackup(VURegs& v,unsigned reg,u8 age,VICycle now){
    if(age==0)std::memset(v.VIWrites,0,sizeof v.VIWrites);
    const u16 cur=v.VI[reg].US[0];
    u16 old=cur;
    for(int i=2;i>=0;i--){
        const VIWriteRec& w=v.VIWrites[i];
        if(w.reg==reg&&u8(now-w.cyc)<=3){old=w.old;break;}
    }
    NW_VI_PUSH(v,cur,reg,now);
    v.VIBackupCycles=NWVU1FastLower::kBackupWindow;
    v.VIRegNumber=reg;v.VIOldValue=old;
}
#if defined(NW_NOJIT_VU1_VI_WRITER_QUIET) && NW_NOJIT_VU1_VI_WRITER_QUIET
[[gnu::always_inline]] inline void QuietBackupPair(VURegs& v,unsigned reg,u16 old){
    static_assert(offsetof(VURegs,VIRegNumber)==offsetof(VURegs,VIOldValue)+4);
    const u64 pair=u64(old)|(u64(reg)<<32);
    std::memcpy(&v.VIOldValue,&pair,sizeof pair);
}
[[gnu::always_inline]] inline void QuietFullBackup(VURegs& v,unsigned reg,u16 cur,u8 age,VICycle now){
    if(age==0)std::memset(v.VIWrites,0,sizeof v.VIWrites);
    u16 old=cur;
    for(int i=2;i>=0;i--){
        const VIWriteRec& w=v.VIWrites[i];
        if(w.reg==reg&&u8(now-w.cyc)<=3){old=w.old;break;}
    }
    NW_VI_PUSH(v,cur,reg,now);
    QuietBackupPair(v,reg,old);
}
template<int Source>
[[gnu::always_inline]] inline void QuietVIBackup(VURegs& v,unsigned reg,u16 cur,VICycle now){
    if constexpr(Source==-2||Source==-3||Source==-4||Source==-5)return;
    else {
        u16 old=cur;
        if constexpr(Source>=16){
            constexpr int unknown=(Source-16)/4,fallback=(Source-16)%4;
            if constexpr(fallback!=0)old=v.VIWrites[fallback-1].old;
            if(v.VIWrites[2].reg==reg&&u8(now-v.VIWrites[2].cyc)<=3)old=v.VIWrites[2].old;
            else if constexpr(unknown==2){
                if(v.VIWrites[1].reg==reg&&u8(now-v.VIWrites[1].cyc)<=3)old=v.VIWrites[1].old;
            }
        }else {
            if constexpr(Source>=1&&Source<=3)old=v.VIWrites[Source-1].old;
            if constexpr(Source==4)std::memset(v.VIWrites,0,sizeof v.VIWrites);
        }
        NW_VI_PUSH(v,cur,reg,now);
        QuietBackupPair(v,reg,old);
    }
}
#endif
template<VIPlanKind K,int Source,bool AgeKnown=false,bool Quiet=false>
static void VIWriter(NW_RF_ARGS){
    auto& v=*vu;
    const VICycle now=VICycle(c.base+r->cycleOff);
    if constexpr(Source==-3||Source==-4||Source==-5){
        if constexpr(Source==-5)std::memset(v.VIWrites,0,sizeof v.VIWrites);
        else if constexpr(Source==-3&&Quiet){
            if(c.recordsBackup<=u8(r->age))std::memset(v.VIWrites,0,sizeof v.VIWrites);
        }
        else if constexpr(Source==-3){if(!Age(c,r->age))std::memset(v.VIWrites,0,sizeof v.VIWrites);}
        NW_VI_PUSH(v,v.VI[r->packet.fd].US[0],r->packet.fd,now);
    }
    u8 age=0;
    if constexpr(Quiet){
        if constexpr(Source==-1)age=AgeKnown?u8(r->ialuCycle):u8(c.recordsBackup>u8(r->age));
    }else {
    if(VIHeaderCycle<K,Source>(r)){v.cycle=c.base+r->cycleOff;age=AgeKnown?u8(r->ialuCycle):Age(c,r->age);v.VIBackupCycles=age;}
    if(VIHeaderCode<K>(r))v.code=WholePacket(c,r).originalCode;
    }
    const unsigned reg=r->packet.fd;
    auto& dest=*reinterpret_cast<u16*>(reinterpret_cast<u8*>(vu)+r->packet.destinationOffset);
    const auto backup=[&]{
#if defined(NW_NOJIT_VU1_VI_WRITER_QUIET) && NW_NOJIT_VU1_VI_WRITER_QUIET
        if constexpr(Quiet){
            if constexpr(Source==-1)QuietFullBackup(v,reg,dest,age,now);
            else QuietVIBackup<Source>(v,reg,dest,now);
            return;
        }
#endif
        if constexpr(Source==-1)PlannedFullBackup(v,reg,age,now);
        else PlannedVIBackup<Source>(v,reg);
    };
    const auto& src=*reinterpret_cast<const u16*>(reinterpret_cast<const u8*>(vu)+r->packet.operandOffset);
    constexpr bool load=K==VIPlanKind::LQI||K==VIPlanKind::LQD;
    constexpr bool store=K==VIPlanKind::SQI||K==VIPlanKind::SQD;
    if constexpr(load||store){
        constexpr bool decrement=K==VIPlanKind::LQD||K==VIPlanKind::SQD;
        backup();
        const u16 stepped=u16(dest+u16(r->aux));
        if constexpr(decrement){if(r->packet.ft)dest=stepped;}
        auto* mem=reinterpret_cast<u32*>(memory+((u32(stepped)*16)&0x3fffu));
        auto* vf=reinterpret_cast<u32*>(reinterpret_cast<u8*>(vu)+r->bytePC);
        if constexpr(load){if(r->bytePC!=offsetof(VURegs,VF))NWVU1FastLower::CopyMasked(vf,mem,r->packet.guestMask);}
        else NWVU1FastLower::CopyMasked(mem,vf,r->packet.guestMask);
        if constexpr(!decrement){if(r->packet.ft)dest=u16(dest+1u);}
    }else if(Source!=-2||reg){
        backup();
        if constexpr(K==VIPlanKind::MTIR){
            std::memcpy(&dest,reinterpret_cast<const u8*>(vu)+r->bytePC,sizeof dest);
        }else if constexpr(K==VIPlanKind::ILW||K==VIPlanKind::ILWR){
            const u32 address=(u32(src)*16u+u16(r->aux))&0x3fffu;
            std::memcpy(&dest,memory+address+r->bytePC,sizeof dest);
        }else if constexpr(K==VIPlanKind::IADDIU||K==VIPlanKind::ISUBIU||K==VIPlanKind::IADDI){
            dest=u16(src+u16(r->aux));
        }else {
            const auto& rhs=*reinterpret_cast<const u16*>(reinterpret_cast<const u8*>(vu)+r->slotOffset);
            if constexpr(K==VIPlanKind::IADD)dest=u16(src+rhs);
            if constexpr(K==VIPlanKind::ISUB)dest=u16(src-rhs);
            if constexpr(K==VIPlanKind::IAND)dest=src&rhs;
            if constexpr(K==VIPlanKind::IOR)dest=src|rhs;
        }
    }
#if NW_NOJIT_VU1_FAST_FOLD
    if(r->Fuse()&FoldCapture)CaptureFlags(vu,live,r->FoldSlot());
#endif
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#else
template<VIPlanKind K,int Source>
static void VIWriter(NW_RF_ARGS){
    auto& v=*vu;
    if constexpr(Source==-3){
        if(!Age(c,r->age))std::memset(v.VIWrites,0,sizeof v.VIWrites);
        NW_VI_PUSH(v,v.VI[r->packet.fd].US[0],r->packet.fd,u8(c.base+r->cycleOff));
    }
    if(r->packet.fs&1u){v.cycle=c.base+r->cycleOff;v.VIBackupCycles=Age(c,r->age);}
    if(r->packet.fs&2u)v.code=WholePacket(c,r).originalCode;
    auto& dest=*reinterpret_cast<u16*>(reinterpret_cast<u8*>(vu)+r->packet.destinationOffset);
    const auto& src=*reinterpret_cast<const u16*>(reinterpret_cast<const u8*>(vu)+r->packet.operandOffset);
    constexpr bool load=K==VIPlanKind::LQI||K==VIPlanKind::LQD;
    constexpr bool store=K==VIPlanKind::SQI||K==VIPlanKind::SQD;
    if constexpr(load||store){
        constexpr bool decrement=K==VIPlanKind::LQD||K==VIPlanKind::SQD;
        PlannedVIBackup<Source>(v,r->packet.fd);
        const u16 stepped=u16(dest+u16(r->aux));
        if constexpr(decrement){if(r->packet.ft)dest=stepped;}
        auto* mem=reinterpret_cast<u32*>(memory+((u32(stepped)*16)&0x3fffu));
        auto* vf=reinterpret_cast<u32*>(reinterpret_cast<u8*>(vu)+r->bytePC);
        if constexpr(load){if(r->bytePC!=offsetof(VURegs,VF))NWVU1FastLower::CopyMasked(vf,mem,r->packet.guestMask);}
        else NWVU1FastLower::CopyMasked(mem,vf,r->packet.guestMask);
        if constexpr(!decrement){if(r->packet.ft)dest=u16(dest+1u);}
    }else if(r->packet.fd){
        PlannedVIBackup<Source>(v,r->packet.fd);
        if constexpr(K==VIPlanKind::MTIR){
            std::memcpy(&dest,reinterpret_cast<const u8*>(vu)+r->bytePC,sizeof dest);
        }else if constexpr(K==VIPlanKind::ILW||K==VIPlanKind::ILWR){
            const u32 address=(u32(src)*16u+u16(r->aux))&0x3fffu;
            std::memcpy(&dest,memory+address+r->bytePC,sizeof dest);
        }else if constexpr(K==VIPlanKind::IADDIU||K==VIPlanKind::ISUBIU||K==VIPlanKind::IADDI){
            dest=u16(src+u16(r->aux));
        }else {
            const auto& rhs=*reinterpret_cast<const u16*>(reinterpret_cast<const u8*>(vu)+r->slotOffset);
            if constexpr(K==VIPlanKind::IADD)dest=u16(src+rhs);
            if constexpr(K==VIPlanKind::ISUB)dest=u16(src-rhs);
            if constexpr(K==VIPlanKind::IAND)dest=src&rhs;
            if constexpr(K==VIPlanKind::IOR)dest=src|rhs;
        }
    }
#if NW_NOJIT_VU1_FAST_FOLD
    if(r->Fuse()&FoldCapture)CaptureFlags(vu,live,r->FoldSlot());
#endif
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#endif
struct VIHistoryPlan {
    struct Tag {bool known=false;u8 reg=0,cycle=0;};
    Tag tags[3]{};
    int Writer(unsigned reg,u32 cycle,u16 age){
        const bool unknownAge=age&256u;
        const bool clear=!unknownAge&&(age&255u)>=4u;
        if(clear)for(auto& t:tags)t={true,0,0};
        int source=unknownAge?-1:0;
        if(!unknownAge){
#if defined(NW_NOJIT_VU1_VI_PARTIAL_SCAN) && NW_NOJIT_VU1_VI_PARTIAL_SCAN
            int unknown=0;
            while(unknown<3&&!tags[2-unknown].known)++unknown;
            for(int i=2-unknown;i>=0;--i)
                if(tags[i].reg==reg&&u8(cycle-tags[i].cycle)<=3u){source=i+1;break;}
            if(unknown==3)source=-1;
            else if(unknown)source=VIPartialSource(unknown,source);
#else
            for(int i=2;i>=0;--i){
                if(!tags[i].known){source=-1;break;}
                if(tags[i].reg==reg&&u8(cycle-tags[i].cycle)<=3u){source=i+1;break;}
            }
#endif
        }
        if(clear)source=4;
        if(unknownAge)for(auto& t:tags)t={};
        tags[2]=tags[1];tags[1]=tags[0];tags[0]={true,u8(reg),u8(cycle)};
        return source;
    }
};
template<int Source,bool AgeKnown=false,bool Quiet=false>
inline FastHandler VIWriterHandler(VIPlanKind k){
#define NW_RVP_CASE(K) case VIPlanKind::K:return VIWriter<VIPlanKind::K,Source,AgeKnown,Quiet>;
    switch(k){
        NW_RVP_CASE(IADDIU) NW_RVP_CASE(ISUBIU) NW_RVP_CASE(IADDI)
        NW_RVP_CASE(IADD) NW_RVP_CASE(ISUB) NW_RVP_CASE(IAND) NW_RVP_CASE(IOR)
        NW_RVP_CASE(MTIR) NW_RVP_CASE(ILW) NW_RVP_CASE(ILWR)
        NW_RVP_CASE(LQI) NW_RVP_CASE(SQI) NW_RVP_CASE(LQD) NW_RVP_CASE(SQD)
        default:return nullptr;
    }
#undef NW_RVP_CASE
}
inline void PlanVI(FastRecords& records){
    VIHistoryPlan history;
    for(auto& r:records){
        VIPlanKind kind=VIPlanKind::None;bool backup=true,codeHeader=false;
        u32 code=u32(r.aux);unsigned mask=15;
#define NW_RVP_KIND(K) if(r.handler==Lower<LK::K,true>||r.handler==Lower<LK::K,false>){kind=VIPlanKind::K;backup=r.handler==Lower<LK::K,true>;}
        NW_RVP_KIND(IADDIU) NW_RVP_KIND(ISUBIU) NW_RVP_KIND(IADDI)
        NW_RVP_KIND(IADD) NW_RVP_KIND(ISUB) NW_RVP_KIND(IAND) NW_RVP_KIND(IOR)
        NW_RVP_KIND(MTIR) NW_RVP_KIND(ILW) NW_RVP_KIND(ILWR) NW_RVP_KIND(LQI) NW_RVP_KIND(SQI)
#undef NW_RVP_KIND
#if NW_NOJIT_VU1_RECORDS_FLAG_LOWERS
#define NW_RVP_FLAG(K) if(r.handler==FlagLowerRun<FlagLower::K>){kind=VIPlanKind::K;code=r.packet.originalCode;codeHeader=true;mask=(code>>21)&15u;}
        NW_RVP_FLAG(LQI) NW_RVP_FLAG(SQI) NW_RVP_FLAG(LQD) NW_RVP_FLAG(SQD)
#undef NW_RVP_FLAG
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
        if(r.handler==ExactLower){
            kind=SelectVIPlanStep(r.packet.legacy,code);codeHeader=true;mask=(code>>21)&15u;
            if(kind==VIPlanKind::None)history={};
        }
#endif
#if NW_NOJIT_VU1_RECORDS_KICK
        if(r.handler==KickLeaf||r.handler==KickCheckpoint)history={};
#endif
        #if NW_NOJIT_VU1_RECORDS_COVER3
        if(r.handler==ConflictPair)history={};
#endif
        if(kind==VIPlanKind::None)continue;
        const unsigned fs=(code>>11)&31u,ft=(code>>16)&31u;
        const bool load=kind==VIPlanKind::LQI||kind==VIPlanKind::LQD;
        const bool store=kind==VIPlanKind::SQI||kind==VIPlanKind::SQD;
        const bool decrement=kind==VIPlanKind::LQD||kind==VIPlanKind::SQD;
        const bool binary=kind==VIPlanKind::IADD||kind==VIPlanKind::ISUB||kind==VIPlanKind::IAND||kind==VIPlanKind::IOR;
        const unsigned reg=(load?fs:binary?code>>6:ft)&15u;
        int source=backup&&reg?history.Writer(reg,r.cycleOff,r.age):-2;
        switch(source){
#define NW_RVP_SOURCE(S) case S:r.handler=VIWriterHandler<S>(kind);break;
            NW_RVP_SOURCE(-2) NW_RVP_SOURCE(-1) NW_RVP_SOURCE(0)
            NW_RVP_SOURCE(1) NW_RVP_SOURCE(2) NW_RVP_SOURCE(3) NW_RVP_SOURCE(4)
#if defined(NW_NOJIT_VU1_VI_PARTIAL_SCAN) && NW_NOJIT_VU1_VI_PARTIAL_SCAN
            NW_RVP_SOURCE(20) NW_RVP_SOURCE(21) NW_RVP_SOURCE(22) NW_RVP_SOURCE(24) NW_RVP_SOURCE(25)
#endif
#undef NW_RVP_SOURCE
        }
        r.packet.originalCode=code;r.packet.fs=unsigned(backup)|(unsigned(codeHeader)<<1);
        r.packet.fd=reg;r.packet.ft=decrement&&load?reg!=0:(load?fs:ft)!=0;
        r.packet.guestMask=mask;
        r.packet.destinationOffset=u16(offsetof(VURegs,VI)+reg*sizeof(VURegs::VI[0]));
        r.packet.operandOffset=u16(offsetof(VURegs,VI)+(fs&15u)*sizeof(VURegs::VI[0]));
        r.slotOffset=u16(offsetof(VURegs,VI)+(ft&15u)*sizeof(VURegs::VI[0]));
        if(load||store){r.bytePC=offsetof(VURegs,VF)+(load?ft:fs)*16u;r.aux=decrement?u16(-1):0;}
        else if(kind==VIPlanKind::MTIR)r.bytePC=offsetof(VURegs,VF)+fs*16u+((code>>21)&3u)*4u;
        else if(kind==VIPlanKind::ILW||kind==VIPlanKind::ILWR){
            r.aux=kind==VIPlanKind::ILW?u16((s32(code<<21)>>21)*16):0;
            r.bytePC=NWVU1IntLowers::IlwHalf(code)*2u;
        }else {
            const unsigned imm=((code>>10)&0x7800u)|(code&0x7ffu);
            r.aux=kind==VIPlanKind::IADDI?u16(s32(code<<21)>>27):
                kind==VIPlanKind::ISUBIU?u16(-imm):u16(imm);
        }
    }
}
#endif
