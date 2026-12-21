// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"

#include "VUmicro.h"
#include "VU1Trace.h"
#include "GS.h"
#include "Gif_Unit.h"
#include "MTVU.h"
#include "NWVU1DiffReplay.h"
#include "NWVU1LegacyReasons.h"
#if defined(NW_NOJIT_VU1_PLANNED) && NW_NOJIT_VU1_PLANNED
#include "NWVU1Next.h"
#endif
#if defined(NW_NOJIT_VU1_CACHED_BLOCKS) && NW_NOJIT_VU1_CACHED_BLOCKS
#include "VUops.h"
#include "Host.h"
#include "VMManager.h"
#include "IopThread/IopThreadVm.h"
#if defined(NW_NOJIT_VU1_MICRO_IDENTITY) && NW_NOJIT_VU1_MICRO_IDENTITY
#include "NWVU1MicroIdentity.h"
#endif
#include "NWVU1CachedRunner.inl"
#if NW_NOJIT_VU1_LINK_STATS
void NWVU1ReadLinkStats(u64* out, unsigned n)
{
	for (unsigned i = 0; i < n && i < NWVU1LinkStats::Count; ++i)
		out[i] = NWVU1LinkStats::counters[i].load(std::memory_order_relaxed);
}
#endif
#endif
#if defined(NW_NOJIT_VU_WORKLOAD_CAPTURE) && NW_NOJIT_VU_WORKLOAD_CAPTURE
#include "NWVU1WorkloadCapture.h"
#endif
#if defined(NW_NOJIT_VU1_PAIR_FMAC_SCAN) && NW_NOJIT_VU1_PAIR_FMAC_SCAN
#include "NWVU1PairFmacStalls.h"
#endif
#if defined(NW_NOJIT_VU1_CONFLICT_PLAN) && NW_NOJIT_VU1_CONFLICT_PLAN
#if !defined(NW_NOJIT_VU1_REGISTER_METADATA_CACHE) || !NW_NOJIT_VU1_REGISTER_METADATA_CACHE || !defined(NW_NOJIT_VU1_BORROW_METADATA) || !NW_NOJIT_VU1_BORROW_METADATA || !defined(NW_NOJIT_VU1_OWNED_CONTEXT) || !NW_NOJIT_VU1_OWNED_CONTEXT
#error "NW_NOJIT_VU1_CONFLICT_PLAN requires metadata cache, borrowing and owned context"
#endif
static_assert(REG_CLIP_FLAG == 18);
#endif
#if defined(NW_NOJIT_VU_FMAC_PAIR_ENQUEUE) && NW_NOJIT_VU_FMAC_PAIR_ENQUEUE
#if !defined(NW_NOJIT_VU1_REGISTER_METADATA_CACHE) || !NW_NOJIT_VU1_REGISTER_METADATA_CACHE
#error "NW_NOJIT_VU_FMAC_PAIR_ENQUEUE requires NW_NOJIT_VU1_REGISTER_METADATA_CACHE"
#endif
#include "NWVUFmacPairEnqueue.h"
#endif
#if defined(NW_NOJIT_VU1_OWNED_CONTEXT) && NW_NOJIT_VU1_OWNED_CONTEXT
#include "NWVU1OwnedContext.h"
#endif
#if defined(NW_NOJIT_VU1_EXECUTE_CACHE) && NW_NOJIT_VU1_EXECUTE_CACHE
#if !defined(NW_NOJIT_VU1_REGISTER_METADATA_CACHE) || !NW_NOJIT_VU1_REGISTER_METADATA_CACHE
#error "NW_NOJIT_VU1_EXECUTE_CACHE requires NW_NOJIT_VU1_REGISTER_METADATA_CACHE"
#endif
#endif
#if defined(NW_NOJIT_VU_NORMAL_PROFILE) && NW_NOJIT_VU_NORMAL_PROFILE
#include "../../../StaticArithmetic/NWStaticVuNormalVM.h"
#endif
#if defined(NW_NOJIT_VU1_REGISTER_METADATA_CACHE) && NW_NOJIT_VU1_REGISTER_METADATA_CACHE
#include "NWVU1RegisterMetadataCache.h"
static_assert(VUPIPE_NONE == 0 && VUPIPE_XGKICK < 0xff);
using NWVU1MetadataCache = NWVU1RegisterMetadata::Cache<_VURegsNum, VUPIPE_XGKICK>;
#if defined(NW_NOJIT_VU1_OWNED_CONTEXT) && NW_NOJIT_VU1_OWNED_CONTEXT
static NWVU1MetadataCache s_register_metadata_cache;
#else
static thread_local NWVU1MetadataCache s_register_metadata_cache;
#endif
#if defined(NW_NOJIT_VU1_BORROW_METADATA) && NW_NOJIT_VU1_BORROW_METADATA
#include "NWVU1MetadataBorrow.h"
using NWVU1BorrowDomain = NWVU1MetadataBorrow::Domain<NWVU1MetadataCache>;
static NWVU1BorrowDomain s_metadata_borrow_domain(s_register_metadata_cache);
#endif
#endif
#include "microVU_Divtrace.h"
#include "vu_capture.h"
#if (defined(NW_NOJIT_VU1_DISPATCH_TABLES) && NW_NOJIT_VU1_DISPATCH_TABLES) || (defined(NW_NOJIT_VU1_EXECUTE_CACHE) && NW_NOJIT_VU1_EXECUTE_CACHE)
#include "NWVU1DispatchTables.h"
#endif
#if defined(NW_NOJIT_VU1_KNOWN_MASK) && NW_NOJIT_VU1_KNOWN_MASK
#include "NWVU1KnownMask.h"
#endif
#if defined(NW_NOJIT_RUNTIME_PROFILE) && NW_NOJIT_RUNTIME_PROFILE
#include "no-jit-improvements.h"
#endif

#include <atomic>
#include <cfenv>
#include <cstring>

#if defined(NW_NOJIT_VU1_FPCR_KEEP) && NW_NOJIT_VU1_FPCR_KEEP
namespace
{
	class VU1FPControlScope
	{
	public:
		explicit VU1FPControlScope(FPControlRegister want)
			: m_prev(FPControlRegister::GetCurrent())
			, m_changed(m_prev != want)
		{
			if (m_changed)
				FPControlRegister::SetCurrent(want);
		}
		~VU1FPControlScope()
		{
			if (m_changed)
				FPControlRegister::SetCurrent(m_prev);
		}
		VU1FPControlScope(const VU1FPControlScope&) = delete;
		VU1FPControlScope& operator=(const VU1FPControlScope&) = delete;

	private:
		FPControlRegister m_prev;
		bool m_changed;
	};
}
#endif

extern void _vuFlushAll(VURegs* VU);
extern void _vuXGKICKFlush(VURegs* VU);

#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
static thread_local bool s_interpreter_worker_active = false;

bool NWVU1InterpreterWorkerActive()
{
	return s_interpreter_worker_active;
}

class NWVU1InterpreterWorkerScope final
{
public:
	NWVU1InterpreterWorkerScope()
		: m_previous(s_interpreter_worker_active)
	{
		s_interpreter_worker_active = THREAD_VU1 && CpuVU1->IsInterpreter;
	}
	~NWVU1InterpreterWorkerScope() { s_interpreter_worker_active = m_previous; }

private:
	bool m_previous;
};
#endif

