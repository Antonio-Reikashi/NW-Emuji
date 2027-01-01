// Copyright 2026 NW-Emuji contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Core/PowerPC/CachedInterpreter/CachedInterpreter.h"

#if NW_CI_IDLE_EXT

#include <array>
#include <bit>
#include <atomic>
#include <cstdlib>
#include <cstring>

#include "Common/Swap.h"
#include "Core/CoreTiming.h"
#include "Core/HW/Memmap.h"
#include "Core/PowerPC/Gekko.h"
#include "Core/PowerPC/MMU.h"
#include "Core/PowerPC/PowerPC.h"
#include "Core/System.h"

std::atomic<unsigned long long> g_nw_idle_ext_fires{0}, g_nw_idle_ext_checks{0};
std::atomic<u32> g_nw_idle_ext_heads[16];
std::atomic<unsigned long long> g_nw_idle_ext_head_fires[16];
bool g_nw_idle_ext_enabled = [] {
  if (const char* e = getenv("NW_IDLE_EXT"))
    return e[0] == '1';
  return NW_CI_IDLE_EXT_DEFAULT != 0;
}();

namespace
{
constexpr u32 kMaxBody = 32;
constexpr u32 kMaxLeaf = 8;
constexpr u32 kMaxSteps = 96;
constexpr u32 kBlr = 0x4e800020;

enum class Kind
{
  Bad,
  Plain,
  Branch,
  Call,
  Return,
};

Kind Classify(UGeckoInstruction inst)
{
  switch (inst.OPCD)
  {
  case 7:
  case 10:
  case 11:
  case 14:
  case 15:
  case 21:
  case 24:
  case 25:
  case 28:
  case 32:
  case 34:
  case 40:
  case 42:
    return Kind::Plain;
  case 16:
    if (inst.LK || (inst.BO & BO_DONT_DECREMENT_FLAG) == 0)
      return Kind::Bad;
    return Kind::Branch;
  case 18:
    return inst.LK ? Kind::Call : Kind::Branch;
  case 19:
    return inst.hex == kBlr ? Kind::Return : Kind::Bad;
  case 31:
    switch (inst.SUBOP10)
    {
    case 0:
    case 32:
      return Kind::Plain;
    case 23:
    case 87:
    case 279:
    case 28:
    case 40:
    case 266:
    case 444:
      return (inst.Rc || inst.OE) ? Kind::Bad : Kind::Plain;
    default:
      return Kind::Bad;
    }
  default:
    return Kind::Bad;
  }
}

struct Ctx
{
  PowerPC::PowerPCState* ps;
  Memory::MemoryManager* memory;
  const u32* dbat;
  const u32* ibat;
};

bool ReadRAM(const Ctx& c, u32 address, u32 size, u32* out, bool fetch = false)
{
  if ((address & PowerPC::HW_PAGE_MASK) > PowerPC::HW_PAGE_SIZE - size || (address & (size - 1)))
    return false;
  u32 pa = address;
  if (fetch ? c.ps->msr.IR : c.ps->msr.DR)
  {
    const u32 b = (fetch ? c.ibat : c.dbat)[address >> PowerPC::BAT_INDEX_SHIFT];
    if ((b & PowerPC::BAT_MAPPED_BIT) == 0 || (b & PowerPC::BAT_PHYSICAL_BIT) == 0)
      return false;
    pa = (b & PowerPC::BAT_RESULT_MASK) | (address & (PowerPC::BAT_PAGE_SIZE - 1));
  }
  u8* ram = c.memory->GetRAM();
  if (ram == nullptr || pa >= c.memory->GetRamSizeReal())
    return false;
  if (size == 4)
  {
    u32 v;
    std::memcpy(&v, ram + pa, 4);
    *out = Common::swap32(v);
  }
  else if (size == 2)
  {
    u16 v;
    std::memcpy(&v, ram + pa, 2);
    *out = Common::swap16(v);
  }
  else
  {
    *out = ram[pa];
  }
  return true;
}

struct DryState
{
  std::array<u32, 32> gpr;
  u32 cr;
  u32 lr;
  bool operator==(const DryState&) const = default;
};

inline u32 CrField(u32 cr, u32 f)
{
  return (cr >> (28 - 4 * f)) & 0xF;
}
inline void SetCrField(u32& cr, u32 f, u32 v)
{
  const u32 shift = 28 - 4 * f;
  cr = (cr & ~(0xFu << shift)) | ((v & 0xF) << shift);
}
inline u32 CmpBits(bool lt, bool gt, u32 so)
{
  return (lt ? 8u : gt ? 4u : 2u) | (so & 1);
}

bool DryRun(const Ctx& c, u32 head, DryState& s)
{
  const u32 so = c.ps->GetXER_SO();
  u32 pc = head;
  for (u32 step = 0; step < kMaxSteps; step++)
  {
    u32 word;
    if (!ReadRAM(c, pc, 4, &word, true))
      return false;
    const UGeckoInstruction inst(word);
    u32 next = pc + 4;
    const u32 ra0 = inst.RA ? s.gpr[inst.RA] : 0;
    switch (Classify(inst))
    {
    case Kind::Bad:
      return false;
    case Kind::Return:
      next = s.lr & ~3u;
      break;
    case Kind::Call:
      s.lr = pc + 4;
      [[fallthrough]];
    case Kind::Branch:
      if (inst.OPCD == 18)
      {
        next = u32(SignExt26(inst.LI << 2)) + (inst.AA ? 0 : pc);
      }
      else
      {
        const u32 bo = inst.BO;
        const bool cond = ((bo >> 4) & 1) || (((s.cr >> (31 - inst.BI)) & 1) == ((bo >> 3) & 1));
        if (cond)
          next = u32(SignExt16(s16(inst.BD << 2))) + (inst.AA ? 0 : pc);
      }
      break;
    case Kind::Plain:
      switch (inst.OPCD)
      {
      case 7: s.gpr[inst.RD] = u32(s32(s.gpr[inst.RA]) * inst.SIMM_16); break;
      case 10:
        SetCrField(s.cr, inst.CRFD, CmpBits(s.gpr[inst.RA] < u32(inst.UIMM), s.gpr[inst.RA] > u32(inst.UIMM), so));
        break;
      case 11:
        SetCrField(s.cr, inst.CRFD, CmpBits(s32(s.gpr[inst.RA]) < s32(inst.SIMM_16), s32(s.gpr[inst.RA]) > s32(inst.SIMM_16), so));
        break;
      case 14: s.gpr[inst.RD] = ra0 + u32(s32(inst.SIMM_16)); break;
      case 15: s.gpr[inst.RD] = ra0 + u32(inst.SIMM_16 << 16); break;
      case 21:
        s.gpr[inst.RA] = std::rotl(s.gpr[inst.RS], inst.SH) & MakeRotationMask(inst.MB, inst.ME);
        if (inst.Rc)
          SetCrField(s.cr, 0, CmpBits(s32(s.gpr[inst.RA]) < 0, s32(s.gpr[inst.RA]) > 0, so));
        break;
      case 24: s.gpr[inst.RA] = s.gpr[inst.RS] | inst.UIMM; break;
      case 25: s.gpr[inst.RA] = s.gpr[inst.RS] | (u32(inst.UIMM) << 16); break;
      case 28:
        s.gpr[inst.RA] = s.gpr[inst.RS] & inst.UIMM;
        SetCrField(s.cr, 0, CmpBits(s32(s.gpr[inst.RA]) < 0, s32(s.gpr[inst.RA]) > 0, so));
        break;
      case 32: case 34: case 40: case 42:
      {
        const u32 size = inst.OPCD == 32 ? 4 : inst.OPCD == 34 ? 1 : 2;
        u32 v;
        if (!ReadRAM(c, ra0 + u32(s32(inst.SIMM_16)), size, &v))
          return false;
        s.gpr[inst.RD] = inst.OPCD == 42 ? u32(s32(s16(v))) : v;
        break;
      }
      case 31:
        switch (inst.SUBOP10)
        {
        case 0:
          SetCrField(s.cr, inst.CRFD, CmpBits(s32(s.gpr[inst.RA]) < s32(s.gpr[inst.RB]), s32(s.gpr[inst.RA]) > s32(s.gpr[inst.RB]), so));
          break;
        case 32:
          SetCrField(s.cr, inst.CRFD, CmpBits(s.gpr[inst.RA] < s.gpr[inst.RB], s.gpr[inst.RA] > s.gpr[inst.RB], so));
          break;
        case 23: case 87: case 279:
        {
          const u32 size = inst.SUBOP10 == 23 ? 4 : inst.SUBOP10 == 87 ? 1 : 2;
          u32 v;
          if (!ReadRAM(c, ra0 + s.gpr[inst.RB], size, &v))
            return false;
          s.gpr[inst.RD] = v;
          break;
        }
        case 28: s.gpr[inst.RA] = s.gpr[inst.RS] & s.gpr[inst.RB]; break;
        case 40: s.gpr[inst.RD] = s.gpr[inst.RB] - s.gpr[inst.RA]; break;
        case 266: s.gpr[inst.RD] = s.gpr[inst.RA] + s.gpr[inst.RB]; break;
        case 444: s.gpr[inst.RA] = s.gpr[inst.RS] | s.gpr[inst.RB]; break;
        default: return false;
        }
        break;
      default:
        return false;
      }
      break;
    }
    if (next == head)
      return true;
    pc = next;
  }
  return false;
}
}

