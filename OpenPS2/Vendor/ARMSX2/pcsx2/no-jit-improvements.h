// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"
#include "decoded-block-runner.h"
#include <type_traits>
#if defined(NW_NOJIT_EE_CACHED3) && NW_NOJIT_EE_CACHED3
#include <atomic>
#endif

namespace R5900
{
	struct OPCODE;
}

namespace NoJITImprovements
{
	using ExecuteInstruction = bool (*)(u32 pc, u32 code, const R5900::OPCODE& opcode);
	using EEBlockView = Detail::DecodedBlockView<R5900::OPCODE>;
	using ObserveBlock = void (*)(u32 pc, const EEBlockView& block);

	enum class RuntimeProfileDomain : u8 { IOP, VU0, VU1 };
	struct RuntimeProfileSnapshot { u64 samples = 0, covered_calls = 0, elapsed_ns = 0; };
	u64 ProfileMonotonicNanoseconds();
	void RecordRuntimeProfileSample(RuntimeProfileDomain domain, u64 elapsed_ns, u32 covered_calls = 256);
	RuntimeProfileSnapshot ReadRuntimeProfile(RuntimeProfileDomain domain);

	bool GetEEBlockView(u32 pc, EEBlockView& block);

	template <typename Execute>
	inline bool ExecuteEEBlockInline(u32 pc, Execute&& execute_instruction)
	{
		if constexpr (std::is_pointer_v<std::decay_t<Execute>>)
		{
			if (!execute_instruction)
				return false;
		}
		EEBlockView block;
		if (!GetEEBlockView(pc, block))
			return false;
		Detail::RunDecodedBlock(block, pc, execute_instruction);
		return true;
	}

	template <typename Execute>
	inline bool ExecuteEEBlockInline(u32 pc, Execute&& execute_instruction, ObserveBlock observe)
	{
		if constexpr (std::is_pointer_v<std::decay_t<Execute>>)
			if (!execute_instruction) return false;
		EEBlockView block;
		if (!GetEEBlockView(pc, block))
			return false;
		if (observe)
			observe(pc, block);
		Detail::RunDecodedBlock(block, pc, execute_instruction);
		return true;
	}

	// Executes a validated block of predecoded EE interpreter instructions.
	// Returns false when the current address cannot be cached safely.
	bool ExecuteEEBlock(u32 pc, ExecuteInstruction execute_instruction);
	bool ExecuteEEBlockObserved(u32 pc, ExecuteInstruction execute_instruction, ObserveBlock observe);

	// Drops all cached blocks without releasing the fixed cache allocation.
	void ResetEEBlockCache();

