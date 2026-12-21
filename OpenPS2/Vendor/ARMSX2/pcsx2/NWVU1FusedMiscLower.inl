// SPDX-License-Identifier: GPL-3.0-or-later
template<Kind K,unsigned M>
[[gnu::always_inline]] inline void RunMisc(VURegs& v,u32 code){
    const unsigned it=(code>>16)&15,is=(code>>11)&15,ft=(code>>16)&31;
    if constexpr(K==Kind::MOVE||K==Kind::MR32){
        if(ft) NWVU1MoveNeon::Run<K==Kind::MR32,M>(v,code);
    } else if constexpr(K==Kind::MFP){
        if(ft){
            const uint32x4_t mask={M&8?~0u:0u,M&4?~0u:0u,M&2?~0u:0u,M&1?~0u:0u};
            vst1q_u32(v.VF[ft].UL,vbslq_u32(mask,vdupq_n_u32(v.VI[REG_P].UL),vld1q_u32(v.VF[ft].UL)));
        }
    } else if constexpr(K==Kind::FCSET) v.clipflag=code&0xffffff;
    else if constexpr(K==Kind::FCAND) v.VI[1].US[0]=bool((v.VI[REG_CLIP_FLAG].UL&0xffffff)&(code&0xffffff));
    else if constexpr(K==Kind::FCEQ) v.VI[1].US[0]=(v.VI[REG_CLIP_FLAG].UL&0xffffff)==(code&0xffffff);
    else if constexpr(K==Kind::FCOR) v.VI[1].US[0]=((v.VI[REG_CLIP_FLAG].UL&0xffffff)|(code&0xffffff))==0xffffff;
    else if constexpr(K==Kind::FSSET){
        const u16 imm=((code>>10)&0x800)|(code&0x7ff);
        v.statusflag=(imm&0xfc0)|(v.statusflag&0x3f);
    } else if(it){
        if constexpr(K==Kind::FCGET) v.VI[it].US[0]=v.VI[REG_CLIP_FLAG].UL&0xfff;
        else if constexpr(K==Kind::FMAND) v.VI[it].US[0]=v.VI[is].US[0]&(v.VI[REG_MAC_FLAG].UL&0xffff);
        else if constexpr(K==Kind::FMEQ) v.VI[it].US[0]=(v.VI[REG_MAC_FLAG].UL&0xffff)==v.VI[is].US[0];
        else if constexpr(K==Kind::FMOR) v.VI[it].US[0]=(v.VI[REG_MAC_FLAG].UL&0xffff)|v.VI[is].US[0];
        else {
            const u16 imm=((code>>10)&0x800)|(code&0x7ff);
            const u16 flags=v.VI[REG_STATUS_FLAG].US[0]&0xfff;
            if constexpr(K==Kind::FSAND) v.VI[it].US[0]=flags&imm;
            else if constexpr(K==Kind::FSEQ) v.VI[it].US[0]=flags==imm;
            else if constexpr(K==Kind::FSOR) v.VI[it].US[0]=flags|imm;
        }
    }
}
