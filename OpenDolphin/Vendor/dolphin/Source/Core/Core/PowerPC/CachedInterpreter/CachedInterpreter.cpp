// Copyright 2014 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Core/PowerPC/CachedInterpreter/CachedInterpreter.h"
#include "Core/PowerPC/CachedInterpreter/CachedInterpreter_NWBlockEnd.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>

#include <span>
#include <sstream>
#include <unordered_map>
#include <utility>

#include <fmt/ostream.h>

#include "Common/CommonTypes.h"
#include "Common/GekkoDisassembler.h"
#include "Common/Logging/Log.h"
#include "Core/ConfigManager.h"
#include "Core/Core.h"
#include "Core/CoreTiming.h"
#include "Core/HLE/HLE.h"
#include "Core/HW/CPU.h"
#include "Core/Host.h"
#include "Core/PowerPC/Gekko.h"
#include "Core/PowerPC/Interpreter/Interpreter.h"
#include "Core/PowerPC/Jit64Common/Jit64Constants.h"
#include "Core/PowerPC/PPCAnalyst.h"
#include "Core/PowerPC/PowerPC.h"
#include "Core/System.h"

CachedInterpreter::CachedInterpreter(Core::System& system) : JitBase(system), m_block_cache(*this)
{
}

CachedInterpreter::~CachedInterpreter() = default;

#if NW_CI_FP && NW_CI_FP_CONFIG
void NWSetFPConfig(bool fprf, bool exceptions, bool div_exceptions);
#endif

bool CachedInterpreter::Init()
{
  if (!CheckValidity())
    return false;

  RefreshConfig();

  AllocCodeSpace(CODE_SIZE);
  ResetFreeMemoryRanges();

  jo.enableBlocklink = NW_CI_BLOCKLINK != 0;
#if NW_CI_FP && NW_CI_FP_CONFIG
  NWSetFPConfig(m_fprf, m_enable_float_exceptions, m_enable_div_by_zero_exceptions);
#endif
#if NW_CI_BRANCH_FOLLOW
  {
    static const bool follow = [] {
      const char* e = getenv("NW_FOLLOW");
      return !(e && e[0] == '0');
    }();
    if (follow)
      analyzer.SetOption(PPCAnalyst::PPCAnalyzer::OPTION_BRANCH_FOLLOW);
  }
#endif

  if (!m_block_cache.Init())
    return false;

  code_block.m_stats = &js.st;
  code_block.m_gpa = &js.gpa;
  code_block.m_fpa = &js.fpa;

  return true;
}

#if NW_CI_HISTO
#include <algorithm>
#include <unordered_map>
namespace
{
struct NWPairHash
{
  size_t operator()(const std::pair<const char*, const char*>& p) const
  {
    return std::hash<const void*>()(p.first) * 31 + std::hash<const void*>()(p.second);
  }
};
std::unordered_map<std::pair<const char*, const char*>, u64, NWPairHash> s_nw_counts;
}
struct CachedInterpreter::NWCountOperands
{
  const char* name;
  const char* prev;
};
s32 CachedInterpreter::NWCount(PowerPC::PowerPCState&, const NWCountOperands& o)
{
  s_nw_counts[{o.name, nullptr}]++;
  if (o.prev)
    s_nw_counts[{o.prev, o.name}]++;
  return sizeof(AnyCallback) + sizeof(o);
}
static void NWPrintHisto()
{
  std::vector<std::pair<u64, std::pair<const char*, const char*>>> ops, pairs;
  u64 total = 0;
  for (auto& [k, v] : s_nw_counts)
  {
    if (k.second == nullptr)
    {
      ops.push_back({v, k});
      total += v;
    }
    else
      pairs.push_back({v, k});
  }
  std::sort(ops.rbegin(), ops.rend());
  std::sort(pairs.rbegin(), pairs.rend());
  extern unsigned long long g_nw_blocks_destroyed, g_nw_links_written, g_nw_links_cleared;
  fprintf(stdout, "NWHISTO total=%llu blocks_destroyed=%llu links_written=%llu links_cleared=%llu\n",
          (unsigned long long)total, g_nw_blocks_destroyed, g_nw_links_written, g_nw_links_cleared);
  for (size_t i = 0; i < ops.size() && i < 60; i++)
    fprintf(stdout, "NWOP %6.2f%% %s\n", 100.0 * ops[i].first / total, ops[i].second.first);
  for (size_t i = 0; i < pairs.size() && i < 60; i++)
    fprintf(stdout, "NWPAIR %6.2f%% %s+%s\n", 100.0 * pairs[i].first / total,
            pairs[i].second.first, pairs[i].second.second);
  fflush(stdout);
}
#endif

