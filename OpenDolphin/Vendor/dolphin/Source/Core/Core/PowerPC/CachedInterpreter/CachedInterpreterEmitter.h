// Copyright 2024 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <bit>
#include <cstddef>
#include <iosfwd>
#include <type_traits>
#include <vector>

#include "Common/CodeBlock.h"
#include "Common/CommonTypes.h"
#include "Core/PowerPC/NWSprintConfig.h"

namespace PowerPC
{
struct PowerPCState;
}

class CachedInterpreterEmitter
{
protected:
  // The return value of most callbacks is the distance in memory to the next callback.
  // If a callback returns 0, the block will be exited. The return value is signed to
  // support block-linking. 32-bit return values seem to perform better than 64-bit ones.
  template <class Operands>
  using Callback = s32 (*)(PowerPC::PowerPCState& ppc_state, const Operands& operands);
  using AnyCallback = s32 (*)(PowerPC::PowerPCState& ppc_state, const void* operands);

  template <class Operands>
  static consteval Callback<Operands> CallbackCast(Callback<Operands> callback)
  {
    return callback;
  }
  template <class Operands>
  static AnyCallback AnyCallbackCast(Callback<Operands> callback)
  {
    return std::bit_cast<AnyCallback>(callback);
  }
  static consteval AnyCallback AnyCallbackCast(AnyCallback callback) { return callback; }

  // Disassemble callbacks will always return the distance to the next callback.
  template <class Operands>
  using Disassemble = s32 (*)(std::ostream& stream, const Operands& operands);
  using AnyDisassemble = s32 (*)(std::ostream& stream, const void* operands);

  template <class Operands>
  static AnyDisassemble AnyDisassembleCast(Disassemble<Operands> disassemble)
  {
    return std::bit_cast<AnyDisassemble>(disassemble);
  }
  static consteval AnyDisassemble AnyDisassembleCast(AnyDisassemble disassemble)
  {
    return disassemble;
  }

  using TCallback = NW_CI_CALL void (*)(PowerPC::PowerPCState& ppc_state, const u8* self);
  template <class T>
  struct CallbackOperands;
  template <class O>
  struct CallbackOperands<s32 (*)(PowerPC::PowerPCState&, const O&)>
  {
    using type = O;
  };
  template <auto F>
  using OperandsOf = typename CallbackOperands<decltype(F)>::type;

  template <auto F>
  static NW_CI_CALL void ThreadedAdapter(PowerPC::PowerPCState& ppc_state, const u8* self)
  {
    s32 distance;
    [[clang::always_inline]] distance =
        F(ppc_state, *reinterpret_cast<const OperandsOf<F>*>(self + sizeof(AnyCallback)));
    if (distance == 0)
      return;
    const u8* next = self + distance;
    [[clang::musttail]] return (*reinterpret_cast<const TCallback*>(next))(ppc_state, next);
  }
  static NW_CI_CALL void ThreadedPoison(PowerPC::PowerPCState& ppc_state, const u8* self);

  template <auto F, TCallback G>
  static NW_CI_CALL void NWFused(PowerPC::PowerPCState& ppc_state, const u8* self)
  {
    constexpr s32 size = static_cast<s32>(sizeof(AnyCallback) + sizeof(OperandsOf<F>));
    s32 distance;
    [[clang::always_inline]] distance =
        F(ppc_state, *reinterpret_cast<const OperandsOf<F>*>(self + sizeof(AnyCallback)));
    if (distance == 0)
      return;
    const u8* next = self + distance;
    if (distance == size) [[likely]]
      [[clang::musttail]] return G(ppc_state, next);
    [[clang::musttail]] return (*reinterpret_cast<const TCallback*>(next))(ppc_state, next);
  }

