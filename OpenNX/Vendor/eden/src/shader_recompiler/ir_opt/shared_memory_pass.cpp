// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "common/alignment.h"
#include "common/div_ceil.h"

#include "shader_recompiler/frontend/ir/basic_block.h"
#include "shader_recompiler/frontend/ir/program.h"
#include "shader_recompiler/ir_opt/passes.h"

namespace Shader::Optimization {
namespace {

constexpr u64 U32_MAX_VALUE = 0xffffffffULL;

struct Range {
    u64 lo;
    u64 hi;
};

std::optional<Range> Join(std::optional<Range> a, std::optional<Range> b) {
    if (!a || !b) {
        return std::nullopt;
    }
    return Range{std::min(a->lo, b->lo), std::max(a->hi, b->hi)};
}

class RangeFinder {
public:
    explicit RangeFinder(const std::array<u32, 3>& workgroup_size_)
        : workgroup_size{workgroup_size_} {}

    std::optional<Range> Of(const IR::Value& value) {
        if (value.IsImmediate()) {
            switch (value.Type()) {
            case IR::Type::U1:
                return Range{value.U1() ? 1U : 0U, value.U1() ? 1U : 0U};
            case IR::Type::U32:
                return Range{value.U32(), value.U32()};
            default:
                return std::nullopt;
            }
        }
        const IR::Inst* const inst{value.InstRecursive()};
        if (const auto it{known.find(inst)}; it != known.end()) {
            return it->second;
        }
        if (!visiting.insert(inst).second) {
            return std::nullopt;
        }
        const std::optional<Range> range{Compute(*inst)};
        visiting.erase(inst);
        known.emplace(inst, range);
        return range;
    }

private:
    std::optional<Range> Compute(const IR::Inst& inst) {
        const auto arg{[&](size_t index) { return Of(inst.Arg(index)); }};
        const auto fits{[](u64 value) { return value <= U32_MAX_VALUE; }};
        switch (inst.GetOpcode()) {
        case IR::Opcode::Identity:
        case IR::Opcode::BitCastU32F32:
        case IR::Opcode::BitCastF32U32:
            return arg(0);
        case IR::Opcode::IAdd32: {
            const auto a{arg(0)};
            const auto b{arg(1)};
            if (!a || !b || !fits(a->hi + b->hi)) {
                return std::nullopt;
            }
            return Range{a->lo + b->lo, a->hi + b->hi};
        }
        case IR::Opcode::IMul32: {
            const auto a{arg(0)};
            const auto b{arg(1)};
            if (!a || !b || (a->hi != 0 && b->hi > U32_MAX_VALUE / a->hi)) {
                return std::nullopt;
            }
            return Range{a->lo * b->lo, a->hi * b->hi};
        }
        case IR::Opcode::ShiftLeftLogical32: {
            const auto a{arg(0)};
            const auto b{arg(1)};
            if (!a || !b || b->hi > 31 || !fits(a->hi << b->hi)) {
                return std::nullopt;
            }
            return Range{a->lo << b->lo, a->hi << b->hi};
        }
        case IR::Opcode::ShiftRightLogical32: {
            const auto a{arg(0)};
            const auto b{arg(1)};
            if (!a || !b || b->hi > 31) {
                return std::nullopt;
            }
            return Range{a->lo >> b->hi, a->hi >> b->lo};
        }
        case IR::Opcode::ShiftRightArithmetic32: {
            const auto a{arg(0)};
            const auto b{arg(1)};
            if (!a || !b || b->hi > 31 || a->hi > 0x7fffffffULL) {
                return std::nullopt;
            }
            return Range{a->lo >> b->hi, a->hi >> b->lo};
        }
        case IR::Opcode::BitwiseAnd32: {
            const auto a{arg(0)};
            const auto b{arg(1)};
            if (!a && !b) {
                return std::nullopt;
            }
            u64 hi{U32_MAX_VALUE};
            if (a) {
                hi = std::min(hi, a->hi);
            }
            if (b) {
                hi = std::min(hi, b->hi);
            }
            return Range{0, hi};
        }
        case IR::Opcode::BitwiseOr32:
        case IR::Opcode::BitwiseXor32: {
            const auto a{arg(0)};
            const auto b{arg(1)};
            if (!a || !b) {
                return std::nullopt;
            }
            u64 ceiling{1};
            while (ceiling <= std::max(a->hi, b->hi)) {
                ceiling <<= 1;
            }
            return Range{0, ceiling - 1};
        }
        case IR::Opcode::BitFieldUExtract: {
            const auto offset{arg(1)};
            const auto count{arg(2)};
            if (!count || count->hi > 32) {
                return std::nullopt;
            }
            u64 hi{(1ULL << count->hi) - 1};
            if (offset && offset->hi == 0) {
                if (const auto base{arg(0)}) {
                    hi = std::min(hi, base->hi);
                }
            }
            return Range{0, hi};
        }
        case IR::Opcode::UMin32: {
            const auto a{arg(0)};
            const auto b{arg(1)};
            if (!a && !b) {
                return std::nullopt;
            }
            u64 hi{U32_MAX_VALUE};
            if (a) {
                hi = std::min(hi, a->hi);
            }
            if (b) {
                hi = std::min(hi, b->hi);
            }
            return Range{0, hi};
        }
        case IR::Opcode::SelectU32:
            return Join(arg(1), arg(2));
        case IR::Opcode::Phi: {
            std::optional<Range> range{arg(0)};
            for (size_t index = 1; index < inst.NumArgs(); ++index) {
                range = Join(range, arg(index));
            }
            return range;
        }
        case IR::Opcode::CompositeExtractU32x3: {
            const IR::Value vector{inst.Arg(0)};
            if (vector.IsImmediate() || !inst.Arg(1).IsImmediate() ||
                vector.InstRecursive()->GetOpcode() != IR::Opcode::LocalInvocationId) {
                return std::nullopt;
            }
            const u32 component{inst.Arg(1).U32()};
            if (component >= 3 || workgroup_size[component] == 0) {
                return std::nullopt;
            }
            return Range{0, workgroup_size[component] - 1U};
        }
        case IR::Opcode::LaneId:
            return Range{0, 31};
        default:
            return std::nullopt;
        }
    }