#if (defined(NW_NOJIT_VU1_DISPATCH_TABLES) && NW_NOJIT_VU1_DISPATCH_TABLES) || (defined(NW_NOJIT_VU1_EXECUTE_CACHE) && NW_NOJIT_VU1_EXECUTE_CACHE)
void _vu1ExecUpper(VURegs* VU, u32* ptr, NWVU1DispatchTables::Execute execute)
#else
void _vu1ExecUpper(VURegs* VU, u32* ptr)
#endif
{
	VU->code = ptr[1];
	IdebugUPPER(VU1);
#if defined(NW_NOJIT_NOP_DISPATCH) && NW_NOJIT_NOP_DISPATCH
	if ((VU->code & 0x7ffu) == 0x2ffu)
		return;
#endif
#if (defined(NW_NOJIT_VU1_DISPATCH_TABLES) && NW_NOJIT_VU1_DISPATCH_TABLES) || (defined(NW_NOJIT_VU1_EXECUTE_CACHE) && NW_NOJIT_VU1_EXECUTE_CACHE)
	execute();
#else
	VU1_UPPER_OPCODE[VU->code & 0x3f]();
#endif
}

#if (defined(NW_NOJIT_VU1_DISPATCH_TABLES) && NW_NOJIT_VU1_DISPATCH_TABLES) || (defined(NW_NOJIT_VU1_EXECUTE_CACHE) && NW_NOJIT_VU1_EXECUTE_CACHE)
void _vu1ExecLower(VURegs* VU, u32* ptr, NWVU1DispatchTables::Execute execute)
#else
void _vu1ExecLower(VURegs* VU, u32* ptr)
#endif
{
	VU->code = ptr[0];
	IdebugLOWER(VU1);
#if (defined(NW_NOJIT_VU1_DISPATCH_TABLES) && NW_NOJIT_VU1_DISPATCH_TABLES) || (defined(NW_NOJIT_VU1_EXECUTE_CACHE) && NW_NOJIT_VU1_EXECUTE_CACHE)
	execute();
#else
	VU1_LOWER_OPCODE[VU->code >> 25]();
#endif
}

int vu1branch = 0;

#if defined(NW_NOJIT_VU1_CACHED_EBIT) && NW_NOJIT_VU1_CACHED_EBIT
static inline void NWVU1RunEbitTail(VURegs& v)
{
    VURegs* VU=&v;
    if(VU->ebit>0 && VU->ebit--==1)
    {
			VU->VIBackupCycles = 0;
			_vuFlushAll(VU);
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
			if (s_interpreter_worker_active)
				vu1Thread.interpreterRunning = false;
			else
			{
#endif
			VU0.VI[REG_VPU_STAT].UL &= ~0x100;
			vif1Regs.stat.VEW = false;
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
			}
#endif

			if(VU1.xgkickenable)
				_vuXGKICKTransfer(0, true);
			// In instant VU mode, VU1 goes WAY ahead of the CPU, making the XGKick fall way behind
			// We also have some code to update it in VIF Unpacks too, since in some games (Aggressive Inline) overwrite the XGKick data
			// VU currently flushes XGKICK on end, so this isn't needed, yet
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
			if (!s_interpreter_worker_active && INSTANT_VU1)
#else
			if (INSTANT_VU1)
#endif
				VU1.xgkicklastcycle = cpuRegs.cycle;
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
			if (s_interpreter_worker_active)
#if NW_NOJIT_VU1_CACHED_TAIL_DIFF
                if(!NWVU1DiffReplay::active)
#endif
				if (!NW_HALF_RENDER_SHADOW_RUN())
				vu1Thread.mtvuInterrupts.fetch_or(VU_Thread::InterruptFlagVUEBit, std::memory_order_release);
#endif
    }
}
#endif

