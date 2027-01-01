// SPDX-FileCopyrightText: 2026 NW-Emuji
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

namespace WidescreenScan
{
	struct Ratio
	{
		float value;
		s8 direction;
		u8 rank;
	};

	inline constexpr Ratio RATIOS[] = {
		{448.0f / 512.0f * 4.0f / 3.0f, +1, 0},
		{512.0f / 448.0f * 3.0f / 4.0f, -1, 0},
		{448.0f / 640.0f * 4.0f / 3.0f, +1, 0},
		{640.0f / 448.0f * 3.0f / 4.0f, -1, 0},
		{224.0f / 512.0f * 4.0f / 3.0f, +1, 0},
		{512.0f / 224.0f * 3.0f / 4.0f, -1, 0},
		{224.0f / 640.0f * 4.0f / 3.0f, +1, 0},
		{640.0f / 224.0f * 3.0f / 4.0f, -1, 0},
		{4.0f / 3.0f, +1, 0},
		{640.0f / 448.0f, +1, 1},
		{512.0f / 448.0f, +1, 1},
		{640.0f / 224.0f, +1, 1},
		{512.0f / 224.0f, +1, 1},
		{224.0f / 640.0f, -1, 1},
		{224.0f / 512.0f, -1, 1},
		{3.0f / 4.0f, -1, 2},
		{448.0f / 640.0f, -1, 2},
		{448.0f / 512.0f, -1, 2},
		{640.0f / 512.0f, +1, 2},
		{512.0f / 640.0f, -1, 2},
	};

	struct Candidate
	{
		u32 addr;
		u32 ori_addr;
		u32 old_bits;
		u32 new_bits;
		u32 alt_bits;
		bool literal;
		u8 rank;
	};

	inline float BitsToFloat(u32 u) { float f; std::memcpy(&f, &u, 4); return f; }
	inline u32 FloatToBits(float f) { u32 u; std::memcpy(&u, &f, 4); return u; }

	inline const Ratio* Classify(u32 bits)
	{
		const float f = std::fabs(BitsToFloat(bits));
		if (!std::isfinite(f) || f == 0.0f)
			return nullptr;
		for (const Ratio& r : RATIOS)
		{
			if (std::fabs(f - r.value) <= r.value * 2e-4f)
				return &r;
		}
		return nullptr;
	}

	inline u32 Widened(u32 bits, const Ratio& r)
	{
		return FloatToBits(BitsToFloat(bits) * ((r.direction > 0) ? (4.0f / 3.0f) : 0.75f));
	}

	inline u32 Narrowed(u32 bits, const Ratio& r)
	{
		return FloatToBits(BitsToFloat(bits) * ((r.direction > 0) ? 0.75f : (4.0f / 3.0f)));
	}

	inline u32 HighHalf(u32 bits)
	{
		return (bits + 0x8000u) & 0xFFFF0000u;
	}

	namespace Op
	{
		inline u32 Major(u32 w) { return w >> 26; }
		inline u32 Rs(u32 w) { return (w >> 21) & 31; }
		inline u32 Rt(u32 w) { return (w >> 16) & 31; }
		inline constexpr u32 LUI = 0x0F, ORI = 0x0D, ADDIU = 0x09, LW = 0x23, ANDI = 0x0C, LWC1 = 0x31;
		inline constexpr u32 GP = 28;
		inline bool IsMTC1(u32 w) { return (w >> 21) == ((0x11u << 5) | 0x04u); }
		inline bool WritesRt(u32 w, u32 r)
		{
			const u32 m = Major(w);
			return Rt(w) == r && (m == LUI || m == ORI || m == ADDIU || m == LW || m == ANDI);
		}
	}

	inline u32 Word(const u8* ram, u32 a)
	{
		u32 w;
		std::memcpy(&w, ram + a, 4);
		return w;
	}

