// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace x86i {

using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using s8 = int8_t;
using s16 = int16_t;
using s32 = int32_t;
using s64 = int64_t;

enum class Sys : u32 { In, Out, Ins, Outs, Cli, Sti, Hlt, Int, Int3, Iret, Ud, Rdmsr, Wrmsr, Wbinvd, Cpuid, Rdtsc, Other, Interrupt, Hook };

struct Cpu;
struct Op;
#if defined(__aarch64__) && __has_attribute(preserve_none)
#define X86I_CALL __attribute__((preserve_none))
#else
#define X86I_CALL
#endif
using Fn = X86I_CALL void (*)(Cpu*, const Op*, u8*, u64, u32);

struct Op {
  Fn fn;
  u8 d, b, x, s;
  u32 disp;
  u32 imm;
  u32 eip;
};

struct Slot {
  u32 eip;
  u32 pad;
  const Op* op;
};

union Vec {
  float f[4];
  u32 u[4];
  u64 q[2];
};

struct alignas(64) Cpu {
  union {
    u32 r[10];
    u16 h[20];
    u8 b[40];
  };
  u32 eip;
  u32 fa;
  u64 fr;
  u64 icount;
  std::atomic<u32> irq;
  u32 stop;
  s32 df;
  u32 iflag;
  u32 misc;
  u32 top;
  u32 fcw;
  u32 fsw;
  u32 ftag;
  u32 fsingle;
  u32 mxcsr;
  u32 fsbase;
  double st[8];
  s64 ix[8];
  u64 mm[8];
  Vec xmm[8];
  u8* mem;
  u32 syslen;
  u32 flush;
  void* opaque;
  bool (*sysop)(void*, Cpu*, Sys, u32);
  bool (*miss)(void*, Cpu*, u32 va, u32 bytes, bool store, u64* v);
  bool (*hook)(void*, u32 eip);
  void (*idle)(void*, u32 n);
  u32 bypass;
  u32 bypassing;
  void* unwind;
  u32 seen[8];
  u64 seen_fr;
  u32 seen_fa;
  u32 seen_eip;
  u32 seen_n;
  Slot* slots;
  struct Cache* cache;
};

constexpr u32 kSlotBits = 16;
constexpr u32 kIdleAfter = 256;
constexpr u32 kIrqLine = 1;
constexpr u32 kIrqKick = 2;

Cpu* create(u8* mem, u32 fsbase);
void destroy(Cpu*);
void reset(Cpu*, u32 eip, u32 esp);
void run(Cpu*);
[[noreturn]] void abandon(Cpu*);
void invalidate(Cpu*, u32 va, u32 len);
u32 eflags(const Cpu*);
void set_eflags(Cpu*, u32);
void set_fcw(Cpu*, u32);
u64 unknown_ops(const Cpu*);
u64 blocks(const Cpu*);
u64 survey(Cpu*, u32 eip, u32 lo, u32 hi, u32* unknown_eips, u32 max, u32* count);

}
