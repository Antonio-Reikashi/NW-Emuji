// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
#pragma once
#include <arm_neon.h>
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace NWVifK2
{
	struct Ctx
	{
		std::uint8_t* mem;
		std::uint32_t addrMask;
		std::uint32_t addr;
		std::uint32_t num;
		int cl;
		const std::uint8_t* data;
		int skipSize;
		std::uint32_t vSize;
		int cycCl, cycWl;
		bool isFill;
		std::uint32_t mask;
		alignas(16) std::uint32_t row[4];
		alignas(16) std::uint32_t col[4];
	};
	using Kernel = void (*)(Ctx&);

	enum : int
	{
		S32 = 0, S16 = 1, S8 = 2,
		V2_32 = 4, V2_16 = 5, V2_8 = 6,
		V3_32 = 8, V3_16 = 9, V3_8 = 10,
		V4_32 = 12, V4_16 = 13, V4_8 = 14, V4_5 = 15
	};

	constexpr bool Valid(int f) { return (f & 3) != 3 || f == V4_5; }
	constexpr int Bits(int f) { return f == V4_5 ? 0 : 32 >> (f & 3); }

	template <int F, bool Usn>
	static inline __attribute__((always_inline)) uint32x4_t Element1(const std::uint8_t* p)
	{
		if constexpr (Bits(F) == 32)
		{
			std::uint32_t v;
			std::memcpy(&v, p, 4);
			return vdupq_n_u32(v);
		}
		else if constexpr (Bits(F) == 16)
		{
			std::uint16_t v;
			std::memcpy(&v, p, 2);
			return vdupq_n_u32(Usn ? static_cast<std::uint32_t>(v) : static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(v))));
		}
		else
		{
			const std::uint8_t v = *p;
			return vdupq_n_u32(Usn ? static_cast<std::uint32_t>(v) : static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(v))));
		}
	}

	template <int F, bool Usn>
	static inline __attribute__((always_inline)) uint32x4_t Elements4(const std::uint8_t* p)
	{
		if constexpr (Bits(F) == 32)
			return vreinterpretq_u32_u8(vld1q_u8(p));
		else if constexpr (Bits(F) == 16)
		{
			std::uint64_t raw;
			std::memcpy(&raw, p, 8);
			if constexpr (Usn)
				return vmovl_u16(vcreate_u16(raw));
			else
				return vreinterpretq_u32_s32(vmovl_s16(vcreate_s16(raw)));
		}
		else
		{
			std::uint32_t raw;
			std::memcpy(&raw, p, 4);
			if constexpr (Usn)
				return vmovl_u16(vget_low_u16(vmovl_u8(vcreate_u8(raw))));
			else
				return vreinterpretq_u32_s32(vmovl_s16(vget_low_s16(vmovl_s8(vcreate_s8(raw)))));
		}
	}

	template <int F, bool Usn>
	static inline __attribute__((always_inline)) uint32x4_t Elements2(const std::uint8_t* p)
	{
		std::uint32_t a, b;
		if constexpr (Bits(F) == 32)
		{
			std::memcpy(&a, p, 4);
			std::memcpy(&b, p + 4, 4);
		}
		else if constexpr (Bits(F) == 16)
		{
			std::uint16_t x, y;
			std::memcpy(&x, p, 2);
			std::memcpy(&y, p + 2, 2);
			a = Usn ? x : static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(x)));
			b = Usn ? y : static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(y)));
		}
		else
		{
			a = Usn ? p[0] : static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(p[0])));
			b = Usn ? p[1] : static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int8_t>(p[1])));
		}
		const uint32x2_t ab = vset_lane_u32(b, vdup_n_u32(a), 1);
		return vcombine_u32(ab, ab);
	}

	template <int F, bool Usn>
	static inline __attribute__((always_inline)) uint32x4_t Decode(const std::uint8_t* p)
	{
		if constexpr (F == V4_5)
		{
			std::uint16_t raw;
			std::memcpy(&raw, p, 2);
			static constexpr std::uint32_t kMask[4] = {0x001fu, 0x03e0u, 0x7c00u, 0x8000u};
			static constexpr std::int32_t kShift[4] = {3, -2, -7, -8};
			return vshlq_u32(vandq_u32(vdupq_n_u32(raw), vld1q_u32(kMask)), vld1q_s32(kShift));
		}
		else if constexpr ((F >> 2) == 0)
			return Element1<F, Usn>(p);
		else if constexpr ((F >> 2) == 1)
			return Elements2<F, Usn>(p);
		else
			return Elements4<F, Usn>(p);
	}

	template <int F, bool Usn, int Mode, bool Masked>
	static void Run(Ctx& c)
	{
		std::uint8_t* const mem = c.mem;
		const std::uint32_t am = c.addrMask;
		std::uint32_t addr = c.addr, num = c.num;
		int cl = c.cl;
		const std::uint8_t* data = c.data;
		const std::uint32_t vSize = c.vSize;
		const int skip = c.skipSize, ccl = c.cycCl, cwl = c.cycWl;
		const bool fill = c.isFill;
		uint32x4_t row = vld1q_u32(c.row);

		alignas(16) std::uint32_t selD[4][4], selR[4][4], selC[4][4], colV[4][4];
		if constexpr (Masked)
		{
			for (int k = 0; k < 4; ++k)
				for (int lane = 0; lane < 4; ++lane)
				{
					const std::uint32_t n = (c.mask >> (k * 8 + lane * 2)) & 3u;
					selD[k][lane] = n == 0 ? ~0u : 0u;
					selR[k][lane] = n == 1 ? ~0u : 0u;
					selC[k][lane] = n == 2 ? ~0u : 0u;
					colV[k][lane] = c.col[k];
				}
		}

		do
		{
			std::uint32_t* const dest = reinterpret_cast<std::uint32_t*>(mem + (addr & am));
			const uint32x4_t d = Decode<F, Usn>(data);
			uint32x4_t out;
			if constexpr (Masked)
			{
				const int k = std::min(cl, 3);
				const uint32x4_t sd = vld1q_u32(selD[k]);
				uint32x4_t v;
				if constexpr (Mode == 1)
					v = vaddq_u32(d, row);
				else if constexpr (Mode == 2)
				{
					v = vaddq_u32(row, d);
					row = vbslq_u32(sd, v, row);
				}
				else if constexpr (Mode == 3)
				{
					v = d;
					row = vbslq_u32(sd, d, row);
				}
				else
					v = d;
				const uint32x4_t old = vld1q_u32(dest);
				out = vbslq_u32(sd, v,
					vbslq_u32(vld1q_u32(selR[k]), row, vbslq_u32(vld1q_u32(selC[k]), vld1q_u32(colV[k]), old)));
			}
			else
			{
				if constexpr (Mode == 1)
					out = vaddq_u32(d, row);
				else if constexpr (Mode == 2)
					out = row = vaddq_u32(row, d);
				else if constexpr (Mode == 3)
					out = row = d;
				else
					out = d;
			}
			vst1q_u32(dest, out);

			addr += 16;
			--num;
			++cl;
			if (fill)
			{
				if (cl <= ccl)
					data += vSize;
				else if (cl == cwl)
					cl = 0;
			}
			else
			{
				data += vSize;
				if (cl >= cwl)
				{
					addr += static_cast<std::uint32_t>(skip);
					cl = 0;
				}
			}
		} while (num);

		c.addr = addr;
		c.num = num;
		c.cl = cl;
		c.data = data;
		vst1q_u32(c.row, row);
	}

	template <int F, bool Usn, int Mode, bool Masked>
	constexpr Kernel Entry()
	{
		if constexpr (!Valid(F))
			return nullptr;
		else if constexpr (F == V4_5 && Mode != 0)
			return &Run<F, false, 0, Masked>;
		else if constexpr (Bits(F) == 32 || F == V4_5)
			return &Run<F, false, Mode, Masked>;
		else
			return &Run<F, Usn, Mode, Masked>;
	}

	template <bool Usn, int F>
	constexpr void FillFormat(Kernel (&t)[4][2])
	{
		t[0][0] = Entry<F, Usn, 0, false>(); t[0][1] = Entry<F, Usn, 0, true>();
		t[1][0] = Entry<F, Usn, 1, false>(); t[1][1] = Entry<F, Usn, 1, true>();
		t[2][0] = Entry<F, Usn, 2, false>(); t[2][1] = Entry<F, Usn, 2, true>();
		t[3][0] = Entry<F, Usn, 3, false>(); t[3][1] = Entry<F, Usn, 3, true>();
	}

	template <bool Usn>
	constexpr void FillUsn(Kernel (&t)[16][4][2])
	{
		FillFormat<Usn, 0>(t[0]); FillFormat<Usn, 1>(t[1]); FillFormat<Usn, 2>(t[2]); FillFormat<Usn, 3>(t[3]);
		FillFormat<Usn, 4>(t[4]); FillFormat<Usn, 5>(t[5]); FillFormat<Usn, 6>(t[6]); FillFormat<Usn, 7>(t[7]);
		FillFormat<Usn, 8>(t[8]); FillFormat<Usn, 9>(t[9]); FillFormat<Usn, 10>(t[10]); FillFormat<Usn, 11>(t[11]);
		FillFormat<Usn, 12>(t[12]); FillFormat<Usn, 13>(t[13]); FillFormat<Usn, 14>(t[14]); FillFormat<Usn, 15>(t[15]);
	}

	struct Table
	{
		Kernel k[2][16][4][2] = {};
		constexpr Table()
		{
			FillUsn<false>(k[0]);
			FillUsn<true>(k[1]);
		}
	};
	inline constexpr Table kTable{};

	inline Kernel Select(unsigned upkNum, int usn, unsigned mode)
	{
		if (mode > 3)
			return nullptr;
		return kTable.k[usn ? 1 : 0][upkNum & 0x0f][mode][(upkNum & 0x10) ? 1 : 0];
	}