static void _vu1Exec(VURegs* VU)
{
#if defined(NW_NOJIT_VU1_BORROW_METADATA) && NW_NOJIT_VU1_BORROW_METADATA
	_VURegsNum mutable_lregs;
	_VURegsNum mutable_uregs;
#define NWVU1_LOWER_SCRATCH mutable_lregs
#define NWVU1_UPPER_SCRATCH mutable_uregs
#else
	_VURegsNum lregs;
	_VURegsNum uregs;
#define NWVU1_LOWER_SCRATCH lregs
#define NWVU1_UPPER_SCRATCH uregs
#endif
	u32* ptr;
	bool stopbit = false;

	ptr = (u32*)&VU->Micro[VU->VI[REG_TPC].UL];
#if defined(NW_NOJIT_VU1_REGISTER_METADATA_CACHE) && NW_NOJIT_VU1_REGISTER_METADATA_CACHE
#if defined(NW_NOJIT_VU1_BORROW_METADATA) && NW_NOJIT_VU1_BORROW_METADATA
	NWVU1BorrowDomain::Pair metadata_pair(s_metadata_borrow_domain, VU->VI[REG_TPC].UL, ptr[0], ptr[1]);
	auto& metadata = metadata_pair.entry();
	const auto metadata_view = metadata_pair.TryBorrow(
#if defined(NW_NOJIT_NOP_DISPATCH) && NW_NOJIT_NOP_DISPATCH
		true,
#else
		false,
#endif
		TraceActive(EE.COP2),
#ifdef PCSX2_RECOMPILER_TESTS
		true
#else
		false
#endif
	);
	const _VURegsNum& uregs = metadata_view ? *metadata_view.upper : mutable_uregs;
	const _VURegsNum& lregs = metadata_view ? *metadata_view.lower : mutable_lregs;
#else
	auto& metadata = s_register_metadata_cache.BeginPair(VU->VI[REG_TPC].UL, ptr[0], ptr[1]);
#endif
#if defined(NW_NOJIT_VU1_EXECUTE_CACHE) && NW_NOJIT_VU1_EXECUTE_CACHE
#if defined(NW_NOJIT_VU1_KNOWN_MASK) && NW_NOJIT_VU1_KNOWN_MASK
    NWVU1MetadataCache::ResolveExecute(metadata, [](u32 lower, u32 upper) {
        auto dispatch = NWVU1DispatchTables::Resolve(lower, upper);
        dispatch.upper = NWVU1KnownMask::ResolveUpper(dispatch.upper, upper);
        return dispatch;
    });
#else
	NWVU1MetadataCache::ResolveExecute(metadata, NWVU1DispatchTables::Resolve);
#endif
#endif
#endif
#if defined(NW_NOJIT_VU1_DISPATCH_TABLES) && NW_NOJIT_VU1_DISPATCH_TABLES && (!defined(NW_NOJIT_VU1_EXECUTE_CACHE) || !NW_NOJIT_VU1_EXECUTE_CACHE)
	const auto dispatch = NWVU1DispatchTables::Resolve(ptr[0], ptr[1]);
#endif
	VU->VI[REG_TPC].UL += 8;

	if (ptr[1] & 0x40000000) // E flag
	{
		VU->ebit = 2;
	}
	if (ptr[1] & 0x10000000) // D flag
	{
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
		if (s_interpreter_worker_active)
		{
			if (vu1Thread.vuFBRST & 0x400)
			{
				vu1Thread.mtvuInterrupts.fetch_or(VU_Thread::InterruptFlagVUDBit, std::memory_order_release);
				stopbit = true;
			}
		}
		else
#endif
		if (VU0.VI[REG_FBRST].UL & 0x400)
		{
			VU0.VI[REG_VPU_STAT].UL |= 0x200;
			hwIntcIrq(INTC_VU1);
			stopbit = true;
		}
	}
	if (ptr[1] & 0x08000000) // T flag
	{
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
		if (s_interpreter_worker_active)
		{
			if (vu1Thread.vuFBRST & 0x800)
			{
				vu1Thread.mtvuInterrupts.fetch_or(VU_Thread::InterruptFlagVUTBit, std::memory_order_release);
				stopbit = true;
			}
		}
		else
#endif
		if (VU0.VI[REG_FBRST].UL & 0x800)
		{
			VU0.VI[REG_VPU_STAT].UL |= 0x400;
			hwIntcIrq(INTC_VU1);
			stopbit = true;
		}
	}

	//VUM_LOG("VU->cycle = %d (flags st=%x;mac=%x;clip=%x,q=%f)", VU->cycle, VU->statusflag, VU->macflag, VU->clipflag, VU->q.F);

	VU->code = ptr[1];
#if defined(NW_NOJIT_VU1_BORROW_METADATA) && NW_NOJIT_VU1_BORROW_METADATA
	if (!metadata_view)
	{
#endif
#if defined(NW_NOJIT_NOP_DISPATCH) && NW_NOJIT_NOP_DISPATCH
	if ((VU->code & 0x7ffu) == 0x2ffu)
	{
		NWVU1_UPPER_SCRATCH = {};
		NWVU1_UPPER_SCRATCH.pipe = VUPIPE_NONE;
	}
	else
#endif
#if defined(NW_NOJIT_VU1_REGISTER_METADATA_CACHE) && NW_NOJIT_VU1_REGISTER_METADATA_CACHE
	NWVU1MetadataCache::DecodeUpper(metadata, NWVU1_UPPER_SCRATCH, [&](_VURegsNum* output) {
#if defined(NW_NOJIT_VU1_DISPATCH_TABLES) && NW_NOJIT_VU1_DISPATCH_TABLES && (!defined(NW_NOJIT_VU1_EXECUTE_CACHE) || !NW_NOJIT_VU1_EXECUTE_CACHE)
		dispatch.upperRegisters(output);
#else
		VU1regs_UPPER_OPCODE[VU->code & 0x3f](output);
#endif
	});
#elif defined(NW_NOJIT_VU1_DISPATCH_TABLES) && NW_NOJIT_VU1_DISPATCH_TABLES
	dispatch.upperRegisters(&NWVU1_UPPER_SCRATCH);
#else
	VU1regs_UPPER_OPCODE[VU->code & 0x3f](&NWVU1_UPPER_SCRATCH);
#endif

#if defined(NW_NOJIT_VU1_BORROW_METADATA) && NW_NOJIT_VU1_BORROW_METADATA
	}
#endif

	u32 cyclesBeforeOp = VU1.cycle-1;

#if defined(NW_NOJIT_VU1_PAIR_FMAC_SCAN) && NW_NOJIT_VU1_PAIR_FMAC_SCAN
	const bool paired_fmac_stalls = metadata_view && !TraceActive(EE.COP2) &&
		!(ptr[1] & 0x80000000u) && uregs.pipe == VUPIPE_FMAC && lregs.pipe == VUPIPE_FMAC &&
		NWVU1PairFmacStalls::TryCombined(VU, uregs, lregs);
	if (!paired_fmac_stalls)
#endif
	_vuTestUpperStalls(VU, &uregs);

	/* check upper flags */
	if (ptr[1] & 0x80000000) // I Flag (Lower op is a float)
	{
		_vuTestPipes(VU);

		if (VU->VIBackupCycles > 0)
			VU->VIBackupCycles -= std::min((u8)(VU1.cycle - cyclesBeforeOp), VU->VIBackupCycles);

#if defined(NW_NOJIT_VU1_EXECUTE_CACHE) && NW_NOJIT_VU1_EXECUTE_CACHE
		_vu1ExecUpper(VU, ptr, metadata.upper_execute);
#elif defined(NW_NOJIT_VU1_DISPATCH_TABLES) && NW_NOJIT_VU1_DISPATCH_TABLES
		_vu1ExecUpper(VU, ptr, dispatch.upper);
#else
		_vu1ExecUpper(VU, ptr);
#endif

		VU->VI[REG_I].UL = ptr[0];
		//Lower not used, set to 0 to fill in the FMAC stall gap
		//Could probably get away with just running upper stalls, but lets not tempt fate.
#if defined(NW_NOJIT_VU1_BORROW_METADATA) && NW_NOJIT_VU1_BORROW_METADATA
		if (!metadata_view)
#endif
#if defined(NW_NOJIT_VU1_REGISTER_METADATA_CACHE) && NW_NOJIT_VU1_REGISTER_METADATA_CACHE
		NWVU1MetadataCache::DecodeLower(metadata, NWVU1_LOWER_SCRATCH, [](_VURegsNum*) {});
#else
		memset(&NWVU1_LOWER_SCRATCH, 0, sizeof(NWVU1_LOWER_SCRATCH));
#endif
	}
	else
	{
		VECTOR _VF;
		VECTOR _VFc;
		REG_VI _VI;
		REG_VI _VIc;
		int vfreg = 0;
		int vireg = 0;
		int discard = 0;

		VU->code = ptr[0];
#if defined(NW_NOJIT_VU1_BORROW_METADATA) && NW_NOJIT_VU1_BORROW_METADATA
		if (!metadata_view)
		{
#endif
		NWVU1_LOWER_SCRATCH.cycles = 0;
#if defined(NW_NOJIT_VU1_REGISTER_METADATA_CACHE) && NW_NOJIT_VU1_REGISTER_METADATA_CACHE
		NWVU1MetadataCache::DecodeLower(metadata, NWVU1_LOWER_SCRATCH, [&](_VURegsNum* output) {
#if defined(NW_NOJIT_VU1_DISPATCH_TABLES) && NW_NOJIT_VU1_DISPATCH_TABLES && (!defined(NW_NOJIT_VU1_EXECUTE_CACHE) || !NW_NOJIT_VU1_EXECUTE_CACHE)
			dispatch.lowerRegisters(output);
#else
			VU1regs_LOWER_OPCODE[VU->code >> 25](output);
#endif
		});
#elif defined(NW_NOJIT_VU1_DISPATCH_TABLES) && NW_NOJIT_VU1_DISPATCH_TABLES
		dispatch.lowerRegisters(&NWVU1_LOWER_SCRATCH);
#else
		VU1regs_LOWER_OPCODE[VU->code >> 25](&NWVU1_LOWER_SCRATCH);
#endif
#if defined(NW_NOJIT_VU1_BORROW_METADATA) && NW_NOJIT_VU1_BORROW_METADATA
		}
#endif

#if defined(NW_NOJIT_VU1_PAIR_FMAC_SCAN) && NW_NOJIT_VU1_PAIR_FMAC_SCAN
		if (paired_fmac_stalls)
			_vuTestLowerALUStalls(VU, &lregs);
		else
#endif
		_vuTestLowerStalls(VU, &lregs);
		_vuTestPipes(VU);

		if (VU->VIBackupCycles > 0)
			VU->VIBackupCycles-= std::min((u8)(VU1.cycle- cyclesBeforeOp), VU->VIBackupCycles);

#if defined(NW_NOJIT_VU1_CONFLICT_PLAN) && NW_NOJIT_VU1_CONFLICT_PLAN
        if (const auto* plan = metadata_pair.TryConflictPlan(TraceActive(EE.COP2),
#ifdef PCSX2_RECOMPILER_TESTS
            true
#else
            false
#endif
        ))
        {
            discard = (plan->flags & NWVU1MetadataCache::ConflictPlan::DiscardLower) != 0;
            vfreg = plan->save_vf;
            if (vfreg)
                _VF = VU->VF[vfreg];
            if (plan->flags & NWVU1MetadataCache::ConflictPlan::SaveClip)
            {
                _VI = VU->VI[REG_CLIP_FLAG];
                vireg = REG_CLIP_FLAG;
            }
        }
        else
        {
#endif
		if (uregs.VFwrite)
		{
			if (lregs.VFwrite == uregs.VFwrite)
			{
				//Console.Warning("*PCSX2*: Warning, VF write to the same reg in both lower/upper cycle pc=%x", VU->VI[REG_TPC].UL);
				discard = 1;
			}
			if (lregs.VFread0 == uregs.VFwrite ||
				lregs.VFread1 == uregs.VFwrite)
			{
				//Console.WriteLn("saving reg %d at pc=%x", uregs.VFwrite, VU->VI[REG_TPC].UL);
				_VF = VU->VF[uregs.VFwrite];
				vfreg = uregs.VFwrite;
			}
		}
		if (uregs.VIwrite & (1 << REG_CLIP_FLAG))
		{
			if (lregs.VIwrite & (1 << REG_CLIP_FLAG))
			{
				//Console.Warning("*PCSX2*: Warning, VI write to the same reg in both lower/upper cyclepc=%x", VU->VI[REG_TPC].UL);
				discard = 1;
			}
			if (lregs.VIread & (1 << REG_CLIP_FLAG))
			{
				//Console.Warning("*PCSX2*: Warning, VI read same cycle as write pc=%x", VU->VI[REG_TPC].UL);
				_VI = VU->VI[REG_CLIP_FLAG];
				vireg = REG_CLIP_FLAG;
			}
		}
#if defined(NW_NOJIT_VU1_CONFLICT_PLAN) && NW_NOJIT_VU1_CONFLICT_PLAN
        }
#endif

#if defined(NW_NOJIT_VU1_EXECUTE_CACHE) && NW_NOJIT_VU1_EXECUTE_CACHE
		_vu1ExecUpper(VU, ptr, metadata.upper_execute);
#elif defined(NW_NOJIT_VU1_DISPATCH_TABLES) && NW_NOJIT_VU1_DISPATCH_TABLES
		_vu1ExecUpper(VU, ptr, dispatch.upper);
#else
		_vu1ExecUpper(VU, ptr);
#endif

		if (discard == 0)
		{
			if (vfreg)
			{
				_VFc = VU->VF[vfreg];
				VU->VF[vfreg] = _VF;
			}
			if (vireg)
			{
				_VIc = VU->VI[vireg];
				VU->VI[vireg] = _VI;
			}

#if defined(NW_NOJIT_VU1_EXECUTE_CACHE) && NW_NOJIT_VU1_EXECUTE_CACHE
			_vu1ExecLower(VU, ptr, metadata.lower_execute);
#elif defined(NW_NOJIT_VU1_DISPATCH_TABLES) && NW_NOJIT_VU1_DISPATCH_TABLES
			_vu1ExecLower(VU, ptr, dispatch.lower);
#else
			_vu1ExecLower(VU, ptr);
#endif

			if (vfreg)
			{
				VU->VF[vfreg] = _VFc;
			}
			if (vireg)
			{
				VU->VI[vireg] = _VIc;
			}
		}
	}
#if defined(NW_NOJIT_VU_WORKLOAD_CAPTURE) && NW_NOJIT_VU_WORKLOAD_CAPTURE
	NWVUWorkload::ClassifyPair(uregs, lregs);
#endif
#if defined(NW_NOJIT_VU_FMAC_PAIR_ENQUEUE) && NW_NOJIT_VU_FMAC_PAIR_ENQUEUE
	if (!NWVUFmacPairEnqueue::TryDual(VU, uregs, lregs,
		(metadata.valid & 3u) == 3u, TraceActive(EE.COP2), VUPIPE_FMAC))
	{
#endif
	// Clear an FMAC read for use
	if (uregs.pipe == VUPIPE_FMAC || lregs.pipe == VUPIPE_FMAC)
		_vuClearFMAC(VU);

	_vuAddUpperStalls(VU, &uregs);
	_vuAddLowerStalls(VU, &lregs);
#if defined(NW_NOJIT_VU_FMAC_PAIR_ENQUEUE) && NW_NOJIT_VU_FMAC_PAIR_ENQUEUE
	}
#endif

	// A D- or T-bit stop cannot land between a branch and its delay slot, so
	// on a branch the countdown gets the extra pair the E bit gets. One
	// already running keeps its own schedule.
	if (stopbit)
		VU->ebit = (VU->ebit == 0 && lregs.pipe == VUPIPE_BRANCH) ? 2 : 1;

	if (VU->branch > 0)
	{
		if (VU->branch-- == 1)
		{
			VU->VI[REG_TPC].UL = VU->branchpc;

			if (VU->takedelaybranch)
			{
				//DevCon.Warning("VU1 - Branch/Jump in Delay Slot");
				VU->branch = 1;
				VU->branchpc = VU->delaybranchpc;
				VU->takedelaybranch = false;
			}
		}
	}

#if defined(NW_NOJIT_VU1_CACHED_EBIT) && NW_NOJIT_VU1_CACHED_EBIT
    NWVU1RunEbitTail(*VU);
#else
	if (VU->ebit > 0)
	{
		if (VU->ebit-- == 1)
		{
			VU->VIBackupCycles = 0;
			_vuFlushAll(VU);
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
			if (s_interpreter_worker_active)
				vu1Thread.interpreterRunning = false;
			else
			{
#endif
			VU0.VI[REG_VPU_STAT].UL &= ~0x100;
			vif1Regs.stat.VEW = false;
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
			}
#endif

			if(VU1.xgkickenable)
				_vuXGKICKTransfer(0, true);
			// In instant VU mode, VU1 goes WAY ahead of the CPU, making the XGKick fall way behind
			// We also have some code to update it in VIF Unpacks too, since in some games (Aggressive Inline) overwrite the XGKick data
			// VU currently flushes XGKICK on end, so this isn't needed, yet
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
			if (!s_interpreter_worker_active && INSTANT_VU1)
#else
			if (INSTANT_VU1)
#endif
				VU1.xgkicklastcycle = cpuRegs.cycle;
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
			if (s_interpreter_worker_active)
#if NW_NOJIT_VU1_CACHED_TAIL_DIFF
                if(!NWVU1DiffReplay::active)
#endif
				if (!NW_HALF_RENDER_SHADOW_RUN())
				vu1Thread.mtvuInterrupts.fetch_or(VU_Thread::InterruptFlagVUEBit, std::memory_order_release);
#endif
		}
	}

#endif

	// Progress the write position of the FMAC pipeline by one place
	if (uregs.pipe == VUPIPE_FMAC || lregs.pipe == VUPIPE_FMAC)
		VU->fmacwritepos = (VU->fmacwritepos + 1) & 3;
}