struct CachedInterpreter::NWIdleExtOperands
{
  CoreTiming::CoreTimingManager& core_timing;
  PowerPC::MMU& mmu;
  Memory::MemoryManager& memory;
  PowerPC::PowerPCManager& power_pc;
  u32 head;
  mutable u16 misses;
  mutable u16 skip;
};

s32 CachedInterpreter::NWCheckIdleExt(PowerPC::PowerPCState& ppc_state, const NWIdleExtOperands& o)
{
  if (ppc_state.npc == o.head && g_nw_idle_ext_enabled && !o.power_pc.GetMemChecks().HasAny())
  {
    if (o.skip != 0)
    {
      o.skip--;
      return sizeof(AnyCallback) + sizeof(o);
    }
    g_nw_idle_ext_checks.fetch_add(1, std::memory_order_relaxed);
    const Ctx c{&ppc_state, &o.memory, o.mmu.GetDBATTable().data(), o.mmu.GetIBATTable().data()};
    DryState before;
    std::memcpy(before.gpr.data(), ppc_state.gpr, sizeof(ppc_state.gpr));
    before.cr = ppc_state.cr.Get();
    before.lr = LR(ppc_state);
    DryState after = before;
    if (DryRun(c, o.head, after) && after == before)
    {
      g_nw_idle_ext_fires.fetch_add(1, std::memory_order_relaxed);
      for (int i = 0; i < 16; i++)
      {
        u32 h = g_nw_idle_ext_heads[i].load(std::memory_order_relaxed);
        if (h == 0)
        {
          g_nw_idle_ext_heads[i].store(o.head, std::memory_order_relaxed);
          h = o.head;
        }
        if (h == o.head)
        {
          g_nw_idle_ext_head_fires[i].fetch_add(1, std::memory_order_relaxed);
          break;
        }
      }
      o.misses = 0;
      o.core_timing.Idle();
    }
    else
    {
      if (o.misses < 6)
        o.misses++;
      o.skip = u16((1u << o.misses) - 1);
    }
  }
  return sizeof(AnyCallback) + sizeof(o);
}