	inline bool FloatImmediate(const u8* ram, u32 first, u32 end, u32 a, u32* value, u32* ori)
	{
		const u32 w = Word(ram, a);
		if (Op::Major(w) != Op::LUI || Op::Rs(w) != 0 || Op::Rt(w) == 0)
			return false;
		const u32 rt = Op::Rt(w);
		u32 lo = 0;
		*ori = 0;
		for (u32 b = a + 4; b < std::min(a + 32, end); b += 4)
		{
			const u32 x = Word(ram, b);
			if (Op::Major(x) == Op::ORI && Op::Rs(x) == rt && Op::Rt(x) == rt)
			{
				lo = x & 0xFFFF;
				*ori = b;
				break;
			}
			if (Op::WritesRt(x, rt))
				break;
		}
		*value = ((w & 0xFFFF) << 16) | lo;

		u32 from = (*ori ? *ori : a) + 4;
		if (!*ori && a >= first + 4)
		{
			const u32 prev = Word(ram, a - 4);
			if ((prev >> 16) == 0x1000u)
				from = a + static_cast<u32>(static_cast<s32>(static_cast<s16>(prev & 0xFFFF)) * 4);
		}
		for (u32 b = from; b >= first && b < std::min(from + 32, end); b += 4)
		{
			const u32 x = Word(ram, b);
			if (Op::IsMTC1(x) && Op::Rt(x) == rt)
				return true;
			if (Op::WritesRt(x, rt))
				break;
		}
		return false;
	}

	inline u32 GpBase(u32 gp, u32 ram_size)
	{
		gp &= 0x01FFFFFFu;
		return (gp >= 0x00080000u && gp < ram_size) ? gp : 0;
	}

	template <typename F>
	inline void ForEachLiteralLoad(const u8* ram, u32 ram_size, u32 first, u32 end, u32 gp, F&& found)
	{
		gp = GpBase(gp, ram_size);
		for (u32 a = first; a + 4 <= end; a += 4)
		{
			const u32 w = Word(ram, a);
			if (gp && Op::Major(w) == Op::LWC1 && Op::Rs(w) == Op::GP)
			{
				found(a, (gp + static_cast<u32>(static_cast<s32>(static_cast<s16>(w & 0xFFFF)))) & 0x01FFFFFCu);
				continue;
			}
			if (Op::Major(w) != Op::LUI || Op::Rs(w) != 0 || Op::Rt(w) == 0)
				continue;
			const u32 rt = Op::Rt(w);
			for (u32 b = a + 4; b < std::min(a + 64, end); b += 4)
			{
				const u32 x = Word(ram, b);
				if (Op::Major(x) == Op::LWC1 && Op::Rs(x) == rt)
					found(b, (((w & 0xFFFF) << 16) + static_cast<u32>(static_cast<s32>(static_cast<s16>(x & 0xFFFF)))) & 0x01FFFFFCu);
				if (Op::WritesRt(x, rt))
					break;
			}
		}
	}

	inline std::vector<Candidate> Scan(const u8* ram, u32 ram_size, u32 first, u32 end, u32 gp = 0)
	{
		std::vector<Candidate> out;
		std::vector<u32> seen_at;
		end = std::min(end, ram_size) & ~3u;
		first &= ~3u;

		for (u32 a = first; a + 4 <= end; a += 4)
		{
			u32 value, ori;
			if (!FloatImmediate(ram, first, end, a, &value, &ori))
				continue;
			const Ratio* r = Classify(value);
			if (!r)
				continue;
			u32 nb = Widened(value, *r);
			u32 alt = Narrowed(value, *r);
			if (!ori)
			{
				nb = HighHalf(nb);
				alt = HighHalf(alt);
			}
			const u32 rt = Op::Rt(Word(ram, a));
			bool paired = false;
			for (u32 c = (a >= first + 64) ? a - 64 : first; c < std::min(a + 64, end) && !paired; c += 4)
			{
				const u32 y = Word(ram, c);
				paired = (c != a) && Op::Major(y) == Op::LUI && Op::Rs(y) == 0 && Op::Rt(y) == rt &&
				         (y & 0xFFFF) == ((nb + (ori ? 0x8000u : 0u)) >> 16);
			}
			out.push_back({a, ori, value, nb, alt, false, static_cast<u8>(paired ? 0 : r->rank + 1)});
			seen_at.push_back(a);
		}

		ForEachLiteralLoad(ram, ram_size, first, end, gp, [&](u32 at, u32 lit) {
			if (lit + 4 > ram_size)
				return;
			const u32 v = Word(ram, lit);
			const Ratio* r = Classify(v);
			if (!r)
				return;
			const bool seen = std::any_of(out.begin(), out.end(),
				[lit](const Candidate& c) { return c.literal && c.addr == lit; });
			if (!seen)
			{
				out.push_back({lit, 0, v, Widened(v, *r), Narrowed(v, *r), true, static_cast<u8>(r->rank + 1)});
				seen_at.push_back(at);
			}
		});

		std::vector<size_t> order(out.size());
		for (size_t i = 0; i < order.size(); i++)
			order[i] = i;
		std::stable_sort(order.begin(), order.end(), [&](size_t x, size_t y) {
			return (out[x].rank != out[y].rank) ? (out[x].rank < out[y].rank) : (seen_at[x] < seen_at[y]);
		});
		std::vector<Candidate> sorted;
		sorted.reserve(out.size());
		for (const size_t i : order)
			sorted.push_back(out[i]);
		return sorted;
	}

