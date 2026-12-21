// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dynarmic/backend/interp/engine.h"
#include "dynarmic/backend/interp/h_register.h"
#include "dynarmic/backend/interp/copy_loop.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <string_view>

#include "common/assert.h"
#include "dynarmic/backend/a64_runner.h"
#include "dynarmic/common/atomic.h"
#include "dynarmic/frontend/A32/a32_location_descriptor.h"
#include "dynarmic/frontend/A32/a32_types.h"
#include "dynarmic/frontend/A32/translate/a32_translate.h"
#include "dynarmic/frontend/A64/a64_location_descriptor.h"
#include "dynarmic/frontend/A64/a64_types.h"
#include "dynarmic/frontend/A64/translate/a64_translate.h"
#include "dynarmic/interface/A32/config.h"
#include "dynarmic/interface/A64/config.h"
#include "dynarmic/ir/acc_type.h"
#include "dynarmic/ir/opt_passes.h"
#include "dynarmic/ir/terminal.h"

namespace Dynarmic::Backend::Interp {

static constexpr std::array<u16, 16> MakeConditionTable() {
    std::array<u16, 16> table{};
    for (u32 cond = 0; cond < 16; cond++) {
        u16 bits = 0;
        for (u32 nzcv = 0; nzcv < 16; nzcv++) {
            const bool n = nzcv & 8, z = nzcv & 4, c = nzcv & 2, v = nzcv & 1;
            bool result = false;
            switch (cond >> 1) {
            case 0: result = z; break;
            case 1: result = c; break;
            case 2: result = n; break;
            case 3: result = v; break;
            case 4: result = c && !z; break;
            case 5: result = n == v; break;
            case 6: result = !z && n == v; break;
            case 7: result = true; break;
            }
            if ((cond & 1) && cond != 15) {
                result = !result;
            }
            if (result) {
                bits |= u16(1 << nzcv);
            }
        }
        table[cond] = bits;
    }
    return table;
}
static constexpr auto condition_table_values = MakeConditionTable();
const u16 condition_table[16] = {
    condition_table_values[0], condition_table_values[1], condition_table_values[2], condition_table_values[3],
    condition_table_values[4], condition_table_values[5], condition_table_values[6], condition_table_values[7],
    condition_table_values[8], condition_table_values[9], condition_table_values[10], condition_table_values[11],
    condition_table_values[12], condition_table_values[13], condition_table_values[14], condition_table_values[15],
};

bool ConditionPassed(u32 nzcv, IR::Cond cond) {
    return CondPassed(nzcv, static_cast<u32>(cond));
}

IR::LocationDescriptor State::GetLocationDescriptor() const {
    if (a32) {
        return IR::LocationDescriptor{pc};
    }
    const u64 fpcr_u64 = static_cast<u64>(fpcr & A64::LocationDescriptor::fpcr_mask) << A64::LocationDescriptor::fpcr_shift;
    const u64 pc_u64 = pc & A64::LocationDescriptor::pc_mask;
    return IR::LocationDescriptor{pc_u64 | fpcr_u64};
}

void State::SetFpcr(u32 value) {
    fpcr = value;
    fpcr_location = static_cast<u64>(value & A64::LocationDescriptor::fpcr_mask) << A64::LocationDescriptor::fpcr_shift;
}

namespace {

std::optional<Off> RegisterLocation(const IR::Inst& inst, bool& is_write) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::A64GetW:
    case IR::Opcode::A64GetX:
        is_write = false;
        return RegOffset(static_cast<std::size_t>(inst.GetArg(0).GetA64RegRef()));
    case IR::Opcode::A64SetW:
    case IR::Opcode::A64SetX:
        is_write = true;
        return RegOffset(static_cast<std::size_t>(inst.GetArg(0).GetA64RegRef()));
    case IR::Opcode::A64GetSP:
        is_write = false;
        return SPOffset();
    case IR::Opcode::A64SetSP:
        is_write = true;
        return SPOffset();
    case IR::Opcode::A64GetS:
    case IR::Opcode::A64GetD:
    case IR::Opcode::A64GetQ:
        is_write = false;
        return VecOffset(static_cast<std::size_t>(inst.GetArg(0).GetA64VecRef()));
    case IR::Opcode::A64SetS:
    case IR::Opcode::A64SetD:
    case IR::Opcode::A64SetQ:
        is_write = true;
        return VecOffset(static_cast<std::size_t>(inst.GetArg(0).GetA64VecRef()));
    default:
        return std::nullopt;
    }
}

std::optional<Off> OverlappedQuadword(const IR::Inst& inst, bool& is_write) {
    switch (inst.GetOpcode()) {
    case IR::Opcode::A32GetExtendedRegister32:
    case IR::Opcode::A32GetExtendedRegister64:
    case IR::Opcode::A32GetVector:
        is_write = false;
        break;
    case IR::Opcode::A32SetExtendedRegister32:
    case IR::Opcode::A32SetExtendedRegister64:
    case IR::Opcode::A32SetVector:
        is_write = true;
        break;
    default:
        return std::nullopt;
    }
    const A32::ExtReg reg = inst.GetArg(0).GetA32ExtRegRef();
    const auto index = [reg](A32::ExtReg first) { return static_cast<std::size_t>(reg) - static_cast<std::size_t>(first); };
    if (A32::IsSingleExtReg(reg)) {
        return VecOffset(index(A32::ExtReg::S0) / 4);
    }
    if (A32::IsDoubleExtReg(reg)) {
        return VecOffset(index(A32::ExtReg::D0) / 2);
    }
    return VecOffset(index(A32::ExtReg::Q0));
}

std::pair<u8, u8> AccessedBytes(const IR::Inst& inst) {
    const A32::ExtReg reg = inst.GetArg(0).GetA32ExtRegRef();
    if (A32::IsSingleExtReg(reg)) {
        const u8 first = static_cast<u8>((static_cast<std::size_t>(reg) - static_cast<std::size_t>(A32::ExtReg::S0)) % 4 * 4);
        return {first, static_cast<u8>(first + 4)};
    }
    if (A32::IsDoubleExtReg(reg)) {
        const u8 first = static_cast<u8>((static_cast<std::size_t>(reg) - static_cast<std::size_t>(A32::ExtReg::D0)) % 2 * 8);
        return {first, static_cast<u8>(first + 8)};
    }
    return {0, 16};
}

bool IsRegisterRead(IR::Opcode op) {
    switch (op) {
    case IR::Opcode::A64GetW:
    case IR::Opcode::A64GetX:
    case IR::Opcode::A64GetSP:
    case IR::Opcode::A64GetS:
    case IR::Opcode::A64GetD:
    case IR::Opcode::A64GetQ:
        return true;
    default:
        return false;
    }
}

bool ReadsLow32Only(IR::Opcode op) {
    switch (op) {
    case IR::Opcode::FPAbs32:
    case IR::Opcode::FPAdd32:
    case IR::Opcode::FPCompare32:
    case IR::Opcode::FPDiv32:
    case IR::Opcode::FPMax32:
    case IR::Opcode::FPMaxNumeric32:
    case IR::Opcode::FPMin32:
    case IR::Opcode::FPMinNumeric32:
    case IR::Opcode::FPMul32:
    case IR::Opcode::FPMulAdd32:
    case IR::Opcode::FPMulSub32:
    case IR::Opcode::FPMulX32:
    case IR::Opcode::FPNeg32:
    case IR::Opcode::FPRecipEstimate32:
    case IR::Opcode::FPRecipExponent32:
    case IR::Opcode::FPRecipStepFused32:
    case IR::Opcode::FPRoundInt32:
    case IR::Opcode::FPRSqrtEstimate32:
    case IR::Opcode::FPRSqrtStepFused32:
    case IR::Opcode::FPSqrt32:
    case IR::Opcode::FPSub32:
    case IR::Opcode::FPSingleToDouble:
    case IR::Opcode::FPSingleToHalf:
    case IR::Opcode::FPSingleToFixedS16:
    case IR::Opcode::FPSingleToFixedS32:
    case IR::Opcode::FPSingleToFixedS64:
    case IR::Opcode::FPSingleToFixedU16:
    case IR::Opcode::FPSingleToFixedU32:
    case IR::Opcode::FPSingleToFixedU64:
        return true;
    default:
        return false;
    }
}

bool ReadsSingleInPlace(const IR::Inst* user, const IR::Inst* value) {
    switch (user->GetOpcode()) {
    case IR::Opcode::A64SetW:
    case IR::Opcode::A32SetExtendedRegister32:
        return true;
    case IR::Opcode::A32WriteMemory32:
        return user->GetArg(1).IsImmediate() || user->GetArg(1).GetInstRecursive() != value;
    default:
        return ReadsLow32Only(user->GetOpcode());
    }
}

bool TruncatesWordOperands(IR::Opcode op) {
    switch (op) {
    case IR::Opcode::ConditionalSelect32:
    case IR::Opcode::Add32:
    case IR::Opcode::Sub32:
    case IR::Opcode::Mul32:
    case IR::Opcode::UnsignedDiv32:
    case IR::Opcode::SignedDiv32:
    case IR::Opcode::And32:
    case IR::Opcode::AndNot32:
    case IR::Opcode::Eor32:
    case IR::Opcode::Or32:
    case IR::Opcode::Not32:
    case IR::Opcode::LogicalShiftLeft32:
    case IR::Opcode::LogicalShiftRight32:
    case IR::Opcode::ArithmeticShiftRight32:
    case IR::Opcode::BitRotateRight32:
    case IR::Opcode::RotateRightExtended:
    case IR::Opcode::LogicalShiftLeftMasked32:
    case IR::Opcode::LogicalShiftRightMasked32:
    case IR::Opcode::ArithmeticShiftRightMasked32:
    case IR::Opcode::RotateRightMasked32:
    case IR::Opcode::CountLeadingZeros32:
    case IR::Opcode::ByteReverseWord:
    case IR::Opcode::ExtractRegister32:
    case IR::Opcode::ReplicateBit32:
    case IR::Opcode::MaxSigned32:
    case IR::Opcode::MaxUnsigned32:
    case IR::Opcode::MinSigned32:
    case IR::Opcode::MinUnsigned32:
    case IR::Opcode::IsZero32:
    case IR::Opcode::MostSignificantBit:
    case IR::Opcode::LeastSignificantHalf:
    case IR::Opcode::LeastSignificantByte:
    case IR::Opcode::SignExtendWordToLong:
    case IR::Opcode::Pack2x32To1x64:
    case IR::Opcode::A64SetW:
    case IR::Opcode::A32SetExtendedRegister32:
    case IR::Opcode::A64WriteMemory32:
    case IR::Opcode::A64ExclusiveWriteMemory32:
    case IR::Opcode::CRC32Castagnoli8:
    case IR::Opcode::CRC32Castagnoli16:
    case IR::Opcode::CRC32Castagnoli32:
    case IR::Opcode::CRC32ISO8:
    case IR::Opcode::CRC32ISO16:
    case IR::Opcode::CRC32ISO32:
    case IR::Opcode::FPFixedU32ToSingle:
    case IR::Opcode::FPFixedS32ToSingle:
    case IR::Opcode::FPFixedU32ToDouble:
    case IR::Opcode::FPFixedS32ToDouble:
        return true;
    default:
        return false;
    }
}

bool ReadsLow16Only(IR::Opcode op) {
    switch (op) {
    case IR::Opcode::SignExtendHalfToWord:
    case IR::Opcode::SignExtendHalfToLong:
    case IR::Opcode::A64WriteMemory16:
    case IR::Opcode::A32WriteMemory16:
        return true;
    default:
        return false;
    }
}

bool ReadsLow8Only(IR::Opcode op) {
    switch (op) {
    case IR::Opcode::SignExtendByteToWord:
    case IR::Opcode::SignExtendByteToLong:
    case IR::Opcode::A64WriteMemory8:
    case IR::Opcode::A32WriteMemory8:
        return true;
    default:
        return false;
    }
}

bool WritesZeroExtendedQuad(IR::Opcode op) {
    switch (op) {
    case IR::Opcode::FPAbs32:
    case IR::Opcode::FPAbs64:
    case IR::Opcode::FPAdd32:
    case IR::Opcode::FPAdd64:
    case IR::Opcode::FPDiv32:
    case IR::Opcode::FPDiv64:
    case IR::Opcode::FPMax32:
    case IR::Opcode::FPMax64:
    case IR::Opcode::FPMaxNumeric32:
    case IR::Opcode::FPMaxNumeric64:
    case IR::Opcode::FPMin32:
    case IR::Opcode::FPMin64:
    case IR::Opcode::FPMinNumeric32:
    case IR::Opcode::FPMinNumeric64:
    case IR::Opcode::FPMul32:
    case IR::Opcode::FPMul64:
    case IR::Opcode::FPMulAdd32:
    case IR::Opcode::FPMulAdd64:
    case IR::Opcode::FPMulSub32:
    case IR::Opcode::FPMulSub64:
    case IR::Opcode::FPMulX32:
    case IR::Opcode::FPMulX64:
    case IR::Opcode::FPNeg32:
    case IR::Opcode::FPNeg64:
    case IR::Opcode::FPRecipEstimate32:
    case IR::Opcode::FPRecipEstimate64:
    case IR::Opcode::FPRecipExponent32:
    case IR::Opcode::FPRecipExponent64:
    case IR::Opcode::FPRecipStepFused32:
    case IR::Opcode::FPRecipStepFused64:
    case IR::Opcode::FPRoundInt32:
    case IR::Opcode::FPRoundInt64:
    case IR::Opcode::FPRSqrtEstimate32:
    case IR::Opcode::FPRSqrtEstimate64:
    case IR::Opcode::FPRSqrtStepFused32:
    case IR::Opcode::FPRSqrtStepFused64:
    case IR::Opcode::FPSqrt32:
    case IR::Opcode::FPSqrt64:
    case IR::Opcode::FPSub32:
    case IR::Opcode::FPSub64:
    case IR::Opcode::FPSingleToDouble:
    case IR::Opcode::FPDoubleToSingle:
    case IR::Opcode::FPFixedS16ToSingle:
    case IR::Opcode::FPFixedS16ToDouble:
    case IR::Opcode::FPFixedU16ToSingle:
    case IR::Opcode::FPFixedU16ToDouble:
    case IR::Opcode::FPFixedS32ToSingle:
    case IR::Opcode::FPFixedS32ToDouble:
    case IR::Opcode::FPFixedU32ToSingle:
    case IR::Opcode::FPFixedU32ToDouble:
    case IR::Opcode::FPFixedS64ToSingle:
    case IR::Opcode::FPFixedS64ToDouble:
    case IR::Opcode::FPFixedU64ToSingle:
    case IR::Opcode::FPFixedU64ToDouble:
        return true;
    default:
        return false;
    }
}

bool WritesScalarOnly(IR::Opcode op) {
    const std::string_view name = IR::GetNameOf(op);
    return !name.starts_with("Vector") && !name.starts_with("FPVector") && op != IR::Opcode::Identity
        && !WritesZeroExtendedQuad(op);
}

}

