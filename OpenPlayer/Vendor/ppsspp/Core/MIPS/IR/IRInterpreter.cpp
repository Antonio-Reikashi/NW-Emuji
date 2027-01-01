#include <algorithm>
#include <cstddef>
#include <cstring>
#include <array>
#include <utility>
#include <vector>
#include <cmath>

#include "ppsspp_config.h"

#include "Common/BitSet.h"
#include "Common/BitScan.h"
#include "Common/Common.h"
#include "Common/CommonFuncs.h"
#include "Common/Data/Convert/SmallDataConvert.h"
#include "Common/Math/math_util.h"
#include "Common/Math/SIMDHeaders.h"
#include "Core/Core.h"
#include "Core/CoreTiming.h"
#include "Core/Debugger/Breakpoints.h"
#include "Core/HLE/HLE.h"
#include "Core/HLE/ReplaceTables.h"
#include "Core/HW/MMIO.h"
#include "Core/MemFault.h"
#include "Core/MemMap.h"
#include "Core/MIPS/MIPS.h"
#include "Core/MIPS/MIPSTables.h"
#include "Core/MIPS/MIPSVFPUUtils.h"
#include "Core/MIPS/IR/IRInst.h"
#include "Core/MIPS/IR/IRInterpreter.h"
#include "Core/System.h"
#include "Core/MIPS/MIPSTracer.h"

#ifdef mips
// Why do MIPS compilers define something so generic?  Try to keep defined, at least...
#undef mips
#define mips mips
#endif

alignas(16) static const float vec4InitValues[8][4] = {
	{ 0.0f, 0.0f, 0.0f, 0.0f },
	{ 1.0f, 1.0f, 1.0f, 1.0f },
	{ -1.0f, -1.0f, -1.0f, -1.0f },
	{ 1.0f, 0.0f, 0.0f, 0.0f },
	{ 0.0f, 1.0f, 0.0f, 0.0f },
	{ 0.0f, 0.0f, 1.0f, 0.0f },
	{ 0.0f, 0.0f, 0.0f, 1.0f },
};

alignas(16) static const uint32_t signBits[4] = {
	0x80000000, 0x80000000, 0x80000000, 0x80000000,
};

alignas(16) static const uint32_t noSignMask[4] = {
	0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF, 0x7FFFFFFF,
};

alignas(16) static const uint32_t lowBytesMask[4] = {
	0x000000FF, 0x000000FF, 0x000000FF, 0x000000FF,
};

u32 IRRunBreakpoint(u32 pc) {
	// Did we already hit one?
	if (coreState != CORE_RUNNING_CPU && coreState != CORE_NEXTFRAME)
		return 1;

	g_breakpoints.ExecBreakPoint(pc);
	return coreState != CORE_RUNNING_CPU ? 1 : 0;
}

u32 IRRunMemCheck(u32 pc, u32 addr) {
	// Did we already hit one?
	if (coreState != CORE_RUNNING_CPU && coreState != CORE_NEXTFRAME)
		return 1;

	g_breakpoints.ExecOpMemCheck(addr, pc);
	return coreState != CORE_RUNNING_CPU ? 1 : 0;
}

// LoadKernel* and StoreKernel*: memory, or a hardware register, like the interpreter's loads and stores.
template <int size>
static bool IsValidAlignedAddress(const Memory::AddressSpace &space, u32 addr) {
	switch (size) {
	case 1: return space.IsValidAddress(addr);
	case 2: return space.IsValid2AlignedAddress(addr);
	default: return space.IsValid4AlignedAddress(addr);
	}
}

template <int size, bool sign>
static u32 RunKernelLoad(MIPSState *mips, u32 addr) {
	u32 value;
	if (IsValidAlignedAddress<size>(*mips->space, addr)) {
		switch (size) {
		case 1: value = mips->space->ReadUnchecked_U8(addr); break;
		case 2: value = mips->space->ReadUnchecked_U16(addr); break;
		default: value = mips->space->ReadUnchecked_U32(addr); break;
		}
	} else if (Memory::IsMMIOAccess(addr)) {
		value = MMIO::Read(mips, addr, size);
	} else {
		Core_MemoryException(addr, size, mips->pc, MemoryExceptionType::READ_WORD, "kernel load");
		return 0;
	}
	if (sign)
		value = size == 1 ? SignExtend8ToU32(value) : SignExtend16ToU32(value);
	return value;
}

template <int size>
static void RunKernelStore(MIPSState *mips, u32 addr, u32 value) {
	if (IsValidAlignedAddress<size>(*mips->space, addr)) {
		switch (size) {
		case 1: mips->space->WriteUnchecked_U8((u8)value, addr); break;
		case 2: mips->space->WriteUnchecked_U16((u16)value, addr); break;
		default: mips->space->WriteUnchecked_U32(value, addr); break;
		}
	} else if (Memory::IsMMIOAccess(addr)) {
		MMIO::Write(mips, addr, size, value);
	} else {
		Core_MemoryException(addr, size, mips->pc, MemoryExceptionType::WRITE_WORD, "kernel store");
	}
}

u32 IRRunKernelLoad(MIPSState *mips, u32 addr, u32 op) {
	switch ((IROp)op) {
	case IROp::LoadKernel8: return RunKernelLoad<1, false>(mips, addr);
	case IROp::LoadKernel8Ext: return RunKernelLoad<1, true>(mips, addr);
	case IROp::LoadKernel16: return RunKernelLoad<2, false>(mips, addr);
	case IROp::LoadKernel16Ext: return RunKernelLoad<2, true>(mips, addr);
	default: return RunKernelLoad<4, false>(mips, addr);
	}
}

void IRRunKernelStore(MIPSState *mips, u32 addr, u32 value, u32 op) {
	switch ((IROp)op) {
	case IROp::StoreKernel8: RunKernelStore<1>(mips, addr, value); break;
	case IROp::StoreKernel16: RunKernelStore<2>(mips, addr, value); break;
	default: RunKernelStore<4>(mips, addr, value); break;
	}
}

// With GCC and Clang, each op jumps straight to the next op's handler through a table ("threaded"
// dispatch), which predicts much better than the one shared indirect jump of a switch. Other
// compilers get the switch. Ops missing from the table fall back to the switch, so they still work.
// Clang keeps one jump per op only while the shared tail stays small, and a direct goto to a handler
// label also makes it give up, leaving a single indirect jump (10-15% slower). Count the `br`s in
// the disassembly after changing the dispatch.
#if defined(__GNUC__) || defined(__clang__)
#define IR_THREADED_DISPATCH 1
#define IR_CASE(op) case IROp::op: L_##op:
#else
#define IR_CASE(op) case IROp::op:
#endif

#ifdef _DEBUG
#define IR_CHECK_ZERO_REG() if (mips->r[0] != 0) Crash();
#else
#define IR_CHECK_ZERO_REG()
#endif

