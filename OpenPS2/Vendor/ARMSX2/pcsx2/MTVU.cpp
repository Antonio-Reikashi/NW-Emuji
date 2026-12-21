// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "Common.h"
#include "EECycleRateSampler.h"
#include "Gif_Unit.h"
#include "MTVU.h"
#include "PerformanceMetrics.h"
#include "VMManager.h"
#include "Vif_Dynarec.h"
#include "common/AppleThreadQoS.h"
#include "common/NWSpinStats.h"
#include "NWLateBoost.h"
#include "NWWorkgroup.h"

#include <thread>

VU_Thread vu1Thread;

#define MTVU_ALWAYS_KICK 0
#define MTVU_SYNC_MODE 0

#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
#ifndef NW_MTVU_XGKICK_BATCH_SIZE
#define NW_MTVU_XGKICK_BATCH_SIZE 16
#endif
static_assert(NW_MTVU_XGKICK_BATCH_SIZE >= 1 && NW_MTVU_XGKICK_BATCH_SIZE <= 4096);

void VU_Thread::FlushXGkick()
{
#if defined(NW_MTVU_XGKICK_FLUSH_FAST) && NW_MTVU_XGKICK_FLUSH_FAST
	if (m_pending_xgkick.load(std::memory_order_acquire) == 0 && !m_xgkick_posting.test(std::memory_order_acquire))
		return;
#endif
	while (m_xgkick_posting.test_and_set(std::memory_order_acquire))
	{
		NWSpinStats::Add(NWSpinStats::XgkickFlag, 0);
		Threading::SpinWait();
	}
	const int count = m_pending_xgkick.exchange(0, std::memory_order_acq_rel);
	if (count != 0)
	{
		semaXGkick.Post(count);
#if defined(NW_MTVU_GS_WFE) && NW_MTVU_GS_WFE && defined(__aarch64__)
		__builtin_arm_sev();
#endif
	}
	m_xgkick_posting.clear(std::memory_order_release);
}
#endif

// Rounds up a size in bytes for size in u32's
static __fi u32 size_u32(u32 x) { return (x + 3) >> 2; }

static __fi s32 MTVURingEnd()
{
	constexpr s32 words = (_1mb * 16) / sizeof(s32);
#if defined(NW_NOJIT_FRAME_THREADS) && NW_NOJIT_FRAME_THREADS
	static const s32 end = [] {
		const char* kb = std::getenv("NWF_MTVU_RING_KB");
		const s32 w = kb ? static_cast<s32>(std::strtoul(kb, nullptr, 10) * 256) : 0;
		return (w > 4096 && w < words) ? w : words;
	}();
	return end;
#else
	return words;
#endif
}

#if defined(NW_MTVU_RING_SPACE_SLEEP) && NW_MTVU_RING_SPACE_SLEEP
namespace
{
	alignas(__cachelinesize) std::atomic<bool> s_space_waiting{false};
	std::atomic<s32> s_space_write_pos{0};
	std::atomic<s32> s_space_size{0};
	std::atomic<bool> s_space_before_wrap{false};
	Threading::KernelSemaphore s_space_sema;
}

static __fi bool MTVUSpaceReady(s32 readPos, s32 writePos, s32 size, bool before_wrap)
{
	// A reader still at 0 hasn't started this lap; once the writer wraps to 0 it would look caught up.
	if (readPos <= writePos && (readPos != 0 || !before_wrap))
		return true;
	return readPos > writePos + size + _4kb;
}

static __fi void MTVUNotifySpace(s32 readPos)
{
	if (s_space_waiting.load(std::memory_order_seq_cst) &&
		MTVUSpaceReady(readPos, s_space_write_pos.load(std::memory_order_relaxed), s_space_size.load(std::memory_order_relaxed),
			s_space_before_wrap.load(std::memory_order_relaxed)) &&
		s_space_waiting.exchange(false, std::memory_order_acq_rel))
		s_space_sema.Post();
}
#define NW_MTVU_STORE_READ_POS(pos) \
	do { const s32 nw_pos_ = (pos); m_ato_read_pos.store(nw_pos_, std::memory_order_seq_cst); MTVUNotifySpace(nw_pos_); } while (0)
#else
#define NW_MTVU_STORE_READ_POS(pos) m_ato_read_pos.store((pos), std::memory_order_release)
#endif

