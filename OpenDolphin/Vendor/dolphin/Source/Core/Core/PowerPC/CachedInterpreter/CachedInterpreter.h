// Copyright 2014 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstddef>
#include <cstring>
#include <span>
#include <vector>

#include "Common/CommonTypes.h"
#include "Common/RangeSizeSet.h"
#include "Core/PowerPC/CachedInterpreter/CachedInterpreterBlockCache.h"
#include "Core/PowerPC/CachedInterpreter/CachedInterpreterEmitter.h"
#include "Core/PowerPC/JitCommon/JitBase.h"
#include "Core/PowerPC/PPCAnalyst.h"

namespace CoreTiming
{
class CoreTimingManager;
}
namespace CPU
{
enum class State;
}
class Interpreter;

class CachedInterpreter : public JitBase, public CachedInterpreterCodeBlock
{
public:
  explicit CachedInterpreter(Core::System& system);
  CachedInterpreter(const CachedInterpreter&) = delete;
  CachedInterpreter(CachedInterpreter&&) = delete;
  CachedInterpreter& operator=(const CachedInterpreter&) = delete;
  CachedInterpreter& operator=(CachedInterpreter&&) = delete;
  ~CachedInterpreter() override;

  [[nodiscard]] bool Init() override;
  void Shutdown() override;

  bool HandleFault(uintptr_t access_address, SContext* ctx) override { return false; }
  void ClearCache() override;

  bool UsesExceptionCheckAddresses() const override;

  void Run() override;
  void SingleStep() override;

  void Jit(u32 address) override;
  void Jit(u32 address, bool clear_cache_and_retry_on_failure);
  bool DoJit(u32 address, JitBlock* b, u32 nextPC);

  void EraseSingleBlock(const JitBlock& block) override;
  std::vector<MemoryStats> GetMemoryStats() const override;

  static std::size_t Disassemble(const JitBlock& block, std::ostream& stream);

  std::size_t DisassembleNearCode(const JitBlock& block, std::ostream& stream) const override;
  std::size_t DisassembleFarCode(const JitBlock& block, std::ostream& stream) const override;

  JitBaseBlockCache* GetBlockCache() override { return &m_block_cache; }
  const char* GetName() const override { return "Cached Interpreter"; }
  const CommonAsmRoutinesBase* GetAsmRoutines() override { return nullptr; }

private:
  void ExecuteOneBlock();

  bool HandleFunctionHooking(u32 address);
  void NWFuseRecords();
  static std::span<const NWFuseEntry> NWFuseTable();
  std::vector<u8*> m_nw_records;
  void WriteEndBlock(int num_exits = 0, u32 exit0 = 0, u32 exit1 = 0);
  bool NWWriteSpecialized(const PPCAnalyst::CodeOp& op);
  bool NWWriteHot(const PPCAnalyst::CodeOp& op);
#if NW_CI_FP
  bool NWWriteFP(const PPCAnalyst::CodeOp& op);
#endif
#if NW_CI_IDLE_EXT
  struct NWIdleExtOperands;
  bool NWWriteIdleExt(const PPCAnalyst::CodeOp& op);
  static s32 NWCheckIdleExt(PowerPC::PowerPCState& ppc_state, const NWIdleExtOperands& operands);
#endif
  bool NWDeferCmp(const PPCAnalyst::CodeOp& op, u8 kind, u8 crf, u8 a, u8 b, u32 imm);
  struct
  {
    bool valid;
    u8 kind, crf, a, b;
    u32 imm;
  } m_nw_pending_cmp{};
  bool NWDeferPair(const PPCAnalyst::CodeOp& op, u8 kind);
  struct
  {
    bool valid;
    u8 kind;
    u8 r, a;
    u32 imm;
  } m_nw_pending_pair{};
  struct EndBlockLinkedOperands;
  struct NWCountOperands;
  static s32 NWCount(PowerPC::PowerPCState& ppc_state, const NWCountOperands& operands);
  static NW_CI_CALL void EndBlockLinked(PowerPC::PowerPCState& ppc_state, const u8* self);
  struct EndBlockDispatchOperands;
  static NW_CI_CALL void EndBlockDispatch(PowerPC::PowerPCState& ppc_state, const u8* self);
  static const u8* EndBlockLinkedNext(PowerPC::PowerPCState& ppc_state,
                                      const EndBlockLinkedOperands& operands);
  static const u8* EndBlockDispatchNext(PowerPC::PowerPCState& ppc_state,
                                        const EndBlockDispatchOperands& operands);
  template <auto F>
  static NW_CI_CALL void NWBranchEndLinked(PowerPC::PowerPCState& ppc_state, const u8* self);
  template <auto F>
  static NW_CI_CALL void NWBranchEndDispatch(PowerPC::PowerPCState& ppc_state, const u8* self);
  struct NWFastBranch
  {
    u8 kind;
    u8 field, bit, lk, bo, bi;
    u32 current_pc;
    u32 target;
  };
  template <auto F>
  void NWWriteBranch(const OperandsOf<F>& operands, const NWFastBranch& fast = {});
  bool NWWriteFastExit(int num_exits, u32 exit0, u32 exit1);
  bool m_nw_block_hle = false;
  struct
  {
    u8* start;
    u8* end;
    u32 address;
    u8 kind, crf, a, b;
    u32 imm;
  } m_nw_last_cmp{};
  bool NWCanFuseBranchEnd() const;
  void NWWriteBranchEnd(TCallback fused, const void* end_operands, std::size_t end_size);
  template <class O>
  struct NWFpuCheckedOperands;
  template <auto F>
  static s32 NWFpuChecked(PowerPC::PowerPCState& ppc_state,
                          const NWFpuCheckedOperands<OperandsOf<F>>& operands);
  struct
  {
    u8* start;
    u8* end;
  } m_nw_fpu_check{};

public:
  template <auto F>
  void WriteT(const OperandsOf<F>& operands);

private:
  struct
  {
    u8* start;
    u8* end;
    std::size_t operands_size;
    TCallback linked;
    TCallback dispatch;
    NWFastBranch fast;
  } m_nw_branch_end{};

