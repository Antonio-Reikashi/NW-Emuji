// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWVU1KnownMask.h"
namespace NWVU1KnownMask {
namespace {
static __fi void TailLegacy(Execute target) {
    asm volatile("" : "+r"(target));
    target();
}
namespace Mask14 {
#if defined(NW_NOJIT_VU_NORMAL_PROFILE) && NW_NOJIT_VU_NORMAL_PROFILE
static __fi void KnownMaskNormalCommit(VURegs* VU, VECTOR* dst,
	const NWStaticVuNormalProfile::Result& result)
{
#if defined(NW_NOJIT_VU_BULK_MAC_COMMIT) && NW_NOJIT_VU_BULK_MAC_COMMIT
	const auto flags = NWVUFlagCommit::FromNormalFlags(result.macFlagSZ, result.statusCauseSZ,
		VU->macflag, VU->statusflag);
	if (1u) dst->i.x = result.bits[0];
	if (1u) dst->i.y = result.bits[1];
	if (1u) dst->i.z = result.bits[2];
	if (0u) dst->i.w = result.bits[3];
	VU->macflag = flags.mac;
	VU->statusflag = flags.status;
#else

	if (1u) dst->i.x = VU_MACx_UPDATE(VU, result.bits[0], false, false); else VU_MACx_CLEAR(VU);
	if (1u) dst->i.y = VU_MACy_UPDATE(VU, result.bits[1], false, false); else VU_MACy_CLEAR(VU);
	if (1u) dst->i.z = VU_MACz_UPDATE(VU, result.bits[2], false, false); else VU_MACz_CLEAR(VU);
	if (0u) dst->i.w = VU_MACw_UPDATE(VU, result.bits[3], false, false); else VU_MACw_CLEAR(VU);
	VU_STAT_UPDATE(VU, 0);
#endif
}

template <VuMacValue(*Fn)(u32, u32), bool Broadcast>
static __fi bool KnownMaskTryNormalBinary(VURegs* VU, VECTOR* dst, u32 bc)
{
	if constexpr (Fn == _vuOpADD || Fn == _vuOpSUB || Fn == _vuOpMUL)
	{
		constexpr unsigned kind = Fn == _vuOpADD ? 0 : Fn == _vuOpSUB ? 1 : 2;
		if (!NWVUNormalAttempt(VU, kind)) return false;
#if defined(NW_NOJIT_VU_NORMAL_FULLMASK) && NW_NOJIT_VU_NORMAL_FULLMASK
		if (14u == 15)
		{
			const uint32x4_t fs = vld1q_u32(VU->VF[_Fs_].UL);
			const uint32x4_t rhs = Broadcast ? vdupq_n_u32(bc) : vld1q_u32(VU->VF[_Ft_].UL);
			NWStaticVuNormalProfile::Result result;
			bool accepted;
			if constexpr (Fn == _vuOpADD)
				accepted = NWStaticVuNormalFullMask::TryAddFull(nw_vu_normal.policy, fs, rhs, result);
			else if constexpr (Fn == _vuOpSUB)
				accepted = NWStaticVuNormalFullMask::TrySubtractFull(nw_vu_normal.policy, fs, rhs, result);
			else
				accepted = NWStaticVuNormalFullMask::TryMultiplyFull(nw_vu_normal.policy, fs, rhs, result);
			if (!accepted) return false;
			KnownMaskNormalCommit(VU, dst, result);
#if defined(NW_NOJIT_VU_NORMAL_PROFILE_DIAGNOSTICS) && NW_NOJIT_VU_NORMAL_PROFILE_DIAGNOSTICS
			nw_vu_normal.hits[kind]++;
#endif
			return true;
		}
#endif
#if defined(NW_NOJIT_VU_NORMAL_KNOWNMASK) && NW_NOJIT_VU_NORMAL_KNOWNMASK
        const u32 knownMask = 14u;
        if (knownMask == 14 || knownMask == 1)
        {
            const uint32x4_t fs = vld1q_u32(VU->VF[_Fs_].UL);
            const uint32x4_t rhs = Broadcast ? vdupq_n_u32(bc) : vld1q_u32(VU->VF[_Ft_].UL);
            NWStaticVuNormalProfile::Result result;
            bool accepted;
            if constexpr (Fn == _vuOpADD)
                accepted = knownMask == 14 ?
                    NWStaticVuNormalKnownMask::TryAddXYZ(nw_vu_normal.policy, fs, rhs, result) :
                    NWStaticVuNormalKnownMask::TryAddW(nw_vu_normal.policy, fs, rhs, result);
            else if constexpr (Fn == _vuOpSUB)
                accepted = knownMask == 14 ?
                    NWStaticVuNormalKnownMask::TrySubtractXYZ(nw_vu_normal.policy, fs, rhs, result) :
                    NWStaticVuNormalKnownMask::TrySubtractW(nw_vu_normal.policy, fs, rhs, result);
            else
                accepted = knownMask == 14 ?
                    NWStaticVuNormalKnownMask::TryMultiplyXYZ(nw_vu_normal.policy, fs, rhs, result) :
                    NWStaticVuNormalKnownMask::TryMultiplyW(nw_vu_normal.policy, fs, rhs, result);
            if (!accepted) return false;
            KnownMaskNormalCommit(VU, dst, result);
#if defined(NW_NOJIT_VU_NORMAL_PROFILE_DIAGNOSTICS) && NW_NOJIT_VU_NORMAL_PROFILE_DIAGNOSTICS
            nw_vu_normal.hits[kind]++;
#endif
            return true;
        }
#endif
		u32 fs[4], rhs[4];
		for (u32 lane = 0; lane < 4; ++lane)
		{
			fs[lane] = VU->VF[_Fs_].UL[lane];
			rhs[lane] = Broadcast ? bc : VU->VF[_Ft_].UL[lane];
		}
		constexpr auto op = Fn == _vuOpADD ? NWStaticVuNormalProfile::Binary::Add :
			Fn == _vuOpSUB ? NWStaticVuNormalProfile::Binary::Subtract : NWStaticVuNormalProfile::Binary::Multiply;
		NWStaticVuNormalProfile::Result result;
		if (!NWStaticVuNormalProfile::TryBinary(nw_vu_normal.policy, op, fs, rhs, NWVUNormalHelperMask(14u), result))
			return false;
		KnownMaskNormalCommit(VU, dst, result);
#if defined(NW_NOJIT_VU_NORMAL_PROFILE_DIAGNOSTICS) && NW_NOJIT_VU_NORMAL_PROFILE_DIAGNOSTICS
		nw_vu_normal.hits[kind]++;
#endif
		return true;
	}
	return false;
}

#endif
#if defined(NW_NOJIT_VU_SIMD) && NW_NOJIT_VU_SIMD && defined(__aarch64__) && defined(__ARM_NEON)
template <VuMacValue(*Fn)(u32, u32), bool Broadcast>
static __fi bool KnownMaskTryFourLaneBinary(VURegs* VU, VECTOR* dst, u32 bc)
{
	if constexpr (Fn == _vuOpADD || Fn == _vuOpSUB || Fn == _vuOpMUL)
	{
#if defined(NW_NOJIT_VU_SIMD_MASKED) && NW_NOJIT_VU_SIMD_MASKED
		const u32 vuMask = 14u;
		if (!NWVUCanBatchMask(vuMask) || !NWVUCanStageFourLanes())
			return false;
#else
		if (14u != 15 || !NWVUCanStageFourLanes())
			return false;
#endif
		u32 fs[4], rhs[4];
		for (u32 lane = 0; lane < 4; lane++)
		{
			fs[lane] = VU->VF[_Fs_].UL[lane];
			rhs[lane] = Broadcast ? bc : VU->VF[_Ft_].UL[lane];
		}
#if defined(NW_NOJIT_VU_SIMD_MASKED) && NW_NOJIT_VU_SIMD_MASKED
		if (vuMask != 15)
		{
			const u32 helperMask = NWVUHelperMask(vuMask);
			if constexpr (Fn == _vuOpMUL)
				NWVUCommitMaskedLanes(VU, dst, NWStaticVuFpu::Mul4(fs, rhs, helperMask), vuMask);
			else
				NWVUCommitMaskedLanes(VU, dst, NWStaticVuFpu::AddSub4(fs, rhs, Fn == _vuOpSUB, helperMask), vuMask);
			return true;
		}
#endif
		if constexpr (Fn == _vuOpMUL)
			NWVUCommitFourLanes(VU, dst, NWStaticVuFpu::Mul4(fs, rhs, 15));
		else
			NWVUCommitFourLanes(VU, dst, NWStaticVuFpu::AddSub4(fs, rhs, Fn == _vuOpSUB, 15));
		return true;
	}
	return false;
}

#endif
template <VuMacValue(*Fn)(u32, u32), MACOpDst Dst>
static __fi void KnownMaskApplyBroadcast(VURegs* VU, u32 bc)
{
#if defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE
	NWVUProfileInstruction(VU, 1, Dst == MACOpDst::Acc, true, bc);
#endif
	VECTOR* dst = _getDst<Dst>(VU);
#if defined(NW_NOJIT_VU_NORMAL_PROFILE) && NW_NOJIT_VU_NORMAL_PROFILE
	if (KnownMaskTryNormalBinary<Fn, true>(VU, dst, bc)) return;
#endif
#if defined(NW_NOJIT_VU_SIMD) && NW_NOJIT_VU_SIMD && defined(__aarch64__) && defined(__ARM_NEON)
	if (KnownMaskTryFourLaneBinary<Fn, true>(VU, dst, bc))
		return;
#endif
	u32 sticky = 0;
	if (1u) { const VuMacValue rx = Fn(VU->VF[_Fs_].i.x, bc); dst->i.x = VU_MACx_UPDATE(VU, rx.bits, rx.overflow, rx.underflow); sticky |= rx.mulSticky; } else VU_MACx_CLEAR(VU);
	if (1u) { const VuMacValue ry = Fn(VU->VF[_Fs_].i.y, bc); dst->i.y = VU_MACy_UPDATE(VU, ry.bits, ry.overflow, ry.underflow); sticky |= ry.mulSticky; } else VU_MACy_CLEAR(VU);
	if (1u) { const VuMacValue rz = Fn(VU->VF[_Fs_].i.z, bc); dst->i.z = VU_MACz_UPDATE(VU, rz.bits, rz.overflow, rz.underflow); sticky |= rz.mulSticky; } else VU_MACz_CLEAR(VU);
	if (0u) { const VuMacValue rw = Fn(VU->VF[_Fs_].i.w, bc); dst->i.w = VU_MACw_UPDATE(VU, rw.bits, rw.overflow, rw.underflow); sticky |= rw.mulSticky; } else VU_MACw_CLEAR(VU);
	VU_STAT_UPDATE(VU, sticky);
}

}
static __attribute__((noinline)) void Body14ADD(u32 bc) {
    Mask14::KnownMaskApplyBroadcast<_vuOpADD, MACOpDst::Fd>(&VU1, bc);
}
static void Known14ADDi() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_ADDi);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_ADDi);
    asm volatile("" ::: "memory");
    return Body14ADD(VU1.VI[REG_I].UL);