enum MTVU_EVENT
{
	MTVU_VU_EXECUTE,     // Execute VU program
	MTVU_VU_WRITE_MICRO, // Write to VU micro-mem
	MTVU_VU_WRITE_DATA,  // Write to VU data-mem
	MTVU_VIF_WRITE_COL,  // Write to Vif col reg
	MTVU_VIF_WRITE_ROW,  // Write to Vif row reg
	MTVU_VIF_UNPACK,     // Execute Vif Unpack
	MTVU_NULL_PACKET,    // Go back to beginning of buffer
	MTVU_RESET,
	MTVU_NW_FRAME_MARK,
};

// Calls the vif unpack functions from the MTVU thread
static void MTVU_Unpack(void* data, VIFregisters& vifRegs)
{
	u16 wl = vifRegs.cycle.wl > 0 ? vifRegs.cycle.wl : 256;
	bool isFill = vifRegs.cycle.cl < wl;
	if (CanUseVifDynarec())
		dVifUnpack<1>((u8*)data, isFill);
	else
		NW_MTVU_NVIF_UNPACK(data, vifRegs, isFill);
}

// Called on Saving/Loading states...
bool SaveStateBase::mtvuFreeze()
{
	if (!FreezeTag("MTVU"))
		return false;

	pxAssert(vu1Thread.IsDone());
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
	vu1Thread.FlushXGkick();
#endif
	if (!IsSaving())
	{
		// The VU thread is idle here, so set its state directly instead of queueing it.
		// VU1's micro and data memory are separate entries of the save state
		// (vu1MicroMem.bin, vu1Memory.bin), read after this function straight into VU1.Micro
		// and VU1.Mem. Queued copies would hold the memory as it was BEFORE the load, and the
		// VU thread would write them back over the loaded data whenever it got to the ring.
		//
		// The registers were already restored (vuMicroFreeze), the microVU caches were
		// cleared before the load began (PreLoadPrep), and the VU thread sees all of it once
		// the next ring write publishes its position with release ordering.
		vu1Thread.Reset();
		vu1Thread.vif.MaskRow = vif1.MaskRow;
		vu1Thread.vif.MaskCol = vif1.MaskCol;
#if defined(NW_HALF_RENDER) && NW_HALF_RENDER
		NWHalfRender::Reset();
#endif
	}
	for (size_t i = 0; i < 4; ++i)
	{
		unsigned int v = vu1Thread.vuCycles[i].load();
		Freeze(v);
	}

	u32 gsInterrupts = vu1Thread.mtvuInterrupts.load();
	Freeze(gsInterrupts);
	vu1Thread.mtvuInterrupts.store(gsInterrupts);
	u64 gsSignal = vu1Thread.gsSignal.load();
	Freeze(gsSignal);
	vu1Thread.gsSignal.store(gsSignal);
	u64 gsLabel = vu1Thread.gsLabel.load();
	Freeze(gsLabel);
	vu1Thread.gsLabel.store(gsLabel);

	Freeze(vu1Thread.vuCycleIdx);
	return IsOkay();
}

VU_Thread::VU_Thread()
{
	Reset();
}

VU_Thread::~VU_Thread()
{
	Close();
}

void VU_Thread::Open()
{
	if (IsOpen())
		return;

	Reset();
#if defined(NW_HALF_RENDER) && NW_HALF_RENDER
	NWHalfRender::Reset();
#endif
	vif.MaskRow = vif1.MaskRow;
	vif.MaskCol = vif1.MaskCol;
	semaEvent.Reset();
	m_shutdown_flag.store(false, std::memory_order_release);
	m_thread.SetStackSize(VMManager::EMU_THREAD_STACK_SIZE);
	m_thread.Start([this]() { ExecuteRingBuffer(); });
}

void VU_Thread::Close()
{
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
	FlushXGkick();
#endif
	if (!IsOpen())
		return;

	m_shutdown_flag.store(true, std::memory_order_release);
	semaEvent.NotifyOfWork();
	m_thread.Join();
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
	FlushXGkick();
#endif
}

void VU_Thread::Reset()
{
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
	FlushXGkick();
#endif
	vuCycleIdx = 0;
	m_ato_write_pos = 0;
	m_write_pos = 0;
	m_ato_read_pos = 0;
	m_read_pos = 0;
	std::memset(&vif, 0, sizeof(vif));
	std::memset(&vifRegs, 0, sizeof(vifRegs));
	for (size_t i = 0; i < 4; ++i)
		vu1Thread.vuCycles[i] = 0;
	vu1Thread.mtvuInterrupts = 0;
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
	interpreterRunning = false;
	interpreterCompletedRuns.store(0, std::memory_order_relaxed);
#endif
}

