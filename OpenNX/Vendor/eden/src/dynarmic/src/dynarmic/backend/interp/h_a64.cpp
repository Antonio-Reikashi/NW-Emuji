// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dynarmic/backend/interp/h_register.h"
#include "dynarmic/backend/interp/lower.h"
#include "dynarmic/common/atomic.h"
#include "dynarmic/frontend/A64/a64_types.h"

namespace Dynarmic::Backend::Interp {

namespace {

using Opcode = IR::Opcode;

inline void AddTicksAndRefresh(State* s) {
    s->cb->AddTicks(s->cycles_to_run - static_cast<u64>(s->ticks));
}

inline void ReloadTicks(State* s) {
    s->cycles_to_run = s->cb->GetTicksRemaining();
    s->ticks = static_cast<s64>(s->cycles_to_run);
}

IH(H_SetCheckBit) {
    s->check_bit = W(v, op->a) != 0;
    NEXT();
}

IH(H_SetCheckBitBranch) {
    (void)s;
    if (W(v, op->a) != 0) {
        JUMP(op + 2);
    }
    JUMP(op + 3);
}

IH(H_SetCheckBitLinks) {
    TAKE_LINK(W(v, op->a) != 0, op + 2, op + 3);
}

IH(H_CheckBitExit) {
    const OpC* const c = reinterpret_cast<const OpC*>(op);
    if (W(v, c->a) != 0) {
        asm volatile("// then exit");
        FOLLOW_LINK_UNLESS_HALTED(ExitLinks(c));
    }
    asm volatile("// else exit");
    FOLLOW_LINK_UNLESS_HALTED(ExitLinks(c) + 1);
}

IH(H_GetCFlag) {
    SetX(v, op->d, (s->cpsr_nzcv >> 29) & 1);
    NEXT();
}

IH(H_GetNZCVRaw) {
    SetX(v, op->d, s->cpsr_nzcv);
    NEXT();
}

IH(H_SetNZCV) {
    s->cpsr_nzcv = W(v, op->a);
    NEXT();
}

constexpr Handler H_GetW = H_GetW_T<Op>;

constexpr Handler H_GetX = H_GetX_T<Op>;

IH_R(H_GetS) {
    R_OP;
    SetQ64(v, op->d, static_cast<u32>(s->vec[op->e * 2]), 0);
    NEXT();
}
constexpr Handler H_GetS = H_GetS_T<Op>;

constexpr Handler H_GetD = H_GetD_T<Op>;

IH_R(H_GetQ) {
    R_OP;
    SetQ64(v, op->d, s->vec[op->e * 2], s->vec[op->e * 2 + 1]);
    NEXT();
}
constexpr Handler H_GetQ = H_GetQ_T<Op>;

constexpr Handler H_GetSP = H_GetSP_T<Op>;

IH(H_GetFPCR) {
    SetX(v, op->d, s->fpcr);
    NEXT();
}

IH(H_GetFPSR) {
    SetX(v, op->d, s->fpsr | static_cast<u32>(ReadHostFPSR()));
    NEXT();
}

constexpr Handler H_SetW = H_SetW_T<Op>;

constexpr Handler H_SetX = H_SetX_T<Op>;

IH_R(H_SetXPair) {
    R_OP;
    s->reg[op->d] = X(v, op->a);
    s->reg[op->b] = X(v, op->c);
    NEXT();
}
constexpr Handler H_SetXPair = H_SetXPair_T<Op>;

constexpr Handler H_SetXImm = H_SetXImm_T<Op>;

IH_R(H_SetS) {
    R_OP;
    s->vec[op->e * 2] = static_cast<u32>(v[op->a].lo);
    s->vec[op->e * 2 + 1] = 0;
    NEXT();
}
constexpr Handler H_SetS = H_SetS_T<Op>;

IH_R(H_SetD) {
    R_OP;
    s->vec[op->e * 2] = v[op->a].lo;
    s->vec[op->e * 2 + 1] = 0;
    NEXT();
}
constexpr Handler H_SetD = H_SetD_T<Op>;

IH_R(H_SetQ) {
    R_OP;
    s->vec[op->e * 2] = v[op->a].lo;
    s->vec[op->e * 2 + 1] = v[op->a].hi;
    NEXT();
}
constexpr Handler H_SetQ = H_SetQ_T<Op>;

constexpr Handler H_SetSP = H_SetSP_T<Op>;

IH(H_SetFPCR) {
    const u32 value = W(v, op->a);
    s->SetFpcr(value);
    WriteHostFPCR(value);
    NEXT();
}

IH(H_SetFPSR) {
    const u32 value = W(v, op->a);
    s->fpsr = value;
    WriteHostFPSR(0);
    NEXT();
}

IH_R(H_SetPC) {
    R_OP;
    s->pc = X(v, op->a);
    NEXT();
}
constexpr Handler H_SetPC = H_SetPC_T<Op>;

IH(H_CallSupervisor) {
    SpillFPSR(s);
    if (s->cycle_counting) {
        AddTicksAndRefresh(s);
    }
    s->cb->CallSVC(static_cast<u32>(op->imm));
    if (s->cycle_counting) {
        ReloadTicks(s);
    }
    WriteHostFPSR(0);
    NEXT();
}

IH(H_ExceptionRaised) {
    SpillFPSR(s);
    if (s->cycle_counting) {
        AddTicksAndRefresh(s);
    }
    s->cb->ExceptionRaised(op->w[0], static_cast<A64::Exception>(op->imm));
    if (s->cycle_counting) {
        ReloadTicks(s);
    }
    WriteHostFPSR(0);
    NEXT();
}

IH(H_DataCacheOperationRaised) {
    SpillFPSR(s);
    s->cb->DataCacheOperationRaised(static_cast<A64::DataCacheOperation>(X(v, op->a)), X(v, op->b));
    WriteHostFPSR(0);
    NEXT();
}

IH(H_InstructionCacheOperationRaised) {
    SpillFPSR(s);
    s->cb->InstructionCacheOperationRaised(static_cast<A64::InstructionCacheOperation>(X(v, op->a)), X(v, op->b));
    WriteHostFPSR(0);
    NEXT();
}

IH(H_DSB) {
    asm volatile("dsb sy" ::: "memory");
    NEXT();
}

IH(H_DMB) {
    asm volatile("dmb sy" ::: "memory");
    NEXT();
}

IH(H_ISBHook) {
    SpillFPSR(s);
    s->cb->InstructionSynchronizationBarrierRaised();
    WriteHostFPSR(0);
    NEXT();
}

IH(H_GetCNTPCT) {
    if (op->e) {
        SpillFPSR(s);
        AddTicksAndRefresh(s);
        ReloadTicks(s);
        SetX(v, op->d, s->cb->GetCNTPCT());
        WriteHostFPSR(0);
        NEXT();
    }
    SetX(v, op->d, ReadCounter(s, s->poll, [&] { return s->cb->GetCNTPCT(); }));
    NEXT();
}

IH(H_LoadConst) {
    (void)s;
    SetX(v, op->d, op->imm);
    NEXT();
}

IH(H_GetTPIDR) {
    SetX(v, op->d, *s->tpidr_el0);
    NEXT();
}

IH(H_GetTPIDRRO) {
    SetX(v, op->d, *s->tpidrro_el0);
    NEXT();
}

IH(H_SetTPIDR) {
    *s->tpidr_el0 = X(v, op->a);
    NEXT();
}

IH(H_ClearExclusive) {
    (void)v;
    s->exclusive_state = 0;
    NEXT();
}

template<Handler fn>
void LowerGetReg(LowerContext& ctx, IR::Inst* inst) {
    const Off d = ctx.Dst(inst);
    if (ctx.IsElided(inst)) {
        return;
    }
    Op& op = ctx.Emit(fn);
    op.d = d;
    op.e = static_cast<u16>(inst->GetArg(0).GetA64RegRef());
}

template<Handler fn>
void LowerGetVec(LowerContext& ctx, IR::Inst* inst) {
    const Off d = ctx.Dst(inst);
    if (ctx.IsElided(inst)) {
        return;
    }
    Op& op = ctx.Emit(fn);
    op.d = d;
    op.e = static_cast<u16>(inst->GetArg(0).GetA64VecRef());
}

template<Handler fn>
void LowerSetReg(LowerContext& ctx, IR::Inst* inst) {
    if (ctx.IsElided(inst)) {
        return;
    }
    if (const IR::Value value = inst->GetArg(1); value.IsImmediate()) {
        Op& op = ctx.Emit(H_SetXImm);
        op.w[0] = fn == H_SetW ? u64(value.GetU32()) : value.GetU64();
        op.e = static_cast<u16>(inst->GetArg(0).GetA64RegRef());
        return;
    }
    const Off a = ctx.Arg(inst, 1);
    if (fn == H_SetX && a == RegOffset(static_cast<std::size_t>(inst->GetArg(0).GetA64RegRef()))) {
        return;
    }
    const Off reg = static_cast<Off>(inst->GetArg(0).GetA64RegRef());
    if constexpr (fn == H_SetX) {
        if (reg < 30 && ctx.NumOps()) {
            auto& prev = ctx.OpAt(ctx.NumOps() - 1);
            if (prev.fn == H_SetX && prev.e < 30 && prev.e != reg &&
                a != RegOffset(prev.e) && prev.a != RegOffset(reg)) {
                prev.fn = H_SetXPair;
                prev.d = prev.e;
                prev.b = reg;
                prev.c = a;
                return;
            }
        }
    }
    Op& op = ctx.Emit(fn);
    op.a = a;
    op.e = reg;
}

template<Handler fn>
void LowerSetVec(LowerContext& ctx, IR::Inst* inst) {
    if (ctx.IsElided(inst)) {
        return;
    }
    const Off a = ctx.Arg(inst, 1);
    if (fn == H_SetQ && a == VecOffset(static_cast<std::size_t>(inst->GetArg(0).GetA64VecRef()))) {
        return;
    }
    Op& op = ctx.Emit(fn);
    op.a = a;
    op.e = static_cast<u16>(inst->GetArg(0).GetA64VecRef());
}

template<Handler fn>
void LowerNullary(LowerContext& ctx, IR::Inst* inst) {
    const Off d = ctx.Dst(inst);
    ctx.Emit(fn).d = d;
}

template<Handler fn>
void LowerSink(LowerContext& ctx, IR::Inst* inst) {
    const Off a = ctx.Arg(inst, 0);
    ctx.Emit(fn).a = a;
}

template<Handler fn>
void LowerNoArgs(LowerContext& ctx, IR::Inst*) {
    ctx.Emit(fn);
}

void LowerSetQ(LowerContext& ctx, IR::Inst* inst) {
    if (ctx.IsElided(inst)) {
        return;
    }
    if (const auto low = ctx.StoreLow(inst)) {
        const Off a = ctx.ValueSlot(*low);
        Op& op = ctx.Emit(H_SetD);
        op.a = a;
        op.e = static_cast<Off>(inst->GetArg(0).GetA64VecRef());
        return;
    }
    LowerSetVec<H_SetQ>(ctx, inst);
}

void LowerSetNZCV(LowerContext& ctx, IR::Inst* inst) {
    if (ctx.IsElided(inst)) {
        return;
    }
    const Off a = ctx.Arg(inst, 0);
    ctx.Emit(H_SetNZCV).a = a;
}

void LowerGetSP(LowerContext& ctx, IR::Inst* inst) {
    const Off d = ctx.Dst(inst);
    if (ctx.IsElided(inst)) {
        return;
    }
    ctx.Emit(H_GetSP).d = d;
}

void LowerSetSP(LowerContext& ctx, IR::Inst* inst) {
    if (ctx.IsElided(inst)) {
        return;
    }
    const Off a = ctx.Arg(inst, 0);
    if (a == SPOffset()) {
        return;
    }
    ctx.Emit(H_SetSP).a = a;
}

void LowerCallSupervisor(LowerContext& ctx, IR::Inst* inst) {
    ctx.Emit(H_CallSupervisor).imm = inst->GetArg(0).GetU32();
}

void LowerExceptionRaised(LowerContext& ctx, IR::Inst* inst) {
    Op& op = ctx.Emit(H_ExceptionRaised);
    op.w[0] = inst->GetArg(0).GetU64();
    op.imm = inst->GetArg(1).GetU64();
}

void LowerDataCacheOperationRaised(LowerContext& ctx, IR::Inst* inst) {
    const Off a = ctx.Arg(inst, 1);
    const Off b = ctx.Arg(inst, 2);
    Op& op = ctx.Emit(H_DataCacheOperationRaised);
    op.a = a;
    op.b = b;
}

void LowerInstructionCacheOperationRaised(LowerContext& ctx, IR::Inst* inst) {
    const Off a = ctx.Arg(inst, 0);
    const Off b = ctx.Arg(inst, 1);
    Op& op = ctx.Emit(H_InstructionCacheOperationRaised);
    op.a = a;
    op.b = b;
}

void LowerISB(LowerContext& ctx, IR::Inst*) {
    if (ctx.conf.hook_isb) {
        ctx.Emit(H_ISBHook);
    }
}

void LowerGetCNTPCT(LowerContext& ctx, IR::Inst* inst) {
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(H_GetCNTPCT);
    op.d = d;
    op.e = (!ctx.conf.wall_clock_cntpct && ctx.conf.enable_cycle_counting) ? 1 : 0;
}

void LowerConstant(LowerContext& ctx, IR::Inst* inst, u64 value) {
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(H_LoadConst);
    op.d = d;
    op.imm = value;
}

void LowerGetCNTFRQ(LowerContext& ctx, IR::Inst* inst) {
    LowerConstant(ctx, inst, ctx.conf.cntfrq_el0);
}

void LowerGetCTR(LowerContext& ctx, IR::Inst* inst) {
    LowerConstant(ctx, inst, ctx.conf.ctr_el0);
}

void LowerGetDCZID(LowerContext& ctx, IR::Inst* inst) {
    LowerConstant(ctx, inst, ctx.conf.dczid_el0);
}

void LowerGetTPIDR(LowerContext& ctx, IR::Inst* inst) {
    const Off d = ctx.Dst(inst);
    ctx.Emit(H_GetTPIDR).d = d;
}

void LowerGetTPIDRRO(LowerContext& ctx, IR::Inst* inst) {
    const Off d = ctx.Dst(inst);
    ctx.Emit(H_GetTPIDRRO).d = d;
}

void LowerSetTPIDR(LowerContext& ctx, IR::Inst* inst) {
    const Off a = ctx.Arg(inst, 0);
    ctx.Emit(H_SetTPIDR).a = a;
}

}

Handler SetCheckBitThenBranch(Handler fn) {
    return fn == H_SetCheckBit ? H_SetCheckBitBranch : nullptr;
}

bool IsSetPC(Handler fn) {
    return fn == H_SetPC;
}

bool IsSetX(Handler fn) {
    return fn == H_SetX;
}

bool IsSetXImm(Handler fn) {
    return fn == H_SetXImm;
}

bool PackCheckBitExit(const Op* op, CompactExit& out) {
    if (op->fn != H_SetCheckBitLinks || !FitsU16(op->a)) {
        return false;
    }
    out.record.fn = H_CheckBitExit;
    out.record.a = static_cast<u16>(op->a);
    out.links = {2, 3};
    out.num_links = 2;
    out.covered = 4;
    return true;
}

Handler CheckBitBranchLinks(Handler fn) {
    return fn == H_SetCheckBitBranch ? H_SetCheckBitLinks : nullptr;
}

void RegisterA64(LowerFn* t) {
#define COMPACT(name, rec, layout) RegisterCompactForm(name, name##_T<rec>, CompactLayout::layout)
    COMPACT(H_GetW, OpCE, DABE);
    COMPACT(H_GetX, OpCE, DABE);
    COMPACT(H_GetS, OpCE, DABE);
    COMPACT(H_GetD, OpCE, DABE);
    COMPACT(H_GetQ, OpCE, DABE);
    COMPACT(H_GetSP, OpC, DABC);
    COMPACT(H_SetW, OpCE, DABE);
    COMPACT(H_SetX, OpCE, DABE);
    COMPACT(H_SetXPair, OpC, DABC);
    COMPACT(H_SetXImm, OpCW, EW);
    COMPACT(H_SetS, OpCE, DABE);
    COMPACT(H_SetD, OpCE, DABE);
    COMPACT(H_SetQ, OpCE, DABE);
    COMPACT(H_SetSP, OpC, DABC);
    COMPACT(H_SetPC, OpC, DABC);
#undef COMPACT
#define REG(opc, fn) t[static_cast<std::size_t>(Opcode::opc)] = fn
    REG(A64SetCheckBit, LowerSink<H_SetCheckBit>);
    REG(A64GetCFlag, LowerNullary<H_GetCFlag>);
    REG(A64GetNZCVRaw, LowerNullary<H_GetNZCVRaw>);
    REG(A64SetNZCVRaw, LowerSink<H_SetNZCV>);
    REG(A64SetNZCV, LowerSetNZCV);
    REG(A64GetW, LowerGetReg<H_GetW>);
    REG(A64GetX, LowerGetReg<H_GetX>);
    REG(A64GetS, LowerGetVec<H_GetS>);
    REG(A64GetD, LowerGetVec<H_GetD>);
    REG(A64GetQ, LowerGetVec<H_GetQ>);
    REG(A64GetSP, LowerGetSP);
    REG(A64GetFPCR, LowerNullary<H_GetFPCR>);
    REG(A64GetFPSR, LowerNullary<H_GetFPSR>);
    REG(A64SetW, LowerSetReg<H_SetW>);
    REG(A64SetX, LowerSetReg<H_SetX>);
    REG(A64SetS, LowerSetVec<H_SetS>);
    REG(A64SetD, LowerSetVec<H_SetD>);
    REG(A64SetQ, LowerSetQ);
    REG(A64SetSP, LowerSetSP);
    REG(A64SetFPCR, LowerSink<H_SetFPCR>);
    REG(A64SetFPSR, LowerSink<H_SetFPSR>);
    REG(A64SetPC, LowerSink<H_SetPC>);
    REG(A64CallSupervisor, LowerCallSupervisor);
    REG(A64ExceptionRaised, LowerExceptionRaised);
    REG(A64DataCacheOperationRaised, LowerDataCacheOperationRaised);
    REG(A64InstructionCacheOperationRaised, LowerInstructionCacheOperationRaised);
    REG(A64DataSynchronizationBarrier, LowerNoArgs<H_DSB>);
    REG(A64DataMemoryBarrier, LowerNoArgs<H_DMB>);
    REG(A64InstructionSynchronizationBarrier, LowerISB);
    REG(A64GetCNTFRQ, LowerGetCNTFRQ);
    REG(A64GetCNTPCT, LowerGetCNTPCT);
    REG(A64GetCTR, LowerGetCTR);
    REG(A64GetDCZID, LowerGetDCZID);
    REG(A64GetTPIDR, LowerGetTPIDR);
    REG(A64GetTPIDRRO, LowerGetTPIDRRO);
    REG(A64SetTPIDR, LowerSetTPIDR);
    REG(A64ClearExclusive, LowerNoArgs<H_ClearExclusive>);
#undef REG
}

void AddA64FusedPairs(AddFused add) {
    constexpr Handler getx = H_GetX_T<OpCE, false>;
    constexpr Handler setw = H_SetW_T<OpCE, false>;
    constexpr Handler setx = H_SetX_T<OpCE, false>;
    constexpr Handler setx_imm = H_SetXImm_T<OpCW, false>;
    constexpr Handler getsp = H_GetSP_T<OpC, false>;
    constexpr Handler add64imm = H_Add64Imm_T<OpC, false>;
    add(setw, sizeof(OpCE), setw, H_SetW_T<OpCE, false, setw>);
    add(setx, sizeof(OpCE), setw, H_SetX_T<OpCE, false, setw>);
    add(setx, sizeof(OpCE), setx, H_SetX_T<OpCE, false, setx>);
    add(setx_imm, sizeof(OpCW), setx_imm, H_SetXImm_T<OpCW, false, setx_imm>);
    add(getsp, sizeof(OpC), add64imm, H_GetSP_T<OpC, false, add64imm>);
    add(add64imm, sizeof(OpC), setx, H_Add64Imm_T<OpC, false, setx>);
    constexpr Handler add64imm_setx = H_Add64Imm_T<OpC, false, setx>;
    add(getx, sizeof(OpCE), add64imm_setx, H_GetX_T<OpCE, false, add64imm_setx>);
    add(setw, sizeof(OpCE), setx, H_SetW_T<OpCE, false, setx>);
    add(setx, sizeof(OpCE), add64imm, H_SetX_T<OpCE, false, add64imm>);
    add(setx, sizeof(OpCE), setx_imm, H_SetX_T<OpCE, false, setx_imm>);
}

}