	// Invalidates blocks overlapping an EE word range. Cached bytes are also
	// validated before every reuse, so this is an eager optimization rather
	// than the sole self-modifying-code correctness mechanism.
	void InvalidateEEBlockCache(u32 address, u32 size_in_words);

#if defined(NW_NOJIT_EE_CACHED2) && NW_NOJIT_EE_CACHED2
	namespace Cached2
	{
		static constexpr u32 CAPACITY = 32;
#ifndef NW_EE_CACHED2_SETS
#define NW_EE_CACHED2_SETS 4096
#endif
		static constexpr u32 SETS = NW_EE_CACHED2_SETS;
		static constexpr u32 INVALID = 0xFFFFFFFFu;
#if defined(NW_NOJIT_EE_CACHED3) && NW_NOJIT_EE_CACHED3
		struct Block;
#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
		static constexpr u32 FALLTHRU_MID = 3;
#endif
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
		struct Successor
		{
			const Block* block = nullptr;
			u64 stamp = 0;
			u32 pc = INVALID;
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
			u32 epoch = 0;
#endif
		};
#endif
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
		extern std::atomic<u32> s_link_epoch;
		void BumpLinkEpoch();
#endif
		namespace Cached3
		{
			struct Record;
			struct Context;
			using Handler = void (*)(const Record*, Context*);
			struct Record
			{
				Handler handler;
				u32 cycles;
				u32 pc;
				u16 imm;
				u8 rs, rt, dst, sa, index, code_index;
#if defined(NW_NOJIT_EE_CACHED3_COP2) && NW_NOJIT_EE_CACHED3_COP2
				u32 cop2_raw;
				union { struct { u8 fs, ft, fd; }; struct { u8 gs, gt, gd; }; };
				u8 mask, cop2_op, source, bc, acc, chain;
#if defined(NW_NOJIT_EE_COP2_LEAN_STEPS) && NW_NOJIT_EE_COP2_LEAN_STEPS
				u8 cop2_step;
#endif
#if defined(NW_NOJIT_EE_CACHED3_BRANCH_LEAN) && NW_NOJIT_EE_CACHED3_BRANCH_LEAN
				u8 delay_op;
#endif
				Handler single;
#endif
#if (defined(NW_NOJIT_EE_CACHED3_GENERIC_LEAN) && NW_NOJIT_EE_CACHED3_GENERIC_LEAN) || (defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS)
				u32 next_pc, code;
				void (*interpret)();
#endif
#if defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS
				u32 raw, target;
#endif
			};
#if defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS
#if !defined(NW_NOJIT_EE_CACHED3_COP2) || !NW_NOJIT_EE_CACHED3_COP2
			static_assert(sizeof(Record) == 48);
#endif
			bool IsBranchRecord(u32 code);
#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
			bool IsFallthroughBranch(u32 code, u32 delay);
#endif
#if defined(NW_NOJIT_EE_CACHED3_STATUS_READ) && NW_NOJIT_EE_CACHED3_STATUS_READ
			static constexpr bool StatusRead(u32 code) { return (code & 0xffe0ffffu) == 0x40006000u; }
#endif
#if defined(NW_NOJIT_EE_CACHED3_VERIFY_SPAN) && NW_NOJIT_EE_CACHED3_VERIFY_SPAN
			bool VerifySpanStore(u32 code);
#endif
#elif defined(NW_NOJIT_EE_CACHED3_GENERIC_LEAN) && NW_NOJIT_EE_CACHED3_GENERIC_LEAN
#if !defined(NW_NOJIT_EE_CACHED3_COP2) || !NW_NOJIT_EE_CACHED3_COP2
			static_assert(sizeof(Record) == 40);
#endif
#else
#if !defined(NW_NOJIT_EE_CACHED3_COP2) || !NW_NOJIT_EE_CACHED3_COP2
			static_assert(sizeof(Record) == 24);
#endif
#endif
			void Prepare(Block& block, u32 pc, u32 count);
#if defined(NW_NOJIT_EE_GENERIC_STATS) && NW_NOJIT_EE_GENERIC_STATS
			void ReadGenericStats(const char* names[20], u64 counts[20], u64 totals[3]);
#endif
#if defined(NW_NOJIT_EE_COP2_CHAIN_STATS) && NW_NOJIT_EE_COP2_CHAIN_STATS
			void ReadCop2ChainStats(u64 out[23]);
#endif
		}
#endif
#if defined(NW_NOJIT_EE_PREPARED) && NW_NOJIT_EE_PREPARED
		enum class PureOp : u8
		{
			Generic, Nop, Sll, Srl, Sra, Addiu, Daddiu, Addu, Daddu, Subu, Dsubu,
			And, Or, Xor, Nor, Andi, Ori, Xori, Lui, Slt, Sltu, Slti, Sltiu, Movz, Movn
		};
		struct Prepared
		{
			u32 cycles;
			u16 imm;
			PureOp kind;
			u8 rs, rt, dst;
			u8 end, code_index;
		};
		static_assert(sizeof(Prepared) == 12);
#endif
		struct alignas(64) Block
		{
			u32 pc = INVALID;
			u8 count = 0;
			bool verify = false;
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
			u8 successor_way = 0;
#endif
			u32 gen = 0;
			u32 page = 0;
			u32 stores = 0;
			uptr vmv = 0;
			const u8* host = nullptr;
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
			u64 stamp = 0;
			const std::atomic<u32>* generation = nullptr;
			u8* successor_mru = nullptr;
#endif
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
			Cached3::Record* records = nullptr;
			const R5900::OPCODE** ops = nullptr;
			u32* code = nullptr;
			u8 mid_base = 0;
			u8 record_count = 0;
			mutable Successor exits[2 + FALLTHRU_MID];
#else
			u32 code[CAPACITY];
			const R5900::OPCODE* ops[CAPACITY];
#endif
#if defined(NW_NOJIT_EE_CACHED3) && NW_NOJIT_EE_CACHED3
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
#elif defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
			Cached3::Record records[CAPACITY + 1 + 2 * FALLTHRU_MID];
			mutable Successor exits[2 + FALLTHRU_MID];
#else
			Cached3::Record records[CAPACITY + 1];
#if !defined(NW_NOJIT_EE_CACHED3_SUCC) || !NW_NOJIT_EE_CACHED3_SUCC
			const std::atomic<u32>* generation = nullptr;
#else
			mutable Successor exits[2];
#endif
#endif
#endif
#if defined(NW_NOJIT_EE_PREPARED) && NW_NOJIT_EE_PREPARED
			Prepared prepared[CAPACITY];
#endif
#if defined(NW_NOJIT_EE_CACHED2_LINK) && NW_NOJIT_EE_CACHED2_LINK
			struct Successor
			{
				u32 pc = INVALID;
				const Block* block = nullptr;
			};
			mutable Successor successors[2];
			mutable u8 replace_successor = 0;
#endif
		};
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
		static __fi const Block* TrySuccessor(const Successor& slot, u32 pc, uptr vmv)
		{
			const Block* b = slot.block;
			if (b && slot.pc == pc && slot.stamp == b->stamp && b->vmv == vmv &&
				(!b->generation || b->gen == b->generation->load(std::memory_order_relaxed)))
			{
				if (b->successor_mru)
					*b->successor_mru = b->successor_way;
				return b;
			}
			return nullptr;
		}
#if defined(NW_NOJIT_EE_CACHED3_VERIFY_SUCC) && NW_NOJIT_EE_CACHED3_VERIFY_SUCC
		static __fi void RememberSuccessor(Successor& slot, const Block* b, u32 pc
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
			, u32 epoch
#endif
			)
		{
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
			slot = b ? Successor{b, b->stamp, pc, epoch} : Successor{};
#else
			slot = b ? Successor{b, b->stamp, pc} : Successor{};
#endif
		}
		enum class VerifyResult : u8
		{
			Hit,
			Retry,
			Rebuilt,
		};
		VerifyResult VerifySuccessor(const Block*& b);
#else
		static __fi void RememberSuccessor(Successor& slot, const Block* b, u32 pc
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
			, u32 epoch
#endif
			)
		{
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
			slot = b && !b->verify ? Successor{b, b->stamp, pc, epoch} : Successor{};
#else
			slot = b && !b->verify ? Successor{b, b->stamp, pc} : Successor{};
#endif
		}
#endif
#endif
		const Block* Lookup(u32 pc);
#if defined(NW_NOJIT_EE_CACHED2_LINK) && NW_NOJIT_EE_CACHED2_LINK
		const Block* LookupSuccessor(const Block& from, u32 pc);
#endif
		bool PageChanged(const Block& block);
		void Clear(u32 addr, u32 size_in_words);
		void Reset();
		void ReadStats(u64 out[10]);
#if defined(NW_NOJIT_EE_ENTRY_STATS) && NW_NOJIT_EE_ENTRY_STATS
		void NoteEntry(const Block* b);
		void ReportEntryStats(u64 to);
#endif
#if defined(NW_NOJIT_EE_BUILD_STATS) && NW_NOJIT_EE_BUILD_STATS
		void ReportBuildStats(u64 to);
#endif
#if defined(NW_NOJIT_EE_IDLE_STATS) && NW_NOJIT_EE_IDLE_STATS
		void ReadIdleStats(u64 out[5], u32 pcs[8], u64 pc_time[8], u32 pc_stores[8]);
		void ReadIdleStatsEx(u64 class_time[7], u32 pcs[8], u8 cls[8], u8 len[8], u32 carried[8], u64 slow_time[8]);
#endif
#if defined(NW_NOJIT_EE_CACHED3_IDLE) && NW_NOJIT_EE_CACHED3_IDLE
		void ReadIdleSkipStats(u64 out[6]);
#endif
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP) && NW_NOJIT_EE_CACHED3_LOOPSKIP
		void ReadLoopSkipStats(u64 out[7]);
#endif
#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY) && NW_NOJIT_EE_CACHED3_LOOPSKIP_VERIFY
		void ReadLoopVerifyStats(u64 out[5]);
#endif

		template <typename Execute>
		inline bool Run(u32 pc, Execute&& execute_instruction)
		{
			const Block* b = Lookup(pc);
			if (!b)
				return false;
			const u32 n = b->count, stores = b->stores;
			for (u32 i = 0; i < n; ++i)
			{
				if (!execute_instruction(pc + i * 4u, b->code[i], *b->ops[i]))
					break;
				if (((stores >> i) & 1u) && PageChanged(*b)) [[unlikely]]
					break;
			}
			return true;
		}
	}
#endif
}