#if defined(NW_PSP_IR_PIN_REGS) && defined(NW_PSP_IR_LOCAL_SPACE) && (defined(__GNUC__) || defined(__clang__))
#define IR_PIN_REGS() asm volatile("" : "+r"(space.base))
#else
#define IR_PIN_REGS() ((void)0)
#endif

#if IR_THREADED_DISPATCH
#define IR_DISPATCH do { \
	IR_PIN_REGS(); \
	if constexpr (kDirect) \
		goto **(const void *const *)((const char *)inst + handlerDelta); \
	else \
		goto *dispatch[(int)inst->op]; \
} while (false)
#define IR_NEXT do { IR_CHECK_ZERO_REG(); inst++; IR_DISPATCH; } while (false)
#else
#define IR_NEXT { IR_CHECK_ZERO_REG(); inst++; continue; }
#define IR_DISPATCH goto L_switch
#endif

// Leaves the block for pcExpr. While downcount lasts, runs the block there right away if it's
// compiled, the way IRJit::RunBlocks would after we returned (minus the call and the lookup there).
#define IR_EXIT(pcExpr) do { \
	const u32 exitPC = (pcExpr); \
	if (!chainArena || mips->downcount < 0 || !space.IsValid4AlignedAddress(exitPC)) \
		return exitPC; \
	const u32 offset = *space.GetBlockShadowEntry(exitPC); \
	if (offset <= Memory::BLOCK_SHADOW_HOOK_NO_JIT) \
		return exitPC; \
	mips->pc = exitPC; \
	inst = chainArena + offset; \
	IR_CHECK_ZERO_REG(); \
	IR_DISPATCH; \
} while (false)

#define IR_DOWNCOUNT mips->downcount

#if defined(NW_PSP_IR_LOCAL_SPACE)
#define NW_IR_REAL_SPACE (*mips->space)
#define NW_IR_REFRESH_SPACE() (space = *mips->space)
#else
#define NW_IR_REAL_SPACE space
#define NW_IR_REFRESH_SPACE() ((void)0)
#endif

#if defined(NW_PSP_IR_DIRECT_LINK)
#define IR_ENTER_LINK(link_, exitPC_) do { \
	if (mips->downcount < 0) \
		return exitPC_; \
	mips->pc = exitPC_; \
	inst = chainArena + ((link_) & IRInterpreterLinks::LINK_OFFSET_MASK); \
	if ((link_) & IRInterpreterLinks::LINK_SKIP_DOWNCOUNT) { \
		mips->downcount -= (int)inst->constant; \
		inst++; \
	} \
	IR_CHECK_ZERO_REG(); \
	IR_DISPATCH; \
} while (false)

#define IR_EXIT_CONST_SLOT(pcExpr, slotDelta) do { \
	const u32 exitPC_ = (pcExpr); \
	if (links) { \
		const u32 slot_ = (u32)(inst - chainArena) + (slotDelta); \
		u32 link_ = links->slots[slot_]; \
		if (!link_) \
			link_ = links->Resolve(NW_IR_REAL_SPACE, chainArena, slot_, exitPC_, false); \
		if (link_) \
			IR_ENTER_LINK(link_, exitPC_); \
	} \
	IR_EXIT(exitPC_); \
} while (false)
#define IR_EXIT_CONST(pcExpr) IR_EXIT_CONST_SLOT(pcExpr, 0)
#define IR_EXIT_CONST_ELSE(cond) do { \
	if (cond) \
		IR_EXIT_CONST_SLOT(inst->constant, 0); \
	IR_EXIT_CONST_SLOT(inst[1].constant, 1); \
} while (false)

#define IR_EXIT_REG(pcExpr) do { \
	const u32 exitPC_ = (pcExpr); \
	if (links) { \
		const u32 slot_ = (u32)(inst - chainArena); \
		u32 link_ = links->tags[slot_] == exitPC_ ? links->slots[slot_] : 0; \
		if (!link_ && links->relinks[slot_] < IRInterpreterLinks::MAX_RELINKS) \
			link_ = links->Resolve(NW_IR_REAL_SPACE, chainArena, slot_, exitPC_, true); \
		if (link_) \
			IR_ENTER_LINK(link_, exitPC_); \
	} \
	IR_EXIT(exitPC_); \
} while (false)
#else
#define IR_EXIT_CONST_SLOT(pcExpr, slotDelta) IR_EXIT(pcExpr)
#define IR_EXIT_CONST(pcExpr) IR_EXIT(pcExpr)
#define IR_EXIT_REG(pcExpr) IR_EXIT(pcExpr)
#define IR_EXIT_CONST_ELSE(cond) IR_EXIT((cond) ? inst->constant : inst[1].constant)
#endif

u32 IRInterpreterLinks::Resolve(const Memory::AddressSpace &space, const IRInst *arena, u32 slot, u32 exitPC, bool tagged) {
	if (tagged && relinks[slot] >= MAX_RELINKS)
		return 0;
	if (!space.IsValid4AlignedAddress(exitPC))
		return 0;
	const u32 offset = *space.GetBlockShadowEntry(exitPC);
	if (offset <= Memory::BLOCK_SHADOW_HOOK_NO_JIT)
		return 0;
	u32 link = offset;
	if (arena[offset].op == IROp::Downcount)
		link |= LINK_SKIP_DOWNCOUNT;
	slots[slot] = link;
	if (tagged) {
		tags[slot] = exitPC;
		relinks[slot]++;
	}
	incoming_[offset].push_back(slot);
	return link;
}

void IRInterpreterLinks::Resize(size_t arenaSize) {
	slotStore_.resize(arenaSize, 0);
	tagStore_.resize(arenaSize, 0);
	relinkStore_.resize(arenaSize, 0);
	slots = slotStore_.data();
	tags = tagStore_.data();
	relinks = relinkStore_.data();
}

void IRInterpreterLinks::UnlinkTarget(u32 targetOffset) {
	auto it = incoming_.find(targetOffset);
	if (it == incoming_.end())
		return;
	for (u32 slot : it->second) {
		if ((slots[slot] & LINK_OFFSET_MASK) == targetOffset) {
			slots[slot] = 0;
			if (threaded)
				threaded[slot].link = nullptr;
		}
	}
	incoming_.erase(it);
}

void IRInterpreterLinks::Clear() {
	slotStore_.clear();
	slotStore_.shrink_to_fit();
	tagStore_.clear();
	tagStore_.shrink_to_fit();
	relinkStore_.clear();
	relinkStore_.shrink_to_fit();
	incoming_.clear();
	slots = nullptr;
	tags = nullptr;
	relinks = nullptr;
}

#if IR_THREADED_DISPATCH
static const void *const *g_irDirectDispatch = nullptr;
#endif

