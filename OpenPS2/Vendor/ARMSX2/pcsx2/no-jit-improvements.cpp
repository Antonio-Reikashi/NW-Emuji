// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "no-jit-improvements.h"
#include "NWStaticRelease.h"
#include <memory>
#include <utility>

#include "Config.h"
#include "R5900OpcodeTables.h"
#include "vtlb.h"
#if defined(NW_NOJIT_EE_PAGE_GENERATION) || defined(NW_NOJIT_IOP_DECODED_BLOCKS) || (defined(NW_NOJIT_IOP_RECORDS) && NW_NOJIT_IOP_RECORDS)
#include "Common.h"
#include "NWCodeGeneration.h"
#endif
#if defined(NW_NOJIT_EE_PAGE_GENERATION)
#include "IopThread/IopThreadMode.h"
#endif

#if (defined(NW_NOJIT_EE_BUILD_STATS) && NW_NOJIT_EE_BUILD_STATS) || (defined(NW_NOJIT_EE_ENTRY_STATS) && NW_NOJIT_EE_ENTRY_STATS)
#include <cstdio>
#include "common/Console.h"
#include <cstring>
#endif
#include <array>
#include <bit>
#include <limits>
#include <atomic>
#include <chrono>

namespace NWCodeGeneration
{
#if defined(NW_NOJIT_IOP_RECORDS) && NW_NOJIT_IOP_RECORDS
	static std::atomic<u64> iopBoundary{1};
	u64 ReadIOPBoundary() { return iopBoundary.load(std::memory_order_relaxed); }
	void BoundaryIOP() { iopBoundary.fetch_add(1, std::memory_order_relaxed); }
#endif
#if defined(NW_NOJIT_EE_PAGE_GENERATION) && NW_NOJIT_EE_PAGE_GENERATION
	static std::array<std::atomic<u64>, Ps2MemSize::TotalRam / 4096> eePages{};
	static std::atomic<u64> eeBoundary{1};

	void BoundaryEE() { eeBoundary.fetch_add(1, std::memory_order_relaxed); }

	void WriteEE(const void* destination, size_t bytes)
	{
		if (!eeMem || !bytes) return;
		const uptr base = reinterpret_cast<uptr>(eeMem->Main);
		const uptr start = reinterpret_cast<uptr>(destination);
		if (start < base || start - base >= Ps2MemSize::ExposedRam) return;
		const size_t offset = start - base;
		const size_t end = offset + std::min<size_t>(bytes, Ps2MemSize::ExposedRam - offset) - 1;
		for (size_t page = offset >> 12; page <= (end >> 12); ++page)
		{
			if (eePages[page].load(std::memory_order_relaxed))
				eePages[page].fetch_add(1, std::memory_order_relaxed);
		}
	}

	bool ReadEEStamp(u32 pc, u32 bytes, EEStamp& stamp)
	{
		if (!bytes || IopThread::GetMode() != IopThreadMode::Off || CHECK_CACHE || EmuConfig.Trace.Enabled)
			return false;
		using namespace vtlb_private;
		const u32 addresses[2] = {pc, pc + bytes - 1};
		stamp.boundary = eeBoundary.load(std::memory_order_relaxed);
		for (u32 i = 0; i < 2; ++i)
		{
			const auto mapping = vtlbdata.vmap[addresses[i] >> VTLB_PAGE_BITS];
			if (mapping.isHandler(addresses[i])) return false;
			const uptr ptr = mapping.assumePtr(addresses[i]);
			const uptr base = reinterpret_cast<uptr>(eeMem->Main);
			if (ptr < base || ptr - base >= Ps2MemSize::ExposedRam) return false;
			const size_t page = (ptr - base) >> 12;
			stamp.pages[i] = base + (page << 12);
			u64 generation = eePages[page].load(std::memory_order_relaxed);
			if (!generation)
			{
				generation = 1;
				eePages[page].store(generation, std::memory_order_relaxed);
			}
			stamp.generations[i] = generation;
		}
		return true;
	}
#endif
#if (defined(NW_NOJIT_IOP_DECODED_BLOCKS) && NW_NOJIT_IOP_DECODED_BLOCKS) || (defined(NW_NOJIT_IOP_RECORDS) && NW_NOJIT_IOP_RECORDS)
	static std::array<std::atomic<u64>, Ps2MemSize::TotalIopRam / 4096> iopPages{};
	u64 ReadIOPGeneration(u32 pc)
	{
		auto& page = iopPages[(pc & (Ps2MemSize::ExposedIopRam - 1)) >> 12];
		u64 generation = page.load(std::memory_order_relaxed);
		if (!generation)
		{
			generation = 1;
			page.store(generation, std::memory_order_relaxed);
		}
		return generation;
	}
	void WriteIOPHost(const void* destination, size_t bytes)
	{
		if (!iopMem || !bytes) return;
		const uptr base = reinterpret_cast<uptr>(iopMem->Main);
		const uptr start = reinterpret_cast<uptr>(destination);
		if (start < base || start - base >= Ps2MemSize::ExposedIopRam) return;
		const u32 offset = static_cast<u32>(start - base);
		WriteIOP(offset, static_cast<u32>(std::min<size_t>(bytes, Ps2MemSize::ExposedIopRam - offset)));
	}
	void WriteIOP(u32 address, u32 bytes)
	{
		if (bytes >= Ps2MemSize::ExposedIopRam)
		{
			for (auto& page : iopPages)
				if (page.load(std::memory_order_relaxed)) page.fetch_add(1, std::memory_order_relaxed);
			return;
		}
		while (bytes)
		{
			const u32 physical = address & (Ps2MemSize::ExposedIopRam - 1);
			const u32 chunk = std::min(bytes, 4096 - (physical & 4095));
			auto& page = iopPages[physical >> 12];
			if (page.load(std::memory_order_relaxed)) page.fetch_add(1, std::memory_order_relaxed);
			address += chunk;
			bytes -= chunk;
		}
	}
#endif
}

namespace NoJITImprovements
{
	namespace
	{
		struct RuntimeSampleCounters
		{
			std::atomic<u64> samples{0}, covered_calls{0}, elapsed_ns{0};
		};
		static std::array<RuntimeSampleCounters, 3> s_runtime_samples;
		// Short fixed blocks avoid runtime allocation on the EE execution path.
		// Branch delay slots remain on the original interpreter path because the
		// branch handlers execute them directly.
		static constexpr u32 BLOCK_INSTRUCTION_CAPACITY = 16;
		static constexpr u32 BLOCK_CACHE_SIZE = 4096;
		static constexpr u32 INVALID_PC = std::numeric_limits<u32>::max();

