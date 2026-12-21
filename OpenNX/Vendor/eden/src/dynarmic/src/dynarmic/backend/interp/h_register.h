// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "dynarmic/backend/interp/interp.h"
#include "dynarmic/frontend/A64/a64_location_descriptor.h"

namespace Dynarmic::Backend::Interp {

#define IH_SHARED(name) template<typename RecT, bool kAcc = false, Handler kNext = nullptr> void name##_T(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC

IH_SHARED(H_GetW) {
    R_OP;
    SetX(v, op->d, static_cast<u32>(s->reg[op->e]));
    NEXT();
}

IH_SHARED(H_GetX) {
    R_OP;
    SetX(v, op->d, s->reg[op->e]);
    NEXT();
}

IH_SHARED(H_GetD) {
    R_OP;
    SetQ64(v, op->d, s->vec[op->e * 2], 0);
    NEXT();
}

IH_SHARED(H_GetSP) {
    R_OP;
    SetX(v, op->d, s->sp);
    NEXT();
}

IH_SHARED(H_SetW) {
    R_OP;
    s->reg[op->e] = W(v, op->a);
    NEXT();
}

IH_SHARED(H_SetX) {
    R_OP;
    s->reg[op->e] = X(v, op->a);
    NEXT();
}

IH_SHARED(H_SetXImm) {
    R_OP;
    (void)v;
    s->reg[op->e] = op->w[0];
    NEXT();
}

IH_SHARED(H_SetSP) {
    R_OP;
    s->sp = X(v, op->a);
    NEXT();
}

IH_SHARED(H_Add32Reg) {
    R_OP;
    const u32 r_ = OPA_W + W(v, op->b);
    SetW(v, op->d, r_);
    NEXT_ACC(r_);
}

IH_SHARED(H_Add64Reg) {
    R_OP;
    const u64 r_ = OPA_X + X(v, op->b);
    SetX(v, op->d, r_);
    NEXT_ACC(r_);
}

IH_SHARED(H_Add64Lsl) {
    R_OP;
    const u64 r_ = OPA_X + (X(v, op->b) << op->c);
    SetX(v, op->d, r_);
    NEXT_ACC(r_);
}

IH_SHARED(H_Sub32Reg) {
    R_OP;
    const u32 r_ = OPA_W - W(v, op->b);
    SetW(v, op->d, r_);
    NEXT_ACC(r_);
}

IH_SHARED(H_Add32Imm) {
    R_OP;
    const u32 r_ = OPA_W + static_cast<u32>(op->imm);
    SetW(v, op->d, r_);
    NEXT_ACC(r_);
}

IH_SHARED(H_Add64Imm) {
    R_OP;
    const u64 r_ = OPA_X + op->imm;
    SetX(v, op->d, r_);
    NEXT_ACC(r_);
}

#undef IH_SHARED

#define DISPATCH_A64(new_pc)                                                                           \
    do {                                                                                               \
        const u64 next_pc_ = (new_pc);                                                                 \
        const u64 location_ = (next_pc_ & A64::LocationDescriptor::pc_mask) | s->fpcr_location;        \
        const FastEntry& entry_ = s->fast_cache[FastIndex(location_)];                                 \
        if (INTERP_LIKELY(entry_.location == location_) && INTERP_LIKELY(!HaltRequested(s))) {         \
            ENTER_BLOCK(entry_.block);                                                                 \
        }                                                                                              \
        s->pc = next_pc_;                                                                              \
        [[clang::musttail]] return T_Dispatch(reinterpret_cast<const Op*>(op), v, s, pacc);            \
    } while (0)

template<typename RecT, bool kAcc = false, Handler kNext = nullptr>
void T_SetPCDispatch64_T(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC {
    R_OP;
    DISPATCH_A64(X(v, op->a));
}

template<typename RecT, bool kAcc = false, Handler kNext = nullptr>
void T_SetPCPopRSB64_T(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC {
    R_OP;
    const u64 pc = X(v, op->a);
    const u64 location = (pc & A64::LocationDescriptor::pc_mask) | s->fpcr_location;
    const u32 index = s->rsb_ptr & (rsb_count - 1);
    s->rsb_ptr = index - 1;
    const RSBEntry& entry = s->rsb[index];
    if (INTERP_LIKELY(entry.location == location) && INTERP_LIKELY(entry.block != nullptr)) {
        ENTER_BLOCK(entry.block);
    }
    [[clang::musttail]] return T_SetPCDispatch64_T<RecT>(op_, v, s, pacc);
}

inline IH_EXTERN_R(T_IfCompact) {
    const OpC* const op = reinterpret_cast<const OpC*>(op_);
    TAKE_COMPACT_EXIT(MaskPassed(s->cpsr_nzcv, op->a));
}

}
