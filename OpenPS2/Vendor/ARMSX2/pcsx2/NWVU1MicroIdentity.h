// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "VUmicro.h"

#if defined(NW_NOJIT_VU1_MICRO_IDENTITY) && NW_NOJIT_VU1_MICRO_IDENTITY
#if !defined(NW_NOJIT_VU1_MICRO_LINES) || !NW_NOJIT_VU1_MICRO_LINES
#error NW_NOJIT_VU1_MICRO_IDENTITY needs NW_NOJIT_VU1_MICRO_LINES
#endif

#include <array>
#include <cstring>

namespace NWVU1MicroIdentity
{
	inline constexpr u32 LineBytes = 128;
	inline constexpr u32 Lines = VU1_PROGSIZE / LineBytes;

	alignas(64) inline std::array<u32, Lines> lineId{};
	inline u32 contentId = 0;

	inline unsigned refreshedGen = 0;
	inline bool refreshedOnce = false;
	inline u32 lastId = 0;
	inline u64 tableResets = 0;

	inline u32 NextId()
	{
		return lastId == 0x7fffffffu ? 0 : ++lastId;
	}

	template <u32 Bytes, u32 Capacity>
	struct Table
	{
		static_assert(Bytes % 64 == 0 && (Capacity & (Capacity - 1)) == 0);
		static constexpr u32 Slots = Capacity * 2;

		alignas(64) std::array<std::array<u8, Bytes>, Capacity> bytes;
		std::array<u32, Capacity> id;
		std::array<u32, Slots> slot;
		u32 count;

		static u32 Hash(const u8* p)
		{
			u64 h[4] = {0x9e3779b97f4a7c15ull, 0xc2b2ae3d27d4eb4full, 0x165667b19e3779f9ull, 0x27d4eb2f165667c5ull};
			for (u32 at = 0; at < Bytes; at += 32)
				for (u32 k = 0; k < 4; ++k)
				{
					u64 w;
					std::memcpy(&w, p + at + k * 8, 8);
					h[k] = (h[k] ^ w) * 0xff51afd7ed558ccdull;
					h[k] ^= h[k] >> 29;
				}
			u64 r = h[0] ^ (h[1] * 3) ^ (h[2] * 5) ^ (h[3] * 7);
			r *= 0xc4ceb9fe1a85ec53ull;
			return static_cast<u32>(r >> 32);
		}

		u32 Find(const u8* p)
		{
			u32 at = Hash(p) & (Slots - 1);
			for (; slot[at]; at = (at + 1) & (Slots - 1))
			{
				const u32 index = slot[at] - 1;
				if (std::memcmp(bytes[index].data(), p, Bytes) == 0)
					return id[index];
			}
			if (count == Capacity)
			{
				slot.fill(0);
				count = 0;
				++tableResets;
				at = Hash(p) & (Slots - 1);
			}
			const u32 given = NextId();
			if (!given)
				return 0;
			std::memcpy(bytes[count].data(), p, Bytes);
			id[count] = given;
			slot[at] = ++count;
			return given;
		}
	};

	inline Table<LineBytes, 8192> lineTable{};
	inline Table<Lines * sizeof(u32), 512> contentTable{};

	inline void RefreshSlow(const u8* micro, unsigned gen)
	{
		const bool all = !refreshedOnce || int(g_nwVU1MicroWholeGen.load(std::memory_order_relaxed) - refreshedGen) > 0;
		bool changed = !refreshedOnce;
		for (u32 line = 0; line < Lines; ++line)
		{
			if (!all && int(g_nwVU1MicroLineGen[line].load(std::memory_order_relaxed) - refreshedGen) <= 0)
				continue;
			const u32 now = lineTable.Find(micro + line * LineBytes);
			changed |= now != lineId[line] || !now;
			lineId[line] = now;
		}
		if (changed)
		{
			bool known = true;
			for (const u32 id : lineId)
				known &= id != 0;
			contentId = known ? contentTable.Find(reinterpret_cast<const u8*>(lineId.data())) : 0;
		}
		refreshedGen = gen;
		refreshedOnce = true;
	}

	inline void Refresh(const u8* micro)
	{
		const unsigned gen = g_nwVU1MicroGeneration.load(std::memory_order_acquire);
		if (gen != refreshedGen || !refreshedOnce) [[unlikely]]
			RefreshSlow(micro, gen);
	}

	inline bool SameLines(u32 addr, u32 size, const u32* then)
	{
		const u32 first = addr / LineBytes, last = (addr + size - 1) / LineBytes;
		u32 differ = 0;
		for (u32 line = first; line <= last; ++line)
			differ |= (lineId[line] ^ then[line - first]) | (lineId[line] == 0);
		return !differ;
	}
}
#endif