void LowerContext::Reset(IR::Block& b, Off constants_base_, bool allow_aliases, bool fuse_addresses) {
    constants_base = constants_base_;
    ops.clear();
    constants.clear();
    constant_lo.clear();
    Continue(b, allow_aliases, fuse_addresses);
}

void LowerContext::Continue(IR::Block& b, bool allow_aliases, bool fuse_addresses) {
    block = &b;
    temps_used = 1;
    free_temps.clear();
    temps.clear();
    next_temp = 1;
    position = 0;

    std::size_t count = 0;
    for (auto& inst : b.instructions) {
        inst.SetName(static_cast<unsigned>(++count));
    }
    const std::size_t n = count + 1;
    slot_of.assign(n, no_slot);
    last_use.assign(n, no_position);
    alias_of.assign(n, no_slot);
    elided.assign(n, 0);
    elided_count = 0;
    copy_of.assign(n, nullptr);
    skipped.assign(n, 0);
    fused_address.assign(n, std::nullopt);
    store_low_of.assign(n, std::nullopt);
    fused_shift.assign(n, std::nullopt);
    fused_index.assign(n, std::nullopt);
    sign_extended_load.assign(n, 0);
    quad_load.assign(n, 0);
    narrow_result.assign(n, 0);
    memory_groups.clear();
    memory_groups_ready = false;
    fpcr_run = no_record;
    users_begin.assign(n + 1, 0);
    users.clear();

    u32 pos = 0;
    for (auto& inst : b.instructions) {
        for (std::size_t i = 0; i < inst.NumArgs(); i++) {
            const IR::Value arg = inst.GetArg(i);
            if (!arg.IsImmediate() && !arg.IsEmpty()) {
                IR::Inst* const producer = arg.GetInst();
                last_use[Index(producer)] = pos;
                users_begin[Index(producer)]++;
                if (producer->GetOpcode() == IR::Opcode::VectorTable) {
                    for (std::size_t j = 0; j < producer->NumArgs(); j++) {
                        const IR::Value part = producer->GetArg(j);
                        if (!part.IsImmediate() && !part.IsEmpty()) {
                            last_use[Index(part.GetInst())] = pos;
                        }
                    }
                }
            }
        }
        pos++;
    }
    for (std::size_t i = 0, total = 0; i <= n; i++) {
        const u32 c = users_begin[i];
        users_begin[i] = static_cast<u32>(total);
        total += c;
    }
    users.resize(users_begin[n]);
    {
        std::vector<u32>& fill = users_fill;
        fill.assign(users_begin.begin(), users_begin.end());
        for (auto& inst : b.instructions) {
            for (std::size_t i = 0; i < inst.NumArgs(); i++) {
                const IR::Value arg = inst.GetArg(i);
                if (!arg.IsImmediate() && !arg.IsEmpty()) {
                    users[fill[Index(arg.GetInst())]++] = &inst;
                }
            }
        }
    }

    AnalyseCopiesAndAddresses(fuse_addresses);
    if (allow_aliases) {
        AnalyseAliases();
    }
}

const IR::Inst* LowerContext::Root(const IR::Inst* inst) const {
    while (const IR::Inst* const next = copy_of[Index(inst)]) {
        inst = next;
    }
    return inst;
}

void LowerContext::AnalyseCopiesAndAddresses(bool fuse_addresses) {
    auto extend = [&](const IR::Inst* root, u32 until) {
        u32& lu = last_use[Index(root)];
        lu = lu == no_position ? until : std::max(lu, until);
    };
    for (auto& inst : block->instructions) {
        switch (inst.GetOpcode()) {
        case IR::Opcode::Identity:
        case IR::Opcode::NZCVFromPackedFlags:
        case IR::Opcode::ZeroExtendByteToWord:
        case IR::Opcode::ZeroExtendHalfToWord:
        case IR::Opcode::ZeroExtendByteToLong:
        case IR::Opcode::ZeroExtendHalfToLong:
        case IR::Opcode::ZeroExtendWordToLong: {
            const IR::Value arg = inst.GetArg(0);
            if (arg.IsImmediate() || arg.IsEmpty()) {
                break;
            }
            const IR::Inst* const root = Root(arg.GetInst());
            copy_of[Index(&inst)] = root;
            extend(root, LastUse(&inst));
            break;
        }
        default:
            break;
        }
    }

    if (fuse_addresses && !engine.A32Config() && HasQuadLoads(conf)) {
        for (auto& inst : block->instructions) {
            if (inst.GetOpcode() != IR::Opcode::ZeroExtendLongToQuad || inst.GetArg(0).IsImmediate() || inst.GetArg(0).IsEmpty()) {
                continue;
            }
            IR::Inst* load = inst.GetArg(0).GetInst();
            if (load->GetOpcode() == IR::Opcode::ZeroExtendWordToLong && load->UseCount() == 1 && !load->GetArg(0).IsImmediate()) {
                load = load->GetArg(0).GetInst();
            }
            if ((load->GetOpcode() != IR::Opcode::A64ReadMemory32 && load->GetOpcode() != IR::Opcode::A64ReadMemory64) || load->UseCount() != 1) {
                continue;
            }
            const IR::AccType acc = load->GetArg(load->NumArgs() - 1).GetAccType();
            if (acc == IR::AccType::ORDERED || acc == IR::AccType::ORDEREDRW || acc == IR::AccType::LIMITEDORDERED) {
                continue;
            }
            copy_of[Index(&inst)] = load;
            extend(load, LastUse(&inst));
            quad_load[Index(load)] = 1;
        }
    }

    for (auto& inst : block->instructions) {
        if (inst.GetOpcode() != IR::Opcode::ZeroExtendLongToQuad || copy_of[Index(&inst)]) {
            continue;
        }
        const IR::Value arg = inst.GetArg(0);
        if (arg.IsImmediate() || arg.IsEmpty()) {
            continue;
        }
        const IR::Inst* const root = Root(arg.GetInst());
        if (!WritesZeroExtendedQuad(root->GetOpcode())) {
            continue;
        }
        copy_of[Index(&inst)] = root;
        extend(root, LastUse(&inst));
    }

    for (auto& inst : block->instructions) {
        const IR::Opcode op = inst.GetOpcode();
        if (op != IR::Opcode::VectorGetElement64 && op != IR::Opcode::VectorGetElement32) {
            continue;
        }
        const IR::Value vec = inst.GetArg(0);
        const IR::Value index = inst.GetArg(1);
        if (vec.IsImmediate() || !index.IsImmediate() || index.GetU8() != 0) {
            continue;
        }
        if (op == IR::Opcode::VectorGetElement32) {
            const auto u = Users(&inst);
            if (u.empty() || !std::all_of(u.begin(), u.end(), [](IR::Inst* x) { return ReadsLow32Only(x->GetOpcode()) || TruncatesWordOperands(x->GetOpcode()); })) {
                continue;
            }
        }
        const IR::Inst* const root = Root(vec.GetInst());
        copy_of[Index(&inst)] = root;
        extend(root, LastUse(&inst));
    }

    for (auto& inst : block->instructions) {
        if ((inst.GetOpcode() != IR::Opcode::VectorZeroUpper && inst.GetOpcode() != IR::Opcode::VectorZeroExtend64)
            || inst.GetArg(0).IsImmediate() || inst.GetArg(0).IsEmpty()) {
            continue;
        }
        const auto u = Users(&inst);
        if (u.empty() || !std::all_of(u.begin(), u.end(), [](IR::Inst* x) { return x->GetOpcode() == IR::Opcode::A64SetD; })) {
            continue;
        }
        const IR::Inst* const root = Root(inst.GetArg(0).GetInst());
        copy_of[Index(&inst)] = root;
        extend(root, LastUse(&inst));
    }

    for (auto& inst : block->instructions) {
        bool (*reads_low)(IR::Opcode);
        switch (inst.GetOpcode()) {
        case IR::Opcode::LeastSignificantWord:
            reads_low = TruncatesWordOperands;
            break;
        case IR::Opcode::LeastSignificantHalf:
            reads_low = ReadsLow16Only;
            break;
        case IR::Opcode::LeastSignificantByte:
            reads_low = ReadsLow8Only;
            break;
        default:
            continue;
        }
        const IR::Value arg = inst.GetArg(0);
        if (arg.IsImmediate() || arg.IsEmpty()) {
            continue;
        }
        const auto u = Users(&inst);
        if (u.empty() || !std::all_of(u.begin(), u.end(), [&](IR::Inst* x) { return reads_low(x->GetOpcode()); })) {
            continue;
        }
        const IR::Inst* const root = Root(arg.GetInst());
        copy_of[Index(&inst)] = root;
        extend(root, LastUse(&inst));
    }

    for (auto& inst : block->instructions) {
        if (inst.GetOpcode() != IR::Opcode::A64SetQ) {
            continue;
        }
        const IR::Value value = inst.GetArg(1);
        if (value.IsImmediate()) {
            continue;
        }
        IR::Inst* const zext = value.GetInst();
        if (zext->GetOpcode() != IR::Opcode::ZeroExtendLongToQuad || zext->UseCount() != 1 || copy_of[Index(zext)]) {
            continue;
        }
        const IR::Value low = zext->GetArg(0);
        if (low.IsImmediate()) {
            continue;
        }
        skipped[Index(zext)] = 1;
        store_low_of[Index(&inst)] = low;
        extend(Root(low.GetInst()), Position(&inst));
    }

    for (auto& inst : block->instructions) {
        const IR::Opcode op = inst.GetOpcode();
        if (inst.HasAssociatedPseudoOperation()) {
            continue;
        }
        const bool is_32 = op == IR::Opcode::Add32 || op == IR::Opcode::Sub32 || op == IR::Opcode::And32 || op == IR::Opcode::Or32
                        || op == IR::Opcode::Eor32 || op == IR::Opcode::AndNot32;
        bool rotate_and = false;
        switch (op) {
        case IR::Opcode::Add64:
        case IR::Opcode::Add32:
        case IR::Opcode::Sub64:
        case IR::Opcode::Sub32: {
            const bool is_add = op == IR::Opcode::Add64 || op == IR::Opcode::Add32;
            if (!inst.GetArg(2).IsImmediate() || inst.GetArg(2).GetU1() == is_add) {
                continue;
            }
            break;
        }
        case IR::Opcode::And64:
        case IR::Opcode::And32:
            rotate_and = inst.GetArg(1).IsImmediate();
            break;
        case IR::Opcode::Or64:
        case IR::Opcode::Or32:
        case IR::Opcode::Eor64:
        case IR::Opcode::Eor32:
        case IR::Opcode::AndNot64:
        case IR::Opcode::AndNot32:
            break;
        default:
            continue;
        }
        const IR::Value first = inst.GetArg(0);
        const IR::Value second = inst.GetArg(1);
        if (first.IsImmediate() || first.IsEmpty() || second.IsEmpty() || second.IsImmediate() != rotate_and) {
            continue;
        }
        IR::Inst* const inner = (rotate_and ? first : second).GetInst();
        const IR::Opcode inner_op = inner->GetOpcode();
        u32 kind;
        if (rotate_and) {
            if (inner_op != (is_32 ? IR::Opcode::BitRotateRight32 : IR::Opcode::BitRotateRight64)) {
                continue;
            }
            kind = 0;
        } else if (inner_op == (is_32 ? IR::Opcode::LogicalShiftLeft32 : IR::Opcode::LogicalShiftLeft64)) {
            kind = static_cast<u32>(ShiftedOperandKind::LSL);
        } else if (op == IR::Opcode::Add64) {
            continue;
        } else if (inner_op == (is_32 ? IR::Opcode::LogicalShiftRight32 : IR::Opcode::LogicalShiftRight64)) {
            kind = static_cast<u32>(ShiftedOperandKind::LSR);
        } else if (inner_op == (is_32 ? IR::Opcode::ArithmeticShiftRight32 : IR::Opcode::ArithmeticShiftRight64)) {
            kind = static_cast<u32>(ShiftedOperandKind::ASR);
        } else {
            continue;
        }
        if (inner->UseCount() != 1 || inner->HasAssociatedPseudoOperation() || copy_of[Index(inner)] || skipped[Index(inner)]) {
            continue;
        }
        const IR::Value x = inner->GetArg(0);
        const IR::Value amount = inner->GetArg(1);
        if (x.IsImmediate() || x.IsEmpty() || !amount.IsImmediate()) {
            continue;
        }
        const u32 n = static_cast<u32>(amount.GetImmediateAsU64());
        if (n >= (is_32 ? 32u : 64u)) {
            continue;
        }
        fused_shift[Index(&inst)] = std::make_pair(x, n | (kind << 8));
        skipped[Index(inner)] = 1;
        extend(Root(x.GetInst()), Position(&inst));
    }

    if (!fuse_addresses) {
        return;
    }

    const bool a32 = engine.A32Config() && UsesFastA32Layout(conf);
    for (auto& inst : block->instructions) {
        IR::Opcode load_op;
        IR::Opcode a32_load_op = IR::Opcode::Void;
        u8 to;
        switch (inst.GetOpcode()) {
        case IR::Opcode::SignExtendByteToWord:
            load_op = IR::Opcode::A64ReadMemory8, a32_load_op = IR::Opcode::A32ReadMemory8, to = 32;
            break;
        case IR::Opcode::SignExtendHalfToWord:
            load_op = IR::Opcode::A64ReadMemory16, a32_load_op = IR::Opcode::A32ReadMemory16, to = 32;
            break;
        case IR::Opcode::SignExtendByteToLong:
            load_op = IR::Opcode::A64ReadMemory8, to = 64;
            break;
        case IR::Opcode::SignExtendHalfToLong:
            load_op = IR::Opcode::A64ReadMemory16, to = 64;
            break;
        case IR::Opcode::SignExtendWordToLong:
            load_op = IR::Opcode::A64ReadMemory32, to = 64;
            break;
        default:
            continue;
        }
        const IR::Value arg = inst.GetArg(0);
        if (arg.IsImmediate() || arg.IsEmpty()) {
            continue;
        }
        IR::Inst* const load = arg.GetInst();
        if (load->GetOpcode() != (a32 ? a32_load_op : load_op) || load->UseCount() != 1 || copy_of[Index(load)] || skipped[Index(load)]) {
            continue;
        }
        const IR::AccType acc = load->GetArg(load->NumArgs() - 1).GetAccType();
        if (acc == IR::AccType::ORDERED || acc == IR::AccType::ORDEREDRW || acc == IR::AccType::LIMITEDORDERED) {
            continue;
        }
        copy_of[Index(&inst)] = load;
        extend(load, LastUse(&inst));
        sign_extended_load[Index(load)] = to;
    }

    for (auto& inst : block->instructions) {
        switch (inst.GetOpcode()) {
        case IR::Opcode::A32ReadMemory8:
        case IR::Opcode::A32ReadMemory16:
        case IR::Opcode::A32ReadMemory32:
        case IR::Opcode::A32ReadMemory64:
        case IR::Opcode::A32WriteMemory8:
        case IR::Opcode::A32WriteMemory16:
        case IR::Opcode::A32WriteMemory32:
        case IR::Opcode::A32WriteMemory64:
            if (!a32) {
                continue;
            }
            break;
        case IR::Opcode::A64ReadMemory8:
        case IR::Opcode::A64ReadMemory16:
        case IR::Opcode::A64ReadMemory32:
        case IR::Opcode::A64ReadMemory64:
        case IR::Opcode::A64ReadMemory128:
        case IR::Opcode::A64WriteMemory8:
        case IR::Opcode::A64WriteMemory16:
        case IR::Opcode::A64WriteMemory32:
        case IR::Opcode::A64WriteMemory64:
        case IR::Opcode::A64WriteMemory128:
            break;
        default:
            continue;
        }
        const IR::Value vaddr = inst.GetArg(1);
        if (vaddr.IsImmediate()) {
            continue;
        }
        IR::Inst* const add = vaddr.GetInst();
        const bool subtract = a32 && add->GetOpcode() == IR::Opcode::Sub32;
        if ((!subtract && add->GetOpcode() != (a32 ? IR::Opcode::Add32 : IR::Opcode::Add64))
            || add->UseCount() != 1 || copy_of[Index(add)] || skipped[Index(add)]) {
            continue;
        }
        const IR::Value base = add->GetArg(0);
        const IR::Value offset = add->GetArg(1);
        const IR::Value carry = add->GetArg(2);
        if (base.IsImmediate() || offset.IsEmpty() || !carry.IsImmediate() || carry.GetU1() != subtract
            || (subtract && !offset.IsImmediate())) {
            continue;
        }
        if (add->HasAssociatedPseudoOperation()) {
            continue;
        }
        if (!offset.IsImmediate()) {
            const IR::AccType acc = inst.GetArg(inst.NumArgs() - 1).GetAccType();
            if (acc == IR::AccType::ORDERED || acc == IR::AccType::ORDEREDRW || acc == IR::AccType::LIMITEDORDERED) {
                continue;
            }
            IR::Value index = offset;
            u32 shift = 0;
            if (auto& shifted = fused_shift[Index(add)]) {
                if (a32 && shifted->second >= 32) {
                    continue;
                }
                index = shifted->first;
                shift = shifted->second;
                shifted.reset();
            }
            using Extension = FusedIndexAddress::Extension;
            Extension extension = Extension::None;
            if (!a32 && !sign_extended_load[Index(&inst)]) {
                IR::Inst* const ext = index.GetInst();
                const bool sign = ext->GetOpcode() == IR::Opcode::SignExtendWordToLong;
                if ((sign || ext->GetOpcode() == IR::Opcode::ZeroExtendWordToLong)
                    && ext->UseCount() == 1 && !skipped[Index(ext)]
                    && (!sign || !copy_of[Index(ext)])) {
                    const auto word = ext->GetArg(0);
                    if (!word.IsImmediate() && !word.IsEmpty()) {
                        extension = sign ? Extension::SXTW : Extension::UXTW;
                        skipped[Index(ext)] = 1;
                        index = word;
                        auto* const low = word.GetInst();
                        if (low->GetOpcode() == IR::Opcode::LeastSignificantWord
                            && low->UseCount() == 1 && !low->GetArg(0).IsImmediate()
                            && !low->HasAssociatedPseudoOperation()) {
                            skipped[Index(low)] = 1;
                            index = low->GetArg(0);
                        }
                    }
                }
            }
            fused_index[Index(&inst)] = FusedIndexAddress{base, index, shift, extension};
            skipped[Index(add)] = 1;
            extend(Root(base.GetInst()), Position(&inst));
            extend(Root(index.GetInst()), Position(&inst));
            continue;
        }
        const u64 displacement = offset.GetImmediateAsU64();
        fused_address[Index(&inst)] = std::make_pair(base, subtract ? 0 - displacement : displacement);
        skipped[Index(add)] = 1;
        extend(Root(base.GetInst()), Position(&inst));
    }
}