void VU_Thread::ExecuteRingBuffer()
{
	Threading::SetNameOfCurrentThread("MTVU");
	NWAppleThreadQoS::ApplyCurrent(NWAppleThreadQoS::Role::VU1);
	NW_LATE_BOOST_REGISTER_VU1();
	NW_WORKGROUP_JOIN("vu1");
	PerformanceMetrics::AdpfRegisterCallingThread(); // ADPF: MTVU is often the limiting CPU thread (Android)

	for (;;)
	{
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
		FlushXGkick();
#endif
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
		semaEvent.WaitForWork();
#else
		semaEvent.WaitForWorkWithSpin();
#endif
		if (m_shutdown_flag.load(std::memory_order_acquire))
			break; NW_MTVU_CONSUME_BATCHED()

		while (m_ato_read_pos.load(std::memory_order_relaxed) != GetWritePos())
		{
			u32 tag = Read();
			switch (tag)
			{
				case MTVU_VU_EXECUTE:
				{
					VU1.cycle = 0;
					s32 addr = Read();
					vifRegs.top = Read();
					vifRegs.itop = Read();
					vuFBRST = Read();
					if (addr != -1)
						VU1.VI[REG_TPC].UL = addr & 0x7FF;
					CpuVU1->SetStartPC(VU1.VI[REG_TPC].UL << 3);
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
					interpreterRunning = true;
#endif
					NW_MTVU_RUN_VU1(addr);
					gifUnit.gifPath[GIF_PATH_1].FinishGSPacketMTVU();
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
					if (m_pending_xgkick.fetch_add(1, std::memory_order_release) + 1 >= NW_MTVU_XGKICK_BATCH_SIZE)
						FlushXGkick();
#else
					semaXGkick.Post(); // Tell MTGS a path1 packet is complete
#if defined(NW_MTVU_GS_WFE) && NW_MTVU_GS_WFE && defined(__aarch64__)
					__builtin_arm_sev();
#endif
#endif
					vuCycles[vuCycleIdx].store(VU1.cycle, std::memory_order_release);
					vuCycleIdx = (vuCycleIdx + 1) & 3;
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
					if (CpuVU1->IsInterpreter)
						interpreterCompletedRuns.fetch_add(1, std::memory_order_release);
#endif
					break;
				}
				case MTVU_VU_WRITE_MICRO:
				{
					u32 vu_micro_addr = Read();
					u32 size = Read();
					NW_MTVU_MICRO_WRITE(vu_micro_addr, &buffer[m_read_pos], size);
#if defined(NW_MTVU_MICRO_SAME_SKIP) && NW_MTVU_MICRO_SAME_SKIP
					if (std::memcmp(&VU1.Micro[vu_micro_addr], &buffer[m_read_pos], size) == 0)
					{
						m_read_pos += size_u32(size);
						break;
					}
#endif
					CpuVU1->Clear(vu_micro_addr, size);
					Read(&VU1.Micro[vu_micro_addr], size);
					break;
				}
				case MTVU_VU_WRITE_DATA:
				{
					u32 vu_data_addr = Read();
					u32 size = Read();
					Read(&VU1.Mem[vu_data_addr], size);
					break;
				}
				case MTVU_VIF_WRITE_COL:
					Read(&vif.MaskCol, sizeof(vif.MaskCol));
					break;
				case MTVU_VIF_WRITE_ROW:
					Read(&vif.MaskRow, sizeof(vif.MaskRow));
					break;
				case MTVU_VIF_UNPACK:
				{
					u32 vif_copy_size = static_cast<u32>((uptr)&vif.StructEnd - (uptr)&vif.tag);
					Read(&vif.tag, vif_copy_size);
					ReadRegs(&vifRegs);
					u32 size = Read();
					MTVU_Unpack(&buffer[m_read_pos], vifRegs);
					m_read_pos += size_u32(size);
					break;
				}
				case MTVU_NULL_PACKET:
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
					FlushXGkick();
#endif
					m_read_pos = 0;
					break;
#if defined(NW_HALF_RENDER) && NW_HALF_RENDER
				case MTVU_NW_FRAME_MARK:
					NWHalfRender::OnFrameMark(Read());
					break;
#endif
					jNO_DEFAULT;
			}

			CommitReadPos();
		}
	}

#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
	FlushXGkick();
#endif
	semaEvent.Kill();
}