void CachedInterpreter::Shutdown()
{
#if NW_CI_HISTO
  NWPrintHisto();
#endif
  m_block_cache.Shutdown();
}

void CachedInterpreter::ExecuteOneBlock()
{
  const u8* normal_entry = m_block_cache.Dispatch();
  if (!normal_entry)
  {
    Jit(m_ppc_state.pc);
    return;
  }

#if NW_CI_THREADED
  (*reinterpret_cast<const TCallback*>(normal_entry))(m_ppc_state, normal_entry);
  return;
#endif
  auto& ppc_state = m_ppc_state;
  while (true)
  {
    const auto callback = *reinterpret_cast<const AnyCallback*>(normal_entry);
    const u8* payload = normal_entry + sizeof(callback);
    // Direct dispatch to the most commonly used callbacks for better performance
    if (callback == AnyCallbackCast(Interpret<false>)) [[likely]]
    {
      Interpret<false>(ppc_state, *reinterpret_cast<const InterpretOperands*>(payload));
      normal_entry = payload + sizeof(InterpretOperands);
    }
    else if (callback == AnyCallbackCast(Interpret<true>))
    {
      Interpret<true>(ppc_state, *reinterpret_cast<const InterpretOperands*>(payload));
      normal_entry = payload + sizeof(InterpretOperands);
    }
    else
    {
      if (const auto distance = callback(ppc_state, payload))
        normal_entry += distance;
      else
        break;
    }
  }
}

void CachedInterpreter::Run()
{
  auto& core_timing = m_system.GetCoreTiming();

  const CPU::State* state_ptr = m_system.GetCPU().GetStatePtr();
  while (*state_ptr == CPU::State::Running)
  {
    // Start new timing slice
    // NOTE: Exceptions may change PC
    core_timing.Advance();

    do
    {
      ExecuteOneBlock();
    } while (m_ppc_state.downcount > 0 && *state_ptr == CPU::State::Running);
  }
}

void CachedInterpreter::SingleStep()
{
  // Enter new timing slice
  m_system.GetCoreTiming().Advance();
  ExecuteOneBlock();
}

s32 CachedInterpreter::StartProfiledBlock(PowerPC::PowerPCState& ppc_state,
                                          const StartProfiledBlockOperands& operands)
{
  JitBlock::ProfileData::BeginProfiling(operands.profile_data);
  return sizeof(AnyCallback) + sizeof(operands);
}

template <bool profiled>
s32 CachedInterpreter::EndBlock(PowerPC::PowerPCState& ppc_state,
                                const EndBlockOperands<profiled>& operands)
{
  ppc_state.pc = ppc_state.npc;
  ppc_state.downcount -= operands.downcount;
#if NW_CI_ENDBLOCK_FAST && NW_CI_MEM_SPLIT
  if ((static_cast<u32>(ppc_state.feature_flags) & FEATURE_FLAG_PERFMON) != 0) [[unlikely]]
#elif NW_CI_ENDBLOCK_FAST
  if ((ppc_state.spr[SPR_MMCR0] | ppc_state.spr[SPR_MMCR1]) != 0) [[unlikely]]
#endif
    PowerPC::UpdatePerformanceMonitor(operands.downcount, operands.num_load_stores,
                                      operands.num_fp_inst, ppc_state);
  if constexpr (profiled)
    JitBlock::ProfileData::EndProfiling(operands.profile_data, operands.downcount);
  return 0;
}