		struct alignas(64) EEBlock
		{
			u32 start_pc = INVALID_PC;
			u8 instruction_count = 0;
#if defined(NW_NOJIT_EE_PAGE_GENERATION) && NW_NOJIT_EE_PAGE_GENERATION
			NWCodeGeneration::EEStamp stamp{};
			bool tracked = false;
#endif
			std::array<u32, BLOCK_INSTRUCTION_CAPACITY> code{};
			std::array<const R5900::OPCODE*, BLOCK_INSTRUCTION_CAPACITY> opcodes{};
		};

		static std::array<EEBlock, BLOCK_CACHE_SIZE> s_ee_blocks;

		static __fi u32 GetCacheIndex(u32 pc)
		{
			const u32 instruction_address = pc >> 2;
			return (instruction_address ^ (instruction_address >> 11) ^ (instruction_address >> 19)) &
				   (BLOCK_CACHE_SIZE - 1);
		}

		static bool IsBlockCurrent(EEBlock& block)
		{
			if (block.instruction_count == 0)
				return false;

			const u32 byte_count = static_cast<u32>(block.instruction_count) * sizeof(u32);
#if defined(NW_NOJIT_EE_PAGE_GENERATION) && NW_NOJIT_EE_PAGE_GENERATION
			NWCodeGeneration::EEStamp current;
			const bool tracked = NWCodeGeneration::ReadEEStamp(block.start_pc, byte_count, current);
			if (tracked && block.tracked && current.boundary == block.stamp.boundary &&
				current.pages[0] == block.stamp.pages[0] && current.pages[1] == block.stamp.pages[1] &&
				current.generations[0] == block.stamp.generations[0] &&
				current.generations[1] == block.stamp.generations[1])
				return true;
			if (vtlb_memSafeCmpBytes(block.start_pc, block.code.data(), byte_count) != 0)
				return false;
			block.tracked = tracked;
			if (tracked) block.stamp = current;
			return true;
#else
			return vtlb_memSafeCmpBytes(block.start_pc, block.code.data(), byte_count) == 0;
#endif
		}

		static bool BuildBlock(EEBlock& block, u32 pc)
		{
			block.start_pc = INVALID_PC;
			block.instruction_count = 0;

			u32 instruction_pc = pc;
			for (u32 i = 0; i < BLOCK_INSTRUCTION_CAPACITY; i++, instruction_pc += sizeof(u32))
			{
				bool valid = false;
				const u32 code = vtlb_ramRead<mem32_t>(instruction_pc, &valid);
				if (!valid)
					break;

				const R5900::OPCODE& opcode = R5900::GetInstruction(code);
				block.code[i] = code;
				block.opcodes[i] = &opcode;
				block.instruction_count++;

				// A store can modify a later instruction in the current block.
				// COP0 operations can alter address translation. End immediately
				// after either so the next block validates the new memory view.
				const bool changes_memory_view =
					(opcode.flags & (IS_BRANCH | IS_STORE)) != 0 || (code >> 26) == 0x10;
#if defined(NW_NOJIT_EE_PAGE_GENERATION) && NW_NOJIT_EE_PAGE_GENERATION
				if ((opcode.flags & IS_LOAD) || (code >> 26) == 0x2f) break;
#endif
				if (changes_memory_view || instruction_pc > (INVALID_PC - sizeof(u32)))
					break;
			}

			if (block.instruction_count == 0)
				return false;

			// Publish the key last so a partially rebuilt slot is never treated
			// as a valid hit if execution is interrupted by a VM exit.
#if defined(NW_NOJIT_EE_PAGE_GENERATION) && NW_NOJIT_EE_PAGE_GENERATION
			block.tracked = NWCodeGeneration::ReadEEStamp(pc, block.instruction_count * 4, block.stamp);
#endif
			block.start_pc = pc;
			return true;
		}

		static bool IsCacheEnabled()
		{
#if defined(PCSX2_DEVBUILD) || defined(PCSX2_RECOMPILER_TESTS)
			// Debug stepping and the interpreter oracle require the original
			// one-instruction fetch path.
			return false;
#else
			// EE cache emulation can intentionally expose instruction bytes
			// which differ from RAM, so side-effect-free RAM validation cannot
			// be used while that compatibility option is active.
			return !CHECK_EEREC && !CHECK_CACHE;
#endif
		}
	}

	bool GetEEBlockView(u32 pc, EEBlockView& view)
	{
		view = {};
		if (!IsCacheEnabled())
			return false;

		EEBlock& block = s_ee_blocks[GetCacheIndex(pc)];
		if (block.start_pc != pc || !IsBlockCurrent(block))
		{
			if (!BuildBlock(block, pc))
				return false;
		}

		view = {block.code.data(), block.opcodes.data(), &block.instruction_count};
		return true;
	}

	bool ExecuteEEBlock(u32 pc, ExecuteInstruction execute_instruction)
	{
		return ExecuteEEBlockObserved(pc, execute_instruction, nullptr);
	}

	bool ExecuteEEBlockObserved(u32 pc, ExecuteInstruction execute_instruction, ObserveBlock observe)
	{
		if (!execute_instruction)
			return false;
		EEBlockView block;
		if (!GetEEBlockView(pc, block))
			return false;
		if (observe)
			observe(pc, block);
		Detail::RunDecodedBlock(block, pc, execute_instruction);
		return true;
	}

	u64 ProfileMonotonicNanoseconds()
	{
		return static_cast<u64>(std::chrono::duration_cast<std::chrono::nanoseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count());
	}

	void RecordRuntimeProfileSample(RuntimeProfileDomain domain, u64 elapsed_ns, u32 covered_calls)
	{
		const auto index = static_cast<std::size_t>(domain);
		if (index >= s_runtime_samples.size() || !covered_calls)
			return;
		auto& sample = s_runtime_samples[index];
		sample.elapsed_ns.fetch_add(elapsed_ns, std::memory_order_relaxed);
		sample.covered_calls.fetch_add(covered_calls, std::memory_order_relaxed);
		sample.samples.fetch_add(1, std::memory_order_relaxed);
	}

