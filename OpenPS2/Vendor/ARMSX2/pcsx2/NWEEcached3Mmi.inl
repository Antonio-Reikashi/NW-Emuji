// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

	enum class MmiOp
	{
		Pcgtw, Pmaxw, Pceqw, Pminw, Ppacw, Pextuw, Pexew, Prot3w, Pexcw, Pextlh, Ppach, Pextlb, Ppacb,
		Paddub, Plzcw, Psllw, Psrlw, Psraw, Psllh, Psrlh, Psrah, Mfsa, Mtsa,
		Paddh, Pcgth, Pmaxh, Pminh, Pextub, Qfsrv
	};

	template <MmiOp op>
	static void Mmi(const Record* r, Context* c)
	{
		if constexpr (op == MmiOp::Mtsa)
		{
			cpuRegs.sa = static_cast<u32>(Gpr(r->gs).UD[0]) & 0xF;
			NW_EE3_NEXT();
		}
		if constexpr (op == MmiOp::Mfsa)
		{
			Gpr(r->gd).UD[0] = static_cast<u64>(cpuRegs.sa);
			NW_EE3_NEXT();
		}
		if constexpr (op == MmiOp::Plzcw)
		{
			const GPR_reg a = cpuRegs.GPR.r[r->rs];
			const u32 lo = Common::CountLeadingSignBits(a.SL[0]) - 1;
			const u32 hi = Common::CountLeadingSignBits(a.SL[1]) - 1;
			Gpr(r->gd).UD[0] = static_cast<u64>(lo) | (static_cast<u64>(hi) << 32);
			NW_EE3_NEXT();
		}
		const GPR_reg a = cpuRegs.GPR.r[r->rs], b = cpuRegs.GPR.r[r->rt];
		GPR_reg v;
		switch (op)
		{
			case MmiOp::Pcgtw: for (u32 i = 0; i < 4; ++i) v.UL[i] = a.SL[i] > b.SL[i] ? 0xFFFFFFFFu : 0u; break;
			case MmiOp::Pmaxw: for (u32 i = 0; i < 4; ++i) v.UL[i] = a.SL[i] > b.SL[i] ? a.UL[i] : b.UL[i]; break;
			case MmiOp::Pceqw: for (u32 i = 0; i < 4; ++i) v.UL[i] = a.UL[i] == b.UL[i] ? 0xFFFFFFFFu : 0u; break;
			case MmiOp::Pminw: for (u32 i = 0; i < 4; ++i) v.UL[i] = a.SL[i] < b.SL[i] ? a.UL[i] : b.UL[i]; break;
			case MmiOp::Ppacw: v.UL[0] = b.UL[0]; v.UL[1] = b.UL[2]; v.UL[2] = a.UL[0]; v.UL[3] = a.UL[2]; break;
			case MmiOp::Pextuw: v.UL[0] = b.UL[2]; v.UL[1] = a.UL[2]; v.UL[2] = b.UL[3]; v.UL[3] = a.UL[3]; break;
			case MmiOp::Pexew: v.UL[0] = b.UL[2]; v.UL[1] = b.UL[1]; v.UL[2] = b.UL[0]; v.UL[3] = b.UL[3]; break;
			case MmiOp::Prot3w: v.UL[0] = b.UL[1]; v.UL[1] = b.UL[2]; v.UL[2] = b.UL[0]; v.UL[3] = b.UL[3]; break;
			case MmiOp::Pexcw: v.UL[0] = b.UL[0]; v.UL[1] = b.UL[2]; v.UL[2] = b.UL[1]; v.UL[3] = b.UL[3]; break;
			case MmiOp::Pextlh: for (u32 i = 0; i < 4; ++i) { v.US[2 * i] = b.US[i]; v.US[2 * i + 1] = a.US[i]; } break;
			case MmiOp::Ppach: for (u32 i = 0; i < 4; ++i) { v.US[i] = b.US[2 * i]; v.US[i + 4] = a.US[2 * i]; } break;
			case MmiOp::Pextlb: for (u32 i = 0; i < 8; ++i) { v.UC[2 * i] = b.UC[i]; v.UC[2 * i + 1] = a.UC[i]; } break;
			case MmiOp::Ppacb: for (u32 i = 0; i < 8; ++i) { v.UC[i] = b.UC[2 * i]; v.UC[i + 8] = a.UC[2 * i]; } break;
			case MmiOp::Paddub: for (u32 i = 0; i < 16; ++i) { const u32 sum = u32(a.UC[i]) + b.UC[i]; v.UC[i] = static_cast<u8>(sum > 0xFF ? 0xFF : sum); } break;
			case MmiOp::Psllw: for (u32 i = 0; i < 4; ++i) v.UL[i] = b.UL[i] << r->sa; break;
			case MmiOp::Psrlw: for (u32 i = 0; i < 4; ++i) v.UL[i] = b.UL[i] >> r->sa; break;
			case MmiOp::Psraw: for (u32 i = 0; i < 4; ++i) v.UL[i] = static_cast<u32>(b.SL[i] >> r->sa); break;
			case MmiOp::Psllh: for (u32 i = 0; i < 8; ++i) v.US[i] = static_cast<u16>(b.US[i] << (r->sa & 0xf)); break;
			case MmiOp::Psrlh: for (u32 i = 0; i < 8; ++i) v.US[i] = static_cast<u16>(b.US[i] >> (r->sa & 0xf)); break;
			case MmiOp::Psrah: for (u32 i = 0; i < 8; ++i) v.US[i] = static_cast<u16>(b.SS[i] >> (r->sa & 0xf)); break;
			case MmiOp::Paddh: for (u32 i = 0; i < 8; ++i) v.US[i] = static_cast<u16>(a.US[i] + b.US[i]); break;
			case MmiOp::Pcgth: for (u32 i = 0; i < 8; ++i) v.US[i] = a.SS[i] > b.SS[i] ? 0xFFFFu : 0u; break;
			case MmiOp::Pmaxh: for (u32 i = 0; i < 8; ++i) v.US[i] = a.SS[i] > b.SS[i] ? a.US[i] : b.US[i]; break;
			case MmiOp::Pminh: for (u32 i = 0; i < 8; ++i) v.US[i] = a.SS[i] < b.SS[i] ? a.US[i] : b.US[i]; break;
			case MmiOp::Pextub: for (u32 i = 0; i < 8; ++i) { v.UC[2 * i] = b.UC[i + 8]; v.UC[2 * i + 1] = a.UC[i + 8]; } break;
			case MmiOp::Qfsrv:
			{
				unsigned __int128 high, low;
				std::memcpy(&high, &a, 16);
				std::memcpy(&low, &b, 16);
				const u32 bits = (cpuRegs.sa & 15u) * 8;
				if (bits)
					low = low >> bits | high << (128 - bits);
				std::memcpy(&v, &low, 16);
				break;
			}
			default: break;
		}
		cpuRegs.GPR.r[r->dst] = v;
		NW_EE3_NEXT();
	}

	static Handler ResolveMmi(Record& r, u32 code)
	{
		const u32 major = code >> 26, funct = code & 63, sa = (code >> 6) & 31;
		const u32 rd = (code >> 11) & 31;
		if (major == 0 && funct == 0x29)
			return Mmi<MmiOp::Mtsa>;
		if (major == 0 && funct == 0x28)
		{
			r.dst = static_cast<u8>(rd);
			return rd ? Mmi<MmiOp::Mfsa> : Nop;
		}
		if (major != 0x1c)
			return nullptr;
		Handler h = nullptr;
		switch (funct)
		{
			case 0x04: h = Mmi<MmiOp::Plzcw>; break;
			case 0x34: h = Mmi<MmiOp::Psllh>; break;
			case 0x36: h = Mmi<MmiOp::Psrlh>; break;
			case 0x37: h = Mmi<MmiOp::Psrah>; break;
			case 0x3c: h = Mmi<MmiOp::Psllw>; break;
			case 0x3e: h = Mmi<MmiOp::Psrlw>; break;
			case 0x3f: h = Mmi<MmiOp::Psraw>; break;
			case 0x08: switch (sa) {
				case 2: h = Mmi<MmiOp::Pcgtw>; break;
				case 3: h = Mmi<MmiOp::Pmaxw>; break;
				case 4: h = Mmi<MmiOp::Paddh>; break;
				case 6: h = Mmi<MmiOp::Pcgth>; break;
				case 7: h = Mmi<MmiOp::Pmaxh>; break;
				case 19: h = Mmi<MmiOp::Ppacw>; break;
				case 22: h = Mmi<MmiOp::Pextlh>; break;
				case 23: h = Mmi<MmiOp::Ppach>; break;
				case 26: h = Mmi<MmiOp::Pextlb>; break;
				case 27: h = Mmi<MmiOp::Ppacb>; break;
			} break;
			case 0x28: switch (sa) {
				case 2: h = Mmi<MmiOp::Pceqw>; break;
				case 3: h = Mmi<MmiOp::Pminw>; break;
				case 7: h = Mmi<MmiOp::Pminh>; break;
				case 18: h = Mmi<MmiOp::Pextuw>; break;
				case 24: h = Mmi<MmiOp::Paddub>; break;
				case 26: h = Mmi<MmiOp::Pextub>; break;
				case 27: h = Mmi<MmiOp::Qfsrv>; break;
			} break;
			case 0x09: switch (sa) {
				case 30: h = Mmi<MmiOp::Pexew>; break;
				case 31: h = Mmi<MmiOp::Prot3w>; break;
			} break;
			case 0x29: switch (sa) {
				case 30: h = Mmi<MmiOp::Pexcw>; break;
			} break;
		}
		if (!h)
			return nullptr;
		r.dst = static_cast<u8>(rd);
		return rd ? h : Nop;
	}

#if defined(NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST) && NW_NOJIT_EE_CACHED3_LOOPSKIP_NEST
	static bool MmiPure(u32 code)
	{
		Record scratch{};
		const Handler h = ResolveMmi(scratch, code);
		return h && h != Mmi<MmiOp::Mtsa> && h != Mmi<MmiOp::Qfsrv>;
	}
#endif
