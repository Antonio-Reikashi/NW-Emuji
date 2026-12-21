// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dynarmic/backend/interp/lower.h"
#include "dynarmic/common/crypto/sm4.h"

namespace Dynarmic::Backend::Interp {

namespace {

using Opcode = IR::Opcode;

#define CRC(name, insn, reg)                                                                                      \
    IH(H_##name) {                                                                                                \
        (void)s;                                                                                                  \
        u32 r;                                                                                                    \
        asm(".arch_extension crc\n\t" insn " %w0, %w1, %" reg "2" : "=r"(r) : "r"(W(v, op->a)), "r"(X(v, op->b))); \
        SetW(v, op->d, r);                                                                                        \
        NEXT();                                                                                                   \
    }

CRC(CRC32CB, "crc32cb", "w")
CRC(CRC32CH, "crc32ch", "w")
CRC(CRC32CW, "crc32cw", "w")
CRC(CRC32CX, "crc32cx", "x")
CRC(CRC32B, "crc32b", "w")
CRC(CRC32H, "crc32h", "w")
CRC(CRC32W, "crc32w", "w")
CRC(CRC32X, "crc32x", "x")

#undef CRC

IH(H_AESDecryptSingleRound) {
    (void)s;
    uint8x16_t r = vdupq_n_u8(0);
    asm(".arch_extension aes\n\taesd %0.16b, %1.16b" : "+w"(r) : "w"(Q(v, op->a)));
    SetQ(v, op->d, r);
    NEXT();
}

IH(H_AESEncryptSingleRound) {
    (void)s;
    uint8x16_t r = vdupq_n_u8(0);
    asm(".arch_extension aes\n\taese %0.16b, %1.16b" : "+w"(r) : "w"(Q(v, op->a)));
    SetQ(v, op->d, r);
    NEXT();
}

IH(H_AESInverseMixColumns) {
    (void)s;
    uint8x16_t r;
    asm(".arch_extension aes\n\taesimc %0.16b, %1.16b" : "=w"(r) : "w"(Q(v, op->a)));
    SetQ(v, op->d, r);
    NEXT();
}

IH(H_AESMixColumns) {
    (void)s;
    uint8x16_t r;
    asm(".arch_extension aes\n\taesmc %0.16b, %1.16b" : "=w"(r) : "w"(Q(v, op->a)));
    SetQ(v, op->d, r);
    NEXT();
}

IH(H_SM4AccessSubstitutionBox) {
    (void)s;
    const auto index = static_cast<u8>(W(v, op->a));
    SetW(v, op->d, Common::Crypto::sm4_sbox[index]);
    NEXT();
}

IH(H_SHA256H) {
    (void)s;
    uint8x16_t x = Q(v, op->a);
    asm(".arch_extension sha2\n\tsha256h %q0, %q1, %2.4s" : "+w"(x) : "w"(Q(v, op->b)), "w"(Q(v, op->c)));
    SetQ(v, op->d, x);
    NEXT();
}

IH(H_SHA256H2) {
    (void)s;
    uint8x16_t y = Q(v, op->b);
    asm(".arch_extension sha2\n\tsha256h2 %q0, %q1, %2.4s" : "+w"(y) : "w"(Q(v, op->a)), "w"(Q(v, op->c)));
    SetQ(v, op->d, y);
    NEXT();
}

IH(H_SHA256SU0) {
    (void)s;
    uint8x16_t a = Q(v, op->a);
    asm(".arch_extension sha2\n\tsha256su0 %0.4s, %1.4s" : "+w"(a) : "w"(Q(v, op->b)));
    SetQ(v, op->d, a);
    NEXT();
}

IH(H_SHA256SU1) {
    (void)s;
    uint8x16_t a = Q(v, op->a);
    asm(".arch_extension sha2\n\tsha256su1 %0.4s, %1.4s, %2.4s" : "+w"(a) : "w"(Q(v, op->b)), "w"(Q(v, op->c)));
    SetQ(v, op->d, a);
    NEXT();
}

template<Handler fn>
void Unary(LowerContext& ctx, IR::Inst* inst) {
    LowerUnary(ctx, inst, fn);
}
template<Handler fn>
void Binary(LowerContext& ctx, IR::Inst* inst) {
    LowerBinary(ctx, inst, fn);
}
template<Handler fn>
void Ternary(LowerContext& ctx, IR::Inst* inst) {
    LowerTernary(ctx, inst, fn);
}

void LowerSHA256Hash(LowerContext& ctx, IR::Inst* inst) {
    const bool part1 = inst->GetArg(3).GetU1();
    LowerTernary(ctx, inst, part1 ? H_SHA256H : H_SHA256H2);
}

}

void RegisterCrypto(LowerFn* t) {
#define REG(opc, fn) t[static_cast<std::size_t>(Opcode::opc)] = fn
    REG(CRC32Castagnoli8, Binary<H_CRC32CB>);
    REG(CRC32Castagnoli16, Binary<H_CRC32CH>);
    REG(CRC32Castagnoli32, Binary<H_CRC32CW>);
    REG(CRC32Castagnoli64, Binary<H_CRC32CX>);
    REG(CRC32ISO8, Binary<H_CRC32B>);
    REG(CRC32ISO16, Binary<H_CRC32H>);
    REG(CRC32ISO32, Binary<H_CRC32W>);
    REG(CRC32ISO64, Binary<H_CRC32X>);
    REG(AESDecryptSingleRound, Unary<H_AESDecryptSingleRound>);
    REG(AESEncryptSingleRound, Unary<H_AESEncryptSingleRound>);
    REG(AESInverseMixColumns, Unary<H_AESInverseMixColumns>);
    REG(AESMixColumns, Unary<H_AESMixColumns>);
    REG(SM4AccessSubstitutionBox, Unary<H_SM4AccessSubstitutionBox>);
    REG(SHA256Hash, LowerSHA256Hash);
    REG(SHA256MessageSchedule0, Binary<H_SHA256SU0>);
    REG(SHA256MessageSchedule1, Ternary<H_SHA256SU1>);
#undef REG
}

}