void LowerContext::BindSkipped(IR::Inst* inst) {
    const IR::Inst* const root = copy_of[Index(inst)];
    if (!root) {
        return;
    }
    if (const Off slot = slot_of[Index(root)]; slot != no_slot) {
        slot_of[Index(inst)] = slot;
    }
}

bool LowerContext::IsSkipped(IR::Inst* inst) const {
    return copy_of[Index(inst)] != nullptr || skipped[Index(inst)] != 0;
}

std::optional<IR::Value> LowerContext::StoreLow(IR::Inst* inst) const {
    return store_low_of[Index(inst)];
}

std::optional<std::pair<IR::Value, u32>> LowerContext::FusedShift(IR::Inst* inst) const {
    return fused_shift[Index(inst)];
}

std::optional<FusedIndexAddress> LowerContext::FusedIndex(IR::Inst* inst) const {
    return fused_index[Index(inst)];
}

bool LowerContext::IsQuadLoad(const IR::Inst* inst) const {
    return quad_load[Index(inst)] != 0;
}

u32 LowerContext::SignExtendedLoad(const IR::Inst* inst) const {
    return sign_extended_load[Index(inst)];
}

std::optional<std::pair<IR::Value, u64>> LowerContext::FusedAddress(IR::Inst* inst) const {
    return fused_address[Index(inst)];
}

void LowerContext::AnalyseAliases() {
    using Access = RegisterAccess;
    std::vector<Access>& all = register_accesses;
    all.clear();
    for (auto& inst : block->instructions) {
        bool is_write = false;
        auto loc = RegisterLocation(inst, is_write);
        if (!loc) {
            loc = OverlappedQuadword(inst, is_write);
        }
        if (loc) {
            const bool part = !RegisterLocation(inst, is_write);
            const auto [first, last] = part ? AccessedBytes(inst) : std::pair<u8, u8>{0, 16};
            all.push_back(Access{*loc, Position(&inst), is_write, &inst, first, last});
        }
    }
    std::stable_sort(all.begin(), all.end(), [](const Access& x, const Access& y) { return x.loc < y.loc; });
    auto accesses_to = [&](Off loc) {
        const auto range = std::equal_range(all.begin(), all.end(), Access{loc, 0, false, nullptr, 0, 0},
                                            [](const Access& x, const Access& y) { return x.loc < y.loc; });
        return std::span<const Access>(range.first, range.second);
    };

    auto last_use_of = [&](const IR::Inst* inst) -> u32 { return LastUse(inst); };

    std::vector<u32> write_pos(slot_of.size(), no_position);
    std::vector<const IR::Inst*> folded_value(slot_of.size(), nullptr);

    for (auto& inst : block->instructions) {
        bool is_write = false;
        const auto loc = RegisterLocation(inst, is_write);
        if (!loc || !is_write) {
            continue;
        }
        const IR::Opcode op = inst.GetOpcode();
        const IR::Value value = inst.GetArg(op == IR::Opcode::A64SetSP ? 0 : 1);
        if (value.IsImmediate() || value.IsEmpty()) {
            continue;
        }
        IR::Inst* producer = value.GetInst();
        const bool store_part = op == IR::Opcode::A64SetS || op == IR::Opcode::A64SetD;
        if (store_part) {
            const IR::Inst* const root = Root(producer);
            if (root == producer || (!WritesZeroExtendedQuad(root->GetOpcode()) && !IsQuadLoad(root))
                || (op == IR::Opcode::A64SetS && root->GetType() != IR::Type::U32)) {
                continue;
            }
        }
        bool zero_extended_quad = false;
        if (const auto& low = store_low_of[Index(&inst)]) {
            IR::Inst* const root = const_cast<IR::Inst*>(Root(low->GetInst()));
            if (!WritesZeroExtendedQuad(root->GetOpcode())) {
                continue;
            }
            producer = root;
            zero_extended_quad = true;
        } else if (const IR::Inst* const copy = copy_of[Index(producer)]) {
            IR::Inst* const root = const_cast<IR::Inst*>(copy);
            IR::Type root_type = root->GetType();
            if (root_type == IR::Type::U8 || root_type == IR::Type::U16) {
                switch (root->GetOpcode()) {
                case IR::Opcode::A64ReadMemory8:
                case IR::Opcode::A64ReadMemory16:
                case IR::Opcode::A32ReadMemory8:
                case IR::Opcode::A32ReadMemory16:
                    root_type = IR::Type::U32;
                    break;
                default:
                    break;
                }
            }
            const bool fits = store_part ? true
                            : op == IR::Opcode::A64SetW ? root_type == IR::Type::U32
                            : op == IR::Opcode::A64SetQ ? WritesZeroExtendedQuad(root->GetOpcode()) || IsQuadLoad(root)
                                                        : (root_type == IR::Type::U32 || root_type == IR::Type::U64);
            if (!fits) {
                continue;
            }
            zero_extended_quad = store_part || op == IR::Opcode::A64SetQ;
            producer = root;
        }
        const IR::Opcode pop = producer->GetOpcode();
        if (IsPseudo(producer) || IsRegisterRead(pop) || pop == IR::Opcode::Identity || alias_of[Index(producer)] != no_slot
            || copy_of[Index(producer)] || skipped[Index(producer)]) {
            continue;
        }
        const bool via_copy = producer != value.GetInst();
        const IR::Type type = via_copy ? (op == IR::Opcode::A64SetW ? IR::Type::U32 : IR::Type::U64) : producer->GetType();
        const bool type_ok = zero_extended_quad                                        ? true
                           : (op == IR::Opcode::A64SetX || op == IR::Opcode::A64SetSP) ? type == IR::Type::U64
                           : op == IR::Opcode::A64SetW                                 ? type == IR::Type::U32
                                                                                        : type == IR::Type::U128;
        if (!type_ok) {
            continue;
        }
        if (op != IR::Opcode::A64SetQ && !store_part && (!WritesScalarOnly(pop) || IsQuadLoad(producer))) {
            continue;
        }
        const u32 t = Position(producer);
        const u32 s_pos = Position(&inst);
        const u32 end = std::max(s_pos, last_use_of(producer));
        bool conflict = false;
        for (const Access& a : accesses_to(*loc)) {
            if (a.inst == &inst) {
                continue;
            }
            if (a.write) {
                const u32 wp = write_pos[Index(a.inst)];
                const u32 p = wp != no_position ? wp : a.pos;
                if (p >= t && p <= end) {
                    conflict = true;
                    break;
                }
            } else {
                if (a.pos > t && a.pos < s_pos) {
                    conflict = true;
                    break;
                }
                if (a.pos < t && last_use_of(a.inst) > t) {
                    conflict = true;
                    break;
                }
            }
        }
        if (conflict) {
            continue;
        }
        alias_of[Index(producer)] = *loc;
        SetElided(&inst);
        write_pos[Index(&inst)] = t;
        folded_value[Index(&inst)] = producer;
    }

    const bool in_place = engine.A32Config() && UsesFastA32Layout(conf);
    for (auto& inst : block->instructions) {
        const IR::Opcode op = inst.GetOpcode();
        const bool single = op == IR::Opcode::A32SetExtendedRegister32;
        if (!in_place || (!single && op != IR::Opcode::A32SetExtendedRegister64)) {
            continue;
        }
        const IR::Value value = inst.GetArg(1);
        if (value.IsImmediate() || value.IsEmpty()) {
            continue;
        }
        IR::Inst* const producer = value.GetInst();
        const IR::Opcode pop = producer->GetOpcode();
        if (IsPseudo(producer) || IsRegisterRead(pop) || pop == IR::Opcode::Identity || pop == IR::Opcode::A32GetExtendedRegister32
            || pop == IR::Opcode::A32GetExtendedRegister64 || alias_of[Index(producer)] != no_slot || copy_of[Index(producer)]
            || skipped[Index(producer)]) {
            continue;
        }
        const bool word_load = single && pop == IR::Opcode::A32ReadMemory32 && HasSingleLoads(conf) && !sign_extended_load[Index(producer)]
            && [&] {
                   const IR::AccType acc = producer->GetArg(2).GetAccType();
                   return acc != IR::AccType::ORDERED && acc != IR::AccType::ORDEREDRW && acc != IR::AccType::LIMITEDORDERED;
               }();
        const bool narrowed = HasNarrowForm(pop);
        if (single ? !(word_load || narrowed) || producer->GetType() != IR::Type::U32
                   : !(narrowed || WritesScalarOnly(pop)) || producer->GetType() != IR::Type::U64) {
            continue;
        }
        const auto u = Users(producer);
        if (!std::all_of(u.begin(), u.end(), [&](const IR::Inst* x) {
                return single ? ReadsSingleInPlace(x, producer) : x->GetOpcode() != IR::Opcode::ZeroExtendLongToQuad;
            })) {
            continue;
        }
        bool is_write = false;
        const Off loc = *OverlappedQuadword(inst, is_write);
        const auto [first, last] = AccessedBytes(inst);
        const u32 t = Position(producer);
        const u32 s_pos = Position(&inst);
        const u32 end = std::max(s_pos, last_use_of(producer));
        bool conflict = false;
        for (const Access& a : accesses_to(loc)) {
            if (a.inst == &inst || a.last <= first || last <= a.first) {
                continue;
            }
            if (a.write) {
                const u32 wp = write_pos[Index(a.inst)];
                const u32 p = wp != no_position ? wp : a.pos;
                conflict = p >= t && p <= end;
                if (const IR::Inst* const earlier = folded_value[Index(a.inst)]; !conflict && earlier && p < t) {
                    conflict = last_use_of(earlier) > t;
                }
            } else {
                conflict = (a.pos > t && a.pos < s_pos) || (a.pos < t && last_use_of(a.inst) > t);
            }
            if (conflict) {
                break;
            }
        }
        if (conflict) {
            continue;
        }
        alias_of[Index(producer)] = loc + first;
        SetElided(&inst);
        write_pos[Index(&inst)] = t;
        folded_value[Index(&inst)] = producer;
        if (word_load) {
            quad_load[Index(producer)] = 1;
        }
        narrow_result[Index(producer)] = narrowed;
    }
    for (auto& inst : block->instructions) {
        const IR::Opcode op = inst.GetOpcode();
        const bool single = op == IR::Opcode::A32GetExtendedRegister32;
        if (!in_place || (!single && op != IR::Opcode::A32GetExtendedRegister64) || !inst.HasUses()
            || alias_of[Index(&inst)] != no_slot) {
            continue;
        }
        const auto u = Users(&inst);
        if (single && !std::all_of(u.begin(), u.end(), [&](const IR::Inst* x) { return ReadsSingleInPlace(x, &inst); })) {
            continue;
        }
        bool is_write = false;
        const Off loc = *OverlappedQuadword(inst, is_write);
        const auto [first, last] = AccessedBytes(inst);
        const u32 p = Position(&inst);
        const u32 q = last_use_of(&inst);
        const auto accesses = accesses_to(loc);
        if (std::any_of(accesses.begin(), accesses.end(), [&](const Access& a) {
                const u32 wp = a.write ? write_pos[Index(a.inst)] : no_position;
                const u32 w = wp != no_position ? wp : a.pos;
                return a.write && a.first < last && first < a.last && w > p && w < q;
            })) {
            continue;
        }
        alias_of[Index(&inst)] = loc + first;
        SetElided(&inst);
    }

    {
        struct FlagAccess {
            u32 pos;
            bool write;
        };
        std::vector<FlagAccess> flag_accesses;
        for (auto& inst : block->instructions) {
            switch (inst.GetOpcode()) {
            case IR::Opcode::A64GetCFlag:
            case IR::Opcode::A64GetNZCVRaw:
            case IR::Opcode::ConditionalSelect32:
            case IR::Opcode::ConditionalSelect64:
            case IR::Opcode::ConditionalSelectNZCV:
            case IR::Opcode::A32GetCpsr:
                flag_accesses.push_back({Position(&inst), false});
                break;
            case IR::Opcode::A64SetNZCV:
            case IR::Opcode::A64SetNZCVRaw:
            case IR::Opcode::A32SetCpsr:
            case IR::Opcode::A32SetCpsrNZCVQ:
            case IR::Opcode::A32SetCpsrNZ:
            case IR::Opcode::A32SetCpsrNZC:
                flag_accesses.push_back({Position(&inst), true});
                break;
            default:
                break;
            }
        }
        for (auto& inst : block->instructions) {
            if (inst.GetOpcode() != IR::Opcode::A64SetNZCV) {
                continue;
            }
            const IR::Value value = inst.GetArg(0);
            if (value.IsImmediate() || value.IsEmpty()) {
                continue;
            }
            IR::Inst* const pseudo = value.GetInst();
            const IR::Opcode pseudo_op = pseudo->GetOpcode();
            const bool comparison = pseudo_op == IR::Opcode::FPCompare32 || pseudo_op == IR::Opcode::FPCompare64;
            if ((pseudo_op != IR::Opcode::GetNZCVFromOp && !comparison) || alias_of[Index(pseudo)] != no_slot) {
                continue;
            }
            IR::Inst* const producer = comparison ? pseudo : pseudo->GetArg(0).GetInst();
            const u32 t = Position(producer);
            const u32 s_pos = Position(&inst);
            const u32 end = std::max(s_pos, last_use_of(pseudo));
            bool conflict = false;
            for (const FlagAccess& a : flag_accesses) {
                if (a.pos == s_pos) {
                    continue;
                }
                if (a.write ? (a.pos > t && a.pos <= end) : (a.pos > t && a.pos < s_pos)) {
                    conflict = true;
                    break;
                }
            }
            if (conflict) {
                continue;
            }
            alias_of[Index(pseudo)] = static_cast<Off>(offsetof(State, cpsr_nzcv));
            SetElided(&inst);
        }
    }

    for (auto& inst : block->instructions) {
        const IR::Opcode op = inst.GetOpcode();
        if (op != IR::Opcode::A64GetX && op != IR::Opcode::A64GetSP && op != IR::Opcode::A64GetQ && op != IR::Opcode::A64GetW) {
            continue;
        }
        if (!inst.HasUses()) {
            continue;
        }
        if (op == IR::Opcode::A64GetW && !engine.A32Config()) {
            const auto u = Users(&inst);
            if (u.empty() || copy_of[Index(&inst)]
                || !std::all_of(u.begin(), u.end(), [](IR::Inst* x) { return TruncatesWordOperands(x->GetOpcode()); })) {
                continue;
            }
        }
        bool is_write = false;
        const Off loc = *RegisterLocation(inst, is_write);
        const u32 p = Position(&inst);
        const u32 q = last_use_of(&inst);
        bool conflict = false;
        for (const Access& a : accesses_to(loc)) {
            if (!a.write) {
                continue;
            }
            const u32 wp = write_pos[Index(a.inst)];
            const u32 w = wp != no_position ? wp : a.pos;
            if (w > p && w < q) {
                conflict = true;
                break;
            }
        }
        if (conflict) {
            continue;
        }
        alias_of[Index(&inst)] = loc;
        SetElided(&inst);
    }
}

