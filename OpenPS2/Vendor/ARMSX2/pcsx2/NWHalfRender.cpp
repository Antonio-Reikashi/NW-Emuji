// SPDX-License-Identifier: GPL-3.0-or-later
#include "PrecompiledHeader.h"

#include "NWHalfRender.h"

#if defined(NW_HALF_RENDER) && NW_HALF_RENDER
#include "Common.h"
#include "GS.h"
#include "Host.h"
#include "MTVU.h"
#include "VUmicro.h"
#include "VUops.h"
#include "common/Console.h"
#include "NWDiagLog.h"
#include "common/Timer.h"

#include <algorithm>
#include <cmath>
#include <array>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace NWHalfRender
{
	std::atomic<u32> g_active{0};
	bool g_shadowRun = false;
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
	bool g_gsDrawChecks = false;
	bool g_dropDraw = false;
#endif

	namespace
	{
		constexpr int kStatus = 16, kMac = 17, kClip = 18, kAcc = 19, kI = 23, kQ = 24, kP = 25, kR = 26, kVF = 32;
		constexpr int kBits = kVF + 31 * 4;

		struct Bits
		{
			u64 w[3] = {};
			void Set(int b) { w[b >> 6] |= u64(1) << (b & 63); }
			void Clear(int b) { w[b >> 6] &= ~(u64(1) << (b & 63)); }
			bool Test(int b) const { return (w[b >> 6] >> (b & 63)) & 1; }
			bool Any() const { return (w[0] | w[1] | w[2]) != 0; }
			Bits operator&(const Bits& o) const { Bits r; for (int i = 0; i < 3; i++) r.w[i] = w[i] & o.w[i]; return r; }
			Bits operator|(const Bits& o) const { Bits r; for (int i = 0; i < 3; i++) r.w[i] = w[i] | o.w[i]; return r; }
			Bits AndNot(const Bits& o) const { Bits r; for (int i = 0; i < 3; i++) r.w[i] = w[i] & ~o.w[i]; return r; }
			bool operator==(const Bits& o) const { return w[0] == o.w[0] && w[1] == o.w[1] && w[2] == o.w[2]; }
			int Count() const { return __builtin_popcountll(w[0]) + __builtin_popcountll(w[1]) + __builtin_popcountll(w[2]); }
			static Bits All()
			{
				Bits r;
				for (int b = 1; b < kBits; b++)
					if (b < 27 || b >= kVF)
						r.Set(b);
				return r;
			}
		};

		static int VFBit(int reg, int comp) { return kVF + (reg - 1) * 4 + comp; }

		static void AddVF(Bits& b, u8 reg, u8 xyzw)
		{
			if (reg == 0 || reg > 31)
				return;
			for (int c = 0; c < 4; c++)
				if (xyzw & (8 >> c))
					b.Set(VFBit(reg, c));
		}

		static void AddVI(Bits& b, u32 mask, u8 acc_xyzw)
		{
			for (int k = 1; k < 16; k++)
				if (mask & (1u << k))
					b.Set(k);
			if (mask & (1u << REG_STATUS_FLAG)) b.Set(kStatus);
			if (mask & (1u << REG_MAC_FLAG)) b.Set(kMac);
			if (mask & (1u << REG_CLIP_FLAG)) b.Set(kClip);
			if (mask & (1u << REG_ACC_FLAG))
				for (int c = 0; c < 4; c++)
					if ((acc_xyzw ? acc_xyzw : 15) & (8 >> c))
						b.Set(kAcc + c);
			if (mask & (1u << REG_I)) b.Set(kI);
			if (mask & (1u << REG_Q)) b.Set(kQ);
			if (mask & (1u << REG_P)) b.Set(kP);
			if (mask & (1u << REG_R)) b.Set(kR);
		}

		enum BranchKind : u8 { BrNone, BrCond, BrUncond, BrLink, BrJump, BrJumpLink };

		struct PairInfo
		{
			Bits use, def;
			u16 target = 0;
			BranchKind branch = BrNone;
			bool ebit = false;
			bool dt = false;
		};

		static PairInfo DecodePair(u32 pc)
		{
			PairInfo p;
			const u32 lower = *reinterpret_cast<const u32*>(VU1.Micro + pc * 8);
			const u32 upper = *reinterpret_cast<const u32*>(VU1.Micro + pc * 8 + 4);
			p.ebit = (upper >> 30) & 1;
			p.dt = (upper >> 27) & 3;
			const u32 saved = VU1.code;
			_VURegsNum u{}, l{};
			VU1.code = upper;
			VU1regs_UPPER_OPCODE[upper & 0x3f](&u);
			AddVF(p.use, u.VFread0, u.VFr0xyzw);
			AddVF(p.use, u.VFread1, u.VFr1xyzw);
			AddVI(p.use, u.VIread, u.VFwxyzw);
			AddVF(p.def, u.VFwrite, u.VFwxyzw);
			AddVI(p.def, u.VIwrite, u.VFwxyzw);
			if (u.VIwrite & (1u << REG_CLIP_FLAG))
				p.use.Clear(kClip);
			const u32 op = upper & 0x3f;
			bool sets_flags;
			if (op < 0x3c)
				sets_flags = op < 0x30 && !(op >= 0x10 && op <= 0x17) && op != 0x1d && op != 0x1f && op != 0x2b && op != 0x2f;
			else
				sets_flags = (u.VIwrite & (1u << REG_ACC_FLAG)) != 0;
			if (sets_flags)
			{
				p.def.Set(kMac);
				p.def.Set(kStatus);
			}
			if (upper & 0x80000000u)
			{
				p.def.Set(kI);
			}
			else
			{
				VU1.code = lower;
				VU1regs_LOWER_OPCODE[lower >> 25](&l);
				AddVF(p.use, l.VFread0, l.VFr0xyzw);
				AddVF(p.use, l.VFread1, l.VFr1xyzw);
				AddVI(p.use, l.VIread, l.VFwxyzw);
				AddVF(p.def, l.VFwrite, l.VFwxyzw);
				AddVI(p.def, l.VIwrite, l.VFwxyzw);
				const u32 lop = lower >> 25;
				const s32 imm = (lower & 0x400) ? s32(lower & 0x7ff) - 0x800 : s32(lower & 0x7ff);
				const u16 target = static_cast<u16>((pc + 1 + imm) & 0x7ff);
				switch (lop)
				{
					case 0x20: p.branch = BrUncond; p.target = target; break;
					case 0x21: p.branch = BrLink; p.target = target; break;
					case 0x24: p.branch = BrJump; break;
					case 0x25: p.branch = BrJumpLink; break;
					case 0x28: case 0x29: case 0x2c: case 0x2d: case 0x2e: case 0x2f:
						p.branch = BrCond; p.target = target; break;
					default: break;
				}
			}
			VU1.code = saved;
			return p;
		}

		struct Static
		{
			Bits liveIn;
			std::vector<u16> reach;
			u64 hash = 0;
			bool unknownJump = false;
			bool dt = false;
		};

		static u64 HashCode(const std::vector<u16>& reach)
		{
			u64 h = 1469598103934665603ull;
			for (u16 pc : reach)
			{
				const u64 v = *reinterpret_cast<const u64*>(VU1.Micro + pc * 8) ^ (u64(pc) << 52);
				h = (h ^ v) * 1099511628211ull;
				h ^= h >> 29;
			}
			return h;
		}

		constexpr u16 kNoTarget = 0xffff;

		static u16 ResolveDispatch(u16 entry, u32 top, u32 itop)
		{
			u16 vi[16];
			u16 known = 0xffff;
			for (int k = 0; k < 16; k++)
				vi[k] = VU1.VI[k].US[0];
			vi[0] = 0;
			int last_reg = -1;
			u16 last_old = 0;
			u16 pc = entry;
			auto get = [&](int r, bool branch, bool& ok) -> u16 {
				if (!(known & (1u << r)))
					ok = false;
				if (branch && r == last_reg)
					return last_old;
				return vi[r];
			};
			auto set = [&](int r, u16 v, bool ok, int& wr, u16& old) {
				if (r == 0)
					return;
				wr = r;
				old = vi[r];
				vi[r] = v;
				if (ok)
					known |= (1u << r);
				else
					known &= ~(1u << r);
			};
			auto step = [&](u16 at, int& wr, u16& old) -> bool {
				wr = -1;
				const u32 lower = *reinterpret_cast<const u32*>(VU1.Micro + at * 8);
				const u32 upper = *reinterpret_cast<const u32*>(VU1.Micro + at * 8 + 4);
				if (upper & 0x80000000u)
					return true;
				const u32 op = lower >> 25, it = (lower >> 16) & 15, is = (lower >> 11) & 15, id = (lower >> 6) & 15;
				const s32 imm11 = (lower & 0x400) ? s32(lower & 0x7ff) - 0x800 : s32(lower & 0x7ff);
				const u16 imm15 = static_cast<u16>(((lower >> 10) & 0x7800) | (lower & 0x7ff));
				bool ok = true;
				switch (op)
				{
					case 0x04:
					{
						const u16 base = get(is, false, ok);
						const u32 field = (lower >> 24) & 1 ? 0 : (lower >> 23) & 1 ? 1 : (lower >> 22) & 1 ? 2 : 3;
						const u32 addr = ((base + imm11) * 16 + field * 4) & 0x3fff;
						set(it, *reinterpret_cast<const u16*>(VU1.Mem + addr), ok, wr, old);
						return true;
					}
					case 0x08: set(it, static_cast<u16>(get(is, false, ok) + imm15), ok, wr, old); return true;
					case 0x09: set(it, static_cast<u16>(get(is, false, ok) - imm15), ok, wr, old); return true;
					case 0x40:
						switch (lower & 0x3f)
						{
							case 0x30: { const u16 a = get(is, false, ok), b = get(it, false, ok); set(id, static_cast<u16>(a + b), ok, wr, old); return true; }
							case 0x31: { const u16 a = get(is, false, ok), b = get(it, false, ok); set(id, static_cast<u16>(a - b), ok, wr, old); return true; }
							case 0x32:
							{
								const s32 imm5 = ((lower >> 6) & 0x10) ? s32((lower >> 6) & 0x1f) - 0x20 : s32((lower >> 6) & 0x1f);
								set(it, static_cast<u16>(get(is, false, ok) + imm5), ok, wr, old);
								return true;
							}
							case 0x34: { const u16 a = get(is, false, ok), b = get(it, false, ok); set(id, a & b, ok, wr, old); return true; }
							case 0x35: { const u16 a = get(is, false, ok), b = get(it, false, ok); set(id, a | b, ok, wr, old); return true; }
							case 0x3c: if (((lower >> 6) & 0x1f) == 0x1a) { set(it, static_cast<u16>(top & 0x3ff), true, wr, old); return true; } break;
							case 0x3d: if (((lower >> 6) & 0x1f) == 0x1a) { set(it, static_cast<u16>(itop & 0x3ff), true, wr, old); return true; } break;
							case 0x3e:
								if (((lower >> 6) & 0x1f) == 0x0f)
								{
									const u16 base = get(is, false, ok);
									const u32 field = (lower >> 24) & 1 ? 0 : (lower >> 23) & 1 ? 1 : (lower >> 22) & 1 ? 2 : 3;
									set(it, *reinterpret_cast<const u16*>(VU1.Mem + ((base * 16 + field * 4) & 0x3fff)), ok, wr, old);
									return true;
								}
								break;
							default: break;
						}
						break;
					default: break;
				}
				const PairInfo info = DecodePair(at);
				for (int k = 1; k < 16; k++)
					if (info.def.Test(k))
						set(k, vi[k], false, wr, old);
				return true;
			};
			for (int n = 0; n < 64; n++)
			{
				const u32 lower = *reinterpret_cast<const u32*>(VU1.Micro + pc * 8);
				const u32 upper = *reinterpret_cast<const u32*>(VU1.Micro + pc * 8 + 4);
				const u32 op = lower >> 25;
				const bool is_branch = !(upper & 0x80000000u) && (op == 0x20 || op == 0x21 || op == 0x24 || op == 0x25 || (op >= 0x28 && op <= 0x2f));
				if (!is_branch)
				{
					if ((upper >> 30) & 1)
						return kNoTarget;
					int wr;
					u16 old;
					step(pc, wr, old);
					last_reg = wr;
					last_old = old;
					pc = (pc + 1) & 0x7ff;
					continue;
				}
				const u32 it = (lower >> 16) & 15, is = (lower >> 11) & 15;
				const s32 imm11 = (lower & 0x400) ? s32(lower & 0x7ff) - 0x800 : s32(lower & 0x7ff);
				bool ok = true;
				u16 target = static_cast<u16>((pc + 1 + imm11) & 0x7ff);
				bool taken = true;
				const s16 a = static_cast<s16>(get(is, true, ok));
				switch (op)
				{
					case 0x24: case 0x25: target = static_cast<u16>(static_cast<u16>(a) & 0x7ff); break;
					case 0x28: taken = a == static_cast<s16>(get(it, true, ok)); break;
					case 0x29: taken = a != static_cast<s16>(get(it, true, ok)); break;
					case 0x2c: taken = a < 0; break;
					case 0x2d: taken = a > 0; break;
					case 0x2e: taken = a <= 0; break;
					case 0x2f: taken = a >= 0; break;
					default: ok = true; break;
				}
				if (!ok && op != 0x20 && op != 0x21)
					return kNoTarget;
				int wr = -1;
				u16 old = 0;
				if (op == 0x21 || op == 0x25)
					set(it, static_cast<u16>((pc + 2) & 0x7ff), true, wr, old);
				int wr2;
				u16 old2;
				step((pc + 1) & 0x7ff, wr2, old2);
				if (op == 0x24 || op == 0x25)
					return target;
				last_reg = wr2;
				last_old = old2;
				pc = taken ? target : static_cast<u16>((pc + 2) & 0x7ff);
			}
			return kNoTarget;
		}

		static Static Analyze(u16 entry, u16 dispatch)
		{
			Static s;
			static std::array<PairInfo, 2048> info;
			static std::array<u8, 2048> flags;
			static std::array<std::vector<u16>, 2048> succ;
			flags.fill(0);
			std::vector<u16> order;
			std::vector<u16> links;
			auto reach = [&](u16 pc) {
				if (!(flags[pc] & 1))
				{
					flags[pc] |= 1;
					order.push_back(pc);
				}
			};
			reach(entry);
			for (int round = 0; round < 32 && order.size() < 2048; round++)
			{
				bool grew = false;
				for (size_t i = 0; i < order.size(); i++)
				{
					const u16 pc = order[i];
					if (flags[pc] & 2)
						continue;
					info[pc] = DecodePair(pc);
					flags[pc] |= 2;
					if (info[pc].dt)
						s.dt = true;
					if (info[pc].ebit)
						flags[(pc + 1) & 0x7ff] |= 4;
					if (info[pc].branch == BrLink || info[pc].branch == BrJumpLink)
					{
						const u16 ret = (pc + 2) & 0x7ff;
						if (std::find(links.begin(), links.end(), ret) == links.end())
						{
							links.push_back(ret);
							grew = true;
						}
					}
				}
				s.unknownJump = false;
				const size_t known = order.size();
				for (size_t i = 0; i < known; i++)
				{
					const u16 pc = order[i];
					auto& out = succ[pc];
					out.clear();
					const u16 prev = (pc - 1) & 0x7ff;
					const bool delay = pc != entry && (flags[prev] & 3) == 3 && info[prev].branch != BrNone;
					if (flags[pc] & 4)
					{
					}
					else if (delay)
					{
						const PairInfo& b = info[prev];
						if (b.branch == BrJump || b.branch == BrJumpLink)
						{
							if (links.empty() && dispatch != kNoTarget)
								out.push_back(dispatch);
							else if (links.empty())
								s.unknownJump = true;
							out.insert(out.end(), links.begin(), links.end());
						}
						else
						{
							out.push_back(b.target);
						}
						if (b.branch == BrCond)
							out.push_back((pc + 1) & 0x7ff);
					}
					else
					{
						out.push_back((pc + 1) & 0x7ff);
					}
					for (u16 n : out)
						if (!(flags[n] & 1))
						{
							reach(n);
							grew = true;
						}
				}
				if (!grew)
					break;
			}
			static std::array<Bits, 2048> in;
			for (u16 pc : order)
				in[pc] = Bits();
			for (int round = 0; round < 64; round++)
			{
				bool changed = false;
				for (size_t i = order.size(); i-- > 0;)
				{
					const u16 pc = order[i];
					Bits outset;
					for (u16 n : succ[pc])
						outset = outset | in[n];
					const Bits v = info[pc].use | outset.AndNot(info[pc].def);
					if (!(v == in[pc]))
					{
						in[pc] = v;
						changed = true;
					}
				}
				if (!changed)
					break;
			}
			s.liveIn = s.unknownJump ? Bits::All() : in[entry];
			s.reach = order;
			std::sort(s.reach.begin(), s.reach.end());
			s.hash = HashCode(s.reach);
			return s;
		}

		struct Snap
		{
			u32 vf[32][4];
			u32 acc[4];
			u32 vi[16];
			u32 flags[3];
			u32 flagsInternal[15];
			u32 q[2], p[2], i, r;
			u32 tpc;
		};

		static void Capture(Snap& s, const VURegs& v = VU1)
		{
			std::memcpy(s.vf, v.VF, sizeof(s.vf));
			std::memcpy(s.acc, &v.ACC, sizeof(s.acc));
			for (int k = 0; k < 16; k++)
				s.vi[k] = v.VI[k].UL;
			s.flags[0] = v.VI[REG_STATUS_FLAG].UL;
			s.flags[1] = v.VI[REG_MAC_FLAG].UL;
			s.flags[2] = v.VI[REG_CLIP_FLAG].UL;
			s.flagsInternal[0] = v.macflag;
			s.flagsInternal[1] = v.statusflag;
			s.flagsInternal[2] = v.clipflag;
			std::memcpy(&s.flagsInternal[3], v.micro_macflags, 16);
			std::memcpy(&s.flagsInternal[7], v.micro_clipflags, 16);
			std::memcpy(&s.flagsInternal[11], v.micro_statusflags, 16);
			s.q[0] = v.VI[REG_Q].UL;
			s.q[1] = v.q.UL;
			s.p[0] = v.VI[REG_P].UL;
			s.p[1] = v.p.UL;
			s.i = v.VI[REG_I].UL;
			s.r = v.VI[REG_R].UL;
			s.tpc = v.VI[REG_TPC].UL;
		}

		static bool FlagsEqual(const Snap& a, const Snap& b)
		{
			return std::memcmp(a.flags, b.flags, sizeof(a.flags)) == 0 &&
				   std::memcmp(a.flagsInternal, b.flagsInternal, sizeof(a.flagsInternal)) == 0;
		}

		static Bits Diff(const Snap& a, const Snap& b)
		{
			Bits d;
			for (int k = 1; k < 16; k++)
				if (a.vi[k] != b.vi[k])
					d.Set(k);
			if (!FlagsEqual(a, b))
			{
				d.Set(kStatus);
				d.Set(kMac);
				d.Set(kClip);
			}
			for (int c = 0; c < 4; c++)
				if (a.acc[c] != b.acc[c])
					d.Set(kAcc + c);
			if (a.i != b.i) d.Set(kI);
			if (a.q[0] != b.q[0] || a.q[1] != b.q[1]) d.Set(kQ);
			if (a.p[0] != b.p[0] || a.p[1] != b.p[1]) d.Set(kP);
			if (a.r != b.r) d.Set(kR);
			for (int r = 1; r < 32; r++)
				for (int c = 0; c < 4; c++)
					if (a.vf[r][c] != b.vf[r][c])
						d.Set(VFBit(r, c));
			return d;
		}

		enum Bad : u32
		{
			BadPrivileged = 1u << 0,
			BadTransfer = 1u << 1,
			BadInFlight = 1u << 2,
			BadEnd = 1u << 3,
			BadDT = 1u << 4,
			BadRegisters = 1u << 5,
			BadSideWrites = 1u << 6,
			BadEndVaries = 1u << 7,
			BadShadow = 1u << 8,
		};

		enum Reason : u32
		{
			RsNew = 0,
			RsRare,
			RsNoKick,
			RsKick,
			RsInFlight,
			RsEnd,
			RsDT,
			RsRegisters,
			RsMemory,
			RsOk,
			RsCount,
		};
		static const char* const s_reason_names[RsCount] = {"new", "rare", "nokick", "kick", "inflight", "end", "dt", "state", "unverified", "ok"};

		struct Prog
		{
			u16 entry = 0;
			u16 dispatch = kNoTarget;
			Static st;
			u64 calls = 0;
			u64 firstEpoch = 0;
			u64 epochsPresent = 0;
			u64 onceEpochs = 0;
			u64 posSum = 0;
			u32 inEpoch = 0;
			u32 firstPos = 0;
			u64 ticks = 0;
			u64 cycles = 0;
			u32 lastCycles = 0;
			u32 bad = 0;
			u64 kickCalls = 0;
			u32 endTPC = 0;
			Bits changed, alwaysChanged = Bits::All(), postConst = Bits::All();
			u16 addOK = 0xffff, xorOK = 0xffff;
			u32 addVI[16] = {}, xorVI[16] = {};
			Snap post{};
			u32 memSamples = 0;
			u32 verified = 0;
			u64 learned = 0;
			std::array<u64, 16> sideMask{};
			bool sideThisEpoch = false;
			u32 sideBadCount = 0, sideBadLo = 0, sideBadHi = 0;
			u64 lastCall = 0, ivN = 0;
			double ivSum = 0.0, ivSq = 0.0, ivMin = 1e30;
		};

		struct CallState
		{
			bool active = false;
			bool observed = false;
			bool memSample = false;
			s32 prog = -1;
			u64 t0 = 0;
			u32 kicks = 0;
			u32 kickBad = 0;
			Snap pre;
		};

		std::vector<Prog> s_progs;
		std::unordered_map<u64, s32> s_byKey;
		struct Candidate
		{
			s32 prog;
			u32 gen;
		};
		std::unordered_map<u32, std::vector<Candidate>> s_entryProgs;
		u32 s_microGen = 1;
		u32 s_mode = ModeOff;
		u64 s_epoch = 0;
		u32 s_posInEpoch = 0;
		std::vector<s32> s_seen;
		Bits s_dirty;
		std::array<s32, kBits> s_producer;
		bool s_simSkip = false;
		s32 s_headProg = -1;
		bool s_engageRequest = false;
		u32 s_cooldown = 0;
		u64 s_hrEpoch = 0;
		bool s_skipEpoch = false;
		bool s_epochStart = false;
		u64 s_realEpochTicks = 0;
		std::atomic<u64> s_realEpochMs100{0};
		u32 s_fbrst = 0;
		u64 s_dormantUntil = 0;
		u64 s_awakeSince = 0;
		bool s_dormant = false;
		std::array<u64, RsCount> s_reasonTicksAtSummary{};
		bool s_learnCall = false;
		u32 s_framesUnknown = 0;
		u64 s_continues = 0;
		u64 s_callIndex = 0;
		u64 s_callsAtVsync = 0;
		double s_callsPerVsync = 0.0;
		alignas(16) u8 s_memPrevPost[0x4000];
		bool s_memPrevValid = false;
		std::array<u64, 16> s_vifMask{};
		std::array<u64, 16> s_frameKickMask{};
		u32 s_vsyncsSinceFlip = 0;
		u32 s_vsyncsSinceHead = 0;
		std::atomic<u32> s_gsFallback{0};
		u32 s_headRuns = 0, s_headVsyncs = 0;
		std::atomic<u32> s_headPerVsync100{0};
		CallState s_call;
		alignas(16) u8 s_memBefore[0x4000];
		std::array<u64, 16> s_kickMask;

		enum Counter : u32
		{
			CCalls,
			CTicks,
			CCycles,
			CEpochs,
			CVsyncs,
			CFlips,
			CAnalyses,
			CMicroChanges,
			CConflicts,
			CHookTicks,
			CReasonTicks,
			CReasonCycles = CReasonTicks + RsCount,
			CReasonCalls = CReasonCycles + RsCount,
			CEERead = CReasonCalls + RsCount,
			CSkipped = CEERead + ReadKinds,
			CSkippedTicks,
			CSkipEpochs,
			CRealEpochs,
			CLiveConflicts,
			CEngagedVsyncs,
			CHeld,
			CTexFallbacks,
			CVerifyPairs,
			CVerifyConverged,
			CShadowRuns,
			CShadowBlames,
			CVerifyCredits,
			CDormant,
			CGsEpochs,
			CGsSkipEpochs,
			CGsDropEpochs,
			CGsDraws,
			CGsDropped,
			CGsKept,
			CGsFeedback,
			CGsStale,
			CGsCopies,
			CGsReadbacks,
			CGsMergeSkips,
			CEEReadsOutside,
			CGsCrossReads,
			CGsTaintHolds,
			CGsAccepted,
			CGsRefused,
			CCount,
		};
		std::array<std::atomic<u64>, CCount> s_counters;
		static void Add(Counter c, u64 v) { s_counters[c].fetch_add(v, std::memory_order_relaxed); }

		struct ProgSummary
		{
			u16 entry;
			u16 dispatch;
			u64 hash;
			double callsPerEpoch, presence, once, ticksShare;
			u32 bad, reason, live, changed, pairs, sideCount, sideLo, sideHi;
			double ivMean, ivCv, ivMinRatio;
			bool unknownJump;
		};
		std::mutex s_summary_mutex;
		std::vector<ProgSummary> s_summary;
		u32 s_summaryHead = 0xffffffffu;
		double s_summaryHeadRatio = 0.0;
		u64 s_summaryProgs = 0;

		u64 s_ee_last_display[3] = {};
		u32 s_ee_vsyncs = 0;
		u32 s_ee_mode = ModeOff;
		bool s_ee_engaged = false;
		u32 s_ee_block_until = 0;
		u64 s_ee_window_start = 0;
		u32 s_ee_window_flips = 0;
		u32 s_ee_slow_windows = 0;
		u32 s_ee_fast_windows = 0;
		u64 s_ee_reads_seen = 0;

		bool s_gs_engaged = false;
		bool s_gs_skip = false;
		u32 s_gs_gen = 0;
		std::array<u8, 512> s_gs_fbp_skip{};
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
		std::array<u8, 512> s_gs_fbp_vuskip{};
#endif
		std::array<u32, 512> s_gs_fbp_gen{};
		u32 s_gs_heldRun = 0;
		u32 s_gs_vsyncsSincePacket = 0;
		std::atomic<u32> s_gsResetRequest{0};
		double s_gs_changeRatio = 0.0;
		std::atomic<u32> s_pictureEveryVsync{0};

#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
		enum VsyncWord : u32
		{
			VwBoundary = 1u << 0,
			VwSkip = 1u << 1,
			VwEngaged = 1u << 2,
			VwCadence = 1u << 3,
			VwGsDraws = 1u << 4,
			VwPaced = 1u << 5,
			VwCooldown = 1u << 6,
			VwRelax = 1u << 7,
			VwObserve = 1u << 10,
			VwValid = 1u << 8,
			VwSaver = 1u << 9,
			VwFeedback = 1u << 11,
		};
		constexpr u32 kMarkCadence = 1u << 4, kMarkBoundary = 1u << 5, kMarkSkip = 1u << 6;

		u32 s_ee_gsDraws = 0;
		bool s_ee_saver = false;
		bool s_ee_feedback = false;
		std::atomic<u32> s_gsFeedbackRefused{0};
		bool s_ee_paced = false;
		u32 s_ee_sinceFlip = 0;
		bool s_ee_skipFrame = false;
		bool s_ee_vuSkip = false;
		u64 s_ee_gsReadsSeen = 0;
		u32 s_ee_gsBlockUntil = 0;
		u32 s_ee_gsCooldown = 0;
		u32 s_ee_vsyncWord = 0;
		std::atomic<u32> s_gsFeedback{0};
		std::atomic<u32> s_gsReadsPrevious{0};
		u32 s_ee_cadenceFrames = 0;

		std::array<std::atomic<u64>, 16> s_vuWritten{};
		std::atomic<u32> s_vuWrittenSamples{0};

		u64 s_costHookAt = 0, s_costSavedAt = 0, s_costTicksAt = 0;
		u32 s_costEngaged = 0;
		u64 s_summaryCalls = 0;
		u64 s_dormantCalls = 0, s_dormantCallsAt = 0, s_dormantRate = 0;
		bool s_cadence = false;
		bool s_cadenceSkip = false;
		u32 s_cadenceVerify = 0;

		struct PageSet
		{
			u64 w[8] = {};
			void Add(PageSpan s)
			{
				if (s.count >= 512)
				{
					std::fill(std::begin(w), std::end(w), ~u64(0));
					return;
				}
				for (u32 i = 0, p = s.start & 511; i < s.count; i++, p = (p + 1) & 511)
					w[p >> 6] |= u64(1) << (p & 63);
			}
			bool Any() const { u64 a = 0; for (u64 x : w) a |= x; return a != 0; }
			bool Intersects(const PageSet& o) const { u64 a = 0; for (int i = 0; i < 8; i++) a |= w[i] & o.w[i]; return a != 0; }
			PageSet And(const PageSet& o) const { PageSet r; for (int i = 0; i < 8; i++) r.w[i] = w[i] & o.w[i]; return r; }
			void Or(const PageSet& o) { for (int i = 0; i < 8; i++) w[i] |= o.w[i]; }
			void Remove(const PageSet& o) { for (int i = 0; i < 8; i++) w[i] &= ~o.w[i]; }
			void Clear() { std::fill(std::begin(w), std::end(w), 0); }
			u32 Count() const { u32 n = 0; for (u64 x : w) n += static_cast<u32>(__builtin_popcountll(x)); return n; }
		};
		bool s_gsx_cadence = false;
		bool s_gsx_skip = false;
		bool s_gsx_drop = false;
		bool s_gsx_paced = false;
		bool s_gsx_mergeSkip = false;
		u32 s_gsx_frames = 0;
		PageSet s_gsx_dropped;
		PageSet s_gsx_protect;
		PageSet s_gsx_readback;
		PageSet s_gsx_keptNow;
		PageSet s_gsx_writtenNow;
		PageSet s_gsx_writtenBefore;
		PageSet s_gsx_droppableNow;
		PageSet s_gsx_droppableBefore;
		bool s_gsx_vuSkipped = false;
		bool s_gsx_relax = false;
		bool s_gsx_observe = false;
		bool s_gsx_readsPrevious = false;
		u32 s_gsx_lastFeedback = 0;
		u32 s_gsx_sinceSkip = 1000;
		bool s_gsx_saver = false;
		bool s_gsx_feedback = false;
		bool s_gsx_heldNow = false;
		u32 s_gsx_heldChanges = 0;
		u32 s_gsx_vsyncsInFrame = 0;
		u32 s_gsx_lastSpacing = 0;
		u32 s_gsx_frameVsyncs = 0;
		struct TargetUse
		{
			u16 history = 0;
			bool now = false;
			PageSpan span;
		};
		static bool Regular(u16 history)
		{
			return (history & 0x7) && (history & 0x38) && (history & 0x1c0);
		}
		std::unordered_map<u32, TargetUse> s_gsx_targets;

		static PageSet Pages(PageSpan s)
		{
			PageSet r;
			r.Add(s);
			return r;
		}

		static void ResetGSDraws()
		{
			s_gsx_skip = false;
			s_gsx_drop = false;
			s_gsx_frames = 0;
			s_gsx_dropped.Clear();
			s_gsx_keptNow.Clear();
			s_gsx_writtenNow.Clear();
			s_gsx_writtenBefore.Clear();
			s_gsx_vuSkipped = false;
			s_gsx_readsPrevious = false;
			s_gsx_sinceSkip = 1000;
			s_gsx_targets.clear();
			g_dropDraw = false;
		}

		static bool ReadBoolSetting(const char* env, const char* key)
		{
			if (const char* value = std::getenv(env))
				return std::strtoul(value, nullptr, 10) != 0;
			return Host::GetBoolSettingValue("EmuCore/GS", key, false);
		}

		static u32 ReadIntSetting(const char* env, const char* key)
		{
			if (const char* value = std::getenv(env))
				return std::min<u32>(std::strtoul(value, nullptr, 10), 2);
			const int level = Host::GetIntSettingValue("EmuCore/GS", key, -1);
			if (level >= 0)
				return std::min<u32>(static_cast<u32>(level), 2);
			return Host::GetBoolSettingValue("EmuCore/GS", key, false) ? 1 : 0;
		}
#endif

		static u32 ReadMode()
		{
			if (const char* env = std::getenv("NWF_HALF_RENDER"))
				return static_cast<u32>(std::strtoul(env, nullptr, 10)) & 3;
			const int explicit_mode = Host::GetIntSettingValue("EmuCore/GS", "NWHalfRender", -1);
			if (explicit_mode >= 0)
				return static_cast<u32>(explicit_mode) & 3;
			return ModeOff;
		}

		enum VerifyPhase : u32
		{
			VerifyIdle,
			VerifySkipped,
			VerifyFollowing,
		};
		constexpr u64 kHashBasis = 1469598103934665603ull;
		constexpr u32 kFollowBudget = 4000;
		u32 s_verify = VerifyIdle;
		VURegs s_shadowRegs;
		VURegs s_saveRegs;
		alignas(16) u8 s_shadowMem[0x4000];
		alignas(16) u8 s_saveMem[0x4000];
		alignas(16) u8 s_realPost[0x4000];
		bool s_realPostValid = false;
		std::array<s32, kBits> s_regProducer;
		std::array<s32, 1024> s_memProducer;
		std::vector<s32> s_verifySkipped;
		std::vector<s32> s_suspects;
		u64 s_kickHash = kHashBasis;
		u64 s_shadowKickHash = kHashBasis;
		bool s_hashing = false;
		bool s_followCompare = false;
		bool s_followBlamed = false;
		bool s_verifyCandidate = false;
		u32 s_followRuns = 0;

		static void VerifyBegin()
		{
			std::memcpy(&s_shadowRegs, &VU1, sizeof(VURegs));
			std::memcpy(s_shadowMem, VU1.Mem, sizeof(s_shadowMem));
			std::memcpy(s_realPost, VU1.Mem, sizeof(s_realPost));
			s_realPostValid = true;
			s_regProducer.fill(-1);
			s_memProducer.fill(-1);
			s_verifySkipped.clear();
			s_followRuns = 0;
			s_followBlamed = false;
			s_verify = VerifySkipped;
			Add(CVerifyPairs, 1);
		}

		static void VerifyCredit()
		{
			for (s32 idx : s_verifySkipped)
			{
				if (!(s_progs[idx].bad & BadShadow))
				{
					s_progs[idx].verified++;
					Add(CVerifyCredits, 1);
				}
			}
			s_verifySkipped.clear();
			s_verify = VerifyIdle;
		}

		static void SyncShadowInputs()
		{
			if (s_realPostValid)
				for (u32 q = 0; q < 1024; q++)
					if (std::memcmp(s_realPost + q * 16, VU1.Mem + q * 16, 16) != 0)
						std::memcpy(s_shadowMem + q * 16, VU1.Mem + q * 16, 16);
			s_shadowRegs.VI[REG_TPC].UL = VU1.VI[REG_TPC].UL;
		}

		static void ShadowRun()
		{
			std::memcpy(&s_saveRegs, &VU1, sizeof(VURegs));
			std::memcpy(s_saveMem, VU1.Mem, sizeof(s_saveMem));
			u8* const mem = VU1.Mem;
			u8* const micro = VU1.Micro;
			std::memcpy(&VU1, &s_shadowRegs, sizeof(VURegs));
			VU1.Mem = mem;
			VU1.Micro = micro;
			std::memcpy(VU1.Mem, s_shadowMem, sizeof(s_shadowMem));
			VU1.cycle = 0;
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
			const bool running = vu1Thread.interpreterRunning;
			vu1Thread.interpreterRunning = true;
#endif
			g_shadowRun = true;
			s_kickHash = kHashBasis;
			s_hashing = true;
			CpuVU1->SetStartPC(VU1.VI[REG_TPC].UL << 3);
			CpuVU1->Execute(vu1RunCycles);
			s_hashing = false;
			g_shadowRun = false;
			s_shadowKickHash = s_kickHash;
			std::memcpy(&s_shadowRegs, &VU1, sizeof(VURegs));
			std::memcpy(s_shadowMem, VU1.Mem, sizeof(s_shadowMem));
			std::memcpy(&VU1, &s_saveRegs, sizeof(VURegs));
			std::memcpy(VU1.Mem, s_saveMem, sizeof(s_saveMem));
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
			vu1Thread.interpreterRunning = running;
#endif
			Add(CShadowRuns, 1);
		}

		static Reason ReasonOf(const Prog& p)
		{
			const u64 epochs = s_epoch - p.firstEpoch;
			if (p.calls < 8 || epochs < 16)
				return RsNew;
			if (p.epochsPresent < 4 || p.epochsPresent * 10 < epochs)
				return RsRare;
			if (p.kickCalls * 2 < p.calls)
				return RsNoKick;
			if (p.bad & (BadPrivileged | BadTransfer))
				return RsKick;
			if ((p.bad & BadEnd) || ((p.bad & BadEndVaries) && s_continues))
				return RsEnd;
			if ((p.bad & BadDT) && (s_fbrst & 0xc00))
				return RsDT;
			if (p.bad & BadShadow)
				return RsRegisters;
			if (p.verified < 2)
				return RsMemory;
			return RsOk;
		}

		static s32 LookupProgram(u16 entry, u16 dispatch)
		{
			auto& cands = s_entryProgs[(u32(entry) << 16) | dispatch];
			for (Candidate& c : cands)
				if (c.gen == s_microGen)
					return c.prog;
			for (Candidate& c : cands)
			{
				if (HashCode(s_progs[c.prog].st.reach) == s_progs[c.prog].st.hash)
				{
					c.gen = s_microGen;
					return c.prog;
				}
			}
			Static st = Analyze(entry, dispatch);
			Add(CAnalyses, 1);
			const u64 key = (st.hash * 0x9E3779B97F4A7C15ull) ^ (u64(entry) << 16) ^ dispatch;
			s32 idx;
			auto it = s_byKey.find(key);
			if (it != s_byKey.end())
			{
				idx = it->second;
			}
			else
			{
				idx = static_cast<s32>(s_progs.size());
				Prog p;
				p.entry = entry;
				p.dispatch = dispatch;
				p.st = std::move(st);
				p.firstEpoch = s_epoch;
				if (p.st.dt)
					p.bad |= BadDT;
				s_progs.push_back(std::move(p));
				s_byKey.emplace(key, idx);
			}
			cands.push_back({idx, s_microGen});
			if (cands.size() > 8)
				cands.erase(cands.begin());
			return idx;
		}

		static void PlanSkipped(s32 idx)
		{
			const Prog& p = s_progs[idx];
			for (int b = 1; b < kBits; b++)
			{
				if (!p.changed.Test(b))
					continue;
				if (p.postConst.Test(b))
				{
					s_dirty.Clear(b);
					continue;
				}
				if (b < 16 && ((p.addOK | p.xorOK) & (1u << b)) && !s_dirty.Test(b))
					continue;
				s_dirty.Set(b);
				s_producer[b] = idx;
			}
		}

		static void PlanRun(s32 idx)
		{
			Prog& p = s_progs[idx];
			if (s_dirty.Any())
			{
				const Bits conflict = p.st.liveIn & s_dirty;
				if (conflict.Any())
				{
					Add(CConflicts, 1);
					if (s_engageRequest)
					{
						Add(CLiveConflicts, 1);
					}
					for (int b = 1; b < kBits; b++)
						if (conflict.Test(b) && s_producer[b] >= 0)
							s_progs[s_producer[b]].bad |= BadRegisters;
					s_dirty = s_dirty.AndNot(conflict);
				}
			}
			s_dirty = s_dirty.AndNot(p.alwaysChanged);
		}

		static void Learn(Prog& p, const Snap& pre, const Snap& post)
		{
			const Bits d = Diff(pre, post);
			const bool first = ++p.learned == 1;
			p.changed = p.changed | d;
			p.alwaysChanged = p.alwaysChanged & d;
			if (first)
			{
				p.post = post;
				for (int k = 1; k < 16; k++)
				{
					p.addVI[k] = post.vi[k] - pre.vi[k];
					p.xorVI[k] = post.vi[k] ^ pre.vi[k];
				}
				return;
			}
			Bits neq = Diff(p.post, post);
			p.postConst = p.postConst.AndNot(neq);
			for (int k = 1; k < 16; k++)
			{
				if (post.vi[k] - pre.vi[k] != p.addVI[k])
					p.addOK &= ~(1u << k);
				if ((post.vi[k] ^ pre.vi[k]) != p.xorVI[k])
					p.xorOK &= ~(1u << k);
			}
		}

		static void EndEpoch()
		{
			if (s_memPrevValid)
			{
				for (Prog& p : s_progs)
				{
					if (!p.sideThisEpoch)
						continue;
					u32 count = 0, lo = 1024, hi = 0;
					for (int w = 0; w < 16; w++)
					{
						const u64 bad = p.sideMask[w] & ~s_vifMask[w] & ~s_frameKickMask[w];
						if (!bad)
							continue;
						p.bad |= BadSideWrites;
						count += __builtin_popcountll(bad);
						lo = std::min<u32>(lo, w * 64 + __builtin_ctzll(bad));
						hi = std::max<u32>(hi, w * 64 + 63 - __builtin_clzll(bad));
					}
					if (count)
					{
						p.sideBadCount = count;
						p.sideBadLo = lo;
						p.sideBadHi = hi;
					}
					p.sideMask.fill(0);
					p.sideThisEpoch = false;
				}
				s_vifMask.fill(0);
				s_frameKickMask.fill(0);
				s_memPrevValid = false;
			}
			for (s32 idx : s_seen)
			{
				Prog& p = s_progs[idx];
				p.epochsPresent++;
				if (p.inEpoch == 1)
					p.onceEpochs++;
				p.posSum += p.firstPos;
				p.inEpoch = 0;
			}
			s_seen.clear();
			s_posInEpoch = 0;
			s_epoch++;
			Add(CEpochs, 1);
			if (s_gsFallback.exchange(0, std::memory_order_relaxed))
				s_cooldown = std::max<u32>(s_cooldown, 60);
			{
				const bool frames_known = s_vsyncsSinceFlip <= 8 || s_pictureEveryVsync.load(std::memory_order_relaxed);
				const bool engaged = s_engageRequest && s_cooldown == 0 && s_epoch >= 64 && !s_dormant && frames_known;
				if (s_engageRequest && !frames_known)
					s_framesUnknown++;
				if (!s_skipEpoch && s_hrEpoch)
				{
					const double ms = static_cast<double>(s_realEpochTicks) * 1000.0 / GetTickFrequency();
					s_realEpochMs100.store(static_cast<u64>(ms * 100.0), std::memory_order_relaxed);
				}
				s_realEpochTicks = 0;
				s_hrEpoch++;
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
				const bool skip_turn = s_cadence ? s_cadenceSkip : (s_hrEpoch & 1) != 0;
				const bool verify_turn = s_cadence ? (s_cadenceSkip && (++s_cadenceVerify & 7) == 1) : (s_hrEpoch & 15) == 1;
#else
				const bool skip_turn = (s_hrEpoch & 1) != 0;
				const bool verify_turn = (s_hrEpoch & 15) == 1;
#endif
				s_skipEpoch = engaged && skip_turn;
				if (s_verify == VerifyFollowing)
				{
					if (!s_followBlamed)
						VerifyCredit();
					s_verify = VerifyIdle;
					s_verifySkipped.clear();
				}
				else if (s_verify == VerifySkipped)
				{
					s_verify = VerifyFollowing;
					s_followRuns = 0;
					s_skipEpoch = false;
				}
				else if (verify_turn && s_epoch >= 32 && !s_dormant)
				{
					VerifyBegin();
					s_skipEpoch = false;
				}
				s_epochStart = true;
				Add(s_skipEpoch ? CSkipEpochs : CRealEpochs, 1);
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
				if (s_engageRequest)
					s_costEngaged++;
#endif
			}
			if (s_cooldown)
				s_cooldown--;

			s_simSkip = !s_engageRequest && (s_epoch & 1);

			if ((s_epoch & 63) != 0 && s_epoch > 64)
				return;
			{
				u64 total = 0, potential = 0;
				for (u32 r = 0; r < RsCount; r++)
				{
					const u64 now = s_counters[CReasonTicks + r].load(std::memory_order_relaxed);
					const u64 d = now - s_reasonTicksAtSummary[r];
					s_reasonTicksAtSummary[r] = now;
					total += d;
					if (r == RsOk || r == RsMemory)
						potential += d;
				}
				const bool frameless = s_framesUnknown >= 60;
				s_framesUnknown = 0;
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
				bool costly = false;
				if (s_cadence && ((s_epoch >> 6) & 3) == 0)
				{
					const u64 hook = s_counters[CHookTicks].load(std::memory_order_relaxed);
					const u64 saved = s_counters[CSkippedTicks].load(std::memory_order_relaxed);
					const u64 vu = s_counters[CTicks].load(std::memory_order_relaxed);
					const u64 floor_ticks = static_cast<u64>(GetTickFrequency() / 5000) * 256;
					const u64 loss = (hook - s_costHookAt) > (saved - s_costSavedAt) ? (hook - s_costHookAt) - (saved - s_costSavedAt) : 0;
					if (s_epoch - s_awakeSince >= 512 && s_costHookAt &&
						(s_costEngaged || s_vuWrittenSamples.load(std::memory_order_relaxed) >= 256))
						costly = loss > (vu - s_costTicksAt) / 50 && loss > floor_ticks;
					s_costHookAt = hook;
					s_costSavedAt = saved;
					s_costTicksAt = vu;
					s_costEngaged = 0;
				}
				const u64 recent_calls = s_callIndex - s_summaryCalls;
				s_summaryCalls = s_callIndex;
				if (s_dormant && s_cadence)
				{
					const u64 calls = s_dormantCalls - s_dormantCallsAt;
					s_dormantCallsAt = s_dormantCalls;
					if (calls > s_dormantRate * 3 + 64 * 64)
						s_dormantUntil = s_epoch;
				}
				if (!s_dormant && (costly || (s_cadence && s_epoch - s_awakeSince >= 1024 && total && (potential * 4 < total || frameless))))
				{
					s_dormantRate = recent_calls;
					s_dormantCallsAt = s_dormantCalls;
				}
				if (!s_dormant && costly)
				{
					s_dormant = true;
					s_dormantUntil = s_epoch + 3600;
					s_verify = VerifyIdle;
					s_skipEpoch = false;
					Add(CDormant, 1);
				}
#endif
				if (!s_dormant && s_epoch - s_awakeSince >= 1024 && total && (potential * 4 < total || frameless))
				{
					s_dormant = true;
					s_dormantUntil = s_epoch + 3600;
					s_verify = VerifyIdle;
					s_skipEpoch = false;
					Add(CDormant, 1);
				}
			}
			u64 total_ticks = 0;
			for (const Prog& p : s_progs)
				total_ticks += p.ticks;
			std::vector<ProgSummary> out;
			u32 head = 0xffffffffu;
			double head_pos = 0.0, head_ratio = 1.0;
			s32 head_idx = -1;
			bool keep_head = false;
			for (const Prog& p : s_progs)
			{
				const u64 epochs = std::max<u64>(1, s_epoch - p.firstEpoch);
				ProgSummary s{};
				s.entry = p.entry;
				s.dispatch = p.dispatch;
				s.hash = p.st.hash;
				s.callsPerEpoch = static_cast<double>(p.calls) / epochs;
				s.presence = static_cast<double>(p.epochsPresent) / epochs;
				s.once = p.epochsPresent ? static_cast<double>(p.onceEpochs) / p.epochsPresent : 0.0;
				s.ticksShare = total_ticks ? static_cast<double>(p.ticks) / total_ticks : 0.0;
				s.bad = p.bad;
				s.reason = ReasonOf(p);
				s.live = static_cast<u32>(p.st.liveIn.Count());
				s.changed = static_cast<u32>(p.changed.Count());
				s.pairs = static_cast<u32>(p.st.reach.size());
				s.unknownJump = p.st.unknownJump;
				s.sideCount = p.sideBadCount;
				s.ivMean = p.ivN ? p.ivSum / p.ivN : 0.0;
				s.ivCv = (p.ivN && s.ivMean > 0.0) ? std::sqrt(std::max(0.0, p.ivSq / p.ivN - s.ivMean * s.ivMean)) / s.ivMean : 0.0;
				s.ivMinRatio = s.ivMean > 0.0 ? p.ivMin / s.ivMean : 0.0;
				s.sideLo = p.sideBadLo;
				s.sideHi = p.sideBadHi;
				out.push_back(s);
				if (p.ivN >= 32 && s_callsPerVsync >= 8.0)
				{
					const double mean = p.ivSum / p.ivN;
					const double var = std::max(0.0, p.ivSq / p.ivN - mean * mean);
					const double cv = mean > 0.0 ? std::sqrt(var) / mean : 1.0;
					const bool recent = static_cast<double>(s_callIndex - p.lastCall) < mean * 2.0;
					const bool frame_sized = mean >= s_callsPerVsync * 0.7 && mean <= s_callsPerVsync * 4.5;
					if (recent && frame_sized && cv < 0.35 && p.ivMin >= mean * 0.5)
					{
						if (&p - s_progs.data() == s_headProg)
							keep_head = true;
						if (head_idx < 0 || mean < head_pos * 0.95 || (mean < head_pos * 1.05 && cv < head_ratio))
						{
							head_pos = mean;
							head = p.entry;
							head_ratio = cv;
							head_idx = static_cast<s32>(&p - s_progs.data());
						}
					}
				}
			}
			if (!keep_head && s_headProg != head_idx)
			{
				s_headProg = head_idx;
				s_vsyncsSinceHead = 0;
			}
			std::vector<ProgSummary> spaced;
			for (const ProgSummary& x : out)
				if (x.ivMean > 0.0 && x.ivCv < 0.5)
					spaced.push_back(x);
			std::sort(spaced.begin(), spaced.end(), [](const ProgSummary& a, const ProgSummary& b) {
				return std::abs(a.ivMean - s_callsPerVsync) < std::abs(b.ivMean - s_callsPerVsync); });
			if (spaced.size() > 4)
				spaced.resize(4);
			std::sort(out.begin(), out.end(), [](const ProgSummary& a, const ProgSummary& b) { return a.ticksShare > b.ticksShare; });
			if (out.size() > 12)
				out.resize(12);
			out.insert(out.end(), spaced.begin(), spaced.end());
			std::lock_guard lock(s_summary_mutex);
			s_summary = std::move(out);
			s_summaryHead = head;
			s_summaryHeadRatio = head_ratio;
			s_summaryProgs = s_progs.size();
		}

		static void ResetVUState()
		{
			s_verify = VerifyIdle;
			s_realPostValid = false;
			s_hashing = false;
			s_followCompare = false;
			s_progs.clear();
			s_byKey.clear();
			s_entryProgs.clear();
			s_microGen = 1;
			s_epoch = 0;
			s_posInEpoch = 0;
			s_seen.clear();
			s_dirty = Bits();
			s_producer.fill(-1);
			s_simSkip = false;
			s_call = CallState();
			s_headProg = -1;
			s_engageRequest = false;
			s_cooldown = 0;
			s_hrEpoch = 0;
			s_skipEpoch = false;
			s_epochStart = false;
			s_realEpochTicks = 0;
			s_vsyncsSinceFlip = 0;
			s_vsyncsSinceHead = 0;
			s_dormant = false;
			s_dormantUntil = 0;
			s_awakeSince = 0;
			s_continues = 0;
			s_callIndex = 0;
			s_callsAtVsync = 0;
			s_callsPerVsync = 0.0;
			s_memPrevValid = false;
			s_vifMask.fill(0);
			s_gsFallback.store(0, std::memory_order_relaxed);
			s_headRuns = 0;
			s_headVsyncs = 0;
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
			s_cadence = false;
			s_cadenceSkip = false;
			s_cadenceVerify = 0;
			s_summaryCalls = 0;
			s_dormantCalls = s_dormantCallsAt = s_dormantRate = 0;
			for (auto& w : s_vuWritten)
				w.store(0, std::memory_order_relaxed);
			s_vuWrittenSamples.store(0, std::memory_order_relaxed);
#endif
		}
	}

	void Reset()
	{
		ResetVUState();
		s_gsResetRequest.store(1, std::memory_order_relaxed);
		s_mode = ModeOff;
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
		s_ee_cadenceFrames = 0;
		s_gsReadsPrevious.store(0, std::memory_order_relaxed);
#endif
	}

	void OnVsyncEE()
	{
		if ((s_ee_vsyncs++ & 63) == 0)
		{
			s_ee_mode = ReadMode();
			g_active.store(s_ee_mode != ModeOff ? 1 : 0, std::memory_order_relaxed);
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
			s_ee_gsDraws = ReadIntSetting("NWF_HALF_RENDER_GS", "NWHalfRenderGS");
			s_ee_saver = ReadBoolSetting("NWF_HALF_RENDER_SAVER", "NWHalfRenderSaver");
			const bool feedback = s_ee_saver && ReadBoolSetting("NWF_HALF_RENDER_FEEDBACK", "NWHalfRenderFeedback") &&
				!Host::GetBoolSettingValue("EmuCore/GS", "NWHalfRenderFeedbackRefused", false);
			if (feedback && !s_ee_feedback)
				s_gsFeedbackRefused.store(0, std::memory_order_relaxed);
			s_ee_feedback = feedback;
			s_ee_paced = EmuConfig.GS.FrameInterpolation && ReadBoolSetting("NWF_FRAMEGEN_PACED", "NWFrameGenPaced");
#endif
		}
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
		s_ee_vsyncWord = s_ee_paced ? (VwValid | VwPaced) : 0;
#endif
		if (s_ee_mode == ModeOff && s_mode == ModeOff)
			return;
		const u64 eeReads = s_counters[CEERead + ReadVU1Data].load(std::memory_order_relaxed) +
							s_counters[CEERead + ReadVU1Micro].load(std::memory_order_relaxed) +
							s_counters[CEERead + ReadVU1Registers].load(std::memory_order_relaxed) +
							s_counters[CEERead + ReadGSFifo].load(std::memory_order_relaxed) +
							s_counters[CEERead + ReadIPU].load(std::memory_order_relaxed);
		if (eeReads != s_ee_reads_seen)
		{
			s_ee_reads_seen = eeReads;
			s_ee_block_until = s_ee_vsyncs + 120;
		}
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
		const u64 gsReads = s_counters[CEERead + ReadIPU].load(std::memory_order_relaxed);
		if (gsReads != s_ee_gsReadsSeen)
		{
			s_ee_gsReadsSeen = gsReads;
			s_ee_gsBlockUntil = s_ee_vsyncs + 120;
		}
#endif
		const u64 display[3] = {*reinterpret_cast<const u64*>(PS2GS_BASE(GS_PMODE)) & 0xffff,
			*reinterpret_cast<const u64*>(PS2GS_BASE(GS_DISPFB1)), *reinterpret_cast<const u64*>(PS2GS_BASE(GS_DISPFB2))};
		const bool flip = std::memcmp(display, s_ee_last_display, sizeof(display)) != 0;
		std::memcpy(s_ee_last_display, display, sizeof(display));
		s_ee_window_flips += flip ? 1 : 0;
		if ((s_ee_vsyncs & 63) == 0)
		{
			const u64 now = GetCPUTicks();
			const double seconds = s_ee_window_start ? static_cast<double>(now - s_ee_window_start) / GetTickFrequency() : 0.0;
			s_ee_window_start = now;
			const double vps = seconds > 0.0 ? 64.0 / seconds : 0.0;
			const double nominal = GetVerticalFrequency();
			const bool every_vsync = s_ee_window_flips >= 56 || s_headPerVsync100.load(std::memory_order_relaxed) >= 90;
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
			const bool frames_ok = every_vsync || ((s_ee_gsDraws || s_ee_saver) && s_ee_window_flips >= 20);
#else
			const bool frames_ok = every_vsync;
#endif
			s_ee_window_flips = 0;
			const double frame_ms = s_realEpochMs100.load(std::memory_order_relaxed) / 100.0;
			s_ee_slow_windows = (vps > 0.0 && vps < nominal * 0.97 && frames_ok) ? s_ee_slow_windows + 1 : 0;
			s_ee_fast_windows = (frame_ms > 0.0 && frame_ms < 750.0 / nominal) ? s_ee_fast_windows + 1 : 0;
			if (s_ee_mode == ModeAuto)
			{
				if (!s_ee_engaged && s_ee_slow_windows >= 2)
					s_ee_engaged = true;
				else if (s_ee_engaged && (s_ee_fast_windows >= 3 || (!every_vsync && s_ee_window_flips == 0)))
					s_ee_engaged = false;
			}
			else
			{
				s_ee_engaged = s_ee_mode == ModeForced;
			}
		}
		const bool engage = s_ee_engaged && s_ee_mode >= ModeAuto && static_cast<s32>(s_ee_vsyncs - s_ee_block_until) >= 0;
		if (engage)
			Add(CEngagedVsyncs, 1);
		u32 mark = (flip ? 1u : 0u) | (s_ee_mode << 1) | (engage ? 8u : 0u) | (s_ee_vsyncs << 8);
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
		if ((s_ee_gsDraws || s_ee_saver) && s_ee_mode >= ModeAuto)
		{
			s_ee_sinceFlip = flip ? 0 : s_ee_sinceFlip + 1;
			const bool boundary = flip || s_ee_sinceFlip > 8;
			const bool frames_known = s_ee_sinceFlip <= 8 || s_pictureEveryVsync.load(std::memory_order_relaxed);
			const bool gs_engage = s_ee_engaged && s_ee_mode >= ModeAuto && static_cast<s32>(s_ee_vsyncs - s_ee_gsBlockUntil) >= 0;
			const bool observe = s_ee_cadenceFrames < 16 || (s_ee_cadenceFrames % 1800) < 16;
			const bool feedback = s_ee_feedback && !s_gsFeedbackRefused.load(std::memory_order_relaxed);
			if (boundary)
			{
				s_ee_cadenceFrames++;
				if (s_gsFeedback.exchange(0, std::memory_order_relaxed))
					s_ee_gsCooldown = 120;
				else if (s_ee_gsCooldown)
					s_ee_gsCooldown--;
				const bool skip = gs_engage && frames_known && !s_ee_skipFrame && !observe && !s_ee_gsCooldown &&
					(feedback || !s_gsReadsPrevious.load(std::memory_order_relaxed));
				s_ee_skipFrame = skip;
				s_ee_vuSkip = skip && engage;
			}
			mark |= kMarkCadence | (boundary ? kMarkBoundary : 0u) | (s_ee_vuSkip ? kMarkSkip : 0u);
			if (s_gsReadsPrevious.load(std::memory_order_relaxed) && !observe && !feedback)
				mark &= ~6u;
			s_ee_vsyncWord |= VwValid | VwCadence | (boundary ? VwBoundary : 0u) | (s_ee_skipFrame ? VwSkip : 0u) |
				(gs_engage ? VwEngaged : 0u) | (s_ee_gsDraws ? VwGsDraws : 0u) | (s_ee_gsDraws >= 2 ? VwRelax : 0u) |
				(s_ee_gsCooldown ? VwCooldown : 0u) | (s_ee_saver ? VwSaver : 0u) | (observe ? VwObserve : 0u) |
				(feedback ? VwFeedback : 0u);
		}
		else
		{
			s_ee_skipFrame = false;
			s_ee_vuSkip = false;
			s_ee_cadenceFrames = 0;
		}
#endif
		if (THREAD_VU1 && vu1Thread.IsOpen())
			vu1Thread.PostFrameMark(mark);
	}

#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
	u32 TakeVsyncWord()
	{
		return s_ee_vsyncWord;
	}
#endif

	void NoteEERead(EERead kind)
	{
		Add(static_cast<Counter>(CEERead + kind), 1);
	}

#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
	void NoteEEReadVU1Data(u32 addr)
	{
		const u32 q = (addr & 0x3fff) >> 4;
		if ((s_ee_gsDraws || s_ee_saver) && s_vuWrittenSamples.load(std::memory_order_relaxed) >= 256 &&
			!((s_vuWritten[q >> 6].load(std::memory_order_relaxed) >> (q & 63)) & 1))
		{
			Add(CEEReadsOutside, 1);
			return;
		}
		Add(static_cast<Counter>(CEERead + ReadVU1Data), 1);
	}
#endif

	void OnFrameMark(u32 word)
	{
		const u32 mode = (word >> 1) & 3;
		if (mode != s_mode)
		{
			if (s_mode == ModeOff)
				ResetVUState();
			s_mode = mode;
		}
		if (s_mode == ModeOff)
			return;
		s_engageRequest = (word & 8) != 0;
		Add(CVsyncs, 1);
		{
			const double calls = static_cast<double>(s_callIndex - s_callsAtVsync);
			s_callsAtVsync = s_callIndex;
			s_callsPerVsync = s_callsPerVsync > 0.0 ? s_callsPerVsync + (calls - s_callsPerVsync) * 0.05 : calls;
		}
		if (++s_headVsyncs == 64)
		{
			s_headPerVsync100.store(s_headRuns * 100 / 64, std::memory_order_relaxed);
			s_headRuns = 0;
			s_headVsyncs = 0;
		}
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
		s_cadence = (word & kMarkCadence) != 0;
		if (s_cadence)
		{
			if (word & 1)
				Add(CFlips, 1);
			s_vsyncsSinceFlip = (word & 1) ? 0 : s_vsyncsSinceFlip + 1;
			if (word & kMarkBoundary)
			{
				s_cadenceSkip = (word & kMarkSkip) != 0;
				EndEpoch();
			}
			return;
		}
#endif
		if (word & 1)
		{
			Add(CFlips, 1);
			s_vsyncsSinceFlip = 0;
			EndEpoch();
		}
		else if (++s_vsyncsSinceFlip > 8)
		{
			EndEpoch();
		}
	}

	void OnMicroWrite(u32 addr, const void* data, u32 size)
	{
		if (s_mode == ModeOff)
			return;
		if (addr + size > 0x4000 || std::memcmp(VU1.Micro + addr, data, size) != 0)
		{
			s_microGen++;
			Add(CMicroChanges, 1);
		}
	}

	namespace
	{
		static void ApplyEffects(const Prog& p, VURegs& v, bool live)
		{
			for (int k = 1; k < 16; k++)
			{
				if (!p.changed.Test(k))
					continue;
				u32 value = v.VI[k].UL;
				if (p.postConst.Test(k))
					value = p.post.vi[k];
				else if (p.addOK & (1u << k))
					value = value + p.addVI[k];
				else if (p.xorOK & (1u << k))
					value = value ^ p.xorVI[k];
				else
					continue;
				v.VI[k].UL = value;
			}
			if (p.changed.Test(kStatus) && p.postConst.Test(kStatus))
			{
				v.VI[REG_STATUS_FLAG].UL = p.post.flags[0];
				v.VI[REG_MAC_FLAG].UL = p.post.flags[1];
				v.VI[REG_CLIP_FLAG].UL = p.post.flags[2];
				v.macflag = p.post.flagsInternal[0];
				v.statusflag = p.post.flagsInternal[1];
				v.clipflag = p.post.flagsInternal[2];
				std::memcpy(v.micro_macflags, &p.post.flagsInternal[3], 16);
				std::memcpy(v.micro_clipflags, &p.post.flagsInternal[7], 16);
				std::memcpy(v.micro_statusflags, &p.post.flagsInternal[11], 16);
			}
			u32* acc = reinterpret_cast<u32*>(&v.ACC);
			for (int c = 0; c < 4; c++)
				if (p.changed.Test(kAcc + c) && p.postConst.Test(kAcc + c))
					acc[c] = p.post.acc[c];
			for (int r = 1; r < 32; r++)
			{
				u32* vf = reinterpret_cast<u32*>(&v.VF[r]);
				for (int c = 0; c < 4; c++)
					if (p.changed.Test(VFBit(r, c)) && p.postConst.Test(VFBit(r, c)))
						vf[c] = p.post.vf[r][c];
			}
			if (p.changed.Test(kQ) && p.postConst.Test(kQ))
			{
				v.VI[REG_Q].UL = p.post.q[0];
				v.q.UL = p.post.q[1];
			}
			if (p.changed.Test(kP) && p.postConst.Test(kP))
			{
				v.VI[REG_P].UL = p.post.p[0];
				v.p.UL = p.post.p[1];
			}
			if (p.changed.Test(kI) && p.postConst.Test(kI))
				v.VI[REG_I].UL = p.post.i;
			if (p.changed.Test(kR) && p.postConst.Test(kR))
				v.VI[REG_R].UL = p.post.r;
			v.VI[REG_TPC].UL = p.endTPC;
			v.cycle = p.calls ? p.cycles / p.calls : 0;
			v.ebit = 0;
			v.branch = 0;
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
			if (live)
			{
				vu1Thread.interpreterRunning = false;
				vu1Thread.mtvuInterrupts.fetch_or(VU_Thread::InterruptFlagVUEBit, std::memory_order_release);
			}
#endif
		}
	}

	bool BeginExecute(bool continued)
	{
		s_call.active = false;
		if (s_mode == ModeOff)
			return false;
		if (s_dormant)
		{
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
			s_dormantCalls++;
#endif
			if (s_epoch < s_dormantUntil)
				return false;
			s_dormant = false;
			s_awakeSince = s_epoch;
			for (Prog& q : s_progs)
			{
				q.firstEpoch = s_epoch;
				q.epochsPresent = 0;
				q.onceEpochs = 0;
				q.posSum = 0;
				q.inEpoch = 0;
			}
			s_seen.clear();
			for (u32 r = 0; r < RsCount; r++)
				s_reasonTicksAtSummary[r] = s_counters[CReasonTicks + r].load(std::memory_order_relaxed);
		}
		const u64 h0 = GetCPUTicks();
		const u16 entry = static_cast<u16>(VU1.VI[REG_TPC].UL & 0x7ff);
		s_fbrst = vu1Thread.vuFBRST;
		const u16 dispatch = ResolveDispatch(entry, vu1Thread.vifRegs.top, vu1Thread.vifRegs.itop);
		const s32 idx = LookupProgram(entry, dispatch);
		Prog& p = s_progs[idx];
		if (p.inEpoch++ == 0)
		{
			p.firstPos = s_posInEpoch;
			s_seen.push_back(idx);
		}
		s_posInEpoch++;
		if (continued)
			s_continues++;
		s_callIndex++;
		if (p.lastCall)
		{
			const double iv = static_cast<double>(s_callIndex - p.lastCall);
			if (p.ivN >= 256)
			{
				p.ivN /= 2;
				p.ivSum /= 2.0;
				p.ivSq /= 2.0;
			}
			p.ivN++;
			p.ivSum += iv;
			p.ivSq += iv * iv;
			p.ivMin = std::min(p.ivMin, iv);
		}
		p.lastCall = s_callIndex;
		if (idx == s_headProg)
			s_headRuns++;
		if (s_skipEpoch)
		{
			const Reason reason = ReasonOf(p);
			if (reason == RsOk && !VU1.xgkickenable)
			{
				const u64 est = p.calls ? p.ticks / p.calls : 0;
				PlanSkipped(idx);
				ApplyEffects(p, VU1, true);
				Add(CSkipped, 1);
				Add(CSkippedTicks, est);
				Add(CHookTicks, GetCPUTicks() - h0);
				return true;
			}
		}
		s_call.active = true;
		s_call.prog = idx;
		s_call.kicks = 0;
		s_call.kickBad = 0;
		s_call.memSample = (s_epoch & 31) == 7 && s_verify == VerifyIdle;
		s_verifyCandidate = false;
		s_followCompare = false;
		if (s_verify == VerifySkipped)
		{
			SyncShadowInputs();
			const Reason reason = ReasonOf(p);
			if ((reason == RsOk || reason == RsMemory) && !s_shadowRegs.xgkickenable)
			{
				ApplyEffects(p, s_shadowRegs, false);
				for (int b = 1; b < kBits; b++)
					if (p.changed.Test(b))
						s_regProducer[b] = idx;
				if (std::find(s_verifySkipped.begin(), s_verifySkipped.end(), idx) == s_verifySkipped.end())
					s_verifySkipped.push_back(idx);
				s_verifyCandidate = true;
				std::memcpy(s_memBefore, VU1.Mem, sizeof(s_memBefore));
			}
			else
			{
				ShadowRun();
			}
		}
		else if (s_verify == VerifyFollowing)
		{
			SyncShadowInputs();
			Snap a, b;
			Capture(a, VU1);
			Capture(b, s_shadowRegs);
			const Bits d = Diff(a, b);
			s_suspects.clear();
			for (int bit = 1; bit < kBits; bit++)
				if (d.Test(bit) && s_regProducer[bit] >= 0)
					s_suspects.push_back(s_regProducer[bit]);
			bool mem_differs = false;
			for (u32 q = 0; q < 1024; q++)
			{
				if (std::memcmp(s_shadowMem + q * 16, VU1.Mem + q * 16, 16) != 0)
				{
					mem_differs = true;
					if (s_memProducer[q] >= 0)
						s_suspects.push_back(s_memProducer[q]);
				}
			}
			if (!d.Any() && !mem_differs)
			{
				Add(CVerifyConverged, 1);
				VerifyCredit();
			}
			else if (s_followRuns++ < kFollowBudget)
			{
				ShadowRun();
				s_followCompare = true;
				s_kickHash = kHashBasis;
				s_hashing = true;
			}
			else
			{
				s_verify = VerifyIdle;
				s_verifySkipped.clear();
			}
		}
		s_learnCall = p.learned < 64 || (s_epoch & 3) == 0 || s_verify != VerifyIdle;
		if (s_learnCall)
			Capture(s_call.pre);
		if (s_call.memSample)
		{
			if (s_memPrevValid)
				for (u32 q = 0; q < 1024; q++)
					if (std::memcmp(s_memPrevPost + q * 16, VU1.Mem + q * 16, 16) != 0)
						s_vifMask[q >> 6] |= u64(1) << (q & 63);
			std::memcpy(s_memBefore, VU1.Mem, sizeof(s_memBefore));
			s_kickMask.fill(0);
		}
		s_call.t0 = GetCPUTicks();
		Add(CHookTicks, s_call.t0 - h0);
		return false;
	}

	void EndExecute()
	{
		if (!s_call.active)
			return;
		const u64 t1 = GetCPUTicks();
		s_call.active = false;
		Prog& p = s_progs[s_call.prog];
		const u64 ticks = t1 - s_call.t0;
		p.calls++;
		p.ticks += ticks;
		p.cycles += VU1.cycle;
		p.lastCycles = static_cast<u32>(VU1.cycle);

		const u32 end_tpc = VU1.VI[REG_TPC].UL;
		if (p.calls == 1)
			p.endTPC = end_tpc;
		else if (end_tpc != p.endTPC)
			p.bad |= BadEndVaries;
#if defined(NW_NOJIT_MTVU_INTERPRETER) && NW_NOJIT_MTVU_INTERPRETER
		if (vu1Thread.interpreterRunning)
			p.bad |= BadEnd;
#endif
		if (VU1.xgkickenable)
			p.bad |= BadInFlight;
		if (s_call.kicks != 0)
			p.kickCalls++;
		p.bad |= s_call.kickBad;
		if (s_learnCall)
		{
			Snap post;
			Capture(post);
			Learn(p, s_call.pre, post);
		}

		if (s_call.memSample)
		{
			p.memSamples++;
			for (u32 q = 0; q < 1024; q++)
			{
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
				if (std::memcmp(s_memBefore + q * 16, VU1.Mem + q * 16, 16) != 0)
				{
					if (!((s_vuWritten[q >> 6].load(std::memory_order_relaxed) >> (q & 63)) & 1))
						s_vuWritten[q >> 6].fetch_or(u64(1) << (q & 63), std::memory_order_relaxed);
					if (!((s_kickMask[q >> 6] >> (q & 63)) & 1))
					{
						p.sideMask[q >> 6] |= u64(1) << (q & 63);
						p.sideThisEpoch = true;
					}
				}
#else
				if (std::memcmp(s_memBefore + q * 16, VU1.Mem + q * 16, 16) != 0 && !((s_kickMask[q >> 6] >> (q & 63)) & 1))
				{
					p.sideMask[q >> 6] |= u64(1) << (q & 63);
					p.sideThisEpoch = true;
				}
#endif
			}
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
			s_vuWrittenSamples.fetch_add(1, std::memory_order_relaxed);
#endif
			std::memcpy(s_memPrevPost, VU1.Mem, sizeof(s_memPrevPost));
			s_memPrevValid = true;
		}

		if (s_verify != VerifyIdle)
		{
			if (s_verifyCandidate)
				for (u32 q = 0; q < 1024; q++)
					if (std::memcmp(s_memBefore + q * 16, VU1.Mem + q * 16, 16) != 0)
						s_memProducer[q] = s_call.prog;
			if (s_followCompare)
			{
				s_hashing = false;
				if (s_kickHash != s_shadowKickHash)
				{
					std::sort(s_suspects.begin(), s_suspects.end());
					s_suspects.erase(std::unique(s_suspects.begin(), s_suspects.end()), s_suspects.end());
					for (s32 sp : s_suspects)
					{
						s_progs[sp].bad |= BadShadow;
						Add(CShadowBlames, 1);
					}
					s_followBlamed = true;
				}
				s_followCompare = false;
			}
			std::memcpy(s_realPost, VU1.Mem, sizeof(s_realPost));
			s_realPostValid = true;
		}
		const Reason reason = ReasonOf(p);
		if (!s_engageRequest && s_simSkip && reason >= RsRegisters)
			PlanSkipped(s_call.prog);
		else
			PlanRun(s_call.prog);

		if (!s_skipEpoch)
			s_realEpochTicks += ticks;
		Add(CCalls, 1);
		Add(CTicks, ticks);
		Add(CCycles, VU1.cycle);
		Add(static_cast<Counter>(CReasonTicks + reason), ticks);
		Add(static_cast<Counter>(CReasonCycles + reason), VU1.cycle);
		Add(static_cast<Counter>(CReasonCalls + reason), 1);
		Add(CHookTicks, GetCPUTicks() - t1);
	}

	void OnKickTag(u32 flg)
	{
		if (!s_call.active)
			return;
		s_call.kicks++;
		if (flg == 2)
			s_call.kickBad |= BadTransfer;
	}

	void OnKickAD(u32 reg)
	{
		if (!s_call.active)
			return;
		if (reg >= 0x60 && reg <= 0x62)
			s_call.kickBad |= BadPrivileged;
		else if (reg >= 0x50 && reg <= 0x53)
			s_call.kickBad |= BadTransfer;
	}

	void OnKickRange(u32 addr, u32 bytes)
	{
		if (s_hashing)
		{
			for (u32 a = 0; a < bytes; a += 8)
			{
				u64 v;
				std::memcpy(&v, VU1.Mem + ((addr + a) & 0x3ff8), 8);
				s_kickHash = (s_kickHash ^ v) * 1099511628211ull;
			}
		}
		if (!s_call.active || !s_call.memSample)
			return;
		for (u32 a = 0; a < bytes; a += 16)
		{
			const u32 q = ((addr + a) & 0x3fff) >> 4;
			s_kickMask[q >> 6] |= u64(1) << (q & 63);
			s_frameKickMask[q >> 6] |= u64(1) << (q & 63);
		}
	}

	u32 TakePacketFlags()
	{
		if (s_mode == ModeOff)
			return 0;
		const u32 flags = 0x100u | (s_engageRequest ? 1u : 0u) | (s_skipEpoch ? 2u : 0u) | (s_epochStart ? 4u : 0u);
		s_epochStart = false;
		return flags;
	}

	static void TakeGSReset()
	{
		if (s_gsResetRequest.exchange(0, std::memory_order_relaxed))
		{
			s_gs_engaged = false;
			s_gs_skip = false;
			s_gs_fbp_skip.fill(0);
			s_gs_fbp_gen.fill(s_gs_gen);
			s_gs_heldRun = 0;
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
			s_gs_fbp_vuskip.fill(0);
			ResetGSDraws();
#endif
		}
	}

	void OnPacketGS(u32 flags)
	{
		TakeGSReset();
		if (!(flags & 0x100u))
			return;
		s_gs_vsyncsSincePacket = 0;
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
		if (s_gsx_cadence)
		{
			s_gs_skip = (flags & 2) != 0;
			s_gsx_vuSkipped |= s_gs_skip;
			return;
		}
#endif
		s_gs_engaged = flags & 1;
		if (flags & 4)
			s_gs_gen++;
		s_gs_skip = (flags & 2) != 0;
	}

	void NoteDrawGS(u32 fbp)
	{
		fbp &= 511;
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
		s_gs_fbp_skip[fbp] = (s_gsx_cadence ? s_gsx_skip : s_gs_skip) ? 1 : 0;
		s_gs_fbp_vuskip[fbp] = s_gs_skip ? 1 : 0;
#else
		s_gs_fbp_skip[fbp] = s_gs_skip ? 1 : 0;
#endif
		s_gs_fbp_gen[fbp] = s_gs_gen;
	}

	void NoteDisplayGS(bool changed)
	{
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
		if (changed && s_gsx_cadence && s_gsx_feedback)
		{
			s_gsx_heldChanges = s_gsx_heldNow ? s_gsx_heldChanges + 1 : 0;
			if (s_gsx_heldChanges >= 4 && !s_gsFeedbackRefused.load(std::memory_order_relaxed))
			{
				s_gsFeedbackRefused.store(1, std::memory_order_relaxed);
				Add(CGsRefused, 1);
			}
		}
		s_gsx_heldNow = false;
#endif
		s_gs_changeRatio += ((changed ? 1.0 : 0.0) - s_gs_changeRatio) * 0.02;
		s_pictureEveryVsync.store(s_gs_changeRatio >= 0.8 ? 1 : 0, std::memory_order_relaxed);
	}

	void NoteTextureGS(u32 tbp0)
	{
		if (!s_gs_engaged || s_gs_skip)
			return;
		const u32 page = (tbp0 >> 5) & 511;
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
		std::array<u8, 512>& marks = s_gsx_cadence ? s_gs_fbp_vuskip : s_gs_fbp_skip;
#else
		std::array<u8, 512>& marks = s_gs_fbp_skip;
#endif
		if (marks[page] && s_gs_gen - s_gs_fbp_gen[page] <= 2 && !(s_gsx_cadence && s_gsx_feedback))
		{
			marks[page] = 0;
			s_gsFallback.store(1, std::memory_order_relaxed);
			Add(CTexFallbacks, 1);
		}
	}

	bool HoldDisplayGS(u32 pmode, u32 fbp1, u32 fbp2)
	{
		TakeGSReset();
		if (++s_gs_vsyncsSincePacket > 8)
			s_gs_engaged = false;
		if (!s_gs_engaged)
		{
			s_gs_heldRun = 0;
			return false;
		}
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
		const bool marks = !(s_gsx_cadence && s_gsx_feedback && g_gsDrawChecks);
#else
		constexpr bool marks = true;
#endif
		bool hold = false;
		const u32 fbps[2] = {fbp1 & 511, fbp2 & 511};
		for (int i = 0; i < 2; i++)
		{
			if (!(pmode & (1u << i)))
				continue;
			if ((marks && s_gs_fbp_skip[fbps[i]]) || s_gs_gen - s_gs_fbp_gen[fbps[i]] >= 3)
				hold = true;
		}
		if (hold && s_gs_heldRun >= 3)
			hold = false;
		s_gs_heldRun = hold ? s_gs_heldRun + 1 : 0;
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
		s_gsx_heldNow = hold;
#endif
		if (hold)
			Add(CHeld, 1);
		return hold;
	}

#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
	void OnVsyncGS(u32 word)
	{
		TakeGSReset();
		s_gsx_paced = (word & (VwValid | VwPaced)) == (VwValid | VwPaced);
		const bool cadence = (word & (VwValid | VwCadence)) == (VwValid | VwCadence);
		if (!cadence)
		{
			if (s_gsx_cadence)
			{
				ResetGSDraws();
				s_gs_engaged = false;
			}
			s_gsx_cadence = false;
			s_gsx_mergeSkip = false;
			g_gsDrawChecks = false;
			return;
		}
		if (!s_gsx_cadence)
			ResetGSDraws();
		s_gsx_cadence = true;
		s_gs_engaged = (word & VwEngaged) != 0;
		s_gs_vsyncsSincePacket = 0;
		g_gsDrawChecks = (word & VwGsDraws) != 0;
		s_gsx_mergeSkip = g_gsDrawChecks;
		s_gsx_saver = (word & VwSaver) != 0;
		s_gsx_feedback = (word & VwFeedback) != 0;
		s_gsx_vsyncsInFrame++;
		if (!(word & VwBoundary))
			return;
		if (s_gsx_vsyncsInFrame == s_gsx_lastSpacing && s_gsx_vsyncsInFrame <= 4)
			s_gsx_frameVsyncs = s_gsx_vsyncsInFrame;
		s_gsx_lastSpacing = s_gsx_vsyncsInFrame;
		s_gsx_vsyncsInFrame = 0;
		const bool was_skip = s_gsx_skip;
		for (auto it = s_gsx_targets.begin(); it != s_gsx_targets.end();)
		{
			TargetUse& use = it->second;
			if (was_skip && !use.now && Regular(use.history))
				s_gsx_dropped.Add(use.span);
			use.history = static_cast<u16>((use.history << 1) | (use.now ? 1 : 0));
			use.now = false;
			it = use.history ? std::next(it) : s_gsx_targets.erase(it);
		}
		if (was_skip && s_gsx_vuSkipped)
			s_gsx_dropped.Or(s_gsx_keptNow);
		s_gsx_keptNow.Clear();
		s_gsx_vuSkipped = false;
		s_gsx_writtenBefore = s_gsx_writtenNow;
		s_gsx_writtenNow.Clear();
		s_gsx_droppableBefore = s_gsx_droppableNow;
		s_gsx_droppableNow.Clear();
		s_gsx_sinceSkip = was_skip ? 0 : s_gsx_sinceSkip + 1;
		if (s_gsx_sinceSkip > 3)
			s_gsx_dropped.Clear();
		const bool observe = (word & VwObserve) != 0;
		if (s_gsx_observe && !observe)
		{
			s_gsReadsPrevious.store(s_gsx_readsPrevious ? 1 : 0, std::memory_order_relaxed);
			s_gsx_readsPrevious = false;
		}
		s_gsx_observe = observe;
		s_gsx_relax = (word & VwRelax) != 0;
		if (s_gsx_relax && s_gsx_protect.Any() && s_gsx_frames - s_gsx_lastFeedback > 1800)
			s_gsx_protect.Clear();
		s_gsx_frames++;
		s_gs_gen++;
		s_gs_skip = false;
		s_gsx_skip = (word & VwSkip) != 0;
		s_gsx_drop = s_gsx_skip && g_gsDrawChecks && !(word & VwCooldown) && s_gsx_frames >= 10;
		Add(CGsEpochs, 1);
		if (s_gsx_skip)
			Add(CGsSkipEpochs, 1);
		if (s_gsx_drop)
			Add(CGsDropEpochs, 1);
	}

	namespace
	{
		static void ReadLeftOut(const PageSet& read, const PageSet& written, Counter counter)
		{
			if (s_gsx_feedback)
			{
				s_gsx_dropped.Remove(written);
				Add(CGsAccepted, 1);
				return;
			}
			s_gsx_protect.Or(read.And(s_gsx_dropped));
			s_gsx_dropped.Or(written);
			s_gsx_lastFeedback = s_gsx_frames;
			s_gsFeedback.store(1, std::memory_order_relaxed);
			Add(counter, 1);
		}

		static void NoteRead(const PageSet& read)
		{
			if (!s_gsx_observe || s_gsx_readsPrevious)
				return;
			PageSet previous = read.And(s_gsx_droppableBefore);
			previous.Remove(s_gsx_writtenNow);
			if (previous.Any())
			{
				s_gsx_readsPrevious = true;
				Add(CGsCrossReads, 1);
			}
		}
	}

	bool DropDrawGS(const DrawPages& pages)
	{
		PageSet targets = Pages(pages.frame);
		targets.Add(pages.depth);
		const PageSet texture = Pages(pages.texture);
		Add(CGsDraws, 1);
		auto regular = [](u32 key, PageSpan span) {
			if (!key)
				return true;
			TargetUse& use = s_gsx_targets[key];
			use.now = true;
			use.span = span;
			return Regular(use.history);
		};
		const bool frame_regular = regular(pages.frameKey, pages.frame);
		const bool depth_regular = regular(pages.depthKey, pages.depth);
		NoteRead(texture);
		s_gsx_writtenNow.Or(targets);
		const bool droppable = targets.Any() && frame_regular && depth_regular && !targets.Intersects(s_gsx_protect) &&
			!targets.Intersects(s_gsx_readback);
		if (droppable)
			s_gsx_droppableNow.Or(targets);
		if (s_gsx_drop && droppable)
		{
			s_gsx_dropped.Or(targets);
			if (pages.frameKey)
				s_gs_fbp_vuskip[(pages.frameKey >> 1) & 511] = 0;
			Add(CGsDropped, 1);
			return true;
		}
		if (texture.Intersects(s_gsx_dropped))
			ReadLeftOut(texture, targets, s_gsx_skip ? CGsStale : CGsFeedback);
		else
			s_gsx_dropped.Remove(targets);
		if (s_gsx_drop)
		{
			s_gsx_keptNow.Or(targets);
			Add(CGsKept, 1);
		}
		return false;
	}

	void NoteUploadGS(PageSpan dest)
	{
		const PageSet to = Pages(dest);
		s_gsx_writtenNow.Or(to);
		s_gsx_dropped.Remove(to);
		if (s_gsx_drop)
			s_gsx_keptNow.Or(to);
	}

	void NoteMoveGS(PageSpan src, PageSpan dest)
	{
		const PageSet from = Pages(src);
		const PageSet to = Pages(dest);
		NoteRead(from);
		s_gsx_writtenNow.Or(to);
		if (from.Intersects(s_gsx_dropped))
			ReadLeftOut(from, to, CGsCopies);
		else
			s_gsx_dropped.Remove(to);
		if (s_gsx_drop)
			s_gsx_keptNow.Or(to);
	}

	void NoteReadbackGS(PageSpan src)
	{
		const PageSet from = Pages(src);
		if (from.Intersects(s_gsx_dropped))
		{
			s_gsFeedback.store(1, std::memory_order_relaxed);
			Add(CGsReadbacks, 1);
		}
		s_gsx_readback.Or(from);
	}

	bool HoldTaintedGS(PageSpan a, PageSpan b)
	{
		if (!s_gsx_cadence || !g_gsDrawChecks || (s_gsx_skip && !s_gsx_feedback))
			return false;
		PageSet shown = Pages(a);
		shown.Add(b);
		if (!shown.Intersects(s_gsx_dropped))
			return false;
		if (s_gsx_feedback && shown.And(s_gsx_dropped).Count() * 2 < shown.Count())
			return false;
		Add(CGsTaintHolds, 1);
		s_gsx_heldNow = true;
		return true;
	}

	bool HoldSkipsMergeGS()
	{
		if (!s_gsx_mergeSkip)
			return false;
		Add(CGsMergeSkips, 1);
		return true;
	}

	bool PacedFrameGenGS()
	{
		return s_gsx_paced;
	}

	u32 SaverFrameVsyncsGS()
	{
		return s_gsx_cadence && s_gsx_saver ? s_gsx_frameVsyncs : 0;
	}

	bool ReadsPreviousFrame()
	{
		return s_gsReadsPrevious.load(std::memory_order_relaxed) != 0;
	}

	bool FeedbackRefused()
	{
		return s_gsFeedbackRefused.load(std::memory_order_relaxed) != 0;
	}
#endif

	void Report(u64 from, u64 to)
	{
		static std::array<u64, CCount> prev{};
		std::array<u64, CCount> now;
		for (u32 i = 0; i < CCount; i++)
			now[i] = s_counters[i].load(std::memory_order_relaxed);
		std::array<u64, CCount> d;
		for (u32 i = 0; i < CCount; i++)
			d[i] = now[i] - prev[i];
		prev = now;
		if (!g_active.load(std::memory_order_relaxed) && d[CCalls] == 0)
			return;
		const double frames = static_cast<double>(std::max<u64>(1, to - from));
		const double tick_ms = 1000.0 / static_cast<double>(GetTickFrequency());
		const double ticks = static_cast<double>(std::max<u64>(1, d[CTicks]));
		const double cycles = static_cast<double>(std::max<u64>(1, d[CCycles]));
		auto share = [&](u32 lo) {
			u64 t = 0;
			for (u32 r = lo; r < RsCount; r++)
				t += d[CReasonTicks + r];
			return t / ticks;
		};
		auto cshare = [&](u32 lo) {
			u64 t = 0;
			for (u32 r = lo; r < RsCount; r++)
				t += d[CReasonCycles + r];
			return t / cycles;
		};
		NW_DIAG_LINE("@@NW_HALF_RENDER@@ from=%llu to=%llu mode=%u flips_per_vi=%.2f epochs=%llu calls_per_vi=%.1f vu_ms_per_vi=%.3f "
						"hook_ms_per_vi=%.3f s_struct=%.3f s_reg=%.3f s_mem=%.3f c_struct=%.3f c_reg=%.3f c_mem=%.3f analyses=%llu "
						"micro_changes=%llu conflicts=%llu ee_vu1_data=%llu ee_vu1_micro=%llu ee_vu1_regs=%llu gs_readbacks=%llu ipu=%llu tex_fallbacks=%llu",
			static_cast<unsigned long long>(from), static_cast<unsigned long long>(to), s_ee_mode,
			d[CVsyncs] ? static_cast<double>(d[CFlips]) / d[CVsyncs] : 0.0, static_cast<unsigned long long>(d[CEpochs]),
			d[CCalls] / frames, d[CTicks] * tick_ms / frames, d[CHookTicks] * tick_ms / frames,
			share(RsRegisters), share(RsMemory), share(RsOk), cshare(RsRegisters), cshare(RsMemory), cshare(RsOk),
			static_cast<unsigned long long>(d[CAnalyses]), static_cast<unsigned long long>(d[CMicroChanges]),
			static_cast<unsigned long long>(d[CConflicts]), static_cast<unsigned long long>(d[CEERead + ReadVU1Data]),
			static_cast<unsigned long long>(d[CEERead + ReadVU1Micro]), static_cast<unsigned long long>(d[CEERead + ReadVU1Registers]),
			static_cast<unsigned long long>(d[CEERead + ReadGSFifo]), static_cast<unsigned long long>(d[CEERead + ReadIPU]),
			static_cast<unsigned long long>(d[CTexFallbacks]));
		std::string reasons;
		for (u32 r = 0; r < RsCount; r++)
		{
			char buf[64];
			std::snprintf(buf, sizeof(buf), " %s=%.3f/%.1f", s_reason_names[r], d[CReasonTicks + r] / ticks, d[CReasonCalls + r] / frames);
			reasons += buf;
		}
		NW_DIAG_LINE("@@NW_HALF_RENDER_SKIP@@ to=%llu engaged_vsyncs=%llu skip_epochs=%llu real_epochs=%llu skipped_per_vi=%.1f "
						"skipped_ms_per_vi=%.3f held=%llu live_conflicts=%llu full_frame_ms=%.2f",
			static_cast<unsigned long long>(to), static_cast<unsigned long long>(d[CEngagedVsyncs]),
			static_cast<unsigned long long>(d[CSkipEpochs]), static_cast<unsigned long long>(d[CRealEpochs]), d[CSkipped] / frames,
			d[CSkippedTicks] * tick_ms / frames, static_cast<unsigned long long>(d[CHeld]),
			static_cast<unsigned long long>(d[CLiveConflicts]), s_realEpochMs100.load(std::memory_order_relaxed) / 100.0);
		NW_DIAG_LINE("@@NW_HALF_RENDER_VERIFY@@ to=%llu pairs=%llu converged=%llu shadow_runs=%llu blames=%llu credits=%llu dormant=%llu",
			static_cast<unsigned long long>(to), static_cast<unsigned long long>(d[CVerifyPairs]),
			static_cast<unsigned long long>(d[CVerifyConverged]), static_cast<unsigned long long>(d[CShadowRuns]),
			static_cast<unsigned long long>(d[CShadowBlames]), static_cast<unsigned long long>(d[CVerifyCredits]),
			static_cast<unsigned long long>(d[CDormant]));
		NW_DIAG_LINE("@@NW_HALF_RENDER_REASONS@@ to=%llu unit=tick_share/calls_per_vi%s", static_cast<unsigned long long>(to), reasons.c_str());
#if defined(NW_HALF_RENDER_GS) && NW_HALF_RENDER_GS
		{
			u32 protect = 0;
			for (u64 w : s_gsx_protect.w)
				protect += static_cast<u32>(__builtin_popcountll(w));
			NW_DIAG_LINE("@@NW_HALF_RENDER_GS@@ to=%llu frames=%llu skip_frames=%llu drop_frames=%llu draws_per_vi=%.1f dropped_per_vi=%.1f "
							"kept_per_vi=%.1f feedback=%llu stale=%llu copies=%llu readbacks=%llu merge_skips=%llu protected_pages=%u ee_vu1_reads_outside=%llu cross_reads=%llu taint_holds=%llu reads_previous=%u accepted=%llu refused=%llu",
				static_cast<unsigned long long>(to), static_cast<unsigned long long>(d[CGsEpochs]),
				static_cast<unsigned long long>(d[CGsSkipEpochs]), static_cast<unsigned long long>(d[CGsDropEpochs]),
				d[CGsDraws] / frames, d[CGsDropped] / frames, d[CGsKept] / frames, static_cast<unsigned long long>(d[CGsFeedback]),
				static_cast<unsigned long long>(d[CGsStale]), static_cast<unsigned long long>(d[CGsCopies]),
				static_cast<unsigned long long>(d[CGsReadbacks]), static_cast<unsigned long long>(d[CGsMergeSkips]), protect,
				static_cast<unsigned long long>(d[CEEReadsOutside]), static_cast<unsigned long long>(d[CGsCrossReads]),
				static_cast<unsigned long long>(d[CGsTaintHolds]), s_gsReadsPrevious.load(std::memory_order_relaxed),
				static_cast<unsigned long long>(d[CGsAccepted]), static_cast<unsigned long long>(d[CGsRefused]));
		}
#endif
		std::lock_guard lock(s_summary_mutex);
		NW_DIAG_LINE("@@NW_HALF_RENDER_HEAD@@ to=%llu programs=%llu head=%x spacing_cv=%.3f frames_per_vsync=%.2f", static_cast<unsigned long long>(to),
			static_cast<unsigned long long>(s_summaryProgs), s_summaryHead, s_summaryHeadRatio,
			s_headPerVsync100.load(std::memory_order_relaxed) / 100.0);
		for (size_t i = 0; i < s_summary.size(); i++)
		{
			const ProgSummary& s = s_summary[i];
			NW_DIAG_LINE("@@NW_HALF_RENDER_PROG@@ to=%llu rank=%zu entry=%03x via=%04x hash=%08x share=%.3f calls_per_epoch=%.2f presence=%.2f "
							"once=%.2f reason=%s bad=%02x live=%u changed=%u pairs=%u jr_unknown=%d side_qw=%u side_range=%03x-%03x spacing=%.0f/%.2f/%.2f per_vsync=%.0f",
				static_cast<unsigned long long>(to), i + 1, s.entry, s.dispatch, static_cast<u32>(s.hash), s.ticksShare, s.callsPerEpoch, s.presence,
				s.once, s_reason_names[s.reason], s.bad, s.live, s.changed, s.pairs, s.unknownJump ? 1 : 0, s.sideCount, s.sideLo, s.sideHi,
				s.ivMean, s.ivCv, s.ivMinRatio, s_callsPerVsync);
		}
	}
}
#endif
