// Copyright 2026 NW-Emuji contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Core/PowerPC/CachedInterpreter/CachedInterpreter.h"
#include "Core/PowerPC/CachedInterpreter/CachedInterpreter_NWBlockEnd.h"

#if NW_CI_SPECIALIZED || NW_CI_DIRECT
#if NW_CI_REG_SPEC
#include "Core/PowerPC/CachedInterpreter/CachedInterpreter_NWRegSpec.inc"
#endif

#include <algorithm>
#include <bit>
#include <limits>
#include <tuple>
#include <utility>
#include <unordered_map>
#include <cstring>

#include "Common/Assert.h"
#include "Common/Swap.h"
#include "Core/Debugger/BranchWatch.h"
#include "Core/HLE/HLE.h"
#include "Core/HW/GPFifo.h"
#include "Core/HW/Memmap.h"
#include "Core/PowerPC/Gekko.h"
#include "Core/PowerPC/Interpreter/ExceptionUtils.h"
#include "Core/PowerPC/Interpreter/Interpreter.h"
#include "Core/PowerPC/Interpreter/Interpreter_FPUtils.h"
#include "Core/PowerPC/MMU.h"
#include "Core/PowerPC/PowerPC.h"
#include "Core/System.h"

namespace
{
using PowerPC::PowerPCState;

struct NWMemCtx
{
  PowerPC::MMU* mmu;
  Memory::MemoryManager* memory;
  const MemChecks* memchecks;
  const u32* dbat;
#if NW_CI_HOST_DBAT
  const uintptr_t* host_dbat;
  const uintptr_t* host_offset;
  const u32* gp_page;
#endif
  GPFifo::GPFifoManager* gpfifo;
  bool mem2;
  bool psq;
  bool gpfast;
  bool bcspec;
#if NW_CI_CTX_CACHE
  u8* ram;
  u8* exram;
  u32 ram_mask;
  u32 exram_size;
  bool memchk;
#endif
#if NW_CI_MEM_SPLIT
  bool fast_ok;
#endif
};

template <typename T, bool kDR = false>
inline bool FastPhys(const NWMemCtx& c, const PowerPCState& ps, u32 address, u32* phys, bool* wi,
                     u8** host_out)
{
  if ((address & PowerPC::HW_PAGE_MASK) > PowerPC::HW_PAGE_SIZE - sizeof(T))
    return false;
#if NW_CI_HOST_DBAT && NW_CI_MEM_DR
  if constexpr (kDR)
  {
    const uintptr_t e = c.host_offset[address >> PowerPC::BAT_INDEX_SHIFT];
    if (e == 0)
      return false;
    *phys = address;
    *wi = (c.host_dbat[address >> PowerPC::BAT_INDEX_SHIFT] & 1) != 0;
    *host_out = reinterpret_cast<u8*>(e + address);
    return true;
  }
#endif
  if (ps.m_enable_dcache)
    return false;
#if NW_CI_HOST_DBAT
  if (ps.msr.DR) [[likely]]
  {
    const uintptr_t e = c.host_dbat[address >> PowerPC::BAT_INDEX_SHIFT];
    if (e == 0)
      return false;
    *phys = address;
    *wi = (e & 1) != 0;
    *host_out = reinterpret_cast<u8*>(e & ~uintptr_t{1}) + (address & (PowerPC::BAT_PAGE_SIZE - 1));
    return true;
  }
#endif
  u32 pa = address;
  bool w = false;
  if (ps.msr.DR)
  {
    const u32 b = c.dbat[address >> PowerPC::BAT_INDEX_SHIFT];
    if ((b & PowerPC::BAT_MAPPED_BIT) == 0)
      return false;
    pa = (b & PowerPC::BAT_RESULT_MASK) | (address & (PowerPC::BAT_PAGE_SIZE - 1));
    w = (b & PowerPC::BAT_WI_BIT) != 0;
  }
  u8* host;
#if NW_CI_MEM_SPLIT
  if (!c.fast_ok)
    return false;
  if ((pa & 0xF8000000) == 0)
    host = c.ram + (pa & c.ram_mask);
#if NW_CI_FAST_MEM2
  else if (c.mem2 && c.exram != nullptr && (pa >> 28) == 0x1 && (pa & 0x0FFFFFFF) < c.exram_size)
    host = c.exram + (pa & 0x0FFFFFFF);
#endif
  else
    return false;
#elif NW_CI_CTX_CACHE
  if ((pa & 0xF8000000) == 0 && c.ram != nullptr)
    host = c.ram + (pa & c.ram_mask);
#if NW_CI_FAST_MEM2
  else if (c.mem2 && c.exram != nullptr && (pa >> 28) == 0x1 && (pa & 0x0FFFFFFF) < c.exram_size)
    host = c.exram + (pa & 0x0FFFFFFF);
#endif
  else
    return false;
  if (c.memchk)
    return false;
#else
  if ((pa & 0xF8000000) == 0 && c.memory->GetRAM() != nullptr)
    host = c.memory->GetRAM() + (pa & c.memory->GetRamMask());
#if NW_CI_FAST_MEM2
  else if (c.mem2 && c.memory->GetEXRAM() != nullptr && (pa >> 28) == 0x1 &&
           (pa & 0x0FFFFFFF) < c.memory->GetExRamSizeReal())
    host = c.memory->GetEXRAM() + (pa & 0x0FFFFFFF);
#endif
  else
    return false;
  if (c.memchecks->HasAny())
    return false;
#endif
  *phys = pa;
  *wi = w;
  *host_out = host;
  return true;
}

#if NW_CI_MEM_SPLIT
template <typename T>
[[gnu::noinline, gnu::cold]] T ReadMemSlow(const NWMemCtx& c, u32 address)
{
  return c.mmu->Read<T>(address);
}
#endif

template <typename T, bool kDR = false>
inline T ReadMem(const NWMemCtx& c, const PowerPCState& ps, u32 address)
{
  u32 pa;
  bool wi;
  u8* host;
  if (FastPhys<T, kDR>(c, ps, address, &pa, &wi, &host)) [[likely]]
  {
    T v;
    std::memcpy(&v, host, sizeof(T));
    return Common::FromBigEndian(v);
  }
#if NW_CI_MEM_SPLIT
  return ReadMemSlow<T>(c, address);
#else
  return c.mmu->Read<T>(address);
#endif
}

#if NW_CI_GP_FAST
#if NW_CI_MEM_SPLIT
[[gnu::noinline]] void NWCheckGatherPipeSlow(const NWMemCtx& c)
{
  c.gpfifo->CheckGatherPipe();
}
#endif
template <typename T>
inline void NWGatherPipeWrite(const NWMemCtx& c, const PowerPCState& cps, T value)
{
  auto& ps = const_cast<PowerPCState&>(cps);
  const T v = Common::FromBigEndian(value);
  std::memcpy(ps.gather_pipe_ptr, &v, sizeof(T));
  ps.gather_pipe_ptr += sizeof(T);
  if (static_cast<size_t>(ps.gather_pipe_ptr - ps.gather_pipe_base_ptr) >= GPFifo::GATHER_PIPE_SIZE)
  {
#if NW_CI_MEM_SPLIT
    NWCheckGatherPipeSlow(c);
#else
    c.gpfifo->CheckGatherPipe();
#endif
  }
}
#endif

template <typename T>
#if NW_CI_MEM_SPLIT
[[gnu::noinline]]
#endif
void WriteMemSlow(const NWMemCtx& c, const PowerPCState& ps, u64 value, u32 address)
{
#if NW_CI_GP_STORE
  if constexpr (sizeof(T) <= 4)
  {
    if ((address & PowerPC::HW_PAGE_MASK) <= PowerPC::HW_PAGE_SIZE - sizeof(T) &&
        !c.memchecks->HasAny())
    {
      u32 pa = address;
      bool ok = true;
      if (ps.msr.DR)
      {
        const u32 b = c.dbat[address >> PowerPC::BAT_INDEX_SHIFT];
        ok = (b & PowerPC::BAT_MAPPED_BIT) != 0;
        pa = (b & PowerPC::BAT_RESULT_MASK) | (address & (PowerPC::BAT_PAGE_SIZE - 1));
      }
      if (ok && (pa & 0xFFFFF000) == GPFifo::GATHER_PIPE_PHYSICAL_ADDRESS)
      {
#if NW_CI_GP_FAST
        if (c.gpfast) [[likely]]
        {
          NWGatherPipeWrite<T>(c, ps, static_cast<T>(value));
          return;
        }
#endif
        if constexpr (sizeof(T) == 1)
          c.gpfifo->Write8(static_cast<u8>(value));
        else if constexpr (sizeof(T) == 2)
          c.gpfifo->Write16(static_cast<u16>(value));
        else
          c.gpfifo->Write32(static_cast<u32>(value));
        return;
      }
    }
  }
#endif
#if NW_CI_GP_FAST
  if constexpr (sizeof(T) == 8)
  {
    if (c.gpfast && (address & PowerPC::HW_PAGE_MASK) <= PowerPC::HW_PAGE_SIZE - 8 &&
        !c.memchecks->HasAny())
    {
      u32 pa = address;
      bool ok = true;
      if (ps.msr.DR)
      {
        const u32 b = c.dbat[address >> PowerPC::BAT_INDEX_SHIFT];
        ok = (b & PowerPC::BAT_MAPPED_BIT) != 0;
        pa = (b & PowerPC::BAT_RESULT_MASK) | (address & (PowerPC::BAT_PAGE_SIZE - 1));
      }
      if (ok && (pa & 0xFFFFF000) == GPFifo::GATHER_PIPE_PHYSICAL_ADDRESS)
      {
        NWGatherPipeWrite<u32>(c, ps, static_cast<u32>(value >> 32));
        NWGatherPipeWrite<u32>(c, ps, static_cast<u32>(value));
        return;
      }
    }
  }
#endif
  if constexpr (sizeof(T) == 8)
    c.mmu->Write<u64>(value, address);
  else
    c.mmu->Write<T>(static_cast<u32>(value), address);
}

#if NW_CI_GP_FAST && NW_CI_MEM_DR && NW_CI_HOST_DBAT
template <typename T>
[[gnu::noinline]] void WriteMemMissDR(const NWMemCtx& c, const PowerPCState& ps, u64 value,
                                     u32 address)
{
  if ((address & ~PowerPC::HW_PAGE_MASK) == *c.gp_page && c.gpfast &&
      (address & PowerPC::HW_PAGE_MASK) <= PowerPC::HW_PAGE_SIZE - sizeof(T)) [[likely]]
  {
    if constexpr (sizeof(T) == 8)
    {
      NWGatherPipeWrite<u32>(c, ps, static_cast<u32>(value >> 32));
      NWGatherPipeWrite<u32>(c, ps, static_cast<u32>(value));
    }
    else
    {
      NWGatherPipeWrite<T>(c, ps, static_cast<T>(value));
    }
    return;
  }
  WriteMemSlow<T>(c, ps, value, address);
}
#endif

template <typename T, bool kDR = false>
inline void WriteMem(const NWMemCtx& c, const PowerPCState& ps, u64 value, u32 address)
{
  u32 pa;
  bool wi;
  u8* host;
  if (FastPhys<T, kDR>(c, ps, address, &pa, &wi, &host) &&
      !((sizeof(T) < 4 || (pa & 3)) && wi)) [[likely]]
  {
    const T v = Common::FromBigEndian(static_cast<T>(value));
    std::memcpy(host, &v, sizeof(T));
    return;
  }
#if NW_CI_GP_FAST && NW_CI_MEM_DR && NW_CI_HOST_DBAT
  if constexpr (kDR)
  {
    WriteMemMissDR<T>(c, ps, value, address);
    return;
  }
#endif
  WriteMemSlow<T>(c, ps, value, address);
}

constexpr s32 kSlot = sizeof(void*);

struct RegImm
{
  u8 d, a, crf, pad;
  u32 imm;
};
struct RegReg
{
  u8 d, a, b, crf;
  u32 pad;
};
struct RotImm
{
  u8 a, s, sh, pad;
  u32 mask;
};

template <int K>
[[gnu::always_inline]] inline u32 Reg(u8 operand)
{
  if constexpr (K < 0)
    return operand;
  else
    return K;
}

template <int D = -1>
s32 Li(PowerPCState& ps, const RegImm& o)
{
  ps.gpr[Reg<D>(o.d)] = o.imm;
  return kSlot + sizeof(o);
}
template <int D = -1, int A = -1>
s32 AddImm(PowerPCState& ps, const RegImm& o)
{
  ps.gpr[Reg<D>(o.d)] = ps.gpr[Reg<A>(o.a)] + o.imm;
  return kSlot + sizeof(o);
}
template <int D = -1, int A = -1>
s32 OrImm(PowerPCState& ps, const RegImm& o)
{
  ps.gpr[Reg<D>(o.d)] = ps.gpr[Reg<A>(o.a)] | o.imm;
  return kSlot + sizeof(o);
}
template <int D = -1, int A = -1, int B = -1>
s32 Or(PowerPCState& ps, const RegReg& o)
{
  ps.gpr[Reg<D>(o.d)] = ps.gpr[Reg<A>(o.a)] | ps.gpr[Reg<B>(o.b)];
  return kSlot + sizeof(o);
}
template <int D = -1, int A = -1, int B = -1>
s32 Add(PowerPCState& ps, const RegReg& o)
{
  ps.gpr[Reg<D>(o.d)] = ps.gpr[Reg<A>(o.a)] + ps.gpr[Reg<B>(o.b)];
  return kSlot + sizeof(o);
}
template <int A = -1, int S = -1>
s32 Rlwinm(PowerPCState& ps, const RotImm& o)
{
  ps.gpr[Reg<A>(o.a)] = std::rotl(ps.gpr[Reg<S>(o.s)], o.sh) & o.mask;
  return kSlot + sizeof(o);
}
s32 Rlwimi(PowerPCState& ps, const RotImm& o)
{
  ps.gpr[o.a] = (ps.gpr[o.a] & ~o.mask) | (std::rotl(ps.gpr[o.s], o.sh) & o.mask);
  return kSlot + sizeof(o);
}
inline void UpdateCR0(PowerPCState& ps, u32 value)
{
  const s64 sign_extended = s64{s32(value)};
  u64 cr_val = u64(sign_extended);
  if (value == 0)
    cr_val |= 1ULL << 63;
  cr_val = (cr_val & ~(1ULL << PowerPC::CR_EMU_SO_BIT)) |
           (u64{ps.GetXER_SO()} << PowerPC::CR_EMU_SO_BIT);
  ps.cr.fields[0] = cr_val;
}
s32 RlwinmRc(PowerPCState& ps, const RotImm& o)
{
  ps.gpr[o.a] = std::rotl(ps.gpr[o.s], o.sh) & o.mask;
  UpdateCR0(ps, ps.gpr[o.a]);
  return kSlot + sizeof(o);
}

template <typename T>
inline void IntCompare(PowerPCState& ps, u32 crf, T a, T b)
{
  u32 cr_field;
  if (a < b)
    cr_field = PowerPC::CR_LT;
  else if (a > b)
    cr_field = PowerPC::CR_GT;
  else
    cr_field = PowerPC::CR_EQ;
  if (ps.GetXER_SO())
    cr_field |= PowerPC::CR_SO;
  ps.cr.SetField(crf, cr_field);
}
template <int C = -1, int A = -1>
s32 Cmpi(PowerPCState& ps, const RegImm& o)
{
  IntCompare<s32>(ps, Reg<C>(o.crf), s32(ps.gpr[Reg<A>(o.a)]), s32(o.imm));
  return kSlot + sizeof(o);
}
template <int C = -1, int A = -1>
s32 Cmpli(PowerPCState& ps, const RegImm& o)
{
  IntCompare<u32>(ps, Reg<C>(o.crf), ps.gpr[Reg<A>(o.a)], o.imm);
  return kSlot + sizeof(o);
}
template <int C = -1, int A = -1, int B = -1>
s32 Cmp(PowerPCState& ps, const RegReg& o)
{
  IntCompare<s32>(ps, Reg<C>(o.crf), s32(ps.gpr[Reg<A>(o.a)]), s32(ps.gpr[Reg<B>(o.b)]));
  return kSlot + sizeof(o);
}
template <int C = -1, int A = -1, int B = -1>
s32 Cmpl(PowerPCState& ps, const RegReg& o)
{
  IntCompare<u32>(ps, Reg<C>(o.crf), ps.gpr[Reg<A>(o.a)], ps.gpr[Reg<B>(o.b)]);
  return kSlot + sizeof(o);
}

template <bool ordered>
inline void FloatCompare(PowerPCState& ps, u32 crf, double fa, double fb)
{
  FPCC compare_result;
  if (std::isnan(fa) || std::isnan(fb))
  {
    compare_result = FPCC::FU;
    if constexpr (ordered)
    {
      if (Common::IsSNAN(fa) || Common::IsSNAN(fb))
      {
        SetFPException(ps, FPSCR_VXSNAN);
        if (ps.fpscr.VE == 0)
          SetFPException(ps, FPSCR_VXVC);
      }
      else
      {
        SetFPException(ps, FPSCR_VXVC);
      }
    }
    else
    {
      if (Common::IsSNAN(fa) || Common::IsSNAN(fb))
        SetFPException(ps, FPSCR_VXSNAN);
    }
  }
  else if (fa < fb)
  {
    compare_result = FPCC::FL;
  }
  else if (fa > fb)
  {
    compare_result = FPCC::FG;
  }
  else
  {
    compare_result = FPCC::FE;
  }
  const u32 compare_value = static_cast<u32>(compare_result);
  ps.fpscr.FPRF = (ps.fpscr.FPRF & ~FPCC_MASK) | compare_value;
  ps.cr.SetField(crf, compare_value);
}
template <bool ordered>
s32 Fcmp(PowerPCState& ps, const RegReg& o)
{
  FloatCompare<ordered>(ps, o.crf, ps.ps[o.a].PS0AsDouble(), ps.ps[o.b].PS0AsDouble());
  return kSlot + sizeof(o);
}

struct MemOp
{
  const NWMemCtx* ctx;
  u8 r, a, pad0, pad1;
  u32 imm;
};
template <int A = -1>
inline u32 EA(const PowerPCState& ps, const MemOp& o)
{
  return (Reg<A>(o.a) ? ps.gpr[Reg<A>(o.a)] : 0) + o.imm;
}

template <bool has_a, int A = -1>
inline u32 EAT(const PowerPCState& ps, const MemOp& o)
{
  if constexpr (has_a)
    return ps.gpr[Reg<A>(o.a)] + o.imm;
  else
    return o.imm;
}
template <typename T, bool has_a = true, bool kDR = false>
s32 LoadIntA(PowerPCState& ps, const MemOp& o)
{
  const u32 v = ReadMem<T, kDR>(*o.ctx, ps, EAT<has_a>(ps, o));
  if (!(ps.Exceptions & EXCEPTION_DSI))
    ps.gpr[o.r] = v;
  return kSlot + sizeof(o);
}
template <typename T, bool has_a = true, bool kDR = false, int R = -1, int A = -1>
s32 StoreIntA(PowerPCState& ps, const MemOp& o)
{
  WriteMem<T, kDR>(*o.ctx, ps, ps.gpr[Reg<R>(o.r)], EAT<has_a, A>(ps, o));
  return kSlot + sizeof(o);
}
#if NW_CI_FUSE_PAIRS
struct MemOp2
{
  MemOp x, y;
};
s32 LoadInt2(PowerPCState& ps, const MemOp2& o)
{
  LoadIntA<u32, true>(ps, o.x);
  LoadIntA<u32, true>(ps, o.y);
  return kSlot + sizeof(o);
}

template <bool kDR = false>
s32 StoreInt2(PowerPCState& ps, const MemOp2& o)
{
  StoreIntA<u32, true, kDR>(ps, o.x);
  StoreIntA<u32, true, kDR>(ps, o.y);
  return kSlot + sizeof(o);
}
struct RegImm2
{
  RegImm x, y;
};
template <bool li1, bool li2>
s32 AddImm2(PowerPCState& ps, const RegImm2& o)
{
  if constexpr (li1)
    ps.gpr[o.x.d] = o.x.imm;
  else
    ps.gpr[o.x.d] = ps.gpr[o.x.a] + o.x.imm;
  if constexpr (li2)
    ps.gpr[o.y.d] = o.y.imm;
  else
    ps.gpr[o.y.d] = ps.gpr[o.y.a] + o.y.imm;
  return kSlot + sizeof(o);
}
#endif

#if NW_CI_MEM_DR
using TCb = NW_CI_CALL void (*)(PowerPCState&, const u8*);

template <class O, s32 (*F)(PowerPCState&, const O&)>
[[gnu::noinline]] NW_CI_CALL void NWSlowTail(PowerPCState& ps, const u8* self)
{
  const s32 distance = F(ps, *reinterpret_cast<const O*>(self + kSlot));
  const u8* next = self + distance;
  [[clang::musttail]] return (*reinterpret_cast<const TCb*>(next))(ps, next);
}

template <typename T, int R = -1>
[[gnu::always_inline]] inline bool LoadIntDRFast(PowerPCState& ps, const MemOp& o, u32 address)
{
  if ((address & PowerPC::HW_PAGE_MASK) > PowerPC::HW_PAGE_SIZE - sizeof(T))
    return false;
  const uintptr_t e = o.ctx->host_offset[address >> PowerPC::BAT_INDEX_SHIFT];
  if (e == 0)
    return false;
  T v;
  std::memcpy(&v, reinterpret_cast<const u8*>(e + address), sizeof(T));
  if (!(ps.Exceptions & EXCEPTION_DSI))
    ps.gpr[Reg<R>(o.r)] = Common::FromBigEndian(v);
  return true;
}

template <typename T, bool has_a, int R = -1, int A = -1, TCb kNext = nullptr>
NW_CI_CALL void LoadIntDR(PowerPCState& ps, const u8* self)
{
  const MemOp& o = *reinterpret_cast<const MemOp*>(self + kSlot);
  if (LoadIntDRFast<T, R>(ps, o, EAT<has_a, A>(ps, o))) [[likely]]
  {
    const u8* next = self + kSlot + sizeof(MemOp);
    if constexpr (kNext != nullptr)
      [[clang::musttail]] return kNext(ps, next);
    else
      [[clang::musttail]] return (*reinterpret_cast<const TCb*>(next))(ps, next);
  }
  [[clang::musttail]] return NWSlowTail<MemOp, &LoadIntA<T, has_a, false>>(ps, self);
}

#if NW_CI_FUSE_PAIRS
s32 LoadInt2Second(PowerPCState& ps, const MemOp2& o)
{
  LoadIntA<u32, true>(ps, o.y);
  return kSlot + sizeof(o);
}
NW_CI_CALL void LoadInt2DR(PowerPCState& ps, const u8* self)
{
  const MemOp2& o = *reinterpret_cast<const MemOp2*>(self + kSlot);
  if (!LoadIntDRFast<u32>(ps, o.x, ps.gpr[o.x.a] + o.x.imm)) [[unlikely]]
    [[clang::musttail]] return NWSlowTail<MemOp2, &LoadInt2>(ps, self);
  if (!LoadIntDRFast<u32>(ps, o.y, ps.gpr[o.y.a] + o.y.imm)) [[unlikely]]
    [[clang::musttail]] return NWSlowTail<MemOp2, &LoadInt2Second>(ps, self);
  const u8* next = self + kSlot + sizeof(MemOp2);
  [[clang::musttail]] return (*reinterpret_cast<const TCb*>(next))(ps, next);
}
#endif
#endif

template <typename T>
s32 LoadInt(PowerPCState& ps, const MemOp& o)
{
  const u32 v = ReadMem<T>(*o.ctx, ps, EA(ps, o));
  if (!(ps.Exceptions & EXCEPTION_DSI))
    ps.gpr[o.r] = v;
  return kSlot + sizeof(o);
}
template <typename T>
s32 StoreInt(PowerPCState& ps, const MemOp& o)
{
  WriteMem<T>(*o.ctx, ps, ps.gpr[o.r], EA(ps, o));
  return kSlot + sizeof(o);
}
template <bool kDR = false>
s32 Stwu(PowerPCState& ps, const MemOp& o)
{
  const u32 address = ps.gpr[o.a] + o.imm;
  WriteMem<u32, kDR>(*o.ctx, ps, ps.gpr[o.r], address);
  if (!(ps.Exceptions & EXCEPTION_DSI))
    ps.gpr[o.a] = address;
  return kSlot + sizeof(o);
}
template <bool kDR = false, int R = -1, int A = -1>
s32 Lfs(PowerPCState& ps, const MemOp& o)
{
  const u32 address = EA<A>(ps, o);
  if ((address & 0b11) != 0)
  {
    GenerateAlignmentException(ps, address);
    return kSlot + sizeof(o);
  }
  const u32 temp = ReadMem<u32, kDR>(*o.ctx, ps, address);
  if (!(ps.Exceptions & EXCEPTION_DSI))
    ps.ps[Reg<R>(o.r)].Fill(ConvertToDouble(temp));
  return kSlot + sizeof(o);
}
template <bool kDR = false, int R = -1, int A = -1>
s32 Lfd(PowerPCState& ps, const MemOp& o)
{
  const u32 address = EA<A>(ps, o);
  if ((address & 0b11) != 0)
  {
    GenerateAlignmentException(ps, address);
    return kSlot + sizeof(o);
  }
  const u64 temp = ReadMem<u64, kDR>(*o.ctx, ps, address);
  if (!(ps.Exceptions & EXCEPTION_DSI))
    ps.ps[Reg<R>(o.r)].SetPS0(temp);
  return kSlot + sizeof(o);
}
template <bool kDR = false, int R = -1, int A = -1>
s32 Stfs(PowerPCState& ps, const MemOp& o)
{
  const u32 address = EA<A>(ps, o);
  if ((address & 0b11) != 0)
  {
    GenerateAlignmentException(ps, address);
    return kSlot + sizeof(o);
  }
  WriteMem<u32, kDR>(*o.ctx, ps, ConvertToSingle(ps.ps[Reg<R>(o.r)].PS0AsU64()), address);
  return kSlot + sizeof(o);
}
template <bool kDR = false, int R = -1, int A = -1>
s32 Stfd(PowerPCState& ps, const MemOp& o)
{
  const u32 address = EA<A>(ps, o);
  if ((address & 0b11) != 0)
  {
    GenerateAlignmentException(ps, address);
    return kSlot + sizeof(o);
  }
  WriteMem<u64, kDR>(*o.ctx, ps, ps.ps[Reg<R>(o.r)].PS0AsU64(), address);
  return kSlot + sizeof(o);
}

#if NW_CI_MEM_FORMS
struct MemOpN
{
  const NWMemCtx* ctx;
  u8 r, a, b, pad;
  u32 imm;
};
enum : int
{
  kEAD = 0,
  kEAU = 1,
  kEAX = 2,
  kEAUX = 3,
};
template <int ea>
inline u32 EAN(const PowerPCState& ps, const MemOpN& o)
{
  if constexpr (ea == kEAD)
    return (o.a ? ps.gpr[o.a] : 0) + o.imm;
  else if constexpr (ea == kEAU)
    return ps.gpr[o.a] + o.imm;
  else if constexpr (ea == kEAX)
    return (o.a ? ps.gpr[o.a] : 0) + ps.gpr[o.b];
  else
    return ps.gpr[o.a] + ps.gpr[o.b];
}
template <int ea>
constexpr bool kUpdates = ea == kEAU || ea == kEAUX;

template <typename T, bool sign_extend, int ea, bool kDR = false>
s32 LoadIntN(PowerPCState& ps, const MemOpN& o)
{
  const u32 address = EAN<ea>(ps, o);
  u32 temp = ReadMem<T, kDR>(*o.ctx, ps, address);
  if constexpr (sign_extend)
    temp = u32(s32(s16(temp)));
  if (!(ps.Exceptions & EXCEPTION_DSI))
  {
    ps.gpr[o.r] = temp;
    if constexpr (kUpdates<ea>)
      ps.gpr[o.a] = address;
  }
  return kSlot + sizeof(o);
}
template <typename T, int ea, bool kDR = false>
s32 StoreIntN(PowerPCState& ps, const MemOpN& o)
{
  const u32 address = EAN<ea>(ps, o);
  WriteMem<T, kDR>(*o.ctx, ps, ps.gpr[o.r], address);
  if constexpr (kUpdates<ea>)
  {
    if (!(ps.Exceptions & EXCEPTION_DSI))
      ps.gpr[o.a] = address;
  }
  return kSlot + sizeof(o);
}
template <bool dbl, int ea, bool kDR = false>
s32 LoadFloatN(PowerPCState& ps, const MemOpN& o)
{
  const u32 address = EAN<ea>(ps, o);
  if ((address & 0b11) != 0)
  {
    GenerateAlignmentException(ps, address);
    return kSlot + sizeof(o);
  }
  if constexpr (dbl)
  {
    const u64 temp = ReadMem<u64, kDR>(*o.ctx, ps, address);
    if (!(ps.Exceptions & EXCEPTION_DSI))
    {
      ps.ps[o.r].SetPS0(temp);
      if constexpr (kUpdates<ea>)
        ps.gpr[o.a] = address;
    }
  }
  else
  {
    const u32 temp = ReadMem<u32, kDR>(*o.ctx, ps, address);
    if (!(ps.Exceptions & EXCEPTION_DSI))
    {
      ps.ps[o.r].Fill(ConvertToDouble(temp));
      if constexpr (kUpdates<ea>)
        ps.gpr[o.a] = address;
    }
  }
  return kSlot + sizeof(o);
}
template <bool dbl, int ea, bool kDR = false>
s32 StoreFloatN(PowerPCState& ps, const MemOpN& o)
{
  const u32 address = EAN<ea>(ps, o);
  if ((address & 0b11) != 0)
  {
    GenerateAlignmentException(ps, address);
    return kSlot + sizeof(o);
  }
  if constexpr (dbl)
    WriteMem<u64, kDR>(*o.ctx, ps, ps.ps[o.r].PS0AsU64(), address);
  else
    WriteMem<u32, kDR>(*o.ctx, ps, ConvertToSingle(ps.ps[o.r].PS0AsU64()), address);
  if constexpr (kUpdates<ea>)
  {
    if (!(ps.Exceptions & EXCEPTION_DSI))
      ps.gpr[o.a] = address;
  }
  return kSlot + sizeof(o);
}

struct SprOp
{
  Interpreter* interpreter;
  void (*generic)(Interpreter&, UGeckoInstruction);
  UGeckoInstruction inst;
  u16 index;
  u8 r, user_ok;
};
s32 Mtspr(PowerPCState& ps, const SprOp& o)
{
  if (ps.msr.PR && !o.user_ok) [[unlikely]]
  {
    o.generic(*o.interpreter, o.inst);
    return kSlot + sizeof(o);
  }
  ps.spr[o.index] = ps.gpr[o.r];
  return kSlot + sizeof(o);
}
s32 Mfspr(PowerPCState& ps, const SprOp& o)
{
  if (ps.msr.PR && !o.user_ok) [[unlikely]]
  {
    o.generic(*o.interpreter, o.inst);
    return kSlot + sizeof(o);
  }
  ps.gpr[o.r] = ps.spr[o.index];
  return kSlot + sizeof(o);
}

struct DcbOp
{
  const NWMemCtx* ctx;
  Interpreter* interpreter;
  void (*generic)(Interpreter&, UGeckoInstruction);
  UGeckoInstruction inst;
  u8 a, b, pad0, pad1;
};
s32 Dcbi(PowerPCState& ps, const DcbOp& o)
{
  const u32 address = ((o.a ? ps.gpr[o.a] : 0) + ps.gpr[o.b]) & ~0x1Fu;
  if (!ps.msr.PR && !ps.m_enable_dcache &&
      (!ps.msr.DR ||
       (o.ctx->dbat[address >> PowerPC::BAT_INDEX_SHIFT] & PowerPC::BAT_MAPPED_BIT) != 0))
  {
    return kSlot + sizeof(o);
  }
  o.generic(*o.interpreter, o.inst);
  return kSlot + sizeof(o);
}
#endif

struct BranchOp
{
  Interpreter* interpreter;
  void (*generic)(Interpreter&, UGeckoInstruction);
  const Core::BranchWatch* branch_watch;
  u32 current_pc;
  u32 target;
  UGeckoInstruction inst;
  u8 bo, bi, lk, pad;
};

s32 B(PowerPCState& ps, const BranchOp& o)
{
  ps.pc = o.current_pc;
  ps.npc = o.current_pc + 4;
  if (o.branch_watch->GetRecordingActive()) [[unlikely]]
  {
    o.generic(*o.interpreter, o.inst);
    return kSlot + sizeof(o);
  }
  if (o.lk)
    LR(ps) = o.current_pc + 4;
  ps.npc = o.target;
  return kSlot + sizeof(o);
}

#if NW_CI_BC_SPEC
template <int pos>
s32 BcCond(PowerPCState& ps, const BranchOp& o)
{
  ps.pc = o.current_pc;
  ps.npc = o.current_pc + 4;
  if (o.branch_watch->GetRecordingActive()) [[unlikely]]
  {
    o.generic(*o.interpreter, o.inst);
    return kSlot + sizeof(o);
  }
  const u64 v = ps.cr.fields[o.bi >> 2];
  u32 bit;
  if constexpr (pos == 0)
    bit = u32(v >> PowerPC::CR_EMU_LT_BIT) & 1;
  else if constexpr (pos == 1)
    bit = static_cast<s64>(v) > 0;
  else if constexpr (pos == 2)
    bit = (v & 0xFFFFFFFF) == 0;
  else
    bit = u32(v >> PowerPC::CR_EMU_SO_BIT) & 1;
  if (bit == ((o.bo >> 3) & 1u))
  {
    if (o.lk)
      LR(ps) = o.current_pc + 4;
    ps.npc = o.target;
  }
  return kSlot + sizeof(o);
}
#endif

s32 Bc(PowerPCState& ps, const BranchOp& o)
{
  ps.pc = o.current_pc;
  ps.npc = o.current_pc + 4;
  if (o.branch_watch->GetRecordingActive()) [[unlikely]]
  {
    o.generic(*o.interpreter, o.inst);
    return kSlot + sizeof(o);
  }
  const u32 bo = o.bo;
  if ((bo & BO_DONT_DECREMENT_FLAG) == 0)
    CTR(ps)--;
  const bool true_false = ((bo >> 3) & 1) != 0;
  const bool only_counter_check = ((bo >> 4) & 1) != 0;
  const bool only_condition_check = ((bo >> 2) & 1) != 0;
  const u32 ctr_check = ((CTR(ps) != 0) ^ (bo >> 1)) & 1;
  const bool counter = only_condition_check || ctr_check != 0;
  const bool condition = only_counter_check || (ps.cr.GetBit(o.bi) == u32(true_false));
  if (counter && condition)
  {
    if (o.lk)
      LR(ps) = o.current_pc + 4;
    ps.npc = o.target;
  }
  return kSlot + sizeof(o);
}

#if NW_CI_BC_SPEC
s32 BclrAlways(PowerPCState& ps, const BranchOp& o)
{
  ps.pc = o.current_pc;
  ps.npc = o.current_pc + 4;
  if (o.branch_watch->GetRecordingActive()) [[unlikely]]
  {
    o.generic(*o.interpreter, o.inst);
    return kSlot + sizeof(o);
  }
  ps.npc = LR(ps) & (~3);
  if (o.lk)
    LR(ps) = o.current_pc + 4;
  return kSlot + sizeof(o);
}
#endif

s32 Bclr(PowerPCState& ps, const BranchOp& o)
{
  ps.pc = o.current_pc;
  ps.npc = o.current_pc + 4;
  if (o.branch_watch->GetRecordingActive()) [[unlikely]]
  {
    o.generic(*o.interpreter, o.inst);
    return kSlot + sizeof(o);
  }
  const u32 bo = o.bo;
  if ((bo & BO_DONT_DECREMENT_FLAG) == 0)
    CTR(ps)--;
  const u32 counter = ((bo >> 2) | ((CTR(ps) != 0) ^ (bo >> 1))) & 1;
  const u32 condition = ((bo >> 4) | (ps.cr.GetBit(o.bi) == ((bo >> 3) & 1))) & 1;
  if ((counter & condition) != 0)
  {
    const u32 destination_addr = LR(ps) & (~3);
    ps.npc = destination_addr;
    if (o.lk)
      LR(ps) = o.current_pc + 4;
  }
  return kSlot + sizeof(o);
}

s32 Bcctr(PowerPCState& ps, const BranchOp& o)
{
  ps.pc = o.current_pc;
  ps.npc = o.current_pc + 4;
  if (o.branch_watch->GetRecordingActive()) [[unlikely]]
  {
    o.generic(*o.interpreter, o.inst);
    return kSlot + sizeof(o);
  }
  const u32 condition = ((o.bo >> 4) | (ps.cr.GetBit(o.bi) == ((o.bo >> 3) & 1))) & 1;
  if (condition != 0)
  {
    ps.npc = CTR(ps) & (~3);
    if (o.lk)
      LR(ps) = ps.pc + 4;
  }
  return kSlot + sizeof(o);
}

struct CmpBcOp
{
  BranchOp br;
  u8 crf, a, b, pad;
  u32 imm;
};
template <int kind>
s32 CmpBc(PowerPCState& ps, const CmpBcOp& o)
{
  if constexpr (kind == 0)
    IntCompare<s32>(ps, o.crf, s32(ps.gpr[o.a]), s32(ps.gpr[o.b]));
  else if constexpr (kind == 1)
    IntCompare<u32>(ps, o.crf, ps.gpr[o.a], ps.gpr[o.b]);
  else if constexpr (kind == 2)
    IntCompare<s32>(ps, o.crf, s32(ps.gpr[o.a]), s32(o.imm));
  else
    IntCompare<u32>(ps, o.crf, ps.gpr[o.a], o.imm);
  Bc(ps, o.br);
  return kSlot + sizeof(o);
}

#if NW_CI_PSQ
template <bool kDR>
struct NWPsqMemT
{
  const NWMemCtx& c;
  const PowerPCState& ps;
  template <typename T>
  T Read(u32 address)
  {
    return ReadMem<T, kDR>(c, ps, address);
  }
  template <typename T>
  void Write(u64 value, u32 address)
  {
    WriteMem<T, kDR>(c, ps, value, address);
  }
};
struct PsqOp
{
  const NWMemCtx* ctx;
  u8 rd, ra, rb, i, w, pad0, pad1, pad2;
  s32 simm;
  u32 pad3;
};
using NWPsqMem = NWPsqMemT<false>;
#include "Core/PowerPC/CachedInterpreter/CachedInterpreter_NWPsq.inc"
#if NW_CI_MEM_DR
namespace dr
{
using NWPsqMem = NWPsqMemT<true>;
#include "Core/PowerPC/CachedInterpreter/CachedInterpreter_NWPsq.inc"
}

template <typename T>
[[gnu::always_inline]] inline const u8* PsqHost(const PsqOp& o, u32 address)
{
  if ((address & PowerPC::HW_PAGE_MASK) > PowerPC::HW_PAGE_SIZE - sizeof(T))
    return nullptr;
  const uintptr_t e = o.ctx->host_offset[address >> PowerPC::BAT_INDEX_SHIFT];
  if (e == 0)
    return nullptr;
  return reinterpret_cast<const u8*>(e + address);
}
template <typename T>
[[gnu::always_inline]] inline T PsqLoad(const u8* host)
{
  T v;
  std::memcpy(&v, host, sizeof(T));
  return Common::FromBigEndian(v);
}
template <typename T>
[[gnu::always_inline]] inline bool PsqDequantizeFast(const PsqOp& o, bool w, u32 addr, u32 ld_scale,
                                                    double* out0, double* out1)
{
  using U = std::make_unsigned_t<T>;
  float ps0, ps1;
  if (w)
  {
    const u8* host = PsqHost<U>(o, addr);
    if (host == nullptr)
      return false;
    const U value = PsqLoad<U>(host);
    ps0 = float(T(value)) * dr::m_dequantizeTable[ld_scale];
    ps1 = 1.0f;
  }
  else
  {
    using Pair = std::conditional_t<sizeof(U) == 1, u16, u32>;
    const u8* host = PsqHost<Pair>(o, addr);
    if (host == nullptr)
      return false;
    const Pair val = PsqLoad<Pair>(host);
    const U first = U(val >> (8 * sizeof(U)));
    const U second = U(val);
    ps0 = float(T(first)) * dr::m_dequantizeTable[ld_scale];
    ps1 = float(T(second)) * dr::m_dequantizeTable[ld_scale];
  }
  *out0 = static_cast<double>(ps0);
  *out1 = static_cast<double>(ps1);
  return true;
}

template <bool update, int kType = -1, int kW = -1, int kRa = -1, TCb kNext = nullptr>
NW_CI_CALL void PsqLoadDR(PowerPCState& ps, const u8* self)
{
  const PsqOp& o = *reinterpret_cast<const PsqOp*>(self + kSlot);
  const UGQR gqr(ps.spr[SPR_GQR0 + o.i]);
  if constexpr (kType >= 0)
  {
    if (gqr.ld_type != EQuantizeType(kType)) [[unlikely]]
      [[clang::musttail]] return PsqLoadDR<update>(ps, self);
  }
  if (HID2(ps).LSQE != 0) [[likely]]
  {
    const bool w = kW < 0 ? o.w != 0 : kW != 0;
    const bool has_ra = kRa < 0 ? o.ra != 0 : kRa != 0;
    const u32 EA = update ? ps.gpr[o.ra] + u32(o.simm) :
                            (has_ra ? (ps.gpr[o.ra] + u32(o.simm)) : u32(o.simm));
    const u32 ld_scale = gqr.ld_scale;
    double ps0 = 0.0, ps1 = 0.0;
    bool done = false;
    switch (kType < 0 ? gqr.ld_type.Value() : EQuantizeType(kType))
    {
    case QUANTIZE_FLOAT:
      if (w)
      {
        if (const u8* host = PsqHost<u32>(o, EA))
        {
          ps0 = std::bit_cast<double>(ConvertToDouble(PsqLoad<u32>(host)));
          ps1 = 1.0;
          done = true;
        }
      }
      else if (const u8* host = PsqHost<u64>(o, EA))
      {
        const u64 val = PsqLoad<u64>(host);
        ps0 = std::bit_cast<double>(ConvertToDouble(u32(val >> 32)));
        ps1 = std::bit_cast<double>(ConvertToDouble(u32(val)));
        done = true;
      }
      break;
    case QUANTIZE_U8:
      done = PsqDequantizeFast<u8>(o, w, EA, ld_scale, &ps0, &ps1);
      break;
    case QUANTIZE_U16:
      done = PsqDequantizeFast<u16>(o, w, EA, ld_scale, &ps0, &ps1);
      break;
    case QUANTIZE_S8:
      done = PsqDequantizeFast<s8>(o, w, EA, ld_scale, &ps0, &ps1);
      break;
    case QUANTIZE_S16:
      done = PsqDequantizeFast<s16>(o, w, EA, ld_scale, &ps0, &ps1);
      break;
    default:
      break;
    }
    if (done) [[likely]]
    {
      if ((ps.Exceptions & EXCEPTION_DSI) == 0)
      {
        ps.ps[o.rd].SetBoth(ps0, ps1);
        if constexpr (update)
          ps.gpr[o.ra] = EA;
      }
      const u8* next = self + kSlot + sizeof(PsqOp);
      if constexpr (kNext != nullptr)
        [[clang::musttail]] return kNext(ps, next);
      else
        [[clang::musttail]] return (*reinterpret_cast<const TCb*>(next))(ps, next);
    }
  }
  if constexpr (update)
    [[clang::musttail]] return NWSlowTail<PsqOp, &dr::NWPsq_psq_lu>(ps, self);
  else
    [[clang::musttail]] return NWSlowTail<PsqOp, &dr::NWPsq_psq_l>(ps, self);
}

template <typename T>
[[gnu::always_inline]] inline bool PsqWrite(PowerPCState& ps, const PsqOp& o, u32 address, T value)
{
  if ((address & PowerPC::HW_PAGE_MASK) > PowerPC::HW_PAGE_SIZE - sizeof(T))
    return false;
  const NWMemCtx& c = *o.ctx;
  if (const uintptr_t e = c.host_offset[address >> PowerPC::BAT_INDEX_SHIFT]; e != 0)
  {
    if ((sizeof(T) < 4 || (address & 3) != 0) &&
        (c.host_dbat[address >> PowerPC::BAT_INDEX_SHIFT] & 1) != 0)
    {
      return false;
    }
    const T v = Common::FromBigEndian(value);
    std::memcpy(reinterpret_cast<u8*>(e + address), &v, sizeof(T));
    return true;
  }
#if NW_CI_GP_FAST
  if ((address & ~PowerPC::HW_PAGE_MASK) == *c.gp_page && c.gpfast)
  {
    if constexpr (sizeof(T) == 8)
    {
      NWGatherPipeWrite<u32>(c, ps, static_cast<u32>(value >> 32));
      NWGatherPipeWrite<u32>(c, ps, static_cast<u32>(value));
    }
    else
    {
      NWGatherPipeWrite<T>(c, ps, value);
    }
    return true;
  }
#endif
  return false;
}

template <typename T>
[[gnu::always_inline]] inline bool PsqQuantizeFast(PowerPCState& ps, const PsqOp& o, double ps0,
                                                  double ps1, u32 addr, u32 st_scale)
{
  using U = std::make_unsigned_t<T>;
  const U conv_ps0 = U(dr::ScaleAndClamp<T>(ps0, st_scale));
  if (o.w)
    return PsqWrite<U>(ps, o, addr, conv_ps0);
  using Pair = std::conditional_t<sizeof(U) == 1, u16, u32>;
  const U conv_ps1 = U(dr::ScaleAndClamp<T>(ps1, st_scale));
  return PsqWrite<Pair>(ps, o, addr, Pair((Pair{conv_ps0} << (8 * sizeof(U))) | Pair{conv_ps1}));
}

template <bool update, TCb kNext = nullptr>
NW_CI_CALL void PsqStoreDR(PowerPCState& ps, const u8* self)
{
  const PsqOp& o = *reinterpret_cast<const PsqOp*>(self + kSlot);
  if (HID2(ps).LSQE != 0) [[likely]]
  {
    const u32 EA = update ? ps.gpr[o.ra] + u32(o.simm) :
                            (o.ra ? (ps.gpr[o.ra] + u32(o.simm)) : u32(o.simm));
    const UGQR gqr(ps.spr[SPR_GQR0 + o.i]);
    const u32 st_scale = gqr.st_scale;
    const double ps0 = ps.ps[o.rd].PS0AsDouble();
    const double ps1 = ps.ps[o.rd].PS1AsDouble();
    bool done = false;
    switch (gqr.st_type)
    {
    case QUANTIZE_FLOAT:
    {
      const u32 conv_ps0 = ConvertToSingleFTZ(std::bit_cast<u64>(ps0));
      if (o.w != 0)
      {
        done = PsqWrite<u32>(ps, o, EA, conv_ps0);
      }
      else
      {
        const u32 conv_ps1 = ConvertToSingleFTZ(std::bit_cast<u64>(ps1));
        done = PsqWrite<u64>(ps, o, EA, (u64{conv_ps0} << 32) | u64{conv_ps1});
      }
      break;
    }
    case QUANTIZE_U8:
      done = PsqQuantizeFast<u8>(ps, o, ps0, ps1, EA, st_scale);
      break;
    case QUANTIZE_U16:
      done = PsqQuantizeFast<u16>(ps, o, ps0, ps1, EA, st_scale);
      break;
    case QUANTIZE_S8:
      done = PsqQuantizeFast<s8>(ps, o, ps0, ps1, EA, st_scale);
      break;
    case QUANTIZE_S16:
      done = PsqQuantizeFast<s16>(ps, o, ps0, ps1, EA, st_scale);
      break;
    default:
      break;
    }
    if (done) [[likely]]
    {
      if constexpr (update)
      {
        if ((ps.Exceptions & EXCEPTION_DSI) == 0)
          ps.gpr[o.ra] = EA;
      }
      const u8* next = self + kSlot + sizeof(PsqOp);
      if constexpr (kNext != nullptr)
        [[clang::musttail]] return kNext(ps, next);
      else
        [[clang::musttail]] return (*reinterpret_cast<const TCb*>(next))(ps, next);
    }
  }
  if constexpr (update)
    [[clang::musttail]] return NWSlowTail<PsqOp, &dr::NWPsq_psq_stu>(ps, self);
  else
    [[clang::musttail]] return NWSlowTail<PsqOp, &dr::NWPsq_psq_st>(ps, self);
}

template <bool update, int kType>
TCb PsqLoadFor(bool w, bool ra)
{
  if constexpr (update)
    return w ? &PsqLoadDR<true, kType, 1, 1> : &PsqLoadDR<true, kType, 0, 1>;
  else if (ra)
    return w ? &PsqLoadDR<false, kType, 1, 1> : &PsqLoadDR<false, kType, 0, 1>;
  else
    return w ? &PsqLoadDR<false, kType, 1, 0> : &PsqLoadDR<false, kType, 0, 0>;
}
template <bool update>
TCb PsqLoadForGQR(u32 gqr, bool w, bool ra)
{
  switch (UGQR(gqr).ld_type)
  {
  case QUANTIZE_FLOAT: return PsqLoadFor<update, QUANTIZE_FLOAT>(w, ra);
  case QUANTIZE_U8: return PsqLoadFor<update, QUANTIZE_U8>(w, ra);
  case QUANTIZE_U16: return PsqLoadFor<update, QUANTIZE_U16>(w, ra);
  case QUANTIZE_S8: return PsqLoadFor<update, QUANTIZE_S8>(w, ra);
  case QUANTIZE_S16: return PsqLoadFor<update, QUANTIZE_S16>(w, ra);
  default: return &PsqLoadDR<update>;
  }
}

TCb NWPsqFastDR(s32 (*generic)(PowerPCState&, const PsqOp&), u32 gqr, const PsqOp& o)
{
  static const bool by_type = [] {
    const char* e = getenv("NW_PSQTYPE");
    return !(e && e[0] == '0');
  }();
  if (generic == &NWPsq_psq_l)
    return by_type ? PsqLoadForGQR<false>(gqr, o.w != 0, o.ra != 0) : &PsqLoadDR<false>;
  if (generic == &NWPsq_psq_lu)
    return by_type ? PsqLoadForGQR<true>(gqr, o.w != 0, true) : &PsqLoadDR<true>;
  if (generic == &NWPsq_psq_st)
    return &PsqStoreDR<false>;
  if (generic == &NWPsq_psq_stu)
    return &PsqStoreDR<true>;
  return nullptr;
}
#endif
#endif

struct DirectOps
{
  Interpreter* interpreter;
  UGeckoInstruction inst;
  u32 current_pc;
};
template <void (*Fn)(Interpreter&, UGeckoInstruction), bool write_pc>
s32 Direct(PowerPCState& ps, const DirectOps& o)
{
  if constexpr (write_pc)
  {
    ps.pc = o.current_pc;
    ps.npc = o.current_pc + 4;
  }
  Fn(*o.interpreter, o.inst);
  return kSlot + sizeof(o);
}

enum : u32
{
  kRsLi = 1,
  kRsAddi,
  kRsOri,
  kRsOr,
  kRsAdd,
  kRsRlwinm,
  kRsCmpi,
  kRsCmpli,
  kRsCmp,
  kRsCmpl,
  kRsLwz,
  kRsLbz,
  kRsLhz,
  kRsStw,
  kRsStb,
  kRsSth,
  kRsLfs,
  kRsLfd,
  kRsStfs,
  kRsStfd,
};
constexpr u32 RsKey(u32 kind, u32 r1, u32 r2, u32 r3)
{
  return (kind << 24) | (r1 << 16) | (r2 << 8) | r3;
}
constexpr u64 CmpExitKey(u32 kind, u32 crf, u32 a, u32 b, u32 pos, u32 expected)
{
  return (u64{kind} << 40) | (u64{crf} << 32) | (a << 24) | (b << 16) | (pos << 8) | expected;
}

enum : u8
{
  kFastB = 1,
  kFastBcCond0 = 2,
  kFastBc = 6,
  kFastBclrAlways = 7,
  kFastBclr = 8,
  kFastBcctr = 9,
};

#if NW_CI_FAST_EXIT && NW_CI_THREADED && NW_CI_BLOCKLINK
using TCb = NW_CI_CALL void (*)(PowerPCState&, const u8*);
struct FastBr
{
  u32 target;
  u32 fallthrough;
  u16 cr_offset;
  u8 bo, bi;
  u32 pad;
};
struct FastEnd
{
  u32 downcount;
  u32 flags;
  u32 num_load_stores;
  u32 num_fp_inst;
};
struct FastLinked
{
  FastBr br;
  FastEnd end;
  const u8* dest[2];
};
struct FastDispatch
{
  FastBr br;
  FastEnd end;
  const JitBaseBlockCache* cache;
};

[[gnu::noinline]] NW_CI_CALL void FastExitSlow(PowerPCState& ps, const u8* end_ptr)
{
  const FastEnd& e = *reinterpret_cast<const FastEnd*>(end_ptr);
  if ((static_cast<u32>(ps.feature_flags) & FEATURE_FLAG_PERFMON) != 0) [[unlikely]]
    PowerPC::UpdatePerformanceMonitor(e.downcount, e.num_load_stores, e.num_fp_inst, ps);
}

template <int kind, bool expected>
[[gnu::always_inline]] inline bool FastTaken(PowerPCState& ps, const FastBr& b)
{
  if constexpr (kind == kFastB)
  {
    return true;
  }
  else if constexpr (kind >= kFastBcCond0 && kind < kFastBcCond0 + 4)
  {
    constexpr int pos = kind - kFastBcCond0;
    u64 v;
    std::memcpy(&v, reinterpret_cast<const u8*>(&ps) + b.cr_offset, sizeof(v));
    bool bit;
    if constexpr (pos == 0)
      bit = ((v >> PowerPC::CR_EMU_LT_BIT) & 1) != 0;
    else if constexpr (pos == 1)
      bit = static_cast<s64>(v) > 0;
    else if constexpr (pos == 2)
      bit = (v & 0xFFFFFFFF) == 0;
    else
      bit = ((v >> PowerPC::CR_EMU_SO_BIT) & 1) != 0;
    return bit == expected;
  }
  else
  {
    const u32 bo = b.bo;
    if ((bo & BO_DONT_DECREMENT_FLAG) == 0)
      CTR(ps)--;
    const bool true_false = ((bo >> 3) & 1) != 0;
    const bool only_counter_check = ((bo >> 4) & 1) != 0;
    const bool only_condition_check = ((bo >> 2) & 1) != 0;
    const u32 ctr_check = ((CTR(ps) != 0) ^ (bo >> 1)) & 1;
    const bool counter = only_condition_check || ctr_check != 0;
    const bool condition = only_counter_check || (ps.cr.GetBit(b.bi) == u32(true_false));
    return counter && condition;
  }
}

#define NW_FAST_EXIT_TAIL(npc_value, dest_value)                                                   \
  {                                                                                                \
    const u32 next_pc = (npc_value);                                                               \
    ps.pc = next_pc;                                                                               \
    ps.npc = next_pc;                                                                              \
    const s32 downcount = ps.downcount - static_cast<s32>(o.end.downcount);                        \
    ps.downcount = downcount;                                                                      \
    if (downcount > 0 &&                                                                           \
        (kFlags != kFlagsFromOperands || static_cast<u32>(ps.feature_flags) == flags)) [[likely]]  \
    {                                                                                              \
      if (const u8* dest = (dest_value)) [[likely]]                                                \
        [[clang::musttail]] return (*reinterpret_cast<const TCb*>(dest))(ps, dest);                \
    }                                                                                              \
    [[clang::musttail]] return FastExitSlow(ps, reinterpret_cast<const u8*>(&o.end));              \
  }

constexpr u32 kFlagsFromOperands = ~0u;
constexpr u32 kFlagsDRIR = FEATURE_FLAG_MSR_DR | FEATURE_FLAG_MSR_IR;

template <int kind, bool lk, bool expected, u32 kFlags>
NW_CI_CALL void FastExitLinked(PowerPCState& ps, const u8* self)
{
  const auto& o = *reinterpret_cast<const FastLinked*>(self + kSlot);
  const u32 flags = kFlags == kFlagsFromOperands ? o.end.flags : kFlags;
  if (FastTaken<kind, expected>(ps, o.br))
  {
    if constexpr (lk)
      LR(ps) = o.br.fallthrough;
    NW_FAST_EXIT_TAIL(o.br.target, o.dest[0])
  }
  NW_FAST_EXIT_TAIL(o.br.fallthrough, o.dest[1])
}

template <bool always, bool lk, u32 kFlags>
NW_CI_CALL void FastExitBclr(PowerPCState& ps, const u8* self)
{
  const auto& o = *reinterpret_cast<const FastDispatch*>(self + kSlot);
  const u32 flags = kFlags == kFlagsFromOperands ? o.end.flags : kFlags;
  bool taken = true;
  if constexpr (!always)
  {
    const u32 bo = o.br.bo;
    if ((bo & BO_DONT_DECREMENT_FLAG) == 0)
      CTR(ps)--;
    const u32 counter = ((bo >> 2) | ((CTR(ps) != 0) ^ (bo >> 1))) & 1;
    const u32 condition = ((bo >> 4) | (ps.cr.GetBit(o.br.bi) == ((bo >> 3) & 1))) & 1;
    taken = (counter & condition) != 0;
  }
  if (taken)
  {
    const u32 target = LR(ps) & (~3);
    if constexpr (lk)
      LR(ps) = o.br.fallthrough;
    NW_FAST_EXIT_TAIL(target, o.cache->LookupFastEntry(target, flags))
  }
  NW_FAST_EXIT_TAIL(o.br.fallthrough, o.cache->LookupFastEntry(o.br.fallthrough, flags))
}
template <bool lk, u32 kFlags>
NW_CI_CALL void FastExitBcctr(PowerPCState& ps, const u8* self)
{
  const auto& o = *reinterpret_cast<const FastDispatch*>(self + kSlot);
  const u32 flags = kFlags == kFlagsFromOperands ? o.end.flags : kFlags;
  const u32 bo = o.br.bo;
  const u32 condition = ((bo >> 4) | (ps.cr.GetBit(o.br.bi) == ((bo >> 3) & 1))) & 1;
  if (condition != 0)
  {
    const u32 target = CTR(ps) & (~3);
    if constexpr (lk)
      LR(ps) = o.br.fallthrough;
    NW_FAST_EXIT_TAIL(target, o.cache->LookupFastEntry(target, flags))
  }
  NW_FAST_EXIT_TAIL(o.br.fallthrough, o.cache->LookupFastEntry(o.br.fallthrough, flags))
}

template <int kind, bool lk, bool expected>
constexpr TCb FastLinkedPick(bool drir)
{
  return drir ? &FastExitLinked<kind, lk, expected, kFlagsDRIR> :
                &FastExitLinked<kind, lk, expected, kFlagsFromOperands>;
}
template <int kind>
TCb FastLinkedFor(bool lk, bool expected, bool drir)
{
  if (lk)
    return expected ? FastLinkedPick<kind, true, true>(drir) : FastLinkedPick<kind, true, false>(drir);
  return expected ? FastLinkedPick<kind, false, true>(drir) : FastLinkedPick<kind, false, false>(drir);
}
struct CmpExitOps
{
  u8 crf, a, b, pad;
  u32 imm;
  FastLinked x;
};
template <int kCmp, int C, int A, int B, int kPos, bool kExpected>
NW_CI_CALL void CmpExit(PowerPCState& ps, const u8* self)
{
  const auto& op = *reinterpret_cast<const CmpExitOps*>(self + kSlot);
  const u32 crf = Reg<C>(op.crf);
  if constexpr (kCmp == 0)
    IntCompare<s32>(ps, crf, s32(ps.gpr[Reg<A>(op.a)]), s32(ps.gpr[Reg<B>(op.b)]));
  else if constexpr (kCmp == 1)
    IntCompare<u32>(ps, crf, ps.gpr[Reg<A>(op.a)], ps.gpr[Reg<B>(op.b)]);
  else if constexpr (kCmp == 2)
    IntCompare<s32>(ps, crf, s32(ps.gpr[Reg<A>(op.a)]), s32(op.imm));
  else if constexpr (kCmp == 3)
    IntCompare<u32>(ps, crf, ps.gpr[Reg<A>(op.a)], op.imm);
  else
    FloatCompare<kCmp == 4>(ps, crf, ps.ps[op.a].PS0AsDouble(), ps.ps[op.b].PS0AsDouble());
  const FastLinked& o = op.x;
  constexpr u32 kFlags = kFlagsDRIR;
  constexpr u32 flags = kFlags;
  const u64 v = ps.cr.fields[crf];
  bool bit;
  if constexpr (kPos == 0)
    bit = ((v >> PowerPC::CR_EMU_LT_BIT) & 1) != 0;
  else if constexpr (kPos == 1)
    bit = static_cast<s64>(v) > 0;
  else if constexpr (kPos == 2)
    bit = (v & 0xFFFFFFFF) == 0;
  else
    bit = ((v >> PowerPC::CR_EMU_SO_BIT) & 1) != 0;
  if (bit == kExpected)
    NW_FAST_EXIT_TAIL(o.br.target, o.dest[0])
  NW_FAST_EXIT_TAIL(o.br.fallthrough, o.dest[1])
}

#undef NW_FAST_EXIT_TAIL

template <int kCmp, int kPos, bool kExpected>
constexpr TCb CmpExitGeneric()
{
  return &CmpExit<kCmp, -1, -1, -1, kPos, kExpected>;
}
template <int kCmp>
TCb CmpExitGenericFor(int pos, bool expected)
{
  switch (pos)
  {
  case 0: return expected ? CmpExitGeneric<kCmp, 0, true>() : CmpExitGeneric<kCmp, 0, false>();
  case 1: return expected ? CmpExitGeneric<kCmp, 1, true>() : CmpExitGeneric<kCmp, 1, false>();
  case 2: return expected ? CmpExitGeneric<kCmp, 2, true>() : CmpExitGeneric<kCmp, 2, false>();
  default: return expected ? CmpExitGeneric<kCmp, 3, true>() : CmpExitGeneric<kCmp, 3, false>();
  }
}

template <bool always>
TCb FastBclrFor(bool lk, bool drir)
{
  if (lk)
    return drir ? &FastExitBclr<always, true, kFlagsDRIR> : &FastExitBclr<always, true, kFlagsFromOperands>;
  return drir ? &FastExitBclr<always, false, kFlagsDRIR> : &FastExitBclr<always, false, kFlagsFromOperands>;
}
#endif

}

