// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "NWVU1VIBackupPlan.h"
#include <memory>

#if NW_NOJIT_VU1_VI_BACKUP_ELIDE
namespace NWVU1CachedVIBackup {
namespace C = NWVU1CachedCommands;
namespace P = NWVU1CachedPipeline;
struct Variant {
    C::Block block;
    std::array<NWVU1CachedPair::Action,P::MaxPairs> actions;
};
inline std::unique_ptr<Variant> Prepare(const P::Plan& plan,const C::Block& block,
    const std::array<NWVU1CachedPair::Action,P::MaxPairs>& actions)
{
#if NW_NOJIT_VU1_RECORDS_KICK
    return {};
#endif
    if(!block.ownedHeaders || !block.ownedControls) return {};
    std::array<NWVU1VIBackupLeaf,P::MaxPairs> leaves{};
    #if NW_NOJIT_VU1_RECORDS_LONG
    if(plan.count>32)return {};
    std::array<bool,32> backup{},boundary{};
#else
    std::array<bool,P::MaxPairs> backup{},boundary{};
#endif
    for(unsigned i=0;i<plan.count;++i) {
        const auto& a=actions[i];
        if(!a.immediate && !a.discardLower) {
            leaves[i]=NWVU1GetVIBackupLeaf(a.lowerLeaf,a.lower);
            backup[i]=leaves[i].withoutBackup && leaves[i].reg;
        }
        const auto pipe=plan.pairs[i].lower.pipe;
        boundary[i]=pipe==VUPIPE_BRANCH || pipe==VUPIPE_FDIV || pipe==VUPIPE_EFU;
    }
    const auto mask=NWVU1VIBackupPlan::Omissions(backup,boundary,plan.count);
    if(!mask) return {};
    auto v=std::make_unique<Variant>();
    v->block=block;v->actions=actions;
    for(unsigned i=0;i<plan.count;++i) {
        if(mask&(std::uint32_t(1)<<i)) v->actions[i].lowerLeaf=leaves[i].withoutBackup;
        v->block.records[i].action=&v->actions[i];
    }
    v->block.viBackupVariant=nullptr;
    return v;
}
}
#endif