#if NW_CI_BLOCKLINK
NW_CI_CALL void CachedInterpreter::EndBlockLinked(PowerPC::PowerPCState& ppc_state, const u8* self)
{
  const auto& operands =
      *reinterpret_cast<const EndBlockLinkedOperands*>(self + sizeof(AnyCallback));
  if (const u8* dest = EndBlockLinkedNext(ppc_state, operands))
    [[clang::musttail]] return (*reinterpret_cast<const TCallback*>(dest))(ppc_state, dest);
}

NW_CI_CALL void CachedInterpreter::EndBlockDispatch(PowerPC::PowerPCState& ppc_state, const u8* self)
{
  const auto& operands =
      *reinterpret_cast<const EndBlockDispatchOperands*>(self + sizeof(AnyCallback));
  if (const u8* dest = EndBlockDispatchNext(ppc_state, operands))
    [[clang::musttail]] return (*reinterpret_cast<const TCallback*>(dest))(ppc_state, dest);
}
#endif

template <bool write_pc>
s32 CachedInterpreter::Interpret(PowerPC::PowerPCState& ppc_state,
                                 const InterpretOperands& operands)
{
  if constexpr (write_pc)
  {
    ppc_state.pc = operands.current_pc;
    ppc_state.npc = operands.current_pc + 4;
  }
  operands.func(operands.interpreter, operands.inst);
  return sizeof(AnyCallback) + sizeof(operands);
}

template <bool write_pc>
s32 CachedInterpreter::InterpretAndCheckExceptions(
    PowerPC::PowerPCState& ppc_state, const InterpretAndCheckExceptionsOperands& operands)
{
  if constexpr (write_pc)
  {
    ppc_state.pc = operands.current_pc;
    ppc_state.npc = operands.current_pc + 4;
  }
  operands.func(operands.interpreter, operands.inst);

  if ((ppc_state.Exceptions & (EXCEPTION_DSI | EXCEPTION_PROGRAM)) != 0)
  {
    ppc_state.pc = operands.current_pc;
    ppc_state.downcount -= operands.downcount;
    operands.power_pc.CheckExceptions();
    return 0;
  }
  return sizeof(AnyCallback) + sizeof(operands);
}

s32 CachedInterpreter::HLEFunction(PowerPC::PowerPCState& ppc_state,
                                   const HLEFunctionOperands& operands)
{
  const auto& [system, current_pc, hook_index] = operands;
  ppc_state.pc = current_pc;
  HLE::Execute(Core::CPUThreadGuard{system}, current_pc, hook_index);
  return sizeof(AnyCallback) + sizeof(operands);
}

s32 CachedInterpreter::WriteBrokenBlockNPC(PowerPC::PowerPCState& ppc_state,
                                           const WriteBrokenBlockNPCOperands& operands)
{
  const auto& [current_pc] = operands;
  ppc_state.npc = current_pc;
  return sizeof(AnyCallback) + sizeof(operands);
}

s32 CachedInterpreter::NWFollowLink(PowerPC::PowerPCState& ppc_state,
                                    const WriteBrokenBlockNPCOperands& operands)
{
  const auto& [link] = operands;
  LR(ppc_state) = link;
  return sizeof(AnyCallback) + sizeof(operands);
}

s32 CachedInterpreter::CheckFPU(PowerPC::PowerPCState& ppc_state, const CheckHaltOperands& operands)
{
  const auto& [power_pc, current_pc, downcount] = operands;
  if (!ppc_state.msr.FP)
  {
    ppc_state.pc = current_pc;
    ppc_state.downcount -= downcount;
    ppc_state.Exceptions |= EXCEPTION_FPU_UNAVAILABLE;
    power_pc.CheckExceptions();
    return 0;
  }
  return sizeof(AnyCallback) + sizeof(operands);
}

