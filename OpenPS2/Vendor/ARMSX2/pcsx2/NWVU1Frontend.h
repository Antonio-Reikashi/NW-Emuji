// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#ifndef NW_NOJIT_VU1_KICK_STEP_DIRECT
#define NW_NOJIT_VU1_KICK_STEP_DIRECT 0
#endif
#ifndef NW_NOJIT_VU1_QUIET_ENTRY
#define NW_NOJIT_VU1_QUIET_ENTRY 0
#endif
#ifndef NW_NOJIT_VU1_BUILD_INPLACE
#define NW_NOJIT_VU1_BUILD_INPLACE 0
#endif
#if NW_NOJIT_VU1_QUIET_ENTRY
namespace NWVU1Frontend {
struct QuietIDs {
    std::array<u32,256> ids{};
    u64 epoch=0;
    template<class Pool>
    bool Get(const VURegs& v,Pool& pool,NWVU1CachedPipeline::Signature& signature,typename Pool::ID& id) {
        if(v.fmaccount||v.ialucount||v.fdiv.enable||v.efu.enable||v.xgkickenable||
           v.branch||v.ebit||v.takedelaybranch||v.VIBackupCycles||
           v.fmacreadpos>3||v.fmacwritepos>3||v.ialureadpos>3||v.ialuwritepos>3||pool.active)
            return false;
        const unsigned index=v.fmacreadpos|(v.fmacwritepos<<2)|(v.ialureadpos<<4)|(v.ialuwritepos<<6);
        if(epoch!=pool.epoch){ids.fill(Pool::Missing);epoch=pool.epoch;}
        id=ids[index];
        if(id==Pool::Missing){
            signature={};
            signature.words[0]=v.fmacreadpos|(v.fmacwritepos<<2)|(v.ialureadpos<<7)|(v.ialuwritepos<<9);
            id=pool.intern(signature);
            if(id==Pool::Missing)return false;
            ids[index]=id;
        } else signature=pool.values[id];
        return true;
    }
};
}
#endif
