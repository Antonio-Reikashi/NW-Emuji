// Copyright 2026 NW-Emuji contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Core/PowerPC/CachedInterpreter/CachedInterpreter.h"

#if NW_CI_FP

#include <array>
#include <bit>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <random>
#include <unordered_map>

#include "Common/CPUDetect.h"
#include "Common/FPURoundMode.h"
#include "Common/FloatUtils.h"
#include "Core/PowerPC/Gekko.h"
#include "Core/PowerPC/Interpreter/Interpreter.h"
#include "Core/PowerPC/Interpreter/Interpreter_FPUtils.h"
#include "Core/PowerPC/PowerPC.h"
#include "Core/System.h"

bool g_nw_fp_enabled = [] {
  if (const char* e = getenv("NW_FP"))
    return e[0] == '1';
  return true;
}();

#if NW_CI_FP_CONFIG
bool g_nw_fprf = true, g_nw_fp_exceptions = true, g_nw_fp_div_exceptions = true;
void NWSetFPConfig(bool fprf, bool exceptions, bool div_exceptions)
{
  static const bool full = [] {
    const char* e = getenv("NW_FPCFG");
    return e && e[0] == '0';
  }();
  if (full)
    fprf = exceptions = div_exceptions = true;
  g_nw_fprf = fprf;
  g_nw_fp_exceptions = exceptions;
  g_nw_fp_div_exceptions = div_exceptions;
}
#endif

