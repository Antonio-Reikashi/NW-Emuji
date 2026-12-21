// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <limits>
#include <optional>
#include <span>
#include <utility>
#include <vector>

#include "common/container/unordered_map.h"
#include "dynarmic/backend/interp/interp.h"
#include "dynarmic/common/fp/fpcr.h"
#include "dynarmic/ir/basic_block.h"
#include "dynarmic/ir/microinstruction.h"
#include "dynarmic/ir/opcodes.h"
#include "dynarmic/ir/value.h"

namespace Dynarmic::Backend::Interp {

struct FusedIndexAddress {
    IR::Value base;
    IR::Value index;
    u32 shift;
    enum class Extension : u8 { None, UXTW, SXTW } extension{Extension::None};
};

struct MemoryGroupMember {
    enum class Role : u8 { Lead, Follow } role;
    u8 slot;
    u16 lead_offset;
    u16 page_limit;
};

class LowerContext {
public:
    LowerContext(const A64::UserConfig& conf, Engine& engine, Off temps_base, std::size_t max_temps)
            : conf{conf}, engine{engine}, temps_base{temps_base}, max_temps{max_temps} {}

    const A64::UserConfig& conf;
    Engine& engine;
    IR::Block* block = nullptr;

    FP::FPCR BlockFPCR() const;

    Off Arg(IR::Inst* inst, std::size_t i);
    Off ValueSlot(const IR::Value& value);
    Off Dst(IR::Inst* inst);
    Off DstIfRead(IR::Inst* inst);
    Off PseudoDst(IR::Inst* inst, IR::Opcode pseudo);
    Off Temp();
    Off Const(u64 lo, u64 hi = 0);

    bool IsElided(IR::Inst* inst) const;
    bool HasNarrowResult(const IR::Inst* inst) const;
    bool IsSkipped(IR::Inst* inst) const;
    std::optional<std::pair<IR::Value, u64>> FusedAddress(IR::Inst* inst) const;
    std::optional<FusedIndexAddress> FusedIndex(IR::Inst* inst) const;
    u32 SignExtendedLoad(const IR::Inst* inst) const;
    bool IsQuadLoad(const IR::Inst* inst) const;
    std::optional<std::pair<IR::Value, u32>> FusedShift(IR::Inst* inst) const;
    std::optional<IR::Value> StoreLow(IR::Inst* inst) const;
    std::size_t ElidedCount() const { return elided_count; }

    Op& Emit(Handler fn);
    std::size_t NumOps() const { return ops.size(); }
    Op& OpAt(std::size_t i) { return ops[i]; }

    Off Discard() const { return temps_base; }

    void Reset(IR::Block& b, Off constants_base, bool allow_aliases, bool fuse_addresses);
    void Continue(IR::Block& b, bool allow_aliases, bool fuse_addresses);
    void BeginInst(IR::Inst* inst);
    void EndInst(IR::Inst* inst);
    bool IsPseudo(IR::Inst* inst) const;
    bool HasLocation(const IR::Inst* inst) const { return slot_of[Index(inst)] != no_slot; }
    void BindSkipped(IR::Inst* inst);

    void SwitchFPCR(FP::FPCR wanted);

    ::Common::unordered_map<const IR::Inst*, MemoryGroupMember> memory_groups;
    bool memory_groups_ready = false;

    std::vector<Op> ops;
    std::vector<OpC> packed;
    std::vector<Slot> constants;
    std::size_t temps_used = 1;

private:
    Off NewTemp();
    void FreeTemp(Off off);
    bool IsTemp(Off off) const;
    void AnalyseAliases();
    void AnalyseCopiesAndAddresses(bool fuse_addresses);
    const IR::Inst* Root(const IR::Inst* inst) const;
    void FreeValue(const IR::Inst* value, std::vector<Off>& freed);

    const Off temps_base;
    const std::size_t max_temps;
    Off constants_base = 0;

    static constexpr Off no_slot = std::numeric_limits<Off>::min();
    static constexpr u32 no_position = ~u32(0);

    static u32 Index(const IR::Inst* inst) { return inst->GetName(); }
    static u32 Position(const IR::Inst* inst) { return inst->GetName() - 1; }
    u32 LastUse(const IR::Inst* inst) const {
        const u32 lu = last_use[Index(inst)];
        return lu == no_position ? Position(inst) : lu;
    }
    void SetElided(const IR::Inst* inst) {
        if (!elided[Index(inst)]) {
            elided[Index(inst)] = 1;
            elided_count++;
        }
    }
    std::span<IR::Inst* const> Users(const IR::Inst* inst) const {
        return {users.data() + users_begin[Index(inst)], users.data() + users_begin[Index(inst) + 1]};
    }

    std::vector<Off> slot_of;
    std::vector<u32> last_use;
    std::vector<Off> alias_of;
    std::vector<u8> elided;
    std::size_t elided_count = 0;
    std::vector<const IR::Inst*> copy_of;
    std::vector<u8> skipped;
    std::vector<std::optional<std::pair<IR::Value, u64>>> fused_address;
    std::vector<std::optional<FusedIndexAddress>> fused_index;
    std::vector<u8> sign_extended_load;
    std::vector<u8> quad_load;
    std::vector<u8> narrow_result;
    std::vector<std::optional<IR::Value>> store_low_of;
    std::vector<std::optional<std::pair<IR::Value, u32>>> fused_shift;
    std::vector<u32> users_begin;
    std::vector<IR::Inst*> users;
    std::vector<u32> users_fill;
    std::vector<Off> freed_scratch;
    struct RegisterAccess {
        Off loc;
        u32 pos;
        bool write;
        IR::Inst* inst;
        u8 first, last;
    };
    std::vector<RegisterAccess> register_accesses;
    ::Common::unordered_map<u64, Off> constant_lo;
    std::vector<Off> free_temps;
    std::vector<Off> temps;
    std::size_t next_temp = 1;
    u32 position = 0;
    static constexpr std::size_t no_record = ~std::size_t(0);
    std::size_t fpcr_run = no_record;
    std::size_t fpcr_run_before = no_record;
    u32 fpcr_run_value = 0;
};

[[noreturn]] void LowerUnimplemented(IR::Inst* inst);

inline Op& LowerUnary(LowerContext& ctx, IR::Inst* inst, Handler fn) {
    const Off a = ctx.Arg(inst, 0);
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(fn);
    op.d = d;
    op.a = a;
    return op;
}

inline Op& LowerBinary(LowerContext& ctx, IR::Inst* inst, Handler fn) {
    const Off a = ctx.Arg(inst, 0);
    const Off b = ctx.Arg(inst, 1);
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(fn);
    op.d = d;
    op.a = a;
    op.b = b;
    return op;
}

inline Op& LowerTernary(LowerContext& ctx, IR::Inst* inst, Handler fn) {
    const Off a = ctx.Arg(inst, 0);
    const Off b = ctx.Arg(inst, 1);
    const Off c = ctx.Arg(inst, 2);
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(fn);
    op.d = d;
    op.a = a;
    op.b = b;
    op.c = c;
    return op;
}

}