#if NW_CI_THREADED && NW_CI_BLOCKLINK
template <auto F>
NW_CI_CALL void CachedInterpreter::NWBranchEndLinked(PowerPC::PowerPCState& ppc_state, const u8* self)
{
  using BranchOperands = OperandsOf<F>;
  const u8* const ops = self + sizeof(AnyCallback);
  [[clang::always_inline]] F(ppc_state, *reinterpret_cast<const BranchOperands*>(ops));
  const auto& end = *reinterpret_cast<const EndBlockLinkedOperands*>(ops + sizeof(BranchOperands));
  if (const u8* dest = EndBlockLinkedNext(ppc_state, end))
    [[clang::musttail]] return (*reinterpret_cast<const TCallback*>(dest))(ppc_state, dest);
}

template <auto F>
NW_CI_CALL void CachedInterpreter::NWBranchEndDispatch(PowerPC::PowerPCState& ppc_state, const u8* self)
{
  using BranchOperands = OperandsOf<F>;
  const u8* const ops = self + sizeof(AnyCallback);
  [[clang::always_inline]] F(ppc_state, *reinterpret_cast<const BranchOperands*>(ops));
  const auto& end =
      *reinterpret_cast<const EndBlockDispatchOperands*>(ops + sizeof(BranchOperands));
  if (const u8* dest = EndBlockDispatchNext(ppc_state, end))
    [[clang::musttail]] return (*reinterpret_cast<const TCallback*>(dest))(ppc_state, dest);
}
#endif