// Should only be called by ReserveSpace()
__ri void VU_Thread::WaitOnSize(s32 size, bool before_wrap)
{
	// Hit on every VIF1 push, and almost always answered by one of the two breaks below,
	// so the clock is not read until the first yield actually happens.
	u64 wait_begin = 0;
#if defined(NW_SPIN_STATS) && NW_SPIN_STATS
	u64 nw_spin_begin = 0;
#endif

	for (;;)
	{
		s32 readPos = GetReadPos();
		// A reader still at 0 hasn't started this lap; once the writer wraps to 0 it would look caught up.
		if (readPos <= m_write_pos && (readPos != 0 || !before_wrap))
			break; // MTVU is reading in back of write_pos
		// FIXME greg: there is a bug somewhere in the queue pointer
		// management. It creates a deadlock/corruption in SotC intro (before
		// the first menu). I added a 4KB safety net which seem to avoid to
		// trigger the bug.
		// Note: a wait lock instead of a yield also helps to avoid the bug.
		if (readPos > m_write_pos + size + _4kb)
			break; // Enough free front space
		{          // Let MTVU run to free up buffer space
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
			FlushXGkick();
#endif
			if (wait_begin == 0)
				wait_begin = EECycleRateSampler::BeginWait();
#if defined(NW_SPIN_STATS) && NW_SPIN_STATS
			if (nw_spin_begin == 0)
				nw_spin_begin = GetCPUTicks();
#endif
			KickStart();
#if defined(NW_MTVU_RING_SPACE_SLEEP) && NW_MTVU_RING_SPACE_SLEEP
			s_space_write_pos.store(m_write_pos, std::memory_order_relaxed);
			s_space_size.store(std::max<s32>(size, MTVURingEnd() / 8 - _4kb), std::memory_order_relaxed);
			s_space_before_wrap.store(before_wrap, std::memory_order_relaxed);
			s_space_waiting.store(true, std::memory_order_seq_cst);
			if (MTVUSpaceReady(GetReadPos(), m_write_pos, size, before_wrap) || !s_space_sema.TimedWait(4000))
			{
				if (!s_space_waiting.exchange(false, std::memory_order_acq_rel))
					s_space_sema.Wait();
			}
#else
			// Locking might trigger a full flush of the ring buffer. Yield
			// will be more aggressive, and only flush the minimal size.
			// Performance will be smoother but it will consume extra CPU cycle
			// on the EE thread (not an issue on 4 cores).
			std::this_thread::yield();
#endif
		}
	}

#if defined(NW_SPIN_STATS) && NW_SPIN_STATS
	if (nw_spin_begin != 0)
		NWSpinStats::Add(NWSpinStats::VuRingSpace, GetCPUTicks() - nw_spin_begin);
#endif
	if (wait_begin != 0)
		EECycleRateSampler::EndVU1Wait(wait_begin);
}

// Makes sure theres enough room in the ring buffer
// to write a continuous 'size * sizeof(u32)' bytes
void VU_Thread::ReserveSpace(s32 size)
{
	pxAssert(m_write_pos < buffer_size);
	pxAssert(size < buffer_size);
	pxAssert(size > 0);

	static_assert(static_cast<s32>((_1mb * 16) / sizeof(s32)) == buffer_size, "MTVURingEnd() mirrors buffer_size");
	if (m_write_pos + size > (MTVURingEnd() - 1))
	{
		WaitOnSize(1, true); // Size of MTVU_NULL_PACKET
		Write(MTVU_NULL_PACKET);
		// Reset local write pointer/position
		m_write_pos = 0;
		CommitWritePos();
	}

	WaitOnSize(size);
}

// Use this when reading read_pos from ee thread
__fi s32 VU_Thread::GetReadPos()
{
	return m_ato_read_pos.load(std::memory_order_acquire);
}

// Use this when reading write_pos from vu thread
__fi s32 VU_Thread::GetWritePos()
{
	return m_ato_write_pos.load(std::memory_order_acquire);
}

// Gets the effective write pointer after
__fi u32* VU_Thread::GetWritePtr()
{
	pxAssert(m_write_pos < buffer_size);
	return &buffer[m_write_pos];
}

__fi void VU_Thread::CommitWritePos()
{
	m_ato_write_pos.store(m_write_pos, std::memory_order_release);

	if (MTVU_ALWAYS_KICK)
		KickStart();
	if (MTVU_SYNC_MODE)
		WaitVU();
}