s32 CachedInterpreter::CheckBreakpoint(PowerPC::PowerPCState& ppc_state,
                                       const CheckHaltOperands& operands)
{
  const auto& [power_pc, current_pc, downcount] = operands;
  ppc_state.pc = current_pc;
  if (power_pc.CheckAndHandleBreakPoints())
  {
    // Accessing PowerPCState through power_pc instead of ppc_state produces better assembly.
    power_pc.GetPPCState().downcount -= downcount;
    return 0;
  }
  return sizeof(AnyCallback) + sizeof(operands);
}

s32 CachedInterpreter::CheckIdle(PowerPC::PowerPCState& ppc_state,
                                 const CheckIdleOperands& operands)
{
  const auto& [core_timing, idle_pc] = operands;
  if (ppc_state.npc == idle_pc)
    core_timing.Idle();
  return sizeof(AnyCallback) + sizeof(operands);
}

bool CachedInterpreter::HandleFunctionHooking(u32 address)
{
  // CachedInterpreter inherits from JitBase and is considered a JIT by relevant code.
  // (see JitInterface and how m_mode is set within PowerPC.cpp)
  const auto result = HLE::TryReplaceFunction(m_ppc_symbol_db, address, PowerPC::CoreMode::JIT);
  if (!result)
    return false;

  WriteT<CallbackCast(HLEFunction)>({m_system, address, result.hook_index});
  m_nw_block_hle = true;

  if (result.type != HLE::HookType::Replace)
    return false;

  js.downcountAmount += js.st.numCycles;
  WriteEndBlock();
  return true;
}

bool CachedInterpreter::NWCanFuseBranchEnd() const
{
  return m_nw_branch_end.start != nullptr && m_nw_branch_end.end == GetCodePtr() &&
         !HasWriteFailed();
}

void CachedInterpreter::NWWriteBranchEnd(TCallback fused, const void* end_operands,
                                         std::size_t end_size)
{
  u8 buffer[128];
  const std::size_t branch_size = m_nw_branch_end.operands_size;
  DEBUG_ASSERT(branch_size + end_size <= sizeof(buffer));
  std::memcpy(buffer, m_nw_branch_end.start + sizeof(AnyCallback), branch_size);
  std::memcpy(buffer + branch_size, end_operands, end_size);
  RewindTo(m_nw_branch_end.start);
  WriteRawBytesT(fused, buffer, branch_size + end_size);
}