bool CachedInterpreter::NWWriteIdleExt(const PPCAnalyst::CodeOp& op)
{
  if (IsDebuggingEnabled() || IsProfilingEnabled())
    return false;
  const UGeckoInstruction inst = op.inst;
  if (Classify(inst) != Kind::Branch)
    return false;
  const u32 head = inst.OPCD == 18 ? u32(SignExt26(inst.LI << 2)) + (inst.AA ? 0 : op.address) :
                                     u32(SignExt16(s16(inst.BD << 2))) + (inst.AA ? 0 : op.address);
  if (head > op.address || (op.address - head) / 4 >= kMaxBody)
    return false;
  const Ctx c{&m_ppc_state, &m_system.GetMemory(), m_mmu.GetDBATTable().data(),
              m_mmu.GetIBATTable().data()};
  for (u32 a = head; a < op.address; a += 4)
  {
    u32 word;
    if (!ReadRAM(c, a, 4, &word, true))
      return false;
    const UGeckoInstruction body(word);
    const Kind k = Classify(body);
    if (k == Kind::Bad || k == Kind::Return)
      return false;
    if (k == Kind::Call)
    {
      const u32 callee = u32(SignExt26(body.LI << 2)) + (body.AA ? 0 : a);
      bool leaf = false;
      for (u32 i = 0; i < kMaxLeaf; i++)
      {
        u32 w;
        if (!ReadRAM(c, callee + 4 * i, 4, &w, true))
          return false;
        const Kind kk = Classify(UGeckoInstruction(w));
        if (kk == Kind::Return)
        {
          leaf = true;
          break;
        }
        if (kk != Kind::Plain)
          return false;
      }
      if (!leaf)
        return false;
    }
  }
  WriteT<CallbackCast(NWCheckIdleExt)>(
      {m_system.GetCoreTiming(), m_mmu, m_system.GetMemory(), m_system.GetPowerPC(), head, 0, 0});
  return true;
}

#endif