  template <auto F, TCallback G>
  static NW_CI_CALL void NWFusedBranch(PowerPC::PowerPCState& ppc_state, const u8* self)
  {
    constexpr s32 size = static_cast<s32>(sizeof(AnyCallback) + sizeof(OperandsOf<F>));
    s32 distance;
    [[clang::always_inline]] distance =
        F(ppc_state, *reinterpret_cast<const OperandsOf<F>*>(self + sizeof(AnyCallback)));
    if (distance == 0)
      return;
    const u8* next = self + distance;
    if (distance == size) [[likely]]
      [[clang::noinline]] [[clang::musttail]] return G(ppc_state, next);
    [[clang::musttail]] return (*reinterpret_cast<const TCallback*>(next))(ppc_state, next);
  }

public:
  struct NWFuseEntry
  {
    TCallback first;
    TCallback second;
    TCallback fused;
    std::size_t size;
  };
  template <auto F, TCallback G>
  static constexpr NWFuseEntry NWFuse()
  {
    return {&ThreadedAdapter<F>, G, &NWFused<F, G>, sizeof(AnyCallback) + sizeof(OperandsOf<F>)};
  }
  template <auto F, TCallback G>
  static constexpr NWFuseEntry NWFuseBranch()
  {
    return {&ThreadedAdapter<F>, G, &NWFusedBranch<F, G>,
            sizeof(AnyCallback) + sizeof(OperandsOf<F>)};
  }

public:
  template <auto F>
  void WriteT(const OperandsOf<F>& operands)
  {
#if NW_CI_THREADED
    using Operands = OperandsOf<F>;
    static_assert(
        std::is_trivially_copyable_v<Operands> && std::is_trivially_destructible_v<Operands> &&
        alignof(Operands) <= alignof(AnyCallback) && sizeof(Operands) % alignof(AnyCallback) == 0);
    Write(std::bit_cast<AnyCallback>(&ThreadedAdapter<F>), &operands, sizeof(Operands));
#else
    Write(F, operands);
#endif
  }
  template <class Operands>
  void WriteRawT(TCallback callback, const Operands& operands)
  {
    Write(std::bit_cast<AnyCallback>(callback), &operands, sizeof(Operands));
  }
  void WriteRawBytesT(TCallback callback, const void* operands, std::size_t size)
  {
    Write(std::bit_cast<AnyCallback>(callback), operands, size);
  }
  void RewindTo(u8* code)
  {
    m_code = code;
    if (m_records)
    {
      while (!m_records->empty() && m_records->back() >= code)
        m_records->pop_back();
    }
  }
  void SetRecordList(std::vector<u8*>* records) { m_records = records; }
  void WritePoison()
  {
#if NW_CI_THREADED
    Write(std::bit_cast<AnyCallback>(&ThreadedPoison), nullptr, 0);
#else
    Write(PoisonCallback);
#endif
  }

  CachedInterpreterEmitter() = default;
  explicit CachedInterpreterEmitter(u8* begin, u8* end) : m_code(begin), m_code_end(end) {}

  template <class Operands>
  void Write(Callback<Operands> callback, const Operands& operands)
  {
    // I would use std::is_trivial_v, but almost every operands struct uses
    // references instead of pointers to make the callback functions nicer.
    static_assert(
        std::is_trivially_copyable_v<Operands> && std::is_trivially_destructible_v<Operands> &&
        alignof(Operands) <= alignof(AnyCallback) && sizeof(Operands) % alignof(AnyCallback) == 0);
    Write(AnyCallbackCast(callback), &operands, sizeof(Operands));
  }
  void Write(AnyCallback callback) { Write(callback, nullptr, 0); }

  const u8* GetCodePtr() const { return m_code; }
  u8* GetWritableCodePtr() { return m_code; }
  const u8* GetCodeEnd() const { return m_code_end; }
  u8* GetWritableCodeEnd() { return m_code_end; }
  // Should be checked after a block of code has been generated to see if the code has been
  // successfully written to memory. Do not call the generated code when this returns true!
  bool HasWriteFailed() const { return m_write_failed; }

  void SetCodePtr(u8* begin, u8* end)
  {
    m_code = begin;
    m_code_end = end;
    m_write_failed = false;
  }

  static s32 PoisonCallback(PowerPC::PowerPCState& ppc_state, const void* operands);
  static s32 PoisonCallback(std::ostream& stream, const void* operands);

private:
  void Write(AnyCallback callback, const void* operands, std::size_t size);

  // Pointer to memory where code will be emitted to.
  u8* m_code = nullptr;
  // Pointer past the end of the memory region we're allowed to emit to.
  // Writes that would reach this memory are refused and will set the m_write_failed flag instead.
  u8* m_code_end = nullptr;
  // Set to true when a write request happens that would write past m_code_end.
  // Must be cleared with SetCodePtr() afterwards.
  bool m_write_failed = false;
  std::vector<u8*>* m_records = nullptr;
};

class CachedInterpreterCodeBlock : public Common::CodeBlock<CachedInterpreterEmitter, false>
{
private:
  void PoisonMemory() override;
};