#if defined(NW_PSP_IR_DIRECT_THREADED)
template <bool kDirect>
static u32 IRInterpretImpl(MIPSState *mips, const IRInst *inst, const IRInst *chainArena, IRInterpreterLinks *links, ptrdiff_t handlerDelta) {
#else
u32 IRInterpret(MIPSState *mips, const IRInst *inst, const IRInst *chainArena, IRInterpreterLinks *links) {
	constexpr bool kDirect = false;
	constexpr ptrdiff_t handlerDelta = 0;
#endif
#if defined(NW_PSP_IR_LOCAL_SPACE)
	Memory::AddressSpace space = *mips->space;
#else
	const Memory::AddressSpace &space = *mips->space;
#endif
	// Lets a bad guest access halt the core. Calls out to HLE and the like leave this scope.
	Memory::IRInterpreterFaultScope faultScope(true);
#if IR_THREADED_DISPATCH
	static const void *dispatch[256];
	static bool dispatchReady = false;
	if (!dispatchReady) {
		for (const void *&target : dispatch)
			target = &&L_switch;
		dispatch[(int)IROp::SetConst] = &&L_SetConst;
		dispatch[(int)IROp::SetConstF] = &&L_SetConstF;
		dispatch[(int)IROp::Add] = &&L_Add;
		dispatch[(int)IROp::Sub] = &&L_Sub;
		dispatch[(int)IROp::And] = &&L_And;
		dispatch[(int)IROp::Or] = &&L_Or;
		dispatch[(int)IROp::Xor] = &&L_Xor;
		dispatch[(int)IROp::Mov] = &&L_Mov;
		dispatch[(int)IROp::AddConst] = &&L_AddConst;
		dispatch[(int)IROp::OptAddConst] = &&L_OptAddConst;
		dispatch[(int)IROp::SubConst] = &&L_SubConst;
		dispatch[(int)IROp::AndConst] = &&L_AndConst;
		dispatch[(int)IROp::OptAndConst] = &&L_OptAndConst;
		dispatch[(int)IROp::OrConst] = &&L_OrConst;
		dispatch[(int)IROp::OptOrConst] = &&L_OptOrConst;
		dispatch[(int)IROp::XorConst] = &&L_XorConst;
		dispatch[(int)IROp::Neg] = &&L_Neg;
		dispatch[(int)IROp::Not] = &&L_Not;
		dispatch[(int)IROp::Ext8to32] = &&L_Ext8to32;
		dispatch[(int)IROp::Ext16to32] = &&L_Ext16to32;
		dispatch[(int)IROp::ReverseBits] = &&L_ReverseBits;
		dispatch[(int)IROp::Load8] = &&L_Load8;
		dispatch[(int)IROp::Load8Ext] = &&L_Load8Ext;
		dispatch[(int)IROp::Load16] = &&L_Load16;
		dispatch[(int)IROp::Load16Ext] = &&L_Load16Ext;
		dispatch[(int)IROp::Load32] = &&L_Load32;
		dispatch[(int)IROp::Load32Left] = &&L_Load32Left;
		dispatch[(int)IROp::Load32Right] = &&L_Load32Right;
		dispatch[(int)IROp::Load32Linked] = &&L_Load32Linked;
		dispatch[(int)IROp::LoadFloat] = &&L_LoadFloat;
		dispatch[(int)IROp::Store8] = &&L_Store8;
		dispatch[(int)IROp::Store16] = &&L_Store16;
		dispatch[(int)IROp::Store32] = &&L_Store32;
		dispatch[(int)IROp::Store32Left] = &&L_Store32Left;
		dispatch[(int)IROp::Store32Right] = &&L_Store32Right;
		dispatch[(int)IROp::Store32Conditional] = &&L_Store32Conditional;
		dispatch[(int)IROp::StoreFloat] = &&L_StoreFloat;
		dispatch[(int)IROp::LoadVec4] = &&L_LoadVec4;
		dispatch[(int)IROp::StoreVec4] = &&L_StoreVec4;
		dispatch[(int)IROp::LoadKernel8] = &&L_LoadKernel8;
		dispatch[(int)IROp::LoadKernel8Ext] = &&L_LoadKernel8Ext;
		dispatch[(int)IROp::LoadKernel16] = &&L_LoadKernel16;
		dispatch[(int)IROp::LoadKernel16Ext] = &&L_LoadKernel16Ext;
		dispatch[(int)IROp::LoadKernel32] = &&L_LoadKernel32;
		dispatch[(int)IROp::StoreKernel8] = &&L_StoreKernel8;
		dispatch[(int)IROp::StoreKernel16] = &&L_StoreKernel16;
		dispatch[(int)IROp::StoreKernel32] = &&L_StoreKernel32;
		dispatch[(int)IROp::Vec4Init] = &&L_Vec4Init;
		dispatch[(int)IROp::Vec4Shuffle] = &&L_Vec4Shuffle;
		dispatch[(int)IROp::Vec4Blend] = &&L_Vec4Blend;
		dispatch[(int)IROp::Vec4Mov] = &&L_Vec4Mov;
		dispatch[(int)IROp::Vec4Add] = &&L_Vec4Add;
		dispatch[(int)IROp::Vec4Sub] = &&L_Vec4Sub;
		dispatch[(int)IROp::Vec4Mul] = &&L_Vec4Mul;
		dispatch[(int)IROp::Vec4Div] = &&L_Vec4Div;
		dispatch[(int)IROp::Vec4Scale] = &&L_Vec4Scale;
		dispatch[(int)IROp::Vec4Neg] = &&L_Vec4Neg;
		dispatch[(int)IROp::Vec4Abs] = &&L_Vec4Abs;
		dispatch[(int)IROp::Vec2Unpack16To31] = &&L_Vec2Unpack16To31;
		dispatch[(int)IROp::Vec2Unpack16To32] = &&L_Vec2Unpack16To32;
		dispatch[(int)IROp::Vec4Unpack8To32] = &&L_Vec4Unpack8To32;
		dispatch[(int)IROp::Vec2Pack32To16] = &&L_Vec2Pack32To16;
		dispatch[(int)IROp::Vec2Pack31To16] = &&L_Vec2Pack31To16;
		dispatch[(int)IROp::Vec4Pack32To8] = &&L_Vec4Pack32To8;
		dispatch[(int)IROp::Vec4Pack31To8] = &&L_Vec4Pack31To8;
		dispatch[(int)IROp::Vec4DuplicateUpperBitsAndShift1] = &&L_Vec4DuplicateUpperBitsAndShift1;
		dispatch[(int)IROp::FCmpVfpuBit] = &&L_FCmpVfpuBit;
		dispatch[(int)IROp::FCmpVfpuAggregate] = &&L_FCmpVfpuAggregate;
		dispatch[(int)IROp::Vec4CmpVfpu] = &&L_Vec4CmpVfpu;
		dispatch[(int)IROp::FCmovVfpuCC] = &&L_FCmovVfpuCC;
		dispatch[(int)IROp::Vec4Min] = &&L_Vec4Min;
		dispatch[(int)IROp::Vec4Max] = &&L_Vec4Max;
		dispatch[(int)IROp::Vec4Slt] = &&L_Vec4Slt;
		dispatch[(int)IROp::Vec4Sge] = &&L_Vec4Sge;
		dispatch[(int)IROp::Vec4CvtScaledSW] = &&L_Vec4CvtScaledSW;
		dispatch[(int)IROp::Vec4VfpuDot] = &&L_Vec4VfpuDot;
		dispatch[(int)IROp::Vec4VfpuMultiDot] = &&L_Vec4VfpuMultiDot;
		dispatch[(int)IROp::Vec4VfpuCross] = &&L_Vec4VfpuCross;
		dispatch[(int)IROp::FSin] = &&L_FSin;
		dispatch[(int)IROp::FCos] = &&L_FCos;
		dispatch[(int)IROp::FRSqrt] = &&L_FRSqrt;
		dispatch[(int)IROp::FRecip] = &&L_FRecip;
		dispatch[(int)IROp::FAsin] = &&L_FAsin;
		dispatch[(int)IROp::FVSqrt] = &&L_FVSqrt;
		dispatch[(int)IROp::FExp2] = &&L_FExp2;
		dispatch[(int)IROp::FLog2] = &&L_FLog2;
		dispatch[(int)IROp::FSinCos] = &&L_FSinCos;
		dispatch[(int)IROp::FFloatToHalf2] = &&L_FFloatToHalf2;
		dispatch[(int)IROp::FHalfToFloat] = &&L_FHalfToFloat;
		dispatch[(int)IROp::ShlImm] = &&L_ShlImm;
		dispatch[(int)IROp::ShrImm] = &&L_ShrImm;
		dispatch[(int)IROp::SarImm] = &&L_SarImm;
		dispatch[(int)IROp::RorImm] = &&L_RorImm;
		dispatch[(int)IROp::Shl] = &&L_Shl;
		dispatch[(int)IROp::Shr] = &&L_Shr;
		dispatch[(int)IROp::Sar] = &&L_Sar;
		dispatch[(int)IROp::Ror] = &&L_Ror;
		dispatch[(int)IROp::Clz] = &&L_Clz;
		dispatch[(int)IROp::Slt] = &&L_Slt;
		dispatch[(int)IROp::SltU] = &&L_SltU;
		dispatch[(int)IROp::SltConst] = &&L_SltConst;
		dispatch[(int)IROp::SltUConst] = &&L_SltUConst;
		dispatch[(int)IROp::MovZ] = &&L_MovZ;
		dispatch[(int)IROp::MovNZ] = &&L_MovNZ;
		dispatch[(int)IROp::Max] = &&L_Max;
		dispatch[(int)IROp::Min] = &&L_Min;
		dispatch[(int)IROp::MtLo] = &&L_MtLo;
		dispatch[(int)IROp::MtHi] = &&L_MtHi;
		dispatch[(int)IROp::MfLo] = &&L_MfLo;
		dispatch[(int)IROp::MfHi] = &&L_MfHi;
		dispatch[(int)IROp::Mult] = &&L_Mult;
		dispatch[(int)IROp::MultU] = &&L_MultU;
		dispatch[(int)IROp::Madd] = &&L_Madd;
		dispatch[(int)IROp::MaddU] = &&L_MaddU;
		dispatch[(int)IROp::Msub] = &&L_Msub;
		dispatch[(int)IROp::MsubU] = &&L_MsubU;
		dispatch[(int)IROp::Div] = &&L_Div;
		dispatch[(int)IROp::DivU] = &&L_DivU;
		dispatch[(int)IROp::BSwap16] = &&L_BSwap16;
		dispatch[(int)IROp::BSwap32] = &&L_BSwap32;
		dispatch[(int)IROp::FAdd] = &&L_FAdd;
		dispatch[(int)IROp::FSub] = &&L_FSub;
		dispatch[(int)IROp::FMul] = &&L_FMul;
		dispatch[(int)IROp::FDiv] = &&L_FDiv;
		dispatch[(int)IROp::FMin] = &&L_FMin;
		dispatch[(int)IROp::FMax] = &&L_FMax;
		dispatch[(int)IROp::FMov] = &&L_FMov;
		dispatch[(int)IROp::FAbs] = &&L_FAbs;
		dispatch[(int)IROp::FSqrt] = &&L_FSqrt;
		dispatch[(int)IROp::FNeg] = &&L_FNeg;
		dispatch[(int)IROp::FSat0_1] = &&L_FSat0_1;
		dispatch[(int)IROp::FSatMinus1_1] = &&L_FSatMinus1_1;
		dispatch[(int)IROp::FSign] = &&L_FSign;
		dispatch[(int)IROp::FpCondFromReg] = &&L_FpCondFromReg;
		dispatch[(int)IROp::FpCondToReg] = &&L_FpCondToReg;
		dispatch[(int)IROp::FpCtrlFromReg] = &&L_FpCtrlFromReg;
		dispatch[(int)IROp::FpCtrlToReg] = &&L_FpCtrlToReg;
		dispatch[(int)IROp::VfpuCtrlToReg] = &&L_VfpuCtrlToReg;
		dispatch[(int)IROp::FRound] = &&L_FRound;
		dispatch[(int)IROp::FTrunc] = &&L_FTrunc;
		dispatch[(int)IROp::FCeil] = &&L_FCeil;
		dispatch[(int)IROp::FFloor] = &&L_FFloor;
		dispatch[(int)IROp::FCmp] = &&L_FCmp;
		dispatch[(int)IROp::FCvtSW] = &&L_FCvtSW;
		dispatch[(int)IROp::FCvtWS] = &&L_FCvtWS;
		dispatch[(int)IROp::FCvtScaledSW] = &&L_FCvtScaledSW;
		dispatch[(int)IROp::FCvtScaledWS] = &&L_FCvtScaledWS;
		dispatch[(int)IROp::FMovFromGPR] = &&L_FMovFromGPR;
		dispatch[(int)IROp::OptFCvtSWFromGPR] = &&L_OptFCvtSWFromGPR;
		dispatch[(int)IROp::FMovToGPR] = &&L_FMovToGPR;
		dispatch[(int)IROp::OptFMovToGPRShr8] = &&L_OptFMovToGPRShr8;
		dispatch[(int)IROp::ExitToConst] = &&L_ExitToConst;
		dispatch[(int)IROp::ExitToReg] = &&L_ExitToReg;
		dispatch[(int)IROp::OptExitToConstIfEqElse] = &&L_OptExitToConstIfEqElse;
		dispatch[(int)IROp::OptExitToConstIfNeqElse] = &&L_OptExitToConstIfNeqElse;
		dispatch[(int)IROp::OptExitToConstIfGtZElse] = &&L_OptExitToConstIfGtZElse;
		dispatch[(int)IROp::OptExitToConstIfGeZElse] = &&L_OptExitToConstIfGeZElse;
		dispatch[(int)IROp::OptExitToConstIfLtZElse] = &&L_OptExitToConstIfLtZElse;
		dispatch[(int)IROp::OptExitToConstIfLeZElse] = &&L_OptExitToConstIfLeZElse;
		dispatch[(int)IROp::ExitToConstIfEq] = &&L_ExitToConstIfEq;
		dispatch[(int)IROp::ExitToConstIfNeq] = &&L_ExitToConstIfNeq;
		dispatch[(int)IROp::ExitToConstIfGtZ] = &&L_ExitToConstIfGtZ;
		dispatch[(int)IROp::ExitToConstIfGeZ] = &&L_ExitToConstIfGeZ;
		dispatch[(int)IROp::ExitToConstIfLtZ] = &&L_ExitToConstIfLtZ;
		dispatch[(int)IROp::ExitToConstIfLeZ] = &&L_ExitToConstIfLeZ;
		dispatch[(int)IROp::Downcount] = &&L_Downcount;
		dispatch[(int)IROp::SetPC] = &&L_SetPC;
		dispatch[(int)IROp::SetPCConst] = &&L_SetPCConst;
		dispatch[(int)IROp::Syscall] = &&L_Syscall;
		dispatch[(int)IROp::SyscallUnresolved] = &&L_SyscallUnresolved;
		dispatch[(int)IROp::ExitToPC] = &&L_ExitToPC;
		dispatch[(int)IROp::Interpret] = &&L_Interpret;
		dispatch[(int)IROp::CallReplacement] = &&L_CallReplacement;
		dispatch[(int)IROp::SetCtrlVFPU] = &&L_SetCtrlVFPU;
		dispatch[(int)IROp::SetCtrlVFPUReg] = &&L_SetCtrlVFPUReg;
		dispatch[(int)IROp::SetCtrlVFPUFReg] = &&L_SetCtrlVFPUFReg;
		dispatch[(int)IROp::ApplyRoundingMode] = &&L_ApplyRoundingMode;
		dispatch[(int)IROp::RestoreRoundingMode] = &&L_RestoreRoundingMode;
		dispatch[(int)IROp::UpdateRoundingMode] = &&L_UpdateRoundingMode;
		dispatch[(int)IROp::Break] = &&L_Break;
		dispatch[(int)IROp::Breakpoint] = &&L_Breakpoint;
		dispatch[(int)IROp::MemoryCheck] = &&L_MemoryCheck;
		dispatch[(int)IROp::ValidateAddress8] = &&L_ValidateAddress8;
		dispatch[(int)IROp::ValidateAddress16] = &&L_ValidateAddress16;
		dispatch[(int)IROp::ValidateAddress32] = &&L_ValidateAddress32;
		dispatch[(int)IROp::ValidateAddress128] = &&L_ValidateAddress128;
		dispatch[(int)IROp::LogIRBlock] = &&L_LogIRBlock;
		dispatch[(int)IROp::Nop] = &&L_Nop;
		dispatch[(int)IROp::Bad] = &&L_Bad;
#if defined(NW_PSP_IR_FUSE_DOWNCOUNT)
		dispatch[(int)IROp::NWDcExit] = &&L_NWDcExit;
		dispatch[(int)IROp::NWDcExitIfEq] = &&L_NWDcExitIfEq;
		dispatch[(int)IROp::NWDcExitIfNeq] = &&L_NWDcExitIfNeq;
		dispatch[(int)IROp::NWDcExitToReg] = &&L_NWDcExitToReg;
		dispatch[(int)IROp::NWDcLoad32] = &&L_NWDcLoad32;
		dispatch[(int)IROp::NWDcSetConst] = &&L_NWDcSetConst;
		dispatch[(int)IROp::NWDcOptAddConst] = &&L_NWDcOptAddConst;
		dispatch[(int)IROp::NWDcLoadFloat] = &&L_NWDcLoadFloat;
		dispatch[(int)IROp::NWDcMov] = &&L_NWDcMov;
		dispatch[(int)IROp::NWJrRa] = &&L_NWJrRa;
		dispatch[(int)IROp::NWDcSetConstx2] = &&L_NWDcSetConstx2;
#endif
#if defined(NW_PSP_IR_SUPERINST)
		dispatch[(int)IROp::NWLoad32x2] = &&L_NWLoad32x2;
		dispatch[(int)IROp::NWStore32x2] = &&L_NWStore32x2;
		dispatch[(int)IROp::NWSetConstx2] = &&L_NWSetConstx2;
		dispatch[(int)IROp::NWLoadFloatx2] = &&L_NWLoadFloatx2;
		dispatch[(int)IROp::NWStoreFloatx2] = &&L_NWStoreFloatx2;
		dispatch[(int)IROp::NWMovx2] = &&L_NWMovx2;
		dispatch[(int)IROp::NWSetConstExit] = &&L_NWSetConstExit;
		dispatch[(int)IROp::NWSetConstStore32] = &&L_NWSetConstStore32;
		dispatch[(int)IROp::NWLoad32AddConst] = &&L_NWLoad32AddConst;
		dispatch[(int)IROp::NWLoad32x3] = &&L_NWLoad32x3;
		dispatch[(int)IROp::NWStore32x3] = &&L_NWStore32x3;
		dispatch[(int)IROp::NWSetConstExitIfEq] = &&L_NWSetConstExitIfEq;
		dispatch[(int)IROp::NWSetConstExitIfNeq] = &&L_NWSetConstExitIfNeq;
		dispatch[(int)IROp::NWAndConstExitToReg] = &&L_NWAndConstExitToReg;
		dispatch[(int)IROp::NWStore32Load32] = &&L_NWStore32Load32;
#endif
#define NW_FUSED_GEN_DISPATCH
#include "Core/MIPS/IR/IRFusedGen.h"
#undef NW_FUSED_GEN_DISPATCH
		if constexpr (kDirect)
			g_irDirectDispatch = dispatch;
		dispatchReady = true;
	}
#endif
#if defined(NW_PSP_IR_DIRECT_THREADED)
	if (!inst)
		return 0;
#endif

	while (true) {
	L_switch:
		switch (inst->op) {
#include "Core/MIPS/IR/IRInterpreterOps.inl"

		IR_CASE(Nop)  // Unused, add a break if we start using it to avoid UNREACHABLE.
		IR_CASE(Bad)
		default:
			// Unimplemented IR op. Bad. We define it as unreachable so the compiler can optimize better (remove the range check).
			UNREACHABLE();
			IR_NEXT;
		}
	}

	// We should not reach here anymore.
	return 0;
}

#if defined(NW_PSP_IR_DIRECT_THREADED)
u32 IRInterpret(MIPSState *mips, const IRInst *inst, const IRInst *chainArena, IRInterpreterLinks *links) {
	return IRInterpretImpl<false>(mips, inst, chainArena, links, 0);
}
#endif

#if IR_THREADED_DISPATCH && defined(NW_PSP_IR_DIRECT_THREADED)
u32 IRInterpretDirect(MIPSState *mips, const IRInst *inst, const IRInst *arena, IRInterpreterLinks *links, const void *const *handlers) {
	return IRInterpretImpl<true>(mips, inst, arena, links, (const char *)handlers - (const char *)arena);
}

const void *const *IRInterpretDirectTable(MIPSState *mips) {
	IRInterpretImpl<true>(mips, nullptr, nullptr, nullptr, 0);
	return g_irDirectDispatch;
}
#else
u32 IRInterpretDirect(MIPSState *mips, const IRInst *inst, const IRInst *arena, IRInterpreterLinks *links, const void *const *handlers) {
	return IRInterpret(mips, inst, arena, links);
}

const void *const *IRInterpretDirectTable(MIPSState *mips) {
	return nullptr;
}
#endif

#undef IR_NEXT
#undef IR_DISPATCH
#undef IR_EXIT
#undef IR_EXIT_CONST
#undef IR_EXIT_CONST_ELSE
#undef IR_EXIT_CONST_SLOT
#undef IR_EXIT_REG
#undef IR_ENTER_LINK
#undef NW_IR_REAL_SPACE
#undef NW_IR_REFRESH_SPACE
#undef IR_CASE
#undef IR_CHECK_ZERO_REG
#undef IR_PIN_REGS
#undef IR_DOWNCOUNT

#if defined(NW_PSP_IR_THREADED)
#if !defined(NW_PSP_IR_DIRECT_LINK)
#error "NW_PSP_IR_THREADED needs NW_PSP_IR_DIRECT_LINK"
#endif
#if !defined(__clang__) || !__has_cpp_attribute(clang::musttail)
#error "NW_PSP_IR_THREADED needs clang's musttail"
#endif

#if __has_attribute(preserve_none)
#define IR_THREADED_CC __attribute__((preserve_none))
#else
#define IR_THREADED_CC
#endif

namespace {

typedef u32 (IR_THREADED_CC *ThreadedFn)(const IRThreadedInst *, MIPSState *, u8 *, IRThreadedContext *, int, u64);

struct ThreadedFields {
	IROp op;
	union {
		u8 dest;
		u8 src3;
	};
	u8 src1;
	u8 src2;
	u32 constant;
};
static_assert(sizeof(ThreadedFields) == 8 && offsetof(IRThreadedInst, op) == 8 && offsetof(IRThreadedInst, constant) == 12, "a record's fields are 8 bytes after the handler");

inline u64 ThreadedLoadFields(const IRThreadedInst *rec) {
	u64 bits;
	memcpy(&bits, &rec->op, sizeof(bits));
	return bits;
}

struct ThreadedCursor {
	const IRThreadedInst *rec;
	ThreadedFields f;

	ThreadedCursor(const IRThreadedInst *r, u64 bits) : rec(r) { memcpy(&f, &bits, sizeof(f)); }
	const ThreadedFields *operator->() const { return &f; }
	const IRThreadedInst &operator[](int i) const { return rec[i]; }
	ThreadedCursor &operator=(const IRThreadedInst *r) {
		rec = r;
		f.op = r->op;
		f.dest = r->dest;
		f.src1 = r->src1;
		f.src2 = r->src2;
		f.constant = r->constant;
		return *this;
	}
	void operator++(int) { *this = rec + 1; }
	void operator++() { *this = rec + 1; }
	u64 Bits() const { return ThreadedLoadFields(rec); }
};

#if defined(NW_PSP_IR_SUPERINST2) || defined(NW_PSP_IR_ADDRFOLD) || defined(NW_PSP_IR_CMPBRANCH)
struct ThreadedFusedPattern {
	IROp fused;
	int length;
	IROp ops[4];
};
constexpr ThreadedFusedPattern threadedFusedPatterns[] = {
#define NW_FUSED_GEN_PATTERNS
#include "Core/MIPS/IR/IRFusedGen.h"
#undef NW_FUSED_GEN_PATTERNS
};
#endif

constexpr int ThreadedOpRecords(IROp op) {
	switch (op) {
#if defined(NW_PSP_IR_FUSE_DOWNCOUNT)
	case IROp::NWJrRa:
	case IROp::NWDcSetConstx2:
		return 3;
	case IROp::NWDcExit:
	case IROp::NWDcExitIfEq:
	case IROp::NWDcExitIfNeq:
	case IROp::NWDcExitToReg:
	case IROp::NWDcLoad32:
	case IROp::NWDcSetConst:
	case IROp::NWDcOptAddConst:
	case IROp::NWDcLoadFloat:
	case IROp::NWDcMov:
		return 2;
#endif
#if defined(NW_PSP_IR_SUPERINST)
	case IROp::NWLoad32x3:
	case IROp::NWStore32x3:
		return 3;
	case IROp::NWLoad32x2:
	case IROp::NWStore32x2:
	case IROp::NWSetConstx2:
	case IROp::NWLoadFloatx2:
	case IROp::NWStoreFloatx2:
	case IROp::NWMovx2:
	case IROp::NWSetConstExit:
	case IROp::NWSetConstStore32:
	case IROp::NWLoad32AddConst:
	case IROp::NWSetConstExitIfEq:
	case IROp::NWSetConstExitIfNeq:
	case IROp::NWAndConstExitToReg:
	case IROp::NWStore32Load32:
		return 2;
#endif
	default:
		break;
	}
#if defined(NW_PSP_IR_SUPERINST2) || defined(NW_PSP_IR_ADDRFOLD) || defined(NW_PSP_IR_CMPBRANCH)
	for (const ThreadedFusedPattern &p : threadedFusedPatterns) {
		if (p.fused == op)
			return p.length;
	}
#endif
	return 1;
}

template <typename... T>
constexpr int ThreadedRecords(T... ops) {
	return (ThreadedOpRecords(ops) + ...);
}

struct ThreadedAhead {
	const void *handler;
	u64 fields;
};

inline ThreadedAhead ThreadedLoadAhead(const IRThreadedInst *rec) {
	ThreadedAhead ahead;
	memcpy(&ahead.handler, &rec->handler, sizeof(ahead.handler));
	memcpy(&ahead.fields, &rec->op, sizeof(ahead.fields));
	return ahead;
}

constexpr bool ThreadedCallsOut(IROp op) {
	switch (op) {
	case IROp::Syscall:
	case IROp::SyscallUnresolved:
	case IROp::Interpret:
	case IROp::CallReplacement:
	case IROp::Break:
	case IROp::Breakpoint:
	case IROp::MemoryCheck:
	case IROp::ValidateAddress8:
	case IROp::ValidateAddress16:
	case IROp::ValidateAddress32:
	case IROp::ValidateAddress128:
	case IROp::LoadKernel8:
	case IROp::LoadKernel8Ext:
	case IROp::LoadKernel16:
	case IROp::LoadKernel16Ext:
	case IROp::LoadKernel32:
	case IROp::StoreKernel8:
	case IROp::StoreKernel16:
	case IROp::StoreKernel32:
		return true;
	default:
		return false;
	}
}

struct ThreadedSpace {
	u8 *base;
	IRThreadedContext *ctx;

	u8 *GetPointerUnchecked(u32 address) const {
#ifdef MASKED_PSP_MEMORY
		return base + (address & Memory::MEMVIEW32_MASK);
#else
		return base + address;
#endif
	}
	u8 ReadUnchecked_U8(u32 address) const { return *GetPointerUnchecked(address); }
	u16 ReadUnchecked_U16(u32 address) const { return *(u16_le *)GetPointerUnchecked(ctx->space.Mirrored16(address)); }
	u32 ReadUnchecked_U32(u32 address) const { return *(u32_le *)GetPointerUnchecked(address); }
	float ReadUnchecked_Float(u32 address) const { return *(float_le *)GetPointerUnchecked(address); }
	void WriteUnchecked_U8(u8 data, u32 address) const { *GetPointerUnchecked(address) = data; }
	void WriteUnchecked_U16(u16 data, u32 address) const { *(u16_le *)GetPointerUnchecked(ctx->space.Mirrored16(address)) = data; }
	void WriteUnchecked_U32(u32 data, u32 address) const { *(u32_le *)GetPointerUnchecked(address) = data; }
	void WriteUnchecked_Float(float data, u32 address) const { *(float_le *)GetPointerUnchecked(address) = data; }
	bool IsValid4AlignedAddress(u32 address) const { return ctx->space.IsValid4AlignedAddress(address); }
	u32 *GetBlockShadowEntry(u32 address) const { return ctx->space.GetBlockShadowEntry(address); }
};

#define IR_THREADED_PARAMS const IRThreadedInst *threadedRec, MIPSState *mips, u8 *threadedBase, IRThreadedContext *threadedCtx, int threadedDc, u64 threadedFields

template <IROp OP>
IR_THREADED_CC u32 ThreadedOp(IR_THREADED_PARAMS) {
	_assert_msg_(false, "IR op %d reached the threaded interpreter", (int)OP);
	mips->downcount = threadedDc;
	return mips->pc;
}

#define NW_IR_REAL_SPACE (*mips->space)
#define NW_IR_REFRESH_SPACE() (threadedCtx->space = *mips->space, space.base = threadedCtx->space.base)
#ifdef _DEBUG
#define IR_CHECK_ZERO_REG() if (mips->r[0] != 0) Crash();
#else
#define IR_CHECK_ZERO_REG()
#endif

#define IR_DOWNCOUNT (*(kCallsOut ? &mips->downcount : &threadedDc))
#define IR_RETURN(pc_) do { \
	if constexpr (!kCallsOut) \
		mips->downcount = threadedDc; \
	return (pc_); \
} while (false)

#define IR_DISPATCH do { \
	[[clang::musttail]] return ((ThreadedFn)inst.rec->handler)(inst.rec, mips, space.base, threadedCtx, IR_DOWNCOUNT, inst.Bits()); \
} while (false)
#define IR_NEXT do { \
	IR_CHECK_ZERO_REG(); \
	inst++; \
	if constexpr (kAhead > 0) { \
		if (inst.rec == threadedRec + kAhead) \
			[[clang::musttail]] return ((ThreadedFn)ahead.handler)(inst.rec, mips, space.base, threadedCtx, IR_DOWNCOUNT, ahead.fields); \
	} \
	IR_DISPATCH; \
} while (false)