template <auto F>
void CachedInterpreter::NWWriteBranch(const OperandsOf<F>& operands, const NWFastBranch& fast)
{
#if NW_CI_THREADED && NW_CI_BLOCKLINK
  static const bool enabled = [] {
    const char* e = getenv("NW_BRANCH_END");
    return !(e && e[0] == '0');
  }();
  m_nw_fpu_check = {};
  u8* const start = GetWritableCodePtr();
  WriteT<F>(operands);
  if (enabled && !HasWriteFailed())
  {
    m_nw_branch_end = {start, GetWritableCodePtr(), sizeof(operands), &NWBranchEndLinked<F>,
                       &NWBranchEndDispatch<F>, fast};
  }
#else
  WriteT<F>(operands);
#endif
}

bool CachedInterpreter::NWWriteFastExit(int num_exits, u32 exit0, u32 exit1)
{
#if NW_CI_FAST_EXIT && NW_CI_THREADED && NW_CI_BLOCKLINK
  static const bool enabled = [] {
    const char* e = getenv("NW_FASTEXIT");
    return !(e && e[0] == '0');
  }();
  const NWFastBranch f = m_nw_branch_end.fast;
  if (!enabled || f.kind == 0 || !NWCanFuseBranchEnd() || IsProfilingEnabled() ||
      IsDebuggingEnabled())
  {
    return false;
  }
  const u32 flags = static_cast<u32>(js.curBlock->feature_flags);
  const bool dispatch = f.kind == kFastBclrAlways || f.kind == kFastBclr || f.kind == kFastBcctr;
  if ((flags & FEATURE_FLAG_PERFMON) != 0 || dispatch != (num_exits == 0))
    return false;

  const u16 cr_offset = static_cast<u16>(reinterpret_cast<const u8*>(&m_ppc_state.cr.fields[f.field]) -
                                         reinterpret_cast<const u8*>(&m_ppc_state));
  const FastBr br{f.target, f.current_pc + 4, cr_offset, f.bo, f.bi, 0};
  const FastEnd end{js.downcountAmount, flags, js.numLoadStoreInst, js.numFloatingPointInst};
  const bool drir = flags == kFlagsDRIR && !m_nw_block_hle;
  const bool lk = f.lk != 0;
  u8* const start = m_nw_branch_end.start;
  RewindTo(start);
  m_nw_branch_end = {};
  m_nw_fpu_check = {};
  if (dispatch)
  {
    const FastDispatch o{br, end, &m_block_cache};
    TCallback callback;
    if (f.kind == kFastBcctr)
    {
      callback = lk ? (drir ? &FastExitBcctr<true, kFlagsDRIR> : &FastExitBcctr<true, kFlagsFromOperands>) :
                      (drir ? &FastExitBcctr<false, kFlagsDRIR> : &FastExitBcctr<false, kFlagsFromOperands>);
    }
    else
    {
      callback = f.kind == kFastBclrAlways ? FastBclrFor<true>(lk, drir) : FastBclrFor<false>(lk, drir);
    }
    WriteRawT(callback, o);
    return true;
  }
  const bool expected = f.bit != 0;
#if NW_CI_FUSE_CMPEXIT
  static const bool cmp_exit = [] {
    const char* e = getenv("NW_CMPEXIT");
    return !(e && e[0] == '0');
  }();
  const auto& c = m_nw_last_cmp;
  if (cmp_exit && drir && !lk && f.kind >= kFastBcCond0 && f.kind < kFastBcCond0 + 4 &&
      c.start != nullptr && c.end == start && c.address + 4 == f.current_pc && c.crf == f.field)
  {
    static const std::unordered_map<u64, TCallback> s_cmp_exit = [] {
      std::unordered_map<u64, TCallback> m;
#define NW_SI_E(k, c, a, b, pos, x) m[CmpExitKey(k, c, a, b, pos, x)] = &CmpExit<k, c, a, b, pos, x != 0>;
      NW_SI_CMPEXIT(NW_SI_E)
#undef NW_SI_E
      return m;
    }();
    const int pos = f.kind - kFastBcCond0;
    TCallback fused = nullptr;
    if (const auto it = s_cmp_exit.find(CmpExitKey(c.kind, c.crf, c.a, c.b, pos, expected));
        it != s_cmp_exit.end())
    {
      fused = it->second;
    }
    else
    {
      switch (c.kind)
      {
      case 0: fused = CmpExitGenericFor<0>(pos, expected); break;
      case 1: fused = CmpExitGenericFor<1>(pos, expected); break;
      case 2: fused = CmpExitGenericFor<2>(pos, expected); break;
      case 3: fused = CmpExitGenericFor<3>(pos, expected); break;
      case 4: fused = CmpExitGenericFor<4>(pos, expected); break;
      default: fused = CmpExitGenericFor<5>(pos, expected); break;
      }
    }
    u8* const cmp_start = c.start;
    const CmpExitOps o{c.crf, c.a, c.b, 0, c.imm, FastLinked{br, end, {nullptr, nullptr}}};
    m_nw_last_cmp = {};
    RewindTo(cmp_start);
    WriteRawT(fused, o);
    if (!HasWriteFailed())
    {
      for (int i = 0; i < num_exits; i++)
      {
        JitBlock::LinkData ld{};
        ld.exitPtrs = cmp_start + sizeof(AnyCallback) + offsetof(CmpExitOps, x) +
                      offsetof(FastLinked, dest) + i * sizeof(const u8*);
#ifdef _M_ARM_64
        ld.exitFarcode = nullptr;
#endif
        ld.exitAddress = i == 0 ? exit0 : exit1;
        ld.linkStatus = false;
        ld.call = false;
        js.curBlock->linkData.push_back(ld);
      }
    }
    return true;
  }
#endif
  TCallback callback;
  switch (f.kind)
  {
  case kFastB: callback = FastLinkedFor<kFastB>(lk, true, drir); break;
  case kFastBcCond0: callback = FastLinkedFor<kFastBcCond0>(lk, expected, drir); break;
  case kFastBcCond0 + 1: callback = FastLinkedFor<kFastBcCond0 + 1>(lk, expected, drir); break;
  case kFastBcCond0 + 2: callback = FastLinkedFor<kFastBcCond0 + 2>(lk, expected, drir); break;
  case kFastBcCond0 + 3: callback = FastLinkedFor<kFastBcCond0 + 3>(lk, expected, drir); break;
  default: callback = FastLinkedFor<kFastBc>(lk, true, drir); break;
  }
  const FastLinked o{br, end, {nullptr, nullptr}};
  WriteRawT(callback, o);
  if (!HasWriteFailed())
  {
    for (int i = 0; i < num_exits; i++)
    {
      JitBlock::LinkData ld{};
      ld.exitPtrs = start + sizeof(AnyCallback) + offsetof(FastLinked, dest) + i * sizeof(const u8*);
#ifdef _M_ARM_64
      ld.exitFarcode = nullptr;
#endif
      ld.exitAddress = i == 0 ? exit0 : exit1;
      ld.linkStatus = false;
      ld.call = false;
      js.curBlock->linkData.push_back(ld);
    }
  }
  return true;
#else
  return false;
#endif
}