namespace
{
using PowerPC::PowerPCState;
#if !NW_CI_SPECIALIZED && !NW_CI_DIRECT
constexpr s32 kSlot = sizeof(void*);
#endif

struct FpOp
{
  u8 d, a, b, c;
  u32 pad;
};

namespace fpdyn
{
inline void NWFPRFSingle(PowerPCState& ps, float fvalue)
{
#if NW_CI_FP_CONFIG
  if (!g_nw_fprf)
    return;
#endif
  const u32 ivalue = std::bit_cast<u32>(fvalue);
  const u32 sign = ivalue & Common::FLOAT_SIGN;
  const u32 exp = ivalue & Common::FLOAT_EXP;
  if (exp > Common::FLOAT_ZERO && exp < Common::FLOAT_EXP) [[likely]]
  {
    ps.fpscr.FPRF = sign ? Common::PPC_FPCLASS_NN : Common::PPC_FPCLASS_PN;
    return;
  }
  ps.fpscr.FPRF = Common::ClassifyFloat(fvalue);
}
inline void NWFPRFDouble(PowerPCState& ps, double dvalue)
{
#if NW_CI_FP_CONFIG
  if (!g_nw_fprf)
    return;
#endif
  const u64 ivalue = std::bit_cast<u64>(dvalue);
  const u64 sign = ivalue & Common::DOUBLE_SIGN;
  const u64 exp = ivalue & Common::DOUBLE_EXP;
  if (exp > Common::DOUBLE_ZERO && exp < Common::DOUBLE_EXP) [[likely]]
  {
    ps.fpscr.FPRF = sign ? Common::PPC_FPCLASS_NN : Common::PPC_FPCLASS_PN;
    return;
  }
  ps.fpscr.FPRF = Common::ClassifyDouble(dvalue);
}

inline void NWSetFPException(PowerPCState& ps, u32 mask)
{
#if NW_CI_FP_CONFIG
  if (!(g_nw_fp_exceptions || (mask == FPSCR_ZX && g_nw_fp_div_exceptions)))
    return;
#endif
  SetFPException(ps, mask);
}
inline void NWClearFIFR(PowerPCState& ps)
{
#if NW_CI_FP_CONFIG
  if (!g_nw_fp_exceptions && !g_nw_fp_div_exceptions)
    return;
#endif
  ps.fpscr.ClearFIFR();
}
inline void NWClearFI(PowerPCState& ps)
{
#if NW_CI_FP_CONFIG
  if (!g_nw_fp_exceptions)
    return;
#endif
  ps.fpscr.FI = 0;
}
inline void NWSetFI(PowerPCState& ps, u32 fi)
{
#if NW_CI_FP_CONFIG
  if (!g_nw_fp_exceptions)
    return;
#endif
  if (fi != 0)
    SetFPException(ps, FPSCR_XX);
  ps.fpscr.FI = fi;
}
inline void NWSetFR(PowerPCState& ps, u32 fr)
{
#if NW_CI_FP_CONFIG
  if (!g_nw_fp_exceptions)
    return;
#endif
  ps.fpscr.FR = fr;
}
inline void NWClearFR(PowerPCState& ps)
{
#if NW_CI_FP_CONFIG
  if (!g_nw_fp_exceptions)
    return;
#endif
  ps.fpscr.FR = 0;
}

inline float NWForceSingle(const UReg_FPSCR& fpscr, double value)
{
  return ForceSingle(fpscr, value);
}
inline double NWForceDouble(const UReg_FPSCR& fpscr, double value)
{
  return ForceDouble(fpscr, value);
}
inline FPResult NWNI_add(PowerPCState& ps, double a, double b)
{
  return NI_add(ps, a, b);
}
inline FPResult NWNI_sub(PowerPCState& ps, double a, double b)
{
  return NI_sub(ps, a, b);
}
inline FPResult NWNI_mul(PowerPCState& ps, double a, double b)
{
  return NI_mul(ps, a, b);
}
inline FPResult NWNI_div(PowerPCState& ps, double a, double b)
{
  return NI_div(ps, a, b);
}
template <bool single>
inline FPResult NWNI_madd(PowerPCState& ps, double a, double c, double b)
{
  return NI_madd<single>(ps, a, c, b);
}
template <bool single>
inline FPResult NWNI_msub(PowerPCState& ps, double a, double c, double b)
{
  return NI_msub<single>(ps, a, c, b);
}

#include "Core/PowerPC/CachedInterpreter/CachedInterpreter_NWFP.inc"
}

#if NW_CI_FP_CONFIG
namespace fpfast
{
inline void NWFPRFSingle(PowerPCState&, float)
{
}
inline void NWFPRFDouble(PowerPCState&, double)
{
}
inline void NWSetFPException(PowerPCState&, u32)
{
}
inline void NWClearFIFR(PowerPCState&)
{
}
inline void NWClearFI(PowerPCState&)
{
}
inline void NWSetFI(PowerPCState&, u32)
{
}
inline void NWSetFR(PowerPCState&, u32)
{
}
inline void NWClearFR(PowerPCState&)
{
}

inline float NWForceSingle(const UReg_FPSCR& fpscr, double value)
{
  if (!fpscr.NI) [[likely]]
    return static_cast<float>(value);

  constexpr u64 smallest_normal_single = 0x3810000000000000;
  const u64 value_without_sign =
      std::bit_cast<u64>(value) & (Common::DOUBLE_EXP | Common::DOUBLE_FRAC);

  if (value_without_sign < smallest_normal_single)
  {
    const u64 flushed_double = std::bit_cast<u64>(value) & Common::DOUBLE_SIGN;
    const u32 flushed_single = static_cast<u32>(flushed_double >> 32);
    return std::bit_cast<float>(flushed_single);
  }
  return Common::FlushToZero(static_cast<float>(value));
}
inline double NWForceDouble(const UReg_FPSCR& fpscr, double d)
{
  if (fpscr.NI) [[unlikely]]
    d = Common::FlushToZero(d);
  return d;
}

[[gnu::always_inline]] inline FPResult NWNI_add(PowerPCState& ps, double a, double b)
{
  [[clang::always_inline]] return NI_add(ps, a, b);
}
[[gnu::always_inline]] inline FPResult NWNI_sub(PowerPCState& ps, double a, double b)
{
  [[clang::always_inline]] return NI_sub(ps, a, b);
}
[[gnu::always_inline]] inline FPResult NWNI_mul(PowerPCState& ps, double a, double b)
{
  [[clang::always_inline]] return NI_mul(ps, a, b);
}
[[gnu::always_inline]] inline FPResult NWNI_div(PowerPCState& ps, double a, double b)
{
  [[clang::always_inline]] return NI_div(ps, a, b);
}
template <bool single>
[[gnu::always_inline]] inline FPResult NWNI_madd(PowerPCState& ps, double a, double c, double b)
{
  [[clang::always_inline]] return NI_madd_msub<false, single>(ps, a, c, b);
}
template <bool single>
[[gnu::always_inline]] inline FPResult NWNI_msub(PowerPCState& ps, double a, double c, double b)
{
  [[clang::always_inline]] return NI_madd_msub<true, single>(ps, a, c, b);
}

#include "Core/PowerPC/CachedInterpreter/CachedInterpreter_NWFP.inc"
}
#endif

using namespace fpdyn;

}