#endif
}
static void Known14ADDq() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_ADDq);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_ADDq);
    asm volatile("" ::: "memory");
    return Body14ADD(VU1.VI[REG_Q].UL);
#endif
}
static void Known14ADDx() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_ADDx);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_ADDx);
    asm volatile("" ::: "memory");
    return Body14ADD(VU1.VF[(current >> 16) & 31u].UL[0]);
#endif
}
static void Known14ADDy() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_ADDy);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_ADDy);
    asm volatile("" ::: "memory");
    return Body14ADD(VU1.VF[(current >> 16) & 31u].UL[1]);
#endif
}
static void Known14ADDz() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_ADDz);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_ADDz);
    asm volatile("" ::: "memory");
    return Body14ADD(VU1.VF[(current >> 16) & 31u].UL[2]);
#endif
}
static void Known14ADDw() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_ADDw);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_ADDw);
    asm volatile("" ::: "memory");
    return Body14ADD(VU1.VF[(current >> 16) & 31u].UL[3]);
#endif
}
static __attribute__((noinline)) void Body14SUB(u32 bc) {
    Mask14::KnownMaskApplyBroadcast<_vuOpSUB, MACOpDst::Fd>(&VU1, bc);
}
static void Known14SUBi() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_SUBi);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_SUBi);
    asm volatile("" ::: "memory");
    return Body14SUB(VU1.VI[REG_I].UL);
