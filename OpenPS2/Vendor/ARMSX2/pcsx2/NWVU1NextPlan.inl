// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

enum class UpperKind : u8 { Nop, Fmac, Cross, Misc, Clip };
struct UpperOp
{
	UpperKind kind = UpperKind::Nop;
	Arith arith{};
	Misc misc{};
	bool toAcc = false;
	u8 source = 0;
	u8 fs = 0, ft = 0, fd = 0, mask = 0;
};

constexpr u8 SourceI = 5, SourceQ = 6;

static bool DecodeUpper(u32 code, UpperOp& o)
{
	o = {};
	o.fs = code >> 11 & 31;
	o.ft = code >> 16 & 31;
	o.fd = code >> 6 & 31;
	o.mask = code >> 21 & 15;
	const u32 op = code & 0x3f;
	const auto fmac = [&](Arith a, u32 source, bool acc) {
		o.kind = UpperKind::Fmac;
		o.arith = a;
		o.source = static_cast<u8>(source);
		o.toAcc = acc;
		return true;
	};
	const auto misc = [&](Misc m, u32 source = 0) {
		o.kind = UpperKind::Misc;
		o.misc = m;
		o.source = static_cast<u8>(source);
		if (m != Misc::Max && m != Misc::Mini)
			o.fd = o.ft;
		return true;
	};
	static constexpr Arith lanes[4] = {Arith::Add, Arith::Sub, Arith::Madd, Arith::Msub};
	if (op < 0x3c)
	{
		if (op < 0x10)
			return fmac(lanes[op >> 2], 1 + (op & 3), false);
		if (op < 0x18)
			return misc(op < 0x14 ? Misc::Max : Misc::Mini, 1 + (op & 3));
		if (op < 0x1c)
			return fmac(Arith::Mul, 1 + (op & 3), false);
		switch (op)
		{
			case 0x1c: return fmac(Arith::Mul, SourceQ, false);
			case 0x1d: return misc(Misc::Max, SourceI);
			case 0x1e: return fmac(Arith::Mul, SourceI, false);
			case 0x1f: return misc(Misc::Mini, SourceI);
			case 0x20: return fmac(Arith::Add, SourceQ, false);
			case 0x21: return fmac(Arith::Madd, SourceQ, false);
			case 0x22: return fmac(Arith::Add, SourceI, false);
			case 0x23: return fmac(Arith::Madd, SourceI, false);
			case 0x24: return fmac(Arith::Sub, SourceQ, false);
			case 0x25: return fmac(Arith::Msub, SourceQ, false);
			case 0x26: return fmac(Arith::Sub, SourceI, false);
			case 0x27: return fmac(Arith::Msub, SourceI, false);
			case 0x28: return fmac(Arith::Add, 0, false);
			case 0x29: return fmac(Arith::Madd, 0, false);
			case 0x2a: return fmac(Arith::Mul, 0, false);
			case 0x2b: return misc(Misc::Max);
			case 0x2c: return fmac(Arith::Sub, 0, false);
			case 0x2d: return fmac(Arith::Msub, 0, false);
			case 0x2e: o.kind = UpperKind::Cross; o.arith = Arith::Msub; return true;
			case 0x2f: return misc(Misc::Mini);
			default: return false;
		}
	}
	const u32 ext = (code >> 4 & 0x7c) | (code & 3);
	if (ext < 0x10)
		return fmac(lanes[ext >> 2], 1 + (ext & 3), true);
	if (ext >= 0x18 && ext < 0x1c)
		return fmac(Arith::Mul, 1 + (ext & 3), true);
	switch (ext)
	{
		case 0x10: return misc(Misc::Itof0);
		case 0x11: return misc(Misc::Itof4);
		case 0x12: return misc(Misc::Itof12);
		case 0x13: return misc(Misc::Itof15);
		case 0x14: return misc(Misc::Ftoi0);
		case 0x15: return misc(Misc::Ftoi4);
		case 0x16: return misc(Misc::Ftoi12);
		case 0x17: return misc(Misc::Ftoi15);
		case 0x1c: return fmac(Arith::Mul, SourceQ, true);
		case 0x1d: return misc(Misc::Abs);
		case 0x1e: return fmac(Arith::Mul, SourceI, true);
		case 0x1f: o.kind = UpperKind::Clip; return true;
		case 0x20: return fmac(Arith::Add, SourceQ, true);
		case 0x21: return fmac(Arith::Madd, SourceQ, true);
		case 0x22: return fmac(Arith::Add, SourceI, true);
		case 0x23: return fmac(Arith::Madd, SourceI, true);
		case 0x24: return fmac(Arith::Sub, SourceQ, true);
		case 0x25: return fmac(Arith::Msub, SourceQ, true);
		case 0x26: return fmac(Arith::Sub, SourceI, true);
		case 0x27: return fmac(Arith::Msub, SourceI, true);
		case 0x28: return fmac(Arith::Add, 0, true);
		case 0x29: return fmac(Arith::Madd, 0, true);
		case 0x2a: return fmac(Arith::Mul, 0, true);
		case 0x2c: return fmac(Arith::Sub, 0, true);
		case 0x2d: return fmac(Arith::Msub, 0, true);
		case 0x2e: o.kind = UpperKind::Cross; o.arith = Arith::Mul; o.toAcc = true; return true;
		case 0x2f: return true;
		default: return false;
	}
}