#undef NWVU1_LOWER_SCRATCH
#undef NWVU1_UPPER_SCRATCH

void vu1Exec(VURegs* VU)
{
#if defined(NW_NOJIT_VU_WORKLOAD_CAPTURE) && NW_NOJIT_VU_WORKLOAD_CAPTURE
	NWVUWorkload::PairScope capture_pair(*VU, TraceActive(EE.COP2));
#endif
#if NW_NOJIT_VU1_LEGACY_REASONS
#if NW_NOJIT_VU1_CACHED_TAIL_DIFF
    if(!NWVU1DiffReplay::active)
#endif
    NWVU1LegacyReasons::Legacy(*VU);
#endif
	VU->cycle++;
	_vu1Exec(VU);

	if (VU->VI[0].UL != 0)
		DbgCon.Error("VI[0] != 0!!!!\n");
	if (VU->VF[0].f.x != 0.0f)
		DbgCon.Error("VF[0].x != 0.0!!!!\n");
	if (VU->VF[0].f.y != 0.0f)
		DbgCon.Error("VF[0].y != 0.0!!!!\n");
	if (VU->VF[0].f.z != 0.0f)
		DbgCon.Error("VF[0].z != 0.0!!!!\n");
	if (VU->VF[0].f.w != 1.0f)
		DbgCon.Error("VF[0].w != 1.0!!!!\n");
}

