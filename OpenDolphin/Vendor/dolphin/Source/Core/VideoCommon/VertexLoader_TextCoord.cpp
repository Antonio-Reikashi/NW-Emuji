// Copyright 2008 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "VideoCommon/VertexLoader_TextCoord.h"

#include <type_traits>

#include "Common/CommonTypes.h"
#include "Common/Swap.h"

#include "VideoCommon/VertexLoader.h"
#include "VideoCommon/VertexLoaderManager.h"
#include "VideoCommon/VertexLoaderUtils.h"

namespace
{
VertexLoaderCursor TexCoord_Read_Dummy(VertexLoader* loader, VertexLoaderCursor c)
{
  loader->m_tcIndex++;
  return c;
}

template <typename T>
constexpr float TCScale(T val, float scale)
{
  return val * scale;
}

template <>
constexpr float TCScale(float val, float /* scale */)
{
  return val;
}

template <typename T, int N>
VertexLoaderCursor TexCoord_ReadDirect(VertexLoader* loader, VertexLoaderCursor c)
{
  const int tc_index = loader->m_tcIndex;
  const auto scale = loader->m_tcScale[tc_index];

  for (int i = 0; i != N; ++i)
    DataWrite(c.dst, TCScale(DataRead<T>(c.src), scale));

  loader->m_tcIndex = tc_index + 1;
  return c;
}

template <typename I, typename T, int N>
VertexLoaderCursor TexCoord_ReadIndex(VertexLoader* loader, VertexLoaderCursor c)
{
  static_assert(std::is_unsigned<I>::value, "Only unsigned I is sane!");

  const int tc_index = loader->m_tcIndex;
  const auto index = DataRead<I>(c.src);
  const auto data = reinterpret_cast<const T*>(
      VertexLoaderManager::cached_arraybases[CPArray::TexCoord0 + tc_index] +
      (index * g_main_cp_state.array_strides[CPArray::TexCoord0 + tc_index]));
  const auto scale = loader->m_tcScale[tc_index];

  for (int i = 0; i != N; ++i)
    DataWrite(c.dst, TCScale(Common::FromBigEndian(data[i]), scale));

  loader->m_tcIndex = tc_index + 1;
  return c;
}

using ComponentCountRow = Common::EnumMap<TPipelineFunction, TexComponentCount::ST>;
using ComponentFormatTable = Common::EnumMap<ComponentCountRow, ComponentFormat::InvalidFloat7>;
using Table = Common::EnumMap<ComponentFormatTable, VertexComponentFormat::Index16>;

constexpr Table s_table_read_tex_coord = {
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
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadDirect<u8, 1>>, VertexLoaderStageFn<TexCoord_ReadDirect<u8, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadDirect<s8, 1>>, VertexLoaderStageFn<TexCoord_ReadDirect<s8, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadDirect<u16, 1>>, VertexLoaderStageFn<TexCoord_ReadDirect<u16, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadDirect<s16, 1>>, VertexLoaderStageFn<TexCoord_ReadDirect<s16, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadDirect<float, 1>>, VertexLoaderStageFn<TexCoord_ReadDirect<float, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadDirect<float, 1>>, VertexLoaderStageFn<TexCoord_ReadDirect<float, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadDirect<float, 1>>, VertexLoaderStageFn<TexCoord_ReadDirect<float, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadDirect<float, 1>>, VertexLoaderStageFn<TexCoord_ReadDirect<float, 2>>),
    }),
    ComponentFormatTable({
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u8, u8, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u8, u8, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u8, s8, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u8, s8, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u8, u16, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u8, u16, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u8, s16, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u8, s16, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u8, float, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u8, float, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u8, float, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u8, float, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u8, float, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u8, float, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u8, float, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u8, float, 2>>),
    }),
    ComponentFormatTable({
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u16, u8, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u16, u8, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u16, s8, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u16, s8, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u16, u16, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u16, u16, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u16, s16, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u16, s16, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u16, float, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u16, float, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u16, float, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u16, float, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u16, float, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u16, float, 2>>),
        ComponentCountRow(VertexLoaderStageFn<TexCoord_ReadIndex<u16, float, 1>>, VertexLoaderStageFn<TexCoord_ReadIndex<u16, float, 2>>),
    }),
};
}  // Anonymous namespace

TPipelineFunction VertexLoader_TextCoord::GetFunction(VertexComponentFormat type,
                                                      ComponentFormat format,
                                                      TexComponentCount elements)
{
  return s_table_read_tex_coord[type][format][elements];
}

TPipelineFunction VertexLoader_TextCoord::GetDummyFunction()
{
  return VertexLoaderStageFn<TexCoord_Read_Dummy>;
}