bool LowerContext::HasNarrowResult(const IR::Inst* inst) const {
    return narrow_result[Index(inst)] != 0;
}

bool LowerContext::IsElided(IR::Inst* inst) const {
    return elided[Index(inst)] != 0;
}

bool LowerContext::IsPseudo(IR::Inst* inst) const {
    switch (inst->GetOpcode()) {
    case IR::Opcode::GetCarryFromOp:
    case IR::Opcode::GetOverflowFromOp:
    case IR::Opcode::GetGEFromOp:
    case IR::Opcode::GetNZCVFromOp:
    case IR::Opcode::GetNZFromOp:
    case IR::Opcode::GetUpperFromOp:
    case IR::Opcode::GetLowerFromOp:
        return true;
    default:
        return false;
    }
}

namespace {

bool IgnoresFPCR(IR::Opcode op) {
    switch (op) {
    case IR::Opcode::A64GetCFlag:
    case IR::Opcode::A64SetNZCV:
    case IR::Opcode::A64SetNZCVRaw:
    case IR::Opcode::A64GetW:
    case IR::Opcode::A64SetW:
    case IR::Opcode::A64GetQ:
    case IR::Opcode::A64SetQ:
    case IR::Opcode::A32GetExtendedRegister32:
    case IR::Opcode::A32GetExtendedRegister64:
    case IR::Opcode::A32GetVector:
    case IR::Opcode::A32SetExtendedRegister32:
    case IR::Opcode::A32SetExtendedRegister64:
    case IR::Opcode::A32SetVector:
    case IR::Opcode::A32SetCpsrNZ:
    case IR::Opcode::A32SetCpsrNZC:
    case IR::Opcode::A32ReadMemory8:
    case IR::Opcode::A32ReadMemory16:
    case IR::Opcode::A32ReadMemory32:
    case IR::Opcode::A32ReadMemory64:
    case IR::Opcode::A32WriteMemory8:
    case IR::Opcode::A32WriteMemory16:
    case IR::Opcode::A32WriteMemory32:
    case IR::Opcode::A32WriteMemory64:
        return true;
    case IR::Opcode::CallHostFunction:
    case IR::Opcode::Breakpoint:
        return false;
    default:
        break;
    }
    static constexpr std::array guest_operation{
#define OPCODE(...) false,
#define A32OPC(...) true,
#define A64OPC(...) true,
#include "dynarmic/ir/opcodes.inc"
#undef OPCODE
#undef A32OPC
#undef A64OPC
    };
    static_assert(guest_operation.size() == IR::OpcodeCount);
    return !guest_operation[static_cast<std::size_t>(op)] && !IR::GetNameOf(op).starts_with("FP");
}

}

void LowerContext::BeginInst(IR::Inst* inst) {
    fpcr_run_before = fpcr_run;
    if (!IgnoresFPCR(inst->GetOpcode())) {
        fpcr_run = no_record;
    }
}

void LowerContext::SwitchFPCR(FP::FPCR wanted) {
    const std::size_t record = ops.size() - 1;
    u64 imm = FPCRSwitch::Make(wanted.Value(), BlockFPCR().Value());
    if (fpcr_run_before != no_record && fpcr_run_value == wanted.Value()) {
        Op& before = ops[fpcr_run_before];
        before.imm = (before.imm & FPCRSwitch::enter) ? before.imm & ~FPCRSwitch::leave : 0;
        imm &= ~FPCRSwitch::enter;
    }
    ops[record].imm = imm;
    fpcr_run = record;
    fpcr_run_value = wanted.Value();
}

bool LowerContext::IsTemp(Off off) const {
    return off > temps_base && off < temps_base + static_cast<Off>(max_temps * sizeof(Slot));
}

void LowerContext::FreeValue(const IR::Inst* value, std::vector<Off>& freed) {
    const IR::Inst* const root = Root(value);
    if (last_use[Index(root)] != position) {
        return;
    }
    Off& slot = slot_of[Index(root)];
    if (slot == no_slot) {
        return;
    }
    if (std::find(freed.begin(), freed.end(), slot) == freed.end()) {
        freed.push_back(slot);
        FreeTemp(slot);
    }
    slot = no_slot;
}

void LowerContext::EndInst(IR::Inst* inst) {
    for (Off t : temps) {
        FreeTemp(t);
    }
    temps.clear();

    std::vector<Off>& freed = freed_scratch;
    freed.clear();
    for (std::size_t i = 0; i < inst->NumArgs(); i++) {
        const IR::Value arg = inst->GetArg(i);
        if (arg.IsImmediate() || arg.IsEmpty()) {
            continue;
        }
        FreeValue(arg.GetInst(), freed);
    }
    const u32 index = Index(inst);
    if (const auto& fused = fused_address[index]) {
        FreeValue(fused->first.GetInst(), freed);
    }
    if (const auto& low = store_low_of[index]) {
        FreeValue(low->GetInst(), freed);
    }
    if (const auto& shifted = fused_shift[index]) {
        FreeValue(shifted->first.GetInst(), freed);
    }

    if (!inst->HasUses() && !copy_of[index]) {
        if (Off& slot = slot_of[index]; slot != no_slot) {
            if (std::find(freed.begin(), freed.end(), slot) == freed.end()) {
                FreeTemp(slot);
            }
            slot = no_slot;
        }
    }

    position++;
}

Off LowerContext::NewTemp() {
    if (!free_temps.empty()) {
        const Off t = free_temps.back();
        free_temps.pop_back();
        return t;
    }
    ASSERT_MSG(next_temp < max_temps, "interpreter block needs too many temporaries");
    const Off t = temps_base + static_cast<Off>(next_temp * sizeof(Slot));
    next_temp++;
    temps_used = std::max(temps_used, next_temp);
    return t;
}

void LowerContext::FreeTemp(Off off) {
    if (IsTemp(off)) {
        free_temps.push_back(off);
    }
}

Off LowerContext::Const(u64 lo, u64 hi) {
    if (hi == 0) {
        if (const auto it = constant_lo.find(lo); it != constant_lo.end()) {
            return it->second;
        }
    }
    const Off off = constants_base + static_cast<Off>(constants.size() * sizeof(Slot));
    constants.push_back(Slot{lo, hi});
    if (hi == 0) {
        constant_lo.emplace(lo, off);
    }
    return off;
}

Off LowerContext::ValueSlot(const IR::Value& value) {
    if (value.IsImmediate()) {
        return Const(value.GetImmediateAsU64());
    }
    const Off slot = slot_of[Index(value.GetInst())];
    if (slot == no_slot) {
        std::fprintf(stderr, "dynarmic interpreter: operand %s has no location\n%s\n", IR::GetNameOf(value.GetInst()->GetOpcode()).data(), IR::DumpBlock(*block).c_str());
        std::abort();
    }
    return slot;
}

FP::FPCR LowerContext::BlockFPCR() const {
    if (engine.A32Config()) {
        return FP::FPCR{A32::LocationDescriptor{block->Location()}.FPSCR().Value()};
    }
    return A64::LocationDescriptor{block->Location()}.FPCR();
}

Off LowerContext::Arg(IR::Inst* inst, std::size_t i) {
    return ValueSlot(inst->GetArg(i));
}

Off LowerContext::Dst(IR::Inst* inst) {
    if (const Off alias = alias_of[Index(inst)]; alias != no_slot) {
        slot_of[Index(inst)] = alias;
        return alias;
    }
    const Off t = NewTemp();
    slot_of[Index(inst)] = t;
    return t;
}

Off LowerContext::DstIfRead(IR::Inst* inst) {
    const auto u = Users(inst);
    if (alias_of[Index(inst)] == no_slot && std::all_of(u.begin(), u.end(), [this](IR::Inst* user) { return IsPseudo(user); })) {
        slot_of[Index(inst)] = Discard();
        return Discard();
    }
    return Dst(inst);
}

Off LowerContext::PseudoDst(IR::Inst* inst, IR::Opcode pseudo) {
    IR::Inst* const p = inst->GetAssociatedPseudoOperation(pseudo);
    if (!p) {
        return Discard();
    }
    if (const Off alias = alias_of[Index(p)]; alias != no_slot) {
        slot_of[Index(p)] = alias;
        return alias;
    }
    const Off t = NewTemp();
    slot_of[Index(p)] = t;
    return t;
}

Off LowerContext::Temp() {
    const Off t = NewTemp();
    temps.push_back(t);
    return t;
}

Op& LowerContext::Emit(Handler fn) {
    Op& op = ops.emplace_back();
    std::memset(&op, 0, sizeof(op));
    op.fn = fn;
    return op;
}

void LowerUnimplemented(IR::Inst* inst) {
    std::fprintf(stderr, "dynarmic interpreter: no handler for IR opcode %s\n", IR::GetNameOf(inst->GetOpcode()).data());
    std::abort();
}

namespace {

IH(H_BlockCond) {
    if (MaskPassed(s->cpsr_nzcv, op->a)) {
        NEXT();
    }
    JUMP(reinterpret_cast<const Op*>(reinterpret_cast<const u8*>(op) + op->imm));
}

IH(H_SubTicks) {
    s->ticks -= static_cast<s64>(op->imm);
    NEXT();
}

IH(T_Return) {
    (void)op;
    (void)v;
    (void)s;
}

}

static inline Block* DispatchTarget(State* s) {
    if (HaltRequested(s)) {
        return nullptr;
    }
    if (s->cycle_counting && s->ticks <= 0) {
        return nullptr;
    }
    return s->engine->Find(s->GetLocationDescriptor().Value());
}

[[gnu::noinline]] IH_EXTERN(T_Dispatch) {
    (void)op;
    if (Block* const b = DispatchTarget(s)) {
        ENTER_BLOCK(b);
    }
}

namespace {

constexpr Handler T_SetPCDispatch64 = T_SetPCDispatch64_T<Op>;

IH(T_SetPCReturn) {
    (void)v;
    s->pc = op->w[0];
}

inline u64 ExitPC(const State* s, u64 location) {
    if (s->a32) {
        return A32ExitLocation(*s->a32_conf, IR::LocationDescriptor{location});
    }
    return A64::LocationDescriptor{IR::LocationDescriptor{location}}.PC();
}

}

static inline Block* LinkTarget(const LinkData* link, State* s) {
    Block* const b = LoadLink(link);
    if (INTERP_LIKELY(b != nullptr)) {
        return b;
    }
    return s->engine->ResolveLink(const_cast<LinkData*>(link));
}

[[gnu::noinline]] IH_EXTERN(T_LinkResolve) {
    const LinkData* const link = reinterpret_cast<const LinkData*>(op);
    if (!HaltRequested(s)) {
        if (Block* const b = LinkTarget(link, s)) {
            ENTER_BLOCK(b);
        }
    }
    (void)v;
    s->pc = ExitPC(s, link->location);
}

