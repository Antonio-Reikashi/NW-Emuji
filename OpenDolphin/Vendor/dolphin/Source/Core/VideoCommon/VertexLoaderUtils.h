// Copyright 2008 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <cstring>

#include "Common/CommonTypes.h"
#include "Common/Inline.h"
#include "Common/Swap.h"
#include "VideoCommon/VertexLoader.h"

template <typename T>
DOLPHIN_FORCE_INLINE T DataPeek(int _uOffset, const u8* bufp)
{
  T result;
  std::memcpy(&result, &bufp[_uOffset], sizeof(T));
  return Common::FromBigEndian(result);
}

template <typename T>
DOLPHIN_FORCE_INLINE T DataRead(const u8*& bufp)
{
  auto const result = DataPeek<T>(0, bufp);
  bufp += sizeof(T);
  return result;
}

DOLPHIN_FORCE_INLINE u32 DataReadU32Unswapped(const u8*& bufp)
{
  u32 result;
  std::memcpy(&result, bufp, sizeof(u32));
  bufp += sizeof(u32);
  return result;
}

template <typename T>
DOLPHIN_FORCE_INLINE void DataWrite(u8*& dst, T data)
{
  std::memcpy(dst, &data, sizeof(T));
  dst += sizeof(T);
}

template <TComponentFunction F>
void VertexLoaderStageFn(VertexLoader* loader, const u8* src, u8* dst, const VertexLoaderStage* next)
{
  const VertexLoaderCursor c = F(loader, {src, dst});
  [[clang::musttail]] return next->fn(loader, c.src, c.dst, next + 1);
}
