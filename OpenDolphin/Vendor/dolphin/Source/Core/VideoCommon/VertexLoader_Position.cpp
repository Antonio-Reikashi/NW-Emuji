// Copyright 2008 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "VideoCommon/VertexLoader_Position.h"

#include <limits>
#include <type_traits>

#include "Common/CommonTypes.h"
#include "Common/EnumMap.h"
#include "Common/Swap.h"

#include "VideoCommon/VertexLoader.h"
#include "VideoCommon/VertexLoaderManager.h"
#include "VideoCommon/VertexLoaderUtils.h"
#include "VideoCommon/VideoCommon.h"

namespace
{
template <typename T>
constexpr float PosScale(T val, float scale)
{
  return val * scale;
}

template <>
constexpr float PosScale(float val, float /* scale */)
{
  return val;
}

template <typename T, int N>
VertexLoaderCursor Pos_ReadDirect(VertexLoader* loader, VertexLoaderCursor c)
{
  static_assert(N <= 3, "N > 3 is not sane!");
  const auto scale = loader->m_posScale;
  const int remaining = loader->m_remaining;

  for (int i = 0; i < N; ++i)
  {
    const float value = PosScale(DataRead<T>(c.src), scale);
    if (remaining < 3)
      VertexLoaderManager::position_cache[remaining][i] = value;
    DataWrite(c.dst, value);
  }

  LOG_VTX();
  return c;
}

template <typename I, typename T, int N>
VertexLoaderCursor Pos_ReadIndex(VertexLoader* loader, VertexLoaderCursor c)
{
  static_assert(std::is_unsigned<I>::value, "Only unsigned I is sane!");
  static_assert(N <= 3, "N > 3 is not sane!");

  const auto index = DataRead<I>(c.src);
  const bool skip = index == std::numeric_limits<I>::max();
  loader->m_vertexSkip = skip;
  const auto data =
      reinterpret_cast<const T*>(VertexLoaderManager::cached_arraybases[CPArray::Position] +
                                 (index * g_main_cp_state.array_strides[CPArray::Position]));
  const auto scale = loader->m_posScale;
  const int remaining = loader->m_remaining;

  for (int i = 0; i < N; ++i)
  {
    const float value = PosScale(Common::FromBigEndian(data[i]), scale);
    if (remaining < 3 && !skip)
      VertexLoaderManager::position_cache[remaining][i] = value;
    DataWrite(c.dst, value);
  }

  LOG_VTX();
  return c;
}

using ComponentCountRow = Common::EnumMap<TPipelineFunction, CoordComponentCount::XYZ>;
using ComponentFormatTable = Common::EnumMap<ComponentCountRow, ComponentFormat::InvalidFloat7>;
using Table = Common::EnumMap<ComponentFormatTable, VertexComponentFormat::Index16>;

constexpr Table s_table_read_position = {
    ComponentFormatTable({
        ComponentCountRow(nullptr, nullptr),
        ComponentCountRow(nullptr, nullptr),
        ComponentCountRow(nullptr, nullptr),
        ComponentCountRow(nullptr, nullptr),
        ComponentCountRow(nullptr, nullptr),
        ComponentCountRow(nullptr, nullptr),
        ComponentCountRow(nullptr, nullptr),
        ComponentCountRow(nullptr, nullptr),
    }),
    ComponentFormatTable({
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadDirect<u8, 2>>, VertexLoaderStageFn<Pos_ReadDirect<u8, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadDirect<s8, 2>>, VertexLoaderStageFn<Pos_ReadDirect<s8, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadDirect<u16, 2>>, VertexLoaderStageFn<Pos_ReadDirect<u16, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadDirect<s16, 2>>, VertexLoaderStageFn<Pos_ReadDirect<s16, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadDirect<float, 2>>, VertexLoaderStageFn<Pos_ReadDirect<float, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadDirect<float, 2>>, VertexLoaderStageFn<Pos_ReadDirect<float, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadDirect<float, 2>>, VertexLoaderStageFn<Pos_ReadDirect<float, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadDirect<float, 2>>, VertexLoaderStageFn<Pos_ReadDirect<float, 3>>),
    }),
    ComponentFormatTable({
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u8, u8, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u8, u8, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u8, s8, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u8, s8, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u8, u16, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u8, u16, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u8, s16, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u8, s16, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u8, float, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u8, float, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u8, float, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u8, float, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u8, float, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u8, float, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u8, float, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u8, float, 3>>),
    }),
    ComponentFormatTable({
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u16, u8, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u16, u8, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u16, s8, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u16, s8, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u16, u16, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u16, u16, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u16, s16, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u16, s16, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u16, float, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u16, float, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u16, float, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u16, float, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u16, float, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u16, float, 3>>),
        ComponentCountRow(VertexLoaderStageFn<Pos_ReadIndex<u16, float, 2>>, VertexLoaderStageFn<Pos_ReadIndex<u16, float, 3>>),
    }),
};
}  // Anonymous namespace

TPipelineFunction VertexLoader_Position::GetFunction(VertexComponentFormat type,
                                                     ComponentFormat format,
                                                     CoordComponentCount elements)
{
  return s_table_read_position[type][format][elements];
}