bool CachedInterpreter::NWWriteSpecialized(const PPCAnalyst::CodeOp& op)
{
#if NW_CI_FP
  if (NWWriteFP(op))
    return true;
#endif
#if NW_CI_SPECIALIZED
  if (NWWriteHot(op))
    return true;
#endif
#if NW_CI_DIRECT
  using OpFn = void (*)(Interpreter&, UGeckoInstruction);
  static const std::unordered_map<OpFn, std::array<AnyCallback, 2>> s_direct = [] {
    std::unordered_map<OpFn, std::array<AnyCallback, 2>> m;
#if NW_CI_THREADED
#define NW_CB(F) std::bit_cast<AnyCallback>(&ThreadedAdapter<CallbackCast(F)>)
#else
#define NW_CB(F) AnyCallbackCast(CallbackCast(F))
#endif
#define NW_DIRECT_OP(name)                                                                         \
  m[&Interpreter::name] = {NW_CB((Direct<&Interpreter::name, false>)),                            \
                           NW_CB((Direct<&Interpreter::name, true>))};
#include "Core/PowerPC/CachedInterpreter/CachedInterpreter_NWDirectOps.inc"
#undef NW_DIRECT_OP
#undef NW_CB
    return m;
  }();
  const auto it = s_direct.find(Interpreter::GetInterpreterOp(op.inst));
  if (it != s_direct.end())
  {
    const DirectOps operands{&m_system.GetInterpreter(), op.inst, op.address};
    WriteRawT(std::bit_cast<TCallback>(it->second[op.canEndBlock ? 1 : 0]), operands);
    return true;
  }
#endif
  return false;
}