  // Finds a free memory region and sets the code emitter to point at that region.
  // Returns false if no free memory region can be found.
  bool SetEmitterStateToFreeCodeRegion();

  void FreeRanges();
  void ResetFreeMemoryRanges();

  void LogGeneratedCode() const;

  struct StartProfiledBlockOperands;
  template <bool profiled>
  struct EndBlockOperands;
  struct InterpretOperands;
  struct InterpretAndCheckExceptionsOperands;
  struct HLEFunctionOperands;
  struct WriteBrokenBlockNPCOperands;
  struct CheckHaltOperands;
  struct CheckIdleOperands;

  static s32 StartProfiledBlock(PowerPC::PowerPCState& ppc_state,
                                const StartProfiledBlockOperands& operands);
  static s32 StartProfiledBlock(std::ostream& stream, const StartProfiledBlockOperands& operands);
  template <bool profiled>
  static s32 EndBlock(PowerPC::PowerPCState& ppc_state, const EndBlockOperands<profiled>& operands);
  template <bool profiled>
  static s32 EndBlock(std::ostream& stream, const EndBlockOperands<profiled>& operands);
  template <bool write_pc>
  static s32 Interpret(PowerPC::PowerPCState& ppc_state, const InterpretOperands& operands);
  template <bool write_pc>
  static s32 Interpret(std::ostream& stream, const InterpretOperands& operands);
  template <bool write_pc>
  static s32 InterpretAndCheckExceptions(PowerPC::PowerPCState& ppc_state,
                                         const InterpretAndCheckExceptionsOperands& operands);
  template <bool write_pc>
  static s32 InterpretAndCheckExceptions(std::ostream& stream,
                                         const InterpretAndCheckExceptionsOperands& operands);
  static s32 HLEFunction(PowerPC::PowerPCState& ppc_state, const HLEFunctionOperands& operands);
  static s32 HLEFunction(std::ostream& stream, const HLEFunctionOperands& operands);
  static s32 WriteBrokenBlockNPC(PowerPC::PowerPCState& ppc_state,
                                 const WriteBrokenBlockNPCOperands& operands);
  static s32 NWFollowLink(PowerPC::PowerPCState& ppc_state,
                          const WriteBrokenBlockNPCOperands& operands);
  static s32 NWFollowLink(std::ostream& stream, const WriteBrokenBlockNPCOperands& operands);
  static s32 WriteBrokenBlockNPC(std::ostream& stream, const WriteBrokenBlockNPCOperands& operands);
  static s32 CheckFPU(PowerPC::PowerPCState& ppc_state, const CheckHaltOperands& operands);
  static s32 CheckFPU(std::ostream& stream, const CheckHaltOperands& operands);
  static s32 CheckBreakpoint(PowerPC::PowerPCState& ppc_state, const CheckHaltOperands& operands);
  static s32 CheckBreakpoint(std::ostream& stream, const CheckHaltOperands& operands);
  static s32 CheckIdle(PowerPC::PowerPCState& ppc_state, const CheckIdleOperands& operands);
  static s32 CheckIdle(std::ostream& stream, const CheckIdleOperands& operands);

