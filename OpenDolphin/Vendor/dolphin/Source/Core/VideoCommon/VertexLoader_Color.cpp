// Copyright 2008 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "VideoCommon/VertexLoader_Color.h"

#include <cstring>

#include "Common/CommonTypes.h"
#include "Common/EnumMap.h"
#include "Common/MsgHandler.h"
#include "Common/Swap.h"

#include "VideoCommon/VertexLoader.h"
#include "VideoCommon/VertexLoaderManager.h"
#include "VideoCommon/VertexLoaderUtils.h"

namespace
{
VertexLoaderCursor Color_Read_Dummy(VertexLoader* loader, VertexLoaderCursor c)
{
  loader->m_colIndex++;
  return c;
}

constexpr u32 alpha_mask = 0xFF000000;

void SetCol(VertexLoader* loader, u8*& dst, u32 val)
{
  DataWrite(dst, val);
  loader->m_colIndex++;
}

// Color comes in format BARG in 16 bits
// BARG -> AABBGGRR
void SetCol4444(VertexLoader* loader, u8*& dst, u16 val_)
{
  u32 col, val = val_;
  col = val & 0x00F0;           // col  = 000000R0;
  col |= (val & 0x000F) << 12;  // col |= 0000G000;
  col |= (val & 0xF000) << 8;   // col |= 00B00000;
  col |= (val & 0x0F00) << 20;  // col |= A0000000;
  col |= col >> 4;              // col  = A0B0G0R0 | 0A0B0G0R;
  SetCol(loader, dst, col);
}

// Color comes in format RGBA
// RRRRRRGG GGGGBBBB BBAAAAAA
void SetCol6666(VertexLoader* loader, u8*& dst, u32 val)
{
  u32 col = (val >> 16) & 0x000000FC;
  col |= (val >> 2) & 0x0000FC00;
  col |= (val << 12) & 0x00FC0000;
  col |= (val << 26) & 0xFC000000;
  col |= (col >> 6) & 0x03030303;
  SetCol(loader, dst, col);
}

// Color comes in RGB
// RRRRRGGG GGGBBBBB
void SetCol565(VertexLoader* loader, u8*& dst, u16 val_)
{
  u32 col, val = val_;
  col = (val >> 8) & 0x0000F8;
  col |= (val << 5) & 0x00FC00;
  col |= (val << 19) & 0xF80000;
  col |= (col >> 5) & 0x070007;
  col |= (col >> 6) & 0x000300;
  SetCol(loader, dst, col | alpha_mask);
}

u32 Read32(const u8* addr)
{
  u32 value;
  std::memcpy(&value, addr, sizeof(u32));
  return value;
}

u32 Read24(const u8* addr)
{
  return Read32(addr) | alpha_mask;
}

template <typename I>
VertexLoaderCursor Color_ReadIndex_16b_565(VertexLoader* loader, VertexLoaderCursor c)
{
  const auto index = DataRead<I>(c.src);
  const u8* const address =
      VertexLoaderManager::cached_arraybases[CPArray::Color0 + loader->m_colIndex] +
      (index * g_main_cp_state.array_strides[CPArray::Color0 + loader->m_colIndex]);

  u16 value;
  std::memcpy(&value, address, sizeof(u16));

  SetCol565(loader, c.dst, Common::swap16(value));
  return c;
}

template <typename I>
VertexLoaderCursor Color_ReadIndex_24b_888(VertexLoader* loader, VertexLoaderCursor c)
{
  const auto index = DataRead<I>(c.src);
  const u8* address = VertexLoaderManager::cached_arraybases[CPArray::Color0 + loader->m_colIndex] +
                      (index * g_main_cp_state.array_strides[CPArray::Color0 + loader->m_colIndex]);
  SetCol(loader, c.dst, Read24(address));
  return c;
}

template <typename I>
VertexLoaderCursor Color_ReadIndex_32b_888x(VertexLoader* loader, VertexLoaderCursor c)
{
  const auto index = DataRead<I>(c.src);
  const u8* address = VertexLoaderManager::cached_arraybases[CPArray::Color0 + loader->m_colIndex] +
                      (index * g_main_cp_state.array_strides[CPArray::Color0 + loader->m_colIndex]);
  SetCol(loader, c.dst, Read24(address));
  return c;
}

template <typename I>
VertexLoaderCursor Color_ReadIndex_16b_4444(VertexLoader* loader, VertexLoaderCursor c)
{
  const auto index = DataRead<I>(c.src);
  const u8* const address =
      VertexLoaderManager::cached_arraybases[CPArray::Color0 + loader->m_colIndex] +
      (index * g_main_cp_state.array_strides[CPArray::Color0 + loader->m_colIndex]);

  u16 value;
  std::memcpy(&value, address, sizeof(u16));

  SetCol4444(loader, c.dst, value);
  return c;
}

template <typename I>
VertexLoaderCursor Color_ReadIndex_24b_6666(VertexLoader* loader, VertexLoaderCursor c)
{
  const auto index = DataRead<I>(c.src);
  const u8* data = VertexLoaderManager::cached_arraybases[CPArray::Color0 + loader->m_colIndex] +
                   (index * g_main_cp_state.array_strides[CPArray::Color0 + loader->m_colIndex]);
  const u32 val = Common::swap24(data);
  SetCol6666(loader, c.dst, val);
  return c;
}

template <typename I>
VertexLoaderCursor Color_ReadIndex_32b_8888(VertexLoader* loader, VertexLoaderCursor c)
{
  const auto index = DataRead<I>(c.src);
  const u8* address = VertexLoaderManager::cached_arraybases[CPArray::Color0 + loader->m_colIndex] +
                      (index * g_main_cp_state.array_strides[CPArray::Color0 + loader->m_colIndex]);
  SetCol(loader, c.dst, Read32(address));
  return c;
}

VertexLoaderCursor Color_ReadDirect_24b_888(VertexLoader* loader, VertexLoaderCursor c)
{
  SetCol(loader, c.dst, Read24(c.src));
  c.src += 3;
  return c;
}

VertexLoaderCursor Color_ReadDirect_32b_888x(VertexLoader* loader, VertexLoaderCursor c)
{
  SetCol(loader, c.dst, Read24(c.src));
  c.src += 4;
  return c;
}

VertexLoaderCursor Color_ReadDirect_16b_565(VertexLoader* loader, VertexLoaderCursor c)
{
  SetCol565(loader, c.dst, DataRead<u16>(c.src));
  return c;
}

VertexLoaderCursor Color_ReadDirect_16b_4444(VertexLoader* loader, VertexLoaderCursor c)
{
  u16 value;
  std::memcpy(&value, c.src, sizeof(u16));

  SetCol4444(loader, c.dst, value);
  c.src += 2;
  return c;
}

VertexLoaderCursor Color_ReadDirect_24b_6666(VertexLoader* loader, VertexLoaderCursor c)
{
  SetCol6666(loader, c.dst, Common::swap24(c.src));
  c.src += 3;
  return c;
}

VertexLoaderCursor Color_ReadDirect_32b_8888(VertexLoader* loader, VertexLoaderCursor c)
{
  SetCol(loader, c.dst, DataReadU32Unswapped(c.src));
  return c;
}

using Row = Common::EnumMap<TPipelineFunction, ColorFormat::RGBA8888>;
using Table = Common::EnumMap<Row, VertexComponentFormat::Index16>;

constexpr Table s_table_read_color = {
    Row(nullptr, nullptr, nullptr, nullptr, nullptr, nullptr),
    Row(VertexLoaderStageFn<Color_ReadDirect_16b_565>, VertexLoaderStageFn<Color_ReadDirect_24b_888>, VertexLoaderStageFn<Color_ReadDirect_32b_888x>,
        VertexLoaderStageFn<Color_ReadDirect_16b_4444>, VertexLoaderStageFn<Color_ReadDirect_24b_6666>, VertexLoaderStageFn<Color_ReadDirect_32b_8888>),
    Row(VertexLoaderStageFn<Color_ReadIndex_16b_565<u8>>, VertexLoaderStageFn<Color_ReadIndex_24b_888<u8>>, VertexLoaderStageFn<Color_ReadIndex_32b_888x<u8>>,
        VertexLoaderStageFn<Color_ReadIndex_16b_4444<u8>>, VertexLoaderStageFn<Color_ReadIndex_24b_6666<u8>>, VertexLoaderStageFn<Color_ReadIndex_32b_8888<u8>>),
    Row(VertexLoaderStageFn<Color_ReadIndex_16b_565<u16>>, VertexLoaderStageFn<Color_ReadIndex_24b_888<u16>>, VertexLoaderStageFn<Color_ReadIndex_32b_888x<u16>>,
        VertexLoaderStageFn<Color_ReadIndex_16b_4444<u16>>, VertexLoaderStageFn<Color_ReadIndex_24b_6666<u16>>,
        VertexLoaderStageFn<Color_ReadIndex_32b_8888<u16>>),
};

}  // Anonymous namespace

TPipelineFunction VertexLoader_Color::GetFunction(VertexComponentFormat type, ColorFormat format)
{
  if (format > ColorFormat::RGBA8888)
  {
    PanicAlertFmt("Invalid color format {}", format);
    return nullptr;
  }
  return s_table_read_color[type][format];
}

TPipelineFunction VertexLoader_Color::GetDummyFunction()
{
  return VertexLoaderStageFn<Color_Read_Dummy>;
}