__fi void VU_Thread::CommitReadPos()
{
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
	if (m_read_pos == GetWritePos())
		FlushXGkick();
#endif
	NW_MTVU_STORE_READ_POS(m_read_pos);
}

__fi u32 VU_Thread::Read()
{
	u32 ret = buffer[m_read_pos];
	m_read_pos++;
	return ret;
}

__fi void VU_Thread::Read(void* dest, u32 size)
{
	memcpy(dest, &buffer[m_read_pos], size);
	m_read_pos += size_u32(size);
}

__fi void VU_Thread::ReadRegs(VIFregisters* dest)
{
	VIFregistersMTVU* src = (VIFregistersMTVU*)&buffer[m_read_pos];
	dest->cycle = src->cycle;
	dest->mode = src->mode;
	dest->num = src->num;
	dest->mask = src->mask;
	dest->itop = src->itop;
	dest->top = src->top;
	m_read_pos += size_u32(sizeof(VIFregistersMTVU));
}

__fi void VU_Thread::Write(u32 val)
{
	GetWritePtr()[0] = val;
	m_write_pos += 1;
}

__fi void VU_Thread::Write(const void* src, u32 size)
{
	memcpy(GetWritePtr(), src, size);
	m_write_pos += size_u32(size);
}

__fi void VU_Thread::WriteRegs(VIFregisters* src)
{
	VIFregistersMTVU* dest = (VIFregistersMTVU*)GetWritePtr();
	dest->cycle = src->cycle;
	dest->mode = src->mode;
	dest->num = src->num;
	dest->mask = src->mask;
	dest->top = src->top;
	dest->itop = src->itop;
	m_write_pos += size_u32(sizeof(VIFregistersMTVU));
}

// Returns Average number of vu Cycles from last 4 runs
// Used for vu cycle stealing hack
u32 VU_Thread::Get_vuCycles()
{
	return (vuCycles[0].load(std::memory_order_acquire) +
			vuCycles[1].load(std::memory_order_acquire) +
			vuCycles[2].load(std::memory_order_acquire) +
			vuCycles[3].load(std::memory_order_acquire)) >>
		   2;
}

void VU_Thread::Apply_MTVUChanges(u32 interrupts)
{
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
	FlushXGkick();
#endif
	if (interrupts & InterruptFlagSignal)
	{
		std::atomic_thread_fence(std::memory_order_acquire);
		const u64 signal = gsSignal.load(std::memory_order_relaxed);
		// If load of signal was moved after clearing the flag, the other thread could write a new value before we load without noticing the double signal
		// Prevent that with release semantics
		mtvuInterrupts.fetch_and(~InterruptFlagSignal, std::memory_order_release);
		GUNIT_WARN("SIGNAL firing");
		const u32 signalMsk = (u32)(signal >> 32);
		const u32 signalData = (u32)signal;
		if (CSRreg.SIGNAL)
		{
			GUNIT_WARN("Queue SIGNAL");
			gifUnit.gsSIGNAL.queued = true;
			//DevCon.Warning("Firing pending signal");
			gifUnit.gsSIGNAL.data[0] = signalData;
			gifUnit.gsSIGNAL.data[1] = signalMsk;
		}
		else
		{
			CSRreg.SIGNAL = true;
			GSSIGLBLID.SIGID = (GSSIGLBLID.SIGID & ~signalMsk) | (signalData & signalMsk);

			if (!GSIMR.SIGMSK)
				gsIrq();
		}
	}
	if (interrupts & InterruptFlagFinish)
	{
		mtvuInterrupts.fetch_and(~InterruptFlagFinish, std::memory_order_relaxed);
		GUNIT_WARN("Finish firing");
		gifUnit.gsFINISH.gsFINISHFired = false;
		gifUnit.gsFINISH.gsFINISHPending = true;

		if (!gifUnit.checkPaths(false, true, true, true))
			Gif_FinishIRQ();
	}
	if (interrupts & InterruptFlagLabel)
	{
		mtvuInterrupts.fetch_and(~InterruptFlagLabel, std::memory_order_acquire);
		// If other thread updates gsLabel for a second interrupt, that's okay.  Worst case we think there's a label interrupt but gsLabel is 0
		// We do not want the exchange of gsLabel to move ahead of clearing the flag, or the other thread could add more work before we clear the flag, resulting in an update with the flag unset
		// acquire semantics should supply that guarantee
		const u64 label = gsLabel.exchange(0, std::memory_order_relaxed);
		GUNIT_WARN("LABEL firing");
		const u32 labelMsk = (u32)(label >> 32);
		const u32 labelData = (u32)label;
		GSSIGLBLID.LBLID = (GSSIGLBLID.LBLID & ~labelMsk) | (labelData & labelMsk);
	}
	if (interrupts & InterruptFlagVUEBit)
	{
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
		mtvuInterrupts.fetch_and(~InterruptFlagVUEBit, std::memory_order_acquire);
#else
		mtvuInterrupts.fetch_and(~InterruptFlagVUEBit, std::memory_order_relaxed);
#endif

		if(INSTANT_VU1)
			VU0.VI[REG_VPU_STAT].UL &= ~0xFF00;
		//DevCon.Warning("E-Bit registered %x", VU0.VI[REG_VPU_STAT].UL);
	}
	if (interrupts & InterruptFlagVUTBit)
	{
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
		mtvuInterrupts.fetch_and(~InterruptFlagVUTBit, std::memory_order_acquire);
#else
		mtvuInterrupts.fetch_and(~InterruptFlagVUTBit, std::memory_order_relaxed);
#endif
		VU0.VI[REG_VPU_STAT].UL &= ~0xFF00;
		VU0.VI[REG_VPU_STAT].UL |= 0x0400;
		//DevCon.Warning("T-Bit registered %x", VU0.VI[REG_VPU_STAT].UL);
		hwIntcIrq(7);
	}
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
	if (interrupts & InterruptFlagVUDBit)
	{
		mtvuInterrupts.fetch_and(~InterruptFlagVUDBit, std::memory_order_acquire);
		VU0.VI[REG_VPU_STAT].UL &= ~0x100;
		VU0.VI[REG_VPU_STAT].UL |= 0x200;
		hwIntcIrq(INTC_VU1);
	}
#endif
}