	RuntimeProfileSnapshot ReadRuntimeProfile(RuntimeProfileDomain domain)
	{
		const auto index = static_cast<std::size_t>(domain);
		if (index >= s_runtime_samples.size())
			return {};
		const auto& sample = s_runtime_samples[index];
		return {sample.samples.load(std::memory_order_relaxed), sample.covered_calls.load(std::memory_order_relaxed),
			sample.elapsed_ns.load(std::memory_order_relaxed)};
	}

	void ResetEEBlockCache()
	{
		for (EEBlock& block : s_ee_blocks)
		{
			block.start_pc = INVALID_PC;
			block.instruction_count = 0;
		}
	}

	void InvalidateEEBlockCache(u32 address, u32 size_in_words)
	{
		if (size_in_words == 0)
			return;

		// Large clears are cheaper to handle as a complete cache reset.
		if (size_in_words >= BLOCK_CACHE_SIZE)
		{
			ResetEEBlockCache();
			return;
		}

		const u64 clear_start = address;
		const u64 clear_end = clear_start + (static_cast<u64>(size_in_words) * sizeof(u32));
		if (clear_end > (static_cast<u64>(std::numeric_limits<u32>::max()) + 1))
		{
			ResetEEBlockCache();
			return;
		}

		// A cached block can begin up to fifteen instructions before the
		// cleared range. Probe only those possible direct-mapped slots instead
		// of scanning the complete cache.
		const u64 lookbehind = (BLOCK_INSTRUCTION_CAPACITY - 1) * sizeof(u32);
		const u64 candidate_start = (clear_start > lookbehind) ? (clear_start - lookbehind) : 0;
		for (u64 candidate_pc = candidate_start & ~static_cast<u64>(3);
			 candidate_pc < clear_end; candidate_pc += sizeof(u32))
		{
			EEBlock& block = s_ee_blocks[GetCacheIndex(static_cast<u32>(candidate_pc))];
			if (block.instruction_count == 0)
				continue;

			const u64 block_start = block.start_pc;
			const u64 block_end =
				block_start + (static_cast<u64>(block.instruction_count) * sizeof(u32));
			if (clear_start < block_end && block_start < clear_end)
			{
				block.start_pc = INVALID_PC;
				block.instruction_count = 0;
			}
		}
	}
}

#if defined(NW_NOJIT_EE_CACHED2) && NW_NOJIT_EE_CACHED2
#include "Memory.h"
#include "MemoryTypes.h"
#include <cstring>
#include "R5900.h"

namespace NoJITImprovements::Cached2
{
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
	std::atomic<u32> s_link_epoch{1};
	void BumpLinkEpoch()
	{
		s_link_epoch.fetch_add(1, std::memory_order_relaxed);
	}
#endif
	namespace
	{
		using namespace vtlb_private;
		static constexpr u32 PAGES = Ps2MemSize::TotalRam >> 12;
		static constexpr u32 NOT_RAM = 0xFFFFFFFFu;
		static Block s_blocks[SETS];
		static bool s_blocks_released;
		static std::atomic<u32> s_gen[PAGES];
		static u32 s_manual_page[PAGES];
		static u8 s_manual_counter[PAGES];
		static u64 s_stats[10];

		static __fi u32 Index(u32 pc)
		{
			const u32 a = pc >> 2;
			return (a ^ (a >> 13) ^ (a >> 21)) & (SETS - 1);
		}
#if defined(NW_NOJIT_EE_CACHED2_WAYS2) && NW_NOJIT_EE_CACHED2_WAYS2
		static_assert(SETS >= 2 && (SETS & (SETS - 1)) == 0, "NW_EE_CACHED2_SETS must be a power of two >= 2");
#if defined(NW_NOJIT_EE_CACHED2_WAYS4) && NW_NOJIT_EE_CACHED2_WAYS4
		static constexpr u32 WAYS = 4;
		static_assert(SETS >= WAYS, "NW_EE_CACHED2_SETS must be >= 4 with NW_NOJIT_EE_CACHED2_WAYS4");
		static u8 s_ref[SETS];
		static u8 s_hand[SETS / WAYS];
#else
		static constexpr u32 WAYS = 2;
#endif
		static constexpr u32 SET_COUNT = SETS / WAYS;
		static u8 s_mru[SET_COUNT];
		static __fi u32 SetIndex(u32 pc)
		{
#if defined(NW_NOJIT_EE_CACHED2_HASH2) && NW_NOJIT_EE_CACHED2_HASH2
			static_assert(SET_COUNT > 1, "HASH2 needs at least two sets");
			constexpr u32 bits = std::countr_zero(SET_COUNT);
			return ((pc >> 2) * 0x9E3779B1u) >> (32 - bits);
#else
			const u32 a = pc >> 2;
			return (a ^ (a >> 13) ^ (a >> 21)) & (SET_COUNT - 1);
#endif
		}
#endif

#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
		static void BumpBlockStamp(Block& b)
		{
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
			BumpLinkEpoch();
#endif
			if (++b.stamp == 0)
			{
				for (Block& other : s_blocks)
					for (Successor& slot : other.exits) slot = {};
				b.stamp = 1;
			}
#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
			for (Successor& slot : b.exits) slot = {};
#else
			b.exits[0] = {};
			b.exits[1] = {};
#endif
		}
#endif

		static void BumpRamRange(u64 start, u64 end)
		{
			const u64 limit = Ps2MemSize::ExposedRam;
			if (start >= limit)
				return;
			if (end > limit)
				end = limit;
			for (u64 p = start >> 12; p <= ((end - 1) >> 12); ++p)
				s_gen[p].fetch_add(1, std::memory_order_relaxed);
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
			BumpLinkEpoch();
#endif
		}

#if defined(NW_NOJIT_EE_PREPARED) && NW_NOJIT_EE_PREPARED
		static Prepared Prepare(u32 code)
		{
			Prepared p{};
			p.rs = (code >> 21) & 31;
			p.rt = (code >> 16) & 31;
			p.dst = p.rt;
			p.imm = static_cast<u16>(code);
			if ((code >> 26) == 0)
			{
				p.dst = (code >> 11) & 31;
				switch (code & 63)
				{
					case 0x00: p.kind = code ? PureOp::Sll : PureOp::Nop; break;
					case 0x02: p.kind = PureOp::Srl; break;
					case 0x03: p.kind = PureOp::Sra; break;
					case 0x0a: p.kind = PureOp::Movz; break;
					case 0x0b: p.kind = PureOp::Movn; break;
					case 0x21: p.kind = PureOp::Addu; break;
					case 0x23: p.kind = PureOp::Subu; break;
					case 0x24: p.kind = PureOp::And; break;
					case 0x25: p.kind = PureOp::Or; break;
					case 0x26: p.kind = PureOp::Xor; break;
					case 0x27: p.kind = PureOp::Nor; break;
					case 0x2a: p.kind = PureOp::Slt; break;
					case 0x2b: p.kind = PureOp::Sltu; break;
					case 0x2d: p.kind = PureOp::Daddu; break;
					case 0x2f: p.kind = PureOp::Dsubu; break;
				}
				if ((code & 63) <= 3)
					p.imm = (code >> 6) & 31;
			}
			else
			{
				switch (code >> 26)
				{
					case 0x09: p.kind = PureOp::Addiu; break;
					case 0x0a: p.kind = PureOp::Slti; break;
					case 0x0b: p.kind = PureOp::Sltiu; break;
					case 0x0c: p.kind = PureOp::Andi; break;
					case 0x0d: p.kind = PureOp::Ori; break;
					case 0x0e: p.kind = PureOp::Xori; break;
					case 0x0f: p.kind = PureOp::Lui; break;
					case 0x19: p.kind = PureOp::Daddiu; break;
				}
			}
			return p;
		}