#define IR_EXIT(pcExpr) do { \
	const u32 exitPC = (pcExpr); \
	if (IR_DOWNCOUNT < 0 || !space.IsValid4AlignedAddress(exitPC)) \
		IR_RETURN(exitPC); \
	const u32 offset = *space.GetBlockShadowEntry(exitPC); \
	if (offset <= Memory::BLOCK_SHADOW_HOOK_NO_JIT) \
		IR_RETURN(exitPC); \
	mips->pc = exitPC; \
	inst = chainArena + offset; \
	IR_CHECK_ZERO_REG(); \
	IR_DISPATCH; \
} while (false)

#define IR_ENTER_LINK(link_, exitPC_) do { \
	if (IR_DOWNCOUNT < 0) \
		IR_RETURN(exitPC_); \
	mips->pc = exitPC_; \
	inst = chainArena + ((link_) & IRInterpreterLinks::LINK_OFFSET_MASK); \
	if ((link_) & IRInterpreterLinks::LINK_SKIP_DOWNCOUNT) { \
		IR_DOWNCOUNT -= (int)inst->constant; \
		inst++; \
	} \
	IR_CHECK_ZERO_REG(); \
	IR_DISPATCH; \
} while (false)

#define IR_EXIT_LINKED(exitPC_, rec_, link_, slowFn) do { \
	const IRThreadedInst *const linked_ = (link_); \
	mips->pc = (exitPC_); \
	if (linked_ && IR_DOWNCOUNT >= 0) { \
		IR_DOWNCOUNT -= (int)(rec_).linkDowncount; \
		inst = linked_; \
		IR_CHECK_ZERO_REG(); \
		IR_DISPATCH; \
	} \
	[[clang::musttail]] return slowFn(inst.rec, mips, space.base, threadedCtx, IR_DOWNCOUNT, inst.Bits()); \
} while (false)
#define IR_EXIT_CONST_SLOT(pcExpr, slotDelta) do { \
	const u32 exitPC_ = (pcExpr); \
	IR_EXIT_LINKED(exitPC_, inst[slotDelta], inst[slotDelta].link, (ThreadedExitSlow<slotDelta, false>)); \
} while (false)
#define IR_EXIT_CONST(pcExpr) IR_EXIT_CONST_SLOT(pcExpr, 0)
#define IR_EXIT_CONST_ELSE(cond) do { \
	if (cond) \
		IR_EXIT_CONST_SLOT(inst->constant, 0); \
	IR_EXIT_CONST_SLOT(inst[1].constant, 1); \
} while (false)
#define IR_EXIT_REG(pcExpr) do { \
	const u32 exitPC_ = (pcExpr); \
	IR_EXIT_LINKED(exitPC_, inst[0], inst[0].tag == exitPC_ ? inst[0].link : nullptr, ThreadedExitReg); \
} while (false)