void VU_Thread::KickStart()
{
	semaEvent.NotifyOfWork();
}

bool VU_Thread::IsDone()
{
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
	const bool done = GetReadPos() == GetWritePos();
	if (done)
		FlushXGkick();
	return done;
#else
	return GetReadPos() == GetWritePos();
#endif
}

void VU_Thread::WaitVU()
{
	MTVU_LOG("MTVU - WaitVU!");
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
	FlushXGkick();
#endif
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
	if (!IsOpen())
	{
		pxAssertRel(IsDone(), "Closed VU worker still has pending packets");
		return;
	}
#endif
	const u64 wait_begin = EECycleRateSampler::BeginWait();
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
	pxAssertRel(semaEvent.WaitForEmpty(), "VU worker died before completing its queue");
	pxAssertRel(IsDone(), "VU worker reported empty before publishing completion");
#else
	semaEvent.WaitForEmpty();
#endif
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
	FlushXGkick();
#endif
	EECycleRateSampler::EndVU1Wait(wait_begin);
}

void VU_Thread::ExecuteVU(u32 vu_addr, u32 vif_top, u32 vif_itop, u32 fbrst)
{
	MTVU_LOG("MTVU - ExecuteVU!");
	Get_MTVUChanges(); // Clear any pending interrupts
	ReserveSpace(5);
	Write(MTVU_VU_EXECUTE);
	Write(vu_addr);
	Write(vif_top);
	Write(vif_itop);
	Write(fbrst);
	CommitWritePos();
	gifUnit.TransferGSPacketData(GIF_TRANS_MTVU, NULL, 0);
	KickStart();
	u32 cycles = std::max(Get_vuCycles(), 4u);
	u32 skip_cycles = std::min(cycles, 3000u);
	cpuRegs.cycle += skip_cycles * EmuConfig.Speedhacks.EECycleSkip;
	VU0.cycle += skip_cycles * EmuConfig.Speedhacks.EECycleSkip;
	Get_MTVUChanges();

	if (!INSTANT_VU1)
	{
		VU0.VI[REG_VPU_STAT].UL |= 0x100;
		CPU_INT(VU_MTVU_BUSY, cycles);
	}
}

