// SPDX-License-Identifier: GPL-3.0-or-later
namespace AdmitPlan {
enum : unsigned { SkipFs=1u, SkipFt=2u, SkipAcc=4u };
constexpr unsigned AccReg=32, Regs=33;
struct Operands {
    unsigned mask=0;
    int fs=-1, ft=-1;
    unsigned ftLanes=0;
    bool acc=false;
    int dest=-1;
};
inline bool Describe(const Packet& p,Operands& o){
    if(!p.execute||unsigned(p.op)>unsigned(Op::Msub))return false;
    o.mask=p.guestMask&15u;
    o.fs=p.fs;
    if(p.broadcast==Broadcast::I||p.broadcast==Broadcast::Q){o.ft=-1;o.ftLanes=0;}
    else if(p.broadcast==Broadcast::None){o.ft=p.ft;o.ftLanes=o.mask;}
    else {o.ft=p.ft;o.ftLanes=8u>>(unsigned(p.broadcast)-1);}
    o.acc=p.op==Op::Madd||p.op==Op::Msub;
    o.dest=p.destination==A::Destination::ACC?int(AccReg):(p.fd?int(p.fd):-1);
    return true;
}
template<class T> inline void ForEachUpper(T&& f){
#define NW_AP_UP(O,M,BC,D) \
    f(Fast::Upper<Op::O,M,BC,D>,false); \
    f(Fast::Upper<Op::O,M,BC,D,LK::LQ,true>,true);f(Fast::Upper<Op::O,M,BC,D,LK::LQ,false>,true); \
    f(Fast::Upper<Op::O,M,BC,D,LK::SQ,true>,false);f(Fast::Upper<Op::O,M,BC,D,LK::SQ,false>,false); \
    f(Fast::Upper<Op::O,M,BC,D,LK::None,true>,false); \
    f(Fast::Upper<Op::O,M,BC,D,LK::None,false,true>,false); \
    f(Fast::Upper<Op::O,M,BC,D,LK::LQ,false,true>,true);f(Fast::Upper<Op::O,M,BC,D,LK::SQ,false,true>,false); \
    NW_AP_PRE(O,M,BC,D)
#if defined(NW_NOJIT_VU1_PUBLISH_FUSE) && NW_NOJIT_VU1_PUBLISH_FUSE
#define NW_AP_PRE(O,M,BC,D) \
    f(Fast::Upper<Op::O,M,BC,D,LK::None,false,false,true>,false);f(Fast::Upper<Op::O,M,BC,D,LK::None,true,false,true>,false); \
    f(Fast::Upper<Op::O,M,BC,D,LK::None,false,true,true>,false);
#else
#define NW_AP_PRE(O,M,BC,D)
#endif
#define NW_AP_MASK(O,M) NW_AP_UP(O,M,false,false) NW_AP_UP(O,M,false,true) NW_AP_UP(O,M,true,false) NW_AP_UP(O,M,true,true)
#define NW_AP_OP(O) NW_AP_MASK(O,15) NW_AP_MASK(O,14) NW_AP_MASK(O,7) NW_AP_MASK(O,1) NW_REC_MORE_MASKS(NW_AP_MASK,O)
    NW_AP_OP(Add) NW_AP_OP(Subtract) NW_AP_OP(Multiply) NW_AP_OP(Madd) NW_AP_OP(Msub)
#undef NW_AP_OP
#undef NW_AP_MASK
#undef NW_AP_PRE
#undef NW_AP_UP
}
inline const std::unordered_map<std::uintptr_t,bool>& Uppers(){
    static const std::unordered_map<std::uintptr_t,bool> t=[]{
        std::unordered_map<std::uintptr_t,bool> s;s.reserve(8192);
        ForEachUpper([&](FastHandler h,bool load){s[reinterpret_cast<std::uintptr_t>(h)]=load;});
        return s;
    }();
    return t;
}
inline const std::unordered_set<std::uintptr_t>& Quiet(){
    static const std::unordered_set<std::uintptr_t> t=[]{
        std::unordered_set<std::uintptr_t> s;s.reserve(1024);
        const auto add=[&](FastHandler h){s.insert(reinterpret_cast<std::uintptr_t>(h));};
        add(Fast::Publish<0>);add(Fast::Publish<1>);add(Fast::Publish<2>);add(Fast::Publish<3>);
        add(Fast::Capture);add(Fast::Ialu);add(Fast::EfuAdjust);add(Fast::Loi);add(Fast::MarkEbit);
        add(Fast::RetirePipe<false>);add(Fast::RetirePipe<true>);add(Fast::IssuePipe<false>);add(Fast::IssuePipe<true>);
#if NW_NOJIT_VU1_RECORDS_KICK
        add(Fast::KickCheckpoint);
#endif
#define NW_AP_LOWER(K) add(Fast::Lower<LK::K,true>);add(Fast::Lower<LK::K,false>);
        NW_AP_LOWER(SQ) NW_AP_LOWER(IADDIU) NW_AP_LOWER(IADDI) NW_AP_LOWER(IADD) NW_AP_LOWER(ISUB) NW_AP_LOWER(IAND) NW_AP_LOWER(IOR)
        NW_AP_LOWER(ISUBIU) NW_AP_LOWER(MTIR) NW_AP_LOWER(ILW) NW_AP_LOWER(ILWR) NW_AP_LOWER(ISW) NW_AP_LOWER(ISWR)
#undef NW_AP_LOWER
        add(Fast::LowerExtra<Extra::SQ>);
#if NW_NOJIT_VU1_RECORDS_COVER2
#define NW_AP_C2(K) add(Fast::Cover2Run<Cover2::K>);add(Fast::Cover2Run<Cover2::K,false>);
        NW_AP_C2(SQ) NW_AP_C2(FCSET) NW_AP_C2(RINIT) NW_AP_C2(RXOR) NW_AP_C2(Nop) NW_AP_C2(External)
#undef NW_AP_C2
#define NW_AP_C2M(M) add(Fast::Cover2Run<Cover2::SQ,false,M>);
        NW_AP_C2M(1) NW_AP_C2M(2) NW_AP_C2M(3) NW_AP_C2M(4) NW_AP_C2M(5) NW_AP_C2M(6) NW_AP_C2M(7) NW_AP_C2M(8)
        NW_AP_C2M(9) NW_AP_C2M(10) NW_AP_C2M(11) NW_AP_C2M(12) NW_AP_C2M(13) NW_AP_C2M(14) NW_AP_C2M(15)
#undef NW_AP_C2M
#endif
#if NW_NOJIT_VU1_RECORDS_FLAG_LOWERS
#define NW_AP_FL(K) add(Fast::FlagLowerRun<FlagLower::K>);
        NW_AP_FL(FSAND) NW_AP_FL(FSEQ) NW_AP_FL(FSOR) NW_AP_FL(FSSET) NW_AP_FL(FMAND) NW_AP_FL(FMEQ) NW_AP_FL(FMOR)
        NW_AP_FL(FCAND) NW_AP_FL(FCEQ) NW_AP_FL(FCOR) NW_AP_FL(FCGET) NW_AP_FL(SQI) NW_AP_FL(SQD)
#undef NW_AP_FL
#endif
#if NW_NOJIT_VU1_RECORDS_VI_PLAN
        for(const auto k:{VIPlanKind::IADDIU,VIPlanKind::ISUBIU,VIPlanKind::IADDI,VIPlanKind::IADD,VIPlanKind::ISUB,
            VIPlanKind::IAND,VIPlanKind::IOR,VIPlanKind::MTIR,VIPlanKind::ILW,VIPlanKind::ILWR,VIPlanKind::SQI,VIPlanKind::SQD}){
#define NW_AP_VI(S) add(Fast::VIWriterHandler<S>(k));
#define NW_AP_VK(S) add(Fast::VIWriterHandler<S,true>(k));
            NW_AP_VI(-5) NW_AP_VI(-4) NW_AP_VI(-3) NW_AP_VI(-2) NW_AP_VI(-1) NW_AP_VI(0) NW_AP_VI(1) NW_AP_VI(2) NW_AP_VI(3) NW_AP_VI(4)
            NW_AP_VK(-1) NW_AP_VK(0) NW_AP_VK(1) NW_AP_VK(2) NW_AP_VK(3) NW_AP_VK(4)
#if defined(NW_NOJIT_VU1_VI_PARTIAL_SCAN) && NW_NOJIT_VU1_VI_PARTIAL_SCAN
            NW_AP_VI(20) NW_AP_VI(21) NW_AP_VI(22) NW_AP_VI(24) NW_AP_VI(25)
            NW_AP_VK(20) NW_AP_VK(21) NW_AP_VK(22) NW_AP_VK(24) NW_AP_VK(25)
#endif
#undef NW_AP_VK
#undef NW_AP_VI
        }
#endif
#if NW_NOJIT_VU1_RECORDS_QP_FUSE
        add(Fast::QPDivLean<false>);add(Fast::QPDivLean<true>);
#define NW_AP_QP(K) add(Fast::QPNumeric<QPOp::K,false>);add(Fast::QPNumeric<QPOp::K,true>);
        NW_AP_QP(DIV) NW_AP_QP(SQRT) NW_AP_QP(RSQRT) NW_AP_QP(ESADD) NW_AP_QP(ERSADD) NW_AP_QP(ELENG) NW_AP_QP(ERLENG)
        NW_AP_QP(EATANxy) NW_AP_QP(EATANxz) NW_AP_QP(ESUM) NW_AP_QP(ERCPR) NW_AP_QP(ESQRT) NW_AP_QP(ERSQRT)
        NW_AP_QP(ESIN) NW_AP_QP(EATAN) NW_AP_QP(EEXP)
#undef NW_AP_QP
#endif
        return s;
    }();
    return t;
}
enum class Write : u8 { Packet, LoadAux, MoveAux, LoadBytePC };
struct Writer { Write how; unsigned lanes; };
inline const std::unordered_map<std::uintptr_t,Writer>& Writers(){
    static const std::unordered_map<std::uintptr_t,Writer> t=[]{
        std::unordered_map<std::uintptr_t,Writer> s;s.reserve(2048);
        const auto put=[&](FastHandler h,Write w,unsigned lanes){s[reinterpret_cast<std::uintptr_t>(h)]={w,lanes};};
        for(const auto& e:BindLUT::Table())if(e.second.kind==BindLUT::Kind::Misc)put(e.second.fast,Write::Packet,16);
#if defined(NW_NOJIT_VU1_CAPTURE_FUSE2) && NW_NOJIT_VU1_CAPTURE_FUSE2
        for(const auto& e:BindLUT::MiscCaptureTable())put(e.second,Write::Packet,16);
#endif
#if defined(NW_NOJIT_VU1_PUBLISH_FUSE) && NW_NOJIT_VU1_PUBLISH_FUSE
#define NW_AP_MISC(O,M,BC) put(Fast::Misc<Op::O,M,BC,false,true>,Write::Packet,16);put(Fast::Misc<Op::O,M,BC,true,true>,Write::Packet,16);
#define NW_AP_MASK(O,M) NW_AP_MISC(O,M,false) NW_AP_MISC(O,M,true)
#define NW_AP_OP(O) NW_AP_MASK(O,15) NW_AP_MASK(O,14) NW_AP_MASK(O,7) NW_AP_MASK(O,1) NW_VU1_MISC_MORE_MASKS(NW_AP_MASK,O)
        NW_AP_OP(Max) NW_AP_OP(Mini) NW_AP_OP(Ftoi0) NW_AP_OP(Ftoi4) NW_AP_OP(Ftoi12) NW_AP_OP(Ftoi15)
        NW_AP_OP(Itof0) NW_AP_OP(Itof4) NW_AP_OP(Itof12) NW_AP_OP(Itof15) NW_AP_OP(Abs) NW_AP_OP(Clip)
#undef NW_AP_OP
#undef NW_AP_MASK
#undef NW_AP_MISC
#endif
        put(Fast::Lower<LK::LQ,true>,Write::LoadAux,15);put(Fast::Lower<LK::LQ,false>,Write::LoadAux,15);
#define NW_AP_EXTRA(M) put(Fast::LowerExtra<Extra::Move,M>,Write::MoveAux,M);put(Fast::LowerExtra<Extra::Rotate,M>,Write::MoveAux,M); \
        put(Fast::LowerExtra<Extra::Mfp,M>,Write::MoveAux,M);
        NW_AP_EXTRA(0) NW_AP_EXTRA(1) NW_AP_EXTRA(2) NW_AP_EXTRA(3) NW_AP_EXTRA(4) NW_AP_EXTRA(5) NW_AP_EXTRA(6) NW_AP_EXTRA(7)
        NW_AP_EXTRA(8) NW_AP_EXTRA(9) NW_AP_EXTRA(10) NW_AP_EXTRA(11) NW_AP_EXTRA(12) NW_AP_EXTRA(13) NW_AP_EXTRA(14) NW_AP_EXTRA(15)
#undef NW_AP_EXTRA
#if NW_NOJIT_VU1_RECORDS_COVER2
#define NW_AP_C2(K) put(Fast::Cover2Run<Cover2::K>,Write::Packet,16);put(Fast::Cover2Run<Cover2::K,false>,Write::Packet,16);
        NW_AP_C2(LQ) NW_AP_C2(RGET) NW_AP_C2(RNEXT)
#undef NW_AP_C2
#define NW_AP_C2M(M) put(Fast::Cover2Run<Cover2::LQ,false,M>,Write::Packet,16);
        NW_AP_C2M(1) NW_AP_C2M(2) NW_AP_C2M(3) NW_AP_C2M(4) NW_AP_C2M(5) NW_AP_C2M(6) NW_AP_C2M(7) NW_AP_C2M(8)
        NW_AP_C2M(9) NW_AP_C2M(10) NW_AP_C2M(11) NW_AP_C2M(12) NW_AP_C2M(13) NW_AP_C2M(14) NW_AP_C2M(15)
#undef NW_AP_C2M
#endif
#if NW_NOJIT_VU1_RECORDS_VI_PLAN
        for(const auto k:{VIPlanKind::LQI,VIPlanKind::LQD}){
#define NW_AP_VI(S) put(Fast::VIWriterHandler<S>(k),Write::LoadBytePC,16);
#define NW_AP_VK(S) put(Fast::VIWriterHandler<S,true>(k),Write::LoadBytePC,16);
            NW_AP_VI(-5) NW_AP_VI(-4) NW_AP_VI(-3) NW_AP_VI(-2) NW_AP_VI(-1) NW_AP_VI(0) NW_AP_VI(1) NW_AP_VI(2) NW_AP_VI(3) NW_AP_VI(4)
            NW_AP_VK(-1) NW_AP_VK(0) NW_AP_VK(1) NW_AP_VK(2) NW_AP_VK(3) NW_AP_VK(4)
#if defined(NW_NOJIT_VU1_VI_PARTIAL_SCAN) && NW_NOJIT_VU1_VI_PARTIAL_SCAN
            NW_AP_VI(20) NW_AP_VI(21) NW_AP_VI(22) NW_AP_VI(24) NW_AP_VI(25)
            NW_AP_VK(20) NW_AP_VK(21) NW_AP_VK(22) NW_AP_VK(24) NW_AP_VK(25)
#endif
#undef NW_AP_VK
#undef NW_AP_VI
        }
#endif
        return s;
    }();
    return t;
}
inline unsigned MiscKnown(const Packet& p,const std::array<u8,Regs>& known){
    const auto lanes=[&](unsigned reg){return reg==0?15u:unsigned(known[reg]);};
    const unsigned m=p.guestMask&15u;
    if(p.op>=Op::Itof0&&p.op<=Op::Itof15)return m;
    if(p.op==Op::Abs)return lanes(p.fs)&m;
    if(p.op==Op::Max||p.op==Op::Mini){
        unsigned ft;
        if(p.broadcast==Broadcast::None)ft=lanes(p.ft);
        else if(p.broadcast>=Broadcast::X&&p.broadcast<=Broadcast::W)ft=(lanes(p.ft)&(8u>>(unsigned(p.broadcast)-1)))?15u:0u;
        else ft=0;
        return lanes(p.fs)&ft&m;
    }
    return 0;
}
inline const std::unordered_set<std::uintptr_t>& Moves(){
    static const std::unordered_set<std::uintptr_t> t=[]{
        std::unordered_set<std::uintptr_t> s;
#define NW_AP_M(M) s.insert(reinterpret_cast<std::uintptr_t>(Fast::LowerExtra<Extra::Move,M>));
        NW_AP_M(0) NW_AP_M(1) NW_AP_M(2) NW_AP_M(3) NW_AP_M(4) NW_AP_M(5) NW_AP_M(6) NW_AP_M(7)
        NW_AP_M(8) NW_AP_M(9) NW_AP_M(10) NW_AP_M(11) NW_AP_M(12) NW_AP_M(13) NW_AP_M(14) NW_AP_M(15)
#undef NW_AP_M
        return s;
    }();
    return t;
}
inline const std::unordered_set<std::uintptr_t>& Rotates(){
    static const std::unordered_set<std::uintptr_t> t=[]{
        std::unordered_set<std::uintptr_t> s;
#define NW_AP_M(M) s.insert(reinterpret_cast<std::uintptr_t>(Fast::LowerExtra<Extra::Rotate,M>));
        NW_AP_M(0) NW_AP_M(1) NW_AP_M(2) NW_AP_M(3) NW_AP_M(4) NW_AP_M(5) NW_AP_M(6) NW_AP_M(7)
        NW_AP_M(8) NW_AP_M(9) NW_AP_M(10) NW_AP_M(11) NW_AP_M(12) NW_AP_M(13) NW_AP_M(14) NW_AP_M(15)
#undef NW_AP_M
        return s;
    }();
    return t;
}
enum class Class : u8 { Unknown, Upper, UpperLoad, Quiet, Packet, LoadAux, LoadBytePC, Move, Rotate, Mfp };
inline const std::unordered_map<std::uintptr_t,Class>& Classes(){
    static const std::unordered_map<std::uintptr_t,Class> t=[]{
        std::unordered_map<std::uintptr_t,Class> s;s.reserve(16384);
        for(const auto& e:Uppers())s[e.first]=e.second?Class::UpperLoad:Class::Upper;
        for(const auto h:Quiet())s[h]=Class::Quiet;
        for(const auto& e:Writers())s[e.first]=e.second.how==Write::Packet?Class::Packet:e.second.how==Write::LoadAux?Class::LoadAux:
            e.second.how==Write::LoadBytePC?Class::LoadBytePC:Class::Mfp;
        for(const auto h:Moves())s[h]=Class::Move;
        for(const auto h:Rotates())s[h]=Class::Rotate;
        return s;
    }();
    return t;
}
inline void Plan(const FastRecords& v,const std::vector<u8>& targets,std::vector<u8>& skips){
    std::array<u8,Regs> known{};
    skips.assign(v.size(),0);
    const auto& classes=Classes();
    const auto clear=[&](unsigned offset,unsigned lanes){if(offset<32*16)known[offset/16]&=u8(~lanes);};
    const auto set=[&](unsigned offset,unsigned lanes,unsigned good){
        if(offset<32*16)known[offset/16]=u8((known[offset/16]&~lanes)|(good&lanes));
    };
    for(unsigned i=0;i<v.size();++i){
        const auto& r=v[i];
        if(targets[i])known.fill(0);
        const auto it=classes.find(reinterpret_cast<std::uintptr_t>(r.handler));
        const Class k=it==classes.end()?Class::Unknown:it->second;
        switch(k){
        case Class::Upper:case Class::UpperLoad:{
            Operands o;
            if(!Describe(r.packet,o)){known.fill(0);break;}
            const auto has=[&](int reg,unsigned lanes){return reg==0||(known[reg]&lanes)==lanes;};
            u8 s=0;
            if(has(o.fs,o.mask))s|=SkipFs;
            if(o.ft>=0&&has(o.ft,o.ftLanes))s|=SkipFt;
            if(o.acc&&has(int(AccReg),o.mask))s|=SkipAcc;
            skips[i]=s;
            known[o.fs]|=u8(o.mask);
            if(o.ft>=0)known[o.ft]|=u8(o.ftLanes);
            if(o.acc)known[AccReg]|=u8(o.mask);
            if(o.dest>=0)known[o.dest]&=u8(~o.mask);
            if(k==Class::UpperLoad)clear(unsigned(r.aux>>16)&0xffffu,15);
            break;
        }
        case Class::Quiet:break;
        case Class::Packet:
            if(r.packet.execute&&unsigned(r.packet.op)>=unsigned(Op::Max)){
                if(r.packet.op!=Op::Clip)set(r.packet.destinationOffset,r.packet.guestMask&15u,MiscKnown(r.packet,known));
            }else clear(r.packet.destinationOffset,r.packet.guestMask&15u);
            break;
        case Class::LoadAux:clear(unsigned(r.aux>>16)&0xffffu,15);break;
        case Class::LoadBytePC:clear(r.bytePC,r.packet.guestMask&15u);break;
        case Class::Move:case Class::Rotate:case Class::Mfp:{
            const unsigned code=unsigned(r.aux),fs=(code>>11)&31u,m=(code>>21)&15u;
            const unsigned src=fs==0?15u:unsigned(known[fs]);
            const unsigned good=k==Class::Move?src:k==Class::Rotate?(((src<<1)&14u)|((src>>3)&1u)):0u;
            set(((code>>16)&31u)*16u,m,good);
            break;
        }
        case Class::Unknown:known.fill(0);break;
        }
    }
}
#if defined(NW_NOJIT_VU1_ADMIT_SKIP) && NW_NOJIT_VU1_ADMIT_SKIP
inline const std::unordered_map<std::uintptr_t,std::array<FastHandler,8>>& Variants(){
    static const std::unordered_map<std::uintptr_t,std::array<FastHandler,8>> t=[]{
        std::unordered_map<std::uintptr_t,std::array<FastHandler,8>> s;s.reserve(1024);
#define NW_AK3(O,M,BC,C,X,P) s[reinterpret_cast<std::uintptr_t>(Fast::Upper<Op::O,M,BC,false,LK::None,C,X,P>)]={nullptr, \
    Fast::Upper<Op::O,M,BC,false,LK::None,C,X,P,1>,Fast::Upper<Op::O,M,BC,false,LK::None,C,X,P,2>,Fast::Upper<Op::O,M,BC,false,LK::None,C,X,P,3>, \
    nullptr,nullptr,nullptr,nullptr};
#define NW_AK7(O,M,BC,C,X,P) s[reinterpret_cast<std::uintptr_t>(Fast::Upper<Op::O,M,BC,false,LK::None,C,X,P>)]={nullptr, \
    Fast::Upper<Op::O,M,BC,false,LK::None,C,X,P,1>,Fast::Upper<Op::O,M,BC,false,LK::None,C,X,P,2>,Fast::Upper<Op::O,M,BC,false,LK::None,C,X,P,3>, \
    Fast::Upper<Op::O,M,BC,false,LK::None,C,X,P,4>,Fast::Upper<Op::O,M,BC,false,LK::None,C,X,P,5>,Fast::Upper<Op::O,M,BC,false,LK::None,C,X,P,6>, \
    Fast::Upper<Op::O,M,BC,false,LK::None,C,X,P,7>};
#if defined(NW_NOJIT_VU1_PUBLISH_FUSE) && NW_NOJIT_VU1_PUBLISH_FUSE
#define NW_AK_SHAPES(K,O,M,BC) K(O,M,BC,false,false,false) K(O,M,BC,true,false,false) K(O,M,BC,false,true,false) \
    K(O,M,BC,false,false,true) K(O,M,BC,true,false,true) K(O,M,BC,false,true,true)
#else
#define NW_AK_SHAPES(K,O,M,BC) K(O,M,BC,false,false,false) K(O,M,BC,true,false,false) K(O,M,BC,false,true,false)
#endif
#define NW_AK_BC(K,O,M) NW_AK_SHAPES(K,O,M,false) NW_AK_SHAPES(K,O,M,true)
#define NW_AK_MASKS(K,O) NW_AK_BC(K,O,15) NW_AK_BC(K,O,14) NW_AK_BC(K,O,12) NW_AK_BC(K,O,8) NW_AK_BC(K,O,7) \
    NW_AK_BC(K,O,4) NW_AK_BC(K,O,2) NW_AK_BC(K,O,1)
        NW_AK_MASKS(NW_AK3,Add) NW_AK_MASKS(NW_AK3,Subtract) NW_AK_MASKS(NW_AK3,Multiply)
        NW_AK_MASKS(NW_AK7,Madd) NW_AK_MASKS(NW_AK7,Msub)
#undef NW_AK_MASKS
#undef NW_AK_BC
#undef NW_AK_SHAPES
#undef NW_AK7
#undef NW_AK3
        return s;
    }();
    return t;
}
inline void Apply(Stream& stream,const std::vector<u8>& targets){
    auto& v=stream.fast;
    std::vector<u8> skips;Plan(v,targets,skips);
    const auto& table=Variants();
    bool any=false;
    for(unsigned i=0;i<v.size();++i){
        if(!skips[i])continue;
        const auto it=table.find(reinterpret_cast<std::uintptr_t>(v[i].handler));
        if(it==table.end())continue;
        Operands o;Describe(v[i].packet,o);
        unsigned k=skips[i];
        if(!o.acc)k&=3u;
        if(o.ft<0)k&=~unsigned(SkipFt);
        if(!k||!it->second[k])continue;
        if(!any){stream.fastSafe=v;any=true;}
        v[i].handler=it->second[k];
    }
}
#endif
}
