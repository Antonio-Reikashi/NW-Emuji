// Copyright 2026 NW-Emuji contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "Core/HW/CPU.h"
#include "Core/PowerPC/CachedInterpreter/CachedInterpreter.h"
#include "Core/PowerPC/PowerPC.h"

#if NW_CI_BLOCKLINK
[[gnu::always_inline]] inline const u8*
CachedInterpreter::EndBlockLinkedNext(PowerPC::PowerPCState& ppc_state,
                                      const EndBlockLinkedOperands& operands)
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
  if (ppc_state.downcount > 0 && *operands.state_ptr == CPU::State::Running &&
      static_cast<u32>(ppc_state.feature_flags) == operands.feature_flags)
  {
    const u32 pc = ppc_state.pc;
    return pc == operands.exit_addr[0] ? operands.dest[0] :
           pc == operands.exit_addr[1] ? operands.dest[1] :
                                         nullptr;
  }
  return nullptr;
}

[[gnu::always_inline]] inline const u8*
CachedInterpreter::EndBlockDispatchNext(PowerPC::PowerPCState& ppc_state,
                                        const EndBlockDispatchOperands& operands)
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
  if (ppc_state.downcount > 0 && *operands.state_ptr == CPU::State::Running)
  {
    return operands.block_cache->LookupFastEntry(ppc_state.pc,
                                                 static_cast<u32>(ppc_state.feature_flags));
  }
  return nullptr;
}
#endif