void VU_Thread::VifUnpack(vifStruct& _vif, VIFregisters& _vifRegs, const u8* data, u32 size)
{
	MTVU_LOG("MTVU - VifUnpack!");
	u32 vif_copy_size = (u32)((uptr)&_vif.StructEnd - (uptr)&_vif.tag);
#if defined(NW_MTVU_UNPACK_TAIL) && NW_MTVU_UNPACK_TAIL
	if ((_vif.cmd & 0xc) == 8 || _vifRegs.cycle.cl < (_vifRegs.cycle.wl ? _vifRegs.cycle.wl : 256))
		size += 16;
#endif
	ReserveSpace(1 + size_u32(vif_copy_size) + size_u32(sizeof(VIFregistersMTVU)) + 1 + size_u32(size));
	Write(MTVU_VIF_UNPACK);
	Write(&_vif.tag, vif_copy_size);
	WriteRegs(&_vifRegs);
	Write(size);
	Write(data, size);
	CommitWritePos();
	KickStart();
}

void VU_Thread::WriteMicroMem(u32 vu_micro_addr, const void* data, u32 size)
{
	MTVU_LOG("MTVU - WriteMicroMem!");
	ReserveSpace(3 + size_u32(size));
	Write(MTVU_VU_WRITE_MICRO);
	Write(vu_micro_addr);
	Write(size);
	Write(data, size);
	CommitWritePos();
	KickStart();
}

void VU_Thread::WriteDataMem(u32 vu_data_addr, const void* data, u32 size)
{
	MTVU_LOG("MTVU - WriteDataMem!");
	ReserveSpace(3 + size_u32(size));
	Write(MTVU_VU_WRITE_DATA);
	Write(vu_data_addr);
	Write(size);
	Write(data, size);
	CommitWritePos();
	KickStart();
}

void VU_Thread::WriteCol(vifStruct& _vif)
{
	MTVU_LOG("MTVU - WriteCol!");
	ReserveSpace(1 + size_u32(sizeof(_vif.MaskCol)));
	Write(MTVU_VIF_WRITE_COL);
	Write(&_vif.MaskCol, sizeof(_vif.MaskCol));
	CommitWritePos();
	KickStart();
}

#if defined(NW_HALF_RENDER) && NW_HALF_RENDER
void VU_Thread::PostFrameMark(u32 word)
{
	ReserveSpace(2);
	Write(MTVU_NW_FRAME_MARK);
	Write(word);
	CommitWritePos();
	KickStart();
}
#endif