InterpVU1 CpuIntVU1;

InterpVU1::InterpVU1()
{
	m_Idx = 1;
	IsInterpreter = true;
}

void InterpVU1::Reset()
{
	DevCon.Warning("VU1 Int Reset");
#if defined(NW_NOJIT_VU1_PLANNED) && NW_NOJIT_VU1_PLANNED
	NWVU1NextReset();
#endif
#if defined(NW_NOJIT_VU1_MICRO_GENERATION) && NW_NOJIT_VU1_MICRO_GENERATION
#if defined(NW_NOJIT_VU1_MICRO_LINES) && NW_NOJIT_VU1_MICRO_LINES
	g_nwVU1MicroWholeGen.store(g_nwVU1MicroGeneration.fetch_add(1, std::memory_order_acq_rel) + 1, std::memory_order_relaxed);
#else
	g_nwVU1MicroGeneration.fetch_add(1, std::memory_order_acq_rel);
#endif
#endif
	VU1.fmacwritepos = 0;
	VU1.fmacreadpos = 0;
	VU1.fmaccount = 0;
	VU1.ialuwritepos = 0;
	VU1.ialureadpos = 0;
	VU1.ialucount = 0;
}

void InterpVU1::SetStartPC(u32 startPC)
{
	VU1.start_pc = startPC;
}

void InterpVU1::Step()
{
#if defined(NW_NOJIT_VU1_OWNED_CONTEXT) && NW_NOJIT_VU1_OWNED_CONTEXT
	const NWVU1OwnedContext::Lease ownership;
	if (!ownership.IsAdmitted())
	{
		Console.Error("@@NW_VU1_OWNER_REJECTED@@ entry=Step reason=concurrent_executor");
		return;
	}
#endif
#if defined(NW_NOJIT_VU1_BORROW_METADATA) && NW_NOJIT_VU1_BORROW_METADATA
	const NWVU1BorrowDomain::Boundary metadata_boundary(s_metadata_borrow_domain);
#endif
	VU1.VI[REG_TPC].UL &= VU1_PROGMASK;
	vu1Exec(&VU1);
}

#if defined(NW_NOJIT_VU1_OWNED_CONTEXT) && NW_NOJIT_VU1_OWNED_CONTEXT
static __fi void NWVU1OwnedStep()
{
	VU1.VI[REG_TPC].UL &= VU1_PROGMASK;
	vu1Exec(&VU1);
}
#endif


