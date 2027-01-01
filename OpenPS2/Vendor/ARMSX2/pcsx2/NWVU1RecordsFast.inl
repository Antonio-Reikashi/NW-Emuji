// SPDX-License-Identifier: GPL-3.0-or-later
namespace Fast {
#define NW_RF_ARGS Context& c,const FastRecord* r,VURegs* vu,u8* memory,u64 live,u64 published
#define NW_RF_PASS c,r,vu,memory,live,published
[[gnu::always_inline]] inline u64 Pack(u32 mac,u32 status){return u64(mac)|(u64(status)<<32);}
[[gnu::always_inline]] inline u64 Live(const VURegs& v){return Pack(v.macflag,v.statusflag);}
[[gnu::always_inline]] inline u64 Published(const VURegs& v){return Pack(v.VI[REG_MAC_FLAG].UL,v.VI[REG_STATUS_FLAG].UL);}
#if defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS
[[gnu::noinline]] static const NWVU1CachedArithmetic::Packet& WholePacket(const Context& c,const FastRecord* r){
    const auto& s=*c.block->operationRecords;
    const auto in=[r](const RunRecords& run){return r>=run.data()&&r<run.data()+run.size();};
    if(in(s.fastRun))return s.fastPackets[r-s.fastRun.data()];
    if(in(s.kickFastRun))return s.kickFastPackets[r-s.kickFastRun.data()];
#if defined(NW_NOJIT_VU1_ADMIT_SKIP) && NW_NOJIT_VU1_ADMIT_SKIP
    if(in(s.fastSafeRun))return s.fastSafePackets[r-s.fastSafeRun.data()];
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
    if(in(s.fastBoundedRun))return s.fastBoundedPackets[r-s.fastBoundedRun.data()];
#endif
    return s.kickFastBoundedPackets[r-s.kickFastBoundedRun.data()];
}
#else
[[gnu::always_inline]] inline const NWVU1CachedArithmetic::Packet& WholePacket(const Context&,const FastRecord* r){return r->packet;}
#endif
[[gnu::always_inline]] inline void Flush(VURegs& v,u64 live,u64 published){
    v.macflag=u32(live);v.statusflag=u32(live>>32);
    v.VI[REG_MAC_FLAG].UL=u32(published);v.VI[REG_STATUS_FLAG].UL=u32(published>>32);
}
[[gnu::always_inline]] inline void Next(NW_RF_ARGS){
    const auto* next=r+1;
#if (NW_NOJIT_VU1_RECORDS_COVERAGE || NW_NOJIT_VU1_RECORDS_KICK) && NW_NOJIT_VU1_RECORDS_STATS
    NWVU1RecordsStats::Add(NWVU1RecordsStats::Records);
    NWVU1RecordsStats::Add(NWVU1RecordsStats::Kinds+(next->age>>9));
#endif
    [[clang::musttail]] return next->handler(c,next,vu,memory,live,published);
}
#if NW_NOJIT_VU1_RECORDS_LIVENESS
inline const HeaderState* Header(const Context& c,const FastRecord& r){
#if NW_NOJIT_VU1_FAST_FOLD
    const u32 index=r.ialuCycle&0xffffffu;
    return index?c.block->operationRecords->headers[index-1].get():nullptr;
#else
    return r.ialuCycle?c.block->operationRecords->headers[r.ialuCycle-1].get():nullptr;
#endif
}
inline void Observe(Context& c,const HeaderState& h){
    const auto inherited=c.lastWriter;const auto bases=c.lastBase;
    const auto ialu=c.lastIaluWriter;const auto ialuBases=c.lastIaluBase;
    for(unsigned i=0;i<4;++i){
        if(h.fmac[i]){c.lastWriter[i]=h.fmac[i];c.lastBase[i]=c.base;}
        if(h.ialu[i]){c.lastIaluWriter[i]=h.ialu[i];c.lastIaluBase[i]=c.base;}
    }
    C::MaterializeHeaders(c);
    c.lastWriter=inherited;c.lastBase=bases;
    c.lastIaluWriter=ialu;c.lastIaluBase=ialuBases;
}
inline u64 RecoverPublish(const VURegs& v,u16 offset,u64 published){
    const auto& s=*reinterpret_cast<const std::remove_reference_t<decltype(v.fmac[0])>*>(reinterpret_cast<const u8*>(&v)+offset);
    return Pack(s.macflag,(u32(published>>32)&0xFF0)|(s.statusflag&0x3C0)|(s.statusflag&0xF));
}
static void Headers(NW_RF_ARGS){
    Observe(c,*reinterpret_cast<const HeaderState*>(r->aux));
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#endif
template<LK Mem>
#if NW_NOJIT_VU1_FAST_UPPER2
[[gnu::always_inline]] inline void Memory(VURegs* vu,u8* memory,const u64& packed){
    u16 field[3];NWVU1Upper2::MemoryFields(packed,field);
    const u64 fields=u64(field[0])|(u64(field[1])<<16)|(u64(field[2])<<32);
    const auto* base=reinterpret_cast<const u16*>(reinterpret_cast<const u8*>(vu)+field[0]);
    const u32 address=(u32(*base)*16+field[2])&0x3fffu;
    auto* vf=reinterpret_cast<u8*>(vu)+field[1];
#else
[[gnu::always_inline]] inline void Memory(VURegs* vu,u8* memory,u64 fields){
    const auto* base=reinterpret_cast<const u16*>(reinterpret_cast<const u8*>(vu)+u16(fields));
    const u32 address=(u32(*base)*16+u16(fields>>32))&0x3fffu;
    auto* vf=reinterpret_cast<u8*>(vu)+u16(fields>>16);
#endif
    if constexpr(Mem==LK::SQ)std::memcpy(memory+address,vf,16);
    else if constexpr(Mem==LK::LQ){if(u16(fields>>16)!=offsetof(VURegs,VF))std::memcpy(vf,memory+address,16);}
}
#if NW_NOJIT_VU1_FAST_FOLD
enum : u8 { FoldPublish=1,FoldKindShift=1,FoldMemory=8,FoldLoad=16,FoldCapture=32 };
[[gnu::always_inline]] inline void CaptureFlags(VURegs* vu,u64 live,u16 offset){
    auto& slot=*reinterpret_cast<std::remove_reference_t<decltype(vu->fmac[0])>*>(reinterpret_cast<u8*>(vu)+offset);
    slot.macflag=u32(live);slot.statusflag=u32(live>>32);slot.clipflag=vu->clipflag;
}
[[gnu::always_inline]] inline u64 FoldedPublish(VURegs* vu,u64 published,const FastRecord* r){
    const auto& slot=*reinterpret_cast<const std::remove_reference_t<decltype(vu->fmac[0])>*>(reinterpret_cast<const u8*>(vu)+r->FoldSlot());
    const unsigned kind=r->Fuse()>>FoldKindShift;
    if(kind&1u)vu->VI[REG_CLIP_FLAG].UL=slot.clipflag;
    const u32 status=u32(published>>32);
    const u32 next=(kind&2u)?((status&0x30)|(slot.statusflag&0xFC0)|(slot.statusflag&0xF)):
        ((status&0xFF0)|(slot.statusflag&0x3C0)|(slot.statusflag&0xF));
    return Pack(slot.macflag,next);
}
[[gnu::always_inline]] inline void CompleteUpper(NW_RF_ARGS){
    if(r->Fuse()&FoldMemory){
        if(r->Fuse()&FoldLoad)Memory<LK::LQ>(vu,memory,r->aux);
        else Memory<LK::SQ>(vu,memory,r->aux);
    }
    if(r->Fuse()&FoldCapture)CaptureFlags(vu,live,r->slotOffset);
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#else
template<LK Mem,bool Capturing>
[[gnu::always_inline]] inline void CompleteUpper(NW_RF_ARGS){
    if constexpr(Mem!=LK::None)Memory<Mem>(vu,memory,r->aux);
    if constexpr(Capturing){
        auto& slot=*reinterpret_cast<std::remove_reference_t<decltype(vu->fmac[0])>*>(reinterpret_cast<u8*>(vu)+r->slotOffset);
#if NW_NOJIT_VU1_FAST_UPPER2
        static_assert(offsetof(std::remove_reference_t<decltype(slot)>,statusflag)==offsetof(std::remove_reference_t<decltype(slot)>,macflag)+4);
        std::memcpy(&slot.macflag,&live,8);slot.clipflag=vu->clipflag;
#else
        slot.macflag=u32(live);slot.statusflag=u32(live>>32);slot.clipflag=vu->clipflag;
#endif
    }
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#endif
template<LK Mem,bool Capturing>
[[gnu::noinline,gnu::cold]] static void UpperSlow(NW_RF_ARGS){
#if NW_NOJIT_VU1_RECORDS_LIVENESS && !NW_NOJIT_VU1_RECORDS_LIVENESS2
    if(const auto* h=Header(c,*r)){
        if(h->recoverPublish)published=RecoverPublish(*vu,h->publishOffset,published);
        Observe(c,*h);
    }
#endif
    Flush(*vu,live,published);
    vu->cycle=c.base+r->cycleOff;vu->VIBackupCycles=Age(c,r->age);
    {const auto& packet=WholePacket(c,r);packet.execute(Arithmetic(c),packet);}
    live=Live(*vu);published=Published(*vu);
#if defined(NW_NOJIT_VU1_ADMIT_SKIP) && NW_NOJIT_VU1_ADMIT_SKIP
    {
        const auto& stream=*c.block->operationRecords;
        if(!stream.NW_VU1_RUN(fastSafe).empty()&&r>=stream.NW_VU1_RUN(fast).data()&&r<stream.NW_VU1_RUN(fast).data()+stream.NW_VU1_RUN(fast).size())
        {
            r=stream.NW_VU1_RUN(fastSafe).data()+(r-stream.NW_VU1_RUN(fast).data());
        }
    }
#endif
    [[clang::musttail]] return
#if NW_NOJIT_VU1_FAST_FOLD
        CompleteUpper(NW_RF_PASS);
#else
        CompleteUpper<Mem,Capturing>(NW_RF_PASS);
#endif
}
#if NW_NOJIT_VU1_RECORDS_ALLMASK_VERIFY
struct AllMaskVerifyStats { u64 checked=0, mismatches=0; };
inline AllMaskVerifyStats s_allmask_verify;
template<Op O,unsigned M,bool BC,bool Discard>
[[gnu::noinline,gnu::cold]] static void AllMaskVerify(Context& c,const FastRecord* r,VURegs* vu,u64 live){
    auto* v=reinterpret_cast<u8*>(vu);
    const auto& p=r->packet;
    u32* dest=Discard?nullptr:reinterpret_cast<u32*>(v+p.destinationOffset);
    alignas(16) u32 fast[4]={},save[4]={};
    if(dest){std::memcpy(fast,dest,16);std::memcpy(save,dest,16);}
    u64 fastLive=live;
    if(!NWVU1Upper2::Run<unsigned(O),M,BC,Discard>(reinterpret_cast<const u32*>(v+r->bytePC),
        reinterpret_cast<const u32*>(v+p.operandOffset),vu->ACC.UL,fast,fastLive))return;
    const u32 mac=vu->macflag,status=vu->statusflag;
    vu->macflag=u32(live);vu->statusflag=u32(live>>32);
    p.execute(Arithmetic(c),p);
    const u64 refLive=Pack(vu->macflag,vu->statusflag);
    const bool same=fastLive==refLive&&(!dest||std::memcmp(fast,dest,16)==0);
    alignas(16) u32 ref[4]={};
    if(dest){std::memcpy(ref,dest,16);std::memcpy(dest,save,16);}
    vu->macflag=mac;vu->statusflag=status;
    auto& st=s_allmask_verify;
    ++st.checked;
    if(!same&&++st.mismatches<=16)
        Console.Error("@@NW_VU1_ALLMASK_VERIFY@@ mismatch op=%u mask=%u bc=%d discard=%d code=%08x fast=%08x,%08x,%08x,%08x/%016llx ref=%08x,%08x,%08x,%08x/%016llx",
            unsigned(O),M,int(BC),int(Discard),p.originalCode,fast[0],fast[1],fast[2],fast[3],(unsigned long long)fastLive,
            ref[0],ref[1],ref[2],ref[3],(unsigned long long)refLive);
    if((st.checked&((u64(1)<<20)-1))==0)
        Console.WriteLn("@@NW_VU1_ALLMASK_VERIFY@@ checked=%llu mismatches=%llu",(unsigned long long)st.checked,(unsigned long long)st.mismatches);
}
#endif
#if NW_NOJIT_VU1_FAST_FOLD
template<Op O,unsigned M,bool BC,bool Discard=false>
#elif defined(NW_NOJIT_VU1_ADMIT_SKIP) && NW_NOJIT_VU1_ADMIT_SKIP
template<Op O,unsigned M,bool BC,bool Discard=false,LK Mem=LK::None,bool Capturing=false,bool Dead=false,bool Pre=false,unsigned Known=0>
#else
template<Op O,unsigned M,bool BC,bool Discard=false,LK Mem=LK::None,bool Capturing=false,bool Dead=false,bool Pre=false>
#endif
[[gnu::noinline]] static void Upper(NW_RF_ARGS) {
#if NW_NOJIT_VU1_FAST_UPPER2
    {
        auto* v=reinterpret_cast<u8*>(vu);
        const auto& p=r->packet;
#if defined(NW_NOJIT_VU1_PUBLISH_FUSE) && NW_NOJIT_VU1_PUBLISH_FUSE
        if constexpr(Pre){
            static_assert(Mem==LK::None);
            published=NWVU1Upper2::Publish<0>(reinterpret_cast<const u32*>(v+u16(r->aux)+offsetof(std::remove_reference_t<decltype(vu->fmac[0])>,macflag)),published);
        }
#endif
#if NW_NOJIT_VU1_RECORDS_ALLMASK_VERIFY
        if constexpr(!(M==15||M==14||M==7||M==1))AllMaskVerify<O,M,BC,Discard>(c,r,vu,live);
#endif
#if defined(NW_NOJIT_VU1_DEAD_FLAGS) && NW_NOJIT_VU1_DEAD_FLAGS
        constexpr bool DeadFlags=Dead;
#else
        constexpr bool DeadFlags=false;
#endif
#if defined(NW_NOJIT_VU1_ADMIT_SKIP) && NW_NOJIT_VU1_ADMIT_SKIP
        if(!NWVU1Upper2::Run<unsigned(O),M,BC,Discard,DeadFlags,Known>(reinterpret_cast<const u32*>(v+r->bytePC),
#else
        if(!NWVU1Upper2::Run<unsigned(O),M,BC,Discard,DeadFlags>(reinterpret_cast<const u32*>(v+r->bytePC),
#endif
            reinterpret_cast<const u32*>(v+p.operandOffset),vu->ACC.UL,
            reinterpret_cast<u32*>(v+p.destinationOffset),live)){
            [[clang::musttail]] return UpperSlow<Mem,Capturing>(NW_RF_PASS);
        }
        [[clang::musttail]] return CompleteUpper<Mem,Capturing>(NW_RF_PASS);
    }
#endif
#if NW_NOJIT_VU1_FAST_FOLD
    if(r->Fuse()&FoldPublish)published=FoldedPublish(vu,published,r);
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
        if constexpr(M==15||M==14||M==1) { [[clang::musttail]] return
#if NW_NOJIT_VU1_FAST_FOLD
            UpperSlow<LK::None,false>(NW_RF_PASS);
#else
            UpperSlow<Mem,Capturing>(NW_RF_PASS);
#endif
 }
        else { [[clang::musttail]] return
#if NW_NOJIT_VU1_FAST_FOLD
            UpperSlow<LK::None,false>(NW_RF_PASS);
#else
            UpperSlow<Mem,Capturing>(NW_RF_PASS);
#endif
 }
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
    auto* d=reinterpret_cast<std::uint32_t*>(reinterpret_cast<unsigned char*>(&v)+p.destinationOffset);
    if constexpr(!Discard){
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
    }
#if NW_NOJIT_VU1_FLAGS_SHORT
    live=NWVU1IPC::Flags(live,mac,cause);
#else
    live=Pack(flags.mac,flags.status);
#endif
#if NW_NOJIT_VU1_ARITH_COUNTERS
    NWVU1ArithCounters::Hit(unsigned(O),M,NWVU1ArithCounters::LeanAccept);
#endif
    [[clang::musttail]] return
#if NW_NOJIT_VU1_FAST_FOLD
        CompleteUpper(NW_RF_PASS);
#else
        CompleteUpper<Mem,Capturing>(NW_RF_PASS);
#endif
}

template<unsigned Kind>
static void Publish(NW_RF_ARGS){
    const auto& slot=*reinterpret_cast<const std::remove_reference_t<decltype(vu->fmac[0])>*>(reinterpret_cast<const u8*>(vu)+r->slotOffset);
    if constexpr(Kind&1u)vu->VI[REG_CLIP_FLAG].UL=slot.clipflag;
#if NW_NOJIT_VU1_FAST_UPPER2
    {
        static_assert(offsetof(std::remove_reference_t<decltype(slot)>,statusflag)==offsetof(std::remove_reference_t<decltype(slot)>,macflag)+4);
        published=NWVU1Upper2::Publish<Kind>(&slot.macflag,published);
        [[clang::musttail]] return Next(NW_RF_PASS);
    }
#endif
    const u32 status=u32(published>>32);
    const u32 next=(Kind&2u)?((status&0x30)|(slot.statusflag&0xFC0)|(slot.statusflag&0xF)):
        ((status&0xFF0)|(slot.statusflag&0x3C0)|(slot.statusflag&0xF));
    published=Pack(slot.macflag,next);
    [[clang::musttail]] return Next(NW_RF_PASS);
}
static void Capture(NW_RF_ARGS){
    auto& slot=*reinterpret_cast<std::remove_reference_t<decltype(vu->fmac[0])>*>(reinterpret_cast<u8*>(vu)+r->slotOffset);
    slot.macflag=u32(live);slot.statusflag=u32(live>>32);slot.clipflag=vu->clipflag;
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#if NW_NOJIT_VU1_UPPER_MISC_PACKETS
#if defined(NW_NOJIT_VU1_CAPTURE_FUSE2) && NW_NOJIT_VU1_CAPTURE_FUSE2
template<Op O,unsigned M,bool BC,bool Capturing=false,bool Pre=false>
#else
template<Op O,unsigned M,bool BC>
#endif
static void Misc(NW_RF_ARGS){
#if defined(NW_NOJIT_VU1_PUBLISH_FUSE) && NW_NOJIT_VU1_PUBLISH_FUSE
    if constexpr(Pre)published=NWVU1Upper2::Publish<0>(reinterpret_cast<const u32*>(reinterpret_cast<const u8*>(vu)+u16(r->aux)+
        offsetof(std::remove_reference_t<decltype(vu->fmac[0])>,macflag)),published);
#endif
#if defined(NW_NOJIT_VU1_MISC_LEAN) && NW_NOJIT_VU1_MISC_LEAN
    NWVU1UpperMisc::Run<O,M,BC>(*vu,r->packet);
#if defined(NW_NOJIT_VU1_CAPTURE_FUSE2) && NW_NOJIT_VU1_CAPTURE_FUSE2
    if constexpr(Capturing){
        auto& slot=*reinterpret_cast<std::remove_reference_t<decltype(vu->fmac[0])>*>(reinterpret_cast<u8*>(vu)+r->slotOffset);
        static_assert(offsetof(std::remove_reference_t<decltype(slot)>,statusflag)==offsetof(std::remove_reference_t<decltype(slot)>,macflag)+4);
        std::memcpy(&slot.macflag,&live,8);slot.clipflag=vu->clipflag;
    }
#endif
    [[clang::musttail]] return Next(NW_RF_PASS);
#endif
    Flush(*vu,live,published);

    NWVU1UpperMisc::Run<O,M,BC>(*vu,r->packet);
#if NW_NOJIT_VU1_ARITH_COUNTERS
    NWVU1ArithCounters::Hit(unsigned(O),M,NWVU1ArithCounters::MiscAccept);
#endif
    live=Live(*vu);published=Published(*vu);
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#endif
static void Ialu(NW_RF_ARGS){


    auto& slot=vu->ialu[r->slotOffset];
    std::memcpy(&slot.reg,&r->ialuReg,sizeof slot.reg);
    slot.sCycle=c.base+r->cycleOff;slot.Cycle=u32(r->ialuCycle);
    [[clang::musttail]] return Next(NW_RF_PASS);
}
template<LK Kind,bool Backup>
static void Lower(NW_RF_ARGS){

    auto& v=*vu;
    if constexpr(Backup){v.cycle=c.base+r->cycleOff;v.VIBackupCycles=Age(c,r->age);}
    if constexpr(Kind==LK::LQ||Kind==LK::SQ)Memory<Kind>(vu,memory,r->aux);
    else NWVU1FusedLower::Run<Kind,Backup>(v,u32(r->aux));
#if NW_NOJIT_VU1_FAST_FOLD
    if constexpr(!Backup)if(r->Fuse()&FoldCapture)CaptureFlags(vu,live,r->FoldSlot());
#endif
    [[clang::musttail]] return Next(NW_RF_PASS);
}
template<Extra Kind,unsigned M=0>
static void LowerExtra(NW_RF_ARGS){

    auto& v=*vu;const u32 code=u32(r->aux);
    if constexpr(Kind==Extra::LQ||Kind==Extra::SQ){
        const auto f=NWVU1FastLower::Decode(code);
        NWVU1FastLower::Execute(v,Kind==Extra::LQ?NWVU1FastLower::LQ:NWVU1FastLower::SQ,f);
    }else if constexpr(Kind==Extra::Mfp){
        const unsigned ft=(code>>16)&31u;
        if(ft){
            const uint32x4_t mask={M&8?~0u:0u,M&4?~0u:0u,M&2?~0u:0u,M&1?~0u:0u};
            vst1q_u32(v.VF[ft].UL,vbslq_u32(mask,vdupq_n_u32(v.VI[REG_P].UL),vld1q_u32(v.VF[ft].UL)));
        }
    }else if((code>>16)&31)NWVU1MoveNeon::Run<Kind==Extra::Rotate,M>(v,code);
    [[clang::musttail]] return Next(NW_RF_PASS);
}
template<BranchKind K,bool Handoff=false,unsigned AgeFixed=5,bool Quiet=false>
static void Branch(NW_RF_ARGS){


    auto& v=*vu;const u32 code=u32(r->aux);
    const u8 age=AgeFixed<5?u8(AgeFixed):Age(c,r->age);
    if constexpr(!Quiet){
        v.VIBackupCycles=age;
        v.VI[REG_TPC].UL=r->bytePC+8;
    }
    const unsigned is=(code>>11)&15u,it=(code>>16)&15u;
    u32 target;
    bool take=true;
    if constexpr(K==BranchKind::Jr||K==BranchKind::Jalr)target=v.VI[is].US[0]*8u;
    else {
        const s32 imm=s32(code<<21)>>21;
        if constexpr(Handoff)target=r->ialuCycle;
        else target=(r->bytePC+8+imm*8)&0x3fffu;
        if constexpr(K!=BranchKind::B&&K!=BranchKind::Bal){
            s16 src=v.VI[is].US[0],dst=v.VI[it].US[0];
            if(age>2){
                if(v.VIRegNumber==is)src=s16(v.VIOldValue);
                if(v.VIRegNumber==it)dst=s16(v.VIOldValue);
            }
            if constexpr(K==BranchKind::Eq)take=src==dst;
            if constexpr(K==BranchKind::Ne)take=src!=dst;
            if constexpr(K==BranchKind::Ltz)take=src<0;
            if constexpr(K==BranchKind::Gtz)take=src>0;
            if constexpr(K==BranchKind::Lez)take=src<=0;
            if constexpr(K==BranchKind::Gez)take=src>=0;
        }
    }
    if constexpr(K==BranchKind::Bal||K==BranchKind::Jalr)
        if(it)v.VI[it].US[0]=u16((r->bytePC+16)/8);
    if constexpr(Handoff){
        if(take){v.branchpc=target;v.branch=0;c.takenPC=target;c.taken=true;}
    }else
    if(take){v.branchpc=target;v.branch=1;}
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#if NW_NOJIT_VU1_RECORDS_KICK
[[gnu::always_inline]] inline void Jump(NW_RF_ARGS){
#if NW_NOJIT_VU1_RECORDS_STATS
    NWVU1RecordsStats::Add(NWVU1RecordsStats::Records);
    NWVU1RecordsStats::Add(NWVU1RecordsStats::Kinds+(r->age>>9));
#endif
    [[clang::musttail]] return r->handler(NW_RF_PASS);
}
static void KickCheckpoint(NW_RF_ARGS){
    auto& v=*vu;
    Flush(v,live,published);
    v.cycle=c.base+r->cycleOff;v.VIBackupCycles=Age(c,r->age);
    _vuXGKICKTransfer((v.cycle-v.xgkicklastcycle)-1,false);
    live=Live(v);published=Published(v);
    if(!v.xgkickenable){
        const auto& stream=*c.block->operationRecords;
#if NW_NOJIT_VU1_RECORDS_COVERAGE
        const auto* next=(c.unbounded?stream.NW_VU1_RUN(fast):stream.NW_VU1_RUN(fastBounded)).data()+r->bytePC;
#else
        const auto* next=stream.fast.data()+r->bytePC;
#endif
        [[clang::musttail]] return Jump(c,next,vu,memory,live,published);
    }
    [[clang::musttail]] return Next(NW_RF_PASS);
}
static void KickLeaf(NW_RF_ARGS){
    Flush(*vu,live,published);
    vu->cycle=c.base+r->cycleOff;vu->code=u32(r->aux);WholePacket(c,r).legacy();
    live=Live(*vu);published=Published(*vu);
    const auto& stream=*c.block->operationRecords;
#if NW_NOJIT_VU1_RECORDS_COVERAGE
    const auto* next=(c.unbounded?stream.NW_VU1_RUN(kickFast):stream.NW_VU1_RUN(kickFastBounded)).data()+r->bytePC;
#else
    const auto* next=stream.kickFast.data()+r->bytePC;
#endif
    [[clang::musttail]] return Jump(c,next,vu,memory,live,published);
}
#endif
static void EfuAdjust(NW_RF_ARGS){
    vu->efu.Cycle-=1;
    [[clang::musttail]] return Next(NW_RF_PASS);
}
template<bool Efu>
static void RetirePipe(NW_RF_ARGS){
    auto& v=*vu;
    if constexpr(Efu){v.efu.enable=0;v.VI[REG_P].UL=v.efu.reg.UL;c.pending&=u8(~2u);}
    else {
        v.fdiv.enable=0;v.VI[REG_Q].UL=v.fdiv.reg.UL;
        published=Pack(u32(published),(u32(published>>32)&0xFCF)|(v.fdiv.statusflag&0xC30));
        c.pending&=u8(~1u);
    }
    [[clang::musttail]] return Next(NW_RF_PASS);
}
template<bool Efu>
static void PipeLeaf(NW_RF_ARGS){
    Flush(*vu,live,published);


    vu->cycle=c.base+r->cycleOff;vu->code=u32(r->aux);WholePacket(c,r).legacy();
    live=Live(*vu);published=Published(*vu);
    [[clang::musttail]] return Next(NW_RF_PASS);
}
template<bool Efu>
static void IssuePipe(NW_RF_ARGS){
auto& v=*vu;
    if constexpr(Efu){
        v.efu.enable=1;v.efu.sCycle=c.base+r->cycleOff;v.efu.Cycle=u32(r->aux);v.efu.reg.UL=v.p.UL;c.pending|=2u;
    }else{
        v.fdiv.enable=1;v.fdiv.sCycle=c.base+r->cycleOff;v.fdiv.Cycle=u32(r->aux);
        v.fdiv.reg.F=v.q.F;v.fdiv.statusflag=u32(live>>32);c.pending|=1u;
    }
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#if defined(NW_NOJIT_VU1_EXIT_JUNCTION) && NW_NOJIT_VU1_EXIT_JUNCTION
namespace Junction {
using Entry=NWVU1CachedRunner::Entry;
enum : unsigned { FallAt=0,TakenAt=8,EpochAt=16,TwinAt=24 };
static_assert(sizeof(NWVU1CachedArithmetic::Packet)>=32);
inline Entry none{};
template<class T>[[gnu::always_inline]] inline T Get(const FastRecord& r,unsigned at){
    T value;std::memcpy(&value,reinterpret_cast<const u8*>(&r.packet)+at,sizeof value);return value;
}
template<class T>[[gnu::always_inline]] inline void Put(const FastRecord& r,unsigned at,T value){
    std::memcpy(reinterpret_cast<u8*>(const_cast<NWVU1CachedArithmetic::Packet*>(&r.packet))+at,&value,sizeof value);
}
[[gnu::always_inline]] inline bool Holds(const Context& c,const Stream& stream,const Entry* s,u32 pc){
    return s->fastJob==c.recordsCert&&s->fastPCID==((u64(pc)<<32)|stream.exitAfterID)&&s->fastPendingKey==stream.exitPendingKey;
}
inline void Renew(Context& c,const FastRecord& r,const Stream& stream,bool taken){
    if(Get<u64>(r,EpochAt)==c.junctionEpoch)return;
    const unsigned used=taken?TakenAt:FallAt,other=taken?FallAt:TakenAt;
    const u32 usedPC=taken?r.bytePC:stream.exitFallPC,otherPC=taken?stream.exitFallPC:r.bytePC;
    auto* s=Get<Entry*>(r,used);
    if(s!=&none&&!C::RecordsRecertify(c,*s,usedPC,stream.exitAfterID))s=&none;
    if(!Holds(c,stream,s,usedPC))s=&none;
    Put(r,used,s);
    if(!Holds(c,stream,Get<Entry*>(r,other),otherPC))Put(r,other,&none);
    Put(r,EpochAt,c.junctionEpoch);
}
inline void Arm(const Context& c,const FastRecord& r,const Stream& stream,Entry* next,bool taken,u32 pc){
    if(Get<u64>(r,EpochAt)!=c.junctionEpoch){
        const unsigned other=taken?FallAt:TakenAt;
        if(!Holds(c,stream,Get<Entry*>(r,other),taken?stream.exitFallPC:r.bytePC))Put(r,other,&none);
        Put(r,EpochAt,c.junctionEpoch);
    }
    if(taken){Put(r,TakenAt,next);const_cast<FastRecord&>(r).bytePC=pc;}
    else Put(r,FallAt,next);
    const_cast<FastRecord&>(r).handler=Get<FastHandler>(r,TwinAt);
}
}
#endif
#if defined(NW_NOJIT_VU1_EXIT_DESC) && NW_NOJIT_VU1_EXIT_DESC
[[gnu::noinline]] static void TerminalSlots(NW_RF_ARGS){
    auto& v=*vu;
    const C::Block* block=c.block;
    const auto& stream=*block->operationRecords;
    const u64 nextCycle=v.cycle;const u8 finalAge=v.VIBackupCycles;
    const FastRecord* cursor=nullptr;
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
    const u32 linkPC=v.VI[REG_TPC].UL&VU1_PROGMASK;
#else
    const u32 linkPC=v.VI[REG_TPC].UL;
#endif
    if(const auto* nb=C::RecordsDirectLink(c,v,nextCycle,linkPC,stream.exitAfterID,stream.exitPendingKey,cursor)){
#if defined(NW_NOJIT_VU1_EXIT_JUNCTION) && NW_NOJIT_VU1_EXIT_JUNCTION
        if(Junction::Get<FastHandler>(*r,Junction::TwinAt))
            Junction::Arm(c,*r,stream,c.recordsEntry,stream.branch&&c.taken,v.VI[REG_TPC].UL);
#endif
#if defined(NW_NOJIT_VU1_RECORDS_KICK_LAZY) && NW_NOJIT_VU1_RECORDS_KICK_LAZY
        if(v.xgkickenable)c.kickIssue=c.base+stream.exitIssue;
#endif
        c.block=nb;c.base=nextCycle;c.budget=c.budgetEnd-nextCycle;
        c.last=nullptr;c.taken=false;c.recordsBackup=finalAge;
        [[clang::musttail]] return cursor->handler(c,cursor,vu,memory,live,published);
    }
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
    c.budget=c.budgetEnd-c.base;
#endif
    c.last=&block->records[block->count-1];
    Flush(v,live,published);
}
template<int Writers=-1,int HasBranch=-1,bool NoIalu=false,bool Certified=false,bool AgeKnown=false>
static void TerminalBody(NW_RF_ARGS){
    auto& v=*vu;
    const C::Block* block=c.block;
    const auto& stream=*block->operationRecords;
    const u64 nextCycle=c.base+r->cycleOff;
    const u8 finalAge=AgeKnown?u8(r->ialuCycle):Age(c,stream.finalAge);
#if defined(NW_NOJIT_VU1_EXIT_DEFER) && NW_NOJIT_VU1_EXIT_DEFER
    constexpr bool Defer=Certified;
#else
    constexpr bool Defer=false;
#endif
    const auto settle=[&]{v.cycle=nextCycle;v.VIBackupCycles=finalAge;v.code=u32(r->aux);};
    if constexpr(!Defer)settle();
    bool taken=c.taken;u32 pc=stream.exitFallPC;
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
    constexpr bool Countdown=!Certified;
#else
    constexpr bool Countdown=true;
#endif
    if constexpr(HasBranch!=0){
        if constexpr(Countdown)
        if((HasBranch<0?stream.branch:true)&&v.branch>0&&v.branch--==1){c.takenPC=v.branchpc;taken=true;}
        if(taken)pc=c.takenPC;
    }
#if defined(NW_NOJIT_VU1_LINK_MEMO) && NW_NOJIT_VU1_LINK_MEMO
    if constexpr(Writers>0&&Writers<15){
        if constexpr(Writers&1){c.lastWriter[0]=stream.writers[0];c.lastBase[0]=c.base;}
        if constexpr(Writers&2){c.lastWriter[1]=stream.writers[1];c.lastBase[1]=c.base;}
        if constexpr(Writers&4){c.lastWriter[2]=stream.writers[2];c.lastBase[2]=c.base;}
        if constexpr(Writers&8){c.lastWriter[3]=stream.writers[3];c.lastBase[3]=c.base;}
    }else
#endif
    if constexpr(Writers==15){c.lastWriter=stream.writers;c.lastBase.fill(c.base);}
    else if constexpr(Writers!=0)
    for(unsigned s=0;s<4;++s)if(const auto* w=stream.writers[s]){
        c.lastWriter[s]=w;c.lastBase[s]=c.base;
    }
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
    const u32 linkPC=pc&VU1_PROGMASK;
#else
    const u32 linkPC=pc;
#endif
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
    if constexpr(Certified){
        const auto& slot=c.recordsEntry->link[taken];
        const bool kick=v.xgkickenable!=0;
        const FastRecord* cursor=slot.cursor[kick];
        if(slot.gen==c.linkGen&&slot.pc==linkPC&&cursor&&nextCycle+slot.lastIssue<c.budgetEnd){
#if defined(NW_NOJIT_VU1_RECORDS_KICK_LAZY) && NW_NOJIT_VU1_RECORDS_KICK_LAZY
            if(kick)c.kickIssue=c.base+stream.exitIssue;
#endif
            auto* s=slot.next;
            c.linkPairs+=block->count;s->age=c.linkAge;c.recordsEntry=s;
            c.block=&s->block;c.base=nextCycle;c.taken=false;c.recordsBackup=finalAge;
            [[clang::musttail]] return cursor->handler(c,cursor,vu,memory,live,published);
        }
    }
#endif
#if NW_NOJIT_VU1_RECORDS_EBIT
    if constexpr(!Certified)
    if(stream.ebit)v.ebit=1;
#endif
    if(c.unbounded&&(Certified||stream.exitKeyValid)
#if NW_NOJIT_VU1_RECORDS_EBIT
       &&(Certified||!stream.ebit)
#endif
    ){
        if constexpr(!Defer)v.VI[REG_TPC].UL=pc;
        if(c.recordsInvocation){
            const bool kick=v.xgkickenable!=0;
            const FastRecord* cursor=nullptr;
            const auto memo=C::RecordsMemoLink(c,kick,nextCycle,linkPC,taken,block->count,cursor);
            if(memo==C::MemoLink::Linked){
#if defined(NW_NOJIT_VU1_RECORDS_KICK_LAZY) && NW_NOJIT_VU1_RECORDS_KICK_LAZY
                if(kick)c.kickIssue=c.base+stream.exitIssue;
#endif
                c.block=&c.recordsEntry->block;c.base=nextCycle;c.budget=c.budgetEnd-nextCycle;
                c.last=nullptr;c.taken=false;c.recordsBackup=finalAge;
                [[clang::musttail]] return cursor->handler(c,cursor,vu,memory,live,published);
            }
            if(memo==C::MemoLink::Miss){
                if constexpr(Defer){settle();v.VI[REG_TPC].UL=pc;}
                c.taken=taken;
                [[clang::musttail]] return TerminalSlots(NW_RF_PASS);
            }
        }
        if constexpr(Defer)v.VI[REG_TPC].UL=pc;
    }
    if constexpr(Defer)settle();
    c.taken=taken;
#if defined(NW_NOJIT_VU1_LINK_FAST) && NW_NOJIT_VU1_LINK_FAST
    c.budget=c.budgetEnd-c.base;
#endif
    c.last=&block->records[block->count-1];
    Flush(v,live,published);
    return;
}
#if defined(NW_NOJIT_VU1_EXIT_JUNCTION) && NW_NOJIT_VU1_EXIT_JUNCTION
template<int Writers,int HasBranch,bool Book>
[[gnu::always_inline]] inline void JunctionEnter(Context& c,VURegs& v,const C::Block* block,const Stream& stream,Junction::Entry* s,
    u64 nextCycle,u8 finalAge,u32 branch){
    if constexpr(HasBranch!=0){
        if(branch){
            v.branch=branch-1;
            if(branch==1)c.takenPC=v.branchpc;
        }
    }
    if constexpr(Writers>0&&Writers<15){
        if constexpr(Writers&1){c.lastWriter[0]=stream.writers[0];c.lastBase[0]=c.base;}
        if constexpr(Writers&2){c.lastWriter[1]=stream.writers[1];c.lastBase[1]=c.base;}
        if constexpr(Writers&4){c.lastWriter[2]=stream.writers[2];c.lastBase[2]=c.base;}
        if constexpr(Writers&8){c.lastWriter[3]=stream.writers[3];c.lastBase[3]=c.base;}
    }else if constexpr(Writers==15){c.lastWriter=stream.writers;c.lastBase.fill(c.base);}
    if constexpr(Book){
        auto& inv=*c.recordsInvocation;
        inv.chainPairs+=block->count;
        s->age=++inv.recordsAge;c.recordsEntry=s;
    }
#if defined(NW_NOJIT_VU1_RECORDS_KICK_LAZY) && NW_NOJIT_VU1_RECORDS_KICK_LAZY
    if(v.xgkickenable)c.kickIssue=c.base+stream.exitIssue;
#endif
    c.block=&s->block;c.base=nextCycle;c.budget=c.budgetEnd-nextCycle;
    c.last=nullptr;c.taken=false;c.recordsBackup=finalAge;
}
template<int Writers,int HasBranch,bool NoIalu,bool AgeKnown>
[[gnu::noinline]] static void JunctionMiss(NW_RF_ARGS){
    const auto& stream=*c.block->operationRecords;
    auto& v=*vu;
    const u32 branch=HasBranch!=0?v.branch:0u;
    const bool taken=HasBranch!=0&&(branch==1||c.taken);
    const u32 pc=!taken?stream.exitFallPC:branch==1?v.branchpc:c.takenPC;
    const u64 nextCycle=c.base+r->cycleOff;
    if(c.junctionEpoch&&Junction::Get<u64>(*r,Junction::EpochAt)!=c.junctionEpoch&&(!taken||pc==r->bytePC)){
        Junction::Renew(c,*r,stream,taken);
        auto* s=Junction::Get<Junction::Entry*>(*r,taken?Junction::TakenAt:Junction::FallAt);
        const auto* cursor=v.xgkickenable?s->kickFastEntry:s->fastEntry;
        if(cursor&&nextCycle+s->fastLastIssue<c.budgetEnd){
            JunctionEnter<Writers,HasBranch,true>(c,v,c.block,stream,s,nextCycle,AgeKnown?u8(r->ialuCycle):Age(c,stream.finalAge),branch);
            [[clang::musttail]] return cursor->handler(c,cursor,vu,memory,live,published);
        }
    }
    const auto* s=Junction::Get<Junction::Entry*>(*r,taken?Junction::TakenAt:Junction::FallAt);
    if(c.junctionEpoch&&(s==&Junction::none||(taken&&pc!=r->bytePC))){
        const FastRecord* cursor=nullptr;
        if(C::RecordsMemoLink(c,v.xgkickenable!=0,nextCycle,pc,HasBranch!=0?taken:c.taken,c.block->count,cursor)==C::MemoLink::Linked){
            auto* next=c.recordsEntry;
            Junction::Arm(c,*r,stream,next,taken,pc);
            JunctionEnter<Writers,HasBranch,false>(c,v,c.block,stream,next,nextCycle,AgeKnown?u8(r->ialuCycle):Age(c,stream.finalAge),branch);
            [[clang::musttail]] return cursor->handler(c,cursor,vu,memory,live,published);
        }
    }
    [[clang::musttail]] return TerminalBody<Writers,HasBranch,NoIalu,true,AgeKnown>(NW_RF_PASS);
}
template<int Writers,int HasBranch,bool NoIalu,bool AgeKnown>
static void JunctionEnd(NW_RF_ARGS){
    auto& v=*vu;
    const C::Block* block=c.block;
    const auto& stream=*block->operationRecords;
    const u64 nextCycle=c.base+r->cycleOff;
    const u32 branch=HasBranch!=0?v.branch:0u;
    Junction::Entry* s;
    if constexpr(HasBranch!=0){
        if(branch==1||c.taken){
            if((branch==1?v.branchpc:c.takenPC)!=r->bytePC)
                [[clang::musttail]] return JunctionMiss<Writers,HasBranch,NoIalu,AgeKnown>(NW_RF_PASS);
            s=Junction::Get<Junction::Entry*>(*r,Junction::TakenAt);
        }else s=Junction::Get<Junction::Entry*>(*r,Junction::FallAt);
    }else s=Junction::Get<Junction::Entry*>(*r,Junction::FallAt);
    const auto* cursor=v.xgkickenable?s->kickFastEntry:s->fastEntry;
    if(Junction::Get<u64>(*r,Junction::EpochAt)!=c.junctionEpoch||!cursor||nextCycle+s->fastLastIssue>=c.budgetEnd)
        [[clang::musttail]] return JunctionMiss<Writers,HasBranch,NoIalu,AgeKnown>(NW_RF_PASS);
    JunctionEnter<Writers,HasBranch,true>(c,v,block,stream,s,nextCycle,AgeKnown?u8(r->ialuCycle):Age(c,stream.finalAge),branch);
    [[clang::musttail]] return cursor->handler(c,cursor,vu,memory,live,published);
}
#endif
#else
#if NW_NOJIT_VU1_RECORDS_DIRECT_LINK
template<int Writers=-1,int HasBranch=-1,bool NoIalu=false,bool Certified=false>
static void TerminalBody(NW_RF_ARGS){
#else
static void Terminal(NW_RF_ARGS){
#endif

#if NW_NOJIT_VU1_RECORDS_LIVENESS
#if NW_NOJIT_VU1_RECORDS_DIRECT_LINK
    if constexpr(!NoIalu)
#endif
    if(const auto* h=Header(c,*r)){
        for(unsigned i=0;i<4;++i)if(h->ialu[i]){
            c.lastIaluWriter[i]=h->ialu[i];c.lastIaluBase[i]=c.base;
        }
#if !NW_NOJIT_VU1_RECORDS_DIRECT_LINK
        C::MaterializeIaluHeaders(c);
#endif
    }
#endif
    auto& v=*vu;
#if !NW_NOJIT_VU1_RECORDS_DIRECT_LINK
    Flush(v,live,published);
#endif
    const auto& stream=*c.block->operationRecords;
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
    const u64 nextCycle=c.base+r->cycleOff;
    v.cycle=nextCycle;
#else
    v.cycle=c.base+r->cycleOff;
#endif
    const u8 finalAge=Age(c,stream.finalAge);
    v.VIBackupCycles=finalAge;
    v.code=u32(r->aux);
#if NW_NOJIT_VU1_RECORDS_DIRECT_LINK
    if((HasBranch<0?stream.branch:bool(HasBranch))&&v.branch>0&&v.branch--==1){c.takenPC=v.branchpc;c.taken=true;}
#if defined(NW_NOJIT_VU1_LINK_MEMO) && NW_NOJIT_VU1_LINK_MEMO
    if constexpr(Writers>0&&Writers<15){
        if constexpr(Writers&1){c.lastWriter[0]=stream.writers[0];c.lastBase[0]=c.base;}
        if constexpr(Writers&2){c.lastWriter[1]=stream.writers[1];c.lastBase[1]=c.base;}
        if constexpr(Writers&4){c.lastWriter[2]=stream.writers[2];c.lastBase[2]=c.base;}
        if constexpr(Writers&8){c.lastWriter[3]=stream.writers[3];c.lastBase[3]=c.base;}
    }else
#endif
    if constexpr(Writers==15){c.lastWriter=stream.writers;c.lastBase.fill(c.base);}
    else if constexpr(Writers!=0)
#else
    if(stream.branch&&v.branch>0&&v.branch--==1){c.takenPC=v.branchpc;c.taken=true;}
#endif
    for(unsigned s=0;s<4;++s)if(const auto* w=stream.writers[s]){
        c.lastWriter[s]=w;c.lastBase[s]=c.base;
    }
    c.last=&c.block->records[c.block->count-1];
#if NW_NOJIT_VU1_RECORDS_EBIT
#if NW_NOJIT_VU1_RECORDS_DIRECT_LINK
    if constexpr(!Certified)
#endif
    if(stream.ebit)v.ebit=1;
#endif
#if NW_NOJIT_VU1_RECORDS_DIRECT_LINK
    if(c.unbounded&&(Certified||stream.exitKeyValid)
#if NW_NOJIT_VU1_RECORDS_EBIT
       &&(Certified||!stream.ebit)
#endif
    ){
        const u32 pc=HasBranch==0?c.last->bytePC+8:(c.taken?c.takenPC:c.last->bytePC+8);
        v.VI[REG_TPC].UL=pc;
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
        const FastRecord* cursor=nullptr;
        if(const auto* nb=C::RecordsDirectLink(c,v,nextCycle,pc,c.last->afterID,stream.exitPendingKey,cursor)){
#else
        if(const auto* nb=C::RecordsDirectLink(c,pc,c.last->afterID,stream.exitPendingKey)){
#endif
#if defined(NW_NOJIT_VU1_RECORDS_KICK_LAZY) && NW_NOJIT_VU1_RECORDS_KICK_LAZY
            if(v.xgkickenable)c.kickIssue=c.base+c.last->issueOffset;
#endif
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
            c.block=nb;c.base=nextCycle;c.budget=c.budgetEnd-nextCycle;
#else
            c.block=nb;c.base=v.cycle;c.budget=c.budgetEnd-v.cycle;
#endif
            c.last=nullptr;c.taken=false;c.recordsBackup=finalAge;
#if !NW_NOJIT_VU1_DIRECT_LINK_SHORT || NW_NOJIT_VU1_RECORDS_STATS
            const auto& next=*nb->operationRecords;
#endif
#if !NW_NOJIT_VU1_DIRECT_LINK_SHORT
            const auto* cursor=next.fast.data();
#if NW_NOJIT_VU1_RECORDS_KICK
            if(v.xgkickenable)cursor=next.kickFast.data();
#endif
#endif
#if NW_NOJIT_VU1_RECORDS_STATS
            using namespace NWVU1RecordsStats;
            Add(V2);Add(Pairs,nb->count);
#if !NW_NOJIT_VU1_RECORDS_COVERAGE && !NW_NOJIT_VU1_RECORDS_KICK
            Add(Records,next.fast.size());
            for(unsigned i=0;i<KindCount;++i)Add(Kinds+i,next.fastKindCounts[i]);
#else
            Add(Records);Add(Kinds+(cursor->age>>9));
#endif
#endif
            [[clang::musttail]] return cursor->handler(c,cursor,vu,memory,live,published);
        }
    }
#if NW_NOJIT_VU1_RECORDS_LIVENESS
    C::MaterializeIaluHeaders(c);
#endif
    Flush(v,live,published);
#endif
    return;
}
#endif
#if NW_NOJIT_VU1_RECORDS_DIRECT_LINK
static void Terminal(NW_RF_ARGS){
    [[clang::musttail]] return TerminalBody<>(NW_RF_PASS);
}
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
static void PreparedUpper(NW_RF_ARGS){
    Flush(*vu,live,published);
    vu->cycle=c.base+r->cycleOff;vu->VIBackupCycles=Age(c,r->age);
    {const auto& packet=WholePacket(c,r);packet.execute(Arithmetic(c),packet);}
    live=Live(*vu);published=Published(*vu);
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#if defined(NW_NOJIT_VU1_ADDSUB_FAST) && NW_NOJIT_VU1_ADDSUB_FAST && defined(NW_NOJIT_VU1_NORMAL_ADDSUB) && NW_NOJIT_VU1_NORMAL_ADDSUB
template<bool Subtract,int OneLane=-1>
static void ExactAddSub(NW_RF_ARGS){
    const auto& p=r->packet;
    auto* v=reinterpret_cast<u8*>(vu);
    const auto* k=NWVU1Upper2::Base();
    const uint32x4_t active=vld1q_u32(k->active[p.guestMask]);
    const auto* src=reinterpret_cast<const u32*>(v+p.operandOffset);
    uint32x4_t a=vld1q_u32(vu->VF[p.fs].UL);
    const bool broadcast=[&]{if constexpr(OneLane>=0)return OneLane!=0;else return WholePacket(c,r).broadcast!=Broadcast::None;}();
    uint32x4_t b=broadcast?vld1q_dup_u32(src):vld1q_u32(src);
    const auto exponent=[](uint32x4_t w){return vandq_u32(vshrq_n_u32(w,23),vdupq_n_u32(255));};
    {
        const auto ea=vreinterpretq_s32_u32(exponent(a)),eb=vreinterpretq_s32_u32(exponent(b));
        const auto diff=vsubq_s32(ea,eb),neg=vnegq_s32(diff);
        const auto zero=vdupq_n_s32(0);
        const auto sign=vdupq_n_u32(0x80000000u);
        const auto bShift=vandq_u32(vcgeq_s32(diff,vdupq_n_s32(2)),vcltq_s32(diff,vdupq_n_s32(25)));
        const auto aShift=vandq_u32(vcgeq_s32(neg,vdupq_n_s32(2)),vcltq_s32(neg,vdupq_n_s32(25)));
        const auto bCount=vbslq_s32(bShift,vsubq_s32(diff,vdupq_n_s32(1)),zero);
        const auto aCount=vbslq_s32(aShift,vsubq_s32(neg,vdupq_n_s32(1)),zero);
        b=vbslq_u32(bShift,vandq_u32(b,vshlq_u32(vdupq_n_u32(~0u),bCount)),b);
        a=vbslq_u32(aShift,vandq_u32(a,vshlq_u32(vdupq_n_u32(~0u),aCount)),a);
        b=vbslq_u32(vcgeq_s32(diff,vdupq_n_s32(25)),vandq_u32(b,sign),b);
        a=vbslq_u32(vcleq_s32(diff,vdupq_n_s32(-25)),vandq_u32(a,sign),a);
        if constexpr(Subtract)b=veorq_u32(b,sign);
    }
    a=vandq_u32(a,active);b=vandq_u32(b,active);
    const auto ea=exponent(a),eb=exponent(b);
    const auto aZero=vceqq_u32(ea,vdupq_n_u32(0)),bZero=vceqq_u32(eb,vdupq_n_u32(0));
    const auto aSafe=vorrq_u32(aZero,vcleq_u32(vsubq_u32(ea,vdupq_n_u32(25)),vdupq_n_u32(225)));
    const auto bSafe=vorrq_u32(bZero,vcleq_u32(vsubq_u32(eb,vdupq_n_u32(25)),vdupq_n_u32(225)));
    if(vminvq_u32(vandq_u32(aSafe,bSafe))!=~0u){[[clang::musttail]] return PreparedUpper(NW_RF_PASS);}
    const auto sign=vdupq_n_u32(0x80000000u);
    a=vbslq_u32(aZero,vandq_u32(a,sign),a);b=vbslq_u32(bZero,vandq_u32(b,sign),b);
    const auto value=vaddq_f32(vreinterpretq_f32_u32(a),vreinterpretq_f32_u32(b));
    if(p.destinationOffset!=0xffffu){
        auto* d=reinterpret_cast<u32*>(v+p.destinationOffset);
        vst1q_u32(d,vbslq_u32(active,vreinterpretq_u32_f32(value),vld1q_u32(d)));
    }
    live=NWVU1Upper2::Flags(k,value,vld1q_u32(k->weights[p.guestMask]),live);
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#endif
static void ExactLower(NW_RF_ARGS){
    Flush(*vu,live,published);
    vu->cycle=c.base+r->cycleOff;vu->VIBackupCycles=Age(c,r->age);
    vu->code=u32(r->aux);WholePacket(c,r).legacy();
    live=Live(*vu);published=Published(*vu);
    [[clang::musttail]] return Next(NW_RF_PASS);
}
static void Loi(NW_RF_ARGS){
    vu->VI[REG_I].UL=u32(r->aux);
    [[clang::musttail]] return Next(NW_RF_PASS);
}
static void MarkEbit(NW_RF_ARGS){
    vu->ebit=1;
    [[clang::musttail]] return Next(NW_RF_PASS);
}
static void BudgetCheck(NW_RF_ARGS){
    if(!c.unbounded&&(u64(r->cycleOff)>=c.budget||((r->packet.guestMask&0x40u)&&WholePacket(c,r).originalCode>=c.budget))){
        Flush(*vu,live,published);
        if(r->bytePC)vu->code=u32(r->aux);
        StopPrefix(c,r->bytePC,r->age);return;
    }
#if NW_NOJIT_VU1_RECORDS_STATS
    NWVU1RecordsStats::Add(NWVU1RecordsStats::Pairs);
#endif
    [[clang::musttail]] return Next(NW_RF_PASS);
}
#endif
#if NW_NOJIT_VU1_RECORDS_COVER2
#include "NWVU1RecordsCover2.h"
#endif
#if NW_NOJIT_VU1_RECORDS_FLAG_LOWERS
#include "NWVU1RecordsFlagLowers.h"
#endif
#if NW_NOJIT_VU1_RECORDS_COVER3
#include "NWVU1RecordsCover3.h"
#endif
#if NW_NOJIT_VU1_RECORDS_VI_PLAN
#include "NWVU1RecordsVIPlan.h"
#endif
#if NW_NOJIT_VU1_RECORDS_QP_FUSE
#define NW_RQP_FAST
#include "NWVU1RecordsQP.h"
#undef NW_RQP_FAST
#endif
#undef NW_RF_ARGS
#undef NW_RF_PASS
}
#if defined(NW_NOJIT_VU1_SLIM_RECORDS) && NW_NOJIT_VU1_SLIM_RECORDS
inline bool Slim(Stream& stream){
    const auto convert=[](FastRecords& from,RunRecords& to,std::vector<NWVU1CachedArithmetic::Packet>& packets,NWVU1HotArena::Region* region){
        RunRecords run;run.reserve(from.size());packets.reserve(from.size());
        for(const auto& w:from){
            FastRecord n{};n.handler=w.handler;
            if(w.handler==Fast::Ialu){
                if(w.aux)return false;
                n.ialuReg=w.ialuReg;n.ialuCycle=w.ialuCycle;
            }else{
                if(w.bytePC>0xffffu||(w.ialuCycle&&(w.aux>>32)))return false;
                n.aux=w.aux|(u64(w.ialuCycle)<<32);n.bytePC=u16(w.bytePC);
            }
            if(w.cycleOff>0xffffu)return false;
            n.cycleOff=u16(w.cycleOff);n.age=w.age;n.slotOffset=w.slotOffset;
            const auto& p=w.packet;
            n.packet={p.fs,p.ft,p.fd,p.guestMask,p.operandOffset,p.destinationOffset};
#if defined(NW_NOJIT_VU1_ADDSUB_FAST) && NW_NOJIT_VU1_ADDSUB_FAST && defined(NW_NOJIT_VU1_NORMAL_ADDSUB) && NW_NOJIT_VU1_NORMAL_ADDSUB
            const bool lane=p.broadcast!=Broadcast::None;
            if(w.handler==Fast::ExactAddSub<false>)n.handler=lane?Fast::ExactAddSub<false,1>:Fast::ExactAddSub<false,0>;
            else if(w.handler==Fast::ExactAddSub<true>)n.handler=lane?Fast::ExactAddSub<true,1>:Fast::ExactAddSub<true,0>;
#endif
            run.push_back(n);packets.push_back(p);
        }
        FastRecords().swap(from);
        if(region)NWVU1HotArena::Pack(run,*region);
        to.swap(run);
        return true;
    };
    return convert(stream.fast,stream.fastRun,stream.fastPackets,&NWVU1HotArena::g_records)
#if NW_NOJIT_VU1_RECORDS_KICK
        &&convert(stream.kickFast,stream.kickFastRun,stream.kickFastPackets,&NWVU1HotArena::g_kick)
#endif
#if defined(NW_NOJIT_VU1_ADMIT_SKIP) && NW_NOJIT_VU1_ADMIT_SKIP
        &&convert(stream.fastSafe,stream.fastSafeRun,stream.fastSafePackets,nullptr)
#endif
#if NW_NOJIT_VU1_RECORDS_COVERAGE
        &&convert(stream.fastBounded,stream.fastBoundedRun,stream.fastBoundedPackets,nullptr)
#if NW_NOJIT_VU1_RECORDS_KICK
        &&convert(stream.kickFastBounded,stream.kickFastBoundedRun,stream.kickFastBoundedPackets,nullptr)
#endif
#endif
        ;
}
#endif
inline void RunFast(Context& c){
    auto* v=c.vu;const auto& stream=*c.block->operationRecords;
#if NW_NOJIT_VU1_RECORDS_COVERAGE
    const auto* r=(c.unbounded?stream.NW_VU1_RUN(fast):stream.NW_VU1_RUN(fastBounded)).data();
#if NW_NOJIT_VU1_RECORDS_STATS
    if(c.unbounded)NWVU1RecordsStats::Add(NWVU1RecordsStats::Pairs,c.block->count);
#endif
#else
    const auto* r=stream.fast.data();
#endif
#if NW_NOJIT_VU1_RECORDS_KICK
#if NW_NOJIT_VU1_RECORDS_COVERAGE
    if(v->xgkickenable)r=(c.unbounded?stream.NW_VU1_RUN(kickFast):stream.NW_VU1_RUN(kickFastBounded)).data();
#else
    if(v->xgkickenable)r=stream.kickFast.data();
#endif
#endif
#if (NW_NOJIT_VU1_RECORDS_COVERAGE || NW_NOJIT_VU1_RECORDS_KICK) && NW_NOJIT_VU1_RECORDS_STATS
    NWVU1RecordsStats::Add(NWVU1RecordsStats::Records);
    NWVU1RecordsStats::Add(NWVU1RecordsStats::Kinds+(r->age>>9));
#endif
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
    C::BeginRecordsLinks(c);
#endif
    r->handler(c,r,v,v->Mem,Fast::Live(*v),Fast::Published(*v));
#if NW_NOJIT_VU1_DIRECT_LINK_SHORT
    C::EndRecordsLinks(c);
#endif
}
inline u64 MemoryFields(u32 code,bool load){
    const unsigned fs=(code>>11)&31u,ft=(code>>16)&31u;
    const unsigned reg=(load?fs:ft)&15u;
    const s32 imm=s32(code<<21)>>21;
    return u64(offsetof(VURegs,VI)+reg*sizeof(VURegs::VI[0]))|
        (u64(offsetof(VURegs,VF)+(load?ft:fs)*16u)<<16)|(u64(u16(imm*16))<<32);
}
#if NW_NOJIT_VU1_BUILD_LUT
namespace BindLUT {
enum class Kind : u8 { Plain, Upper, Misc, Branch, LowerLoad, LowerStore };
struct Bind { FastHandler fast; Kind kind; };
inline const std::unordered_map<std::uintptr_t,Bind>& Table(){
    static const std::unordered_map<std::uintptr_t,Bind> table=[]{
        std::unordered_map<std::uintptr_t,Bind> t;t.reserve(2048);
        const auto put=[&](Handler h,FastHandler f,Kind k){t[reinterpret_cast<std::uintptr_t>(h)]={f,k};};
#define NW_RF_UPPER(O,M,BC,D) put(Upper<Op::O,M,BC,D>,Fast::Upper<Op::O,M,BC,D>,Kind::Upper);
#define NW_RF_MASK(O,M) NW_RF_UPPER(O,M,false,false) NW_RF_UPPER(O,M,false,true) NW_RF_UPPER(O,M,true,false) NW_RF_UPPER(O,M,true,true)
#define NW_RF_OP(O) NW_RF_MASK(O,15) NW_RF_MASK(O,14) NW_RF_MASK(O,7) NW_RF_MASK(O,1) NW_REC_MORE_MASKS(NW_RF_MASK,O)
        NW_RF_OP(Add) NW_RF_OP(Subtract) NW_RF_OP(Multiply) NW_RF_OP(Madd) NW_RF_OP(Msub)
#undef NW_RF_OP
#undef NW_RF_MASK
#undef NW_RF_UPPER
#if NW_NOJIT_VU1_UPPER_MISC_PACKETS
#define NW_RF_MISC(O,M,BC) put(Misc<Op::O,M,BC>,Fast::Misc<Op::O,M,BC>,Kind::Misc);
#define NW_RF_MASK(O,M) NW_RF_MISC(O,M,false) NW_RF_MISC(O,M,true)
#if defined(NW_NOJIT_VU1_MISC_LEAN) && NW_NOJIT_VU1_MISC_LEAN
#define NW_RF_OP(O) NW_RF_MASK(O,15) NW_RF_MASK(O,14) NW_RF_MASK(O,7) NW_RF_MASK(O,1) NW_VU1_MISC_MORE_MASKS(NW_RF_MASK,O)
#else
#define NW_RF_OP(O) NW_RF_MASK(O,15) NW_RF_MASK(O,14) NW_RF_MASK(O,7) NW_RF_MASK(O,1)
#endif
        NW_RF_OP(Max) NW_RF_OP(Mini) NW_RF_OP(Ftoi0) NW_RF_OP(Ftoi4) NW_RF_OP(Ftoi12) NW_RF_OP(Ftoi15)
        NW_RF_OP(Itof0) NW_RF_OP(Itof4) NW_RF_OP(Itof12) NW_RF_OP(Itof15) NW_RF_OP(Abs) NW_RF_OP(Clip)
#undef NW_RF_OP
#undef NW_RF_MASK
#undef NW_RF_MISC
#endif
#define NW_RF_LOWER(K,MK) put(Lower<LK::K,true>,Fast::Lower<LK::K,true>,MK);put(Lower<LK::K,false>,Fast::Lower<LK::K,false>,MK);
        NW_RF_LOWER(LQ,Kind::LowerLoad) NW_RF_LOWER(LQI,Kind::Plain) NW_RF_LOWER(SQ,Kind::LowerStore) NW_RF_LOWER(SQI,Kind::Plain)
        NW_RF_LOWER(IADDIU,Kind::Plain) NW_RF_LOWER(IADDI,Kind::Plain) NW_RF_LOWER(IADD,Kind::Plain) NW_RF_LOWER(ISUB,Kind::Plain) NW_RF_LOWER(IAND,Kind::Plain) NW_RF_LOWER(IOR,Kind::Plain)
        NW_RF_LOWER(ISUBIU,Kind::Plain) NW_RF_LOWER(MTIR,Kind::Plain) NW_RF_LOWER(MFIR,Kind::Plain) NW_RF_LOWER(ILW,Kind::Plain) NW_RF_LOWER(ILWR,Kind::Plain) NW_RF_LOWER(ISW,Kind::Plain) NW_RF_LOWER(ISWR,Kind::Plain)
#undef NW_RF_LOWER
        put(LowerExtra<Extra::LQ>,Fast::LowerExtra<Extra::LQ>,Kind::Plain);put(LowerExtra<Extra::SQ>,Fast::LowerExtra<Extra::SQ>,Kind::Plain);
#define NW_RF_EXTRA(K,M) put(LowerExtra<Extra::K,M>,Fast::LowerExtra<Extra::K,M>,Kind::Plain);
#define NW_RF_MASK(K) NW_RF_EXTRA(K,0) NW_RF_EXTRA(K,1) NW_RF_EXTRA(K,2) NW_RF_EXTRA(K,3) NW_RF_EXTRA(K,4) NW_RF_EXTRA(K,5) NW_RF_EXTRA(K,6) NW_RF_EXTRA(K,7) NW_RF_EXTRA(K,8) NW_RF_EXTRA(K,9) NW_RF_EXTRA(K,10) NW_RF_EXTRA(K,11) NW_RF_EXTRA(K,12) NW_RF_EXTRA(K,13) NW_RF_EXTRA(K,14) NW_RF_EXTRA(K,15)
        NW_RF_MASK(Move) NW_RF_MASK(Rotate) NW_RF_MASK(Mfp)
#undef NW_RF_MASK
#undef NW_RF_EXTRA
#define NW_RF_BRANCH(K) put(Branch<BranchKind::K>,Fast::Branch<BranchKind::K>,Kind::Branch);
        NW_RF_BRANCH(Eq) NW_RF_BRANCH(Ne) NW_RF_BRANCH(Ltz) NW_RF_BRANCH(Gtz) NW_RF_BRANCH(Lez) NW_RF_BRANCH(Gez)
        NW_RF_BRANCH(B) NW_RF_BRANCH(Bal) NW_RF_BRANCH(Jr) NW_RF_BRANCH(Jalr)
#undef NW_RF_BRANCH
#define NW_RF_BIND(H) put(H,Fast::H,Kind::Plain);
#define NW_RF_SOFT(K) put(PublishSoft<K>,Fast::Publish<K>,Kind::Plain);
        NW_RF_BIND(Publish<0>) NW_RF_BIND(Publish<1>) NW_RF_BIND(Publish<2>) NW_RF_BIND(Publish<3>)
#if defined(NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN) && NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN
        NW_RF_SOFT(0) NW_RF_SOFT(1) NW_RF_SOFT(2) NW_RF_SOFT(3)
#endif
#if defined(NW_NOJIT_VU1_RECORDS_CAPTURE_DROP) && NW_NOJIT_VU1_RECORDS_CAPTURE_DROP
        put(CaptureSoft,Fast::Capture,Kind::Plain);
#endif
        NW_RF_BIND(Capture) NW_RF_BIND(EfuAdjust) NW_RF_BIND(RetirePipe<false>) NW_RF_BIND(RetirePipe<true>)
        NW_RF_BIND(IssuePipe<false>) NW_RF_BIND(IssuePipe<true>) NW_RF_BIND(Terminal)
#undef NW_RF_BIND
#undef NW_RF_SOFT
        return t;
    }();
    return table;
}
#if !NW_NOJIT_VU1_FAST_FOLD
inline const std::unordered_map<std::uintptr_t,std::array<FastHandler,5>>& FuseTable(){
    static const std::unordered_map<std::uintptr_t,std::array<FastHandler,5>> table=[]{
        std::unordered_map<std::uintptr_t,std::array<FastHandler,5>> t;t.reserve(256);
#define NW_RF_FUSE(O,M,BC,D) t[reinterpret_cast<std::uintptr_t>(Fast::Upper<Op::O,M,BC,D>)]={ \
    Fast::Upper<Op::O,M,BC,D,LK::LQ,true>,Fast::Upper<Op::O,M,BC,D,LK::LQ,false>, \
    Fast::Upper<Op::O,M,BC,D,LK::SQ,true>,Fast::Upper<Op::O,M,BC,D,LK::SQ,false>,Fast::Upper<Op::O,M,BC,D,LK::None,true>};
#define NW_RF_MASK(O,M) NW_RF_FUSE(O,M,false,false) NW_RF_FUSE(O,M,false,true) NW_RF_FUSE(O,M,true,false) NW_RF_FUSE(O,M,true,true)
#define NW_RF_OP(O) NW_RF_MASK(O,15) NW_RF_MASK(O,14) NW_RF_MASK(O,7) NW_RF_MASK(O,1) NW_REC_MORE_MASKS(NW_RF_MASK,O)
        NW_RF_OP(Add) NW_RF_OP(Subtract) NW_RF_OP(Multiply) NW_RF_OP(Madd) NW_RF_OP(Msub)
#undef NW_RF_OP
#undef NW_RF_MASK
#undef NW_RF_FUSE
        return t;
    }();
    return table;
}
#endif
#if defined(NW_NOJIT_VU1_CAPTURE_FUSE2) && NW_NOJIT_VU1_CAPTURE_FUSE2
inline const std::unordered_map<std::uintptr_t,FastHandler>& MiscCaptureTable(){
    static const std::unordered_map<std::uintptr_t,FastHandler> table=[]{
        std::unordered_map<std::uintptr_t,FastHandler> t;t.reserve(512);
#define NW_RF_MISC(O,M,BC) t[reinterpret_cast<std::uintptr_t>(Fast::Misc<Op::O,M,BC>)]=Fast::Misc<Op::O,M,BC,true>;
#define NW_RF_MASK(O,M) NW_RF_MISC(O,M,false) NW_RF_MISC(O,M,true)
#define NW_RF_OP(O) NW_RF_MASK(O,15) NW_RF_MASK(O,14) NW_RF_MASK(O,7) NW_RF_MASK(O,1) NW_VU1_MISC_MORE_MASKS(NW_RF_MASK,O)
        NW_RF_OP(Max) NW_RF_OP(Mini) NW_RF_OP(Ftoi0) NW_RF_OP(Ftoi4) NW_RF_OP(Ftoi12) NW_RF_OP(Ftoi15)
        NW_RF_OP(Itof0) NW_RF_OP(Itof4) NW_RF_OP(Itof12) NW_RF_OP(Itof15) NW_RF_OP(Abs) NW_RF_OP(Clip)
#undef NW_RF_OP
#undef NW_RF_MASK
#undef NW_RF_MISC
        return t;
    }();
    return table;
}
#endif
}
#endif
#if defined(NW_NOJIT_VU1_VI_BACKUP_TRIM) && NW_NOJIT_VU1_VI_BACKUP_TRIM
namespace VIBackupTrim {
struct Writer { VIPlanKind kind; int source; };
inline const std::unordered_map<std::uintptr_t,Writer>& Writers(){
    static const std::unordered_map<std::uintptr_t,Writer> table=[]{
        std::unordered_map<std::uintptr_t,Writer> t;
        for(const auto k:{VIPlanKind::IADDIU,VIPlanKind::ISUBIU,VIPlanKind::IADDI,VIPlanKind::IADD,VIPlanKind::ISUB,
            VIPlanKind::IAND,VIPlanKind::IOR,VIPlanKind::MTIR,VIPlanKind::ILW,VIPlanKind::ILWR,
            VIPlanKind::LQI,VIPlanKind::SQI,VIPlanKind::LQD,VIPlanKind::SQD}){
#define NW_VBT(S) t[reinterpret_cast<std::uintptr_t>(Fast::VIWriterHandler<S>(k))]={k,S};
            NW_VBT(-3) NW_VBT(-2) NW_VBT(-1) NW_VBT(0) NW_VBT(1) NW_VBT(2) NW_VBT(3) NW_VBT(4)
#if defined(NW_NOJIT_VU1_VI_PARTIAL_SCAN) && NW_NOJIT_VU1_VI_PARTIAL_SCAN
            NW_VBT(20) NW_VBT(21) NW_VBT(22) NW_VBT(24) NW_VBT(25)
#endif
#undef NW_VBT
        }
        return t;
    }();
    return table;
}
inline const std::unordered_map<std::uintptr_t,BindLUT::Kind>& Bound(){
    static const std::unordered_map<std::uintptr_t,BindLUT::Kind> table=[]{
        std::unordered_map<std::uintptr_t,BindLUT::Kind> t;
        for(const auto& entry:BindLUT::Table())t[reinterpret_cast<std::uintptr_t>(entry.second.fast)]=entry.second.kind;
        return t;
    }();
    return table;
}
enum class Role : u8 { Free, ConditionalBranch, Writer, Unknown };
#if defined(NW_NOJIT_VU1_VI_TRIM_WIDE) && NW_NOJIT_VU1_VI_TRIM_WIDE
inline const std::unordered_set<std::uintptr_t>& QuietLowers(){
    static const std::unordered_set<std::uintptr_t> table=[]{
        std::unordered_set<std::uintptr_t> t;
        const auto add=[&](FastHandler h){t.insert(reinterpret_cast<std::uintptr_t>(h));};
#if NW_NOJIT_VU1_RECORDS_COVER2
#define NW_VTW_C2(K) add(Fast::Cover2Run<Cover2::K>);add(Fast::Cover2Run<Cover2::K,false>);
        NW_VTW_C2(LQ) NW_VTW_C2(SQ) NW_VTW_C2(FCSET) NW_VTW_C2(RINIT) NW_VTW_C2(RGET) NW_VTW_C2(RNEXT) NW_VTW_C2(RXOR) NW_VTW_C2(Nop)
#undef NW_VTW_C2
#endif
#if NW_NOJIT_VU1_RECORDS_QP_FUSE
#define NW_VTW_QP(O) add(Fast::QPNumeric<QPOp::O,false>);add(Fast::QPNumeric<QPOp::O,true>);
        NW_VTW_QP(DIV) NW_VTW_QP(SQRT) NW_VTW_QP(RSQRT) NW_VTW_QP(ESADD) NW_VTW_QP(ERSADD) NW_VTW_QP(ELENG)
        NW_VTW_QP(ERLENG) NW_VTW_QP(EATANxy) NW_VTW_QP(EATANxz) NW_VTW_QP(ESUM) NW_VTW_QP(ERCPR) NW_VTW_QP(ESQRT)
        NW_VTW_QP(ERSQRT) NW_VTW_QP(ESIN) NW_VTW_QP(EATAN) NW_VTW_QP(EEXP)
#undef NW_VTW_QP
#endif
        return t;
    }();
    return table;
}
#endif
inline Role Classify(FastHandler h,unsigned& reg,const BuildRecord& r){
    const auto key=reinterpret_cast<std::uintptr_t>(h);
    if(const auto it=Writers().find(key);it!=Writers().end()){
        if(it->second.source==-2)return Role::Free;
        reg=r.packet.fd;return Role::Writer;
    }
    if(h==Fast::Branch<BranchKind::Eq>||h==Fast::Branch<BranchKind::Ne>||h==Fast::Branch<BranchKind::Ltz>||
       h==Fast::Branch<BranchKind::Gtz>||h==Fast::Branch<BranchKind::Lez>||h==Fast::Branch<BranchKind::Gez>)
        return Role::ConditionalBranch;
    if(h==Fast::Branch<BranchKind::Bal>||h==Fast::Branch<BranchKind::Jalr>)return Role::Unknown;
    if(Bound().count(key))return Role::Free;
    if(h==Fast::BudgetCheck||h==Fast::Loi||h==Fast::MarkEbit||h==Fast::Ialu)return Role::Free;
#if NW_NOJIT_VU1_RECORDS_KICK
    if(h==Fast::KickCheckpoint)return Role::Free;
#endif
#if defined(NW_NOJIT_VU1_VI_TRIM_WIDE) && NW_NOJIT_VU1_VI_TRIM_WIDE
    if(QuietLowers().count(key))return Role::Free;
#endif
    return Role::Unknown;
}
inline void Mark(FastRecords& v){
#if defined(NW_NOJIT_VU1_BUILD_ROLES) && NW_NOJIT_VU1_BUILD_ROLES
    {
        std::vector<Role> roles(v.size());
        int last=-1;
        for(unsigned i=0;i<v.size();++i){
            unsigned reg=0;roles[i]=Classify(v[i].handler,reg,v[i]);
            if(roles[i]==Role::Writer&&(v[i].packet.fs&1u))last=int(i);
        }
        for(int i=0;i<last;++i){
            if(roles[i]!=Role::Writer||!(v[i].packet.fs&1u))continue;
            const u32 t=v[i].cycleOff;
            bool read=false;
            for(unsigned j=unsigned(i)+1;j<v.size();++j){
                const Role role=roles[j];
                if(role==Role::Free||role==Role::Writer)continue;
                if(v[j].cycleOff<t||v[j].cycleOff-t>1u)break;
                if(role==Role::ConditionalBranch||role==Role::Unknown){read=true;break;}
            }
            if(!read)v[i].packet.fs|=4u;
        }
        return;
    }
#endif
    int last=-1;
    for(unsigned i=0;i<v.size();++i){
        unsigned reg=0;
        if(Classify(v[i].handler,reg,v[i])==Role::Writer&&(v[i].packet.fs&1u))last=int(i);
    }
    for(int i=0;i<last;++i){
        unsigned reg=0;
        if(Classify(v[i].handler,reg,v[i])!=Role::Writer||!(v[i].packet.fs&1u))continue;
        const u32 t=v[i].cycleOff;
        bool read=false;
        for(unsigned j=unsigned(i)+1;j<v.size();++j){
            unsigned other=0;
            const Role role=Classify(v[j].handler,other,v[j]);
            if(role==Role::Free||role==Role::Writer)continue;
            if(v[j].cycleOff<t||v[j].cycleOff-t>1u)break;
            if(role==Role::ConditionalBranch||role==Role::Unknown){read=true;break;}
        }
        if(!read)v[i].packet.fs|=4u;
    }
}
inline void Apply(FastRecords& v){
    for(auto& r:v){
        if(!(r.packet.fs&4u))continue;
        const auto it=Writers().find(reinterpret_cast<std::uintptr_t>(r.handler));
        if(it==Writers().end())continue;
        r.handler=Fast::VIWriterHandler<-3>(it->second.kind);
        r.packet.fs&=~5u;
    }
}
}
#endif

#if defined(NW_NOJIT_VU1_DEAD_FLAGS) && NW_NOJIT_VU1_DEAD_FLAGS
namespace DeadFlags {
inline const std::unordered_map<std::uintptr_t,FastHandler>& Variants(){
    static const std::unordered_map<std::uintptr_t,FastHandler> table=[]{
        std::unordered_map<std::uintptr_t,FastHandler> t;t.reserve(1024);
#define NW_DF_MEM(O,M,BC,D,K) t[reinterpret_cast<std::uintptr_t>(Fast::Upper<Op::O,M,BC,D,LK::K,false>)]=Fast::Upper<Op::O,M,BC,D,LK::K,false,true>;
#define NW_DF_UP(O,M,BC,D) NW_DF_MEM(O,M,BC,D,None) NW_DF_MEM(O,M,BC,D,LQ) NW_DF_MEM(O,M,BC,D,SQ)
#define NW_DF_MASK(O,M) NW_DF_UP(O,M,false,false) NW_DF_UP(O,M,false,true) NW_DF_UP(O,M,true,false) NW_DF_UP(O,M,true,true)
#define NW_DF_OP(O) NW_DF_MASK(O,15) NW_DF_MASK(O,14) NW_DF_MASK(O,7) NW_DF_MASK(O,1) NW_REC_MORE_MASKS(NW_DF_MASK,O)
        NW_DF_OP(Add) NW_DF_OP(Subtract) NW_DF_OP(Multiply) NW_DF_OP(Madd) NW_DF_OP(Msub)
#undef NW_DF_OP
#undef NW_DF_MASK
#undef NW_DF_UP
#undef NW_DF_MEM
        return t;
    }();
    return table;
}
inline const std::unordered_set<std::uintptr_t>& Transparent(){
    static const std::unordered_set<std::uintptr_t> table=[]{
        std::unordered_set<std::uintptr_t> t;
        const auto add=[&](FastHandler h){t.insert(reinterpret_cast<std::uintptr_t>(h));};
        for(const auto& e:BindLUT::Table()){
            const auto k=e.second.kind;
            if(k==BindLUT::Kind::Branch||k==BindLUT::Kind::LowerLoad||k==BindLUT::Kind::LowerStore)add(e.second.fast);
#if defined(NW_NOJIT_VU1_MISC_LEAN) && NW_NOJIT_VU1_MISC_LEAN
            if(k==BindLUT::Kind::Misc)add(e.second.fast);
#endif
        }
        add(Fast::Publish<0>);add(Fast::Publish<1>);add(Fast::Publish<2>);add(Fast::Publish<3>);
        add(Fast::RetirePipe<false>);add(Fast::RetirePipe<true>);add(Fast::EfuAdjust);
        add(Fast::Loi);add(Fast::Ialu);
#define NW_DF_LOWER(K) add(Fast::Lower<LK::K,true>);add(Fast::Lower<LK::K,false>);
        NW_DF_LOWER(LQ) NW_DF_LOWER(LQI) NW_DF_LOWER(SQ) NW_DF_LOWER(SQI) NW_DF_LOWER(IADDIU) NW_DF_LOWER(IADDI)
        NW_DF_LOWER(IADD) NW_DF_LOWER(ISUB) NW_DF_LOWER(IAND) NW_DF_LOWER(IOR) NW_DF_LOWER(ISUBIU) NW_DF_LOWER(MTIR)
        NW_DF_LOWER(MFIR) NW_DF_LOWER(ILW) NW_DF_LOWER(ILWR) NW_DF_LOWER(ISW) NW_DF_LOWER(ISWR)
#undef NW_DF_LOWER
        add(Fast::LowerExtra<Extra::LQ>);add(Fast::LowerExtra<Extra::SQ>);
#define NW_DF_EXTRA(K,M) add(Fast::LowerExtra<Extra::K,M>);
#define NW_DF_MASK(K) NW_DF_EXTRA(K,0) NW_DF_EXTRA(K,1) NW_DF_EXTRA(K,2) NW_DF_EXTRA(K,3) NW_DF_EXTRA(K,4) NW_DF_EXTRA(K,5) NW_DF_EXTRA(K,6) NW_DF_EXTRA(K,7) NW_DF_EXTRA(K,8) NW_DF_EXTRA(K,9) NW_DF_EXTRA(K,10) NW_DF_EXTRA(K,11) NW_DF_EXTRA(K,12) NW_DF_EXTRA(K,13) NW_DF_EXTRA(K,14) NW_DF_EXTRA(K,15)
        NW_DF_MASK(Move) NW_DF_MASK(Rotate) NW_DF_MASK(Mfp)
#undef NW_DF_MASK
#undef NW_DF_EXTRA
#if NW_NOJIT_VU1_RECORDS_COVER2
#define NW_DF_C2(K) add(Fast::Cover2Run<Cover2::K>);add(Fast::Cover2Run<Cover2::K,false>);
        NW_DF_C2(LQ) NW_DF_C2(SQ) NW_DF_C2(FCSET) NW_DF_C2(RINIT) NW_DF_C2(RGET) NW_DF_C2(RNEXT) NW_DF_C2(RXOR) NW_DF_C2(Nop)
#undef NW_DF_C2
#endif
#if NW_NOJIT_VU1_RECORDS_VI_PLAN && defined(NW_NOJIT_VU1_VI_BACKUP_TRIM) && NW_NOJIT_VU1_VI_BACKUP_TRIM
        for(const auto& e:VIBackupTrim::Writers())t.insert(e.first);
#endif
        return t;
    }();
    return table;
}
inline const std::unordered_set<std::uintptr_t>& Capturing(){
    static const std::unordered_set<std::uintptr_t> table=[]{
        std::unordered_set<std::uintptr_t> t;
        for(const auto& e:BindLUT::FuseTable()){
            t.insert(reinterpret_cast<std::uintptr_t>(e.second[0]));
            t.insert(reinterpret_cast<std::uintptr_t>(e.second[2]));
            t.insert(reinterpret_cast<std::uintptr_t>(e.second[4]));
        }
        return t;
    }();
    return table;
}
inline void Apply(FastRecords& v){
    bool read=true;
    for(size_t i=v.size();i-->0;){
        const auto key=reinterpret_cast<std::uintptr_t>(v[i].handler);
        if(const auto it=Variants().find(key);it!=Variants().end()){
            if(!read)v[i].handler=it->second;
            read=false;
        }else if(Capturing().count(key))read=false;
        else if(!Transparent().count(key))read=true;
    }
}
}
#endif
#if NW_NOJIT_VU1_FAST_FOLD
inline void FuseFast(Stream& stream,std::vector<unsigned>& origins){
    auto& v=stream.fast;unsigned k=0;
    const auto publishKind=[](FastHandler h)->int {
        if(h==Fast::Publish<0>)return 0;if(h==Fast::Publish<1>)return 1;
        if(h==Fast::Publish<2>)return 2;if(h==Fast::Publish<3>)return 3;
        return -1;
    };
    const auto isUpper=[](FastHandler h){
#define NW_RF_UP(O,M,BC,D) if(h==Fast::Upper<Op::O,M,BC,D>)return true;
#define NW_RF_MASK(O,M) NW_RF_UP(O,M,false,false) NW_RF_UP(O,M,false,true) NW_RF_UP(O,M,true,false) NW_RF_UP(O,M,true,true)
#define NW_RF_OP(O) NW_RF_MASK(O,15) NW_RF_MASK(O,14) NW_RF_MASK(O,7) NW_RF_MASK(O,1) NW_REC_MORE_MASKS(NW_RF_MASK,O)
        NW_RF_OP(Add) NW_RF_OP(Subtract) NW_RF_OP(Multiply) NW_RF_OP(Madd) NW_RF_OP(Msub)
#undef NW_RF_OP
#undef NW_RF_MASK
#undef NW_RF_UP
        return false;
    };
    const auto transparentLower=[](FastHandler h){
#define NW_RF_LOWER(K) if(h==Fast::Lower<LK::K,false>)return true;
        NW_RF_LOWER(LQ) NW_RF_LOWER(SQ) NW_RF_LOWER(LQI) NW_RF_LOWER(SQI)
        NW_RF_LOWER(IADDIU) NW_RF_LOWER(IADDI) NW_RF_LOWER(IADD) NW_RF_LOWER(ISUB)
        NW_RF_LOWER(IAND) NW_RF_LOWER(IOR) NW_RF_LOWER(ISUBIU) NW_RF_LOWER(MTIR)
        NW_RF_LOWER(MFIR) NW_RF_LOWER(ILW) NW_RF_LOWER(ILWR) NW_RF_LOWER(ISW) NW_RF_LOWER(ISWR)
#undef NW_RF_LOWER
#if NW_NOJIT_VU1_RECORDS_VI_PLAN
#define NW_RF_VI(K,S) if(Fast::VIWriterHandler<S>(VIPlanKind::K)==h)return true;
#define NW_RF_KIND(K) NW_RF_VI(K,-2) NW_RF_VI(K,-1) NW_RF_VI(K,0) NW_RF_VI(K,1) NW_RF_VI(K,2) NW_RF_VI(K,3) NW_RF_VI(K,4)
        NW_RF_KIND(IADDIU) NW_RF_KIND(ISUBIU) NW_RF_KIND(IADDI)
        NW_RF_KIND(IADD) NW_RF_KIND(ISUB) NW_RF_KIND(IAND) NW_RF_KIND(IOR)
        NW_RF_KIND(MTIR) NW_RF_KIND(ILW) NW_RF_KIND(ILWR)
        NW_RF_KIND(LQI) NW_RF_KIND(SQI) NW_RF_KIND(LQD) NW_RF_KIND(SQD)
#undef NW_RF_KIND
#undef NW_RF_VI
#endif
        return false;
    };
    for(unsigned i=0;i<v.size();++i){
        const unsigned origin=origins[i];unsigned end=i;
        const int kind=publishKind(v[i].handler);
        const bool prefix=kind>=0&&i+1<v.size()&&isUpper(v[i+1].handler);
        if(prefix)++end;
        auto r=v[end];
        if(isUpper(r.handler)){
            if(prefix){r.SetFuse(r.Fuse()|Fast::FoldPublish|u8(kind<<Fast::FoldKindShift));r.SetFoldSlot(v[i].slotOffset);}
            if(end+1<v.size()&&(v[end+1].handler==Fast::Lower<LK::LQ,false>||v[end+1].handler==Fast::Lower<LK::SQ,false>)){
                const auto& mem=v[++end];
                r.SetFuse(r.Fuse()|Fast::FoldMemory|(mem.handler==Fast::Lower<LK::LQ,false>?Fast::FoldLoad:0));
                r.aux=(r.aux&0xffff000000000000ull)|(mem.aux&0x0000ffffffffffffull);
            }
            if(end+1<v.size()&&v[end+1].handler==Fast::Capture){
                r.SetFuse(r.Fuse()|Fast::FoldCapture);r.slotOffset=v[++end].slotOffset;
            }
        }else if(end+1<v.size()&&v[end+1].handler==Fast::Capture&&transparentLower(r.handler)){
            r.SetFuse(r.Fuse()|Fast::FoldCapture);r.SetFoldSlot(v[++end].slotOffset);
        }
        origins[k]=origin;v[k++]=r;i=end;
    }
    v.resize(k);origins.resize(k);
}
#else
inline void FuseFast(Stream& stream,std::vector<unsigned>& origins,const std::vector<u8>* entries=nullptr){
    auto& v=stream.fast;unsigned k=0;
    const auto inner=[&](unsigned j){return entries&&(*entries)[origins[j]];};
    for(unsigned i=0;i<v.size();++i){
        auto r=v[i];unsigned consumed=0;
        FastHandler fused=nullptr;
        const bool memory=i+1<v.size()&&(v[i+1].handler==Fast::Lower<LK::SQ,false>||v[i+1].handler==Fast::Lower<LK::LQ,false>)&&!inner(i+1);
        const bool capture=i+1+unsigned(memory)<v.size()&&v[i+1+unsigned(memory)].handler==Fast::Capture&&!inner(i+1+unsigned(memory));
#if NW_NOJIT_VU1_BUILD_LUT
        if(memory||capture){
            const auto& table=BindLUT::FuseTable();
            if(const auto it=table.find(reinterpret_cast<std::uintptr_t>(r.handler));it!=table.end()){
                if(memory){const bool load=v[i+1].handler==Fast::Lower<LK::LQ,false>;
                    fused=it->second[(load?0u:2u)+(capture?0u:1u)];
                }else fused=it->second[4];
            }
        }
#else
#define NW_RF_FUSE(O,M,BC,D) if(r.handler==Fast::Upper<Op::O,M,BC,D>){ \
    if(memory){const bool load=v[i+1].handler==Fast::Lower<LK::LQ,false>; \
        fused=load?(capture?Fast::Upper<Op::O,M,BC,D,LK::LQ,true>:Fast::Upper<Op::O,M,BC,D,LK::LQ,false>): \
            (capture?Fast::Upper<Op::O,M,BC,D,LK::SQ,true>:Fast::Upper<Op::O,M,BC,D,LK::SQ,false>); \
    }else if(capture)fused=Fast::Upper<Op::O,M,BC,D,LK::None,true>; }
#define NW_RF_MASK(O,M) NW_RF_FUSE(O,M,false,false) NW_RF_FUSE(O,M,false,true) NW_RF_FUSE(O,M,true,false) NW_RF_FUSE(O,M,true,true)
#define NW_RF_OP(O) NW_RF_MASK(O,15) NW_RF_MASK(O,14) NW_RF_MASK(O,7) NW_RF_MASK(O,1) NW_REC_MORE_MASKS(NW_RF_MASK,O)
        NW_RF_OP(Add) NW_RF_OP(Subtract) NW_RF_OP(Multiply) NW_RF_OP(Madd) NW_RF_OP(Msub)
#undef NW_RF_OP
#undef NW_RF_MASK
#undef NW_RF_FUSE
#endif
#if defined(NW_NOJIT_VU1_CAPTURE_FUSE2) && NW_NOJIT_VU1_CAPTURE_FUSE2
        if(!fused&&i+1<v.size()&&v[i+1].handler==Fast::Capture&&!inner(i+1)){
            const auto& misc=BindLUT::MiscCaptureTable();
            if(const auto it=misc.find(reinterpret_cast<std::uintptr_t>(r.handler));it!=misc.end()){
                r.handler=it->second;r.slotOffset=v[i+1].slotOffset;++consumed;
                origins[k]=origins[i];v[k++]=r;i+=consumed;
                continue;
            }
        }
#endif
        if(fused){
            r.handler=fused;
            if(memory){r.aux=v[i+1].aux;++consumed;}
            if(capture){r.slotOffset=v[i+1+unsigned(memory)].slotOffset;++consumed;}
        }
        origins[k]=origins[i];v[k++]=r;i+=consumed;
    }
    v.resize(k);origins.resize(k);
}
#endif
#if NW_NOJIT_VU1_RECORDS_LIVENESS
#include "NWVU1RecordsLiveness.inl"
#if NW_NOJIT_VU1_RECORDS_LIVENESS2
#include "NWVU1RecordsLiveness2.inl"
#endif
#endif
#if (defined(NW_NOJIT_VU1_ADMIT_SKIP) && NW_NOJIT_VU1_ADMIT_SKIP)
#include "NWVU1AdmitPlan.h"
#endif
inline bool BuildFast(Stream& stream,std::vector<unsigned>* remap=nullptr,std::vector<unsigned>* boundedRemap=nullptr
#if NW_NOJIT_VU1_RECORDS_LIVENESS
    ,bool liveness=true
#endif
#if defined(NW_NOJIT_VU1_RECORDS_CAPTURE_DROP) && NW_NOJIT_VU1_RECORDS_CAPTURE_DROP
    ,const std::vector<u8>* entries=nullptr
#endif
    ){
    std::vector<unsigned> origins;
    origins.reserve(stream.records.size());
    stream.fast.reserve(stream.records.size());
    for(const auto& old:stream.records){
        BuildRecord r{};r.cycleOff=old.cycleOff;r.age=old.age;r.aux=old.aux;
        r.slotOffset=u16(offsetof(VURegs,fmac)+old.slot*sizeof(VURegs::fmac[0]));
        const auto h=old.handler;
#if NW_NOJIT_VU1_RECORDS_COVER3
        if(h==ConflictPair){r.handler=Fast::ConflictPair;r.aux=reinterpret_cast<uintptr_t>(old.body);}
#endif
#if NW_NOJIT_VU1_RECORDS_COVER2
        if(h==Cover2Exact){
            const auto& a=*static_cast<const Action*>(old.body);
            if(!Fast::BindCover2(r,a.lowerLeaf,a.lower))return false;
        }
#endif
#if NW_NOJIT_VU1_RECORDS_FLAG_LOWERS
        if(h==FlagLowerExact){
            const auto& a=*static_cast<const Action*>(old.body);
            if(!Fast::BindFlagLower(r,a.lowerLeaf,a.lower))return false;
        }
#endif
        r.age|=u16(old.reserved<<9);
#if NW_NOJIT_VU1_RECORDS_COVERAGE
        if(h==PreparedUpper){r.handler=Fast::PreparedUpper;r.packet=*static_cast<const Packet*>(old.body);
#if defined(NW_NOJIT_VU1_ADDSUB_FAST) && NW_NOJIT_VU1_ADDSUB_FAST && defined(NW_NOJIT_VU1_NORMAL_ADDSUB) && NW_NOJIT_VU1_NORMAL_ADDSUB
            if((r.packet.op==Op::Add||r.packet.op==Op::Subtract)&&r.packet.guestMask&&NWVU1NormalExactAddSub())
                r.handler=r.packet.op==Op::Add?Fast::ExactAddSub<false>:Fast::ExactAddSub<true>;
#endif
        }
        if(h==ExactLower){r.handler=Fast::ExactLower;r.packet.legacy=static_cast<const Action*>(old.body)->lowerLeaf;}
        if(h==Loi)r.handler=Fast::Loi;
        if(h==MarkEbit)r.handler=Fast::MarkEbit;
        if(h==BudgetCheck){r.handler=Fast::BudgetCheck;const auto& pair=*static_cast<const C::Record*>(old.body);
            r.bytePC=pair.mathIndex&NW_VU1_PAIR_MASK;r.packet.originalCode=pair.issueOffset;r.packet.guestMask=pair.enqueueFlags;
        }
#endif
#if NW_NOJIT_VU1_BUILD_LUT
        {
            const auto& table=BindLUT::Table();
            if(const auto it=table.find(reinterpret_cast<std::uintptr_t>(h));it!=table.end()){
                r.handler=it->second.fast;
                switch(it->second.kind){
                case BindLUT::Kind::Upper:
                    r.packet=*static_cast<const Packet*>(old.body);
                    if(old.body)r.bytePC=offsetof(VURegs,VF)+r.packet.fs*16u;
                    break;
                case BindLUT::Kind::Misc:r.packet=*static_cast<const Packet*>(old.body);break;
                case BindLUT::Kind::Branch:r.bytePC=static_cast<const C::Record*>(old.body)->bytePC;break;
                case BindLUT::Kind::LowerLoad:r.aux=MemoryFields(u32(old.aux),true);break;
                case BindLUT::Kind::LowerStore:r.aux=MemoryFields(u32(old.aux),false);break;
                case BindLUT::Kind::Plain:break;
                }
            }
        }
#else
#define NW_RF_BIND(H) if(h==H)r.handler=Fast::H;
#define NW_RF_SOFT(K) if(h==PublishSoft<K>)r.handler=Fast::Publish<K>;
#define NW_RF_UPPER(O,M,BC,D) if(h==Upper<Op::O,M,BC,D>){r.handler=Fast::Upper<Op::O,M,BC,D>;r.packet=*static_cast<const Packet*>(old.body);}
#define NW_RF_MASK(O,M) NW_RF_UPPER(O,M,false,false) NW_RF_UPPER(O,M,false,true) NW_RF_UPPER(O,M,true,false) NW_RF_UPPER(O,M,true,true)
#define NW_RF_OP(O) NW_RF_MASK(O,15) NW_RF_MASK(O,14) NW_RF_MASK(O,7) NW_RF_MASK(O,1) NW_REC_MORE_MASKS(NW_RF_MASK,O)
        NW_RF_OP(Add) NW_RF_OP(Subtract) NW_RF_OP(Multiply) NW_RF_OP(Madd) NW_RF_OP(Msub)
#undef NW_RF_OP
#undef NW_RF_MASK
#undef NW_RF_UPPER
#if NW_NOJIT_VU1_UPPER_MISC_PACKETS
#define NW_RF_MISC(O,M,BC) if(h==Misc<Op::O,M,BC>){r.handler=Fast::Misc<Op::O,M,BC>;r.packet=*static_cast<const Packet*>(old.body);}
#define NW_RF_MASK(O,M) NW_RF_MISC(O,M,false) NW_RF_MISC(O,M,true)
#if defined(NW_NOJIT_VU1_MISC_LEAN) && NW_NOJIT_VU1_MISC_LEAN
#define NW_RF_OP(O) NW_RF_MASK(O,15) NW_RF_MASK(O,14) NW_RF_MASK(O,7) NW_RF_MASK(O,1) NW_VU1_MISC_MORE_MASKS(NW_RF_MASK,O)
#else
#define NW_RF_OP(O) NW_RF_MASK(O,15) NW_RF_MASK(O,14) NW_RF_MASK(O,7) NW_RF_MASK(O,1)
#endif
        NW_RF_OP(Max) NW_RF_OP(Mini) NW_RF_OP(Ftoi0) NW_RF_OP(Ftoi4) NW_RF_OP(Ftoi12) NW_RF_OP(Ftoi15)
        NW_RF_OP(Itof0) NW_RF_OP(Itof4) NW_RF_OP(Itof12) NW_RF_OP(Itof15) NW_RF_OP(Abs) NW_RF_OP(Clip)
#undef NW_RF_OP
#undef NW_RF_MASK
#undef NW_RF_MISC
#endif
#define NW_RF_LOWER(K) if(h==Lower<LK::K,true>)r.handler=Fast::Lower<LK::K,true>;if(h==Lower<LK::K,false>)r.handler=Fast::Lower<LK::K,false>;
        NW_RF_LOWER(LQ) NW_RF_LOWER(LQI) NW_RF_LOWER(SQ) NW_RF_LOWER(SQI)
        NW_RF_LOWER(IADDIU) NW_RF_LOWER(IADDI) NW_RF_LOWER(IADD) NW_RF_LOWER(ISUB) NW_RF_LOWER(IAND) NW_RF_LOWER(IOR)
        NW_RF_LOWER(ISUBIU) NW_RF_LOWER(MTIR) NW_RF_LOWER(MFIR) NW_RF_LOWER(ILW) NW_RF_LOWER(ILWR) NW_RF_LOWER(ISW) NW_RF_LOWER(ISWR)
#undef NW_RF_LOWER
        NW_RF_BIND(LowerExtra<Extra::LQ>) NW_RF_BIND(LowerExtra<Extra::SQ>)
#define NW_RF_EXTRA(K,M) if(h==LowerExtra<Extra::K,M>)r.handler=Fast::LowerExtra<Extra::K,M>;
#define NW_RF_MASK(K) NW_RF_EXTRA(K,0) NW_RF_EXTRA(K,1) NW_RF_EXTRA(K,2) NW_RF_EXTRA(K,3) NW_RF_EXTRA(K,4) NW_RF_EXTRA(K,5) NW_RF_EXTRA(K,6) NW_RF_EXTRA(K,7) NW_RF_EXTRA(K,8) NW_RF_EXTRA(K,9) NW_RF_EXTRA(K,10) NW_RF_EXTRA(K,11) NW_RF_EXTRA(K,12) NW_RF_EXTRA(K,13) NW_RF_EXTRA(K,14) NW_RF_EXTRA(K,15)
        NW_RF_MASK(Move) NW_RF_MASK(Rotate) NW_RF_MASK(Mfp)
#undef NW_RF_MASK
#undef NW_RF_EXTRA
#define NW_RF_BRANCH(K) if(h==Branch<BranchKind::K>){r.handler=Fast::Branch<BranchKind::K>;r.bytePC=static_cast<const C::Record*>(old.body)->bytePC;}
        NW_RF_BRANCH(Eq) NW_RF_BRANCH(Ne) NW_RF_BRANCH(Ltz) NW_RF_BRANCH(Gtz) NW_RF_BRANCH(Lez) NW_RF_BRANCH(Gez)
        NW_RF_BRANCH(B) NW_RF_BRANCH(Bal) NW_RF_BRANCH(Jr) NW_RF_BRANCH(Jalr)
#undef NW_RF_BRANCH
        NW_RF_BIND(Publish<0>) NW_RF_BIND(Publish<1>) NW_RF_BIND(Publish<2>) NW_RF_BIND(Publish<3>)
#if defined(NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN) && NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN
        NW_RF_SOFT(0) NW_RF_SOFT(1) NW_RF_SOFT(2) NW_RF_SOFT(3)
#endif
#if defined(NW_NOJIT_VU1_RECORDS_CAPTURE_DROP) && NW_NOJIT_VU1_RECORDS_CAPTURE_DROP
        if(h==CaptureSoft)r.handler=Fast::Capture;
#endif
        NW_RF_BIND(Capture) NW_RF_BIND(EfuAdjust) NW_RF_BIND(RetirePipe<false>) NW_RF_BIND(RetirePipe<true>)
        NW_RF_BIND(IssuePipe<false>) NW_RF_BIND(IssuePipe<true>) NW_RF_BIND(Terminal)
#undef NW_RF_SOFT
#endif
        if(h==Ialu){r.handler=Fast::Ialu;r.slotOffset=old.slot;const auto& body=*static_cast<const C::Record*>(old.body);r.ialuReg=body.ialuReg;r.ialuCycle=body.ialuCycle;}
        if(h==PipeLeaf<false>||h==PipeLeaf<true>){r.handler=h==PipeLeaf<false>?Fast::PipeLeaf<false>:Fast::PipeLeaf<true>;const auto& a=*static_cast<const Action*>(old.body);r.packet.legacy=a.lowerLeaf;r.aux=a.lower;}
#if NW_NOJIT_VU1_RECORDS_KICK
        if(h==KickCheckpoint){r.handler=Fast::KickCheckpoint;r.bytePC=u32(old.aux);}
        if(h==KickLeaf){r.bytePC=u32(old.aux);r.handler=Fast::KickLeaf;const auto& a=*static_cast<const Action*>(old.body);r.packet.legacy=a.lowerLeaf;r.aux=a.lower;}
#endif
#undef NW_RF_BIND
#if !NW_NOJIT_VU1_BUILD_LUT
        if(h==Lower<LK::LQ,false>||h==Lower<LK::LQ,true>)r.aux=MemoryFields(u32(old.aux),true);
        if(h==Lower<LK::SQ,false>||h==Lower<LK::SQ,true>)r.aux=MemoryFields(u32(old.aux),false);
        if(old.body){
#define NW_RF_SOURCE(O,M,BC,D) if(h==Upper<Op::O,M,BC,D>)r.bytePC=offsetof(VURegs,VF)+r.packet.fs*16u;
#define NW_RF_MASK(O,M) NW_RF_SOURCE(O,M,false,false) NW_RF_SOURCE(O,M,false,true) NW_RF_SOURCE(O,M,true,false) NW_RF_SOURCE(O,M,true,true)
#define NW_RF_OP(O) NW_RF_MASK(O,15) NW_RF_MASK(O,14) NW_RF_MASK(O,7) NW_RF_MASK(O,1) NW_REC_MORE_MASKS(NW_RF_MASK,O)
            NW_RF_OP(Add) NW_RF_OP(Subtract) NW_RF_OP(Multiply) NW_RF_OP(Madd) NW_RF_OP(Msub)
#undef NW_RF_OP
#undef NW_RF_MASK
#undef NW_RF_SOURCE
        }
#endif
#if NW_NOJIT_VU1_RECORDS_QP_FUSE
#if NW_NOJIT_VU1_RECORDS_COVERAGE
        if(h==PreparedUpper)Fast::BindQPUpper(r);
#endif
        if(h==PipeLeaf<false>||h==PipeLeaf<true>){
            const auto& a=*static_cast<const Action*>(old.body);
            const auto index=unsigned(&old-stream.records.data());
            const auto issue=h==PipeLeaf<false>?IssuePipe<false>:IssuePipe<true>;
            const bool adjacent=index+1<stream.records.size()&&stream.records[index+1].handler==issue&&
                stream.records[index+1].cycleOff==old.cycleOff;
            Fast::BindQP(r,a.lowerLeaf,adjacent?&stream.records[index+1]:nullptr);
        }
#endif
        if(!r.handler)return false;
        origins.push_back(unsigned(stream.fast.size()));stream.fast.push_back(r);
    }
#if NW_NOJIT_VU1_RECORDS_VI_PLAN
    Fast::PlanVI(stream.fast);
#if defined(NW_NOJIT_VU1_VI_BACKUP_TRIM) && NW_NOJIT_VU1_VI_BACKUP_TRIM
    VIBackupTrim::Mark(stream.fast);
#endif
#endif
#if NW_NOJIT_VU1_RECORDS_LIVENESS
    auto unfused=stream.fast;auto unfusedOrigins=origins;
#endif
#if defined(NW_NOJIT_VU1_RECORDS_CAPTURE_DROP) && NW_NOJIT_VU1_RECORDS_CAPTURE_DROP
    auto unfused=stream.fast;auto unfusedOrigins=origins;
#endif
    FuseFast(stream,origins);
    const auto map=[&](std::vector<unsigned>* result){
        if(!result)return;
        result->resize(stream.records.size()+1);
        unsigned next=0;
        for(unsigned i=0;i<=stream.records.size();++i){
            while(next<origins.size()&&origins[next]<i)++next;
            (*result)[i]=next;
        }
    };
    map(boundedRemap);
#if NW_NOJIT_VU1_RECORDS_COVERAGE
    stream.fastBounded=stream.fast;
#if defined(NW_NOJIT_VU1_RECORDS_CAPTURE_DROP) && NW_NOJIT_VU1_RECORDS_CAPTURE_DROP
    stream.fast=std::move(unfused);origins=std::move(unfusedOrigins);
#endif
    auto& fast=stream.fast;
    unsigned n=0;
#if defined(NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN) && NW_NOJIT_VU1_RECORDS_PUBLISH_CHAIN
    const auto soft=[&](unsigned i){
        const auto h=stream.records[origins[i]].handler;
#if defined(NW_NOJIT_VU1_RECORDS_CAPTURE_DROP) && NW_NOJIT_VU1_RECORDS_CAPTURE_DROP
        if(h==CaptureSoft)return true;
#endif
        return h==PublishSoft<0>||h==PublishSoft<1>||h==PublishSoft<2>||h==PublishSoft<3>;
    };
#if defined(NW_NOJIT_VU1_RECORDS_CAPTURE_DROP) && NW_NOJIT_VU1_RECORDS_CAPTURE_DROP
    std::vector<u8> targets;
    if(entries)targets=*entries;
    bool carry=false;
    for(unsigned i=0;i<fast.size();++i){
        const bool target=entries&&targets[origins[i]];
        if(fast[i].handler!=Fast::BudgetCheck&&!soft(i)){
            if(carry)targets[origins[i]]=1;
            carry=false;origins[n]=origins[i];fast[n++]=fast[i];
        }else carry|=target;
    }
    if(entries)entries=&targets;
#else
    for(unsigned i=0;i<fast.size();++i)if(fast[i].handler!=Fast::BudgetCheck&&!soft(i)){origins[n]=origins[i];fast[n++]=fast[i];}
#endif
#else
    for(unsigned i=0;i<fast.size();++i)if(fast[i].handler!=Fast::BudgetCheck){origins[n]=origins[i];fast[n++]=fast[i];}
#endif
    fast.resize(n);origins.resize(n);
#if defined(NW_NOJIT_VU1_RECORDS_CAPTURE_DROP) && NW_NOJIT_VU1_RECORDS_CAPTURE_DROP
    FuseFast(stream,origins,entries);
#endif
#if defined(NW_NOJIT_VU1_VI_BACKUP_TRIM) && NW_NOJIT_VU1_VI_BACKUP_TRIM
    VIBackupTrim::Apply(fast);
#endif
#if defined(NW_NOJIT_VU1_COVER2_LEAN) && NW_NOJIT_VU1_COVER2_LEAN
    for(auto& r:fast){
        if(r.handler==Fast::Cover2Run<Cover2::LQ>)r.handler=Fast::Cover2Run<Cover2::LQ,false>;
        else if(r.handler==Fast::Cover2Run<Cover2::SQ>)r.handler=Fast::Cover2Run<Cover2::SQ,false>;
    }
#endif
#if defined(NW_NOJIT_VU1_DEAD_FLAGS) && NW_NOJIT_VU1_DEAD_FLAGS
    DeadFlags::Apply(fast);
#endif
#if defined(NW_NOJIT_VU1_PUBLISH_FUSE) && NW_NOJIT_VU1_PUBLISH_FUSE
    {
        static const std::unordered_map<std::uintptr_t,FastHandler> pre=[]{
            std::unordered_map<std::uintptr_t,FastHandler> t;t.reserve(2048);
#define NW_PF_UP(O,M,BC,D) \
    t[reinterpret_cast<std::uintptr_t>(Fast::Upper<Op::O,M,BC,D>)]=Fast::Upper<Op::O,M,BC,D,LK::None,false,false,true>; \
    t[reinterpret_cast<std::uintptr_t>(Fast::Upper<Op::O,M,BC,D,LK::None,true>)]=Fast::Upper<Op::O,M,BC,D,LK::None,true,false,true>; \
    t[reinterpret_cast<std::uintptr_t>(Fast::Upper<Op::O,M,BC,D,LK::None,false,true>)]=Fast::Upper<Op::O,M,BC,D,LK::None,false,true,true>;
#define NW_PF_MASK(O,M) NW_PF_UP(O,M,false,false) NW_PF_UP(O,M,false,true) NW_PF_UP(O,M,true,false) NW_PF_UP(O,M,true,true)
#define NW_PF_OP(O) NW_PF_MASK(O,15) NW_PF_MASK(O,14) NW_PF_MASK(O,7) NW_PF_MASK(O,1) NW_REC_MORE_MASKS(NW_PF_MASK,O)
            NW_PF_OP(Add) NW_PF_OP(Subtract) NW_PF_OP(Multiply) NW_PF_OP(Madd) NW_PF_OP(Msub)
#undef NW_PF_OP
#undef NW_PF_MASK
#undef NW_PF_UP
#define NW_PF_MISC(O,M,BC) \
    t[reinterpret_cast<std::uintptr_t>(Fast::Misc<Op::O,M,BC>)]=Fast::Misc<Op::O,M,BC,false,true>; \
    t[reinterpret_cast<std::uintptr_t>(Fast::Misc<Op::O,M,BC,true>)]=Fast::Misc<Op::O,M,BC,true,true>;
#define NW_PF_MASK(O,M) NW_PF_MISC(O,M,false) NW_PF_MISC(O,M,true)
#define NW_PF_OP(O) NW_PF_MASK(O,15) NW_PF_MASK(O,14) NW_PF_MASK(O,7) NW_PF_MASK(O,1) NW_VU1_MISC_MORE_MASKS(NW_PF_MASK,O)
            NW_PF_OP(Max) NW_PF_OP(Mini) NW_PF_OP(Ftoi0) NW_PF_OP(Ftoi4) NW_PF_OP(Ftoi12) NW_PF_OP(Ftoi15)
            NW_PF_OP(Itof0) NW_PF_OP(Itof4) NW_PF_OP(Itof12) NW_PF_OP(Itof15) NW_PF_OP(Abs) NW_PF_OP(Clip)
#undef NW_PF_OP
#undef NW_PF_MASK
#undef NW_PF_MISC
            return t;
        }();
        unsigned k=0;
        for(unsigned i=0;i<fast.size();++i){
            if(fast[i].handler==Fast::Publish<0>&&i+1<fast.size()&&!(entries&&(*entries)[origins[i+1]])){
                if(const auto it=pre.find(reinterpret_cast<std::uintptr_t>(fast[i+1].handler));it!=pre.end()){
                    auto r=fast[i+1];r.handler=it->second;r.aux=fast[i].slotOffset;
                    origins[k]=origins[i];fast[k++]=r;++i;
                    continue;
                }
            }
            origins[k]=origins[i];fast[k++]=fast[i];
        }
        fast.resize(k);origins.resize(k);
    }
#endif
#if defined(NW_NOJIT_VU1_COVER2_MASKS) && NW_NOJIT_VU1_COVER2_MASKS && defined(NW_NOJIT_VU1_COVER2_LEAN) && NW_NOJIT_VU1_COVER2_LEAN
    {
#define NW_C2M(K,M) Fast::Cover2Run<Cover2::K,false,M>
#define NW_C2M_ROW(K) {nullptr,NW_C2M(K,1),NW_C2M(K,2),NW_C2M(K,3),NW_C2M(K,4),NW_C2M(K,5),NW_C2M(K,6),NW_C2M(K,7), \
        NW_C2M(K,8),NW_C2M(K,9),NW_C2M(K,10),NW_C2M(K,11),NW_C2M(K,12),NW_C2M(K,13),NW_C2M(K,14),NW_C2M(K,15)}
        static constexpr FastHandler lq[16]=NW_C2M_ROW(LQ),sq[16]=NW_C2M_ROW(SQ);
#undef NW_C2M_ROW
#undef NW_C2M
        for(auto& r:fast){
            const unsigned m=r.packet.guestMask;
            if(m<1||m>15)continue;
            if(r.handler==Fast::Cover2Run<Cover2::LQ,false>)r.handler=lq[m];
            else if(r.handler==Fast::Cover2Run<Cover2::SQ,false>)r.handler=sq[m];
        }
    }
#endif
#if defined(NW_NOJIT_VU1_BRANCH_HANDOFF) && NW_NOJIT_VU1_BRANCH_HANDOFF && defined(NW_NOJIT_VU1_EXIT_DESC) && NW_NOJIT_VU1_EXIT_DESC
    for(auto& r:fast){
        const u32 code=u32(r.aux);
        const u32 target=(r.bytePC+8+u32(s32(code<<21)>>21)*8)&0x3fffu;
#if defined(NW_NOJIT_VU1_BRANCH_AGE_STATIC) && NW_NOJIT_VU1_BRANCH_AGE_STATIC
        const bool fixed=!(r.age&256u);const unsigned age=4u-std::min(4u,unsigned(r.age&255u));
#define NW_BH_AGE(K) (!fixed?Fast::Branch<BranchKind::K,true>:age==0?Fast::Branch<BranchKind::K,true,0>:age==1?Fast::Branch<BranchKind::K,true,1>: \
        age==2?Fast::Branch<BranchKind::K,true,2>:age==3?Fast::Branch<BranchKind::K,true,3>:Fast::Branch<BranchKind::K,true,4>)
#else
#define NW_BH_AGE(K) Fast::Branch<BranchKind::K,true>
#endif
#define NW_BH(K) if(r.handler==Fast::Branch<BranchKind::K>){r.handler=NW_BH_AGE(K);r.ialuCycle=target;continue;}
        NW_BH(Eq) NW_BH(Ne) NW_BH(Ltz) NW_BH(Gtz) NW_BH(Lez) NW_BH(Gez) NW_BH(B) NW_BH(Bal) NW_BH(Jr) NW_BH(Jalr)
#undef NW_BH
#undef NW_BH_AGE
    }
#endif
#if defined(NW_NOJIT_VU1_DIV_TAIL) && NW_NOJIT_VU1_DIV_TAIL && NW_NOJIT_VU1_RECORDS_QP_FUSE
    for(auto& r:fast){
        if(r.handler==Fast::QPNumeric<QPOp::DIV,false>)r.handler=Fast::QPDivLean<false>;
        else if(r.handler==Fast::QPNumeric<QPOp::DIV,true>)r.handler=Fast::QPDivLean<true>;
    }
#endif
#if defined(NW_NOJIT_VU1_VI_AGE_STATIC) && NW_NOJIT_VU1_VI_AGE_STATIC && defined(NW_NOJIT_VU1_VI_BACKUP_TRIM) && NW_NOJIT_VU1_VI_BACKUP_TRIM
    for(auto& r:fast){
        if(r.age&256u)continue;
        const auto it=VIBackupTrim::Writers().find(reinterpret_cast<std::uintptr_t>(r.handler));
        if(it==VIBackupTrim::Writers().end())continue;
        const auto k=it->second.kind;
        if(r.handler==Fast::VIWriterHandler<-3>(k)){
            r.handler=(r.age&255u)<4u?Fast::VIWriterHandler<-4>(k):Fast::VIWriterHandler<-5>(k);
            continue;
        }
        const u32 age=4u-std::min(4u,u32(r.age&255u));
#define NW_VAS(S) if(r.handler==Fast::VIWriterHandler<S>(k)){r.handler=Fast::VIWriterHandler<S,true>(k);r.ialuCycle=age;continue;}
        NW_VAS(-1) NW_VAS(0) NW_VAS(1) NW_VAS(2) NW_VAS(3) NW_VAS(4)
#if defined(NW_NOJIT_VU1_VI_PARTIAL_SCAN) && NW_NOJIT_VU1_VI_PARTIAL_SCAN
        NW_VAS(20) NW_VAS(21) NW_VAS(22) NW_VAS(24) NW_VAS(25)
#endif
#undef NW_VAS
    }
#endif
#if defined(NW_NOJIT_VU1_VI_WRITER_QUIET) && NW_NOJIT_VU1_VI_WRITER_QUIET && defined(NW_NOJIT_VU1_VI_WRITER_LEAN) && NW_NOJIT_VU1_VI_WRITER_LEAN
    {
        static const std::unordered_map<std::uintptr_t,FastHandler> quiet=[]{
            std::unordered_map<std::uintptr_t,FastHandler> t;
            for(const auto k:{VIPlanKind::IADDIU,VIPlanKind::ISUBIU,VIPlanKind::IADDI,VIPlanKind::IADD,VIPlanKind::ISUB,
                VIPlanKind::IAND,VIPlanKind::IOR,VIPlanKind::MTIR,VIPlanKind::ILW,VIPlanKind::ILWR,
                VIPlanKind::LQI,VIPlanKind::SQI,VIPlanKind::LQD,VIPlanKind::SQD}){
#define NW_VWQ(S) t[reinterpret_cast<std::uintptr_t>(Fast::VIWriterHandler<S>(k))]=Fast::VIWriterHandler<S,false,true>(k); \
                  t[reinterpret_cast<std::uintptr_t>(Fast::VIWriterHandler<S,true>(k))]=Fast::VIWriterHandler<S,true,true>(k);
                NW_VWQ(-5) NW_VWQ(-4) NW_VWQ(-3) NW_VWQ(-2) NW_VWQ(-1) NW_VWQ(0) NW_VWQ(1) NW_VWQ(2) NW_VWQ(3) NW_VWQ(4)
#if defined(NW_NOJIT_VU1_VI_PARTIAL_SCAN) && NW_NOJIT_VU1_VI_PARTIAL_SCAN
                NW_VWQ(20) NW_VWQ(21) NW_VWQ(22) NW_VWQ(24) NW_VWQ(25)
#endif
#undef NW_VWQ
            }
            return t;
        }();
        const auto open=[](const BuildRecord& r){
            const auto w=VIBackupTrim::Writers().find(reinterpret_cast<std::uintptr_t>(r.handler));
            return w!=VIBackupTrim::Writers().end()&&(w->second.source==-3||w->second.source==-1);
        };
        for(auto& r:fast)
            if(const auto it=quiet.find(reinterpret_cast<std::uintptr_t>(r.handler));it!=quiet.end()){
                if(open(r)&&!(r.age&256u))continue;
                r.handler=it->second;
            }
    }
#endif
#endif
#if NW_NOJIT_VU1_RECORDS_LIVENESS
    auto original=std::move(stream.fast);auto originalOrigins=origins;
    stream.fast=std::move(unfused);origins=std::move(unfusedOrigins);
    if(liveness&&!
#if NW_NOJIT_VU1_RECORDS_LIVENESS2
       OptimizeFast2(stream,origins)
#else
       OptimizeFast(stream,origins)
#endif
       ){
        liveness=false;
        stream.headers.clear();
        stream.erasedPublishes=stream.erasedCaptures=stream.erasedIalu=0;
    }
#if NW_NOJIT_VU1_RECORDS_DIRECT_LINK
    stream.ialuFolded=liveness;
#endif
    if(liveness)FuseFast(stream,origins);
    else {stream.fast=std::move(original);origins=std::move(originalOrigins);}
#endif
#if NW_NOJIT_VU1_RECORDS_DIRECT_LINK
    for(auto& r:stream.fast)if(r.handler==Fast::Terminal&&stream.exitKeyValid
#if NW_NOJIT_VU1_RECORDS_EBIT
       &&!stream.ebit
#endif
    ){
        unsigned mask=0;for(unsigned i=0;i<4;++i)if(stream.writers[i])mask|=1u<<i;
        bool noIalu=true;
#if NW_NOJIT_VU1_RECORDS_LIVENESS
        if(r.ialuCycle)for(const auto* w:stream.headers[r.ialuCycle-1]->ialu)noIalu&=!w;
#endif
#if defined(NW_NOJIT_VU1_EXIT_AGE_STATIC) && NW_NOJIT_VU1_EXIT_AGE_STATIC
        const bool ageKnown=noIalu&&!(stream.finalAge&256u);
        if(ageKnown)r.ialuCycle=4u-std::min(4u,unsigned(stream.finalAge&255u));
#define NW_RD_MASK(M) if(mask==M)r.handler=ageKnown?(stream.branch?Fast::TerminalBody<M,1,true,true,true>:Fast::TerminalBody<M,0,true,true,true>): \
    stream.branch?(noIalu?Fast::TerminalBody<M,1,true,true>:Fast::TerminalBody<M,1,false,true>): \
    (noIalu?Fast::TerminalBody<M,0,true,true>:Fast::TerminalBody<M,0,false,true>);
#else
#define NW_RD_MASK(M) if(mask==M)r.handler=stream.branch? \
    (noIalu?Fast::TerminalBody<M,1,true,true>:Fast::TerminalBody<M,1,false,true>): \
    (noIalu?Fast::TerminalBody<M,0,true,true>:Fast::TerminalBody<M,0,false,true>);
#endif
#if defined(NW_NOJIT_VU1_LINK_MEMO) && NW_NOJIT_VU1_LINK_MEMO
        NW_RD_MASK(0) NW_RD_MASK(1) NW_RD_MASK(2) NW_RD_MASK(3) NW_RD_MASK(4) NW_RD_MASK(5) NW_RD_MASK(6) NW_RD_MASK(7)
        NW_RD_MASK(8) NW_RD_MASK(9) NW_RD_MASK(10) NW_RD_MASK(11) NW_RD_MASK(12) NW_RD_MASK(13) NW_RD_MASK(14) NW_RD_MASK(15)
#else
        NW_RD_MASK(0) NW_RD_MASK(15)
#endif
#undef NW_RD_MASK
#if defined(NW_NOJIT_VU1_EXIT_JUNCTION) && NW_NOJIT_VU1_EXIT_JUNCTION
        {
            FastHandler twin=nullptr;
#define NW_JT(M) if(mask==M)twin=stream.branch? \
    (ageKnown?Fast::JunctionEnd<M,1,true,true>:noIalu?Fast::JunctionEnd<M,1,true,false>:Fast::JunctionEnd<M,1,false,false>): \
    (ageKnown?Fast::JunctionEnd<M,0,true,true>:noIalu?Fast::JunctionEnd<M,0,true,false>:Fast::JunctionEnd<M,0,false,false>);
            NW_JT(0) NW_JT(1) NW_JT(2) NW_JT(3) NW_JT(4) NW_JT(5) NW_JT(6) NW_JT(7)
            NW_JT(8) NW_JT(9) NW_JT(10) NW_JT(11) NW_JT(12) NW_JT(13) NW_JT(14) NW_JT(15)
#undef NW_JT
            r.packet={};
            Fast::Junction::Put(r,Fast::Junction::FallAt,&Fast::Junction::none);Fast::Junction::Put(r,Fast::Junction::TakenAt,&Fast::Junction::none);
            Fast::Junction::Put(r,Fast::Junction::TwinAt,twin);
        }
#endif
#if defined(NW_NOJIT_VU1_BRANCH_QUIET) && NW_NOJIT_VU1_BRANCH_QUIET && defined(NW_NOJIT_VU1_EXIT_DEFER) && NW_NOJIT_VU1_EXIT_DEFER && defined(NW_NOJIT_VU1_BRANCH_HANDOFF) && NW_NOJIT_VU1_BRANCH_HANDOFF
        if(r.handler!=Fast::Terminal)for(auto& b:stream.fast){
#define NW_BQ_AGE(K,A) if(b.handler==Fast::Branch<BranchKind::K,true,A>){b.handler=Fast::Branch<BranchKind::K,true,A,true>;continue;}
#define NW_BQ(K) NW_BQ_AGE(K,0) NW_BQ_AGE(K,1) NW_BQ_AGE(K,2) NW_BQ_AGE(K,3) NW_BQ_AGE(K,4) NW_BQ_AGE(K,5)
            NW_BQ(Eq) NW_BQ(Ne) NW_BQ(Ltz) NW_BQ(Gtz) NW_BQ(Lez) NW_BQ(Gez) NW_BQ(B) NW_BQ(Bal) NW_BQ(Jr) NW_BQ(Jalr)
#undef NW_BQ
#undef NW_BQ_AGE
        }
#endif
    }
#endif
    map(remap);
#if NW_NOJIT_VU1_RECORDS_STATS
    for(const auto& r:stream.fast)++stream.fastKindCounts[r.age>>9];
#endif
    return true;
}