		static void PrepareRuns(Block& b, u32 count)
		{
			for (u32 i = 0; i < count;)
			{
				if (b.prepared[i].kind == PureOp::Generic)
				{
					++i;
					continue;
				}
				Prepared& head = b.prepared[i];
				head.code_index = CAPACITY;
				u32 end = i;
				do
				{
					head.cycles += b.ops[end]->cycles;
					if (b.code[end])
						head.code_index = static_cast<u8>(end);
					++end;
				} while (end < count && b.prepared[end].kind != PureOp::Generic);
				head.end = static_cast<u8>(end);
				i = end;
			}
		}
#endif

#if defined(NW_NOJIT_EE_BUILD_STATS) && NW_NOJIT_EE_BUILD_STATS
		struct BuildStat { u32 pc, count, victim, cycles; };
		static BuildStat s_build_stats[1u << 16];
		static u32 s_build_distinct, s_build_overflow;
		static void RecordBuild(u32 pc, u32 victim)
		{
			u32 h = (pc * 0x9E3779B1u) >> 16;
			for (u32 probe = 0; probe < 64; ++probe, h = (h + 1) & 0xFFFFu)
			{
				BuildStat& e = s_build_stats[h];
				if (e.count && e.pc != pc)
					continue;
				if (!e.count) { e.pc = pc; ++s_build_distinct; }
				++e.count;
				e.victim = victim;
				return;
			}
			++s_build_overflow;
		}
#endif
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
#ifndef NW_EE_CACHED2_ARENA_MB
#define NW_EE_CACHED2_ARENA_MB 32
#endif
		static constexpr u32 ARENA_BYTES = NW_EE_CACHED2_ARENA_MB * 1024u * 1024u;
		static constexpr u32 ARENA_PAD = 0xFFFFFFFFu;
		struct alignas(16) ArenaHeader { u32 owner, bytes; u64 reserved; };
		static_assert(sizeof(ArenaHeader) == 16 && alignof(Cached3::Record) <= 16);
		alignas(64) static u8 s_arena[ARENA_BYTES];
		static u32 s_arena_head, s_arena_tail, s_arena_used;
		static Cached3::Record s_scratch_records[CAPACITY + 1 + 2 * FALLTHRU_MID];
		static const R5900::OPCODE* s_scratch_ops[CAPACITY];
		static u32 s_scratch_code[CAPACITY];
		static u64 s_arena_retired;

		static void InvalidateSlot(Block& b)
		{
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
			BumpBlockStamp(b);
#endif
			b.pc = INVALID;
			b.count = 0;
			b.records = nullptr;
			b.ops = nullptr;
			b.code = nullptr;
		}

		static void ArenaRetireOldest()
		{
			ArenaHeader* h = reinterpret_cast<ArenaHeader*>(s_arena + s_arena_tail);
			if (h->owner != ARENA_PAD)
			{
				Block& owner = s_blocks[h->owner];
				if (reinterpret_cast<u8*>(owner.records) == reinterpret_cast<u8*>(h + 1))
				{
					InvalidateSlot(owner);
					++s_arena_retired;
				}
			}
			s_arena_used -= h->bytes;
			s_arena_tail += h->bytes;
			if (s_arena_tail == ARENA_BYTES)
				s_arena_tail = 0;
		}

		static u8* ArenaAllocate(u32 bytes, u32 owner)
		{
			bytes = (bytes + sizeof(ArenaHeader) + 15u) & ~15u;
			for (;;)
			{
				if (!s_arena_used)
					s_arena_head = s_arena_tail = 0;
				const bool full = s_arena_used && s_arena_head == s_arena_tail;
				if (!full && s_arena_head >= s_arena_tail)
				{
					if (ARENA_BYTES - s_arena_head >= bytes)
						break;
					if (s_arena_head != ARENA_BYTES)
					{
						ArenaHeader* pad = reinterpret_cast<ArenaHeader*>(s_arena + s_arena_head);
						pad->owner = ARENA_PAD;
						pad->bytes = ARENA_BYTES - s_arena_head;
						s_arena_used += pad->bytes;
					}
					s_arena_head = 0;
					continue;
				}
				if (!full && s_arena_tail - s_arena_head >= bytes)
					break;
				ArenaRetireOldest();
			}
			ArenaHeader* h = reinterpret_cast<ArenaHeader*>(s_arena + s_arena_head);
			h->owner = owner;
			h->bytes = bytes;
			s_arena_head += bytes;
			s_arena_used += bytes;
			return reinterpret_cast<u8*>(h + 1);
		}