enum class Lo : u8
{
	Nop, LQ, LQI, LQD, SQ, SQI, SQD, ILW, ILWR, ISW, ISWR, IADDIU, ISUBIU, IADDI, IADD, ISUB, IAND, IOR, MOVE, MR32, MFIR,
	MTIR, MFP, RINIT, RGET, RNEXT, RXOR, XTOP, XITOP, FMAND, FMEQ, FMOR, FSAND, FSEQ, FSOR, FCAND, FCEQ, FCOR, FCGET, FCSET,
	DIV, SQRT, RSQRT, EFU, WAIT, XGKICK, B, BAL, JR, JALR, IBEQ, IBNE, IBLTZ, IBGTZ, IBLEZ, IBGEZ
};
constexpr bool IsBranch(Lo k) { return k >= Lo::B; }
constexpr bool IsConditional(Lo k) { return k >= Lo::IBEQ; }

static bool DecodeLower(u32 code, Lo& k)
{
	const u32 ft = code >> 16 & 31, fs = code >> 11 & 31;
	const auto is = [&](Lo v) { k = v; return true; };
	switch (code >> 25)
	{
		case 0x00: return is(Lo::LQ);
		case 0x01: return is(Lo::SQ);
		case 0x04: return is(Lo::ILW);
		case 0x05: return is(Lo::ISW);
		case 0x08: return is(Lo::IADDIU);
		case 0x09: return is(Lo::ISUBIU);
		case 0x10: return is(Lo::FCEQ);
		case 0x11: return is(Lo::FCSET);
		case 0x12: return is(Lo::FCAND);
		case 0x13: return is(Lo::FCOR);
		case 0x14: return is(Lo::FSEQ);
		case 0x16: return is(Lo::FSAND);
		case 0x17: return is(Lo::FSOR);
		case 0x18: return is(Lo::FMEQ);
		case 0x1a: return is(Lo::FMAND);
		case 0x1b: return is(Lo::FMOR);
		case 0x1c: return is(Lo::FCGET);
		case 0x20: return is(Lo::B);
		case 0x21: return is(Lo::BAL);
		case 0x24: return is(Lo::JR);
		case 0x25: return is(Lo::JALR);
		case 0x28: return is(Lo::IBEQ);
		case 0x29: return is(Lo::IBNE);
		case 0x2c: return is(Lo::IBLTZ);
		case 0x2d: return is(Lo::IBGTZ);
		case 0x2e: return is(Lo::IBLEZ);
		case 0x2f: return is(Lo::IBGEZ);
		case 0x40: break;
		default: return false;
	}
	switch (code & 0x3f)
	{
		case 0x30: return is(Lo::IADD);
		case 0x31: return is(Lo::ISUB);
		case 0x32: return is(Lo::IADDI);
		case 0x34: return is(Lo::IAND);
		case 0x35: return is(Lo::IOR);
		default: break;
	}
	if ((code & 0x3c) != 0x3c)
		return false;
	switch ((code >> 4 & 0x7c) | (code & 3))
	{
		case 0x30: return is(Lo::MOVE);
		case 0x31: return is(Lo::MR32);
		case 0x34: return (fs == 16) ? false : is(Lo::LQI);
		case 0x35: return (ft == 16) ? false : is(Lo::SQI);
		case 0x36: return is(Lo::LQD);
		case 0x37: return (ft == 16) ? false : is(Lo::SQD);
		case 0x38: return is(Lo::DIV);
		case 0x39: return is(Lo::SQRT);
		case 0x3a: return is(Lo::RSQRT);
		case 0x3b: return is(Lo::WAIT);
		case 0x3c: return is(Lo::MTIR);
		case 0x3d: return is(Lo::MFIR);
		case 0x3e: return is(Lo::ILWR);
		case 0x3f: return is(Lo::ISWR);
		case 0x40: return is(Lo::RNEXT);
		case 0x41: return is(Lo::RGET);
		case 0x42: return is(Lo::RINIT);
		case 0x43: return is(Lo::RXOR);
		case 0x64: return is(Lo::MFP);
		case 0x68: return is(Lo::XTOP);
		case 0x69: return is(Lo::XITOP);
		case 0x6c: return is(Lo::XGKICK);
		case 0x70: case 0x71: case 0x72: case 0x73: case 0x74: case 0x75: case 0x76:
		case 0x78: case 0x79: case 0x7a: case 0x7c: case 0x7d: case 0x7e: return is(Lo::EFU);
		case 0x7b: return is(Lo::WAIT);
		default: return false;
	}
}