#if defined(NW_NOJIT_VU1_DIFF_CHECK) && NW_NOJIT_VU1_DIFF_CHECK
namespace NWVU1Diff {
static VURegs s_before, s_cached, s_legacy;
alignas(16) static u8 s_memBefore[0x4000], s_memCached[0x4000];
static u64 s_chainChecks = 0, s_blocksBefore = 0, s_blocksInChecks = 0;
static u64 s_pairsBefore = 0, s_calls = 0, s_checked = 0, s_checkedKeyed = 0, s_mismatchRuns = 0, s_codeOnly = 0, s_reported = 0;
static bool s_active = false;
static u32 s_pc = 0;
static bool ShouldCheck()
{
    ++s_calls;
    const bool pending = VU1.fdiv.enable || VU1.efu.enable;
    return pending ? true : (s_calls % 7) == 0;
}
static void Begin()
{
    std::memcpy(&s_before, &VU1, sizeof(VURegs));
    std::memcpy(s_memBefore, VU1.Mem, sizeof(s_memBefore));
    s_pairsBefore = NWVU1CachedRunner::store.counters.pairs;
    s_pc = VU1.VI[REG_TPC].UL;
    s_blocksBefore = NWVU1CachedRunner::store.counters.blocksExecuted;
    NWVU1CachedRunner::store.diffNoChain = (s_calls & 1) == 0;
    s_active = true;
}
struct Report { char text[1024]; int n = 0; int fields = 0; bool codeOnly = true;
    void add(const char* name, unsigned idx, unsigned long long a, unsigned long long b, bool isCode = false) {
        ++fields; if (!isCode) codeOnly = false;
        if (n < 900) n += std::snprintf(text + n, sizeof(text) - n, " %s[%u]:c=%llx,l=%llx", name, idx, a, b);
    } };
#define NWDIFF_F(field) if (std::memcmp(&c.field, &l.field, sizeof(c.field))) { unsigned long long a = 0, b = 0; std::memcpy(&a, &c.field, std::min<size_t>(8, sizeof(c.field))); std::memcpy(&b, &l.field, std::min<size_t>(8, sizeof(c.field))); r.add(#field, 0, a, b); }
static void Compare(const VURegs& c, const VURegs& l, const u8* cm, const u8* lm, Report& r)
{
    for (unsigned i = 0; i < 32; ++i) for (unsigned k = 0; k < 4; ++k) if (c.VF[i].UL[k] != l.VF[i].UL[k]) r.add("VF", i * 4 + k, c.VF[i].UL[k], l.VF[i].UL[k]);
    for (unsigned i = 0; i < 32; ++i) if (c.VI[i].UL != l.VI[i].UL) r.add("VI", i, c.VI[i].UL, l.VI[i].UL);
    for (unsigned k = 0; k < 4; ++k) if (c.ACC.UL[k] != l.ACC.UL[k]) r.add("ACC", k, c.ACC.UL[k], l.ACC.UL[k]);
    NWDIFF_F(q) NWDIFF_F(p) NWDIFF_F(cycle) NWDIFF_F(flags) NWDIFF_F(branch) NWDIFF_F(branchpc) NWDIFF_F(delaybranchpc)
    NWDIFF_F(takedelaybranch) NWDIFF_F(ebit) NWDIFF_F(pending_q) NWDIFF_F(pending_p)
    NWDIFF_F(micro_macflags) NWDIFF_F(micro_clipflags) NWDIFF_F(micro_statusflags)
    NWDIFF_F(macflag) NWDIFF_F(statusflag) NWDIFF_F(clipflag)
    NWDIFF_F(xgkickaddr) NWDIFF_F(xgkickdiff) NWDIFF_F(xgkicksizeremaining) NWDIFF_F(xgkicklastcycle) NWDIFF_F(xgkickcyclecount) NWDIFF_F(xgkickenable) NWDIFF_F(xgkickendpacket)
    NWDIFF_F(VIBackupCycles) NWDIFF_F(VIOldValue) NWDIFF_F(VIRegNumber)
    for (unsigned i = 0; i < 4; ++i) {
        const auto &a = c.fmac[i], &b = l.fmac[i];
        if (a.regupper != b.regupper) r.add("fmac.regupper", i, a.regupper, b.regupper);
        if (a.reglower != b.reglower) r.add("fmac.reglower", i, a.reglower, b.reglower);
        if (a.flagreg != b.flagreg) r.add("fmac.flagreg", i, (unsigned)a.flagreg, (unsigned)b.flagreg);
        if (a.xyzwupper != b.xyzwupper) r.add("fmac.xyzwupper", i, a.xyzwupper, b.xyzwupper);
        if (a.xyzwlower != b.xyzwlower) r.add("fmac.xyzwlower", i, a.xyzwlower, b.xyzwlower);
        if (a.sCycle != b.sCycle) r.add("fmac.sCycle", i, a.sCycle, b.sCycle);
        if (a.Cycle != b.Cycle) r.add("fmac.Cycle", i, a.Cycle, b.Cycle);
        if (a.macflag != b.macflag) r.add("fmac.macflag", i, a.macflag, b.macflag);
        if (a.statusflag != b.statusflag) r.add("fmac.statusflag", i, a.statusflag, b.statusflag);
        if (a.clipflag != b.clipflag) r.add("fmac.clipflag", i, a.clipflag, b.clipflag);
    }
    NWDIFF_F(fmacreadpos) NWDIFF_F(fmacwritepos) NWDIFF_F(fmaccount)
    if (c.fdiv.enable != l.fdiv.enable) r.add("fdiv.enable", 0, c.fdiv.enable, l.fdiv.enable);
    if (c.fdiv.enable || l.fdiv.enable) {
        if (c.fdiv.reg.UL != l.fdiv.reg.UL) r.add("fdiv.reg", 0, c.fdiv.reg.UL, l.fdiv.reg.UL);
        if (c.fdiv.sCycle != l.fdiv.sCycle) r.add("fdiv.sCycle", 0, c.fdiv.sCycle, l.fdiv.sCycle);
        if (c.fdiv.Cycle != l.fdiv.Cycle) r.add("fdiv.Cycle", 0, c.fdiv.Cycle, l.fdiv.Cycle);
        if (c.fdiv.statusflag != l.fdiv.statusflag) r.add("fdiv.statusflag", 0, c.fdiv.statusflag, l.fdiv.statusflag);
    }
    if (c.efu.enable != l.efu.enable) r.add("efu.enable", 0, c.efu.enable, l.efu.enable);
    if (c.efu.enable || l.efu.enable) {
        if (c.efu.reg.UL != l.efu.reg.UL) r.add("efu.reg", 0, c.efu.reg.UL, l.efu.reg.UL);
        if (c.efu.sCycle != l.efu.sCycle) r.add("efu.sCycle", 0, c.efu.sCycle, l.efu.sCycle);
        if (c.efu.Cycle != l.efu.Cycle) r.add("efu.Cycle", 0, c.efu.Cycle, l.efu.Cycle);
    }
    for (unsigned i = 0; i < 4; ++i) {
        if (c.ialu[i].reg != l.ialu[i].reg) r.add("ialu.reg", i, (unsigned)c.ialu[i].reg, (unsigned)l.ialu[i].reg);
        if (c.ialu[i].sCycle != l.ialu[i].sCycle) r.add("ialu.sCycle", i, c.ialu[i].sCycle, l.ialu[i].sCycle);
        if (c.ialu[i].Cycle != l.ialu[i].Cycle) r.add("ialu.Cycle", i, c.ialu[i].Cycle, l.ialu[i].Cycle);
    }
    NWDIFF_F(ialureadpos) NWDIFF_F(ialuwritepos) NWDIFF_F(ialucount)
    for (unsigned i = 0; i < 3; ++i)
        if (c.VIWrites[i].old != l.VIWrites[i].old || c.VIWrites[i].reg != l.VIWrites[i].reg || c.VIWrites[i].cyc != l.VIWrites[i].cyc)
            r.add("VIWrites", i, (u64(c.VIWrites[i].old) << 16) | (u64(c.VIWrites[i].reg) << 8) | c.VIWrites[i].cyc,
                (u64(l.VIWrites[i].old) << 16) | (u64(l.VIWrites[i].reg) << 8) | l.VIWrites[i].cyc);
    if (c.code != l.code) r.add("code", 0, c.code, l.code, true);
    for (unsigned off = 0; off < 0x4000; off += 4) {
        u32 a, b; std::memcpy(&a, cm + off, 4); std::memcpy(&b, lm + off, 4);
        if (a != b) r.add("Mem", off, a, b);
    }
}
#undef NWDIFF_F
static void End(bool executed)
{
    NWVU1CachedRunner::store.diffNoChain = false;
    if (!s_active) return;
    s_active = false;
    const u64 pairs = NWVU1CachedRunner::store.counters.pairs - s_pairsBefore;
    if (!executed || pairs == 0 || pairs > 200000) return;
    const u64 blocks = NWVU1CachedRunner::store.counters.blocksExecuted - s_blocksBefore;
    s_blocksInChecks += blocks; if (blocks > 1) ++s_chainChecks;
    const bool keyed =
#if NW_NOJIT_VU1_PLANNED_STALL
        NWVU1CachedRunner::store.lastKeyed;
#else
        false;
#endif
    std::memcpy(&s_cached, &VU1, sizeof(VURegs));
    std::memcpy(s_memCached, VU1.Mem, sizeof(s_memCached));
    std::memcpy(&VU1, &s_before, sizeof(VURegs));
    std::memcpy(VU1.Mem, s_memBefore, sizeof(s_memBefore));
#if NW_NOJIT_VU1_CACHED_TAIL_DIFF
    const bool cachedRunning=vu1Thread.interpreterRunning;
    vu1Thread.interpreterRunning=true;
    NWVU1DiffReplay::active=true;
#endif
    for (u64 n = 0; n < pairs; ++n)
        NWVU1OwnedStep();
#if NW_NOJIT_VU1_CACHED_TAIL_DIFF
    NWVU1DiffReplay::active=false;
    vu1Thread.interpreterRunning=cachedRunning;
#endif
    std::memcpy(&s_legacy, &VU1, sizeof(VURegs));
    Report r;
    Compare(s_cached, s_legacy, s_memCached, VU1.Mem, r);
    std::memcpy(&VU1, &s_cached, sizeof(VURegs));
    std::memcpy(VU1.Mem, s_memCached, sizeof(s_memCached));
    ++s_checked; if (keyed) ++s_checkedKeyed;
    if (r.fields) {
        if (r.codeOnly) ++s_codeOnly; else ++s_mismatchRuns;
        if (s_reported < 60 && !r.codeOnly) {
            ++s_reported;
            char raw[640]; int rn = 0;
            for (u64 i = 0; i < pairs && i < 32 && rn < 600; ++i) {
                u32 w[2]; std::memcpy(w, VU1.Micro + ((s_pc + i * 8) & 0x3ff8), 8);
                rn += std::snprintf(raw + rn, sizeof(raw) - rn, "%08x:%08x ", w[1], w[0]);
            }
            Console.WriteLn("@@NW_VU1_DIFF@@ pc=0x%x pairs=%llu keyed=%d fdiv_in=%d efu_in=%d fields=%d%s raw=%s",
                s_pc, (unsigned long long)pairs, keyed ? 1 : 0, s_before.fdiv.enable, s_before.efu.enable, r.fields, r.text, raw);
        }
    }
    if ((s_checked & 4095) == 0 || (r.fields && !r.codeOnly && s_mismatchRuns <= 3))
        Console.WriteLn("@@NW_VU1_DIFF_STATS@@ checked=%llu keyed=%llu chained_runs=%llu blocks=%llu mismatch_runs=%llu code_only=%llu",
            (unsigned long long)s_checked, (unsigned long long)s_checkedKeyed, (unsigned long long)s_chainChecks, (unsigned long long)s_blocksInChecks,
            (unsigned long long)s_mismatchRuns, (unsigned long long)s_codeOnly);
}
}
#endif