		static void ArenaCommit(Block& b, u32 count)
		{
			const u32 nrec = b.record_count;
			const u32 rec_bytes = nrec * sizeof(Cached3::Record);
			const u32 ops_bytes = count * sizeof(const R5900::OPCODE*);
			u8* chunk = ArenaAllocate(rec_bytes + ops_bytes + count * 4u, static_cast<u32>(&b - s_blocks));
			std::memcpy(chunk, s_scratch_records, rec_bytes);
			std::memcpy(chunk + rec_bytes, s_scratch_ops, ops_bytes);
			std::memcpy(chunk + rec_bytes + ops_bytes, s_scratch_code, count * 4u);
			b.records = reinterpret_cast<Cached3::Record*>(chunk);
			b.ops = reinterpret_cast<const R5900::OPCODE**>(chunk + rec_bytes);
			b.code = reinterpret_cast<u32*>(chunk + rec_bytes + ops_bytes);
		}
#endif
		static bool Build(Block& b, u32 pc)
		{
#if defined(NW_NOJIT_EE_BUILD_STATS) && NW_NOJIT_EE_BUILD_STATS
			RecordBuild(pc, b.pc);
#endif
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
			BumpBlockStamp(b);
#endif
			b.pc = INVALID;
			b.count = 0;
#if defined(NW_NOJIT_EE_CACHED2_LINK) && NW_NOJIT_EE_CACHED2_LINK
			b.successors[0] = {};
			b.successors[1] = {};
			b.replace_successor = 0;
#endif
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
			b.records = s_scratch_records;
			b.ops = s_scratch_ops;
			b.code = s_scratch_code;
#endif
			const VTLBVirtual vmv = vtlbdata.vmap[pc >> VTLB_PAGE_BITS];
			if (vmv.isHandler(pc) || !eeMem)
			{
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
				b.records = nullptr;
				b.ops = nullptr;
				b.code = nullptr;
#endif
				return false;
			}
			const u8* host = reinterpret_cast<const u8*>(vmv.assumePtr(pc));
			const uptr off = reinterpret_cast<uptr>(host) - reinterpret_cast<uptr>(eeMem->Main);
			bool verify = true;
			u32 page = NOT_RAM;
			if (off < Ps2MemSize::ExposedRam)
			{
				page = static_cast<u32>(off >> 12);
				const u32 paddr = static_cast<u32>(off);
				const bool kernel_context = ((pc >> 12) == 0x81) || ((pc >> 12) == 0x80001);
				const vtlb_ProtectionMode mode = kernel_context ? ProtMode_Manual : mmap_GetRamPageInfo(paddr);
				if (mode == ProtMode_None || mode == ProtMode_Write)
				{
					mmap_MarkCountedRamPage(paddr);
					s_manual_page[page] = 0;
					verify = false;
				}
			}
			b.gen = (page != NOT_RAM) ? s_gen[page].load(std::memory_order_acquire) : 0;
			u32 stores = 0, n = 0;
#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
			u32 mids = 0, segment = 0;
#endif
			for (; n < CAPACITY; ++n)
			{
				const u32 ipc = pc + n * 4;
				if (n && (ipc & 0xFFF) == 0)
					break;
				const u32 code = *reinterpret_cast<const u32*>(host + n * 4);
				const R5900::OPCODE& op = R5900::GetInstruction(code);
				b.code[n] = code;
				b.ops[n] = &op;
#if defined(NW_NOJIT_EE_PREPARED) && NW_NOJIT_EE_PREPARED
				b.prepared[n] = Prepare(code);
#endif
				if (op.flags & IS_STORE)
					stores |= 1u << n;
#if defined(NW_NOJIT_EE_CACHED3_STATUS_READ) && NW_NOJIT_EE_CACHED3_STATUS_READ && defined(NW_NOJIT_EE_CACHED3_VERIFY_SPAN) && NW_NOJIT_EE_CACHED3_VERIFY_SPAN
				if ((op.flags & IS_BRANCH) || ((code >> 26) == 0x10 && !Cached3::StatusRead(code)) ||
					(verify && (op.flags & IS_STORE) && !Cached3::VerifySpanStore(code)))
#elif defined(NW_NOJIT_EE_CACHED3_VERIFY_SPAN) && NW_NOJIT_EE_CACHED3_VERIFY_SPAN
				if ((op.flags & IS_BRANCH) || (code >> 26) == 0x10 || (verify && (op.flags & IS_STORE) && !Cached3::VerifySpanStore(code)))
#else
				if ((op.flags & IS_BRANCH) || (code >> 26) == 0x10 || (verify && (op.flags & IS_STORE)))
#endif
				{
#if defined(NW_NOJIT_EE_CACHED3_BRANCH_RECORDS) && NW_NOJIT_EE_CACHED3_BRANCH_RECORDS
					if ((op.flags & IS_BRANCH) && Cached3::IsBranchRecord(code) &&
						n + 1 < CAPACITY && ((ipc + 4) & 0xFFF) != 0)
					{
						const u32 delay = *reinterpret_cast<const u32*>(host + (n + 1) * 4);
						const auto& dop = R5900::GetInstruction(delay);
						if (!(dop.flags & IS_BRANCH))
						{
							++n;
							b.code[n] = delay;
							b.ops[n] = &dop;
#if defined(NW_NOJIT_EE_PREPARED) && NW_NOJIT_EE_PREPARED
							b.prepared[n] = Prepare(delay);
#endif
							if (dop.flags & IS_STORE) stores |= 1u << n;
#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
							if (!verify && !(pc & 3) && mids < FALLTHRU_MID && Cached3::IsFallthroughBranch(code, delay))
							{
								++mids;
								segment = n + 1;
								continue;
							}
#endif
						}
					}
#endif
					++n;
					break;
				}
			}
#if defined(NW_NOJIT_EE_CACHED3_FALLTHRU) && NW_NOJIT_EE_CACHED3_FALLTHRU
			if (n == CAPACITY && mids && segment < n)
			{
				n = segment;
				stores &= (1u << n) - 1;
			}
#endif
			if (!n)
			{
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
				b.records = nullptr;
				b.ops = nullptr;
				b.code = nullptr;
#endif
				return false;
			}
#if defined(NW_NOJIT_EE_CACHED3_VERIFY_SPAN) && NW_NOJIT_EE_CACHED3_VERIFY_SPAN
			b.verify = verify;
#endif
#if defined(NW_NOJIT_EE_CACHED3) && NW_NOJIT_EE_CACHED3
			Cached3::Prepare(b, pc, n);
#endif
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
			ArenaCommit(b, n);
#endif
#if defined(NW_NOJIT_EE_PREPARED) && NW_NOJIT_EE_PREPARED
			PrepareRuns(b, n);
#endif
			b.count = static_cast<u8>(n);
			b.verify = verify;
			b.stores = stores;
			b.page = page;
#if defined(NW_NOJIT_EE_CACHED3) && NW_NOJIT_EE_CACHED3
			b.generation = page != NOT_RAM ? &s_gen[page] : nullptr;
#endif
			b.host = host;
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC && defined(NW_NOJIT_EE_CACHED2_WAYS2) && NW_NOJIT_EE_CACHED2_WAYS2
#if defined(NW_NOJIT_EE_CACHED2_WAYS4) && NW_NOJIT_EE_CACHED2_WAYS4
			b.successor_mru = &s_ref[&b - s_blocks];
			b.successor_way = 1;
#else
			b.successor_mru = &s_mru[SetIndex(pc)];
			b.successor_way = static_cast<u8>((&b - s_blocks) & 1);
#endif
#endif
			b.vmv = vmv.raw();
			b.pc = pc;
			++s_stats[0];
			if (verify) ++s_stats[9];
			return true;
		}

#if defined(NW_NOJIT_EE_CACHED3_VERIFY_INLINE) && NW_NOJIT_EE_CACHED3_VERIFY_INLINE
		static __fi bool SameCode(const Block& b)
		{
			const u8* host = b.host;
			const u32* code = b.code;
			u32 n = b.count;
			for (; n >= 2; n -= 2, host += 8, code += 2)
			{
				u64 m, k;
				std::memcpy(&m, host, 8);
				std::memcpy(&k, code, 8);
				if (m != k)
					return false;
			}
			if (n)
			{
				u32 m;
				std::memcpy(&m, host, 4);
				return m == *code;
			}
			return true;
		}
#endif

