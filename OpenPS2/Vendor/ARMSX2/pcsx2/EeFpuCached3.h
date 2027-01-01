// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "EeFpuModel.h"
#include <cstring>

namespace R5900::Interpreter::OpcodeImpl::COP1 {
EEFPU_MODEL_CALL bool eeMulOneUlpLow(u32 fs, u32 ft);
}

namespace EeFpuModel::Cached3
{
inline bool AddSub(u32 a, u32 b, bool sub, u32& bits)
{
	const int diff = int((a >> 23) & 255u) - int((b >> 23) & 255u);
	if (diff >= 25) b &= 0x80000000u;
	else if (diff >= 2) b &= 0xffffffffu << (diff - 1);
	else if (diff <= -25) a &= 0x80000000u;
	else if (diff <= -2) a &= 0xffffffffu << (-diff - 1);
	if (sub) b ^= 0x80000000u;
	const u32 ae = (a >> 23) & 255u, be = (b >> 23) & 255u;
	if ((ae && (ae - 25u > 225u)) || (be && (be - 25u > 225u))) return false;
	if (!ae) a &= 0x80000000u;
	if (!be) b &= 0x80000000u;
	float af, bf, result;
	std::memcpy(&af,&a,4); std::memcpy(&bf,&b,4);
	result = af + bf;
	std::memcpy(&bits,&result,4);
	return true;
}

inline bool Mul(u32 a, u32 b, u32& bits)
{
	const u32 ae = (a >> 23) & 255u, be = (b >> 23) & 255u;
	if (ae - 1u >= 254u || be - 1u >= 254u || ae + be - 129u > 249u) return false;
	float af, bf, result;
	std::memcpy(&af,&a,4); std::memcpy(&bf,&b,4);
	result = af * bf;
	std::memcpy(&bits,&result,4);
	if (b & 0xffffu)
	{
		const u64 product = u64(0x800000u | (a & 0x7fffffu)) * (0x800000u | (b & 0x7fffffu));
		const u32 k = (product >> 47) ? 24 : 23;
		if ((product & ((1ull << k) - 1u)) < 0x8000u &&
			R5900::Interpreter::OpcodeImpl::COP1::eeMulOneUlpLow(a,b)) --bits;
	}
	return true;
}
}