#if defined(NW_NOJIT_VU1_PLANNED) && NW_NOJIT_VU1_PLANNED
#include "NWVU1Next.inl"
#endif

void InterpVU1::Execute(u32 cycles)
{
#if defined(NW_NOJIT_VU1_OWNED_CONTEXT) && NW_NOJIT_VU1_OWNED_CONTEXT
	const NWVU1OwnedContext::Lease ownership;
	if (!ownership.IsAdmitted())
	{
		Console.Error("@@NW_VU1_OWNER_REJECTED@@ entry=Execute reason=concurrent_executor");
		return;
	}
#endif
#if defined(NW_NOJIT_VU1_BORROW_METADATA) && NW_NOJIT_VU1_BORROW_METADATA
	const NWVU1BorrowDomain::Boundary metadata_boundary(s_metadata_borrow_domain);
#endif
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
	const NWVU1InterpreterWorkerScope worker_scope;
#endif
#if defined(NW_NOJIT_VU1_FPCR_KEEP) && NW_NOJIT_VU1_FPCR_KEEP
	const VU1FPControlScope fpcr_scope(EmuConfig.Cpu.VU1FPCR);
#else
	const FPControlRegisterBackup fpcr_backup(EmuConfig.Cpu.VU1FPCR);
#endif
#if defined(NW_NOJIT_VU_NORMAL_PROFILE) && NW_NOJIT_VU_NORMAL_PROFILE
	const NWStaticVuNormalProfile::ExecuteScope normal_arithmetic_scope;
#endif
#if defined(NW_NOJIT_RUNTIME_PROFILE) && NW_NOJIT_RUNTIME_PROFILE
	static thread_local u32 profile_calls = 0;
	const bool profile_sample = (++profile_calls & 255u) == 0;
	const u64 profile_start = profile_sample ? NoJITImprovements::ProfileMonotonicNanoseconds() : 0;
#endif

	VU1.VI[REG_TPC].UL <<= 3;
#if defined(NW_NOJIT_VU1_MICRO_IDENTITY) && NW_NOJIT_VU1_MICRO_IDENTITY
	NWVU1MicroIdentity::Refresh(VU1.Micro);
#endif
#if defined(NW_NOJIT_VU1_PLANNED) && NW_NOJIT_VU1_PLANNED
	const u64 planned_start = VU1.cycle;
	const int planned = EmuConfig.Speedhacks.vu1Planned ? NWVU1NextExecute(cycles) : 0;
#else
	constexpr int planned = 0;
#endif
#if defined(NW_NOJIT_VU1_CACHED_BLOCKS) && NW_NOJIT_VU1_CACHED_BLOCKS
	static bool reported_cached_admission = false;
	if (s_interpreter_worker_active && !reported_cached_admission)
	{
		reported_cached_admission = true;
		Console.WriteLn("@@NW_CACHED_VU1_ADMISSION@@ owned=%d mtvu=%d iop_mode=%d trace=%d",
			NWVU1OwnedContext::HeldByCurrentThread(), static_cast<bool>(THREAD_VU1),
			static_cast<int>(IopThread::GetMode()), static_cast<bool>(TraceActive(EE.COP2)));
	}
	NWVU1CachedRunner::Job cached_job(planned != 1 &&
		NWVU1OwnedContext::HeldByCurrentThread() && s_interpreter_worker_active &&
		THREAD_VU1 &&
#if defined(NW_IOP_THREAD_SETTING) && NW_IOP_THREAD_SETTING
		true &&
#else
		IopThread::GetMode() == IopThreadMode::Off &&
#endif
		!TraceActive(EE.COP2)
#ifdef PCSX2_RECOMPILER_TESTS
		&& false
#endif
	);
#endif
#if defined(NW_NOJIT_VU_WORKLOAD_CAPTURE) && NW_NOJIT_VU_WORKLOAD_CAPTURE
	const NWVUWorkload::JobScope capture_job(VU1, cycles,
#if defined(NW_NOJIT_VU1_OWNED_CONTEXT) && NW_NOJIT_VU1_OWNED_CONTEXT
		NWVU1OwnedContext::HeldByCurrentThread(),
#else
		false,
#endif
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
		s_interpreter_worker_active
#else
		false
#endif
	);
#endif
#ifdef PCSX2_RECOMPILER_TESTS
	vu1_trace::Entry* trace = vu1_trace::g_enabled.load(std::memory_order_relaxed)
		? vu1_trace::begin('i', VU1.VI[REG_TPC].UL, cycles)
		: nullptr;
#endif

#ifdef PCSX2_RECOMPILER_TESTS
	// Live-game capture probe — mirror of the mVU JIT-side probe in
	// mVUexecute (microVU-arm64.cpp). Lets a full-interpreter boot still dump
	// VU programs from games that crash under JIT before reaching VU-heavy
	// code, so the captures can be replayed through pcsx2-vurunner --diff.
	// No-op unless PCSX2_VU_CAPTURE_DIR / PCSX2_VU_RANK_OUT is set. REG_TPC is
	// already byte-PC here (shifted at function entry above); mask to match the JIT key.
	vu_capture::MaybeCapture(1, VU1.VI[REG_TPC].UL & 0x3ff8, cycles,
		(const u8*)VU1.Micro, VU1_PROGSIZE,
		(const u8*)VU1.Mem, VU1_MEMSIZE, VU1);
#endif

#if defined(NW_NOJIT_VU1_PLANNED) && NW_NOJIT_VU1_PLANNED
	u64 startcycles = planned_start;
#else
	u64 startcycles = VU1.cycle;
#endif

	while (planned != 1 && (VU1.cycle - startcycles) < cycles)
	{
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
		if (s_interpreter_worker_active ? !vu1Thread.interpreterRunning : !(VU0.VI[REG_VPU_STAT].UL & 0x100))
#else
		if (!(VU0.VI[REG_VPU_STAT].UL & 0x100))
#endif
		{
			if (VU1.branch == 1)
			{
				VU1.VI[REG_TPC].UL = VU1.branchpc;
				VU1.branch = 0;
			}
			break;
		}
#if defined(NW_NOJIT_VU1_CACHED_BLOCKS) && NW_NOJIT_VU1_CACHED_BLOCKS
#if NW_NOJIT_VU1_KICK_STEP_DIRECT && !NW_NOJIT_VU1_CACHED_XGKICK && !NW_NOJIT_VU1_RECORDS_KICK
        if (!NWVU1CachedRunner::KickStepDirect(cached_job))
        {
#endif
#if defined(NW_NOJIT_VU1_DIFF_CHECK) && NW_NOJIT_VU1_DIFF_CHECK
		const bool nw_diff = NWVU1Diff::ShouldCheck();
		if (nw_diff)
			NWVU1Diff::Begin();
#endif
		const auto cached_result = NWVU1CachedRunner::TryRun(cached_job,
			cycles - (VU1.cycle - startcycles), TraceActive(EE.COP2));
#if defined(NW_NOJIT_VU1_DIFF_CHECK) && NW_NOJIT_VU1_DIFF_CHECK
		if (nw_diff)
			NWVU1Diff::End(cached_result == NWVU1CachedRunner::Result::Executed);
#endif
		if (cached_result == NWVU1CachedRunner::Result::Executed)
			continue;
		if (cached_result == NWVU1CachedRunner::Result::Fault)
		{
			Console.Error("@@NW_CACHED_VU1_FAULT@@ stopping=1 retry=0");
			vu1Thread.interpreterRunning = false;
			Host::RunOnCPUThread([] { VMManager::SetState(VMState::Paused); }, false);
			break;
		}
#if NW_NOJIT_VU1_KICK_STEP_DIRECT && !NW_NOJIT_VU1_CACHED_XGKICK && !NW_NOJIT_VU1_RECORDS_KICK
        }
#endif
#endif
#ifdef PCSX2_RECOMPILER_TESTS
		// Capture xPC of the op we're ABOUT to execute, for divtrace alignment.
		// REG_TPC was shifted to byte-PC at function entry,
		// so it already holds the byte address — do NOT shift again.
		const u32 dt_pre_xPC = VU1.VI[REG_TPC].UL;
#endif
#if defined(NW_NOJIT_VU1_FALLBACK_STATS) && NW_NOJIT_VU1_FALLBACK_STATS && defined(NW_NOJIT_VU1_CACHED_BLOCKS) && NW_NOJIT_VU1_CACHED_BLOCKS
		NWVU1CachedRunner::FallbackLegacyStep();
#endif
#if defined(NW_NOJIT_VU1_OWNED_CONTEXT) && NW_NOJIT_VU1_OWNED_CONTEXT
		NWVU1OwnedStep();
#else
		Step();
#endif

#ifdef PCSX2_RECOMPILER_TESTS
		// vudivtrace: snapshot VU1 architectural state after each interp op
		// so the driver can compare against the JIT's per-op snapshot stream.
		// Test-hook-only; release builds drop the per-op probe entirely.
		if (mvu_divtrace::g_enabled.load(std::memory_order_relaxed)
			&& mvu_divtrace::g_vu_index == 1
			&& mvu_divtrace::g_interp_op_idx < mvu_divtrace::g_interp_fps.size())
		{
			const u32 idx = mvu_divtrace::g_interp_op_idx;
			mvu_divtrace::g_interp_fps[idx] = mvu_divtrace::FingerprintRegs(vuRegs[1]);
			mvu_divtrace::g_interp_xpc[idx] = dt_pre_xPC;
			if (idx >= mvu_divtrace::g_full_lo && idx < mvu_divtrace::g_full_hi)
			{
				auto& snap = mvu_divtrace::g_interp_snaps[idx - mvu_divtrace::g_full_lo];
				std::memcpy(&snap.regs, &vuRegs[1], sizeof(VURegs));
				snap.meta_idx = 0xFFFF;
				snap.pre_xPC  = dt_pre_xPC;
			}
			++mvu_divtrace::g_interp_op_idx;
		}
#endif
	}
	VU1.VI[REG_TPC].UL = (VU1.VI[REG_TPC].UL & VU1_PROGMASK) >> 3;
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
	if (!s_interpreter_worker_active)
#endif
	VU1.nextBlockCycles = (VU1.cycle - cpuRegs.cycle) + 1;

#ifdef PCSX2_RECOMPILER_TESTS
	vu1_trace::finish(trace);
#endif
#if defined(NW_NOJIT_RUNTIME_PROFILE) && NW_NOJIT_RUNTIME_PROFILE
	if (profile_sample)
		NoJITImprovements::RecordRuntimeProfileSample(NoJITImprovements::RuntimeProfileDomain::VU1,
			NoJITImprovements::ProfileMonotonicNanoseconds() - profile_start, 256);
#endif
}