#define IR_THREADED_LOCALS \
	ThreadedSpace space{ threadedBase, threadedCtx }; \
	ThreadedCursor inst{ threadedRec, threadedFields }; \
	const IRThreadedInst *const chainArena = threadedCtx->recs; \
	IRInterpreterLinks *const links = threadedCtx->links; \
	const ThreadedAhead ahead = kAhead > 0 ? ThreadedLoadAhead(threadedRec + kAhead) : ThreadedAhead{}; \
	(void)space; (void)chainArena; (void)links; (void)ahead;

template <int kSlotDelta, bool kTagged>
[[gnu::noinline, gnu::cold]] IR_THREADED_CC u32 ThreadedExitSlow(IR_THREADED_PARAMS) {
	constexpr bool kCallsOut = false;
	constexpr int kAhead = 0;
	IR_THREADED_LOCALS
	const u32 pc = mips->pc;
	const u32 slot = (u32)(inst.rec - chainArena) + kSlotDelta;
	u32 link = links->slots[slot];
	if (kTagged && links->tags[slot] != pc)
		link = 0;
	if (!link && (!kTagged || links->relinks[slot] < IRInterpreterLinks::MAX_RELINKS))
		link = links->Resolve(*mips->space, threadedCtx->arena, slot, pc, kTagged);
	if (link) {
		IRThreadedInst &rec = const_cast<IRThreadedInst &>(chainArena[slot]);
		const IRThreadedInst *target = chainArena + (link & IRInterpreterLinks::LINK_OFFSET_MASK);
		if (link & IRInterpreterLinks::LINK_SKIP_DOWNCOUNT) {
			rec.linkDowncount = target->constant;
			target++;
		} else {
			rec.linkDowncount = 0;
		}
		rec.link = target;
		if (kTagged)
			rec.tag = pc;
		IR_ENTER_LINK(link, pc);
	}
	if (kTagged && links->relinks[slot] >= IRInterpreterLinks::MAX_RELINKS) {
		IRThreadedInst &rec = const_cast<IRThreadedInst &>(chainArena[slot]);
		rec.tag = IRThreadedInst::POLYMORPHIC_TAG;
		rec.link = nullptr;
	}
	IR_EXIT(pc);
}