#endif
}
static void Known14SUBq() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_SUBq);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_SUBq);
    asm volatile("" ::: "memory");
    return Body14SUB(VU1.VI[REG_Q].UL);
#endif
}
static void Known14SUBx() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_SUBx);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_SUBx);
    asm volatile("" ::: "memory");
    return Body14SUB(VU1.VF[(current >> 16) & 31u].UL[0]);
#endif
}
static void Known14SUBy() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_SUBy);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_SUBy);
    asm volatile("" ::: "memory");
    return Body14SUB(VU1.VF[(current >> 16) & 31u].UL[1]);
#endif
}
static void Known14SUBz() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_SUBz);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_SUBz);
    asm volatile("" ::: "memory");
    return Body14SUB(VU1.VF[(current >> 16) & 31u].UL[2]);
#endif
}
static void Known14SUBw() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_SUBw);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_SUBw);
    asm volatile("" ::: "memory");
    return Body14SUB(VU1.VF[(current >> 16) & 31u].UL[3]);
#endif
}
static __attribute__((noinline)) void Body14MUL(u32 bc) {
    Mask14::KnownMaskApplyBroadcast<_vuOpMUL, MACOpDst::Fd>(&VU1, bc);
}
static void Known14MULi() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_MULi);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_MULi);
    asm volatile("" ::: "memory");
    return Body14MUL(VU1.VI[REG_I].UL);