#if NW_CI_SPECIALIZED
bool CachedInterpreter::NWWriteHot(const PPCAnalyst::CodeOp& op)
{
  static NWMemCtx s_ctx;
  s_ctx.mmu = &m_system.GetMMU();
  s_ctx.memory = &m_system.GetMemory();
  s_ctx.memchecks = &m_system.GetPowerPC().GetMemChecks();
  s_ctx.dbat = m_system.GetMMU().GetDBATTable().data();
#if NW_CI_HOST_DBAT
  m_system.GetMMU().RefreshHostDBATTable();
  s_ctx.host_dbat = m_system.GetMMU().GetHostDBATTable();
  s_ctx.host_offset = m_system.GetMMU().GetHostDBATOffsetTable();
  s_ctx.gp_page = m_system.GetMMU().GetHostGatherPipePage();
#endif
  s_ctx.gpfifo = &m_system.GetGPFifo();
#if NW_CI_CTX_CACHE
  {
    auto& mem = m_system.GetMemory();
    s_ctx.ram = mem.GetRAM();
    s_ctx.exram = mem.GetEXRAM();
    s_ctx.ram_mask = mem.GetRamMask();
    s_ctx.exram_size = mem.GetExRamSizeReal();
    s_ctx.memchk = m_system.GetPowerPC().GetMemChecks().HasAny();
  }
#endif
#if NW_CI_MEM_SPLIT
  s_ctx.fast_ok = m_system.GetMemory().GetRAM() != nullptr &&
                  !m_system.GetPowerPC().GetMemChecks().HasAny();
#endif
  s_ctx.bcspec = [] {
    const char* e = getenv("NW_BCSPEC");
    return !(e && e[0] == '0');
  }();
  s_ctx.gpfast = [] {
    const char* e = getenv("NW_GPFAST");
    return !(e && e[0] == '0');
  }();
  s_ctx.psq = [] {
    const char* e = getenv("NW_PSQ");
    return !(e && e[0] == '0');
  }();
  s_ctx.mem2 = [] {
    const char* e = getenv("NW_MEM2");
    return !(e && e[0] == '0');
  }();
#if NW_CI_MEM_DR && NW_CI_HOST_DBAT
  static const bool mem_dr = [] {
    const char* e = getenv("NW_MEMDR");
    return !(e && e[0] == '0');
  }();
  const bool kdr = mem_dr && (static_cast<u32>(js.curBlock->feature_flags) & FEATURE_FLAG_MSR_DR) != 0 &&
                   !m_accurate_cpu_cache_enabled && !m_ppc_state.m_enable_dcache;
#else
  constexpr bool kdr = false;
#endif
#define NW_WRITE_MEM(ops, ...)                                                                     \
  do                                                                                               \
  {                                                                                                \
    if (kdr)                                                                                       \
      WriteT<CallbackCast(__VA_ARGS__, true>)>(ops);                                               \
    else                                                                                           \
      WriteT<CallbackCast(__VA_ARGS__, false>)>(ops);                                              \
  } while (0)
#define NW_WRITE_MEM1(ops, F)                                                                      \
  do                                                                                               \
  {                                                                                                \
    if (kdr)                                                                                       \
      WriteT<CallbackCast(F<true>)>(ops);                                                          \
    else                                                                                           \
      WriteT<CallbackCast(F<false>)>(ops);                                                         \
  } while (0)
#if NW_CI_REG_SPEC
  static const std::unordered_map<u32, TCallback> s_rs = [] {
    std::unordered_map<u32, TCallback> m;
#define NW_TA(...) std::bit_cast<TCallback>(&ThreadedAdapter<CallbackCast(__VA_ARGS__)>)
#define NW_RS_E1(kind, F, r) m[RsKey(kind, r, 0, 0)] = NW_TA(F<r>);
#define NW_RS_E2(kind, F, r1, r2) m[RsKey(kind, r1, r2, 0)] = NW_TA(F<r1, r2>);
#define NW_RS_E3(kind, F, r1, r2, r3) m[RsKey(kind, r1, r2, r3)] = NW_TA(F<r1, r2, r3>);
#define NW_RS_LI_E(d) NW_RS_E1(kRsLi, Li, d)
#define NW_RS_ADDI_E(d, a) NW_RS_E2(kRsAddi, AddImm, d, a)
#define NW_RS_ORI_E(d, a) NW_RS_E2(kRsOri, OrImm, d, a)
#define NW_RS_OR_E(d, a, b) NW_RS_E3(kRsOr, Or, d, a, b)
#define NW_RS_ADD_E(d, a, b) NW_RS_E3(kRsAdd, Add, d, a, b)
#define NW_RS_RLWINM_E(a, s) NW_RS_E2(kRsRlwinm, Rlwinm, a, s)
#define NW_RS_CMPI_E(c, a) NW_RS_E2(kRsCmpi, Cmpi, c, a)
#define NW_RS_CMPLI_E(c, a) NW_RS_E2(kRsCmpli, Cmpli, c, a)
#define NW_RS_CMP_E(c, a, b) NW_RS_E3(kRsCmp, Cmp, c, a, b)
#define NW_RS_CMPL_E(c, a, b) NW_RS_E3(kRsCmpl, Cmpl, c, a, b)
#define NW_RS_LOAD_E(kind, T, r, a) m[RsKey(kind, r, a, 0)] = &LoadIntDR<T, true, r, a>;
#define NW_RS_LWZ_E(r, a) NW_RS_LOAD_E(kRsLwz, u32, r, a)
#define NW_RS_LBZ_E(r, a) NW_RS_LOAD_E(kRsLbz, u8, r, a)
#define NW_RS_LHZ_E(r, a) NW_RS_LOAD_E(kRsLhz, u16, r, a)
#define NW_RS_STORE_E(kind, T, r, a) m[RsKey(kind, r, a, 0)] = NW_TA(StoreIntA<T, true, true, r, a>);
#define NW_RS_STW_E(r, a) NW_RS_STORE_E(kRsStw, u32, r, a)
#define NW_RS_STB_E(r, a) NW_RS_STORE_E(kRsStb, u8, r, a)
#define NW_RS_STH_E(r, a) NW_RS_STORE_E(kRsSth, u16, r, a)
#define NW_RS_FP_E(kind, F, r, a) m[RsKey(kind, r, a, 0)] = NW_TA(F<true, r, a>);
#define NW_RS_LFS_E(r, a) NW_RS_FP_E(kRsLfs, Lfs, r, a)
#define NW_RS_LFD_E(r, a) NW_RS_FP_E(kRsLfd, Lfd, r, a)
#define NW_RS_STFS_E(r, a) NW_RS_FP_E(kRsStfs, Stfs, r, a)
#define NW_RS_STFD_E(r, a) NW_RS_FP_E(kRsStfd, Stfd, r, a)
    NW_RS_LI(NW_RS_LI_E)
    NW_RS_ADDI(NW_RS_ADDI_E)
    NW_RS_ORI(NW_RS_ORI_E)
    NW_RS_OR(NW_RS_OR_E)
    NW_RS_ADD(NW_RS_ADD_E)
    NW_RS_RLWINM(NW_RS_RLWINM_E)
    NW_RS_CMPI(NW_RS_CMPI_E)
    NW_RS_CMPLI(NW_RS_CMPLI_E)
    NW_RS_CMP(NW_RS_CMP_E)
    NW_RS_CMPL(NW_RS_CMPL_E)
#if NW_CI_MEM_DR
    NW_RS_LWZ(NW_RS_LWZ_E)
    NW_RS_LBZ(NW_RS_LBZ_E)
    NW_RS_LHZ(NW_RS_LHZ_E)
    NW_RS_STW(NW_RS_STW_E)
    NW_RS_STB(NW_RS_STB_E)
    NW_RS_STH(NW_RS_STH_E)
    NW_RS_LFS(NW_RS_LFS_E)
    NW_RS_LFD(NW_RS_LFD_E)
    NW_RS_STFS(NW_RS_STFS_E)
    NW_RS_STFD(NW_RS_STFD_E)
#endif
#undef NW_RS_LI_E
#undef NW_RS_ADDI_E
#undef NW_RS_ORI_E
#undef NW_RS_OR_E
#undef NW_RS_ADD_E
#undef NW_RS_RLWINM_E
#undef NW_RS_CMPI_E
#undef NW_RS_CMPLI_E
#undef NW_RS_CMP_E
#undef NW_RS_CMPL_E
#undef NW_RS_LOAD_E
#undef NW_RS_LWZ_E
#undef NW_RS_LBZ_E
#undef NW_RS_LHZ_E
#undef NW_RS_STORE_E
#undef NW_RS_STW_E
#undef NW_RS_STB_E
#undef NW_RS_STH_E
#undef NW_RS_FP_E
#undef NW_RS_LFS_E
#undef NW_RS_LFD_E
#undef NW_RS_STFS_E
#undef NW_RS_STFD_E
#undef NW_RS_E1
#undef NW_RS_E2
#undef NW_RS_E3
#undef NW_TA
    return m;
  }();
  static const bool rs_enabled = [] {
    const char* e = getenv("NW_REGSPEC");
    return !(e && e[0] == '0');
  }();
#endif
  auto pair_ok = [&](u32 kind, u32 r1, u32 r2) -> bool {
#if NW_CI_REG_SPEC
    if (!rs_enabled)
      return true;
    const UGeckoInstruction n = (&op + 1)->inst;
    u32 next_kind = kind;
    if (kind == kRsLi || kind == kRsAddi)
      next_kind = n.RA == 0 ? kRsLi : kRsAddi;
    const u32 n1 = n.RD, n2 = next_kind == kRsLi ? 0 : n.RA;
    if (kind == kRsLwz || kind == kRsStw)
      return !kdr || (!s_rs.contains(RsKey(kind, r1, r2, 0)) && !s_rs.contains(RsKey(kind, n1, n2, 0)));
    return !s_rs.contains(RsKey(kind, r1, r2, 0)) && !s_rs.contains(RsKey(next_kind, n1, n2, 0));
#else
    return true;
#endif
  };
  auto write_rs = [&](u32 kind, u32 r1, u32 r2, u32 r3, const auto& operands) -> bool {
#if NW_CI_REG_SPEC
    if (!rs_enabled || (m_nw_fpu_check.start != nullptr && m_nw_fpu_check.end == GetCodePtr()))
      return false;
    const auto it = s_rs.find(RsKey(kind, r1, r2, r3));
    if (it == s_rs.end())
      return false;
    m_nw_fpu_check = {};
    WriteRawT(it->second, operands);
    return true;
#else
    return false;
#endif
  };

  const UGeckoInstruction inst = op.inst;
  const u32 pc = op.address;
  auto mem = [&](u8 r) { return MemOp{&s_ctx, r, u8(inst.RA), 0, 0, u32(s32(inst.SIMM_16))}; };
  auto branch = [&](u32 target, u8 bo, u8 bi, u8 lk) {
    return BranchOp{&m_system.GetInterpreter(),
                    Interpreter::GetInterpreterOp(inst),
                    &m_system.GetPowerPC().GetBranchWatch(),
                    pc,
                    target,
                    inst,
                    bo,
                    bi,
                    lk,
                    0};
  };
  auto fast_branch = [&](u8 kind, u32 target, u8 bo, u8 bi, u8 lk) {
    NWFastBranch f{};
#if NW_CI_FAST_EXIT && NW_CI_THREADED && NW_CI_BLOCKLINK
    if (!m_system.GetPowerPC().GetBranchWatch().GetRecordingActive())
      f = {kind, u8(bi >> 2), u8((bo >> 3) & 1), lk, bo, bi, pc, target};
#endif
    return f;
  };

#if NW_CI_PSQ
  if (s_ctx.psq)
  {
#if NW_CI_MEM_DR
    static const bool psq_fast = [] {
      const char* e = getenv("NW_PSQFAST");
      return !(e && e[0] == '0');
    }();
#endif
    using OpFn = void (*)(Interpreter&, UGeckoInstruction);
    using PsqFn = s32 (*)(PowerPCState&, const PsqOp&);
    static const std::unordered_map<OpFn, std::pair<PsqFn, bool>> s_psq = [] {
      std::unordered_map<OpFn, std::pair<PsqFn, bool>> m;
      m[&Interpreter::psq_l] = {&NWPsq_psq_l, false};
      m[&Interpreter::psq_lu] = {&NWPsq_psq_lu, false};
      m[&Interpreter::psq_st] = {&NWPsq_psq_st, false};
      m[&Interpreter::psq_stu] = {&NWPsq_psq_stu, false};
      m[&Interpreter::psq_lx] = {&NWPsq_psq_lx, true};
      m[&Interpreter::psq_stx] = {&NWPsq_psq_stx, true};
      m[&Interpreter::psq_lux] = {&NWPsq_psq_lux, true};
      m[&Interpreter::psq_stux] = {&NWPsq_psq_stux, true};
      return m;
    }();
    const auto it = s_psq.find(Interpreter::GetInterpreterOp(inst));
    if (it != s_psq.end() && !op.canEndBlock)
    {
      const bool x = it->second.second;
      const PsqOp o{&s_ctx, u8(inst.RD), u8(inst.RA), u8(inst.RB), u8(x ? inst.Ix : inst.I),
                    u8(x ? inst.Wx : inst.W), 0, 0, 0, s32(inst.SIMM_12), 0};
#if NW_CI_MEM_DR
      const u32 gqr = m_ppc_state.spr[SPR_GQR0 + o.i];
#define NW_PSQ_DR(name)                                                                            \
  if (kdr)                                                                                         \
  {                                                                                                \
    if (const TCallback fast = psq_fast ? NWPsqFastDR(&NWPsq_##name, gqr, o) : nullptr)           \
      WriteRawT(fast, o);                                                                          \
    else                                                                                           \
      WriteT<CallbackCast(dr::NWPsq_##name)>(o);                                                   \
    return true;                                                                                   \
  }
#else
#define NW_PSQ_DR(name)
#endif
#define NW_PSQ_CASE(name)                                                                          \
  if (it->second.first == &NWPsq_##name)                                                           \
  {                                                                                                \
    NW_PSQ_DR(name)                                                                                \
    WriteT<CallbackCast(NWPsq_##name)>(o);                                                         \
    return true;                                                                                   \
  }
      NW_PSQ_OPS(NW_PSQ_CASE)
#undef NW_PSQ_CASE
#undef NW_PSQ_DR
    }
  }
#endif
#if NW_CI_MEM_FORMS
  if (!op.canEndBlock)
  {
    using OpFn = void (*)(Interpreter&, UGeckoInstruction);
#if NW_CI_THREADED
#define NW_CB(F) std::bit_cast<TCallback>(&ThreadedAdapter<CallbackCast(F)>)
#else
#define NW_CB(F) std::bit_cast<TCallback>(AnyCallbackCast(CallbackCast(F)))
#endif
#define NW_CB2(...)                                                                                \
  std::array<TCallback, 2>                                                                         \
  {                                                                                                \
    NW_CB((__VA_ARGS__, false>)), NW_CB((__VA_ARGS__, true>))                                      \
  }
    static const std::unordered_map<OpFn, std::array<TCallback, 2>> s_forms = [] {
      std::unordered_map<OpFn, std::array<TCallback, 2>> m;
      m[&Interpreter::lwzu] = NW_CB2(LoadIntN<u32, false, kEAU);
      m[&Interpreter::lbzu] = NW_CB2(LoadIntN<u8, false, kEAU);
      m[&Interpreter::lhzu] = NW_CB2(LoadIntN<u16, false, kEAU);
      m[&Interpreter::lha] = NW_CB2(LoadIntN<u16, true, kEAD);
      m[&Interpreter::lhau] = NW_CB2(LoadIntN<u16, true, kEAU);
      m[&Interpreter::lwzx] = NW_CB2(LoadIntN<u32, false, kEAX);
      m[&Interpreter::lwzux] = NW_CB2(LoadIntN<u32, false, kEAUX);
      m[&Interpreter::lbzx] = NW_CB2(LoadIntN<u8, false, kEAX);
      m[&Interpreter::lbzux] = NW_CB2(LoadIntN<u8, false, kEAUX);
      m[&Interpreter::lhzx] = NW_CB2(LoadIntN<u16, false, kEAX);
      m[&Interpreter::lhzux] = NW_CB2(LoadIntN<u16, false, kEAUX);
      m[&Interpreter::lhax] = NW_CB2(LoadIntN<u16, true, kEAX);
      m[&Interpreter::lhaux] = NW_CB2(LoadIntN<u16, true, kEAUX);
      m[&Interpreter::stbu] = NW_CB2(StoreIntN<u8, kEAU);
      m[&Interpreter::sthu] = NW_CB2(StoreIntN<u16, kEAU);
      m[&Interpreter::stwx] = NW_CB2(StoreIntN<u32, kEAX);
      m[&Interpreter::stwux] = NW_CB2(StoreIntN<u32, kEAUX);
      m[&Interpreter::stbx] = NW_CB2(StoreIntN<u8, kEAX);
      m[&Interpreter::stbux] = NW_CB2(StoreIntN<u8, kEAUX);
      m[&Interpreter::sthx] = NW_CB2(StoreIntN<u16, kEAX);
      m[&Interpreter::sthux] = NW_CB2(StoreIntN<u16, kEAUX);
      m[&Interpreter::lfsu] = NW_CB2(LoadFloatN<false, kEAU);
      m[&Interpreter::lfsx] = NW_CB2(LoadFloatN<false, kEAX);
      m[&Interpreter::lfsux] = NW_CB2(LoadFloatN<false, kEAUX);
      m[&Interpreter::lfdu] = NW_CB2(LoadFloatN<true, kEAU);
      m[&Interpreter::lfdx] = NW_CB2(LoadFloatN<true, kEAX);
      m[&Interpreter::lfdux] = NW_CB2(LoadFloatN<true, kEAUX);
      m[&Interpreter::stfsu] = NW_CB2(StoreFloatN<false, kEAU);
      m[&Interpreter::stfsx] = NW_CB2(StoreFloatN<false, kEAX);
      m[&Interpreter::stfsux] = NW_CB2(StoreFloatN<false, kEAUX);
      m[&Interpreter::stfdu] = NW_CB2(StoreFloatN<true, kEAU);
      m[&Interpreter::stfdx] = NW_CB2(StoreFloatN<true, kEAX);
      m[&Interpreter::stfdux] = NW_CB2(StoreFloatN<true, kEAUX);
      return m;
    }();
    const OpFn fn = Interpreter::GetInterpreterOp(inst);
    if (const auto it = s_forms.find(fn); it != s_forms.end())
    {
      const MemOpN n{&s_ctx, u8(inst.RD), u8(inst.RA), u8(inst.RB), 0, u32(s32(inst.SIMM_16))};
      WriteRawT(it->second[kdr ? 1 : 0], n);
      return true;
    }
    if (fn == &Interpreter::mtspr || fn == &Interpreter::mfspr)
    {
      const u32 index = fn == &Interpreter::mtspr ? (inst.SPRU << 5) | (inst.SPRL & 0x1F) :
                                                    ((inst.SPR & 0x1F) << 5) + ((inst.SPR >> 5) & 0x1F);
      const bool user_ok = index == SPR_LR || index == SPR_CTR;
      if (user_ok || (index >= SPR_GQR0 && index < SPR_GQR0 + 8))
      {
        const SprOp o{&m_system.GetInterpreter(), fn, inst, u16(index), u8(inst.RD), u8(user_ok)};
        if (fn == &Interpreter::mtspr)
          WriteT<CallbackCast(Mtspr)>(o);
        else
          WriteT<CallbackCast(Mfspr)>(o);
        return true;
      }
    }
    if (fn == &Interpreter::dcbi)
    {
      WriteT<CallbackCast(Dcbi)>(
          {&s_ctx, &m_system.GetInterpreter(), fn, inst, u8(inst.RA), u8(inst.RB), 0, 0});
      return true;
    }
#undef NW_CB2
#undef NW_CB
  }
#endif
  switch (inst.OPCD)
  {
  case 14:
  case 15:
  {
    const u32 imm = inst.OPCD == 14 ? u32(s32(inst.SIMM_16)) : u32(inst.SIMM_16 << 16);
#if NW_CI_FUSE_PAIRS
    if (m_nw_pending_pair.valid && m_nw_pending_pair.kind == 3)
    {
      const auto& pp = m_nw_pending_pair;
      const RegImm2 o{{pp.r, pp.a, 0, 0, pp.imm}, {u8(inst.RD), u8(inst.RA), 0, 0, imm}};
      const bool li1 = pp.a == 0, li2 = inst.RA == 0;
      if (li1 && li2)
        WriteT<CallbackCast(AddImm2<true, true>)>(o);
      else if (li1)
        WriteT<CallbackCast(AddImm2<true, false>)>(o);
      else if (li2)
        WriteT<CallbackCast(AddImm2<false, true>)>(o);
      else
        WriteT<CallbackCast(AddImm2<false, false>)>(o);
      m_nw_pending_pair.valid = false;
      return true;
    }
    if (NWDeferPair(op, 3) &&
        pair_ok(inst.RA == 0 ? kRsLi : kRsAddi, inst.RD, inst.RA == 0 ? 0 : inst.RA))
    {
      m_nw_pending_pair = {true, 3, u8(inst.RD), u8(inst.RA), imm};
      return true;
    }
#endif
    if (inst.RA == 0)
    {
      const RegImm o{u8(inst.RD), 0, 0, 0, imm};
      if (!write_rs(kRsLi, inst.RD, 0, 0, o))
        WriteT<CallbackCast(Li<>)>(o);
    }
    else
    {
      const RegImm o{u8(inst.RD), u8(inst.RA), 0, 0, imm};
      if (!write_rs(kRsAddi, inst.RD, inst.RA, 0, o))
        WriteT<CallbackCast(AddImm<>)>(o);
    }
    return true;
  }
  case 24:
  case 25:
  {
    const u32 imm = inst.OPCD == 24 ? u32(inst.UIMM) : (u32(inst.UIMM) << 16);
    const RegImm o{u8(inst.RA), u8(inst.RS), 0, 0, imm};
    if (!write_rs(kRsOri, inst.RA, inst.RS, 0, o))
      WriteT<CallbackCast(OrImm<>)>(o);
    return true;
  }
  case 20:
    if (inst.Rc)
      return false;
    WriteT<CallbackCast(Rlwimi)>(
        {u8(inst.RA), u8(inst.RS), u8(inst.SH), 0, MakeRotationMask(inst.MB, inst.ME)});
    return true;
  case 21:
    if (inst.Rc)
    {
      WriteT<CallbackCast(RlwinmRc)>(
          {u8(inst.RA), u8(inst.RS), u8(inst.SH), 0, MakeRotationMask(inst.MB, inst.ME)});
      return true;
    }
  {
    const RotImm o{u8(inst.RA), u8(inst.RS), u8(inst.SH), 0, MakeRotationMask(inst.MB, inst.ME)};
    if (!write_rs(kRsRlwinm, inst.RA, inst.RS, 0, o))
      WriteT<CallbackCast(Rlwinm<>)>(o);
    return true;
  }
  case 11:
    if (NWDeferCmp(op, 2, u8(inst.CRFD), u8(inst.RA), 0, u32(s32(inst.SIMM_16))))
      return true;
  {
    const RegImm o{0, u8(inst.RA), u8(inst.CRFD), 0, u32(s32(inst.SIMM_16))};
    u8* const cmp_start = GetWritableCodePtr();
    if (!write_rs(kRsCmpi, inst.CRFD, inst.RA, 0, o))
      WriteT<CallbackCast(Cmpi<>)>(o);
    m_nw_last_cmp = {cmp_start, GetWritableCodePtr(), pc, 2, u8(inst.CRFD), u8(inst.RA), 0, u32(s32(inst.SIMM_16))};
    return true;
  }
  case 10:
    if (NWDeferCmp(op, 3, u8(inst.CRFD), u8(inst.RA), 0, u32(inst.UIMM)))
      return true;
  {
    const RegImm o{0, u8(inst.RA), u8(inst.CRFD), 0, u32(inst.UIMM)};
    u8* const cmp_start = GetWritableCodePtr();
    if (!write_rs(kRsCmpli, inst.CRFD, inst.RA, 0, o))
      WriteT<CallbackCast(Cmpli<>)>(o);
    m_nw_last_cmp = {cmp_start, GetWritableCodePtr(), pc, 3, u8(inst.CRFD), u8(inst.RA), 0, u32(inst.UIMM)};
    return true;
  }
  case 63:
    if (inst.SUBOP10 == 0 || inst.SUBOP10 == 32)
    {
      const bool ordered = inst.SUBOP10 == 32;
      const RegReg o{0, u8(inst.FA), u8(inst.FB), u8(inst.CRFD), 0};
      const bool absorbs_check =
          m_nw_fpu_check.start != nullptr && m_nw_fpu_check.end == GetCodePtr();
      u8* const cmp_start = GetWritableCodePtr();
      if (ordered)
        WriteT<CallbackCast(Fcmp<true>)>(o);
      else
        WriteT<CallbackCast(Fcmp<false>)>(o);
      if (!absorbs_check)
      {
        m_nw_last_cmp = {cmp_start, GetWritableCodePtr(), pc, u8(ordered ? 4 : 5), u8(inst.CRFD),
                         u8(inst.FA), u8(inst.FB), 0};
      }
      return true;
    }
    return false;
  case 31:
    switch (inst.SUBOP10)
    {
    case 444:
      if (inst.Rc)
        return false;
    {
      const RegReg o{u8(inst.RA), u8(inst.RS), u8(inst.RB), 0, 0};
      if (!write_rs(kRsOr, inst.RA, inst.RS, inst.RB, o))
        WriteT<CallbackCast(Or<>)>(o);
      return true;
    }
    case 266:
      if (inst.Rc)
        return false;
    {
      const RegReg o{u8(inst.RD), u8(inst.RA), u8(inst.RB), 0, 0};
      if (!write_rs(kRsAdd, inst.RD, inst.RA, inst.RB, o))
        WriteT<CallbackCast(Add<>)>(o);
      return true;
    }
    case 0:
      if (NWDeferCmp(op, 0, u8(inst.CRFD), u8(inst.RA), u8(inst.RB), 0))
        return true;
    {
      const RegReg o{0, u8(inst.RA), u8(inst.RB), u8(inst.CRFD), 0};
      u8* const cmp_start = GetWritableCodePtr();
      if (!write_rs(kRsCmp, inst.CRFD, inst.RA, inst.RB, o))
        WriteT<CallbackCast(Cmp<>)>(o);
      m_nw_last_cmp = {cmp_start, GetWritableCodePtr(), pc, 0, u8(inst.CRFD), u8(inst.RA), u8(inst.RB), 0};
      return true;
    }
    case 32:
      if (NWDeferCmp(op, 1, u8(inst.CRFD), u8(inst.RA), u8(inst.RB), 0))
        return true;
    {
      const RegReg o{0, u8(inst.RA), u8(inst.RB), u8(inst.CRFD), 0};
      u8* const cmp_start = GetWritableCodePtr();
      if (!write_rs(kRsCmpl, inst.CRFD, inst.RA, inst.RB, o))
        WriteT<CallbackCast(Cmpl<>)>(o);
      m_nw_last_cmp = {cmp_start, GetWritableCodePtr(), pc, 1, u8(inst.CRFD), u8(inst.RA), u8(inst.RB), 0};
      return true;
    }
    default:
      return false;
    }
  case 32:
#if NW_CI_FUSE_PAIRS
    if (m_nw_pending_pair.valid && m_nw_pending_pair.kind == 1)
    {
      const auto& pp = m_nw_pending_pair;
      const MemOp2 o2{MemOp{&s_ctx, pp.r, pp.a, 0, 0, pp.imm}, mem(u8(inst.RD))};
#if NW_CI_MEM_DR
      if (kdr)
        WriteRawT(&LoadInt2DR, o2);
      else
#endif
        WriteT<CallbackCast(LoadInt2)>(o2);
      m_nw_pending_pair.valid = false;
      return true;
    }
    if (inst.RA != 0 && NWDeferPair(op, 1) && pair_ok(kRsLwz, inst.RD, inst.RA))
    {
      m_nw_pending_pair = {true, 1, u8(inst.RD), u8(inst.RA), u32(s32(inst.SIMM_16))};
      return true;
    }
#endif
#if NW_CI_MEM_SPLIT
#if NW_CI_MEM_DR
    if (kdr && inst.RA != 0 && write_rs(kRsLwz, inst.RD, inst.RA, 0, mem(u8(inst.RD))))
      return true;
    if (kdr)
      WriteRawT(inst.RA != 0 ? &LoadIntDR<u32, true> : &LoadIntDR<u32, false>, mem(u8(inst.RD)));
    else
#endif
    if (inst.RA != 0)
      WriteT<CallbackCast(LoadIntA<u32, true>)>(mem(u8(inst.RD)));
    else
      WriteT<CallbackCast(LoadIntA<u32, false>)>(mem(u8(inst.RD)));
#else
    WriteT<CallbackCast(LoadInt<u32>)>(mem(u8(inst.RD)));
#endif
    return true;
  case 34:
#if NW_CI_MEM_SPLIT
#if NW_CI_MEM_DR
    if (kdr && inst.RA != 0 && write_rs(kRsLbz, inst.RD, inst.RA, 0, mem(u8(inst.RD))))
      return true;
    if (kdr)
      WriteRawT(inst.RA != 0 ? &LoadIntDR<u8, true> : &LoadIntDR<u8, false>, mem(u8(inst.RD)));
    else
#endif
    if (inst.RA != 0)
      WriteT<CallbackCast(LoadIntA<u8, true>)>(mem(u8(inst.RD)));
    else
      WriteT<CallbackCast(LoadIntA<u8, false>)>(mem(u8(inst.RD)));
#else
    WriteT<CallbackCast(LoadInt<u8>)>(mem(u8(inst.RD)));
#endif
    return true;
  case 40:
#if NW_CI_MEM_SPLIT
#if NW_CI_MEM_DR
    if (kdr && inst.RA != 0 && write_rs(kRsLhz, inst.RD, inst.RA, 0, mem(u8(inst.RD))))
      return true;
    if (kdr)
      WriteRawT(inst.RA != 0 ? &LoadIntDR<u16, true> : &LoadIntDR<u16, false>, mem(u8(inst.RD)));
    else
#endif
    if (inst.RA != 0)
      WriteT<CallbackCast(LoadIntA<u16, true>)>(mem(u8(inst.RD)));
    else
      WriteT<CallbackCast(LoadIntA<u16, false>)>(mem(u8(inst.RD)));
#else
    WriteT<CallbackCast(LoadInt<u16>)>(mem(u8(inst.RD)));
#endif
    return true;
  case 36:
#if NW_CI_FUSE_PAIRS
    if (m_nw_pending_pair.valid && m_nw_pending_pair.kind == 2)
    {
      const auto& pp = m_nw_pending_pair;
      NW_WRITE_MEM1((MemOp2{MemOp{&s_ctx, pp.r, pp.a, 0, 0, pp.imm}, mem(u8(inst.RS))}), StoreInt2);
      m_nw_pending_pair.valid = false;
      return true;
    }
    if (inst.RA != 0 && NWDeferPair(op, 2) && pair_ok(kRsStw, inst.RS, inst.RA))
    {
      m_nw_pending_pair = {true, 2, u8(inst.RS), u8(inst.RA), u32(s32(inst.SIMM_16))};
      return true;
    }
#endif
#if NW_CI_MEM_SPLIT
    if (kdr && inst.RA != 0 && write_rs(kRsStw, inst.RS, inst.RA, 0, mem(u8(inst.RS))))
      return true;
    if (inst.RA != 0)
      NW_WRITE_MEM(mem(u8(inst.RS)), StoreIntA<u32, true);
    else
      NW_WRITE_MEM(mem(u8(inst.RS)), StoreIntA<u32, false);
#else
    WriteT<CallbackCast(StoreInt<u32>)>(mem(u8(inst.RS)));
#endif
    return true;
  case 38:
#if NW_CI_MEM_SPLIT
    if (kdr && inst.RA != 0 && write_rs(kRsStb, inst.RS, inst.RA, 0, mem(u8(inst.RS))))
      return true;
    if (inst.RA != 0)
      NW_WRITE_MEM(mem(u8(inst.RS)), StoreIntA<u8, true);
    else
      NW_WRITE_MEM(mem(u8(inst.RS)), StoreIntA<u8, false);
#else
    WriteT<CallbackCast(StoreInt<u8>)>(mem(u8(inst.RS)));
#endif
    return true;
  case 44:
#if NW_CI_MEM_SPLIT
    if (kdr && inst.RA != 0 && write_rs(kRsSth, inst.RS, inst.RA, 0, mem(u8(inst.RS))))
      return true;
    if (inst.RA != 0)
      NW_WRITE_MEM(mem(u8(inst.RS)), StoreIntA<u16, true);
    else
      NW_WRITE_MEM(mem(u8(inst.RS)), StoreIntA<u16, false);
#else
    WriteT<CallbackCast(StoreInt<u16>)>(mem(u8(inst.RS)));
#endif
    return true;
  case 37:
    NW_WRITE_MEM1(mem(u8(inst.RS)), Stwu);
    return true;
  case 48:
    if (kdr && write_rs(kRsLfs, inst.FD, inst.RA, 0, mem(u8(inst.FD))))
      return true;
    NW_WRITE_MEM1(mem(u8(inst.FD)), Lfs);
    return true;
  case 50:
    if (kdr && write_rs(kRsLfd, inst.FD, inst.RA, 0, mem(u8(inst.FD))))
      return true;
    NW_WRITE_MEM1(mem(u8(inst.FD)), Lfd);
    return true;
  case 52:
    if (kdr && write_rs(kRsStfs, inst.FS, inst.RA, 0, mem(u8(inst.FS))))
      return true;
    NW_WRITE_MEM1(mem(u8(inst.FS)), Stfs);
    return true;
  case 54:
    if (kdr && write_rs(kRsStfd, inst.FS, inst.RA, 0, mem(u8(inst.FS))))
      return true;
    NW_WRITE_MEM1(mem(u8(inst.FS)), Stfd);
    return true;
  case 18:
  {
    if (!op.canEndBlock)
      return false;
    const u32 target = u32(SignExt26(inst.LI << 2)) + (inst.AA ? 0 : pc);
    NWWriteBranch<CallbackCast(B)>(branch(target, 0, 0, u8(inst.LK)),
                                   fast_branch(kFastB, target, 0, 0, u8(inst.LK)));
    return true;
  }
  case 16:
  {
    if (!op.canEndBlock)
      return false;
    const u32 target = u32(SignExt16(s16(inst.BD << 2))) + (inst.AA ? 0 : pc);
#if NW_CI_FUSE_CMPBC
    if (m_nw_pending_cmp.valid)
    {
      const auto& pc_ = m_nw_pending_cmp;
      const CmpBcOp fused{branch(target, u8(inst.BO), u8(inst.BI), u8(inst.LK)), pc_.crf, pc_.a,
                          pc_.b, 0, pc_.imm};
      switch (pc_.kind)
      {
      case 0: WriteT<CallbackCast(CmpBc<0>)>(fused); break;
      case 1: WriteT<CallbackCast(CmpBc<1>)>(fused); break;
      case 2: WriteT<CallbackCast(CmpBc<2>)>(fused); break;
      default: WriteT<CallbackCast(CmpBc<3>)>(fused); break;
      }
      m_nw_pending_cmp.valid = false;
      return true;
    }
#endif
#if NW_CI_BC_SPEC
    if (s_ctx.bcspec && (inst.BO & 0x14) == 0x04)
    {
      const auto br = branch(target, u8(inst.BO), u8(inst.BI), u8(inst.LK));
      const auto fb = fast_branch(u8(kFastBcCond0 + (inst.BI & 3)), target, u8(inst.BO),
                                  u8(inst.BI), u8(inst.LK));
      switch (inst.BI & 3)
      {
      case 0: NWWriteBranch<CallbackCast(BcCond<0>)>(br, fb); break;
      case 1: NWWriteBranch<CallbackCast(BcCond<1>)>(br, fb); break;
      case 2: NWWriteBranch<CallbackCast(BcCond<2>)>(br, fb); break;
      default: NWWriteBranch<CallbackCast(BcCond<3>)>(br, fb); break;
      }
      return true;
    }
#endif
    NWWriteBranch<CallbackCast(Bc)>(branch(target, u8(inst.BO), u8(inst.BI), u8(inst.LK)),
                                    fast_branch(kFastBc, target, u8(inst.BO), u8(inst.BI),
                                                u8(inst.LK)));
    return true;
  }
  case 19:
    if (inst.SUBOP10 == 16 && op.canEndBlock)
    {
#if NW_CI_BC_SPEC
      if (s_ctx.bcspec && (inst.BO_2 & 0x14) == 0x14)
      {
        NWWriteBranch<CallbackCast(BclrAlways)>(
            branch(0, u8(inst.BO_2), u8(inst.BI_2), u8(inst.LK_3)),
            fast_branch(kFastBclrAlways, 0, u8(inst.BO_2), u8(inst.BI_2), u8(inst.LK_3)));
        return true;
      }
#endif
      NWWriteBranch<CallbackCast(Bclr)>(
          branch(0, u8(inst.BO_2), u8(inst.BI_2), u8(inst.LK_3)),
          fast_branch(kFastBclr, 0, u8(inst.BO_2), u8(inst.BI_2), u8(inst.LK_3)));
      return true;
    }
    if (inst.SUBOP10 == 528 && op.canEndBlock && (inst.BO_2 & BO_DONT_DECREMENT_FLAG) != 0)
    {
      NWWriteBranch<CallbackCast(Bcctr)>(
          branch(0, u8(inst.BO_2), u8(inst.BI_2), u8(inst.LK_3)),
          fast_branch(kFastBcctr, 0, u8(inst.BO_2), u8(inst.BI_2), u8(inst.LK_3)));
      return true;
    }
    return false;
  default:
    return false;
  }
}

#undef NW_WRITE_MEM
#undef NW_WRITE_MEM1

bool CachedInterpreter::NWDeferPair(const PPCAnalyst::CodeOp& op, u8 kind)
{
#if NW_CI_FUSE_PAIRS
  static const bool enabled = [] {
    const char* e = getenv("NW_PAIRS");
    return !(e && e[0] == '0');
  }();
  if (!enabled || js.instructionsLeft == 0 || m_nw_pending_pair.valid || m_nw_pending_cmp.valid)
    return false;
  const PPCAnalyst::CodeOp* next = &op + 1;
  if (next->skip || next->canEndBlock || op.canEndBlock || next->address != op.address + 4)
    return false;
  if (IsDebuggingEnabled() || IsProfilingEnabled())
    return false;
  if (HLE::TryReplaceFunction(m_ppc_symbol_db, next->address, PowerPC::CoreMode::JIT))
    return false;
  const UGeckoInstruction n = next->inst;
  switch (kind)
  {
  case 1:
    return n.OPCD == 32 && n.RA != 0;
  case 2:
    return n.OPCD == 36 && n.RA != 0;
  case 3:
    return n.OPCD == 14 || n.OPCD == 15;
  default:
    return false;
  }
#else
  return false;
#endif
}

bool CachedInterpreter::NWDeferCmp(const PPCAnalyst::CodeOp& op, u8 kind, u8 crf, u8 a, u8 b,
                                   u32 imm)
{
#if NW_CI_FUSE_CMPBC
  const PPCAnalyst::CodeOp* next = &op + 1;
  if (js.instructionsLeft == 0 || next->skip || !next->canEndBlock || next->inst.OPCD != 16)
    return false;
  if (IsDebuggingEnabled() || IsProfilingEnabled())
    return false;
  if (op.canEndBlock || next->address != op.address + 4)
    return false;
  if (HLE::TryReplaceFunction(m_ppc_symbol_db, next->address, PowerPC::CoreMode::JIT))
    return false;
  m_nw_pending_cmp = {true, kind, crf, a, b, imm};
  return true;
#else
  return false;
#endif
}
#endif

#endif

#if NW_CI_SPECIALIZED && NW_CI_PSQ
#include <random>
int NWPsqSelfTest(u64 iterations, u64 seed)
{
  auto& system = Core::System::GetInstance();
  auto& memory = system.GetMemory();
  system.SetIsWii(true);
  if (memory.GetRAM() == nullptr)
    memory.Init();
  Interpreter& interp = system.GetInterpreter();
  PowerPCState& ps = system.GetPPCState();
  NWMemCtx ctx{&system.GetMMU(), &memory, &system.GetPowerPC().GetMemChecks(),
               system.GetMMU().GetDBATTable().data(),
#if NW_CI_HOST_DBAT
               system.GetMMU().GetHostDBATTable(), system.GetMMU().GetHostDBATOffsetTable(),
               system.GetMMU().GetHostGatherPipePage(),
#endif
               &system.GetGPFifo(), true, true};
#if NW_CI_CTX_CACHE
  ctx.ram = memory.GetRAM();
  ctx.exram = memory.GetEXRAM();
  ctx.ram_mask = memory.GetRamMask();
  ctx.exram_size = memory.GetExRamSizeReal();
  ctx.memchk = false;
#if NW_CI_MEM_SPLIT
  ctx.fast_ok = ctx.ram != nullptr;
#endif
#endif
  std::mt19937_64 rng(seed);
  struct Entry
  {
    const char* name;
    void (*ref)(Interpreter&, UGeckoInstruction);
    s32 (*mine)(PowerPCState&, const PsqOp&);
    bool x, update;
    u64 runs = 0, bad = 0;
  };
  std::vector<Entry> ops = {
      {"psq_l", &Interpreter::psq_l, &NWPsq_psq_l, false, false},
      {"psq_lu", &Interpreter::psq_lu, &NWPsq_psq_lu, false, true},
      {"psq_st", &Interpreter::psq_st, &NWPsq_psq_st, false, false},
      {"psq_stu", &Interpreter::psq_stu, &NWPsq_psq_stu, false, true},
      {"psq_lx", &Interpreter::psq_lx, &NWPsq_psq_lx, true, false},
      {"psq_stx", &Interpreter::psq_stx, &NWPsq_psq_stx, true, false},
      {"psq_lux", &Interpreter::psq_lux, &NWPsq_psq_lux, true, true},
      {"psq_stux", &Interpreter::psq_stux, &NWPsq_psq_stux, true, true}};
  const std::vector<u64> edges = {0, 0x8000000000000000, 1, 0x7FF0000000000000, 0xFFF0000000000000,
                                  0x7FF8000000000000, 0x7FF0000000000001, 0x3FF0000000000000,
                                  0x41DFFFFFFFC00000, 0xC1E0000000000000, 0x4070000000000000,
                                  0x40EFFFE000000000, 0xC0E0000000000000, 0x3810000000000000,
                                  0x36A0000000000000, 0x47EFFFFFE0000000};
  const u32 saved_msr = ps.msr.Hex;
  ps.msr.DR = 0;
  HID2(ps).LSQE = 1;
  u64 total_bad = 0;
  const bool mutate = getenv("NW_PSQTEST_MUTATE") != nullptr;
  for (u64 it = 0; it < iterations; it++)
  {
    Entry& e = ops[it % ops.size()];
    for (int i = 0; i < 32; i++)
    {
      ps.ps[i].SetBoth(rng() % 3 ? edges[rng() % edges.size()] :
                                   std::bit_cast<u64>(double(std::bit_cast<float>(u32(rng())))),
                       rng() % 3 ? std::bit_cast<u64>(double(float(s32(rng() % 70000) - 35000) /
                                                             float(1 + rng() % 300))) :
                                   u64(rng()));
      ps.gpr[i] = u32(rng());
    }
    static constexpr u32 types[] = {0, 4, 5, 6, 7};
    for (int g = 0; g < 8; g++)
    {
      UGQR q(0);
      q.st_type = EQuantizeType(types[rng() % 5]);
      q.ld_type = EQuantizeType(types[rng() % 5]);
      q.st_scale = u32(rng() % 64);
      q.ld_scale = u32(rng() % 64);
      ps.spr[SPR_GQR0 + g] = q.Hex;
    }
    ps.Exceptions = 0;
    ps.fpscr.Hex = u32(rng()) & 0x7;
    const bool mem2 = rng() % 2;
    u32 ea = (mem2 ? 0x10000000 : 0) + 0x40 + u32(rng() % ((mem2 ? 0x03FFF000u : 0x017FF000u) - 0x40));
    if (rng() % 4 == 0)
      ea = (ea | 0xFFF) - u32(rng() % 8);
    const u8 ra = u8(1 + rng() % 31), rb = u8(rng() % 32), rd = u8(rng() % 32);
    const s32 simm = s32(rng() % 4096) - 2048;
    UGeckoInstruction inst{};
    inst.RD = rd;
    inst.RA = ra;
    inst.RB = rb;
    const u8 i = u8(rng() % 8), w = u8(rng() % 2);
    if (e.x)
    {
      inst.Ix = i;
      inst.Wx = w;
      if (rb == ra)
        continue;
      ps.gpr[rb] = u32(rng() % 0x100);
      ps.gpr[ra] = ea - ps.gpr[rb];
    }
    else
    {
      inst.I = i;
      inst.W = w;
      inst.SIMM_12 = u32(simm) & 0xFFF;
      ps.gpr[ra] = ea - u32(simm);
    }
    const PsqOp o{&ctx, rd, ra, rb, i, w, 0, 0, 0, simm, 0};
    const u32 phys = ea - 16;
    u8* host = (phys >> 28) ? memory.GetEXRAM() + (phys & 0x0FFFFFFF) : memory.GetRAM() + phys;
    std::array<u8, 48> mem0{}, mem_ref{}, mem_got{};
    for (auto& b : mem0)
      b = u8(rng());
    std::memcpy(host, mem0.data(), mem0.size());
    std::array<u64, 64> ps0{};
    for (int k = 0; k < 32; k++)
    {
      ps0[2 * k] = ps.ps[k].PS0AsU64();
      ps0[2 * k + 1] = ps.ps[k].PS1AsU64();
    }
    std::array<u32, 32> gpr0;
    std::memcpy(gpr0.data(), ps.gpr, sizeof(ps.gpr));

    e.ref(interp, inst);
    std::array<u64, 64> ps_ref{};
    for (int k = 0; k < 32; k++)
    {
      ps_ref[2 * k] = ps.ps[k].PS0AsU64();
      ps_ref[2 * k + 1] = ps.ps[k].PS1AsU64();
    }
    std::array<u32, 32> gpr_ref;
    std::memcpy(gpr_ref.data(), ps.gpr, sizeof(ps.gpr));
    const u32 exc_ref = ps.Exceptions;
    std::memcpy(mem_ref.data(), host, mem_ref.size());

    for (int k = 0; k < 32; k++)
      ps.ps[k].SetBoth(ps0[2 * k], ps0[2 * k + 1]);
    std::memcpy(ps.gpr, gpr0.data(), sizeof(ps.gpr));
    ps.Exceptions = 0;
    std::memcpy(host, mem0.data(), mem0.size());
    e.mine(ps, o);
    if (mutate)
      host[16] ^= 1;
    std::array<u64, 64> ps_got{};
    for (int k = 0; k < 32; k++)
    {
      ps_got[2 * k] = ps.ps[k].PS0AsU64();
      ps_got[2 * k + 1] = ps.ps[k].PS1AsU64();
    }
    std::memcpy(mem_got.data(), host, mem_got.size());
    e.runs++;
    if (ps_got != ps_ref || std::memcmp(gpr_ref.data(), ps.gpr, sizeof(ps.gpr)) != 0 ||
        exc_ref != ps.Exceptions || mem_got != mem_ref)
    {
      e.bad++;
      if (total_bad++ < 10)
        fprintf(stdout, "NWPSQTEST MISMATCH %s ea=%08x i=%u w=%u gqr=%08x\n", e.name, ea, i, w,
                ps.spr[SPR_GQR0 + i]);
    }
  }
  ps.msr.Hex = saved_msr;
  for (const Entry& e : ops)
    fprintf(stdout, "NWPSQTEST %-9s runs=%llu mismatches=%llu\n", e.name,
            (unsigned long long)e.runs, (unsigned long long)e.bad);
  fprintf(stdout, "NWPSQTEST TOTAL iterations=%llu mismatches=%llu seed=%llu\n",
          (unsigned long long)iterations, (unsigned long long)total_bad,
          (unsigned long long)seed);
  fflush(stdout);
  return total_bad == 0 ? 0 : 1;
}
#endif

#include "Core/PowerPC/CachedInterpreter/CachedInterpreter_NWFP.cpp"

#if NW_CI_FUSE
std::span<const CachedInterpreter::NWFuseEntry> CachedInterpreter::NWFuseTable()
{
  static constexpr NWFuseEntry table[] = {
#include "Core/PowerPC/CachedInterpreter/CachedInterpreter_NWFuse.inc"
  };
  return table;
}
#endif