		static void ResetManualPage(u32 page)
		{
			const u32 first = page & ~((__pagesize >> 12) - 1);
			for (u32 p = first; p < first + (__pagesize >> 12) && p < PAGES; ++p)
				s_gen[p].fetch_add(1, std::memory_order_relaxed);
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
			BumpLinkEpoch();
#endif
			++s_manual_counter[page];
			mmap_MarkCountedRamPage(page << 12);
			++s_stats[3];
		}
	}

#if (defined(NW_NOJIT_EE_CACHED2_WAYS2) && NW_NOJIT_EE_CACHED2_WAYS2) || (defined(NW_NOJIT_EE_LOOKUP_FAST) && NW_NOJIT_EE_LOOKUP_FAST)
	namespace
	{
		static const Block* LookupSlot(Block& b, u32 pc)
		{
			if (b.pc == pc && b.vmv == vtlbdata.vmap[pc >> VTLB_PAGE_BITS].raw() &&
				(b.page == NOT_RAM || b.gen == s_gen[b.page].load(std::memory_order_relaxed)))
			{
				if (!b.verify)
					return &b;
#if defined(NW_NOJIT_EE_CACHED3_VERIFY_INLINE) && NW_NOJIT_EE_CACHED3_VERIFY_INLINE
				if (SameCode(b))
#else
				if (std::memcmp(b.host, b.code, b.count * 4u) == 0)
#endif
				{
					if (b.page != NOT_RAM && s_manual_counter[b.page] <= 3 &&
						(s_manual_page[b.page] += b.count) > 0xFFFFu && ((b.pc >> 12) != 0x81) && ((b.pc >> 12) != 0x80001))
					{
						ResetManualPage(b.page);
						return Build(b, pc) ? &b : nullptr;
					}
					return &b;
				}
			}
			if (b.pc == INVALID) ++s_stats[4];
			else if (b.pc != pc) ++s_stats[5];
			else if (b.vmv != vtlbdata.vmap[pc >> VTLB_PAGE_BITS].raw()) ++s_stats[6];
			else if (b.page != NOT_RAM && b.gen != s_gen[b.page].load(std::memory_order_relaxed)) ++s_stats[7];
			else ++s_stats[8];
			return Build(b, pc) ? &b : nullptr;
		}

		static __attribute__((noinline)) const Block* LookupSlow(u32 pc)
		{
#if defined(NW_NOJIT_EE_CACHED2_WAYS2) && NW_NOJIT_EE_CACHED2_WAYS2
			const u32 set = SetIndex(pc);
#if defined(NW_NOJIT_EE_CACHED2_WAYS4) && NW_NOJIT_EE_CACHED2_WAYS4
			Block* const w = &s_blocks[set * WAYS];
			u8* const ref = &s_ref[set * WAYS];
			for (u32 k = 0; k < WAYS; ++k)
			{
				if (w[k].pc == pc)
				{
					ref[k] = 1;
					return LookupSlot(w[k], pc);
				}
			}
			u32 victim = WAYS;
			for (u32 k = 0; k < WAYS; ++k)
			{
				if (w[k].pc == INVALID)
				{
					victim = k;
					break;
				}
			}
			if (victim == WAYS)
			{
				u32 hand = s_hand[set];
				while (ref[hand])
				{
					ref[hand] = 0;
					hand = (hand + 1) & (WAYS - 1);
				}
				victim = hand;
				s_hand[set] = static_cast<u8>((hand + 1) & (WAYS - 1));
			}
			ref[victim] = 1;
			return LookupSlot(w[victim], pc);
#else
			Block* const w = &s_blocks[set * 2];
			for (u32 k = 0; k < 2; ++k)
			{
				if (w[k].pc == pc)
				{
					s_mru[set] = static_cast<u8>(k);
					return LookupSlot(w[k], pc);
				}
			}
			const u32 k = (w[0].pc == INVALID) ? 0u : (w[1].pc == INVALID) ? 1u : (s_mru[set] ^ 1u);
			s_mru[set] = static_cast<u8>(k);
			return LookupSlot(w[k], pc);
#endif
#else
			return LookupSlot(s_blocks[Index(pc)], pc);
#endif
		}
	}