#endif
}
static void Known14MULq() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_MULq);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_MULq);
    asm volatile("" ::: "memory");
    return Body14MUL(VU1.VI[REG_Q].UL);
#endif
}
static void Known14MULx() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_MULx);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_MULx);
    asm volatile("" ::: "memory");
    return Body14MUL(VU1.VF[(current >> 16) & 31u].UL[0]);
#endif
}
static void Known14MULy() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_MULy);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_MULy);
    asm volatile("" ::: "memory");
    return Body14MUL(VU1.VF[(current >> 16) & 31u].UL[1]);
#endif
}
static void Known14MULz() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_MULz);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_MULz);
    asm volatile("" ::: "memory");
    return Body14MUL(VU1.VF[(current >> 16) & 31u].UL[2]);
#endif
}
static void Known14MULw() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_MULw);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 14u)
        return TailLegacy(&VU1MI_MULw);
    asm volatile("" ::: "memory");
    return Body14MUL(VU1.VF[(current >> 16) & 31u].UL[3]);
#endif
}
namespace Mask1 {
#if defined(NW_NOJIT_VU_NORMAL_PROFILE) && NW_NOJIT_VU_NORMAL_PROFILE
static __fi void KnownMaskNormalCommit(VURegs* VU, VECTOR* dst,
	const NWStaticVuNormalProfile::Result& result)
{
#if defined(NW_NOJIT_VU_BULK_MAC_COMMIT) && NW_NOJIT_VU_BULK_MAC_COMMIT
	const auto flags = NWVUFlagCommit::FromNormalFlags(result.macFlagSZ, result.statusCauseSZ,
		VU->macflag, VU->statusflag);
	if (0u) dst->i.x = result.bits[0];
	if (0u) dst->i.y = result.bits[1];
	if (0u) dst->i.z = result.bits[2];
	if (1u) dst->i.w = result.bits[3];
	VU->macflag = flags.mac;
	VU->statusflag = flags.status;
#else

	if (0u) dst->i.x = VU_MACx_UPDATE(VU, result.bits[0], false, false); else VU_MACx_CLEAR(VU);
	if (0u) dst->i.y = VU_MACy_UPDATE(VU, result.bits[1], false, false); else VU_MACy_CLEAR(VU);
	if (0u) dst->i.z = VU_MACz_UPDATE(VU, result.bits[2], false, false); else VU_MACz_CLEAR(VU);
	if (1u) dst->i.w = VU_MACw_UPDATE(VU, result.bits[3], false, false); else VU_MACw_CLEAR(VU);
	VU_STAT_UPDATE(VU, 0);
#endif
}

template <VuMacValue(*Fn)(u32, u32), bool Broadcast>
static __fi bool KnownMaskTryNormalBinary(VURegs* VU, VECTOR* dst, u32 bc)
{
	if constexpr (Fn == _vuOpADD || Fn == _vuOpSUB || Fn == _vuOpMUL)
	{
		constexpr unsigned kind = Fn == _vuOpADD ? 0 : Fn == _vuOpSUB ? 1 : 2;
		if (!NWVUNormalAttempt(VU, kind)) return false;
#if defined(NW_NOJIT_VU_NORMAL_FULLMASK) && NW_NOJIT_VU_NORMAL_FULLMASK
		if (1u == 15)
		{
			const uint32x4_t fs = vld1q_u32(VU->VF[_Fs_].UL);
			const uint32x4_t rhs = Broadcast ? vdupq_n_u32(bc) : vld1q_u32(VU->VF[_Ft_].UL);
			NWStaticVuNormalProfile::Result result;
			bool accepted;
			if constexpr (Fn == _vuOpADD)
				accepted = NWStaticVuNormalFullMask::TryAddFull(nw_vu_normal.policy, fs, rhs, result);
			else if constexpr (Fn == _vuOpSUB)
				accepted = NWStaticVuNormalFullMask::TrySubtractFull(nw_vu_normal.policy, fs, rhs, result);
			else
				accepted = NWStaticVuNormalFullMask::TryMultiplyFull(nw_vu_normal.policy, fs, rhs, result);
			if (!accepted) return false;
			KnownMaskNormalCommit(VU, dst, result);
#if defined(NW_NOJIT_VU_NORMAL_PROFILE_DIAGNOSTICS) && NW_NOJIT_VU_NORMAL_PROFILE_DIAGNOSTICS
			nw_vu_normal.hits[kind]++;
#endif
			return true;
		}
#endif
#if defined(NW_NOJIT_VU_NORMAL_KNOWNMASK) && NW_NOJIT_VU_NORMAL_KNOWNMASK
        const u32 knownMask = 1u;
        if (knownMask == 14 || knownMask == 1)
        {
            const uint32x4_t fs = vld1q_u32(VU->VF[_Fs_].UL);
            const uint32x4_t rhs = Broadcast ? vdupq_n_u32(bc) : vld1q_u32(VU->VF[_Ft_].UL);
            NWStaticVuNormalProfile::Result result;
            bool accepted;
            if constexpr (Fn == _vuOpADD)
                accepted = knownMask == 14 ?
                    NWStaticVuNormalKnownMask::TryAddXYZ(nw_vu_normal.policy, fs, rhs, result) :
                    NWStaticVuNormalKnownMask::TryAddW(nw_vu_normal.policy, fs, rhs, result);
            else if constexpr (Fn == _vuOpSUB)
                accepted = knownMask == 14 ?
                    NWStaticVuNormalKnownMask::TrySubtractXYZ(nw_vu_normal.policy, fs, rhs, result) :
                    NWStaticVuNormalKnownMask::TrySubtractW(nw_vu_normal.policy, fs, rhs, result);
            else
                accepted = knownMask == 14 ?
                    NWStaticVuNormalKnownMask::TryMultiplyXYZ(nw_vu_normal.policy, fs, rhs, result) :
                    NWStaticVuNormalKnownMask::TryMultiplyW(nw_vu_normal.policy, fs, rhs, result);
            if (!accepted) return false;
            KnownMaskNormalCommit(VU, dst, result);
#if defined(NW_NOJIT_VU_NORMAL_PROFILE_DIAGNOSTICS) && NW_NOJIT_VU_NORMAL_PROFILE_DIAGNOSTICS
            nw_vu_normal.hits[kind]++;
#endif
            return true;
        }
#endif
		u32 fs[4], rhs[4];
		for (u32 lane = 0; lane < 4; ++lane)
		{
			fs[lane] = VU->VF[_Fs_].UL[lane];
			rhs[lane] = Broadcast ? bc : VU->VF[_Ft_].UL[lane];
		}
		constexpr auto op = Fn == _vuOpADD ? NWStaticVuNormalProfile::Binary::Add :
			Fn == _vuOpSUB ? NWStaticVuNormalProfile::Binary::Subtract : NWStaticVuNormalProfile::Binary::Multiply;
		NWStaticVuNormalProfile::Result result;
		if (!NWStaticVuNormalProfile::TryBinary(nw_vu_normal.policy, op, fs, rhs, NWVUNormalHelperMask(1u), result))
			return false;
		KnownMaskNormalCommit(VU, dst, result);
#if defined(NW_NOJIT_VU_NORMAL_PROFILE_DIAGNOSTICS) && NW_NOJIT_VU_NORMAL_PROFILE_DIAGNOSTICS
		nw_vu_normal.hits[kind]++;
#endif
		return true;
	}
	return false;
}

#endif
#if defined(NW_NOJIT_VU_SIMD) && NW_NOJIT_VU_SIMD && defined(__aarch64__) && defined(__ARM_NEON)
template <VuMacValue(*Fn)(u32, u32), bool Broadcast>
static __fi bool KnownMaskTryFourLaneBinary(VURegs* VU, VECTOR* dst, u32 bc)
{
	if constexpr (Fn == _vuOpADD || Fn == _vuOpSUB || Fn == _vuOpMUL)
	{
#if defined(NW_NOJIT_VU_SIMD_MASKED) && NW_NOJIT_VU_SIMD_MASKED
		const u32 vuMask = 1u;
		if (!NWVUCanBatchMask(vuMask) || !NWVUCanStageFourLanes())
			return false;
#else
		if (1u != 15 || !NWVUCanStageFourLanes())
			return false;
#endif
		u32 fs[4], rhs[4];
		for (u32 lane = 0; lane < 4; lane++)
		{
			fs[lane] = VU->VF[_Fs_].UL[lane];
			rhs[lane] = Broadcast ? bc : VU->VF[_Ft_].UL[lane];
		}
#if defined(NW_NOJIT_VU_SIMD_MASKED) && NW_NOJIT_VU_SIMD_MASKED
		if (vuMask != 15)
		{
			const u32 helperMask = NWVUHelperMask(vuMask);
			if constexpr (Fn == _vuOpMUL)
				NWVUCommitMaskedLanes(VU, dst, NWStaticVuFpu::Mul4(fs, rhs, helperMask), vuMask);
			else
				NWVUCommitMaskedLanes(VU, dst, NWStaticVuFpu::AddSub4(fs, rhs, Fn == _vuOpSUB, helperMask), vuMask);
			return true;
		}
#endif
		if constexpr (Fn == _vuOpMUL)
			NWVUCommitFourLanes(VU, dst, NWStaticVuFpu::Mul4(fs, rhs, 15));
		else
			NWVUCommitFourLanes(VU, dst, NWStaticVuFpu::AddSub4(fs, rhs, Fn == _vuOpSUB, 15));
		return true;
	}
	return false;
}

#endif
template <VuMacValue(*Fn)(u32, u32), MACOpDst Dst>
static __fi void KnownMaskApplyBroadcast(VURegs* VU, u32 bc)
{
#if defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE
	NWVUProfileInstruction(VU, 1, Dst == MACOpDst::Acc, true, bc);
#endif
	VECTOR* dst = _getDst<Dst>(VU);
#if defined(NW_NOJIT_VU_NORMAL_PROFILE) && NW_NOJIT_VU_NORMAL_PROFILE
	if (KnownMaskTryNormalBinary<Fn, true>(VU, dst, bc)) return;
#endif
#if defined(NW_NOJIT_VU_SIMD) && NW_NOJIT_VU_SIMD && defined(__aarch64__) && defined(__ARM_NEON)
	if (KnownMaskTryFourLaneBinary<Fn, true>(VU, dst, bc))
		return;
#endif
	u32 sticky = 0;
	if (0u) { const VuMacValue rx = Fn(VU->VF[_Fs_].i.x, bc); dst->i.x = VU_MACx_UPDATE(VU, rx.bits, rx.overflow, rx.underflow); sticky |= rx.mulSticky; } else VU_MACx_CLEAR(VU);
	if (0u) { const VuMacValue ry = Fn(VU->VF[_Fs_].i.y, bc); dst->i.y = VU_MACy_UPDATE(VU, ry.bits, ry.overflow, ry.underflow); sticky |= ry.mulSticky; } else VU_MACy_CLEAR(VU);
	if (0u) { const VuMacValue rz = Fn(VU->VF[_Fs_].i.z, bc); dst->i.z = VU_MACz_UPDATE(VU, rz.bits, rz.overflow, rz.underflow); sticky |= rz.mulSticky; } else VU_MACz_CLEAR(VU);
	if (1u) { const VuMacValue rw = Fn(VU->VF[_Fs_].i.w, bc); dst->i.w = VU_MACw_UPDATE(VU, rw.bits, rw.overflow, rw.underflow); sticky |= rw.mulSticky; } else VU_MACw_CLEAR(VU);
	VU_STAT_UPDATE(VU, sticky);
}

}
static __attribute__((noinline)) void Body1ADD(u32 bc) {
    Mask1::KnownMaskApplyBroadcast<_vuOpADD, MACOpDst::Fd>(&VU1, bc);
}
static void Known1ADDi() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_ADDi);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_ADDi);
    asm volatile("" ::: "memory");
    return Body1ADD(VU1.VI[REG_I].UL);