#if defined(NW_VIF_FASTPATH2) && NW_VIF_FASTPATH2
	inline bool NoFillOK(const Ctx& c)
	{
		return !c.isFill && c.cl >= 0 && c.cl < c.cycWl && c.num != 0;
	}

	struct Plans
	{
		uint32x4_t d[4], r[4], k[4];
	};

	static inline __attribute__((always_inline)) void BuildPlans(std::uint32_t mask, Plans& p)
	{
		static constexpr std::int32_t kShift[4] = {0, -2, -4, -6};
		const int32x4_t sh = vld1q_s32(kShift);
		const uint32x4_t three = vdupq_n_u32(3u);
		for (int k = 0; k < 4; ++k)
		{
			const uint32x4_t n = vandq_u32(vshlq_u32(vdupq_n_u32(mask >> (8 * k)), sh), three);
			p.d[k] = vceqq_u32(n, vdupq_n_u32(0u));
			p.r[k] = vceqq_u32(n, vdupq_n_u32(1u));
			p.k[k] = vceqq_u32(n, vdupq_n_u32(2u));
		}
	}

	template <int F, bool Usn, int Mode, bool Masked>
	static void RunNoFill(Ctx& c)
	{
		std::uint8_t* const mem = c.mem;
		const std::uint32_t am = c.addrMask;
		std::uint32_t addr = c.addr, num = c.num;
		int cl = c.cl;
		const std::uint8_t* data = c.data;
		const std::uint32_t vSize = c.vSize;
		const std::uint32_t skip = static_cast<std::uint32_t>(c.skipSize);
		const int cwl = c.cycWl;
		uint32x4_t row = vld1q_u32(c.row);

		if constexpr (!Masked)
		{
			const auto put = [&]() __attribute__((always_inline)) {
				const uint32x4_t d = Decode<F, Usn>(data);
				uint32x4_t out;
				if constexpr (Mode == 1)
					out = vaddq_u32(d, row);
				else if constexpr (Mode == 2)
					out = row = vaddq_u32(row, d);
				else if constexpr (Mode == 3)
					out = row = d;
				else
					out = d;
				vst1q_u32(reinterpret_cast<std::uint32_t*>(mem + (addr & am)), out);
				data += vSize;
			};
			if (skip == 0)
			{
				const std::uint64_t total = static_cast<std::uint64_t>(cl) + num;
				do
				{
					put();
					addr += 16;
				} while (--num);
				cl = static_cast<int>(total % static_cast<std::uint64_t>(cwl));
			}
			else if (cwl == 1)
			{
				const std::uint32_t step = 16u + skip;
				do
				{
					put();
					addr += step;
				} while (--num);
				cl = 0;
			}
			else
			{
				do
				{
					std::uint32_t run = static_cast<std::uint32_t>(cwl - cl);
					if (run > num)
						run = num;
					num -= run;
					cl += static_cast<int>(run);
					do
					{
						put();
						addr += 16;
					} while (--run);
					if (cl >= cwl)
					{
						addr += skip;
						cl = 0;
					}
				} while (num);
			}
		}
		else
		{
			Plans p;
			BuildPlans(c.mask, p);
			uint32x4_t col[4], base[4], keep[4];
			uint32x4_t anyKeep = vdupq_n_u32(0u);
			for (int k = 0; k < 4; ++k)
			{
				col[k] = vdupq_n_u32(c.col[k]);
				keep[k] = vmvnq_u32(vorrq_u32(p.d[k], vorrq_u32(p.r[k], p.k[k])));
				anyKeep = vorrq_u32(anyKeep, keep[k]);
				base[k] = vorrq_u32(vandq_u32(p.r[k], row), vandq_u32(p.k[k], col[k]));
			}
			const bool protect = vmaxvq_u32(anyKeep) != 0;
			bool uniform = c.mask == (c.mask & 0xffu) * 0x01010101u;
			if (uniform && vmaxvq_u32(p.k[0]) != 0)
				uniform = c.col[0] == c.col[1] && c.col[0] == c.col[2] && c.col[0] == c.col[3];
			const auto put = [&](int k) __attribute__((always_inline)) {
				std::uint32_t* const dest = reinterpret_cast<std::uint32_t*>(mem + (addr & am));
				const uint32x4_t d = Decode<F, Usn>(data);
				uint32x4_t out;
				if constexpr (Mode == 0 || Mode == 1)
				{
					const uint32x4_t v = Mode == 1 ? vaddq_u32(d, row) : d;
					out = vorrq_u32(vandq_u32(p.d[k], v), base[k]);
					if (protect)
						out = vorrq_u32(out, vandq_u32(keep[k], vld1q_u32(dest)));
				}
				else
				{
					uint32x4_t v;
					if constexpr (Mode == 2)
						v = vaddq_u32(row, d);
					else
						v = d;
					row = vbslq_u32(p.d[k], v, row);
					out = vbslq_u32(p.d[k], v, vbslq_u32(p.r[k], row, vbslq_u32(p.k[k], col[k], vld1q_u32(dest))));
				}
				vst1q_u32(dest, out);
				data += vSize;
			};
			if (cwl == 1)
			{
				const std::uint32_t step = 16u + skip;
				do
				{
					put(0);
					addr += step;
				} while (--num);
				cl = 0;
			}
			else if (uniform && skip == 0)
			{
				const std::uint64_t total = static_cast<std::uint64_t>(cl) + num;
				do
				{
					put(0);
					addr += 16;
				} while (--num);
				cl = static_cast<int>(total % static_cast<std::uint64_t>(cwl));
			}
			else if (uniform)
			{
				do
				{
					std::uint32_t run = static_cast<std::uint32_t>(cwl - cl);
					if (run > num)
						run = num;
					num -= run;
					cl += static_cast<int>(run);
					do
					{
						put(0);
						addr += 16;
					} while (--run);
					if (cl >= cwl)
					{
						addr += skip;
						cl = 0;
					}
				} while (num);
			}
			else
			{
				do
				{
					std::uint32_t run = static_cast<std::uint32_t>(cwl - cl);
					if (run > num)
						run = num;
					num -= run;
					do
					{
						put(cl < 3 ? cl : 3);
						addr += 16;
						++cl;
					} while (--run);
					if (cl >= cwl)
					{
						addr += skip;
						cl = 0;
					}
				} while (num);
			}
		}

		c.addr = addr;
		c.num = num;
		c.cl = cl;
		c.data = data;
		vst1q_u32(c.row, row);
	}

	template <int F, bool Usn, int Mode, bool Masked>
	constexpr Kernel EntryNF()
	{
		if constexpr (!Valid(F))
			return nullptr;
		else if constexpr (F == V4_5 && Mode != 0)
			return &RunNoFill<F, false, 0, Masked>;
		else if constexpr (Bits(F) == 32 || F == V4_5)
			return &RunNoFill<F, false, Mode, Masked>;
		else
			return &RunNoFill<F, Usn, Mode, Masked>;
	}

	template <bool Usn, int F>
	constexpr void FillFormatNF(Kernel (&t)[4][2])
	{
		t[0][0] = EntryNF<F, Usn, 0, false>(); t[0][1] = EntryNF<F, Usn, 0, true>();
		t[1][0] = EntryNF<F, Usn, 1, false>(); t[1][1] = EntryNF<F, Usn, 1, true>();
		t[2][0] = EntryNF<F, Usn, 2, false>(); t[2][1] = EntryNF<F, Usn, 2, true>();
		t[3][0] = EntryNF<F, Usn, 3, false>(); t[3][1] = EntryNF<F, Usn, 3, true>();
	}

	template <bool Usn>
	constexpr void FillUsnNF(Kernel (&t)[16][4][2])
	{
		FillFormatNF<Usn, 0>(t[0]); FillFormatNF<Usn, 1>(t[1]); FillFormatNF<Usn, 2>(t[2]); FillFormatNF<Usn, 3>(t[3]);
		FillFormatNF<Usn, 4>(t[4]); FillFormatNF<Usn, 5>(t[5]); FillFormatNF<Usn, 6>(t[6]); FillFormatNF<Usn, 7>(t[7]);
		FillFormatNF<Usn, 8>(t[8]); FillFormatNF<Usn, 9>(t[9]); FillFormatNF<Usn, 10>(t[10]); FillFormatNF<Usn, 11>(t[11]);
		FillFormatNF<Usn, 12>(t[12]); FillFormatNF<Usn, 13>(t[13]); FillFormatNF<Usn, 14>(t[14]); FillFormatNF<Usn, 15>(t[15]);
	}

	struct TableNF
	{
		Kernel k[2][16][4][2] = {};
		constexpr TableNF()
		{
			FillUsnNF<false>(k[0]);
			FillUsnNF<true>(k[1]);
		}
	};
	inline constexpr TableNF kTableNF{};

	inline Kernel SelectNoFill(unsigned upkNum, int usn, unsigned mode)
	{
		if (mode > 3)
			return nullptr;
		return kTableNF.k[usn ? 1 : 0][upkNum & 0x0f][mode][(upkNum & 0x10) ? 1 : 0];
	}
#endif
}