void CachedInterpreter::WriteEndBlock(int num_exits, u32 exit0, u32 exit1)
{
#if NW_CI_FAST_EXIT
  if (NWWriteFastExit(num_exits, exit0, exit1))
    return;
#endif
#if NW_CI_BLOCKLINK
  if (num_exits > 0 && !IsProfilingEnabled())
  {
    EndBlockLinkedOperands operands{};
    operands.downcount = js.downcountAmount;
    operands.num_load_stores = js.numLoadStoreInst;
    operands.num_fp_inst = js.numFloatingPointInst;
    operands.feature_flags = static_cast<u32>(js.curBlock->feature_flags);
    operands.state_ptr = m_system.GetCPU().GetStatePtr();
    operands.exit_addr[0] = exit0;
    operands.exit_addr[1] = num_exits > 1 ? exit1 : exit0;
    operands.dest[0] = nullptr;
    operands.dest[1] = nullptr;
    u8* op_base;
    if (NWCanFuseBranchEnd())
    {
      op_base = m_nw_branch_end.start + sizeof(AnyCallback) + m_nw_branch_end.operands_size;
      NWWriteBranchEnd(m_nw_branch_end.linked, &operands, sizeof(operands));
    }
    else
    {
      op_base = GetWritableCodePtr() + sizeof(AnyCallback);
      WriteRawT(&EndBlockLinked, operands);
    }
    m_nw_branch_end = {};
    if (!HasWriteFailed())
    {
      for (int i = 0; i < num_exits; i++)
      {
        JitBlock::LinkData ld{};
        ld.exitPtrs = op_base + offsetof(EndBlockLinkedOperands, dest) + i * sizeof(const u8*);
#ifdef _M_ARM_64
        ld.exitFarcode = nullptr;
#endif
        ld.exitAddress = i == 0 ? exit0 : exit1;
        ld.linkStatus = false;
        ld.call = false;
        js.curBlock->linkData.push_back(ld);
      }
    }
    return;
  }
  if (!IsProfilingEnabled())
  {
    EndBlockDispatchOperands operands{};
    operands.downcount = js.downcountAmount;
    operands.num_load_stores = js.numLoadStoreInst;
    operands.num_fp_inst = js.numFloatingPointInst;
    operands.state_ptr = m_system.GetCPU().GetStatePtr();
    operands.block_cache = &m_block_cache;
    if (NWCanFuseBranchEnd())
      NWWriteBranchEnd(m_nw_branch_end.dispatch, &operands, sizeof(operands));
    else
      WriteRawT(&EndBlockDispatch, operands);
    m_nw_branch_end = {};
    return;
  }
#endif
  if (IsProfilingEnabled())
  {
    WriteT<CallbackCast(EndBlock<true>)>({{js.downcountAmount, js.numLoadStoreInst, js.numFloatingPointInst},
                           js.curBlock->profile_data.get()});
  }
  else
  {
    WriteT<CallbackCast(EndBlock<false>)>({js.downcountAmount, js.numLoadStoreInst, js.numFloatingPointInst});
  }
}

bool CachedInterpreter::SetEmitterStateToFreeCodeRegion()
{
  const auto free = m_free_ranges.by_size_begin();
  if (free == m_free_ranges.by_size_end())
  {
    WARN_LOG_FMT(DYNA_REC, "Failed to find free memory region in code region.");
    return false;
  }
  SetCodePtr(free.from(), free.to());
  return true;
}

void CachedInterpreter::FreeRanges()
{
  for (const auto& [from, to] : m_block_cache.GetRangesToFree())
    m_free_ranges.insert(from, to);
  m_block_cache.ClearRangesToFree();
}

void CachedInterpreter::ResetFreeMemoryRanges()
{
  m_free_ranges.clear();
  m_free_ranges.insert(region, region + region_size);
}

void CachedInterpreter::Jit(u32 em_address)
{
  Jit(em_address, true);
}

void CachedInterpreter::Jit(u32 em_address, bool clear_cache_and_retry_on_failure)
{
  if (IsAlmostFull() || SConfig::GetInstance().bJITNoBlockCache)
  {
    ClearCache();
  }
  FreeRanges();

  const u32 nextPC =
      analyzer.Analyze(em_address, &code_block, &m_code_buffer, m_code_buffer.size());
  if (code_block.m_memory_exception)
  {
    // Address of instruction could not be translated
    m_ppc_state.npc = nextPC;
    m_ppc_state.Exceptions |= EXCEPTION_ISI;
    m_system.GetPowerPC().CheckExceptions();
    WARN_LOG_FMT(POWERPC, "ISI exception at {:#010x}", nextPC);
    return;
  }

  if (SetEmitterStateToFreeCodeRegion())
  {
    JitBlock* b = m_block_cache.AllocateBlock(em_address);
    b->normalEntry = b->near_begin = GetWritableCodePtr();

    if (DoJit(em_address, b, nextPC))
    {
      // Record what memory region was used so we know what to free if this block gets invalidated.
      b->near_end = GetWritableCodePtr();
      b->far_begin = b->far_end = nullptr;

      // Mark the memory region that this code block uses in the RangeSizeSet.
      if (b->near_begin != b->near_end)
        m_free_ranges.erase(b->near_begin, b->near_end);

      m_block_cache.FinalizeBlock(*b, jo.enableBlocklink, code_block, m_code_buffer);

#ifdef JIT_LOG_GENERATED_CODE
      LogGeneratedCode();
#endif

      return;
    }
  }

  if (clear_cache_and_retry_on_failure)
  {
    WARN_LOG_FMT(DYNA_REC, "flushing code caches, please report if this happens a lot");
    ClearCache();
    Jit(em_address, false);
    return;
  }

  PanicAlertFmtT("JIT failed to find code space after a cache clear. This should never happen. "
                 "Please report this incident on the bug tracker. Dolphin will now exit.");
  std::exit(-1);
}