bool CachedInterpreter::NWWriteFP(const PPCAnalyst::CodeOp& op)
{
  if (!g_nw_fp_enabled || op.canEndBlock || op.inst.Rc)
    return false;
  using OpFn = void (*)(Interpreter&, UGeckoInstruction);
  using Pair = std::array<AnyCallback, 2>;
  static const std::unordered_map<OpFn, Pair> s_map = [] {
    std::unordered_map<OpFn, Pair> m;
#if NW_CI_THREADED
#define NW_FP_CB(F)                                                                                \
  Pair                                                                                             \
  {                                                                                                \
    std::bit_cast<AnyCallback>(&ThreadedAdapter<CallbackCast(F)>),                                 \
        std::bit_cast<AnyCallback>(&ThreadedAdapter<CallbackCast(NWFpuChecked<F>)>)                \
  }
#else
#define NW_FP_CB(F)                                                                                \
  Pair                                                                                             \
  {                                                                                                \
    AnyCallbackCast(CallbackCast(F)), nullptr                                                      \
  }
#endif
#define NW_FP_REG(name) m[&Interpreter::name] = NW_FP_CB(fpdyn::NWFp_##name);
    NW_FP_OPS(NW_FP_REG)
#undef NW_FP_REG
    return m;
  }();
  const std::unordered_map<OpFn, Pair>* map = &s_map;
#if NW_CI_FP_CONFIG
  static const std::unordered_map<OpFn, Pair> s_map_fast = [] {
    std::unordered_map<OpFn, Pair> m;
#define NW_FP_REG(name) m[&Interpreter::name] = NW_FP_CB(fpfast::NWFp_##name);
    NW_FP_OPS(NW_FP_REG)
#undef NW_FP_REG
    return m;
  }();
  static const bool fast_enabled = [] {
    const char* e = getenv("NW_FPFAST");
    return !(e && e[0] == '0');
  }();
  if (fast_enabled && !g_nw_fprf && !g_nw_fp_exceptions && !g_nw_fp_div_exceptions &&
      Common::FPU::IsSoftwareNonIEEE())
  {
    map = &s_map_fast;
  }
#endif
#undef NW_FP_CB
  const auto it = map->find(Interpreter::GetInterpreterOp(op.inst));
  if (it == map->end())
    return false;
  const UGeckoInstruction inst = op.inst;
  const FpOp operands{u8(inst.FD), u8(inst.FA), u8(inst.FB), u8(inst.FC), 0};
#if NW_CI_THREADED
  if (m_nw_fpu_check.start != nullptr && m_nw_fpu_check.end == GetCodePtr() && !HasWriteFailed())
  {
    alignas(8) u8 buffer[sizeof(CheckHaltOperands) + sizeof(FpOp)];
    std::memcpy(buffer, m_nw_fpu_check.start + sizeof(AnyCallback), sizeof(CheckHaltOperands));
    std::memcpy(buffer + sizeof(CheckHaltOperands), &operands, sizeof(FpOp));
    RewindTo(m_nw_fpu_check.start);
    m_nw_fpu_check = {};
    WriteRawBytesT(std::bit_cast<TCallback>(it->second[1]), buffer, sizeof(buffer));
    return true;
  }
#endif
  m_nw_fpu_check = {};
  WriteRawT(std::bit_cast<TCallback>(it->second[0]), operands);
  return true;
}

