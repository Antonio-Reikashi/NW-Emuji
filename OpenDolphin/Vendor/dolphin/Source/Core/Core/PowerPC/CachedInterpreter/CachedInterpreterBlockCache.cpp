// Copyright 2024 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Core/PowerPC/CachedInterpreter/CachedInterpreterBlockCache.h"

#include "Core/PowerPC/CachedInterpreter/CachedInterpreterEmitter.h"
#include "Core/PowerPC/JitCommon/JitBase.h"

#include <cstring>

CachedInterpreterBlockCache::CachedInterpreterBlockCache(JitBase& jit) : JitBaseBlockCache{jit}
{
}

bool CachedInterpreterBlockCache::Init()
{
  ClearRangesToFree();
  return JitBaseBlockCache::Init();
}

unsigned long long g_nw_blocks_destroyed = 0, g_nw_links_written = 0, g_nw_links_cleared = 0;

void CachedInterpreterBlockCache::DestroyBlock(JitBlock& block)
{
  ++g_nw_blocks_destroyed;
  JitBaseBlockCache::DestroyBlock(block);

  if (block.near_begin != block.near_end)
    m_ranges_to_free_on_next_codegen.emplace_back(block.near_begin, block.near_end);
}

void CachedInterpreterBlockCache::ClearRangesToFree()
{
  m_ranges_to_free_on_next_codegen.clear();
}

void CachedInterpreterBlockCache::WriteLinkBlock(const JitBlock::LinkData& source,
                                                 const JitBlock* dest)
{
#if NW_CI_BLOCKLINK
  const u8* entry = dest ? dest->normalEntry : nullptr;
  ++(dest ? g_nw_links_written : g_nw_links_cleared);
  std::memcpy(source.exitPtrs, &entry, sizeof(entry));
#endif
}

void CachedInterpreterBlockCache::WriteDestroyBlock(const JitBlock& block)
{
  CachedInterpreterEmitter emitter(block.normalEntry, block.near_end);
  emitter.WritePoison();
}