namespace
{
const bool s_nw_fpu_fuse = [] {
  const char* e = getenv("NW_FPU_FUSE");
  return !(e && e[0] == '0');
}();
const bool s_nw_fifo_exc_check = [] {
  const char* e = getenv("NW_FIFO_EXC_CHECK");
  return e && e[0] == '1';
}();
}

bool CachedInterpreter::UsesExceptionCheckAddresses() const
{
  return s_nw_fifo_exc_check;
}

bool CachedInterpreter::DoJit(u32 em_address, JitBlock* b, u32 nextPC)
{
  js.blockStart = em_address;
  js.firstFPInstructionFound = false;
  js.fifoBytesSinceCheck = 0;
  js.downcountAmount = 0;
  js.numLoadStoreInst = 0;
  js.numFloatingPointInst = 0;
  js.curBlock = b;
  m_nw_pending_cmp.valid = false;
  m_nw_pending_pair.valid = false;
  m_nw_branch_end = {};
  m_nw_fpu_check = {};
  m_nw_last_cmp = {};
  m_nw_block_hle = false;
  m_nw_records.clear();
  SetRecordList(&m_nw_records);

  auto& interpreter = m_system.GetInterpreter();
  auto& power_pc = m_system.GetPowerPC();
  auto& cpu = m_system.GetCPU();
  auto& breakpoints = power_pc.GetBreakPoints();

  if (IsProfilingEnabled())
    WriteT<CallbackCast(StartProfiledBlock)>({js.curBlock->profile_data.get()});

  for (u32 i = 0; i < code_block.m_num_instructions; i++)
  {
    PPCAnalyst::CodeOp& op = m_code_buffer[i];
    js.op = &op;

    js.compilerPC = op.address;
    js.instructionsLeft = (code_block.m_num_instructions - 1) - i;
    js.downcountAmount += op.opinfo->num_cycles;
    if (op.opinfo->flags & FL_LOADSTORE)
      ++js.numLoadStoreInst;
    if (op.opinfo->flags & FL_USE_FPU)
      ++js.numFloatingPointInst;

    if (HandleFunctionHooking(js.compilerPC))
      break;

#if NW_CI_BRANCH_FOLLOW
    if (!op.skip && op.branchAction == PPCAnalyst::BranchAction::Follow)
    {
      if (op.inst.LK)
        WriteT<CallbackCast(NWFollowLink)>({op.address + 4});
      continue;
    }
#endif
    if (!op.skip)
    {
#if NW_CI_HISTO
      {
        const char* prev = nullptr;
        if (i > 0 && !m_code_buffer[i - 1].skip)
          prev = m_code_buffer[i - 1].opinfo->opname;
        WriteT<CallbackCast(NWCount)>({op.opinfo->opname, prev});
      }
#endif
      if (IsDebuggingEnabled() && !cpu.IsStepping() &&
          breakpoints.IsAddressBreakPoint(js.compilerPC))
      {
        WriteT<CallbackCast(CheckBreakpoint)>({power_pc, js.compilerPC, js.downcountAmount});
      }
      if (!js.firstFPInstructionFound && (op.opinfo->flags & FL_USE_FPU) != 0)
      {
        u8* const check_start = GetWritableCodePtr();
        WriteT<CallbackCast(CheckFPU)>({power_pc, js.compilerPC, js.downcountAmount});
        if (s_nw_fpu_fuse && !HasWriteFailed())
          m_nw_fpu_check = {check_start, GetWritableCodePtr()};
        js.firstFPInstructionFound = true;
      }

      // Instruction may cause a DSI Exception or Program Exception.
      if ((jo.memcheck && (op.opinfo->flags & FL_LOADSTORE) != 0) ||
          (!op.canEndBlock && ShouldHandleFPExceptionForInstruction(&op)))
      {
        const InterpretAndCheckExceptionsOperands operands = {
            {interpreter, Interpreter::GetInterpreterOp(op.inst), js.compilerPC, op.inst},
            power_pc,
            js.downcountAmount};
        if (op.canEndBlock)
          WriteT<CallbackCast(InterpretAndCheckExceptions<true>)>(operands);
        else
          WriteT<CallbackCast(InterpretAndCheckExceptions<false>)>(operands);
      }
      else
      {
        const InterpretOperands operands = {interpreter, Interpreter::GetInterpreterOp(op.inst),
                                            js.compilerPC, op.inst};
        if (!NWWriteSpecialized(op))
        {
          if (op.canEndBlock)
            WriteT<CallbackCast(Interpret<true>)>(operands);
          else
            WriteT<CallbackCast(Interpret<false>)>(operands);
        }
      }

      if (js.op->branchAction == PPCAnalyst::BranchAction::IdleLoop)
        WriteT<CallbackCast(CheckIdle)>({m_system.GetCoreTiming(), js.blockStart});
#if NW_CI_IDLE_EXT
      else if (op.canEndBlock)
        NWWriteIdleExt(op);
#endif
      if (op.canEndBlock)
      {
        const UGeckoInstruction inst = op.inst;
        if (inst.OPCD == 18)
        {
          const u32 target = (inst.AA ? 0 : op.address) + u32(SignExt26(inst.LI << 2));
          WriteEndBlock(1, target, 0);
        }
        else if (inst.OPCD == 16)
        {
          const u32 target = (inst.AA ? 0 : op.address) + u32(SignExt16(s16(inst.BD << 2)));
          WriteEndBlock(2, target, op.address + 4);
        }
        else
        {
          WriteEndBlock();
        }
      }
    }
  }
  if (code_block.m_broken)
  {
    WriteT<CallbackCast(WriteBrokenBlockNPC)>({nextPC});
    WriteEndBlock(1, nextPC, 0);
  }

  if (HasWriteFailed())
  {
    SetRecordList(nullptr);
    WARN_LOG_FMT(DYNA_REC, "JIT ran out of space in code region during code generation.");
    return false;
  }
  NWFuseRecords();
  return true;
}