    std::array<u32, 3> workgroup_size;
    std::unordered_map<const IR::Inst*, std::optional<Range>> known;
    std::unordered_set<const IR::Inst*> visiting;
};

u32 AccessBytes(IR::Opcode opcode) {
    switch (opcode) {
    case IR::Opcode::LoadSharedU8:
    case IR::Opcode::LoadSharedS8:
    case IR::Opcode::WriteSharedU8:
        return 1;
    case IR::Opcode::LoadSharedU16:
    case IR::Opcode::LoadSharedS16:
    case IR::Opcode::WriteSharedU16:
        return 2;
    case IR::Opcode::LoadSharedU32:
    case IR::Opcode::WriteSharedU32:
    case IR::Opcode::SharedAtomicIAdd32:
    case IR::Opcode::SharedAtomicSMin32:
    case IR::Opcode::SharedAtomicUMin32:
    case IR::Opcode::SharedAtomicSMax32:
    case IR::Opcode::SharedAtomicUMax32:
    case IR::Opcode::SharedAtomicInc32:
    case IR::Opcode::SharedAtomicDec32:
    case IR::Opcode::SharedAtomicAnd32:
    case IR::Opcode::SharedAtomicOr32:
    case IR::Opcode::SharedAtomicXor32:
    case IR::Opcode::SharedAtomicExchange32:
        return 4;
    case IR::Opcode::LoadSharedU64:
    case IR::Opcode::WriteSharedU64:
    case IR::Opcode::SharedAtomicExchange64:
    case IR::Opcode::SharedAtomicExchange32x2:
        return 8;
    case IR::Opcode::LoadSharedU128:
    case IR::Opcode::WriteSharedU128:
        return 16;
    default:
        return 0;
    }
}

}

std::optional<u32> SharedMemoryExtent(const IR::Program& program,
                                      const std::array<u32, 3>& workgroup_size) {
    RangeFinder ranges{workgroup_size};
    u64 extent{};
    for (const IR::Block* const block : program.blocks) {
        for (const IR::Inst& inst : block->Instructions()) {
            const u32 bytes{AccessBytes(inst.GetOpcode())};
            if (bytes == 0) {
                continue;
            }
            const std::optional<Range> offset{ranges.Of(inst.Arg(0))};
            if (!offset) {
                return std::nullopt;
            }
            extent = std::max(extent, offset->hi + bytes);
        }
    }
    if (extent > U32_MAX_VALUE) {
        return std::nullopt;
    }
    return static_cast<u32>(extent);
}

namespace {

struct SlotOffset {
    const IR::Inst* base;
    u32 constant;
    bool loop_back;
};

class SlotFinder {
public:
    std::optional<SlotOffset> Of(const IR::Value& value) {
        if (value.IsImmediate()) {
            return std::nullopt;
        }
        const IR::Inst* const inst{value.InstRecursive()};
        if (visiting.contains(inst)) {
            if (inst->GetOpcode() == IR::Opcode::Phi) {
                return SlotOffset{nullptr, 0, true};
            }
            return std::nullopt;
        }
        visiting.insert(inst);
        const std::optional<SlotOffset> result{Compute(*inst)};
        visiting.erase(inst);
        return result;
    }

private:
    std::optional<SlotOffset> Compute(const IR::Inst& inst) {
        switch (inst.GetOpcode()) {
        case IR::Opcode::Identity:
            return Of(inst.Arg(0));
        case IR::Opcode::IAdd32: {
            const IR::Value lhs{inst.Arg(0)};
            const IR::Value rhs{inst.Arg(1)};
            if (!lhs.IsImmediate() && !rhs.IsImmediate()) {
                return SlotOffset{&inst, 0, false};
            }
            const IR::Value& term{lhs.IsImmediate() ? rhs : lhs};
            const u32 constant{lhs.IsImmediate() ? lhs.U32() : rhs.U32()};
            std::optional<SlotOffset> offset{Of(term)};
            if (!offset || offset->loop_back) {
                return std::nullopt;
            }
            offset->constant += constant;
            return offset;
        }
        case IR::Opcode::Phi: {
            std::optional<SlotOffset> merged;
            for (size_t index = 0; index < inst.NumArgs(); ++index) {
                const std::optional<SlotOffset> offset{Of(inst.Arg(index))};
                if (!offset) {
                    return std::nullopt;
                }
                if (offset->loop_back) {
                    continue;
                }
                if (merged && (merged->base != offset->base || merged->constant != offset->constant)) {
                    return std::nullopt;
                }
                merged = offset;
            }
            return merged;
        }
        default:
            return SlotOffset{&inst, 0, false};
        }
    }