	inline std::vector<u32> UseSites(const u8* ram, u32 ram_size, u32 first, u32 end, u32 gp, const Candidate& c)
	{
		end = std::min(end, ram_size) & ~3u;
		first &= ~3u;
		std::vector<u32> sites;
		if (!c.literal)
		{
			sites.push_back(c.addr);
			return sites;
		}
		ForEachLiteralLoad(ram, ram_size, first, end, gp, [&](u32 at, u32 lit) {
			if (lit == c.addr)
				sites.push_back(at);
		});
		return sites;
	}

	inline std::vector<Candidate> Nearby(const u8* ram, u32 ram_size, u32 first, u32 end, const std::vector<u32>& sites,
		const std::vector<Candidate>& known, size_t limit)
	{
		constexpr u32 REACH = 0x100;
		end = std::min(end, ram_size) & ~3u;
		first &= ~3u;
		std::vector<std::pair<u32, Candidate>> found;
		for (const u32 site : sites)
		{
			const u32 lo = (site >= first + REACH) ? site - REACH : first;
			const u32 hi = std::min(site + REACH, end);
			for (u32 a = lo; a + 4 <= hi; a += 4)
			{
				u32 value, ori;
				if (!FloatImmediate(ram, first, end, a, &value, &ori))
					continue;
				const float f = std::fabs(BitsToFloat(value));
				if (!std::isfinite(f) || f < 1.0f / 64.0f || f > 64.0f)
					continue;
				const bool listed = std::any_of(known.begin(), known.end(), [a](const Candidate& c) { return !c.literal && c.addr == a; }) ||
				                    std::any_of(found.begin(), found.end(), [a](const auto& n) { return n.second.addr == a; });
				if (listed)
					continue;
				u32 nb = FloatToBits(BitsToFloat(value) * 0.75f);
				u32 alt = FloatToBits(BitsToFloat(value) * (4.0f / 3.0f));
				if (!ori)
				{
					nb = HighHalf(nb);
					alt = HighHalf(alt);
				}
				const u32 distance = (a > site) ? a - site : site - a;
				found.push_back({distance, {a, ori, value, nb, alt, false, 0}});
			}
		}
		std::stable_sort(found.begin(), found.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
		std::vector<Candidate> out;
		for (size_t i = 0; i < found.size() && out.size() < limit; i++)
			out.push_back(found[i].second);
		return out;
	}

	inline void Writes(const Candidate& c, const u8* ram, bool widen, std::vector<std::pair<u32, u32>>* out)
	{
		const u32 bits = widen ? c.new_bits : c.old_bits;
		auto word = [ram](u32 a) { u32 w; std::memcpy(&w, ram + a, 4); return w; };
		if (c.literal)
		{
			out->emplace_back(c.addr, bits);
			return;
		}
		out->emplace_back(c.addr, (word(c.addr) & 0xFFFF0000u) | (bits >> 16));
		if (c.ori_addr)
			out->emplace_back(c.ori_addr, (word(c.ori_addr) & 0xFFFF0000u) | (bits & 0xFFFF));
	}

	struct GeometryFit
	{
		float identity;
		float best;
		float kx, ky;
	};

	enum class Verdict
	{
		Unchanged,
		Wider,
		Narrower,
		Cropped,
		Taller,
		Other,
	};

	inline GeometryFit FitGeometry(const u8* a, const u8* b, int w, int h, const u8* still = nullptr)
	{
		const int x0 = w / 16, x1 = w - w / 16, y0 = h / 16, y1 = h - h / 16;
		const float cx = (w - 1) * 0.5f, cy = (h - 1) * 0.5f;
		constexpr int CHANGED = 6;

		std::vector<u16> pixels;
		pixels.reserve(static_cast<size_t>(w) * h);
		for (int y = y0; y < y1; y++)
			for (int x = x0; x < x1; x++)
				if (std::abs(static_cast<int>(a[y * w + x]) - static_cast<int>(b[y * w + x])) > CHANGED &&
					(!still || std::abs(static_cast<int>(a[y * w + x]) - static_cast<int>(still[y * w + x])) <= CHANGED))
					pixels.push_back(static_cast<u16>(y * w + x));

		GeometryFit fit = {0.0f, 0.0f, 1.0f, 1.0f};
		if (pixels.size() * 50 < static_cast<size_t>((x1 - x0) * (y1 - y0)))
			return fit;

		auto cost = [&](float kx, float ky) {
			double total = 0.0;
			for (const u16 p : pixels)
			{
				const int x = p % w, y = p / w;
				const float sy = std::clamp(cy + (y - cy) * ky, 0.0f, static_cast<float>(h - 1));
				const float sx = std::clamp(cx + (x - cx) * kx, 0.0f, static_cast<float>(w - 1));
				const int iy = std::min(static_cast<int>(sy), h - 2);
				const int ix = std::min(static_cast<int>(sx), w - 2);
				const float fy = sy - iy, fx = sx - ix;
				const u8* r0 = a + iy * w;
				const u8* r1 = r0 + w;
				const float top = r0[ix] + (r0[ix + 1] - r0[ix]) * fx;
				const float bot = r1[ix] + (r1[ix + 1] - r1[ix]) * fx;
				total += std::fabs(top + (bot - top) * fy - b[p]);
			}
			return static_cast<float>(total / pixels.size());
		};

		fit = {cost(1.0f, 1.0f), 0.0f, 1.0f, 1.0f};
		fit.best = fit.identity;
		for (float kx = 0.6f; kx <= 1.61f; kx += 0.04f)
		{
			for (float ky = 0.6f; ky <= 1.61f; ky += 0.04f)
			{
				const float c = cost(kx, ky);
				if (c < fit.best)
					fit = {fit.identity, c, kx, ky};
			}
		}
		const float bx = fit.kx, by = fit.ky;
		for (float kx = bx - 0.04f; kx <= bx + 0.041f; kx += 0.01f)
		{
			for (float ky = by - 0.04f; ky <= by + 0.041f; ky += 0.01f)
			{
				const float c = cost(kx, ky);
				if (c < fit.best)
					fit = {fit.identity, c, kx, ky};
			}
		}
		return fit;
	}

	inline Verdict Judge(const GeometryFit& f)
	{
		if (f.identity < 1.0f)
			return Verdict::Unchanged;
		if (f.identity < f.best * 1.5f)
			return Verdict::Other;
		if (std::fabs(f.kx - 4.0f / 3.0f) < 0.06f && std::fabs(f.ky - 1.0f) < 0.04f)
			return Verdict::Wider;
		if (std::fabs(f.kx - 0.75f) < 0.04f && std::fabs(f.ky - 1.0f) < 0.04f)
			return Verdict::Narrower;
		if (std::fabs(f.kx - 1.0f) < 0.04f && std::fabs(f.ky - 0.75f) < 0.04f)
			return Verdict::Cropped;
		if (std::fabs(f.kx - 1.0f) < 0.04f && std::fabs(f.ky - 4.0f / 3.0f) < 0.06f)
			return Verdict::Taller;
		if (std::fabs(f.kx - 1.0f) < 0.03f && std::fabs(f.ky - 1.0f) < 0.03f)
			return Verdict::Unchanged;
		return Verdict::Other;
	}

	inline float SceneMotion(const u8* a, const u8* b, int w, int h)
	{
		const int x0 = w / 4, x1 = w - w / 4, y0 = h / 5, y1 = h - h / 5;
		u64 total = 0;
		for (int y = y0; y < y1; y++)
			for (int x = x0; x < x1; x++)
				total += static_cast<u64>(std::abs(static_cast<int>(a[y * w + x]) - static_cast<int>(b[y * w + x])));
		return static_cast<float>(total) / static_cast<float>((x1 - x0) * (y1 - y0));
	}
}