	const Block* Lookup(u32 pc)
	{
#if defined(NW_NOJIT_EE_LOOKUP_FAST) && NW_NOJIT_EE_LOOKUP_FAST
		const uptr vmv = vtlbdata.vmap[pc >> VTLB_PAGE_BITS].raw();
#if defined(NW_NOJIT_EE_CACHED2_WAYS2) && NW_NOJIT_EE_CACHED2_WAYS2
		const u32 set = SetIndex(pc);
		const Block* const w = &s_blocks[set * WAYS];
		for (u32 k = 0; k < WAYS; ++k)
		{
			const Block& b = w[k];
			if (b.pc == pc && !b.verify && b.vmv == vmv &&
				(b.page == NOT_RAM || b.gen == s_gen[b.page].load(std::memory_order_relaxed)))
			{
#if defined(NW_NOJIT_EE_CACHED2_WAYS4) && NW_NOJIT_EE_CACHED2_WAYS4
				s_ref[set * WAYS + k] = 1;
#else
				s_mru[set] = static_cast<u8>(k);
#endif
				return &b;
			}
		}
#else
		const Block& b = s_blocks[Index(pc)];
		if (b.pc == pc && !b.verify && b.vmv == vmv &&
			(b.page == NOT_RAM || b.gen == s_gen[b.page].load(std::memory_order_relaxed)))
			return &b;
#endif
		[[clang::musttail]] return LookupSlow(pc);
#else
		return LookupSlow(pc);
#endif
	}
#else
	const Block* Lookup(u32 pc)
	{
		Block& b = s_blocks[Index(pc)];
		if (b.pc == pc && b.vmv == vtlbdata.vmap[pc >> VTLB_PAGE_BITS].raw() &&
			(b.page == NOT_RAM || b.gen == s_gen[b.page].load(std::memory_order_relaxed)))
		{
			if (!b.verify)
				return &b;
#if defined(NW_NOJIT_EE_CACHED3_VERIFY_INLINE) && NW_NOJIT_EE_CACHED3_VERIFY_INLINE
			if (SameCode(b))
#else
			if (std::memcmp(b.host, b.code, b.count * 4u) == 0)
#endif
			{
				if (b.page != NOT_RAM && s_manual_counter[b.page] <= 3 &&
					(s_manual_page[b.page] += b.count) > 0xFFFFu && ((b.pc >> 12) != 0x81) && ((b.pc >> 12) != 0x80001))
				{
					ResetManualPage(b.page);
					return Build(b, pc) ? &b : nullptr;
				}
				return &b;
			}
		}
		if (b.pc == INVALID) ++s_stats[4];
		else if (b.pc != pc) ++s_stats[5];
		else if (b.vmv != vtlbdata.vmap[pc >> VTLB_PAGE_BITS].raw()) ++s_stats[6];
		else if (b.page != NOT_RAM && b.gen != s_gen[b.page].load(std::memory_order_relaxed)) ++s_stats[7];
		else ++s_stats[8];
		return Build(b, pc) ? &b : nullptr;
	}
#endif

#if defined(NW_NOJIT_EE_CACHED3_VERIFY_SUCC) && NW_NOJIT_EE_CACHED3_VERIFY_SUCC
	VerifyResult VerifySuccessor(const Block*& bp)
	{
		Block& b = s_blocks[bp - s_blocks];
#if defined(NW_NOJIT_EE_CACHED3_VERIFY_INLINE) && NW_NOJIT_EE_CACHED3_VERIFY_INLINE
		if (!SameCode(b))
#else
		if (std::memcmp(b.host, b.code, b.count * 4u) != 0)
#endif
			return VerifyResult::Retry;
		if (b.page != NOT_RAM && s_manual_counter[b.page] <= 3 &&
			(s_manual_page[b.page] += b.count) > 0xFFFFu && ((b.pc >> 12) != 0x81) && ((b.pc >> 12) != 0x80001))
		{
			const u32 pc = b.pc;
			ResetManualPage(b.page);
			bp = Build(b, pc) ? &b : nullptr;
			return VerifyResult::Rebuilt;
		}
		return VerifyResult::Hit;
	}
#endif

#if defined(NW_NOJIT_EE_CACHED2_LINK) && NW_NOJIT_EE_CACHED2_LINK
	const Block* LookupSuccessor(const Block& from, u32 pc)
	{
		for (const Block::Successor& link : from.successors)
		{
			if (link.pc != pc || !link.block)
				continue;
			const Block& b = *link.block;
			if (b.pc == pc && !b.verify && b.vmv == vtlbdata.vmap[pc >> VTLB_PAGE_BITS].raw() &&
				(b.page == NOT_RAM || b.gen == s_gen[b.page].load(std::memory_order_relaxed)))
				return &b;
		}

		const u32 from_pc = from.pc;
		const Block* next = Lookup(pc);
		if (next && (next != &from || from_pc == pc))
		{
			u32 slot = from.replace_successor;
			for (u32 i = 0; i < 2; ++i)
				if (from.successors[i].pc == pc)
					slot = i;
			from.successors[slot] = {pc, next};
			from.replace_successor = static_cast<u8>(slot ^ 1u);
		}
		return next;
	}
#endif

	bool PageChanged(const Block& b)
	{
		return b.page != NOT_RAM && b.gen != s_gen[b.page].load(std::memory_order_acquire);
	}

	void Clear(u32 addr, u32 size_in_words)
	{
		const u64 bytes = static_cast<u64>(size_in_words) * 4u;
		if (!bytes)
			return;
		const u64 pstart = addr & 0x1fffffffu;
		BumpRamRange(pstart, pstart + bytes);
		if (bytes <= (1u << 20) && vtlbdata.vmap && eeMem)
		{
			for (u64 v = addr & ~0xFFFull; v < static_cast<u64>(addr) + bytes && v <= 0xFFFFFFFFull; v += 0x1000)
			{
				const VTLBVirtual vmv = vtlbdata.vmap[static_cast<u32>(v) >> VTLB_PAGE_BITS];
				if (vmv.isHandler(static_cast<u32>(v)))
					continue;
				const uptr off = vmv.assumePtr(static_cast<u32>(v)) - reinterpret_cast<uptr>(eeMem->Main);
				if (off < Ps2MemSize::ExposedRam)
					s_gen[off >> 12].fetch_add(1, std::memory_order_relaxed);
			}
		}
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
		BumpLinkEpoch();
#endif
	}

	void Reset()
	{
		if (std::exchange(s_blocks_released, false))
		{
			for (Block& b : s_blocks)
				std::construct_at(&b);
		}
		for (Block& b : s_blocks)
		{
#if defined(NW_NOJIT_EE_CACHED3_SUCC) && NW_NOJIT_EE_CACHED3_SUCC
			BumpBlockStamp(b);
#endif
			b.pc = INVALID;
			b.count = 0;
#if defined(NW_NOJIT_EE_CACHED2_LINK) && NW_NOJIT_EE_CACHED2_LINK
			b.successors[0] = {};
			b.successors[1] = {};
			b.replace_successor = 0;
#endif
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
			b.records = nullptr;
			b.ops = nullptr;
			b.code = nullptr;
#endif
		}
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
		s_arena_head = s_arena_tail = s_arena_used = 0;
#endif
		for (auto& g : s_gen)
			g.fetch_add(1, std::memory_order_relaxed);
#if defined(NW_NOJIT_EE_CACHED3_LINK_EPOCH) && NW_NOJIT_EE_CACHED3_LINK_EPOCH
		BumpLinkEpoch();
#endif
#if defined(NW_NOJIT_EE_CACHED2_WAYS2) && NW_NOJIT_EE_CACHED2_WAYS2
		std::memset(s_mru, 0, sizeof(s_mru));
#if defined(NW_NOJIT_EE_CACHED2_WAYS4) && NW_NOJIT_EE_CACHED2_WAYS4
		std::memset(s_ref, 0, sizeof(s_ref));
		std::memset(s_hand, 0, sizeof(s_hand));
#endif
#endif
		std::memset(s_manual_page, 0, sizeof(s_manual_page));
		std::memset(s_manual_counter, 0, sizeof(s_manual_counter));
		mmap_ResetBlockTracking();
	}