  Common::RangeSizeSet<u8*> m_free_ranges;
  CachedInterpreterBlockCache m_block_cache;
};

struct CachedInterpreter::StartProfiledBlockOperands
{
  JitBlock::ProfileData* profile_data;
};

template <>
struct CachedInterpreter::EndBlockOperands<false>
{
  u32 downcount;
  u32 num_load_stores;
  u32 num_fp_inst;
  u32 : 32;
};

template <>
struct CachedInterpreter::EndBlockOperands<true> : CachedInterpreter::EndBlockOperands<false>
{
  JitBlock::ProfileData* profile_data;
};

struct CachedInterpreter::EndBlockDispatchOperands
{
  u32 downcount;
  u32 num_load_stores;
  u32 num_fp_inst;
  u32 : 32;
  const CPU::State* state_ptr;
  const JitBaseBlockCache* block_cache;
};

struct CachedInterpreter::EndBlockLinkedOperands
{
  u32 downcount;
  u32 num_load_stores;
  u32 num_fp_inst;
  u32 feature_flags;
  const CPU::State* state_ptr;
  u32 exit_addr[2];
  const u8* dest[2];
};

struct CachedInterpreter::InterpretOperands
{
  Interpreter& interpreter;
  void (*func)(Interpreter&, UGeckoInstruction);  // Interpreter::Instruction
  u32 current_pc;
  UGeckoInstruction inst;
};

struct CachedInterpreter::InterpretAndCheckExceptionsOperands : InterpretOperands
{
  PowerPC::PowerPCManager& power_pc;
  u32 downcount;
};

struct CachedInterpreter::HLEFunctionOperands
{
  Core::System& system;
  u32 current_pc;
  u32 hook_index;
};

struct CachedInterpreter::WriteBrokenBlockNPCOperands
{
  u32 current_pc;
  u32 : 32;
};

struct CachedInterpreter::CheckHaltOperands
{
  PowerPC::PowerPCManager& power_pc;
  u32 current_pc;
  u32 downcount;
};

struct CachedInterpreter::CheckIdleOperands
{
  CoreTiming::CoreTimingManager& core_timing;
  u32 idle_pc;
};

template <class O>
struct CachedInterpreter::NWFpuCheckedOperands
{
  CheckHaltOperands check;
  O op;
};

template <auto F>
s32 CachedInterpreter::NWFpuChecked(PowerPC::PowerPCState& ppc_state,
                                    const NWFpuCheckedOperands<OperandsOf<F>>& operands)
{
  if (!ppc_state.msr.FP) [[unlikely]]
  {
    CheckFPU(ppc_state, operands.check);
    return 0;
  }
  s32 distance;
  [[clang::always_inline]] distance = F(ppc_state, operands.op);
  return distance == 0 ? 0 : distance + static_cast<s32>(sizeof(CheckHaltOperands));
}

template <auto F>
void CachedInterpreter::WriteT(const OperandsOf<F>& operands)
{
#if NW_CI_THREADED
  using Operands = OperandsOf<F>;
  using Fused = NWFpuCheckedOperands<Operands>;
  static_assert(sizeof(Fused) == sizeof(CheckHaltOperands) + sizeof(Operands));
  if (m_nw_fpu_check.start != nullptr && m_nw_fpu_check.end == GetCodePtr() && !HasWriteFailed())
  {
    alignas(Fused) u8 buffer[sizeof(Fused)];
    std::memcpy(buffer, m_nw_fpu_check.start + sizeof(AnyCallback), sizeof(CheckHaltOperands));
    std::memcpy(buffer + sizeof(CheckHaltOperands), &operands, sizeof(Operands));
    RewindTo(m_nw_fpu_check.start);
    m_nw_fpu_check = {};
    WriteRawBytesT(&ThreadedAdapter<CallbackCast(NWFpuChecked<F>)>, buffer, sizeof(Fused));
    return;
  }
#endif
  m_nw_fpu_check = {};
  CachedInterpreterEmitter::WriteT<F>(operands);
}