#endif
}
static void Known1ADDq() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_ADDq);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_ADDq);
    asm volatile("" ::: "memory");
    return Body1ADD(VU1.VI[REG_Q].UL);
#endif
}
static void Known1ADDx() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_ADDx);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_ADDx);
    asm volatile("" ::: "memory");
    return Body1ADD(VU1.VF[(current >> 16) & 31u].UL[0]);
#endif
}
static void Known1ADDy() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_ADDy);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_ADDy);
    asm volatile("" ::: "memory");
    return Body1ADD(VU1.VF[(current >> 16) & 31u].UL[1]);
#endif
}
static void Known1ADDz() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_ADDz);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_ADDz);
    asm volatile("" ::: "memory");
    return Body1ADD(VU1.VF[(current >> 16) & 31u].UL[2]);
#endif
}
static void Known1ADDw() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_ADDw);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_ADDw);
    asm volatile("" ::: "memory");
    return Body1ADD(VU1.VF[(current >> 16) & 31u].UL[3]);
#endif
}
static __attribute__((noinline)) void Body1SUB(u32 bc) {
    Mask1::KnownMaskApplyBroadcast<_vuOpSUB, MACOpDst::Fd>(&VU1, bc);
}
static void Known1SUBi() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_SUBi);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_SUBi);
    asm volatile("" ::: "memory");
    return Body1SUB(VU1.VI[REG_I].UL);
