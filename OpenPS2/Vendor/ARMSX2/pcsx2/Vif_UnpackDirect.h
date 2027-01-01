// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "Vif_UnpackKernels2.h"

#include <utility>

namespace NWVifDirect
{
	using Run = void (*)(std::uint8_t* mem, std::uint32_t addr, const std::uint8_t* data, std::uint32_t num, std::uint32_t cl,
		std::uint32_t wl, std::uint32_t skip, uint32x4_t row);

	template <int F, bool Usn, bool Offset>
	static void Vectors(std::uint8_t* mem, std::uint32_t addr, const std::uint8_t* data, std::uint32_t num, std::uint32_t cl,
		std::uint32_t wl, std::uint32_t skip, uint32x4_t row)
	{
		constexpr std::uint32_t size = NWVifK2::Bits(F) / 8 * ((F >> 2) + 1);
		const auto vector = [&](const std::uint8_t* p) __attribute__((always_inline)) {
			const uint32x4_t v = NWVifK2::Decode<F, Usn>(p);
			return Offset ? vaddq_u32(v, row) : v;
		};
		addr &= 0x3ff0u;
		const std::uint32_t step = 16 + (wl == 1 ? skip : 0);
		if ((wl == 1 || skip == 0) && addr + static_cast<std::uint64_t>(num - 1) * step < 0x4000u)
		{
			std::uint8_t* to = mem + addr;
			for (; num >= 4; num -= 4, data += 4 * size, to += 4 * step)
			{
				const uint32x4_t a = vector(data), b = vector(data + size), c = vector(data + 2 * size), d = vector(data + 3 * size);
				vst1q_u32(reinterpret_cast<std::uint32_t*>(to), a);
				vst1q_u32(reinterpret_cast<std::uint32_t*>(to + step), b);
				vst1q_u32(reinterpret_cast<std::uint32_t*>(to + 2 * step), c);
				vst1q_u32(reinterpret_cast<std::uint32_t*>(to + 3 * step), d);
			}
			for (; num; --num, data += size, to += step)
				vst1q_u32(reinterpret_cast<std::uint32_t*>(to), vector(data));
			return;
		}
		do
		{
			vst1q_u32(reinterpret_cast<std::uint32_t*>(mem + (addr & 0x3ff0u)), vector(data));
			data += size;
			addr += 16;
			if (++cl >= wl)
			{
				addr += skip;
				cl = 0;
			}
		} while (--num);
	}

	template <int F, bool Usn, bool Offset>
	constexpr Run Entry()
	{
		if constexpr (!NWVifK2::Valid(F) || F == NWVifK2::V4_5)
			return nullptr;
		else
			return &Vectors<F, NWVifK2::Bits(F) != 32 && Usn, Offset>;
	}
	struct Table
	{
		Run run[2][2][16];
	};
	template <std::size_t... F>
	constexpr Table Make(std::index_sequence<F...>)
	{
		return {{{{Entry<F, false, false>()...}, {Entry<F, true, false>()...}}, {{Entry<F, false, true>()...}, {Entry<F, true, true>()...}}}};
	}
	inline constexpr Table kTable = Make(std::make_index_sequence<16>{});
}
