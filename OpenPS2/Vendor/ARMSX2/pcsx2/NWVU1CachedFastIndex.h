// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>
namespace NWVU1CachedFastIndex {
template<class Entry,unsigned Slots=4096>
class Table {
    static_assert(Slots>0&&(Slots&(Slots-1))==0);
    struct Record {Entry* entry{};std::uint64_t epoch{};std::uint32_t pc{};std::uint32_t id{};};
    std::array<Record,Slots> records{};
public:
    static constexpr unsigned Capacity=Slots;
    static constexpr unsigned Index(std::uint32_t pc,std::uint32_t id){
        return ((pc>>3)^(std::uint32_t(id)*0x9e3779b1u))&(Slots-1u);
    }
    template<class Pool,class Validate>
    [[gnu::always_inline]] Entry* Find(std::uint32_t pc,std::uint32_t id,
        const Pool& pool,Validate&& validate){
        if(id==Pool::Missing||id>=pool.count)return nullptr;
        const auto& r=records[Index(pc,id)];Entry* const p=r.entry;
        if(!p||r.pc!=pc||r.id!=id||r.epoch!=pool.epoch||!p->valid||
           p->pc!=pc||p->block.entryID!=id||p->block.poolEpoch!=pool.epoch)
            return nullptr;
        return validate(*p)?p:nullptr;
    }
    template<class Pool>
    [[gnu::always_inline]] bool Publish(Entry& entry,const Pool& pool){
        const auto id=entry.block.entryID;const auto pc=entry.pc;
        if(!entry.valid||id==Pool::Missing||id>=pool.count||
           entry.block.poolEpoch!=pool.epoch)return false;
        records[Index(pc,id)]={&entry,pool.epoch,pc,id};return true;
    }
};
}
