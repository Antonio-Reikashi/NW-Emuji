// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+
#pragma once
#include <cstdint>

namespace NWEEIdle
{
	enum Class : std::uint8_t
	{
		Ok = 0,
		Stores = 1,
		Other = 2,
		Carried = 3,
		BranchKind = 4,
		NotLoop = 5,
		Count = 6
	};

	struct Shape
	{
		std::uint8_t cls = NotLoop;
		std::uint8_t len = 0;
		std::uint32_t carried = 0;
		std::uint32_t written = 0;
	};

	enum OpKind : std::uint8_t { OpNop, OpAlu, OpLoad, OpStore, OpOther };

	inline OpKind Decode(std::uint32_t code, std::uint32_t& reads, std::uint32_t& writes)
	{
		reads = writes = 0;
		const std::uint32_t major = code >> 26, rs = (code >> 21) & 31, rt = (code >> 16) & 31,
		                    rd = (code >> 11) & 31, funct = code & 63;
		const auto bit = [](std::uint32_t r) { return r ? (1u << r) : 0u; };
		if (major == 0)
		{
			switch (funct)
			{
				case 0x00: case 0x02: case 0x03: case 0x38: case 0x3a: case 0x3b: case 0x3c: case 0x3e: case 0x3f:
					if (!rd) return OpNop;
					reads = bit(rt); writes = bit(rd); return OpAlu;
				case 0x04: case 0x06: case 0x07: case 0x14: case 0x16: case 0x17:
				case 0x21: case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: case 0x2a: case 0x2b: case 0x2d: case 0x2f:
					if (!rd) return OpNop;
					reads = bit(rs) | bit(rt); writes = bit(rd); return OpAlu;
				case 0x0a: case 0x0b:
					if (!rd) return OpNop;
					reads = bit(rs) | bit(rt) | bit(rd); writes = bit(rd); return OpAlu;
				default:
					return OpOther;
			}
		}
		switch (major)
		{
			case 0x09: case 0x19: case 0x0a: case 0x0b: case 0x0c: case 0x0d: case 0x0e:
				if (!rt) return OpNop;
				reads = bit(rs); writes = bit(rt); return OpAlu;
			case 0x0f:
				if (!rt) return OpNop;
				writes = bit(rt); return OpAlu;
			case 0x20: case 0x21: case 0x23: case 0x24: case 0x25: case 0x27: case 0x37: case 0x1e:
				reads = bit(rs); writes = bit(rt); return OpLoad;
			case 0x28: case 0x29: case 0x2a: case 0x2b: case 0x2c: case 0x2d: case 0x2e: case 0x3f: case 0x1f:
			case 0x39: case 0x3d: case 0x3e:
				return OpStore;
			default:
				return OpOther;
		}
	}

	inline bool DecodeBranch(std::uint32_t code, std::uint32_t pc, std::uint32_t& reads, std::uint32_t& target)
	{
		reads = 0;
		const std::uint32_t major = code >> 26, rs = (code >> 21) & 31, rt = (code >> 16) & 31;
		const auto bit = [](std::uint32_t r) { return r ? (1u << r) : 0u; };
		target = pc + 4 + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(code & 0xffff)) * 4);
		switch (major)
		{
			case 0x04: case 0x05: case 0x14: case 0x15: reads = bit(rs) | bit(rt); return true;
			case 0x06: case 0x07: case 0x16: case 0x17: reads = bit(rs); return true;
			case 0x01: if (rt <= 3) { reads = bit(rs); return true; } return false;
			case 0x02: target = ((pc + 4) & 0xf0000000u) | ((code & 0x03ffffffu) << 2); return true;
			case 0x11: return rs == 8 && rt <= 3;
			default: return false;
		}
	}

	inline Shape Analyze(const std::uint32_t* code, std::uint32_t count, std::uint32_t pc, std::uint64_t generic_mask,
		std::uint32_t prefix_cycles)
	{
		Shape s;
		if (count < 2 || count > 64)
			return s;
		std::uint32_t breads, target;
		const std::uint32_t bpc = pc + (count - 2) * 4;
		if (!DecodeBranch(code[count - 2], bpc, breads, target) || target != pc)
		{
			const std::uint32_t c = code[count - 2], major = c >> 26;
			const std::uint32_t rel = bpc + 4 + static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(c & 0xffff)) * 4);
			const std::uint32_t abs = ((bpc + 4) & 0xf0000000u) | ((c & 0x03ffffffu) << 2);
			if ((major == 0x03 && abs == pc) || (major == 0x01 && ((c >> 16) & 31) >= 16 && rel == pc))
			{
				s.cls = BranchKind;
				s.len = static_cast<std::uint8_t>(count);
			}
			return s;
		}
		s.len = static_cast<std::uint8_t>(count);
		if (pc == 0x81fc0u || prefix_cycles < 8)
		{
			s.cls = BranchKind;
			return s;
		}
		std::uint32_t written = 0, rbw = 0;
		bool stores = false, other = false;
		for (std::uint32_t i = 0; i < count; ++i)
		{
			std::uint32_t reads, writes;
			if (i == count - 2)
			{
				reads = breads;
				writes = 0;
			}
			else
			{
				const OpKind k = Decode(code[i], reads, writes);
				if (k == OpStore)
					stores = true;
				else if (k == OpOther || ((generic_mask >> i) & 1u))
					other = true;
			}
			rbw |= reads & ~written;
			written |= writes;
		}
		s.written = written;
		s.carried = rbw & written & ~1u;
		s.cls = stores ? Stores : other ? Other : s.carried ? Carried : Ok;
		return s;
	}

	inline std::uint64_t SkipIterations(std::uint64_t cycle, std::uint32_t b0, std::uint64_t next, std::uint64_t D,
		std::uint64_t& new_t)
	{
		new_t = cycle * 8 + b0;
		if (D < 8 || b0 >= 8 || static_cast<std::int64_t>(next - cycle) <= 0)
			return 0;
		const std::uint64_t gap = 8 * (next - cycle) - b0;
		const std::uint64_t m = (gap - 1) / D;
		new_t += m * D;
		return m;
	}
}