	void ReadStats(u64 out[10])
	{
		for (int i = 0; i < 10; ++i)
			out[i] = s_stats[i];
	}
#if defined(NW_NOJIT_EE_ENTRY_STATS) && NW_NOJIT_EE_ENTRY_STATS
	namespace
	{
		struct EntryStat { u32 pc, count; u64 entries; u32 code[CAPACITY]; };
		static EntryStat s_entry_stats[1u << 15];
		static u64 s_entry_total, s_entry_words;
	}
	void NoteEntry(const Block* b)
	{
		++s_entry_total;
		s_entry_words += b->count;
		u32 h = (b->pc * 0x9E3779B1u) >> 17;
		for (u32 probe = 0; probe < 32; ++probe, h = (h + 1) & 0x7FFFu)
		{
			EntryStat& e = s_entry_stats[h];
			if (e.entries && e.pc != b->pc)
				continue;
			if (!e.entries)
			{
				e.pc = b->pc;
				e.count = b->count;
				std::memcpy(e.code, b->code, b->count * 4u);
			}
			++e.entries;
			return;
		}
	}
	void ReportEntryStats(u64 to)
	{
		EntryStat* top[32] = {};
		auto weight = [](const EntryStat* e) { return e ? e->entries * e->count : 0; };
		for (EntryStat& e : s_entry_stats)
		{
			if (!e.entries || weight(&e) <= weight(top[31]))
				continue;
			int i = 31;
			for (; i > 0 && weight(top[i - 1]) < weight(&e); --i)
				top[i] = top[i - 1];
			top[i] = &e;
		}
		Console.WriteLn("@@NW_EE_ENTRY_STATS@@ to=%llu entries=%llu words=%llu", static_cast<unsigned long long>(to),
			static_cast<unsigned long long>(s_entry_total), static_cast<unsigned long long>(s_entry_words));
		for (int i = 0; i < 32 && top[i]; ++i)
		{
			char hex[CAPACITY * 9 + 1] = {};
			for (u32 k = 0; k < top[i]->count; ++k)
				std::snprintf(hex + k * 9, 10, "%08x ", top[i]->code[k]);
			Console.WriteLn("@@NW_EE_ENTRY_TOP@@ pc=%08x n=%u entries=%llu words=%llu code=%s", top[i]->pc, top[i]->count,
				static_cast<unsigned long long>(top[i]->entries), static_cast<unsigned long long>(weight(top[i])), hex);
		}
		std::memset(s_entry_stats, 0, sizeof(s_entry_stats));
		s_entry_total = s_entry_words = 0;
	}
#endif
#if defined(NW_NOJIT_EE_BUILD_STATS) && NW_NOJIT_EE_BUILD_STATS
	void ReportBuildStats(u64 to)
	{
		BuildStat top[24] = {};
		u64 total = 0;
		for (const BuildStat& e : s_build_stats)
		{
			total += e.count;
			if (e.count <= top[23].count)
				continue;
			int i = 23;
			for (; i > 0 && top[i - 1].count < e.count; --i)
				top[i] = top[i - 1];
			top[i] = e;
		}
		Console.WriteLn("@@NW_EE_BUILD_STATS@@ to=%llu builds=%llu distinct=%u overflow=%u", static_cast<unsigned long long>(to),
			static_cast<unsigned long long>(total), s_build_distinct, s_build_overflow);
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
		{
			u32 live = 0;
			for (const Block& blk : s_blocks)
				live += blk.pc != INVALID;
			Console.WriteLn("@@NW_EE_ARENA@@ to=%llu used=%u head=%u tail=%u retired_total=%llu live_slots=%u", static_cast<unsigned long long>(to),
				s_arena_used, s_arena_head, s_arena_tail, static_cast<unsigned long long>(s_arena_retired), live);
		}
#endif
		for (int i = 0; i < 24 && top[i].count; ++i)
		{
			const u32 pc = top[i].pc;
#if defined(NW_NOJIT_EE_CACHED2_WAYS2) && NW_NOJIT_EE_CACHED2_WAYS2
			const u32 set = SetIndex(pc);
			const Block* w = &s_blocks[set * WAYS];
			Console.WriteLn("@@NW_EE_BUILD_TOP@@ pc=%08x builds=%u victim=%08x set=%u ways=%08x/%u,%08x/%u verify=%d,%d", pc, top[i].count, top[i].victim, set,
				w[0].pc, w[0].count, w[1].pc, w[1].count, w[0].verify ? 1 : 0, w[1].verify ? 1 : 0);
#else
			Console.WriteLn("@@NW_EE_BUILD_TOP@@ pc=%08x builds=%u victim=%08x", pc, top[i].count, top[i].victim);
#endif
		}
		std::memset(s_build_stats, 0, sizeof(s_build_stats));
		s_build_distinct = s_build_overflow = 0;
	}
#endif

	bool ReleaseMemory()
	{
		const bool blocks = NWStaticRelease::DiscardPages(s_blocks, sizeof(s_blocks));
		if (blocks)
			s_blocks_released = true;
#if defined(NW_NOJIT_EE_CACHED2_ARENA) && NW_NOJIT_EE_CACHED2_ARENA
		const bool arena = NWStaticRelease::Zero(s_arena, sizeof(s_arena));
		s_arena_head = s_arena_tail = s_arena_used = 0;
		return blocks && arena;
#else
		return blocks;
#endif
	}
}
#endif

bool NWEECachedReleaseMemory()
{
#if defined(NW_NOJIT_EE_CACHED2) && NW_NOJIT_EE_CACHED2
	return NoJITImprovements::Cached2::ReleaseMemory();
#else
	return false;
#endif
}