#endif
}
static void Known1SUBq() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_SUBq);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_SUBq);
    asm volatile("" ::: "memory");
    return Body1SUB(VU1.VI[REG_Q].UL);
#endif
}
static void Known1SUBx() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_SUBx);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_SUBx);
    asm volatile("" ::: "memory");
    return Body1SUB(VU1.VF[(current >> 16) & 31u].UL[0]);
#endif
}
static void Known1SUBy() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_SUBy);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_SUBy);
    asm volatile("" ::: "memory");
    return Body1SUB(VU1.VF[(current >> 16) & 31u].UL[1]);
#endif
}
static void Known1SUBz() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_SUBz);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_SUBz);
    asm volatile("" ::: "memory");
    return Body1SUB(VU1.VF[(current >> 16) & 31u].UL[2]);
#endif
}
static void Known1SUBw() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_SUBw);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_SUBw);
    asm volatile("" ::: "memory");
    return Body1SUB(VU1.VF[(current >> 16) & 31u].UL[3]);
#endif
}
static __attribute__((noinline)) void Body1MUL(u32 bc) {
    Mask1::KnownMaskApplyBroadcast<_vuOpMUL, MACOpDst::Fd>(&VU1, bc);
}
static void Known1MULi() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_MULi);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_MULi);
    asm volatile("" ::: "memory");
    return Body1MUL(VU1.VI[REG_I].UL);