namespace {

IH(T_ContinueHalt) {
    if (!HaltRequested(s)) {
        NEXT();
    }
    (void)v;
    s->pc = op->w[1];
}

IH(T_LinkBlockTicks) {
    if (s->ticks > 0) {
        FOLLOW_LINK(LinkOf(op));
    }
    (void)v;
    s->pc = op->w[0];
}

IH(T_LinkBlockHalt) {
    FOLLOW_LINK_UNLESS_HALTED(LinkOf(op));
}

IH(T_LinkBlockFast) {
    FOLLOW_LINK(LinkOf(op));
}

IH(T_A32LinkBlockTicks) {
    s->pc = op->w[0];
    if (s->ticks > 0) {
        FOLLOW_LINK(LinkOf(op));
    }
    (void)v;
}

IH(T_A32LinkBlockHalt) {
    s->pc = op->w[0];
    if (!HaltRequested(s)) {
        FOLLOW_LINK(LinkOf(op));
    }
    (void)v;
}

IH(T_A32LinkBlockFast) {
    s->pc = op->w[0];
    FOLLOW_LINK(LinkOf(op));
}

IH(T_A32ContinueHalt) {
    s->pc = op->w[1];
    if (!HaltRequested(s)) {
        NEXT();
    }
    (void)v;
}

IH(T_A32SetLocation) {
    (void)v;
    s->pc = op->w[1];
    NEXT();
}

IH(T_PopRSB) {
    const u64 location = s->a32 ? s->pc
                                : (s->pc & A64::LocationDescriptor::pc_mask)
                                      | (static_cast<u64>(s->fpcr & A64::LocationDescriptor::fpcr_mask) << A64::LocationDescriptor::fpcr_shift);
    const u32 index = s->rsb_ptr & (rsb_count - 1);
    s->rsb_ptr = index - 1;
    const RSBEntry& entry = s->rsb[index];
    if (entry.location == location && entry.block != nullptr) {
        ENTER_BLOCK(entry.block);
    }
    [[clang::musttail]] return T_Dispatch(op, v, s, pacc);
}

IH(T_SetPCPopRSB) {
    s->pc = X(v, op->a);
    [[clang::musttail]] return T_PopRSB(op, v, s, pacc);
}

IH(T_SetPCDispatch) {
    s->pc = X(v, op->a);
    [[clang::musttail]] return T_Dispatch(op, v, s, pacc);
}

constexpr Handler T_SetPCPopRSB64 = T_SetPCPopRSB64_T<Op>;

#define DISPATCH_A32(location)                                                                         \
    do {                                                                                               \
        const FastEntry& entry_ = s->fast_cache[FastIndex(location)];                                  \
        if (INTERP_LIKELY(entry_.location == location) && INTERP_LIKELY(!HaltRequested(s))) {          \
            ENTER_BLOCK(entry_.block);                                                                 \
        }                                                                                              \
        [[clang::musttail]] return T_Dispatch(reinterpret_cast<const Op*>(op), v, s, pacc);            \
    } while (0)

IH_R(T_A32Jump) {
    R_OP;
    const u64 location = A32BranchLocation(W(v, op->a), static_cast<u32>(op->imm));
    s->pc = location;
    DISPATCH_A32(location);
}
constexpr Handler T_A32Jump = T_A32Jump_T<Op>;

IH_R(T_A32Return) {
    R_OP;
    const u64 location = A32BranchLocation(W(v, op->a), static_cast<u32>(op->imm));
    s->pc = location;
    const u32 index = s->rsb_ptr & (rsb_count - 1);
    s->rsb_ptr = index - 1;
    const RSBEntry& entry = s->rsb[index];
    if (INTERP_LIKELY(entry.location == location) && INTERP_LIKELY(entry.block != nullptr)) {
        ENTER_BLOCK(entry.block);
    }
    DISPATCH_A32(location);
}
constexpr Handler T_A32Return = T_A32Return_T<Op>;

inline void PushRSB(const LinkData* link, State* s, Block* b) {
    const u32 index = (s->rsb_ptr + 1) & (rsb_count - 1);
    s->rsb_ptr = index;
    s->rsb[index] = RSBEntry{link->location, b};
}

[[gnu::noinline]] IH(H_PushRSBResolve) {
    PushRSB(LinkOf(op), s, LinkTarget(LinkOf(op), s));
    NEXT();
}

IH(H_PushRSB) {
    Block* const b = LoadLink(LinkOf(op));
    if (INTERP_UNLIKELY(b == nullptr)) {
        [[clang::musttail]] return H_PushRSBResolve(op, v, s, pacc);
    }
    PushRSB(LinkOf(op), s, b);
    NEXT();
}

template<bool imm>
inline u64 LinkValue(const Op* op, Frame v) {
    if constexpr (imm) {
        return op->w[0];
    } else {
        return X(v, op->a);
    }
}

template<bool imm>
[[gnu::noinline]] IH_EXTERN(H_SetLinkPushRSBResolve) {
    s->reg[op->e] = LinkValue<imm>(op, v);
    PushRSB(LinkOf(op + 1), s, LinkTarget(LinkOf(op + 1), s));
    JUMP(op + 2);
}

template<bool imm>
IH_EXTERN(H_SetLinkPushRSB) {
    Block* const b = LoadLink(LinkOf(op + 1));
    if (INTERP_UNLIKELY(b == nullptr)) {
        [[clang::musttail]] return H_SetLinkPushRSBResolve<imm>(op, v, s, pacc);
    }
    s->reg[op->e] = LinkValue<imm>(op, v);
    PushRSB(LinkOf(op + 1), s, b);
    JUMP(op + 2);
}

template<bool imm>
IH_EXTERN(T_Call) {
    Block* const b = LoadLink(LinkOf(op + 1));
    if (INTERP_UNLIKELY(b == nullptr)) {
        [[clang::musttail]] return H_SetLinkPushRSBResolve<imm>(op, v, s, pacc);
    }
    s->reg[op->e] = LinkValue<imm>(op, v);
    PushRSB(LinkOf(op + 1), s, b);
    FOLLOW_LINK_UNLESS_HALTED(LinkOf(op + 2));
}

template<bool a32>
inline u64 ReturnAddress(u64 location) {
    if constexpr (a32) {
        return static_cast<u32>(location) | ((location >> 32) & 1);
    } else {
        return A64::LocationDescriptor{IR::LocationDescriptor{location}}.PC();
    }
}

template<bool a32>
inline const LinkData* PushCall(const OpC* op, Frame v, State* s, Block* b) {
    const LinkData* const ret = ExitLinks(op);
    SetX(v, op->d, ReturnAddress<a32>(ret->location));
    PushRSB(ret, s, b);
    return ret + 1;
}

template<bool callee, bool a32>
[[gnu::noinline]] IH_EXTERN(H_CompactCallResolve) {
    const OpC* const c = reinterpret_cast<const OpC*>(op);
    const LinkData* const next = PushCall<a32>(c, v, s, LinkTarget(ExitLinks(c), s));
    if constexpr (callee) {
        FOLLOW_LINK_UNLESS_HALTED(next);
    } else {
        JUMP(reinterpret_cast<const Op*>(next));
    }
}

template<bool callee, bool a32>
IH_EXTERN(H_CompactCall) {
    const OpC* const c = reinterpret_cast<const OpC*>(op);
    Block* const b = LoadLink(ExitLinks(c));
    if (INTERP_UNLIKELY(b == nullptr)) {
        [[clang::musttail]] return H_CompactCallResolve<callee, a32>(op, v, s, pacc);
    }
    const LinkData* const next = PushCall<a32>(c, v, s, b);
    if constexpr (callee) {
        FOLLOW_LINK_UNLESS_HALTED(next);
    } else {
        JUMP(reinterpret_cast<const Op*>(next));
    }
}

IH(T_If) {
    (void)v;
    if (MaskPassed(s->cpsr_nzcv, op->a)) {
        JUMP(op + 2);
    }
    NEXT();
}

IH(T_IfLinks) {
    TAKE_LINK(MaskPassed(s->cpsr_nzcv, op->a), op + 2, op + 1);
}

IH(T_CheckBitLinks) {
    TAKE_LINK(s->check_bit, op + 1, op + 2);
}

namespace {

struct FusedFirst {
    std::size_t bytes = 0;
    std::vector<std::pair<Handler, Handler>> pairs;
};

const ::Common::unordered_map<Handler, FusedFirst>& FusedPairs() {
    static const ::Common::unordered_map<Handler, FusedFirst>& pairs = *[] {
        static ::Common::unordered_map<Handler, FusedFirst>* filling = new ::Common::unordered_map<Handler, FusedFirst>;
        const AddFused add = [](Handler first, std::size_t bytes, Handler next, Handler fused) {
            FusedFirst& entry = (*filling)[first];
            entry.bytes = bytes;
            entry.pairs.emplace_back(next, fused);
        };
        AddA64FusedPairs(add);
        AddDataFusedPairs(add);
        AddVectorFusedPairs(add);
        AddVectorFPFusedPairs(add);
        AddFloatingPointFusedPairs(add);
        AddMemoryFusedPairs(add);
        constexpr Handler add64imm = H_Add64Imm_T<OpC, false>;
        constexpr Handler setx_imm = H_SetXImm_T<Op, false>;
        add(add64imm, sizeof(OpC), T_IfCompact, H_Add64Imm_T<OpC, false, T_IfCompact>);
        add(add64imm, sizeof(OpC), T_SetPCPopRSB64_T<OpC>, H_Add64Imm_T<OpC, false, T_SetPCPopRSB64_T<OpC>>);
        add(setx_imm, sizeof(Op), T_SetPCDispatch64_T<OpC>, H_SetXImm_T<Op, false, T_SetPCDispatch64_T<OpC>>);
        add(H_Add64Imm_T<Op, true>, sizeof(Op), T_SetPCDispatch64_T<OpC>, H_Add64Imm_T<Op, true, T_SetPCDispatch64_T<OpC>>);
        add(add64imm, sizeof(OpC), H_CompactCall<false, false>, H_Add64Imm_T<OpC, false, H_CompactCall<false, false>>);
        add(H_SetX_T<OpCE, false>, sizeof(OpCE), H_CompactCall<false, false>, H_SetX_T<OpCE, false, H_CompactCall<false, false>>);
        add(H_Sub32Reg_T<OpC, false>, sizeof(OpC), T_SetPCPopRSB64_T<OpC>, H_Sub32Reg_T<OpC, false, T_SetPCPopRSB64_T<OpC>>);
        add(H_SetXImm_T<OpCW, false>, sizeof(OpCW), T_SetPCPopRSB64_T<OpC>, H_SetXImm_T<OpCW, false, T_SetPCPopRSB64_T<OpC>>);
        return filling;
    }();
    return pairs;
}

}

IH(T_CheckBit) {
    (void)v;
    if (s->check_bit) {
        NEXT();
    }
    JUMP(op + 2);
}

IH(T_CheckHalt) {
    if (HaltRequested(s)) {
        return;
    }
    NEXT();
}

template<typename T>
IH(H_NZFromResult) {
    (void)s;
    const T r = static_cast<T>(X(v, op->a));
    const u32 n = static_cast<u32>(r >> (sizeof(T) * 8 - 1)) << 31;
    const u32 z = r == 0 ? 1u << 30 : 0;
    SetX(v, op->d, n | z);
    NEXT();
}

IH(H_Copy64) {
    v[op->d].lo = v[op->a].lo;
    NEXT();
}

IH(H_Copy128) {
    v[op->d] = v[op->a];
    NEXT();
}

IH(H_Breakpoint) {
    (void)op;
    (void)v;
    (void)s;
    __builtin_trap();
}

void LowerNZFromResult(LowerContext& ctx, IR::Inst* inst) {
    const bool wide = inst->GetArg(0).GetType() == IR::Type::U64;
    const Off a = ctx.Arg(inst, 0);
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(wide ? H_NZFromResult<u64> : H_NZFromResult<u32>);
    op.d = d;
    op.a = a;
}

void LowerIdentity(LowerContext& ctx, IR::Inst* inst) {
    LowerUnary(ctx, inst, inst->GetType() == IR::Type::U128 ? H_Copy128 : H_Copy64);
}

void LowerVoid(LowerContext&, IR::Inst*) {}

void LowerBreakpoint(LowerContext& ctx, IR::Inst*) {
    ctx.Emit(H_Breakpoint);
}

void LowerPushRSB(LowerContext& ctx, IR::Inst* inst) {
    if (!ctx.conf.HasOptimization(OptimizationFlag::ReturnStackBuffer)) {
        return;
    }
    const IR::Value target = inst->GetArg(0);
    ASSERT(target.IsImmediate());
    Op& op = ctx.Emit(H_PushRSB);
    op.w[1] = target.GetU64();
    op.imm = 0;
}

struct CompactForm {
    Handler compact;
    CompactLayout layout;
};

::Common::unordered_map<Handler, CompactForm>& CompactForms() {
    static ::Common::unordered_map<Handler, CompactForm> forms;
    return forms;
}

bool Pack(const Op& op, OpC& out) {
    const auto it = CompactForms().find(op.fn);
    if (it == CompactForms().end()) {
        return false;
    }
    const CompactForm& form = it->second;
    std::memset(&out, 0, sizeof(out));
    out.fn = form.compact;
    switch (form.layout) {
    case CompactLayout::DABCNoImm:
        if (op.imm != 0) {
            return false;
        }
        [[fallthrough]];
    case CompactLayout::DABC: {
        if (!FitsU16(op.d) || !FitsU16(op.a) || !FitsU16(op.b) || !FitsU16(op.c)) {
            return false;
        }
        out.d = static_cast<u16>(op.d);
        out.a = static_cast<u16>(op.a);
        out.b = static_cast<u16>(op.b);
        out.c = static_cast<u16>(op.c);
        return true;
    }
    case CompactLayout::DAImm:
    case CompactLayout::DAImmTrunc: {
        const s64 imm = form.layout == CompactLayout::DAImm ? static_cast<s64>(op.imm) : static_cast<s32>(static_cast<u32>(op.imm));
        if (!FitsU16(op.d) || !FitsU16(op.a) || op.b != 0 || op.c != 0 || !FitsS32(imm)) {
            return false;
        }
        out.d = static_cast<u16>(op.d);
        out.a = static_cast<u16>(op.a);
        out.imm = static_cast<s32>(imm);
        return true;
    }
    case CompactLayout::ABImm: {
        if (op.d != 0 || !FitsU16(op.a) || !FitsU16(op.b) || op.c != 0 || !FitsS32(static_cast<s64>(op.imm))) {
            return false;
        }
        out.d = static_cast<u16>(op.b);
        out.a = static_cast<u16>(op.a);
        out.imm = static_cast<s32>(static_cast<s64>(op.imm));
        return true;
    }
    case CompactLayout::MemReadFollow:
    case CompactLayout::MemWriteFollow:
    case CompactLayout::MemReadIndexed:
    case CompactLayout::MemWriteIndexed: {
        const bool write = form.layout == CompactLayout::MemWriteFollow || form.layout == CompactLayout::MemWriteIndexed;
        const bool read_index = form.layout == CompactLayout::MemReadIndexed;
        const Off value = write ? op.b : op.d;
        const Off c = read_index ? op.b : op.c;
        const s64 e = static_cast<s64>(op.imm);
        if (!FitsU16(value) || !FitsU16(op.a) || !FitsU16(c) || (write ? op.d : read_index ? op.c : op.b) != 0 || e != static_cast<s16>(e)) {
            return false;
        }
        auto& m = reinterpret_cast<OpCM&>(out);
        m.d = static_cast<u16>(value);
        m.a = static_cast<u16>(op.a);
        m.c = static_cast<u16>(c);
        m.e = static_cast<s16>(e);
        return true;
    }
    case CompactLayout::DABE: {
        if (!FitsU16(op.d) || !FitsU16(op.a) || !FitsU16(op.b) || op.c != 0 || !FitsU16(op.e)) {
            return false;
        }
        auto& c = reinterpret_cast<OpCE&>(out);
        c.d = static_cast<u16>(op.d);
        c.a = static_cast<u16>(op.a);
        c.b = static_cast<u16>(op.b);
        c.e = static_cast<u16>(op.e);
        return true;
    }
    case CompactLayout::DEBC: {
        if (!FitsU16(op.d) || op.a != 0 || !FitsU16(op.b) || !FitsU16(op.c) || !FitsU16(op.e)) {
            return false;
        }
        auto& c = reinterpret_cast<OpCEa&>(out);
        c.d = static_cast<u16>(op.d);
        c.e = static_cast<u16>(op.e);
        c.b = static_cast<u16>(op.b);
        c.c = static_cast<u16>(op.c);
        return true;
    }
    case CompactLayout::EW: {
        if (!FitsU16(op.e) || !FitsS32(static_cast<s64>(op.w[0])) || op.w[1] != 0) {
            return false;
        }
        auto& c = reinterpret_cast<OpCW&>(out);
        c.e = static_cast<u16>(op.e);
        c.w[0] = static_cast<s32>(static_cast<s64>(op.w[0]));
        return true;
    }
    }
    return false;
}

bool IsLinkHandler(Handler fn) {
    return fn == T_LinkBlockTicks || fn == T_LinkBlockHalt || fn == T_LinkBlockFast || fn == T_A32LinkBlockTicks
        || fn == T_A32LinkBlockHalt || fn == T_A32LinkBlockFast || fn == H_PushRSB;
}

bool PackExit(const Op* op, bool acc, bool a32, CompactExit& out) {
    std::memset(&out.record, 0, sizeof(out.record));
    if (op->fn == T_IfLinks) {
        out.record.fn = T_IfCompact;
        out.record.a = static_cast<u16>(op->a);
        out.links = {2, 1};
        out.num_links = 2;
        out.covered = 3;
        return true;
    }
    const bool call = op->fn == T_Call<true>;
    if (call || op->fn == H_SetLinkPushRSB<true>) {
        const u64 location = LinkOf(op + 1)->location;
        if (op->w[0] != (a32 ? ReturnAddress<true>(location) : ReturnAddress<false>(location))) {
            return false;
        }
        out.record.fn = a32 ? (call ? H_CompactCall<true, true> : H_CompactCall<false, true>)
                            : (call ? H_CompactCall<true, false> : H_CompactCall<false, false>);
        out.record.d = static_cast<u16>(RegOffset(static_cast<std::size_t>(op->e)));
        out.links = {1, 2};
        out.num_links = call ? 2 : 1;
        out.covered = 1 + out.num_links;
        return true;
    }
    if (op->fn == T_A32Return || op->fn == T_A32Jump) {
        if (!FitsU16(op->a) || !FitsS32(static_cast<s64>(op->imm))) {
            return false;
        }
        out.record.fn = op->fn == T_A32Return ? T_A32Return_T<OpC> : T_A32Jump_T<OpC>;
        out.record.a = static_cast<u16>(op->a);
        out.record.imm = static_cast<s32>(op->imm);
        out.covered = 2;
        return true;
    }
    if (op->fn == T_SetPCPopRSB64 || op->fn == T_SetPCDispatch64) {
        if (!FitsU16(op->a)) {
            return false;
        }
        out.record.fn = op->fn == T_SetPCPopRSB64 ? T_SetPCPopRSB64_T<OpC> : T_SetPCDispatch64_T<OpC>;
        out.record.a = static_cast<u16>(op->a);
        out.covered = 2;
        return true;
    }
    return PackTestExit(op, acc, out) || PackCompareExit(op, acc, out) || PackCheckBitExit(op, out);
}

}