static u8 WrittenVi(Lo k, u32 code)
{
	switch (k)
	{
		case Lo::LQI: case Lo::LQD: return code >> 11 & 15;
		case Lo::SQI: case Lo::SQD: case Lo::IADDIU: case Lo::ISUBIU: case Lo::IADDI: case Lo::ILW: case Lo::ILWR: case Lo::MTIR:
			return code >> 16 & 15;
		case Lo::IADD: case Lo::ISUB: case Lo::IAND: case Lo::IOR: return code >> 6 & 15;
		default: return 0;
	}
}

struct PairPlan
{
	u32 upper, lower;
	UpperOp up;
	Lo lo;
	bool immediate;
	_VURegsNum ur, lr;
	void (*upperLeaf)();
	void (*lowerLeaf)();
	s32 issue;
	bool dropLower, lowerFirst, exchange;
	bool retireQ, retireP;
	u8 wrote;
};

static bool DecodePair(u32 lower, u32 upper, PairPlan& p)
{
	p = {};
	p.upper = upper;
	p.lower = lower;
	p.immediate = upper >> 31;
	if (!NWVU1RegisterMetadata::KnownUpper(upper) || !DecodeUpper(upper, p.up))
		return false;
	p.lo = Lo::Nop;
	if (!p.immediate && (!NWVU1RegisterMetadata::KnownLower(lower) || !DecodeLower(lower, p.lo)))
		return false;
	const auto dispatch = NWVU1DispatchTables::Resolve(p.immediate ? 0x8000033Cu : lower, upper);
	p.upperLeaf = dispatch.upper;
	p.lowerLeaf = dispatch.lower;
	const u32 code = VU1.code;
	VU1.code = upper;
	dispatch.upperRegisters(&p.ur);
	if (!p.immediate)
	{
		VU1.code = lower;
		dispatch.lowerRegisters(&p.lr);
	}
	VU1.code = code;
	p.wrote = WrittenVi(p.lo, lower);
	const u32 w = p.ur.VFwrite;
	p.dropLower = !p.immediate && ((w && p.lr.VFwrite == w) || (p.ur.VIwrite & p.lr.VIwrite & (1u << REG_CLIP_FLAG)));
	if (p.dropLower)
		p.wrote = 0;
	else if (w && (p.lr.VFread0 == w || p.lr.VFread1 == w))
	{
		const u32 lw = p.lr.VFwrite;
		p.exchange = lw && (p.ur.VFread0 == lw || p.ur.VFread1 == lw);
		p.lowerFirst = !p.exchange;
	}
	return true;
}

struct Pipes
{
	struct Fmac { s32 issue; u8 upReg, upMask, loReg, loMask; };
	struct Load { s32 issue; u8 reg; };
	Fmac fmac[MaxPairs + 8];
	Load load[MaxPairs + 8];
	u32 fmacs = 0, loads = 0;
	s32 q = 0, p = 0;
	s32 now = 0;

	explicit Pipes(const Key& k)
	{
		for (s32 age = 2; age >= 0; --age)
		{
			const u32 w = static_cast<u32>(k.fmac >> (18 * age)) & 0x3ffffu;
			if (w || (k.fmac >> (54 + age) & 1))
				fmac[fmacs++] = {-age, u8(w >> 4 & 31), u8(w & 15), u8(w >> 13 & 31), u8(w >> 9 & 15)};
			if (const u32 reg = k.rest >> (6 + 4 * age) & 15)
				load[loads++] = {-age, u8(reg)};
		}
		q = k.rest >> 18 & 15;
		p = k.rest >> 22 & 63;
	}

	void WaitVF(u32 reg, u32 mask)
	{
		if (!reg)
			return;
		for (u32 i = 0; i < fmacs; ++i)
		{
			const Fmac& f = fmac[i];
			if (now - f.issue < 4 && ((f.upReg == reg && (f.upMask & mask)) || (f.loReg == reg && (f.loMask & mask))))
				now = f.issue + 4;
		}
	}

