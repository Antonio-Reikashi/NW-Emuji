// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstring>
#include <deque>
#include <iterator>
#include <mutex>
#include <vector>

#include "dynarmic/backend/interp/a32_bridge.h"
#include "dynarmic/backend/interp/engine.h"
#include "dynarmic/backend/interp/lower.h"
#include "dynarmic/frontend/A32/a32_location_descriptor.h"
#include "dynarmic/frontend/A32/a32_types.h"
#include "dynarmic/frontend/A64/a64_types.h"
#include "dynarmic/interface/A32/coprocessor.h"
#include "dynarmic/ir/basic_block.h"

namespace Dynarmic::Backend::Interp {

u64 A32ExitLocation(const A32::UserConfig& conf, IR::LocationDescriptor location) {
    u64 value = A32::LocationDescriptor{location}.SetSingleStepping(false).UniqueHash();
    if (conf.always_little_endian) {
        value &= ~(u64{2} << 32);
    }
    return value;
}

void RewriteA32Block(IR::Block& block) {
    for (auto it = block.instructions.begin(); it != block.instructions.end(); ++it) {
        IR::Inst& inst = *it;
        IR::Opcode replacement;
        switch (inst.GetOpcode()) {
        case IR::Opcode::A32GetRegister: {
            const auto reg = static_cast<A64::Reg>(inst.GetArg(0).GetA32RegRef());
            const auto get = block.PrependNewInst(it, IR::Opcode::A64GetW, {IR::Value(reg)});
            inst.ReplaceUsesWith(IR::Value(&*get));
            continue;
        }
        case IR::Opcode::A32SetRegister: {
            const A32::Reg reg = inst.GetArg(0).GetA32RegRef();
            if (reg == A32::Reg::PC) {
                continue;
            }
            block.PrependNewInst(it, IR::Opcode::A64SetW, {IR::Value(static_cast<A64::Reg>(reg)), inst.GetArg(1)});
            inst.Invalidate();
            continue;
        }
        case IR::Opcode::A32GetVector: {
            const A32::ExtReg reg = inst.GetArg(0).GetA32ExtRegRef();
            if (!A32::IsQuadExtReg(reg)) {
                continue;
            }
            const auto vec = static_cast<A64::Vec>(static_cast<std::size_t>(reg) - static_cast<std::size_t>(A32::ExtReg::Q0));
            const auto get = block.PrependNewInst(it, IR::Opcode::A64GetQ, {IR::Value(vec)});
            inst.ReplaceUsesWith(IR::Value(&*get));
            continue;
        }
        case IR::Opcode::A32SetVector: {
            const A32::ExtReg reg = inst.GetArg(0).GetA32ExtRegRef();
            if (!A32::IsQuadExtReg(reg)) {
                continue;
            }
            const auto vec = static_cast<A64::Vec>(static_cast<std::size_t>(reg) - static_cast<std::size_t>(A32::ExtReg::Q0));
            block.PrependNewInst(it, IR::Opcode::A64SetQ, {IR::Value(vec), inst.GetArg(1)});
            inst.Invalidate();
            continue;
        }
        case IR::Opcode::A32SetCpsrNZCV:
            replacement = IR::Opcode::A64SetNZCV;
            break;
        case IR::Opcode::A32SetCpsrNZCVRaw:
            replacement = IR::Opcode::A64SetNZCVRaw;
            break;
        case IR::Opcode::A32SetCheckBit:
            replacement = IR::Opcode::A64SetCheckBit;
            break;
        case IR::Opcode::A32CallSupervisor:
            replacement = IR::Opcode::A64CallSupervisor;
            break;
        case IR::Opcode::A32GetCFlag:
            replacement = IR::Opcode::A64GetCFlag;
            break;
        case IR::Opcode::A32ClearExclusive:
            replacement = IR::Opcode::A64ClearExclusive;
            break;
        case IR::Opcode::A32DataSynchronizationBarrier:
            replacement = IR::Opcode::A64DataSynchronizationBarrier;
            break;
        case IR::Opcode::A32DataMemoryBarrier:
            replacement = IR::Opcode::A64DataMemoryBarrier;
            break;
        case IR::Opcode::A32InstructionSynchronizationBarrier:
            replacement = IR::Opcode::A64InstructionSynchronizationBarrier;
            break;
        default:
            continue;
        }
        const std::size_t num_args = inst.NumArgs();
        IR::Value args[1];
        ASSERT(num_args <= 1);
        if (num_args == 1) {
            args[0] = inst.GetArg(0);
        }
        const auto rewritten = num_args == 1 ? block.PrependNewInst(it, replacement, {args[0]}) : block.PrependNewInst(it, replacement, {});
        if (inst.GetType() == IR::Type::Void) {
            inst.Invalidate();
        } else {
            inst.ReplaceUsesWith(IR::Value(&*rewritten));
        }
    }
}

void SinkBaseUpdates(IR::Block& block) {
    auto& instructions = block.instructions;
    const auto adds_constant = [](const IR::Inst& inst) {
        return (inst.GetOpcode() == IR::Opcode::Add32 || inst.GetOpcode() == IR::Opcode::Sub32)
            && inst.GetArg(1).IsImmediate() && inst.GetArg(2).IsImmediate() && !inst.HasAssociatedPseudoOperation();
    };
    const auto value_of = [](const IR::Value& value) -> const IR::Inst* {
        return value.IsEmpty() || value.IsImmediate() ? nullptr : value.GetInstRecursive();
    };
    std::vector<const IR::Inst*> addresses;
    for (auto it = instructions.begin(); it != instructions.end();) {
        const auto update = it++;
        if (!adds_constant(*update)) {
            continue;
        }
        const IR::Inst* const base = value_of(update->GetArg(0));
        if (!base || base->GetOpcode() != IR::Opcode::A64GetW) {
            continue;
        }
        const A64::Reg reg = base->GetArg(0).GetA64RegRef();

        addresses.assign(1, base);
        auto store = instructions.end();
        auto target = instructions.end();
        bool passes_use = false;
        for (auto next = it; next != instructions.end(); ++next) {
            const IR::Opcode op = next->GetOpcode();
            const bool writes = op == IR::Opcode::A64SetW && next->GetArg(0).GetA64RegRef() == reg;
            if (writes && store == instructions.end() && value_of(next->GetArg(1)) == &*update) {
                store = next;
                target = next;
                continue;
            }
            if (writes || (op == IR::Opcode::A64GetW && next->GetArg(0).GetA64RegRef() == reg) || op == IR::Opcode::A64CallSupervisor
                || op == IR::Opcode::A32ExceptionRaised || (op >= IR::Opcode::A32CoprocInternalOperation && op <= IR::Opcode::A32CoprocStoreWords)) {
                break;
            }
            bool uses_new = false;
            bool uses_old = false;
            for (std::size_t i = 0; i < next->NumArgs(); i++) {
                const IR::Inst* const value = value_of(next->GetArg(i));
                uses_new = uses_new || value == &*update;
                uses_old = uses_old || (value && std::find(addresses.begin(), addresses.end(), value) != addresses.end());
            }
            if (uses_new) {
                break;
            }
            if (uses_old) {
                passes_use = true;
                if (store != instructions.end()) {
                    target = next;
                }
                if (adds_constant(*next)) {
                    addresses.push_back(&*next);
                }
            }
        }
        if (store == instructions.end() || !passes_use) {
            continue;
        }
        const auto after = std::next(target);
        IR::Inst* const add = &*update;
        IR::Inst* const set = &*store;
        if (it == store) {
            ++it;
        }
        instructions.remove(update);
        instructions.remove(store);
        instructions.insert(after, add);
        instructions.insert(after, set);
    }
}

namespace {

using Opcode = IR::Opcode;

constexpr u64 low_word = 0xFFFF'FFFF;

inline u32 Upper(const State* s) {
    return static_cast<u32>(s->pc >> 32);
}

inline void SetUpper(State* s, u32 upper) {
    s->pc = (s->pc & low_word) | (u64{upper} << 32);
}

inline u8* ExtRegs(State* s) {
    return reinterpret_cast<u8*>(s->vec.data());
}

inline A32Bridge* Bridge(State* s) {
    return static_cast<A32Bridge*>(s->cb);
}

IH(H_A32SetPC) {
    s->pc = (s->pc & ~low_word) | W(v, op->a);
    NEXT();
}

IH(H_A32BXWritePC) {
    s->pc = A32BranchLocation(W(v, op->a), static_cast<u32>(op->imm));
    NEXT();
}

IH(H_A32SetUpper) {
    (void)v;
    SetUpper(s, static_cast<u32>(op->imm));
    NEXT();
}

IH(H_A32GetS) {
    u32 value;
    std::memcpy(&value, ExtRegs(s) + op->e * sizeof(u32), sizeof(value));
    SetX(v, op->d, value);
    NEXT();
}

IH(H_A32GetD) {
    u64 value;
    std::memcpy(&value, ExtRegs(s) + op->e * sizeof(u64), sizeof(value));
    SetX(v, op->d, value);
    NEXT();
}

IH(H_A32GetDVector) {
    u64 value;
    std::memcpy(&value, ExtRegs(s) + op->e * sizeof(u64), sizeof(value));
    SetQ64(v, op->d, value, 0);
    NEXT();
}

template<typename T, typename RecT>
IH_EXTERN_R(H_A32MoveExt) {
    R_OP;
    T value;
    std::memcpy(&value, ExtRegs(s) + op->e * sizeof(T), sizeof(T));
    SetX(v, op->d, value);
    std::memcpy(ExtRegs(s) + op->a * sizeof(T), &value, sizeof(T));
    NEXT();
}

IH(H_A32SetS) {
    const u32 value = W(v, op->a);
    std::memcpy(ExtRegs(s) + op->e * sizeof(u32), &value, sizeof(value));
    NEXT();
}

IH(H_A32SetD) {
    const u64 value = X(v, op->a);
    std::memcpy(ExtRegs(s) + op->e * sizeof(u64), &value, sizeof(value));
    NEXT();
}

u32 GECompressed(u32 ge) {
    return ((ge >> 31) & 1) << 19 | ((ge >> 23) & 1) << 18 | ((ge >> 15) & 1) << 17 | ((ge >> 7) & 1) << 16;
}

u32 GEExpanded(u32 bits) {
    u32 ge = 0;
    ge |= (bits & 0b1000) ? 0xFF00'0000 : 0;
    ge |= (bits & 0b0100) ? 0x00FF'0000 : 0;
    ge |= (bits & 0b0010) ? 0x0000'FF00 : 0;
    ge |= (bits & 0b0001) ? 0x0000'00FF : 0;
    return ge;
}

IH(H_A32GetCpsr) {
    const u32 upper = Upper(s);
    u32 cpsr = s->cpsr_nzcv | s->cpsr_q | s->cpsr_jaifm | GECompressed(s->cpsr_ge);
    cpsr |= (upper & 2) ? 1u << 9 : 0;
    cpsr |= (upper & 1) ? 1u << 5 : 0;
    SetX(v, op->d, cpsr);
    NEXT();
}

IH(H_A32SetCpsr) {
    const u32 cpsr = W(v, op->a);
    s->cpsr_nzcv = cpsr & 0xF000'0000;
    s->cpsr_q = cpsr & (1u << 27);
    s->cpsr_ge = GEExpanded((cpsr >> 16) & 0xF);
    s->cpsr_jaifm = cpsr & 0x0100'01DF;
    u32 upper = Upper(s) & 0xFFFF'0000;
    upper |= (cpsr & (1u << 9)) ? 2 : 0;
    upper |= (cpsr & (1u << 5)) ? 1 : 0;
    upper |= cpsr & 0b11111100'00000000;
    upper |= (cpsr >> 17) & 0b00000011'00000000;
    SetUpper(s, upper);
    NEXT();
}

IH(H_A32SetCpsrNZCVQ) {
    const u32 value = W(v, op->a);
    s->cpsr_nzcv = value & 0xF000'0000;
    s->cpsr_q = value & 0x0800'0000;
    NEXT();
}

IH(H_A32SetCpsrNZ) {
    s->cpsr_nzcv = (s->cpsr_nzcv & 0x3000'0000) | (W(v, op->a) & 0xC000'0000);
    NEXT();
}

IH(H_A32SetCpsrNZC) {
    const u32 carry = W(v, op->b) != 0 ? 0x2000'0000 : 0;
    s->cpsr_nzcv = (s->cpsr_nzcv & 0x1000'0000) | (W(v, op->a) & 0xC000'0000) | carry;
    NEXT();
}

IH(H_A32OrQFlag) {
    s->cpsr_q |= (W(v, op->a) & 1) << 27;
    NEXT();
}

IH(H_A32GetGEFlags) {
    SetX(v, op->d, s->cpsr_ge);
    NEXT();
}

IH(H_A32SetGEFlags) {
    s->cpsr_ge = W(v, op->a);
    NEXT();
}

IH(H_A32SetGEFlagsCompressed) {
    s->cpsr_ge = GEExpanded((W(v, op->a) >> 16) & 0xF);
    NEXT();
}

constexpr u32 fpscr_mode_mask = A32::LocationDescriptor::FPSCR_MODE_MASK;
constexpr u32 fpscr_status_mask = 0x0800'009F;

IH(H_A32GetFpscr) {
    const u32 cumulative = s->fpsr | static_cast<u32>(ReadHostFPSR());
    SetX(v, op->d, (Upper(s) & 0xFFFF'0000) | (cumulative & fpscr_status_mask) | s->fpsr_nzcv);
    NEXT();
}

IH(H_A32SetFpscr) {
    const u32 fpscr = W(v, op->a);
    SetUpper(s, (Upper(s) & 0x0000'FFFF) | (fpscr & fpscr_mode_mask));
    s->fpcr = fpscr & fpscr_mode_mask;
    s->fpsr = fpscr & fpscr_status_mask;
    s->fpsr_nzcv = fpscr & 0xF000'0000;
    WriteHostFPCR(s->fpcr);
    WriteHostFPSR(0);
    NEXT();
}

IH(H_A32GetFpscrNZCV) {
    SetX(v, op->d, s->fpsr_nzcv);
    NEXT();
}

IH(H_A32SetFpscrNZCV) {
    s->fpsr_nzcv = W(v, op->a) & 0xF000'0000;
    NEXT();
}

IH(H_A32ExceptionRaised) {
    SpillFPSR(s);
    if (s->cycle_counting) {
        s->cb->AddTicks(s->cycles_to_run - static_cast<u64>(s->ticks));
    }
    Bridge(s)->RaiseException(static_cast<u32>(op->w[0]), static_cast<A32::Exception>(op->imm));
    if (s->cycle_counting) {
        s->cycles_to_run = s->cb->GetTicksRemaining();
        s->ticks = static_cast<s64>(s->cycles_to_run);
    }
    WriteHostFPSR(0);
    NEXT();
}

struct CoprocCall {
    std::uint64_t (*function)(void* user_arg, std::uint32_t arg0, std::uint32_t arg1);
    void* user_arg;
};

const CoprocCall* Intern(const A32::Coprocessor::Callback& cb) {
    static std::mutex mutex;
    static std::deque<CoprocCall> calls;
    const CoprocCall call{cb.function, cb.user_arg.value_or(nullptr)};
    std::lock_guard lock{mutex};
    for (const CoprocCall& c : calls) {
        if (c.function == call.function && c.user_arg == call.user_arg) {
            return &c;
        }
    }
    return &calls.emplace_back(call);
}

inline u64 Call(const Op* op, u32 arg0, u32 arg1) {
    const auto* call = reinterpret_cast<const CoprocCall*>(op->imm);
    return call->function(call->user_arg, arg0, arg1);
}

IH(H_A32CoprocCall) {
    SpillFPSR(s);
    Call(op, W(v, op->a), W(v, op->b));
    WriteHostFPSR(0);
    NEXT();
}

IH(H_A32CoprocCallResult) {
    SpillFPSR(s);
    SetX(v, op->d, Call(op, 0, 0));
    WriteHostFPSR(0);
    NEXT();
}

IH(H_A32ReadCounter) {
    SpillFPSR(s);
    SetX(v, op->d, ReadCounter(s, s->poll, [&] { return Call(op, 0, 0); }));
    WriteHostFPSR(0);
    NEXT();
}

IH(H_A32CoprocCallResult32) {
    SpillFPSR(s);
    SetX(v, op->d, static_cast<u32>(Call(op, 0, 0)));
    WriteHostFPSR(0);
    NEXT();
}

IH(H_A32CoprocRead) {
    (void)s;
    SetX(v, op->d, *reinterpret_cast<const u32*>(op->imm));
    NEXT();
}

IH(H_A32CoprocRead2) {
    (void)s;
    const u32 lo = *reinterpret_cast<const u32*>(op->imm);
    const u32 hi = *reinterpret_cast<const u32*>(op->w[1]);
    SetX(v, op->d, (u64{hi} << 32) | lo);
    NEXT();
}

IH(H_A32CoprocWrite) {
    (void)s;
    *reinterpret_cast<u32*>(op->imm) = W(v, op->a);
    NEXT();
}

IH(H_A32ZeroResult) {
    (void)s;
    SetX(v, op->d, 0);
    NEXT();
}

void LowerSetRegister(LowerContext& ctx, IR::Inst* inst) {
    ASSERT(inst->GetArg(0).GetA32RegRef() == A32::Reg::PC);
    ctx.Emit(H_A32SetPC).a = ctx.Arg(inst, 1);
}

u32 EndUpper(const LowerContext& ctx) {
    const A32::UserConfig& conf = *ctx.engine.A32Config();
    return static_cast<u32>(A32ExitLocation(conf, ctx.block->EndLocation()) >> 32);
}

void LowerBXWritePC(LowerContext& ctx, IR::Inst* inst) {
    const Off a = ctx.Arg(inst, 0);
    Op& op = ctx.Emit(H_A32BXWritePC);
    op.a = a;
    op.imm = EndUpper(ctx) & ~u32{1};
}

void LowerUpdateUpperLocationDescriptor(LowerContext& ctx, IR::Inst*) {
    for (const auto& inst : ctx.block->instructions) {
        if (inst.GetOpcode() == Opcode::A32BXWritePC) {
            return;
        }
    }
    const A32::UserConfig& conf = *ctx.engine.A32Config();
    const u32 entry = static_cast<u32>(A32ExitLocation(conf, ctx.block->Location()) >> 32);
    if (EndUpper(ctx) != entry) {
        ctx.Emit(H_A32SetUpper).imm = EndUpper(ctx);
    }
}

std::size_t ExtIndex(A32::ExtReg reg) {
    if (A32::IsSingleExtReg(reg)) {
        return static_cast<std::size_t>(reg) - static_cast<std::size_t>(A32::ExtReg::S0);
    }
    if (A32::IsDoubleExtReg(reg)) {
        return static_cast<std::size_t>(reg) - static_cast<std::size_t>(A32::ExtReg::D0);
    }
    UNREACHABLE();
}

template<Handler fn>
void LowerGetExt(LowerContext& ctx, IR::Inst* inst) {
    const Off d = ctx.Dst(inst);
    if (ctx.IsElided(inst)) {
        return;
    }
    Op& op = ctx.Emit(fn);
    op.d = d;
    op.e = static_cast<Off>(ExtIndex(inst->GetArg(0).GetA32ExtRegRef()));
}

template<Handler fn>
void LowerSetExt(LowerContext& ctx, IR::Inst* inst) {
    if (ctx.IsElided(inst)) {
        return;
    }
    const Off a = ctx.Arg(inst, 1);
    const Off index = static_cast<Off>(ExtIndex(inst->GetArg(0).GetA32ExtRegRef()));
    if (ctx.NumOps()) {
        auto& get = ctx.OpAt(ctx.NumOps() - 1);
        constexpr bool single = fn == H_A32SetS;
        if (get.fn == (single ? H_A32GetS : H_A32GetD) && get.d == a) {
            get.fn = single ? H_A32MoveExt<u32, Op> : H_A32MoveExt<u64, Op>;
            get.a = index;
            return;
        }
    }
    Op& op = ctx.Emit(fn);
    op.a = a;
    op.e = index;
}

template<Handler fn>
void LowerResult(LowerContext& ctx, IR::Inst* inst) {
    ctx.Emit(fn).d = ctx.Dst(inst);
}

template<Handler fn>
void LowerOperand(LowerContext& ctx, IR::Inst* inst) {
    ctx.Emit(fn).a = ctx.Arg(inst, 0);
}

Off NZOperand(LowerContext& ctx, IR::Inst* inst) {
    return inst->GetArg(0).IsImmediate() ? ctx.Const(0) : ctx.Arg(inst, 0);
}

void LowerSetCpsrNZ(LowerContext& ctx, IR::Inst* inst) {
    ctx.Emit(H_A32SetCpsrNZ).a = NZOperand(ctx, inst);
}

void LowerSetCpsrNZC(LowerContext& ctx, IR::Inst* inst) {
    const Off a = NZOperand(ctx, inst);
    const Off b = ctx.Arg(inst, 1);
    Op& op = ctx.Emit(H_A32SetCpsrNZC);
    op.a = a;
    op.b = b;
}

void LowerA32ExceptionRaised(LowerContext& ctx, IR::Inst* inst) {
    Op& op = ctx.Emit(H_A32ExceptionRaised);
    op.w[0] = inst->GetArg(0).GetU32();
    op.imm = inst->GetArg(1).GetU64();
}

std::shared_ptr<A32::Coprocessor> CoprocessorOf(LowerContext& ctx, const IR::Value::CoprocessorInfo& info) {
    return ctx.engine.A32Config()->coprocessors[info[0]];
}

void LowerCoprocInternalOperation(LowerContext& ctx, IR::Inst* inst) {
    const auto info = inst->GetArg(0).GetCoprocInfo();
    const auto coproc = CoprocessorOf(ctx, info);
    if (!coproc) {
        return;
    }
    const auto action = coproc->CompileInternalOperation(info[1] != 0, info[2], static_cast<A32::CoprocReg>(info[3]),
                                                         static_cast<A32::CoprocReg>(info[4]), static_cast<A32::CoprocReg>(info[5]), info[6]);
    if (action) {
        ctx.Emit(H_A32CoprocCall).imm = reinterpret_cast<u64>(Intern(*action));
    }
}

void LowerCoprocSendOneWord(LowerContext& ctx, IR::Inst* inst) {
    const auto info = inst->GetArg(0).GetCoprocInfo();
    const auto coproc = CoprocessorOf(ctx, info);
    if (!coproc) {
        return;
    }
    const auto action = coproc->CompileSendOneWord(info[1] != 0, info[2], static_cast<A32::CoprocReg>(info[3]),
                                                   static_cast<A32::CoprocReg>(info[4]), info[5]);
    const Off a = ctx.Arg(inst, 1);
    if (const auto* cb = std::get_if<A32::Coprocessor::Callback>(&action)) {
        Op& op = ctx.Emit(H_A32CoprocCall);
        op.a = a;
        op.b = a;
        op.imm = reinterpret_cast<u64>(Intern(*cb));
    } else if (const auto* destination = std::get_if<u32*>(&action)) {
        Op& op = ctx.Emit(H_A32CoprocWrite);
        op.a = a;
        op.imm = reinterpret_cast<u64>(*destination);
    }
}

void LowerCoprocSendTwoWords(LowerContext& ctx, IR::Inst* inst) {
    const auto info = inst->GetArg(0).GetCoprocInfo();
    const auto coproc = CoprocessorOf(ctx, info);
    if (!coproc) {
        return;
    }
    const auto action = coproc->CompileSendTwoWords(info[1] != 0, info[2], static_cast<A32::CoprocReg>(info[3]));
    const Off a = ctx.Arg(inst, 1);
    const Off b = ctx.Arg(inst, 2);
    if (const auto* cb = std::get_if<A32::Coprocessor::Callback>(&action)) {
        Op& op = ctx.Emit(H_A32CoprocCall);
        op.a = a;
        op.b = b;
        op.imm = reinterpret_cast<u64>(Intern(*cb));
    } else if (const auto* destinations = std::get_if<std::array<u32*, 2>>(&action)) {
        Op& first = ctx.Emit(H_A32CoprocWrite);
        first.a = a;
        first.imm = reinterpret_cast<u64>((*destinations)[0]);
        Op& second = ctx.Emit(H_A32CoprocWrite);
        second.a = b;
        second.imm = reinterpret_cast<u64>((*destinations)[1]);
    }
}

void LowerCoprocGetOneWord(LowerContext& ctx, IR::Inst* inst) {
    const auto info = inst->GetArg(0).GetCoprocInfo();
    const auto coproc = CoprocessorOf(ctx, info);
    const Off d = ctx.Dst(inst);
    if (coproc) {
        const auto action = coproc->CompileGetOneWord(info[1] != 0, info[2], static_cast<A32::CoprocReg>(info[3]),
                                                      static_cast<A32::CoprocReg>(info[4]), info[5]);
        if (const auto* cb = std::get_if<A32::Coprocessor::Callback>(&action)) {
            Op& op = ctx.Emit(H_A32CoprocCallResult32);
            op.d = d;
            op.imm = reinterpret_cast<u64>(Intern(*cb));
            return;
        }
        if (const auto* source = std::get_if<u32*>(&action)) {
            Op& op = ctx.Emit(H_A32CoprocRead);
            op.d = d;
            op.imm = reinterpret_cast<u64>(*source);
            return;
        }
    }
    ctx.Emit(H_A32ZeroResult).d = d;
}

void LowerCoprocGetTwoWords(LowerContext& ctx, IR::Inst* inst) {
    const auto info = inst->GetArg(0).GetCoprocInfo();
    const auto coproc = CoprocessorOf(ctx, info);
    const Off d = ctx.Dst(inst);
    if (coproc) {
        const auto action = coproc->CompileGetTwoWords(info[1] != 0, info[2], static_cast<A32::CoprocReg>(info[3]));
        if (const auto* cb = std::get_if<A32::Coprocessor::Callback>(&action)) {
            const bool counter = info[0] == 15 && info[1] == 0 && info[2] == 0 && static_cast<A32::CoprocReg>(info[3]) == A32::CoprocReg::C14;
            Op& op = ctx.Emit(counter ? H_A32ReadCounter : H_A32CoprocCallResult);
            op.d = d;
            op.imm = reinterpret_cast<u64>(Intern(*cb));
            return;
        }
        if (const auto* sources = std::get_if<std::array<u32*, 2>>(&action)) {
            Op& op = ctx.Emit(H_A32CoprocRead2);
            op.d = d;
            op.imm = reinterpret_cast<u64>((*sources)[0]);
            op.w[1] = reinterpret_cast<u64>((*sources)[1]);
            return;
        }
    }
    ctx.Emit(H_A32ZeroResult).d = d;
}

template<bool load>
void LowerCoprocTransfer(LowerContext& ctx, IR::Inst* inst) {
    const auto info = inst->GetArg(0).GetCoprocInfo();
    const auto coproc = CoprocessorOf(ctx, info);
    if (!coproc) {
        return;
    }
    const bool two = info[1] != 0;
    const bool long_transfer = info[2] != 0;
    const auto CRd = static_cast<A32::CoprocReg>(info[3]);
    const std::optional<u8> option = info[4] != 0 ? std::optional<u8>{info[5]} : std::nullopt;
    const auto action = load ? coproc->CompileLoadWords(two, long_transfer, CRd, option) : coproc->CompileStoreWords(two, long_transfer, CRd, option);
    if (action) {
        const Off a = ctx.Arg(inst, 1);
        Op& op = ctx.Emit(H_A32CoprocCall);
        op.a = a;
        op.b = a;
        op.imm = reinterpret_cast<u64>(Intern(*action));
    }
}

}

bool IsA32BranchExchange(Handler fn) {
    return fn == H_A32BXWritePC;
}

void RegisterA32(LowerFn* t) {
    RegisterCompactForm(H_A32MoveExt<u32, Op>, H_A32MoveExt<u32, OpCE>, CompactLayout::DABE);
    RegisterCompactForm(H_A32MoveExt<u64, Op>, H_A32MoveExt<u64, OpCE>, CompactLayout::DABE);
#define REG(opc, fn) t[static_cast<std::size_t>(Opcode::opc)] = fn
    REG(A32SetRegister, LowerSetRegister);
    REG(A32BXWritePC, LowerBXWritePC);
    REG(A32UpdateUpperLocationDescriptor, LowerUpdateUpperLocationDescriptor);
    REG(A32GetExtendedRegister32, LowerGetExt<H_A32GetS>);
    REG(A32GetExtendedRegister64, LowerGetExt<H_A32GetD>);
    REG(A32GetVector, LowerGetExt<H_A32GetDVector>);
    REG(A32SetExtendedRegister32, LowerSetExt<H_A32SetS>);
    REG(A32SetExtendedRegister64, LowerSetExt<H_A32SetD>);
    REG(A32SetVector, LowerSetExt<H_A32SetD>);
    REG(A32GetCpsr, LowerResult<H_A32GetCpsr>);
    REG(A32SetCpsr, LowerOperand<H_A32SetCpsr>);
    REG(A32SetCpsrNZCVQ, LowerOperand<H_A32SetCpsrNZCVQ>);
    REG(A32SetCpsrNZ, LowerSetCpsrNZ);
    REG(A32SetCpsrNZC, LowerSetCpsrNZC);
    REG(A32OrQFlag, LowerOperand<H_A32OrQFlag>);
    REG(A32GetGEFlags, LowerResult<H_A32GetGEFlags>);
    REG(A32SetGEFlags, LowerOperand<H_A32SetGEFlags>);
    REG(A32SetGEFlagsCompressed, LowerOperand<H_A32SetGEFlagsCompressed>);
    REG(A32GetFpscr, LowerResult<H_A32GetFpscr>);
    REG(A32SetFpscr, LowerOperand<H_A32SetFpscr>);
    REG(A32GetFpscrNZCV, LowerResult<H_A32GetFpscrNZCV>);
    REG(A32SetFpscrNZCV, LowerOperand<H_A32SetFpscrNZCV>);
    REG(A32ExceptionRaised, LowerA32ExceptionRaised);
    REG(A32CoprocInternalOperation, LowerCoprocInternalOperation);
    REG(A32CoprocSendOneWord, LowerCoprocSendOneWord);
    REG(A32CoprocSendTwoWords, LowerCoprocSendTwoWords);
    REG(A32CoprocGetOneWord, LowerCoprocGetOneWord);
    REG(A32CoprocGetTwoWords, LowerCoprocGetTwoWords);
    REG(A32CoprocLoadWords, LowerCoprocTransfer<true>);
    REG(A32CoprocStoreWords, LowerCoprocTransfer<false>);
#undef REG
}

}