namespace {

struct AccForm {
    Handler acc_a;
    bool commutative;
    bool produces;
};

::Common::unordered_map<Handler, AccForm>& AccForms() {
    static ::Common::unordered_map<Handler, AccForm> forms;
    return forms;
}

}

void RegisterAccForm(Handler full, Handler acc_a, bool commutative, bool produces) {
    static std::mutex m;
    std::lock_guard lock{m};
    if (!AccForms().contains(full)) {
        AccForms().emplace(full, AccForm{acc_a, commutative, produces});
        if (acc_a && produces) {
            AccForms().emplace(acc_a, AccForm{nullptr, false, true});
        }
    }
}

void RegisterCompactForm(Handler full, Handler compact, CompactLayout layout) {
    static std::mutex m;
    std::lock_guard lock{m};
    if (!CompactForms().contains(full)) {
        CompactForms().emplace(full, CompactForm{compact, layout});
    }
}

Engine::Engine(const A64::UserConfig& conf_, const A32::UserConfig* a32)
        : conf{conf_}
        , a32_conf{a32}
        , cache{CodeCache::Acquire(conf_, sizeof(State) + 64 + max_temps * sizeof(Slot))}
        , frame{cache->MapFrame()}
        , state{new (frame) State{}}
        , ir_block{IR::LocationDescriptor{0}}
        , lower{conf, *this, discard_slot, max_temps}
        , fast_cache{std::make_unique<FastEntry[]>(fast_cache_size)} {
    lower_table[static_cast<std::size_t>(IR::Opcode::Void)] = LowerVoid;
    lower_table[static_cast<std::size_t>(IR::Opcode::Identity)] = LowerIdentity;
    lower_table[static_cast<std::size_t>(IR::Opcode::Breakpoint)] = LowerBreakpoint;
    lower_table[static_cast<std::size_t>(IR::Opcode::PushRSB)] = LowerPushRSB;
    RegisterDataProcessing(lower_table.data());
    RegisterA32(lower_table.data());
    RegisterPacked(lower_table.data());
    RegisterA64(lower_table.data());
    RegisterMemory(lower_table.data());
    RegisterFloatingPoint(lower_table.data());
    RegisterVector(lower_table.data());
    RegisterVectorFloatingPoint(lower_table.data());
    RegisterSaturation(lower_table.data());
    RegisterCrypto(lower_table.data());

    State& s = *state;
    s.engine = this;
    s.fast_cache = fast_cache.get();
    s.cb = conf.callbacks;
    s.conf = &conf;
    s.cycle_counting = conf.enable_cycle_counting;
    s.check_halt_on_memory_access = conf.check_halt_on_memory_access;
    s.page_table = conf.page_table;
    s.page_table_index_bits = conf.page_table_address_space_bits - 12;
    s.page_table_unused_top_bits = 64 - conf.page_table_address_space_bits;
    s.page_table_log2_stride = conf.page_table_log2_stride;
    s.page_table_pointer_mask = conf.page_table_pointer_mask;
    s.page_table_marked_mask = conf.page_table_marked_bit ? (u64(1) << *conf.page_table_marked_bit) : 0;
    s.page_table_has_sign_extension = conf.page_table_sign_extension.has_value();
    s.page_table_sign_extension = conf.page_table_sign_extension.value_or(0);
    s.page_table_silent_mirror = conf.silently_mirror_page_table;
    s.page_table_absolute_offset = conf.absolute_offset_page_table;
    s.detect_misaligned = conf.detect_misaligned_access_via_page_table;
    s.misaligned_only_on_page_boundary = conf.only_detect_misalignment_via_page_table_on_page_boundary;
    s.fastmem_base = conf.fastmem_pointer ? reinterpret_cast<u8*>(*conf.fastmem_pointer) : nullptr;
    s.fastmem_address_space_bits = conf.fastmem_address_space_bits;
    s.fastmem_mirror = conf.silently_mirror_fastmem;
    s.tpidr_el0 = conf.tpidr_el0;
    s.tpidrro_el0 = conf.tpidrro_el0;
    s.poll.enabled = conf.sleep_in_counter_polls && !conf.enable_cycle_counting;
    s.poll.paced = s.poll.enabled && conf.paced_counter_sleeps;
    if (a32_conf) {
        s.a32 = true;
        s.a32_conf = a32_conf;
    }

    for (std::size_t i = 0; i < fast_cache_size; i++) {
        fast_cache[i] = FastEntry{~u64(0), nullptr};
    }
    participant.state = state;
    cache->Register(participant);
    if (s.poll.enabled) {
        loop_wait.emplace(s);
    }
    if (conf.sample_guest_blocks) {
        sampler.emplace(s);
    }
}

Engine::~Engine() {
    loop_wait.reset();
    sampler.reset();
    cache->Unregister(participant);
    state->~State();
    cache->UnmapFrame(frame);
}

Block* Engine::Find(u64 location) const {
    FastEntry& e = fast_cache[FastIndex(location)];
    if (e.location == location) {
        return e.block;
    }
    Block* const b = cache->Lookup(location);
    if (b) {
        e = FastEntry{location, b};
    }
    return b;
}

Block* Engine::ResolveLink(LinkData* link) {
    Block* const b = Find(link->location);
    if (b) {
        cache->Link(link, b);
    }
    return b;
}

Block* Engine::GetOrCompile(IR::LocationDescriptor location) {
    if (Block* b = Find(location.Value())) {
        return b;
    }
    return Compile(location);
}

void Engine::ForgetInvalidBlocks() {
    for (std::size_t i = 0; i < fast_cache_size; i++) {
        if (fast_cache[i].block && !__atomic_load_n(&fast_cache[i].block->valid, __ATOMIC_RELAXED)) {
            fast_cache[i] = FastEntry{~u64(0), nullptr};
        }
    }
}

void Engine::ForgetBlocks() {
    for (std::size_t i = 0; i < fast_cache_size; i++) {
        fast_cache[i] = FastEntry{~u64(0), nullptr};
    }
    ResetRSB();
}

Block* Engine::Compile(IR::LocationDescriptor location) {
    constexpr std::size_t constants_reserve = 2048;
    while (true) {
        const u64 invalidation_count = cache->InvalidationCount();
        ir_block.Reset(location);
        Translate(ir_block, location);

        std::size_t need = constants_reserve;
        u32 base = 0;
        std::size_t constants_size = 0;
        while (true) {
            if (cache->Reserve(participant, chunk, need)) {
                ForgetBlocks();
            }
            base = chunk.cursor;
            constants_size = Build(ir_block, cache->ConstantsBase() + static_cast<Off>(base));
            if (constants_size <= chunk.end - base) {
                break;
            }
            need = constants_size;
        }
        if (constants_size) {
            std::memcpy(frame + cache->ConstantsBase() + base, lower.constants.data(), constants_size);
        }
        chunk.cursor = static_cast<u32>(base + constants_size);

        bool mine = false;
        Block* const b = cache->Publish(prepared, chunk, invalidation_count, &mine);
        if (!mine) {
            chunk.cursor = base;
        }
        if (b) {
            fast_cache[FastIndex(location.Value())] = FastEntry{location.Value(), b};
            if (mine) {
                stats.blocks_compiled++;
            }
            return b;
        }
        chunk = CodeCache::ConstantChunk{};
    }
}

void Engine::Translate(IR::Block& block, IR::LocationDescriptor location) {
    if (a32_conf) {
        A32::Translate(block, A32::LocationDescriptor{location}, *a32_conf);
        Optimization::Optimize(block, *a32_conf, {});
        RewriteA32Block(block);
        if (!a32_conf->check_halt_on_memory_access) {
            SinkBaseUpdates(block);
        }
        return;
    }
    A64::Translate(block, A64::LocationDescriptor{location}, conf);
    Optimization::Optimize(block, conf, {});
}

u64 Engine::GuestPC(IR::LocationDescriptor location) const {
    return a32_conf ? A32::LocationDescriptor{location}.PC() : A64::LocationDescriptor{location}.PC();
}

u64 Engine::ExitValue(IR::LocationDescriptor location) const {
    return a32_conf ? A32ExitLocation(*a32_conf, location) : A64::LocationDescriptor{location}.PC();
}

bool Engine::UpperChanges(IR::LocationDescriptor next) const {
    return a32_conf && (ExitValue(next) >> 32) != (ExitValue(lowering_location) >> 32);
}

bool Engine::SingleStepping(IR::LocationDescriptor location) const {
    return a32_conf ? A32::LocationDescriptor{location}.SingleStepping() : A64::LocationDescriptor{location}.SingleStepping();
}

void Engine::LowerLeafTerminal(const IR::Term::LeafTerminal& term, bool single_step) {
    const bool linking = conf.HasOptimization(OptimizationFlag::BlockLinking) && !single_step;
    if (std::holds_alternative<IR::Term::ReturnToDispatch>(term) || std::holds_alternative<IR::Term::FastDispatchHint>(term)) {
        lower.Emit(single_step ? T_Return : T_Dispatch);
    } else if (const auto* link = std::get_if<IR::Term::LinkBlock>(&term)) {
        const bool upper = UpperChanges(link->next);
        Op& op = lower.Emit(!linking                     ? T_SetPCReturn
                            : conf.enable_cycle_counting ? (upper ? T_A32LinkBlockTicks : T_LinkBlockTicks)
                                                         : (upper ? T_A32LinkBlockHalt : T_LinkBlockHalt));
        op.w[0] = ExitValue(link->next);
        op.w[1] = link->next.Value();
        op.imm = 0;
    } else if (const auto* fast = std::get_if<IR::Term::LinkBlockFast>(&term)) {
        Op& op = lower.Emit(!linking ? T_SetPCReturn : UpperChanges(fast->next) ? T_A32LinkBlockFast : T_LinkBlockFast);
        op.w[0] = ExitValue(fast->next);
        op.w[1] = fast->next.Value();
        op.imm = 0;
    } else if (std::holds_alternative<IR::Term::PopRSBHint>(term)) {
        const bool rsb = conf.HasOptimization(OptimizationFlag::ReturnStackBuffer) && !single_step;
        lower.Emit(rsb ? T_PopRSB : single_step ? T_Return : T_Dispatch);
    } else {
        UNREACHABLE();
    }
}

void Engine::LowerTerminal(const IR::Term::Terminal& term, bool single_step) {
    if (const auto* leaf = std::get_if<IR::Term::LeafTerminal>(&term)) {
        LowerLeafTerminal(*leaf, single_step);
    } else if (const auto* if_ = std::get_if<IR::Term::If>(&term)) {
        Op& op = lower.Emit(T_If);
        op.a = CondMask(if_->if_);
        LowerLeafTerminal(if_->else_, single_step);
        LowerLeafTerminal(if_->then_, single_step);
    } else if (const auto* check_bit = std::get_if<IR::Term::CheckBit>(&term)) {
        lower.Emit(T_CheckBit);
        LowerLeafTerminal(check_bit->then_, single_step);
        LowerLeafTerminal(check_bit->else_, single_step);
    } else if (const auto* check_halt = std::get_if<IR::Term::CheckHalt>(&term)) {
        lower.Emit(T_CheckHalt);
        LowerLeafTerminal(check_halt->else_, single_step);
    } else {
        UNREACHABLE();
    }
}