#if defined(NW_NOJIT_VU1_FALLBACK_STATS) && NW_NOJIT_VU1_FALLBACK_STATS && defined(NW_NOJIT_VU1_CACHED_BLOCKS) && NW_NOJIT_VU1_CACHED_BLOCKS
extern "C" unsigned long long NWVU1FallbackStat(unsigned i){return i<NWVU1FallbackStats::Count?NWVU1FallbackStats::counts[i].load(std::memory_order_relaxed):0;}
extern "C" const char* NWVU1FallbackStatName(unsigned i){return i<NWVU1FallbackStats::Count?NWVU1FallbackStats::Names[i]:"";}
extern "C" unsigned NWVU1FallbackStatCount(){return NWVU1FallbackStats::Count;}
#endif
#if NW_NOJIT_VU1_LEGACY_REASONS
extern "C" unsigned long long NWVU1LegacyReason(unsigned i){return NWVU1LegacyReasons::counts[i].load(std::memory_order_relaxed);}
extern "C" const char* NWVU1LegacyReasonName(unsigned i){return NWVU1LegacyReasons::Names[i];}
extern "C" unsigned NWVU1LegacyReasonCount(){return std::size(NWVU1LegacyReasons::Names);}
#endif

#include "NWStaticRelease.h"
#include <memory>
#include <type_traits>
void NWVU1CachedPrepare()
{
#if defined(NW_NOJIT_VU1_CACHED_BLOCKS) && NW_NOJIT_VU1_CACHED_BLOCKS
	auto& store = NWVU1CachedRunner::store;
	if (!store.pool.epoch)
	{
		NWStaticRelease::ZeroOnFile(&store, sizeof(store));
		store.pool.epoch = 1;
	}
#endif
}

bool NWVU1CachedReleaseMemory()
{
#if defined(NW_NOJIT_VU1_PLANNED) && NW_NOJIT_VU1_PLANNED
	if (!NWVU1NextRelease())
		return false;
#endif
#if defined(NW_NOJIT_VU1_CACHED_BLOCKS) && NW_NOJIT_VU1_CACHED_BLOCKS
#if defined(NW_NOJIT_VU1_HOT_ARENA) && NW_NOJIT_VU1_HOT_ARENA
	const NWVU1OwnedContext::Lease ownership;
	if (!ownership.IsAdmitted())
		return false;
#endif
	auto& store = NWVU1CachedRunner::store;
	if (!NWStaticRelease::Zero(&store, sizeof(store), true))
		return false;
	static_assert(std::is_trivially_destructible_v<NWVU1CachedRunner::Commands::Pool>);
	const NWStaticRelease::Residency residency(&store, sizeof(store));
	for (auto& entry : store.entries)
	{
		if (residency.Touched(&entry, sizeof(entry)))
			std::destroy_at(&entry);
	}
#if defined(NW_NOJIT_VU1_HOT_ARENA) && NW_NOJIT_VU1_HOT_ARENA
	NWVU1HotArena::g_records.Release();
	NWVU1HotArena::g_kick.Release();
	NWVU1HotArena::g_streams.Release();
#endif
	if (NWStaticRelease::ZeroOnFile(&store, sizeof(store)))
		return true;
	std::construct_at(&store);
#endif
	return false;
}