void VU_Thread::WriteRow(vifStruct& _vif)
{
	MTVU_LOG("MTVU - WriteRow!");
	ReserveSpace(1 + size_u32(sizeof(_vif.MaskRow)));
	Write(MTVU_VIF_WRITE_ROW);
	Write(&_vif.MaskRow, sizeof(_vif.MaskRow));
	CommitWritePos();
	KickStart();
}
#if defined(NW_MTVU_FASTPATH) && NW_MTVU_FASTPATH
void VU_Thread::ConsumeRingBatched()
{
	u32* const buf = buffer;
	s32 end = GetWritePos();
	s32 rp = m_read_pos;
	FPControlRegister savedFpcr = FPControlRegister::GetCurrent();
	bool fpcrChanged = false;
	for (;;)
	{
		while (rp != end)
		{
			const u32 tag = buf[rp++];
			switch (tag)
			{
				case MTVU_VU_EXECUTE:
				{
					VU1.cycle = 0;
					const s32 addr = static_cast<s32>(buf[rp]);
					vifRegs.top = buf[rp + 1];
					vifRegs.itop = buf[rp + 2];
					vuFBRST = buf[rp + 3];
					rp += 4;
					if (addr != -1)
						VU1.VI[REG_TPC].UL = addr & 0x7FF;
					CpuVU1->SetStartPC(VU1.VI[REG_TPC].UL << 3);
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
					interpreterRunning = true;
#endif
					{
						const FPControlRegister want = EmuConfig.Cpu.VU1FPCR;
						if (FPControlRegister::GetCurrent() != want)
						{
							FPControlRegister::SetCurrent(want);
							fpcrChanged = true;
						}
					}
					NW_MTVU_RUN_VU1(addr);
					gifUnit.gifPath[GIF_PATH_1].FinishGSPacketMTVU();
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
					if (m_pending_xgkick.fetch_add(1, std::memory_order_release) + 1 >= NW_MTVU_XGKICK_BATCH_SIZE)
						FlushXGkick();
#else
					semaXGkick.Post(); // Tell MTGS a path1 packet is complete
#if defined(NW_MTVU_GS_WFE) && NW_MTVU_GS_WFE && defined(__aarch64__)
					__builtin_arm_sev();
#endif
#endif
					vuCycles[vuCycleIdx].store(VU1.cycle, std::memory_order_release);
					vuCycleIdx = (vuCycleIdx + 1) & 3;
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
					if (CpuVU1->IsInterpreter)
						interpreterCompletedRuns.store(interpreterCompletedRuns.load(std::memory_order_relaxed) + 1,
							std::memory_order_release);
#endif
					if (rp != end)
					{
						m_read_pos = rp;
						NW_MTVU_STORE_READ_POS(rp);
					}
					break;
				}
				case MTVU_VU_WRITE_MICRO:
				{
					const u32 vu_micro_addr = buf[rp];
					const u32 size = buf[rp + 1];
					rp += 2;
					NW_MTVU_MICRO_WRITE(vu_micro_addr, &buf[rp], size);
#if defined(NW_MTVU_MICRO_SAME_SKIP) && NW_MTVU_MICRO_SAME_SKIP
					if (std::memcmp(&VU1.Micro[vu_micro_addr], &buf[rp], size) == 0)
					{
						rp += size_u32(size);
						break;
					}
#endif
					CpuVU1->Clear(vu_micro_addr, size);
					memcpy(&VU1.Micro[vu_micro_addr], &buf[rp], size);
					rp += size_u32(size);
					break;
				}
				case MTVU_VU_WRITE_DATA:
				{
					const u32 vu_data_addr = buf[rp];
					const u32 size = buf[rp + 1];
					rp += 2;
					memcpy(&VU1.Mem[vu_data_addr], &buf[rp], size);
					rp += size_u32(size);
					break;
				}
				case MTVU_VIF_WRITE_COL:
					memcpy(&vif.MaskCol, &buf[rp], sizeof(vif.MaskCol));
					rp += size_u32(sizeof(vif.MaskCol));
					break;
				case MTVU_VIF_WRITE_ROW:
					memcpy(&vif.MaskRow, &buf[rp], sizeof(vif.MaskRow));
					rp += size_u32(sizeof(vif.MaskRow));
					break;
				case MTVU_VIF_UNPACK:
				{
					const u32 vif_copy_size = static_cast<u32>((uptr)&vif.StructEnd - (uptr)&vif.tag);
#if defined(NW_VIF_UNPACK_DIRECT) && NW_VIF_UNPACK_DIRECT && defined(__aarch64__)
					{
						const u32* const regs = &buf[rp + size_u32(vif_copy_size)];
						const u32* const body = regs + size_u32(sizeof(VIFregistersMTVU));
						if (nwVifUnpackDirect(reinterpret_cast<const u8*>(&buf[rp]), *reinterpret_cast<const VIFregistersMTVU*>(regs),
								reinterpret_cast<const u8*>(body + 1)))
						{
							rp = static_cast<s32>(body + 1 - buf) + size_u32(*body);
							break;
						}
					}
#endif
					memcpy(&vif.tag, &buf[rp], vif_copy_size);
					rp += size_u32(vif_copy_size);
					const VIFregistersMTVU* src = reinterpret_cast<const VIFregistersMTVU*>(&buf[rp]);
					vifRegs.cycle = src->cycle;
					vifRegs.mode = src->mode;
					vifRegs.num = src->num;
					vifRegs.mask = src->mask;
					vifRegs.itop = src->itop;
					vifRegs.top = src->top;
					rp += size_u32(sizeof(VIFregistersMTVU));
					const u32 size = buf[rp++];
					MTVU_Unpack(&buf[rp], vifRegs);
					rp += size_u32(size);
					break;
				}
				case MTVU_NULL_PACKET:
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
					FlushXGkick();
#endif
					rp = 0;
					break;
#if defined(NW_HALF_RENDER) && NW_HALF_RENDER
				case MTVU_NW_FRAME_MARK:
					NWHalfRender::OnFrameMark(buf[rp++]);
					break;
#endif
					jNO_DEFAULT;
			}
		}
		end = GetWritePos();
		m_read_pos = rp;
		if (rp == end)
			break;
		NW_MTVU_STORE_READ_POS(rp);
	}
#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
	FlushXGkick();
#endif
	NW_MTVU_STORE_READ_POS(rp);
	if (fpcrChanged)
		FPControlRegister::SetCurrent(savedFpcr);
}
#endif

#include "NWStaticRelease.h"
bool VU_Thread::ReleaseRingMemory()
{
	if (IsOpen())
		return false;
	return NWStaticRelease::Zero(buffer, sizeof(buffer));
}