namespace {

bool IsStackAddress(IR::Value address, bool a32) {
    while (!address.IsImmediate()) {
        const IR::Inst* const inst = address.GetInst();
        switch (inst->GetOpcode()) {
        case IR::Opcode::Identity:
            address = inst->GetArg(0);
            break;
        case IR::Opcode::Add32:
        case IR::Opcode::Add64:
        case IR::Opcode::Sub32:
        case IR::Opcode::Sub64:
            if (!inst->GetArg(1).IsImmediate()) {
                return false;
            }
            address = inst->GetArg(0);
            break;
        case IR::Opcode::A64GetSP:
            return true;
        case IR::Opcode::A64GetX: {
            const A64::Reg reg = inst->GetArg(0).GetA64RegRef();
            return a32 ? reg == A64::Reg::R13 || reg == A64::Reg::R11 || reg == A64::Reg::R7 : reg == A64::Reg::R29;
        }
        default:
            return false;
        }
    }
    return false;
}

std::optional<IR::Term::LinkBlock> BranchOf(const IR::Block& block) {
    for (const auto& inst : block.instructions) {
        if (inst.GetOpcode() != IR::Opcode::Void) {
            return std::nullopt;
        }
    }
    const IR::Term::Terminal terminal = block.GetTerminal();
    const auto* leaf = std::get_if<IR::Term::LeafTerminal>(&terminal);
    const auto* link = leaf ? std::get_if<IR::Term::LinkBlock>(leaf) : nullptr;
    return link ? std::optional{*link} : std::nullopt;
}

}

std::optional<CopyLoop> Engine::CopyLoopAt(u64 pc) const {
    std::array<u32, max_copy_loop_words> words;
    std::size_t count = 0;
    while (count < words.size()) {
        const std::optional<u32> word = conf.callbacks->MemoryReadCode(pc + count * sizeof(u32));
        if (!word) {
            break;
        }
        words[count++] = *word;
    }
    return MatchCopyLoop(std::span{words}.first(count));
}

std::optional<FloatLoop> Engine::FloatLoopAt(u64 pc) const {
    std::array<u32, max_float_loop_words> words;
    std::size_t count = 0;
    while (count < words.size()) {
        const std::optional<u32> word = conf.callbacks->MemoryReadCode(pc + count * sizeof(u32));
        if (!word) {
            break;
        }
        words[count++] = *word;
    }
    return MatchFloatLoop(std::span{words}.first(count));
}

std::size_t Engine::Build(IR::Block& ir, Off constants_base) {
    const bool single_step = SingleStepping(ir.Location());

    lower.Reset(ir, constants_base, !conf.check_halt_on_memory_access,
                !conf.check_halt_on_memory_access && UsesFastPageTable(conf));

    std::size_t cond_index = SIZE_MAX;
    if (ir.GetCondition() != IR::Cond::AL) {
        ASSERT(ir.HasConditionFailedLocation());
        cond_index = lower.NumOps();
        Op& op = lower.Emit(H_BlockCond);
        op.a = CondMask(ir.GetCondition());
    }

    const bool allow_aliases = !conf.check_halt_on_memory_access;
    const bool fuse_addresses = allow_aliases && UsesFastPageTable(conf);
    const bool chaining = conf.HasOptimization(OptimizationFlag::BlockLinking) && !single_step && !conf.enable_cycle_counting;
    std::size_t copy_loop_length = 0;
    if (conf.native_copy_loops && !a32_conf && chaining && fuse_addresses && cond_index == SIZE_MAX) {
        if (const auto loop = CopyLoopAt(GuestPC(ir.Location()))) {
            copy_loop_length = loop->length;
            Op& op = lower.Emit(loop->fn);
            op.a = loop->source;
            op.d = loop->target;
            op.b = loop->count;
            op.c = loop->value;
        }
    }
    if (copy_loop_length == 0 && conf.native_float_loops && !a32_conf && chaining && fuse_addresses && cond_index == SIZE_MAX) {
        if (const auto loop = FloatLoopAt(GuestPC(ir.Location()))) {
            copy_loop_length = loop->length;
            Op& op = lower.Emit(loop->fn);
            op.a = loop->a;
            op.b = loop->b;
            op.c = loop->c;
            op.d = loop->d;
        }
    }
    build_ranges.clear();
    u64 guest_instructions = 0;
    u64 stores = 0;

    IR::Block* current = &ir;
    std::size_t chained = 0;
    std::optional<IR::Term::Terminal> exit;
    lowering_location = ir.Location();
    while (true) {
        for (auto& inst : current->instructions) {
            if (IR::IsMemoryWrite(inst.GetOpcode()) && !IsStackAddress(inst.GetArg(1), a32_conf != nullptr)) {
                stores++;
            }
            if (lower.IsSkipped(&inst)) {
                lower.BindSkipped(&inst);
            } else if (inst.GetOpcode() == IR::Opcode::GetNZFromOp && !lower.HasLocation(&inst)) {
                LowerNZFromResult(lower, &inst);
            } else if (!lower.IsPseudo(&inst)) {
                lower.BeginInst(&inst);
                const LowerFn fn = lower_table[static_cast<std::size_t>(inst.GetOpcode())];
                if (!fn) {
                    LowerUnimplemented(&inst);
                }
                fn(lower, &inst);
                if (lower.HasNarrowResult(&inst)) {
                    Op& op = lower.OpAt(lower.NumOps() - 1);
                    op.fn = NarrowForm(op.fn);
                }
            }
            lower.EndInst(&inst);
        }
        build_ranges.emplace_back(GuestPC(current->Location()), GuestPC(current->EndLocation()));
        guest_instructions += current->CycleCount();

        if (conf.enable_cycle_counting && current->CycleCount() != 0) {
            lower.Emit(H_SubTicks).imm = current->CycleCount();
        }

        const IR::Term::Terminal terminal = current->GetTerminal();
        const auto* leaf = std::get_if<IR::Term::LeafTerminal>(&terminal);
        const auto* link = leaf ? std::get_if<IR::Term::LinkBlock>(leaf) : nullptr;
        const auto* fast = leaf ? std::get_if<IR::Term::LinkBlockFast>(leaf) : nullptr;
        if (!chaining || (!link && !fast)) {
            break;
        }
        const bool full = chained == max_chained || lower.NumOps() > 384;
        const IR::LocationDescriptor next = link ? link->next : fast->next;
        bool seen = next == ir.Location();
        for (std::size_t i = 0; i < chained; i++) {
            seen = seen || next == chain_blocks[i]->Location();
        }
        if (seen) {
            break;
        }
        if (!chain_blocks[chained]) {
            chain_blocks[chained] = std::make_unique<IR::Block>(next);
        } else {
            chain_blocks[chained]->Reset(next);
        }
        IR::Block& nb = *chain_blocks[chained];
        Translate(nb, next);
        const auto enter = [&](IR::LocationDescriptor location) {
            if (link || UpperChanges(location)) {
                Op& op = lower.Emit(!UpperChanges(location) ? T_ContinueHalt : link ? T_A32ContinueHalt : T_A32SetLocation);
                op.w[1] = ExitValue(location);
            }
        };
        if (nb.GetCondition() != IR::Cond::AL) {
            if (const auto taken = BranchOf(nb)) {
                enter(next);
                lowering_location = next;
                exit = IR::Term::If{nb.GetCondition(), *taken, IR::Term::LinkBlock{nb.ConditionFailedLocation()}};
                build_ranges.emplace_back(GuestPC(nb.Location()), GuestPC(nb.EndLocation()));
                guest_instructions += nb.CycleCount();
                stats.blocks_chained++;
            }
            break;
        }
        if (full) {
            break;
        }
        enter(next);
        lower.Continue(nb, allow_aliases, fuse_addresses);
        current = &nb;
        lowering_location = nb.Location();
        chained++;
        stats.blocks_chained++;
    }

    if (copy_loop_length != 0) {
        ASSERT(guest_instructions == copy_loop_length);
        lower.OpAt(0).imm = guest_instructions | (stores << store_count_shift);
    }

    if (lower.NumOps() > 1) {
        if (a32_conf && fuse_addresses && UsesFastA32Layout(conf)) {
            FuseRegisterRuns(&lower.OpAt(0), lower.NumOps());
        }
        stats.memory_pairs_fused += FuseMemoryPairs(&lower.OpAt(0), lower.NumOps());
    }

    const std::size_t terminal_index = lower.NumOps();
    LowerTerminal(exit ? *exit : current->GetTerminal(), single_step);

    if (terminal_index > 0 && lower.OpAt(terminal_index).fn == T_If) {
        if (terminal_index > 1 && lower.OpAt(terminal_index - 1).fn == H_SubTicks && terminal_index - 2 != cond_index
            && (FlagsThenBranch(lower.OpAt(terminal_index - 2).fn) || CompareThenBranch(lower.OpAt(terminal_index - 2).fn))) {
            std::swap(lower.OpAt(terminal_index - 1), lower.OpAt(terminal_index - 2));
        }
        constexpr Off guest_nzcv = static_cast<Off>(offsetof(State, cpsr_nzcv));
        Op& producer = lower.OpAt(terminal_index - 1);
        Handler fused = nullptr;
        if (const Handler flags = FlagsThenBranch(producer.fn); flags && producer.e == guest_nzcv) {
            fused = flags;
        } else if (const Handler compare = CompareThenBranch(producer.fn); compare && producer.d == guest_nzcv) {
            fused = compare;
        }
        if (fused && terminal_index - 1 != cond_index) {
            producer.fn = fused;
            producer.f = static_cast<u16>(lower.OpAt(terminal_index).a);
            stats.branches_fused++;
        }
    }

    if (terminal_index > 1 && lower.OpAt(terminal_index).fn == T_CheckBit) {
        const auto movable = [&](std::size_t i) { return i != cond_index && i < terminal_index; };
        if (lower.OpAt(terminal_index - 1).fn == H_SubTicks && terminal_index > 2 && movable(terminal_index - 2)
            && SetCheckBitThenBranch(lower.OpAt(terminal_index - 2).fn)) {
            std::swap(lower.OpAt(terminal_index - 1), lower.OpAt(terminal_index - 2));
            if (terminal_index > 3 && movable(terminal_index - 3) && TestThenBranch(lower.OpAt(terminal_index - 3).fn)) {
                std::swap(lower.OpAt(terminal_index - 2), lower.OpAt(terminal_index - 3));
            }
        }
        Op& set = lower.OpAt(terminal_index - 1);
        if (const Handler fused = SetCheckBitThenBranch(set.fn); fused && movable(terminal_index - 1)) {
            set.fn = fused;
            stats.branches_fused++;
            if (terminal_index > 2 && movable(terminal_index - 2)) {
                Op& test = lower.OpAt(terminal_index - 2);
                if (const Handler fused_test = TestThenBranch(test.fn); fused_test && test.d == set.a && test.d > lower.Discard()) {
                    test.fn = fused_test;
                }
            }
        }
    }

    if (cond_index != SIZE_MAX) {
        lower.OpAt(cond_index).imm = lower.NumOps() - cond_index;
        if (conf.enable_cycle_counting && ir.ConditionFailedCycleCount() != 0) {
            lower.Emit(H_SubTicks).imm = ir.ConditionFailedCycleCount();
        }
        lowering_location = ir.Location();
        LowerLeafTerminal(IR::Term::LinkBlock{ir.ConditionFailedLocation()}, single_step);
    }

    for (std::size_t i = 0; a32_conf && i + 1 < lower.NumOps(); i++) {
        if (lower.OpAt(i).fn != H_PushRSB) {
            continue;
        }
        const bool indirect = IsA32BranchExchange(lower.OpAt(i + 1).fn) && i + 2 < lower.NumOps()
                           && lower.OpAt(i + 1).a != RegOffset(static_cast<std::size_t>(A64::Reg::R14));
        const std::size_t set = indirect ? i + 2 : i + 1;
        if (IsSetXImm(lower.OpAt(set).fn) && lower.OpAt(set).e == static_cast<Off>(A64::Reg::R14)) {
            std::rotate(&lower.OpAt(i), &lower.OpAt(set), &lower.OpAt(set) + 1);
        }
    }

    for (std::size_t i = 0; i + 1 < lower.NumOps(); i++) {
        const Handler set = lower.OpAt(i).fn;
        if (i != cond_index && (IsSetX(set) || IsSetXImm(set)) && lower.OpAt(i + 1).fn == H_PushRSB) {
            const bool links = i + 2 < lower.NumOps() && lower.OpAt(i + 2).fn == T_LinkBlockHalt;
            if (IsSetXImm(set)) {
                lower.OpAt(i).fn = links ? T_Call<true> : H_SetLinkPushRSB<true>;
            } else {
                lower.OpAt(i).fn = links ? T_Call<false> : H_SetLinkPushRSB<false>;
            }
        }
    }

    if (terminal_index > 1 && lower.OpAt(terminal_index - 1).fn == H_SubTicks && terminal_index - 2 != cond_index
        && IsSetPC(lower.OpAt(terminal_index - 2).fn)) {
        std::swap(lower.OpAt(terminal_index - 1), lower.OpAt(terminal_index - 2));
    }
    if (terminal_index > 0 && terminal_index - 1 != cond_index && IsSetPC(lower.OpAt(terminal_index - 1).fn)) {
        const Handler term = lower.OpAt(terminal_index).fn;
        const bool plain_a64 = !a32_conf && !conf.enable_cycle_counting;
        if (term == T_PopRSB || term == T_Dispatch) {
            lower.OpAt(terminal_index - 1).fn = term == T_PopRSB ? (plain_a64 ? T_SetPCPopRSB64 : T_SetPCPopRSB)
                                                                 : (plain_a64 ? T_SetPCDispatch64 : T_SetPCDispatch);
        }
    }

    if (terminal_index > 0 && terminal_index - 1 != cond_index && !conf.enable_cycle_counting && IsA32BranchExchange(lower.OpAt(terminal_index - 1).fn)) {
        const Handler term = lower.OpAt(terminal_index).fn;
        if (term == T_PopRSB || term == T_Dispatch) {
            lower.OpAt(terminal_index - 1).fn = term == T_PopRSB ? T_A32Return : T_A32Jump;
        }
    }

    for (std::size_t i = 0; i + 2 < lower.NumOps(); i++) {
        Op& term = lower.OpAt(i);
        if ((term.fn == T_If || term.fn == T_CheckBit) && lower.OpAt(i + 1).fn == T_LinkBlockHalt
            && lower.OpAt(i + 2).fn == T_LinkBlockHalt) {
            term.fn = term.fn == T_If ? T_IfLinks : T_CheckBitLinks;
        }
    }

    std::size_t fused_at = SIZE_MAX;
    std::size_t fused_links = 0;
    for (std::size_t i = 0; i < lower.NumOps(); i++) {
        std::size_t first = 0;
        if (const Handler links = BranchThenLinks(lower.OpAt(i).fn, first);
            links && i + first + 1 < lower.NumOps() && lower.OpAt(i + first).fn == T_LinkBlockHalt
            && lower.OpAt(i + first + 1).fn == T_LinkBlockHalt) {
            lower.OpAt(i).fn = links;
            fused_at = i;
            fused_links = first;
            break;
        }
    }

    const std::size_t num_ops = lower.NumOps();
    stats.records += num_ops;
    stats.register_accesses_elided += lower.ElidedCount();
    for (auto& inst : ir.instructions) {
        stats.ir_instructions++;
        bool is_write = false;
        if (RegisterLocation(inst, is_write)) {
            stats.register_accesses++;
        }
    }
    const auto passes_result = [&](std::size_t i) {
        const auto form = AccForms().find(lower.OpAt(i).fn);
        return form != AccForms().end() && form->second.produces && lower.OpAt(i).d != lower.Discard();
    };
    for (std::size_t i = 1; i < num_ops; i++) {
        const Op& prev = lower.OpAt(i - 1);
        Op& op = lower.OpAt(i);
        if (!passes_result(i - 1)) {
            continue;
        }
        const auto consumer = AccForms().find(op.fn);
        if (consumer == AccForms().end() || !consumer->second.acc_a) {
            continue;
        }
        if (WritesSingleRegister(prev.fn) && !ReadsSingles(op.fn)) {
            continue;
        }
        if (op.a != prev.d && consumer->second.commutative && op.b == prev.d) {
            std::swap(op.a, op.b);
        }
        if (op.a == prev.d) {
            op.fn = consumer->second.acc_a;
        }
    }

    record_bytes.resize(num_ops + 1);
    record_starts.clear();
    link_offsets.clear();
    lower.packed.clear();
    lower.packed.reserve(num_ops * 2);
    const auto stream_bytes = [&] { return lower.packed.size() * sizeof(OpC); };
    for (std::size_t i = 0; i < num_ops; i++) {
        record_bytes[i] = stream_bytes();
        const Op& op = lower.OpAt(i);
        const bool before_fused_links = i > fused_at && i < fused_at + fused_links;
        CompactExit exit;
        if (!before_fused_links && PackExit(&op, i > 0 && passes_result(i - 1) && lower.OpAt(i - 1).d == op.a, a32_conf != nullptr, exit)) {
            record_starts.push_back(stream_bytes());
            lower.packed.push_back(exit.record);
            for (u32 n = 0; n < exit.num_links; n++) {
                link_offsets.push_back(stream_bytes());
                const LinkData link{LinkOf(&op + exit.links[n])->location, 0};
                lower.packed.push_back(std::bit_cast<OpC>(link));
            }
            for (u32 n = 1; n < exit.covered; n++) {
                record_bytes[++i] = stream_bytes();
            }
            continue;
        }
        if (OpC run; const u32 covered = PackRegisterRun(&op, run)) {
            record_starts.push_back(stream_bytes());
            lower.packed.push_back(run);
            for (u32 n = 1; n < covered; n++) {
                record_bytes[++i] = stream_bytes();
            }
            continue;
        }
        Op pair;
        bool is_full = false;
        if (PackPair(&op, pair, is_full)) {
            const OpC* const halves = reinterpret_cast<const OpC*>(&pair);
            record_starts.push_back(stream_bytes());
            lower.packed.insert(lower.packed.end(), halves, halves + (is_full ? 2 : 1));
            record_bytes[++i] = stream_bytes();
            continue;
        }
        OpC compact;
        const bool link = IsLinkHandler(op.fn);
        record_starts.push_back(stream_bytes());
        if (!link && Pack(op, compact)) {
            lower.packed.push_back(compact);
        } else {
            if (link) {
                link_offsets.push_back(stream_bytes() + offsetof(Op, w) + sizeof(u64));
            }
            const OpC* const halves = reinterpret_cast<const OpC*>(&op);
            lower.packed.push_back(halves[0]);
            lower.packed.push_back(halves[1]);
        }
    }
    record_bytes[num_ops] = stream_bytes();
    if (conf.fused_pairs) {
        u8* const stream = reinterpret_cast<u8*>(lower.packed.data());
        const auto& fused = FusedPairs();
        const std::size_t count = record_starts.size();
        fused_choices.resize(count);
        for (std::size_t i = count; i-- > 0;) {
            OpC* const record = reinterpret_cast<OpC*>(stream + record_starts[i]);
            FusedChoices& here = fused_choices[i];
            here.fn[0] = record->fn;
            here.covers[0] = 1;
            here.size = 1;
            const auto it = fused.find(record->fn);
            if (it == fused.end() || i + 1 == count || record_starts[i] + it->second.bytes != record_starts[i + 1]) {
                continue;
            }
            const FusedChoices& next = fused_choices[i + 1];
            std::size_t best = 0;
            for (const auto& [second, combined] : it->second.pairs) {
                for (std::size_t k = 0; k < next.size; k++) {
                    if (next.fn[k] != second) {
                        continue;
                    }
                    if (here.size < here.fn.size()) {
                        here.fn[here.size] = combined;
                        here.covers[here.size] = next.covers[k] + 1;
                        if (here.covers[here.size] > here.covers[best]) {
                            best = here.size;
                        }
                        here.size++;
                    }
                    break;
                }
            }
            record->fn = here.fn[best];
        }
    }
    if (cond_index != SIZE_MAX) {
        Op& cond = *reinterpret_cast<Op*>(reinterpret_cast<u8*>(lower.packed.data()) + record_bytes[cond_index]);
        cond.imm = record_bytes[cond_index + lower.OpAt(cond_index).imm] - record_bytes[cond_index];
    }
    prepared = CodeCache::Prepared{
        .location = ir.Location(),
        .counts = guest_instructions | (stores << store_count_shift),
        .ops = reinterpret_cast<const Op*>(lower.packed.data()),
        .num_ops = num_ops,
        .ops_bytes = record_bytes[num_ops],
        .link_ops = link_offsets.data(),
        .num_link_ops = link_offsets.size(),
        .ranges = build_ranges.data(),
        .num_ranges = build_ranges.size(),
    };
    return lower.constants.size() * sizeof(Slot);
}