bool g_nw_ci_fuse = [] {
  const char* e = getenv("NW_FUSE");
  return !(e && e[0] == '0');
}();

void CachedInterpreter::NWFuseRecords()
{
  SetRecordList(nullptr);
  static const auto s_table = [] {
    std::unordered_multimap<const void*, NWFuseEntry> m;
    for (const NWFuseEntry& e : NWFuseTable())
      m.emplace(reinterpret_cast<const void*>(e.first), e);
    return m;
  }();
  const std::size_t n = m_nw_records.size();
  if (!g_nw_ci_fuse || s_table.empty() || n < 2)
    return;
  struct Form
  {
    TCallback fn;
    u32 saved;
  };
  const auto by_saved = [](const Form& a, const Form& b) { return a.saved > b.saved; };
  constexpr std::size_t kMaxForms = 4;
  std::array<Form, kMaxForms> next_forms{};
  std::size_t next_count = 0;
  for (std::size_t i = n; i-- > 0;)
  {
    u8* const record = m_nw_records[i];
    TCallback fn;
    std::memcpy(&fn, record, sizeof(fn));
    const std::size_t size =
        (i + 1 < n ? m_nw_records[i + 1] : GetWritableCodePtr()) - record;
    std::array<Form, kMaxForms> forms{};
    std::size_t count = 0;
    forms[count++] = {fn, next_count ? next_forms[0].saved : 0u};
    const auto [lo, hi] = s_table.equal_range(reinterpret_cast<const void*>(fn));
    for (auto it = lo; it != hi; ++it)
    {
      if (it->second.size != size)
        continue;
      for (std::size_t j = 0; j < next_count; j++)
      {
        if (next_forms[j].fn != it->second.second)
          continue;
        const Form f{it->second.fused, next_forms[j].saved + 1};
        if (count < kMaxForms)
          forms[count++] = f;
        else if (f.saved > forms[kMaxForms - 1].saved)
          forms[kMaxForms - 1] = f;
        std::sort(forms.begin(), forms.begin() + count, by_saved);
      }
    }
    std::sort(forms.begin(), forms.begin() + count, by_saved);
    if (forms[0].fn != fn)
      std::memcpy(record, &forms[0].fn, sizeof(TCallback));
    next_forms = forms;
    next_count = count;
  }
}