	void Issue(PairPlan& pair)
	{
		++now;
		if (pair.ur.pipe == VUPIPE_FMAC)
		{
			WaitVF(pair.ur.VFread0, pair.ur.VFr0xyzw);
			WaitVF(pair.ur.VFread1, pair.ur.VFr1xyzw);
		}
		if (!pair.immediate)
		{
			if (pair.lr.pipe == VUPIPE_FMAC || pair.lr.pipe == VUPIPE_FDIV || pair.lr.pipe == VUPIPE_EFU)
			{
				WaitVF(pair.lr.VFread0, pair.lr.VFr0xyzw);
				WaitVF(pair.lr.VFread1, pair.lr.VFr1xyzw);
			}
			if (pair.lr.pipe == VUPIPE_FDIV && q)
				now = std::max(now, q);
			if (pair.lr.pipe == VUPIPE_EFU && p)
			{
				now = std::max(now, p - 1);
				pair.retireP = true;
				p = 0;
			}
			for (u32 i = 0; i < loads; ++i)
				if (now - load[i].issue < 4 && (pair.lr.VIread & ~1u & (1u << load[i].reg)))
					now = load[i].issue + 4;
		}
		pair.issue = now;
		if (q && now >= q)
		{
			pair.retireQ = true;
			q = 0;
		}
		if (p && now >= p)
		{
			pair.retireP = true;
			p = 0;
		}
		const bool up = pair.ur.pipe == VUPIPE_FMAC, lo = pair.lr.pipe == VUPIPE_FMAC;
		if (up || lo)
			fmac[fmacs++] = {now, u8(up ? pair.ur.VFwrite : 0), u8(up && pair.ur.VFwrite ? pair.ur.VFwxyzw : 0),
				u8(lo ? pair.lr.VFwrite : 0), u8(lo && pair.lr.VFwrite ? pair.lr.VFwxyzw : 0)};
		if (pair.lr.pipe == VUPIPE_FDIV && (pair.lr.VIwrite & (1u << REG_Q)))
			q = now + pair.lr.cycles;
		if (pair.lr.pipe == VUPIPE_EFU && (pair.lr.VIwrite & (1u << REG_P)))
			p = now + pair.lr.cycles;
		if (pair.lr.pipe == VUPIPE_IALU && pair.lr.cycles && (pair.lr.VIwrite & 0xFFFEu))
			load[loads++] = {now, u8(std::countr_zero(pair.lr.VIwrite))};
	}

	void Leave(Key& k) const
	{
		for (u32 i = 0; i < fmacs; ++i)
		{
			const s32 age = now - fmac[i].issue;
			if (age > 3)
				continue;
			k.fmac |= u64(1) << (54 + age);
			if (age < 3)
				k.fmac |= u64(fmac[i].upReg << 4 | fmac[i].upMask | fmac[i].loReg << 13 | fmac[i].loMask << 9) << (18 * age);
		}
		for (u32 i = 0; i < loads; ++i)
			if (const s32 age = now - load[i].issue; age < 3)
				k.rest |= u64(load[i].reg) << (6 + 4 * age);
		if (q)
			k.rest |= u64(q - now) << 18;
		if (p)
			k.rest |= u64(p - now) << 22;
	}
};

struct Instances
{
	struct Item { s32 issue; s32 pair; s32 slot; s32 lastRead; s32 leaves; u8 reg; };
	Item item[MaxPairs + 8];
	u32 count = 0;
	u32 temps = 0;

	void Entry(s32 issue, s32 slot, u8 reg = 0) { item[count++] = {issue, -1, slot, -1, -1, reg}; }
	u32 Produce(s32 issue, s32 pair, u8 reg = 0)
	{
		item[count] = {issue, pair, -1, -1, -1, reg};
		return count++;
	}
	u32 SeenAt(s32 limit) const
	{
		u32 i = count;
		while (i > 1 && item[i - 1].issue > limit)
			--i;
		return i - 1;
	}
	void Place()
	{
		for (u32 i = 0; i < count; ++i)
		{
			Item& n = item[i];
			if (n.pair < 0 || (n.lastRead < 0 && n.leaves < 0))
				continue;
			bool direct = n.leaves >= 0;
			for (u32 j = 0; direct && j < count && item[j].pair < 0; ++j)
				if (item[j].slot == n.leaves && (item[j].leaves >= 0 || item[j].lastRead >= n.pair))
					direct = false;
			n.slot = direct ? n.leaves : s32(4 + temps++);
		}
	}
};