void Engine::ResetRSB() {
    for (auto& e : state->rsb) {
        e = RSBEntry{~u64(0), nullptr};
    }
}

void Engine::ClearCache() {
    cache->InvalidateAll();
    ForgetBlocks();
    stats.cache_clears++;
}

void Engine::InvalidateCacheRanges(const boost::icl::interval_set<u64>& ranges) {
    cache->InvalidateRanges(ranges);
    invalidated_since_run = true;
}

HaltReason Engine::Execute(volatile u32* halt_reason, bool single_step) {
    State& s = *state;
    const Frame frame_base{frame};
    ASSERT(halt_reason == &s.halt_word);
    s.halt_reason = halt_reason;
    Atomic::And(halt_reason, ~internal_requests);
    if (cache->Online(participant)) {
        ForgetBlocks();
    } else if (invalidated_since_run) {
        ForgetInvalidBlocks();
    }
    invalidated_since_run = false;
    ResetRSB();
    s.poll.registers = 0;

    if (single_step) {
        s.cycles_to_run = 1;
        s.ticks = 1;
    } else if (s.cycle_counting) {
        s.cycles_to_run = s.cb->GetTicksRemaining();
        s.ticks = static_cast<s64>(s.cycles_to_run);
    }

    const u64 host_fpcr = ReadHostFPCR();
    WriteHostFPCR(s.fpcr);

    bool run = true;
    if (single_step) {
        u32 expected = Atomic::Load(halt_reason);
        while (true) {
            if ((expected & ~internal_requests) != 0) {
                run = false;
                break;
            }
            if (__atomic_compare_exchange_n(const_cast<u32*>(halt_reason), &expected, expected | static_cast<u32>(HaltReason::Step), false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                break;
            }
        }
    } else if ((Atomic::Load(halt_reason) & ~internal_requests) != 0) {
        run = false;
    }

    while (run) {
        if (cache->Quiesce(participant)) {
            ForgetBlocks();
        }
        IR::LocationDescriptor location = s.GetLocationDescriptor();
        if (single_step) {
            location = a32_conf ? IR::LocationDescriptor{A32::LocationDescriptor{location}.SetSingleStepping(true)}
                                : IR::LocationDescriptor{A64::LocationDescriptor{location}.SetSingleStepping(true)};
        }
        Block* const b = GetOrCompile(location);
        stats.dispatcher_entries++;

        WriteHostFPSR(0);
        __atomic_store_n(&s.executed_instructions, s.executed_instructions + b->counts, __ATOMIC_RELAXED);
        b->ops[0].fn(b->ops, frame_base, &s, 0);
        SpillFPSR(&s);

        u32 halt = Atomic::Load(halt_reason);
        if (halt & internal_requests) [[unlikely]] {
            Atomic::And(halt_reason, ~internal_requests);
            if ((halt & sample_request) && sampler) {
                sampler->Record(host_fpcr);
            }
            if ((halt & look_request) && !single_step && loop_wait) {
                if (const s64 ns = loop_wait->Step(); ns != 0) {
                    SleepUntilHalt(&s, ns);
                }
                if (loop_wait->Looking()) {
                    Atomic::Or(halt_reason, look_request);
                }
            }
            halt = Atomic::Load(halt_reason) & ~internal_requests;
        }
        if (halt != 0) {
            break;
        }
        if (s.cycle_counting && s.ticks <= 0) {
            break;
        }
    }

    if (s.cycle_counting) {
        s.cb->AddTicks(s.cycles_to_run - static_cast<u64>(s.ticks));
    }
    if (loop_wait) {
        loop_wait->Stop();
    }
    WriteHostFPCR(host_fpcr);
    cache->Offline(participant);

    return static_cast<HaltReason>(__atomic_exchange_n(const_cast<u32*>(halt_reason), 0u, __ATOMIC_ACQ_REL) & ~internal_requests);
}

HaltReason Engine::Run(volatile u32* halt_reason) {
    return Execute(halt_reason, false);
}

HaltReason Engine::Step(volatile u32* halt_reason) {
    return Execute(halt_reason, true);
}

namespace {

class InterpreterRunner final : public A64Runner {
public:
    explicit InterpreterRunner(const A64::UserConfig& conf)
            : engine{std::make_unique<Engine>(conf)}, halt_reason{engine->GetState().halt_word} {}

    HaltReason Run() override {
        ASSERT(!is_executing);
        PerformRequestedCacheInvalidation(static_cast<HaltReason>(Atomic::Load(&halt_reason)));
        is_executing = true;
        const HaltReason hr = engine->Run(&halt_reason);
        PerformRequestedCacheInvalidation(hr);
        is_executing = false;
        return hr;
    }

    HaltReason Step() override {
        ASSERT(!is_executing);
        PerformRequestedCacheInvalidation(static_cast<HaltReason>(Atomic::Load(&halt_reason)));
        is_executing = true;
        const HaltReason hr = engine->Step(&halt_reason);
        PerformRequestedCacheInvalidation(hr);
        is_executing = false;
        return hr;
    }

    void ClearCache() override {
        std::unique_lock lock{invalidation_mutex};
        invalidate_entire_cache = true;
        HaltExecution(HaltReason::CacheInvalidation);
    }

    void InvalidateCacheRange(std::uint64_t start_address, std::size_t length) override {
        std::unique_lock lock{invalidation_mutex};
        invalid_cache_ranges.add(boost::icl::discrete_interval<u64>::closed(start_address, start_address + length - 1));
        HaltExecution(HaltReason::CacheInvalidation);
    }

    void Reset() override {
        State& s = engine->GetState();
        s.reg = {};
        s.sp = 0;
        s.pc = 0;
        s.cpsr_nzcv = 0;
        s.vec = {};
        s.exclusive_state = 0;
        s.fpsr = 0;
        s.SetFpcr(0);
    }

    void HaltExecution(HaltReason hr) override {
        RequestHalt(&engine->GetState(), static_cast<u32>(hr));
    }

    void ClearHalt(HaltReason hr) override {
        Atomic::And(&halt_reason, ~static_cast<u32>(hr));
    }

    std::uint64_t PC() const override { return engine->GetState().pc; }
    void SetPC(std::uint64_t value) override { engine->GetState().pc = value; }
    std::uint64_t SP() const override { return engine->GetState().sp; }
    void SetSP(std::uint64_t value) override { engine->GetState().sp = value; }
    std::array<std::uint64_t, 31>& Regs() override { return engine->GetState().reg; }
    const std::array<std::uint64_t, 31>& Regs() const override { return engine->GetState().reg; }
    std::array<std::uint64_t, 64>& VecRegs() override { return engine->GetState().vec; }
    const std::array<std::uint64_t, 64>& VecRegs() const override { return engine->GetState().vec; }
    std::uint32_t Fpcr() const override { return engine->GetState().fpcr; }
    void SetFpcr(std::uint32_t value) override { engine->GetState().SetFpcr(value); }
    std::uint32_t Fpsr() const override { return engine->GetState().fpsr; }
    void SetFpsr(std::uint32_t value) override { engine->GetState().fpsr = value; }
    std::uint32_t Pstate() const override { return engine->GetState().cpsr_nzcv; }
    void SetPstate(std::uint32_t value) override { engine->GetState().cpsr_nzcv = value; }
    void ClearExclusiveState() override { engine->GetState().exclusive_state = 0; }
    bool IsExecuting() const override { return is_executing; }
    std::string Disassemble() const override { return {}; }
    const std::uint64_t* ExecutedInstructions() const override { return &engine->GetState().executed_instructions; }

private:
    void PerformRequestedCacheInvalidation(HaltReason hr) {
        if (!Has(hr, HaltReason::CacheInvalidation)) {
            return;
        }
        std::unique_lock lock{invalidation_mutex};
        ClearHalt(HaltReason::CacheInvalidation);
        if (invalidate_entire_cache) {
            engine->ClearCache();
            invalidate_entire_cache = false;
            invalid_cache_ranges.clear();
            return;
        }
        if (!invalid_cache_ranges.empty()) {
            engine->InvalidateCacheRanges(invalid_cache_ranges);
            invalid_cache_ranges.clear();
        }
    }

    std::unique_ptr<Engine> engine;
    volatile u32& halt_reason;
    std::mutex invalidation_mutex;
    boost::icl::interval_set<u64> invalid_cache_ranges;
    bool invalidate_entire_cache = false;
    bool is_executing = false;
};

}

}

namespace Dynarmic::Backend {

std::unique_ptr<A64Runner> MakeA64InterpreterRunner(const A64::UserConfig& conf) {
    return std::make_unique<Interp::InterpreterRunner>(conf);
}

}