IR_THREADED_CC u32 ThreadedExitReg(IR_THREADED_PARAMS) {
	constexpr bool kCallsOut = false;
	constexpr int kAhead = 0;
	IR_THREADED_LOCALS
	const u32 pc = mips->pc;
	if (inst[0].tag == IRThreadedInst::POLYMORPHIC_TAG && IR_DOWNCOUNT >= 0 && (pc & 0x3E000003) == 0x08000000 && !threadedCtx->space.IsMediaEngine()) {
		const u32 offset = *space.GetBlockShadowEntry(pc);
		if (offset > Memory::BLOCK_SHADOW_HOOK_NO_JIT) {
			inst = chainArena + offset;
			IR_CHECK_ZERO_REG();
			IR_DISPATCH;
		}
	}
	[[clang::musttail]] return ThreadedExitSlow<0, true>(inst.rec, mips, space.base, threadedCtx, IR_DOWNCOUNT, inst.Bits());
}


#define IR_CASE(op) } \
	template <> IR_THREADED_CC u32 ThreadedOp<IROp::op>(IR_THREADED_PARAMS) { \
		constexpr bool kCallsOut = ThreadedCallsOut(IROp::op); \
		constexpr int kAhead = ThreadedOpRecords(IROp::op); \
		if constexpr (kCallsOut) \
			mips->downcount = threadedDc; \
		IR_THREADED_LOCALS

#pragma clang diagnostic push
#pragma clang diagnostic error "-Wreturn-type"
[[maybe_unused]] static void ThreadedOpsBegin() {
#include "Core/MIPS/IR/IRInterpreterOps.inl"
}
#pragma clang diagnostic pop

#if defined(NW_PSP_IR_PAIRS)
template <IROp... Ops>
IR_THREADED_CC u32 ThreadedFused(IR_THREADED_PARAMS);

#undef IR_CASE
#define IR_FUSED(...) } \
	template <> IR_THREADED_CC u32 ThreadedFused<__VA_ARGS__>(IR_THREADED_PARAMS) { \
		constexpr bool kCallsOut = false; \
		constexpr int kAhead = ThreadedRecords(__VA_ARGS__); \
		static_assert(kAhead <= IR_THREADED_PAD, "fused handler reads past the record padding"); \
		IR_THREADED_LOCALS

#pragma clang diagnostic push
#pragma clang diagnostic error "-Wreturn-type"
[[maybe_unused]] static void ThreadedPairsBegin() {
#define NW_IR_PAIRS_HANDLERS
#include "Core/MIPS/IR/IRThreadedPairsGen.h"
#undef NW_IR_PAIRS_HANDLERS
}
#pragma clang diagnostic pop
#undef IR_FUSED

struct ThreadedFusedEntry {
	IROp ops[IR_THREADED_MAX_FUSED];
	u8 count;
	ThreadedFn handler;
};
const ThreadedFusedEntry threadedFused[] = {
#define NW_IR_PAIRS_TABLE
#include "Core/MIPS/IR/IRThreadedPairsGen.h"
#undef NW_IR_PAIRS_TABLE
};
#endif

template <size_t... I>
constexpr std::array<ThreadedFn, sizeof...(I)> MakeThreadedTable(std::index_sequence<I...>) {
	return { { &ThreadedOp<(IROp)I>... } };
}
const std::array<ThreadedFn, 256> threadedTable = MakeThreadedTable(std::make_index_sequence<256>());

}

u32 IRInterpretThreaded(MIPSState *mips, const IRThreadedInst *inst, IRThreadedContext *ctx) {
	Memory::IRInterpreterFaultScope faultScope(true);
	ctx->space = *mips->space;
	return ((ThreadedFn)inst->handler)(inst, mips, ctx->space.base, ctx, mips->downcount, ThreadedLoadFields(inst));
}

const void *IRThreadedHandler(IROp op) {
	return (const void *)threadedTable[(int)op];
}

const void *IRThreadedFusedHandler(const IROp *ops, int count) {
#if defined(NW_PSP_IR_PAIRS)
	if (count < 2 || count > IR_THREADED_MAX_FUSED)
		return nullptr;
	auto key = [](const IROp *o, int n) {
		u64 k = (u64)n;
		for (int i = 0; i < n; i++)
			k = (k << 8) | (u64)o[i];
		return k;
	};
	static const std::vector<std::pair<u64, ThreadedFn>> sorted = [&] {
		std::vector<std::pair<u64, ThreadedFn>> v;
		for (const ThreadedFusedEntry &e : threadedFused)
			v.emplace_back(key(e.ops, e.count), e.handler);
		std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
		return v;
	}();
	const u64 wanted = key(ops, count);
	auto it = std::lower_bound(sorted.begin(), sorted.end(), wanted, [](const std::pair<u64, ThreadedFn> &a, u64 k) { return a.first < k; });
	if (it != sorted.end() && it->first == wanted)
		return (const void *)it->second;
#endif
	return nullptr;
}

#undef IR_THREADED_PARAMS
#undef IR_DISPATCH
#undef IR_NEXT
#undef IR_EXIT
#undef IR_ENTER_LINK
#undef IR_EXIT_CONST_SLOT
#undef IR_EXIT_CONST
#undef IR_EXIT_CONST_ELSE
#undef IR_EXIT_REG
#undef IR_EXIT_LINKED
#undef IR_THREADED_LOCALS
#undef IR_DOWNCOUNT
#undef IR_RETURN
#undef NW_IR_REAL_SPACE
#undef NW_IR_REFRESH_SPACE
#undef IR_CHECK_ZERO_REG
#undef IR_CASE
#else
u32 IRInterpretThreaded(MIPSState *mips, const IRThreadedInst *inst, IRThreadedContext *ctx) {
	return 0;
}

const void *IRThreadedHandler(IROp op) {
	return nullptr;
}

const void *IRThreadedFusedHandler(const IROp *ops, int count) {
	return nullptr;
}
#endif