#endif
}
static void Known1MULq() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_MULq);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_MULq);
    asm volatile("" ::: "memory");
    return Body1MUL(VU1.VI[REG_Q].UL);
#endif
}
static void Known1MULx() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_MULx);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_MULx);
    asm volatile("" ::: "memory");
    return Body1MUL(VU1.VF[(current >> 16) & 31u].UL[0]);
#endif
}
static void Known1MULy() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_MULy);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_MULy);
    asm volatile("" ::: "memory");
    return Body1MUL(VU1.VF[(current >> 16) & 31u].UL[1]);
#endif
}
static void Known1MULz() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_MULz);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_MULz);
    asm volatile("" ::: "memory");
    return Body1MUL(VU1.VF[(current >> 16) & 31u].UL[2]);
#endif
}
static void Known1MULw() {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return TailLegacy(&VU1MI_MULw);
#else
    const u32 current = VU1.code;
    if (TraceActive(EE.COP2) || ((current >> 21) & 15u) != 1u)
        return TailLegacy(&VU1MI_MULw);
    asm volatile("" ::: "memory");
    return Body1MUL(VU1.VF[(current >> 16) & 31u].UL[3]);
#endif
}
struct Row {Execute legacy, xyz, w;};
constexpr Row rows[] = {
    {&VU1MI_ADDi, &Known14ADDi, &Known1ADDi},
    {&VU1MI_ADDq, &Known14ADDq, &Known1ADDq},
    {&VU1MI_ADDx, &Known14ADDx, &Known1ADDx},
    {&VU1MI_ADDy, &Known14ADDy, &Known1ADDy},
    {&VU1MI_ADDz, &Known14ADDz, &Known1ADDz},
    {&VU1MI_ADDw, &Known14ADDw, &Known1ADDw},
    {&VU1MI_SUBi, &Known14SUBi, &Known1SUBi},
    {&VU1MI_SUBq, &Known14SUBq, &Known1SUBq},
    {&VU1MI_SUBx, &Known14SUBx, &Known1SUBx},
    {&VU1MI_SUBy, &Known14SUBy, &Known1SUBy},
    {&VU1MI_SUBz, &Known14SUBz, &Known1SUBz},
    {&VU1MI_SUBw, &Known14SUBw, &Known1SUBw},
    {&VU1MI_MULi, &Known14MULi, &Known1MULi},
    {&VU1MI_MULq, &Known14MULq, &Known1MULq},
    {&VU1MI_MULx, &Known14MULx, &Known1MULx},
    {&VU1MI_MULy, &Known14MULy, &Known1MULy},
    {&VU1MI_MULz, &Known14MULz, &Known1MULz},
    {&VU1MI_MULw, &Known14MULw, &Known1MULw},
};
}
Execute ResolveUpper(Execute legacy, std::uint32_t upper) {
#if defined(PCSX2_RECOMPILER_TESTS) || (defined(NW_NOJIT_VU_FPU_PROFILE) && NW_NOJIT_VU_FPU_PROFILE)
    return legacy;
#else
    if ((upper & 0xfe000000u) || (upper & 0x7ffu) == 0x2ffu || TraceActive(EE.COP2)) return legacy;
    const unsigned mask = (upper >> 21) & 15u;
    if (mask != 14 && mask != 1) return legacy;
    for (const Row& row : rows)
        if (legacy == row.legacy) return mask == 14 ? row.xyz : row.w;
    return legacy;
#endif
}
}