void CachedInterpreter::EraseSingleBlock(const JitBlock& block)
{
  m_block_cache.EraseSingleBlock(block);
  FreeRanges();
}

std::vector<JitBase::MemoryStats> CachedInterpreter::GetMemoryStats() const
{
  return {{"free", m_free_ranges.get_stats()}};
}

std::size_t CachedInterpreter::DisassembleNearCode(const JitBlock& block,
                                                   std::ostream& stream) const
{
  return Disassemble(block, stream);
}

std::size_t CachedInterpreter::DisassembleFarCode(const JitBlock& block, std::ostream& stream) const
{
  stream << "N/A\n";
  return 0;
}

void CachedInterpreter::ClearCache()
{
  m_block_cache.Clear();
  m_block_cache.ClearRangesToFree();
  ClearCodeSpace();
  ResetFreeMemoryRanges();
  RefreshConfig();
#if NW_CI_FP && NW_CI_FP_CONFIG
  NWSetFPConfig(m_fprf, m_enable_float_exceptions, m_enable_div_by_zero_exceptions);
#endif
  Host_JitCacheInvalidation();
}

void CachedInterpreter::LogGeneratedCode() const
{
  std::ostringstream stream;

  stream << "\nPPC Code Buffer:\n";
  for (const PPCAnalyst::CodeOp& op :
       std::span{m_code_buffer.data(), code_block.m_num_instructions})
  {
    fmt::print(stream, "0x{:08x}\t\t{}\n", op.address,
               Common::GekkoDisassembler::Disassemble(op.inst.hex, op.address));
  }

  stream << "\nHost Code:\n";
  Disassemble(*js.curBlock, stream);

  // TODO C++20: std::ostringstream::view()
  DEBUG_LOG_FMT(DYNA_REC, "{}", std::move(stream).str());
}

#if !NW_CI_SPECIALIZED && !NW_CI_DIRECT
bool CachedInterpreter::NWWriteSpecialized(const PPCAnalyst::CodeOp&)
{
  return false;
}
#endif
#if !NW_CI_FUSE
std::span<const CachedInterpreter::NWFuseEntry> CachedInterpreter::NWFuseTable()
{
  return {};
}
#endif

template s32 CachedInterpreter::Interpret<false>(PowerPC::PowerPCState&, const InterpretOperands&);
template s32 CachedInterpreter::Interpret<true>(PowerPC::PowerPCState&, const InterpretOperands&);
template s32 CachedInterpreter::InterpretAndCheckExceptions<false>(
    PowerPC::PowerPCState&, const InterpretAndCheckExceptionsOperands&);
template s32 CachedInterpreter::InterpretAndCheckExceptions<true>(
    PowerPC::PowerPCState&, const InterpretAndCheckExceptionsOperands&);
template s32 CachedInterpreter::EndBlock<false>(PowerPC::PowerPCState&,
                                                const EndBlockOperands<false>&);
template s32 CachedInterpreter::EndBlock<true>(PowerPC::PowerPCState&,
                                               const EndBlockOperands<true>&);
