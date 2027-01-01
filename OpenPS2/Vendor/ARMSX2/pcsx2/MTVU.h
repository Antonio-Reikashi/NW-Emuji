// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include "common/Threading.h"
#include "Vif.h"
#include "Vif_Dma.h"
#include "VUmicro.h"
#include "NWHalfRender.h"

#include <thread>

#define MTVU_LOG(...) do{} while(0)
//#define MTVU_LOG DevCon.WriteLn

#if defined(NW_MTVU_FASTPATH) && NW_MTVU_FASTPATH
#define NW_MTVU_CONSUME_BATCHED() { ConsumeRingBatched(); continue; }
#else
#define NW_MTVU_CONSUME_BATCHED()
#endif
#if defined(NW_VIF_FASTPATH2) && NW_VIF_FASTPATH2 && defined(__aarch64__)
extern void nwVifUnpackMTVU(const u8* data, bool isFill);
#define NW_MTVU_NVIF_UNPACK(data, regs, isFill) nwVifUnpackMTVU((const u8*)(data), (isFill))
#else
#define NW_MTVU_NVIF_UNPACK(data, regs, isFill) _nVifUnpack(1, (u8*)(data), (regs).mode, (isFill))
#endif
#if defined(NW_VIF_UNPACK_DIRECT) && NW_VIF_UNPACK_DIRECT && defined(__aarch64__)
extern bool nwVifUnpackDirect(const u8* record, const VIFregistersMTVU& regs, const u8* data);
#endif
#if defined(NW_HALF_RENDER) && NW_HALF_RENDER
#define NW_MTVU_RUN_VU1(addr) do { if (!NWHalfRender::BeginExecute((addr) == -1)) { CpuVU1->Execute(vu1RunCycles); NWHalfRender::EndExecute(); } } while (0)
#define NW_MTVU_MICRO_WRITE(addr, data, size) NWHalfRender::OnMicroWrite((addr), (data), (size))
#else
#define NW_MTVU_RUN_VU1(addr) CpuVU1->Execute(vu1RunCycles)
#define NW_MTVU_MICRO_WRITE(addr, data, size) do {} while (0)
#endif

// Notes:
// - This class should only be accessed from the EE thread...
// - buffer_size must be power of 2
// - ring-buffer has no complete pending packets when read_pos==write_pos
class VU_Thread final {
	static const s32 buffer_size = (_1mb * 16) / sizeof(s32);

	u32 buffer[buffer_size];
	// Note: keep atomic on separate cache line to avoid CPU conflict
	alignas(__cachelinesize) std::atomic<int> m_ato_read_pos; // Only modified by VU thread
	alignas(__cachelinesize) std::atomic<int> m_ato_write_pos;    // Only modified by EE thread
	alignas(__cachelinesize) int  m_read_pos; // temporary read pos (local to the VU thread)
	int  m_write_pos; // temporary write pos (local to the EE thread)
	Threading::WorkSema semaEvent;
	std::atomic_bool m_shutdown_flag{false};

	Threading::Thread m_thread;

#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
	alignas(__cachelinesize) std::atomic<int> m_pending_xgkick{0};
	std::atomic_flag m_xgkick_posting = ATOMIC_FLAG_INIT;
#endif

public:
	alignas(16)  vifStruct        vif;
	alignas(16)  VIFregisters     vifRegs;
	Threading::UserspaceSemaphore semaXGkick;
	std::atomic<unsigned int> vuCycles[4]; // Used for VU cycle stealing hack
	u32 vuCycleIdx;  // Used for VU cycle stealing hack
	u32 vuFBRST;
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
	bool interpreterRunning = false;
	std::atomic<u64> interpreterCompletedRuns{0};
#endif

	enum InterruptFlag {
		InterruptFlagFinish = 1 << 0,
		InterruptFlagSignal = 1 << 1,
		InterruptFlagLabel  = 1 << 2,
		InterruptFlagVUEBit = 1 << 3,
		InterruptFlagVUTBit = 1 << 4,
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
		InterruptFlagVUDBit = 1 << 5,
#endif
	};

	std::atomic<u32> mtvuInterrupts; // Used for GS Signal, Finish etc, plus VU End/T-Bit
	std::atomic<u64> gsLabel; // Used for GS Label command
	std::atomic<u64> gsSignal; // Used for GS Signal command

	VU_Thread();
	~VU_Thread();

	__fi const Threading::ThreadHandle& GetThreadHandle() const { return m_thread; }

	/// Returns true if the VU thread has been started.
	__fi bool IsOpen() const { return m_thread.Joinable(); }

	/// Ensures the VU thread is started.
	void Open();

	/// Shuts down the VU thread if it is currently running.
	void Close();

	void Reset();

	bool ReleaseRingMemory();

	// Get MTVU to start processing its packets if it isn't already
	void KickStart();

	// Used for assertions...
	bool IsDone();

	// Waits till MTVU is done processing
	void WaitVU();

#if defined(NW_MTVU_BATCHED_XGKICK_POST) && NW_MTVU_BATCHED_XGKICK_POST
	void FlushXGkick();
#endif

	// Applies what the VU thread has flagged (GS signal/finish/label, VU1
	// E-bit and T-bit stops) on the EE thread. Called on every EE event test
	// and almost always finds nothing, so the flag test is inline and only
	// the handling is a call.
	__fi void Get_MTVUChanges()
	{
		// Note: Atomic communication is with Gif_Unit.cpp Gif_HandlerAD_MTVU
		const u32 interrupts = mtvuInterrupts.load(std::memory_order_relaxed);
		if (interrupts)
			Apply_MTVUChanges(interrupts);
	}

	// The out-of-line half of Get_MTVUChanges: `interrupts` is the flag word
	// it just loaded.
	void Apply_MTVUChanges(u32 interrupts);

	void ExecuteVU(u32 vu_addr, u32 vif_top, u32 vif_itop, u32 fbrst);

	void VifUnpack(vifStruct& _vif, VIFregisters& _vifRegs, const u8* data, u32 size);

	// Writes to VU's Micro Memory (size in bytes)
	void WriteMicroMem(u32 vu_micro_addr, const void* data, u32 size);

	// Writes to VU's Data Memory (size in bytes)
	void WriteDataMem(u32 vu_data_addr, const void* data, u32 size);

	void WriteCol(vifStruct& _vif);

	void WriteRow(vifStruct& _vif);

#if defined(NW_HALF_RENDER) && NW_HALF_RENDER
	void PostFrameMark(u32 word);
#endif

private:
	void ExecuteRingBuffer();
#if defined(NW_MTVU_FASTPATH) && NW_MTVU_FASTPATH
	void ConsumeRingBatched();
#endif

	void WaitOnSize(s32 size, bool before_wrap = false);
	void ReserveSpace(s32 size);

	s32 GetReadPos();
	s32 GetWritePos();

	u32* GetWritePtr();

	void CommitWritePos();
	void CommitReadPos();

	u32 Read();
	void Read(void* dest, u32 size);
	void ReadRegs(VIFregisters* dest);

	void Write(u32 val);
	void Write(const void* src, u32 size);
	void WriteRegs(VIFregisters* src);

	u32 Get_vuCycles();
};

extern VU_Thread vu1Thread;