int NWFPSelfTest(u64 iterations, u64 seed)
{
  auto& system = Core::System::GetInstance();
  Interpreter& interp = system.GetInterpreter();
  PowerPCState& ps = system.GetPPCState();
  std::mt19937_64 rng(seed);

  const std::vector<u64> edges = {
      0x0000000000000000, 0x8000000000000000, 0x0000000000000001, 0x800FFFFFFFFFFFFF,
      0x000FFFFFFFFFFFFF, 0x3810000000000000, 0x380FFFFFFFFFFFFF, 0x36A0000000000000,
      0xB6A0000000000000, 0x3690000000000000, 0x7FF0000000000000, 0xFFF0000000000000,
      0x7FF8000000000000, 0xFFF8000000000001, 0x7FF0000000000001, 0x7FF4000000000000,
      0xFFF0000012345678, 0x7FEFFFFFFFFFFFFF, 0x47EFFFFFE0000000, 0x47EFFFFFF0000000,
      0x47F0000000000000, 0x3FF0000000000000, 0xBFF0000000000000, 0x3FF0000010000000,
      0x3FF0000030000000, 0x3FF000000FFFFFFF, 0x3FF0000008000000, 0x4049000000000000,
      0xBF91199870000000, 0x3B638E5400000000, 0x3FE5555555555555, 0x400921FB54442D18,
      0x3E70000000000000, 0xC7EFFFFFE0000000, 0x0010000000000000, 0x8010000000000000};
  auto pick = [&]() -> u64 {
    switch (rng() % 6)
    {
    case 0:
    case 1:
      return edges[rng() % edges.size()];
    case 2:
    {
      const u32 f = u32(rng());
      return std::bit_cast<u64>(double(std::bit_cast<float>(f)));
    }
    case 3:
    {
      const float f = std::ldexp(float(s32(rng() % 2000001) - 1000000) / 1000.0f, int(rng() % 40) - 20);
      return std::bit_cast<u64>(double(f));
    }
    case 4:
    {
      const u32 f = u32(rng());
      return std::bit_cast<u64>(double(std::bit_cast<float>(f))) | (rng() % 2 ? 0x10000000 : 0x8000000);
    }
    default:
      return rng();
    }
  };

  struct Snap
  {
    std::array<u64, 64> ps;
    u32 fpscr, cr, exc;
  };
  auto snap = [&]() {
    Snap s{};
    for (int i = 0; i < 32; i++)
    {
      s.ps[2 * i] = ps.ps[i].PS0AsU64();
      s.ps[2 * i + 1] = ps.ps[i].PS1AsU64();
    }
    s.fpscr = ps.fpscr.Hex;
    s.cr = ps.cr.Get();
    s.exc = ps.Exceptions;
    return s;
  };
  auto restore = [&](const Snap& s) {
    for (int i = 0; i < 32; i++)
      ps.ps[i].SetBoth(s.ps[2 * i], s.ps[2 * i + 1]);
    ps.fpscr.Hex = s.fpscr;
    ps.cr.Set(s.cr);
    ps.Exceptions = s.exc;
  };

  struct Entry
  {
    const char* name;
    void (*ref)(Interpreter&, UGeckoInstruction);
    s32 (*mine)(PowerPCState&, const FpOp&);
    s32 (*fast)(PowerPCState&, const FpOp&);
    u64 runs = 0, mismatches = 0, fast_runs = 0, fast_mismatches = 0;
  };
  std::vector<Entry> ops;
#if NW_CI_FP_CONFIG
#define NW_FP_ENTRY(name)                                                                          \
  ops.push_back({#name, &Interpreter::name, &NWFp_##name, &fpfast::NWFp_##name});
#else
#define NW_FP_ENTRY(name) ops.push_back({#name, &Interpreter::name, &NWFp_##name, nullptr});
#endif
  NW_FP_OPS(NW_FP_ENTRY)
#undef NW_FP_ENTRY

  const u32 saved_msr = ps.msr.Hex;
  ps.msr.FE0 = 0;
  ps.msr.FE1 = 0;
  u64 total_mismatch = 0;
  const bool mutate = getenv("NW_FPTEST_MUTATE") != nullptr;
  for (u64 it = 0; it < iterations; it++)
  {
    Entry& e = ops[it % ops.size()];
    for (int i = 0; i < 32; i++)
      ps.ps[i].SetBoth(pick(), pick());
    ps.fpscr.Hex = u32(rng()) & ~FPSCR_ANY_X;
    ps.fpscr.Hex |= u32(rng()) & (rng() % 4 == 0 ? FPSCR_ANY_X : 0);
    ps.fpscr.RN = Common::FPU::RoundMode(rng() % 4);
    ps.fpscr.NI = u32(rng() % 2);
    ps.fpscr.VX = (ps.fpscr.Hex & FPSCR_VX_ANY) != 0;
    ps.fpscr.FEX = ((ps.fpscr.Hex >> 22) & (ps.fpscr.Hex & FPSCR_ANY_E)) != 0;
    ps.cr.Set(u32(rng()));
    ps.Exceptions = 0;
    Common::FPU::SetSIMDMode(Common::FPU::RoundMode(ps.fpscr.RN), ps.fpscr.NI);

    UGeckoInstruction inst{};
    const FpOp o{u8(rng() % 32), u8(rng() % 32), u8(rng() % 32), u8(rng() % 32), 0};
    inst.FD = o.d;
    inst.FA = o.a;
    inst.FB = o.b;
    inst.FC = o.c;
    inst.Rc = 0;

    const Snap before = snap();
    e.ref(interp, inst);
    const Snap ref = snap();
    restore(before);
    e.mine(ps, o);
    if (mutate)
      ps.fpscr.Hex ^= 1u << 17;
    const Snap got = snap();
    e.runs++;
    if (ref.ps != got.ps || ref.fpscr != got.fpscr || ref.cr != got.cr || ref.exc != got.exc)
    {
      e.mismatches++;
      if (total_mismatch++ < 20)
      {
        fprintf(stdout,
                "NWFPTEST MISMATCH %s d=%u a=%u b=%u c=%u fpscr_in=%08x ref_fpscr=%08x got_fpscr=%08x "
                "ref_d=%016llx/%016llx got_d=%016llx/%016llx\n",
                e.name, o.d, o.a, o.b, o.c, before.fpscr, ref.fpscr, got.fpscr,
                (unsigned long long)ref.ps[2 * o.d], (unsigned long long)ref.ps[2 * o.d + 1],
                (unsigned long long)got.ps[2 * o.d], (unsigned long long)got.ps[2 * o.d + 1]);
      }
    }
  }
#if NW_CI_FP_CONFIG
  if (Common::FPU::IsSoftwareNonIEEE())
  {
    const bool saved_cfg[3] = {g_nw_fprf, g_nw_fp_exceptions, g_nw_fp_div_exceptions};
    g_nw_fprf = g_nw_fp_exceptions = g_nw_fp_div_exceptions = false;
    for (u64 it = 0; it < iterations; it++)
    {
      Entry& e = ops[it % ops.size()];
      for (int i = 0; i < 32; i++)
        ps.ps[i].SetBoth(pick(), pick());
      ps.fpscr.Hex = u32(rng()) & ~FPSCR_ANY_X;
      ps.fpscr.Hex |= u32(rng()) & (rng() % 4 == 0 ? FPSCR_ANY_X : 0);
      ps.fpscr.RN = Common::FPU::RoundMode(rng() % 4);
      ps.fpscr.NI = u32(rng() % 2);
      ps.fpscr.VX = (ps.fpscr.Hex & FPSCR_VX_ANY) != 0;
      ps.fpscr.FEX = ((ps.fpscr.Hex >> 22) & (ps.fpscr.Hex & FPSCR_ANY_E)) != 0;
      ps.cr.Set(u32(rng()));
      ps.Exceptions = 0;
      Common::FPU::SetSIMDMode(Common::FPU::RoundMode(ps.fpscr.RN), ps.fpscr.NI);
      const FpOp o{u8(rng() % 32), u8(rng() % 32), u8(rng() % 32), u8(rng() % 32), 0};
      const Snap before = snap();
      e.mine(ps, o);
      const Snap ref = snap();
      restore(before);
      e.fast(ps, o);
      if (mutate)
        ps.fpscr.Hex ^= 1u << 17;
      const Snap got = snap();
      e.fast_runs++;
      if (ref.ps != got.ps || ref.fpscr != got.fpscr || ref.cr != got.cr || ref.exc != got.exc)
      {
        e.fast_mismatches++;
        if (total_mismatch++ < 20)
          fprintf(stdout, "NWFPTEST FAST MISMATCH %s fpscr_in=%08x ref_fpscr=%08x got_fpscr=%08x\n",
                  e.name, before.fpscr, ref.fpscr, got.fpscr);
      }
    }
    g_nw_fprf = saved_cfg[0];
    g_nw_fp_exceptions = saved_cfg[1];
    g_nw_fp_div_exceptions = saved_cfg[2];
  }
#endif
  ps.msr.Hex = saved_msr;
  Common::FPU::SetSIMDMode(Common::FPU::ROUND_NEAR, false);
  for (const Entry& e : ops)
    fprintf(stdout, "NWFPTEST %-12s runs=%llu mismatches=%llu fast_runs=%llu fast_mismatches=%llu\n",
            e.name, (unsigned long long)e.runs, (unsigned long long)e.mismatches,
            (unsigned long long)e.fast_runs, (unsigned long long)e.fast_mismatches);
  fprintf(stdout, "NWFPTEST TOTAL ops=%zu iterations=%llu mismatches=%llu seed=%llu\n", ops.size(),
          (unsigned long long)iterations, (unsigned long long)total_mismatch,
          (unsigned long long)seed);
  fflush(stdout);
  return total_mismatch == 0 ? 0 : 1;
}

#endif