    std::unordered_set<const IR::Inst*> visiting;
};

const IR::Inst* Defining(const IR::Value& value) {
    if (value.IsImmediate()) {
        return nullptr;
    }
    const IR::Inst* inst{value.InstRecursive()};
    while (inst->GetOpcode() == IR::Opcode::Identity && !inst->Arg(0).IsImmediate()) {
        inst = inst->Arg(0).InstRecursive();
    }
    return inst;
}

std::optional<u32> Immediate(const IR::Value& value) {
    if (value.IsImmediate()) {
        return value.Type() == IR::Type::U32 ? std::optional<u32>{value.U32()} : std::nullopt;
    }
    const IR::Inst* const inst{Defining(value)};
    if (inst->GetOpcode() == IR::Opcode::Identity && inst->Arg(0).IsImmediate() &&
        inst->Arg(0).Type() == IR::Type::U32) {
        return inst->Arg(0).U32();
    }
    return std::nullopt;
}

std::optional<u32> InvocationComponent(const IR::Value& value) {
    const IR::Inst* const inst{Defining(value)};
    if (inst != nullptr && inst->GetOpcode() == IR::Opcode::BitFieldUExtract &&
        Immediate(inst->Arg(1)) == 0U && Immediate(inst->Arg(2)).value_or(0) >= 16) {
        return InvocationComponent(inst->Arg(0));
    }
    if (inst == nullptr || inst->GetOpcode() != IR::Opcode::CompositeExtractU32x3 ||
        !inst->Arg(1).IsImmediate()) {
        return std::nullopt;
    }
    const IR::Inst* const vector{Defining(inst->Arg(0))};
    if (vector == nullptr || vector->GetOpcode() != IR::Opcode::LocalInvocationId) {
        return std::nullopt;
    }
    return inst->Arg(1).U32();
}

std::optional<u64> ScaledRow(const IR::Value& value) {
    const IR::Inst* const inst{Defining(value)};
    if (inst == nullptr) {
        return std::nullopt;
    }
    if (inst->GetOpcode() == IR::Opcode::IMul32 || inst->GetOpcode() == IR::Opcode::ShiftLeftLogical32) {
        for (size_t side = 0; side < 2; ++side) {
            const std::optional<u32> amount{Immediate(inst->Arg(1 - side))};
            if (!amount || InvocationComponent(inst->Arg(side)) != 1U) {
                continue;
            }
            if (inst->GetOpcode() == IR::Opcode::IMul32) {
                return *amount;
            }
            if (side == 0 && *amount < 32) {
                return 1ULL << *amount;
            }
        }
    }
    return std::nullopt;
}

bool IsInvocationUnique(const IR::Value& value, const std::array<u32, 3>& workgroup_size,
                        RangeFinder& ranges) {
    const IR::Inst* const inst{Defining(value)};
    if (inst == nullptr) {
        return false;
    }
    switch (inst->GetOpcode()) {
    case IR::Opcode::BitFieldUExtract: {
        const std::optional<u32> offset{Immediate(inst->Arg(1))};
        const std::optional<u32> count{Immediate(inst->Arg(2))};
        if (offset != 0U || !count || *count == 0 || *count > 32) {
            return false;
        }
        const std::optional<Range> range{ranges.Of(inst->Arg(0))};
        return range && range->hi < (1ULL << *count) &&
               IsInvocationUnique(inst->Arg(0), workgroup_size, ranges);
    }
    case IR::Opcode::IAdd32: {
        if (workgroup_size[2] != 1) {
            return false;
        }
        for (size_t side = 0; side < 2; ++side) {
            const std::optional<u64> row{ScaledRow(inst->Arg(1 - side))};
            if (InvocationComponent(inst->Arg(side)) == 0U && row && *row >= workgroup_size[0]) {
                return true;
            }
        }
        return false;
    }
    case IR::Opcode::CompositeExtractU32x3:
        return InvocationComponent(value) == 0U && workgroup_size[1] == 1 && workgroup_size[2] == 1;
    default:
        return false;
    }
}

}

bool MoveInvocationSlotsToLocalMemory(IR::Program& program,
                                      const std::array<u32, 3>& workgroup_size) {
    SlotFinder slots;
    std::vector<std::pair<IR::Inst*, u32>> accesses;
    const IR::Inst* base{};
    for (IR::Block* const block : program.blocks) {
        for (IR::Inst& inst : block->Instructions()) {
            const IR::Opcode opcode{inst.GetOpcode()};
            if (AccessBytes(opcode) == 0) {
                continue;
            }
            if (opcode != IR::Opcode::LoadSharedU32 && opcode != IR::Opcode::WriteSharedU32) {
                return false;
            }
            const std::optional<SlotOffset> offset{slots.Of(inst.Arg(0))};
            if (!offset || offset->loop_back || (base != nullptr && offset->base != base)) {
                return false;
            }
            base = offset->base;
            accesses.emplace_back(&inst, offset->constant);
        }
    }
    if (base == nullptr) {
        return false;
    }
    std::optional<u64> stride;
    IR::Value index;
    if (base->GetOpcode() == IR::Opcode::IMul32 || base->GetOpcode() == IR::Opcode::ShiftLeftLogical32) {
        for (size_t side = 0; side < 2 && !stride; ++side) {
            const std::optional<u32> amount{Immediate(base->Arg(1 - side))};
            if (!amount) {
                continue;
            }
            if (base->GetOpcode() == IR::Opcode::IMul32) {
                stride = *amount;
            } else if (side == 0 && *amount < 32) {
                stride = 1ULL << *amount;
            }
            index = base->Arg(side);
        }
    }
    if (!stride || *stride == 0) {
        return false;
    }
    RangeFinder ranges{workgroup_size};
    if (!IsInvocationUnique(index, workgroup_size, ranges)) {
        return false;
    }
    for (const auto& [inst, constant] : accesses) {
        if (constant % 4 != 0 || constant + 4 > *stride) {
            return false;
        }
    }
    const u32 first_word{Common::DivCeil(program.local_memory_size, 4U)};
    for (const auto& [inst, constant] : accesses) {
        const IR::Value word{first_word + constant / 4};
        if (inst->GetOpcode() == IR::Opcode::LoadSharedU32) {
            inst->ReplaceOpcode(IR::Opcode::LoadLocal);
            inst->SetArg(0, word);
        } else {
            const IR::Value value{inst->Arg(1)};
            inst->ReplaceOpcode(IR::Opcode::WriteLocal);
            inst->SetArg(0, word);
            inst->SetArg(1, value);
        }
    }
    program.local_memory_size = (first_word * 4) + static_cast<u32>(Common::AlignUp(*stride, 4));
    program.shared_memory_size = 0;
    program.info.uses_local_memory = true;
    return true;
}

}
