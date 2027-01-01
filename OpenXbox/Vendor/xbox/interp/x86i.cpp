// SPDX-License-Identifier: GPL-3.0-or-later
#include "x86i.h"

#include <arm_neon.h>
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <array>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace x86i {

#include "core.inc"
#include "fpu.inc"

template <int N, class F> constexpr auto table(F f) {
  return [&]<size_t... I>(std::index_sequence<I...>) {
    return std::array<Fn, N>{f(std::integral_constant<int, (int)I>{})...};
  }(std::make_index_sequence<N>{});
}
constexpr int wv(int i) { return 1 << i; }
#define T(n, ...) table<n>([](auto I) { constexpr int i = I; (void)i; return (Fn)&__VA_ARGS__; })

constexpr auto t_alu = T(648, h_alu<i % 9, wv(i / 9 % 3), i / 27 % 4, i / 108 % 3, (i / 324) != 0>);
constexpr auto t_mov = T(36, h_mov<wv(i % 3), i / 3 % 4, i / 12>);
constexpr auto t_movx = T(32, h_movx<wv(i % 2), i / 2 % 4, (i / 8 % 2) != 0, i / 16 ? 2 : 4>);
constexpr auto t_lea = T(6, h_lea<i % 3, i / 3 ? 2 : 4>);
constexpr auto t_push = T(4, h_push_m<i>);
constexpr auto t_pop = T(4, h_pop_m<i>);
constexpr auto t_push16 = T(4, h_push_m16<i>);
constexpr auto t_pop16 = T(4, h_pop_m16<i>);
constexpr auto t_inc = T(48, h_incdec<wv(i % 3), i / 3 % 4, (i / 12 % 2) != 0, (i / 24) != 0>);
constexpr auto t_shift = T(384, h_shift<i % 8, wv(i / 8 % 3), i / 24 % 4, (i / 96 % 2) != 0, (i / 192) != 0>);
constexpr auto t_shd = T(32, h_shd<(i % 2) != 0, i / 2 % 2 ? 2 : 4, i / 4 % 4, (i / 16) != 0>);
constexpr auto t_unary = T(24, h_unary<wv(i % 3), i / 3 % 4, i / 12>);
constexpr auto t_mul = T(24, h_mul<wv(i % 3), i / 3 % 4, (i / 12) != 0>);
constexpr auto t_div = T(24, h_div<wv(i % 3), i / 3 % 4, (i / 12) != 0>);
constexpr auto t_imul = T(32, h_imul<i % 2 ? 2 : 4, i / 2 % 4, (i / 8 % 2) != 0, (i / 16) != 0>);
constexpr auto t_xchg = T(12, h_xchg<wv(i % 3), i / 3>);
constexpr auto t_xadd = T(12, h_xadd<wv(i % 3), i / 3>);
constexpr auto t_cmpx = T(12, h_cmpxchg<wv(i % 3), i / 3>);
constexpr auto t_setcc = T(64, h_setcc<i % 16, i / 16>);
constexpr auto t_cmov = T(128, h_cmov<i % 16, i / 16 % 4, i / 64 ? 2 : 4>);
constexpr auto t_bt = T(64, h_bt<i % 2 ? 2 : 4, i / 2 % 4, i / 8 % 4, (i / 32) != 0>);
constexpr auto t_bsx = T(16, h_bsx<i % 2 ? 2 : 4, i / 2 % 4, (i / 8) != 0>);
constexpr auto t_cx8 = T(3, h_cmpxchg8b<i>);
constexpr auto t_str = T(45, h_str<i % 5, wv(i / 5 % 3), i / 15>);
constexpr auto t_jcc = T(16, h_jcc<i>);
constexpr auto t_cmpj = T(384, h_cmpj<i % 16, i / 16 % 4, i / 64 % 3, (i / 192) != 0>);
constexpr auto t_loop = T(4, h_loop<i>);
constexpr auto t_callm = T(4, h_call_m<i>);
constexpr auto t_jmpm = T(4, h_jmp_m<i>);
constexpr auto t_fmem = T(96, h_fmem<i % 8, i / 8 % 4, i / 32>);
constexpr auto t_freg = T(32, h_freg<i % 8, i / 8 % 2, (i / 16) != 0>);
constexpr auto t_fld = T(18, h_fld<i % 6, i / 6>);
constexpr auto t_fst = T(36, h_fst<i % 6, (i / 6 % 2) != 0, i / 12>);
constexpr auto t_fcmov = T(8, h_fcmov<i % 4, (i / 4) != 0>);
constexpr auto t_fstsw = T(3, h_fstsw_m<i>);
constexpr auto t_fldcw = T(3, h_fldcw<i>);
constexpr auto t_fstcw = T(3, h_fstcw<i>);
constexpr auto t_fenv = T(18, h_fenv<i % 6, i / 6>);
constexpr auto t_f1 = T(32, h_f1<i + 0x20>);
constexpr int kPs[14] = {0x51, 0x52, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5C, 0x5D, 0x5E, 0x5F, 0x14};
constexpr auto t_ps = T(56, h_ps<kPs[i % 14], i / 14>);
constexpr auto t_unpckh = T(4, h_ps<0x15, i>);
constexpr auto t_ss = T(56, h_ss<kPs[i % 14], i / 14>);
constexpr auto t_cmpps = T(8, h_cmpps<(i / 4) != 0, i % 4>);
constexpr auto t_shufps = T(4, h_shufps<i>);
constexpr auto t_movps = T(32, h_movps<i % 8, i / 8>);
constexpr auto t_comiss = T(4, h_comiss<i>);
constexpr auto t_cvt = T(24, h_cvt<i % 6, i / 6>);
constexpr auto t_mxcsr = T(6, h_mxcsr<(i / 3) != 0, i % 3>);
constexpr auto t_mmx = T(640, h_mmx<0x60 + i % 160, i / 160>);
constexpr auto t_mmxi = T(160, h_mmxi<0x60 + i>);
constexpr auto t_mmov = T(36, h_mmov<i % 9, i / 9>);

constexpr size_t kFuse = 6;
struct Fused {
  Fn fn;
  u32 n;
  Fn of[kFuse];
};
#define PLAIN(...) (Fn)&__VA_ARGS__
#define FUSE1(a) PLAIN a
#define FUSE2(a, ...) PLAIN a, FUSE1(__VA_ARGS__)
#define FUSE3(a, ...) PLAIN a, FUSE2(__VA_ARGS__)
#define FUSE4(a, ...) PLAIN a, FUSE3(__VA_ARGS__)
#define FUSE5(a, ...) PLAIN a, FUSE4(__VA_ARGS__)
#define FUSE6(a, ...) PLAIN a, FUSE5(__VA_ARGS__)
#define FUSE(n, f, ...) {PLAIN f, n, {FUSE##n(__VA_ARGS__)}},
static const Fused t_fused[] = {
#include "fused.inc"
};
#undef FUSE

struct Seq {
  Fn of[kFuse];
  bool operator==(const Seq& q) const { return !memcmp(of, q.of, sizeof(of)); }
};
struct SeqHash {
  size_t operator()(const Seq& q) const {
    u64 h = 0;
    for (Fn f : q.of) h = (h ^ (u64)f) * 0x9E3779B97F4A7C15ull, h ^= h >> 29;
    return h;
  }
};
static Fn fused(const Seq& q) {
  static const std::unordered_map<Seq, Fn, SeqHash> m = [] {
    std::unordered_map<Seq, Fn, SeqHash> v;
    for (const Fused& f : t_fused) {
      Seq k{};
      memcpy(k.of, f.of, sizeof(Fn) * f.n);
      v.emplace(k, f.fn);
    }
    return v;
  }();
  const auto it = m.find(q);
  return it == m.end() ? nullptr : it->second;
}

struct Rec {
  Op op;
  Fn nf;
  u8 rd, may, kill, fuse;
};

struct Cache {
  std::unordered_map<u32, const Op*> map;
  std::vector<std::unique_ptr<Op[]>> arenas;
  size_t used = 0;
  std::vector<u8> code = std::vector<u8>(1u << 20);
  std::vector<Rec> recs;
  u64 unknown = 0;
  u64 nblocks = 0;
};
constexpr u8 kHead = 255;
constexpr size_t kArena = 1 << 18;

struct Decoder {
  Cpu* c;
  Cache& k;
  u32 pc, start;
  int seg = 0;
  bool o16 = false, rep = false, repne = false, a16 = false;
  int mod = 0, reg = 0, rm = 0, E = 0;
  u8 base = 32, index = 32, scale = 0;
  u32 disp = 0;

  u8 f8() {
    Op at{};
    at.eip = start;
    u8 v = (u8)ld<1>(c, &at, c->mem, c->fr, c->fa, pc);
    pc++;
    return v;
  }
  u32 f16() { u32 a = f8(); return a | f8() << 8; }
  u32 f32() { u32 a = f16(); return a | f16() << 16; }
  u32 fimm(int w) { return w == 1 ? f8() : w == 2 ? f16() : f32(); }
  s32 fs8() { return (s8)f8(); }

  void modrm() {
    const u8 b = f8();
    mod = b >> 6, reg = (b >> 3) & 7, rm = b & 7;
    base = index = 32, scale = 0, disp = 0;
    if (mod == 3) {
      E = EREG;
      return;
    }
    bool hb = true, hx = false;
    int bs = rm;
    if (rm == 4) {
      const u8 s = f8();
      scale = s >> 6;
      const int x = (s >> 3) & 7;
      bs = s & 7;
      if (x != 4) index = (u8)(x * 4), hx = true;
    }
    if (mod == 0 && bs == 5) hb = false, disp = f32();
    else if (mod == 1) disp = (u32)fs8();
    else if (mod == 2) disp = f32();
    if (hb) base = (u8)(bs * 4);
    if (seg) disp += c->fsbase;
    E = hx ? EBX : hb ? EB : EABS;
  }
  static u8 ro(int r, int w) { return (u8)(w == 1 ? (r < 4 ? r * 4 : (r - 4) * 4 + 1) : r * 4); }

  Rec& emit(Fn fn, u8 rd = 0, u8 may = 0, u8 kill = 0, Fn nf = nullptr) {
    Rec r{};
    r.op.fn = fn;
    r.op.eip = start;
    r.op.x = 32, r.op.b = 32;
    r.nf = nf, r.rd = rd, r.may = may, r.kill = kill;
    k.recs.push_back(r);
    return k.recs.back();
  }
  Rec& rmop(Fn fn, int wrm, u8 rd = 0, u8 may = 0, u8 kill = 0, Fn nf = nullptr) {
    Rec& r = emit(fn, rd, may, kill, nf);
    r.op.b = E == EREG ? ro(rm, wrm) : base;
    r.op.x = index, r.op.s = scale, r.op.disp = disp;
    return r;
  }
  Rec& xop(Fn fn) {
    Rec& r = rmop(fn, 4);
    if (E == EREG) r.op.b = (u8)rm;
    r.op.d = (u8)reg;
    return r;
  }
  void link(u32 to) {
    Rec& a = emit(nullptr);
    a.fuse = 9;
    Rec& b = emit(h_link);
    b.op.imm = to;
  }
  bool sys(Sys s, u32 imm = 0, bool end = true) {
    static constexpr Fn t[] = {h_sys<Sys::In>, h_sys<Sys::Out>, h_sys<Sys::Ins>, h_sys<Sys::Outs>, h_sys<Sys::Cli>,
                               h_sys<Sys::Sti>, h_sys<Sys::Hlt>, h_sys<Sys::Int>, h_sys<Sys::Int3>, h_sys<Sys::Iret>,
                               h_sys<Sys::Ud>, h_sys<Sys::Rdmsr>, h_sys<Sys::Wrmsr>, h_sys<Sys::Wbinvd>,
                               h_sys<Sys::Cpuid>, h_sys<Sys::Rdtsc>, h_sys<Sys::Other>};
    Rec& r = emit(t[(int)s], ALLF);
    r.op.imm = imm;
    r.op.x = (u8)(pc - start);
    return end;
  }
  bool bad(u32 opc) {
    k.unknown++;
    if (getenv("X86I_LOG")) fprintf(stderr, "x86i: op %x at %08x reg %d mod %d\n", opc, start, reg, mod);
    Rec& r = emit(h_bad, ALLF);
    r.op.imm = opc;
    r.op.x = (u8)(pc - start);
    return true;
  }

  Rec& alu(int op, int w, int d) {
    const int wi = w == 1 ? 0 : w == 2 ? 1 : 2;
    const int i = op + 9 * wi + 27 * E + 108 * d;
    Rec& r = rmop(t_alu[i + 324], w, op == ADC || op == SBB ? CF : 0, ALLF, ALLF, t_alu[i]);
    if (d != 2) r.op.d = ro(reg, w);
    if (op >= CMP && w == 4) r.fuse = (u8)(1 + (op == TEST));
    r.op.s |= 0;
    fuse_i = E + 4 * d;
    return r;
  }
  int fuse_i = 0;

  void jcc(int cc, u32 to) {
    if (!k.recs.empty() && k.recs.back().fuse && k.recs.back().fuse < 3) {
      Rec& p = k.recs.back();
      const int i = cc + 16 * (fuse_i & 3) + 64 * (fuse_i >> 2) + (p.fuse == 2 ? 192 : 0);
      p.op.fn = t_cmpj[i];
      p.nf = nullptr, p.fuse = 0;
    } else {
      emit(t_jcc[cc], ALLF);
    }
    link(to);
    link(pc);
  }
  bool one();
  bool two();
  bool fpu(int op);
};

bool Decoder::fpu(int op) {
  modrm();
  if (E != EREG) {
    const int k8 = (op & 7) * 8 + reg;
    if (!(op & 1)) {
      static constexpr int src[4] = {0, 1, 2, 3};
      rmop(t_fmem[reg + 8 * src[(op & 7) >> 1] + 32 * E], 4);
      return false;
    }
    auto fl = [&](int t) { rmop(t_fld[t + 6 * E], 4); };
    auto fs = [&](int t, int p) { rmop(t_fst[t + 6 * p + 12 * E], 4); };
    auto en = [&](int t) { rmop(t_fenv[t + 6 * E], 4); };
    switch (k8) {
      case 8: fl(0); break;
      case 10: fs(0, 0); break;
      case 11: fs(0, 1); break;
      case 12: en(1); break;
      case 13: rmop(t_fldcw[E], 4); break;
      case 14: en(0); break;
      case 15: rmop(t_fstcw[E], 4); break;
      case 24: fl(4); break;
      case 26: fs(4, 0); break;
      case 27: fs(4, 1); break;
      case 29: fl(2); break;
      case 31: fs(2, 1); break;
      case 40: fl(1); break;
      case 42: fs(1, 0); break;
      case 43: fs(1, 1); break;
      case 44: en(3); break;
      case 46: en(2); break;
      case 47: rmop(t_fstsw[E], 4); break;
      case 56: fl(3); break;
      case 58: fs(3, 0); break;
      case 59: fs(3, 1); break;
      case 61: fl(5); break;
      case 63: fs(5, 1); break;
      default: return bad(0xD800 | k8);
    }
    return false;
  }
  auto e = [&](Fn f, u8 rd = 0, u8 w = 0) { emit(f, rd, w, w).op.d = (u8)rm; };
  switch (op) {
    case 0xD8: e(t_freg[reg]); return false;
    case 0xD9:
      if (reg == 0) e(h_fld_r<>);
      else if (reg == 1) e(h_fxch<>);
      else if (reg == 2) e(h_nop<>);
      else if (reg == 3) e(h_fst_r<true>);
      else {
        const int x = (reg - 4) * 8 + rm;
        if (x == 2 || x == 3 || x == 6 || x == 7 || x == 15) return bad(0xD9E0 + x);
        e(t_f1[x]);
      }
      return false;
    case 0xDA:
      if (reg < 4) e(t_fcmov[reg], ALLF);
      else if (reg == 5 && rm == 1) e(h_fcompp<>);
      else return bad(0xDAC0);
      return false;
    case 0xDB:
      if (reg < 4) e(t_fcmov[reg + 4], ALLF);
      else if (reg == 4) e(rm == 3 ? h_fninit<> : rm == 2 ? h_fnclex<> : h_nop<>);
      else if (reg == 5 || reg == 6) e(h_fcomi<false>, 0, ALLF);
      else return bad(0xDBC0);
      return false;
    case 0xDC:
      e(t_freg[reg + (reg == 2 || reg == 3 ? 0 : 8)]);
      return false;
    case 0xDD:
      if (reg == 0) e(h_nop<>);
      else if (reg == 2) e(h_fst_r<false>);
      else if (reg == 3) e(h_fst_r<true>);
      else if (reg == 4) e(t_freg[2]);
      else if (reg == 5) e(t_freg[3]);
      else return bad(0xDDC0);
      return false;
    case 0xDE:
      if (reg == 3) e(h_fcompp<>);
      else if (reg == 2) e(t_freg[3]);
      else e(t_freg[reg + 8 + 16]);
      return false;
    default:
      if (reg == 4 && rm == 0) e(h_fstsw_ax<>);
      else if (reg == 5 || reg == 6) e(h_fcomi<true>, 0, ALLF);
      else return bad(0xDFC0);
      return false;
  }
}

bool Decoder::two() {
  const int op = f8();
  const int w = o16 ? 2 : 4;
  const int w1 = o16 ? 1 : 0;
  if (op >= 0x80 && op < 0x90) {
    const u32 d = o16 ? (u32)(s32)(s16)f16() : f32();
    jcc(op & 15, pc + d);
    return true;
  }
  if (op >= 0x90 && op < 0xA0) {
    modrm();
    rmop(t_setcc[(op & 15) + 16 * E], 1, ALLF);
    return false;
  }
  if (op >= 0x40 && op < 0x50) {
    modrm();
    rmop(t_cmov[(op & 15) + 16 * E + 64 * w1], w, ALLF).op.d = ro(reg, w);
    return false;
  }
  if (op >= 0xC8 && op < 0xD0) {
    emit(h_bswap<>).op.d = (u8)((op & 7) * 4);
    return false;
  }
  auto bt = [&](int kind, bool imm) {
    Rec& r = rmop(t_bt[w1 + 2 * E + 8 * kind + 32 * imm], w, 0, CF, CF);
    r.op.d = ro(reg, w);
    if (imm) k.recs.back().op.imm = f8();
  };
  auto wi = [&](int o) { return o & 1 ? (o16 ? 1 : 2) : 0; };
  switch (op) {
    case 0x05: case 0x06: case 0x00: case 0x01: case 0x20: case 0x21: case 0x22: case 0x23:
      modrm();
      return sys(Sys::Other, 0x0F00 | op);
    case 0x08: case 0x09: return sys(Sys::Wbinvd);
    case 0x0B: return sys(Sys::Ud);
    case 0x0D: case 0x18: case 0x19: case 0x1A: case 0x1B: case 0x1C: case 0x1D: case 0x1E: case 0x1F:
      modrm();
      return false;
    case 0x10: case 0x11:
      modrm();
      if (rep) xop(t_movps[(op & 1 ? 3 : 2) + 8 * E]);
      else xop(t_movps[(op & 1) + 8 * E]);
      return false;
    case 0x12: modrm(); xop(t_movps[4 + 8 * E]); return false;
    case 0x13: modrm(); xop(t_movps[5 + 8 * E]); return false;
    case 0x14: modrm(); xop(t_ps[13 + 14 * E]); return false;
    case 0x15: modrm(); xop(t_unpckh[E]); return false;
    case 0x16: modrm(); xop(t_movps[6 + 8 * E]); return false;
    case 0x17: modrm(); xop(t_movps[7 + 8 * E]); return false;
    case 0x28: case 0x29: modrm(); xop(t_movps[(op & 1) + 8 * E]); return false;
    case 0x2B: modrm(); xop(t_movps[1 + 8 * E]); return false;
    case 0x2A: {
      modrm();
      Rec& r = xop(t_cvt[(rep ? 3 : 0) + 6 * E]);
      if (rep && E == EREG) r.op.b = (u8)(rm * 4);
      return false;
    }
    case 0x2C: case 0x2D: {
      modrm();
      Rec& r = xop(t_cvt[(rep ? 4 : 1) + (op & 1) + 6 * E]);
      if (rep) r.op.d = (u8)(reg * 4);
      return false;
    }
    case 0x2E: case 0x2F: {
      modrm();
      Rec& r = xop(t_comiss[E]);
      r.may = r.kill = ALLF;
      return false;
    }
    case 0x30: return sys(Sys::Wrmsr);
    case 0x31: return sys(Sys::Rdtsc);
    case 0x32: return sys(Sys::Rdmsr);
    case 0x50: modrm(); xop(h_movmskps<>).op.d = (u8)(reg * 4); return false;
    case 0x51: case 0x52: case 0x53: case 0x54: case 0x55: case 0x56: case 0x57: case 0x58: case 0x59:
    case 0x5C: case 0x5D: case 0x5E: case 0x5F: {
      modrm();
      const int i = (op < 0x5A ? op - 0x51 : op - 0x5C + 9) + 14 * E;
      xop(rep ? t_ss[i] : t_ps[i]);
      return false;
    }
    case 0xC2: modrm(); { Rec& r = xop(t_cmpps[E + (rep ? 4 : 0)]); r.op.imm = f8() & 7; } return false;
    case 0xC6: modrm(); { Rec& r = xop(t_shufps[E]); r.op.imm = f8(); } return false;
    case 0x6E: modrm(); { Rec& r = xop(t_mmov[0 + 9 * E]); if (E == EREG) r.op.b = (u8)(rm * 4); } return false;
    case 0x7E: modrm(); { Rec& r = xop(t_mmov[1 + 9 * E]); if (E == EREG) r.op.b = (u8)(rm * 4); } return false;
    case 0x6F: modrm(); xop(t_mmov[2 + 9 * E]); return false;
    case 0x7F: case 0xE7: modrm(); xop(t_mmov[3 + 9 * E]); return false;
    case 0x70: modrm(); { Rec& r = xop(t_mmov[4 + 9 * E]); r.op.imm = f8(); } return false;
    case 0xC4: modrm(); { Rec& r = xop(t_mmov[5 + 9 * E]); if (E == EREG) r.op.b = (u8)(rm * 4); r.op.imm = f8(); } return false;
    case 0xC5: modrm(); { Rec& r = xop(t_mmov[6 + 9 * 3]); r.op.d = (u8)(reg * 4); r.op.imm = f8(); } return false;
    case 0xD7: modrm(); xop(t_mmov[7 + 9 * 3]).op.d = (u8)(reg * 4); return false;
    case 0xF7: modrm(); xop(t_mmov[8 + 9 * 3]); return false;
    case 0x71: case 0x72: case 0x73: {
      modrm();
      const u32 n = f8();
      const int base2 = reg == 2 ? 0xD0 : reg == 4 ? 0xE0 : 0xF0;
      Rec& r = emit(t_mmxi[base2 + (op - 0x70) - 0x60]);
      r.op.b = (u8)rm, r.op.imm = n;
      return false;
    }
    case 0x77: return false;
    case 0xA2: return sys(Sys::Cpuid);
    case 0xA0: case 0xA8: emit(h_push_i<>).op.imm = 0x3B; return false;
    case 0xA1: case 0xA9: emit(h_pop_r<>).op.d = 32 + 4; return false;
    case 0xA3: modrm(); bt(0, false); return false;
    case 0xAB: modrm(); bt(1, false); return false;
    case 0xB3: modrm(); bt(2, false); return false;
    case 0xBB: modrm(); bt(3, false); return false;
    case 0xBA: modrm(); if (reg < 4) return bad(0x0FBA); bt(reg - 4, true); return false;
    case 0xA4: case 0xA5: case 0xAC: case 0xAD: {
      modrm();
      Rec& r = rmop(t_shd[(op >= 0xAC) + 2 * w1 + 4 * E + 16 * (op & 1)], w, 0, ALLF, 0);
      r.op.d = ro(reg, w);
      if (!(op & 1)) r.op.imm = f8();
      return false;
    }
    case 0xAE:
      modrm();
      if (E == EREG) return false;
      if (reg < 2) rmop(t_fenv[(reg ? 5 : 4) + 6 * E], 4);
      else if (reg < 4) rmop(t_mxcsr[E + (reg == 3 ? 3 : 0)], 4);
      else return bad(0x0FAE);
      return false;
    case 0xAF: {
      modrm();
      const int i = w1 + 2 * E;
      rmop(t_imul[i + 16], w, 0, ALLF, ALLF, t_imul[i]).op.d = ro(reg, w);
      return false;
    }
    case 0xB0: case 0xB1: {
      modrm();
      const int ww = wv(wi(op));
      rmop(t_cmpx[wi(op) + 3 * E], ww, 0, ALLF, ALLF).op.d = ro(reg, ww);
      return false;
    }
    case 0xC0: case 0xC1: {
      modrm();
      const int ww = wv(wi(op));
      rmop(t_xadd[wi(op) + 3 * E], ww, 0, ALLF, ALLF).op.d = ro(reg, ww);
      return false;
    }
    case 0xC7: modrm(); if (E == EREG) return bad(0x0FC7); rmop(t_cx8[E], 4, ALLF, ZSP, 0); return false;
    case 0xB6: case 0xB7: case 0xBE: case 0xBF: {
      modrm();
      const int s = op & 1;
      rmop(t_movx[s + 2 * E + (op >= 0xBE ? 8 : 0) + 16 * w1], s ? 2 : 1).op.d = ro(reg, 4);
      return false;
    }
    case 0xBC: case 0xBD:
      modrm();
      rmop(t_bsx[w1 + 2 * E + (op & 1 ? 8 : 0)], w, 0, ALLF, ALLF).op.d = ro(reg, w);
      return false;
  }
  if ((op >= 0x60 && op <= 0x6B) || (op >= 0x74 && op <= 0x76) || (op >= 0xD1 && op != 0xD4 && op != 0xD6 && op != 0xF0 && op != 0xF4 && op != 0xFB && op != 0xFF && op != 0xE6 && op != 0xD0)) {
    modrm();
    xop(t_mmx[op - 0x60 + 160 * E]);
    return false;
  }
  return bad(0x0F00 | op);
}

bool Decoder::one() {
  start = pc;
  seg = 0;
  o16 = rep = repne = a16 = false;
  int op;
  for (;;) {
    op = f8();
    if (op == 0x66) o16 = true;
    else if (op == 0x67) a16 = true;
    else if (op == 0xF3) rep = true;
    else if (op == 0xF2) repne = true;
    else if (op == 0x64) seg = 1;
    else if (op == 0xF0 || op == 0x2E || op == 0x3E || op == 0x26 || op == 0x36 || op == 0x65) continue;
    else break;
  }
  if (a16) return bad(0x6700 | op);
  const int w = op & 1 ? (o16 ? 2 : 4) : 1;
  const int wi = op & 1 ? (o16 ? 1 : 2) : 0;
  const int v = o16 ? 2 : 4;
  const int vi = o16 ? 1 : 2;
  if (op == 0x0F) return two();
  if (op < 0x40 && (op & 7) < 6) {
    const int a = op >> 3;
    if ((op & 7) < 4) {
      modrm();
      alu(a, w, op & 2 ? 1 : 0);
    } else {
      E = EREG, rm = 0;
      const u32 i = fimm(w);
      alu(a, w, 2).op.imm = i;
    }
    return false;
  }
  if (op >= 0x40 && op < 0x50) {
    E = EREG, rm = op & 7;
    const int i = vi + 9 + (op & 8 ? 12 : 0);
    rmop(t_inc[i + 24], v, 0, OF | AF | ZSP, OF | AF | ZSP, t_inc[i]);
    return false;
  }
  if (op >= 0x50 && op < 0x58) {
    Rec& r = emit(o16 ? h_push16<> : h_push_r<>);
    r.op.d = (u8)((op & 7) * 4), r.op.x = 0;
    return false;
  }
  if (op >= 0x58 && op < 0x60) {
    emit(o16 ? h_pop16<> : h_pop_r<>).op.d = (u8)((op & 7) * 4);
    return false;
  }
  if (op >= 0x70 && op < 0x80) {
    const s32 d = fs8();
    jcc(op & 15, pc + (u32)d);
    return true;
  }
  if (op >= 0xD8 && op < 0xE0) return fpu(op);
  if (op >= 0xB0 && op < 0xC0) {
    const int ww = op < 0xB8 ? 1 : v;
    E = EREG, rm = op & 7;
    const u32 i = fimm(ww);
    rmop(t_mov[(op < 0xB8 ? 0 : vi) + 9 + 24], ww).op.imm = i;
    return false;
  }
  if (op > 0x90 && op < 0x98) {
    E = EREG, rm = op & 7;
    rmop(t_xchg[vi + 9], v).op.d = 0;
    return false;
  }
  auto str = [&](int kind) {
    const int r = kind < 3 ? (rep || repne ? 1 : 0) : rep ? 1 : repne ? 2 : 0;
    if (seg) return bad(op);
    emit(t_str[kind + 5 * wi + 15 * r], 0, kind >= 3 ? ALLF : 0, kind >= 3 && !r ? ALLF : 0);
    return false;
  };
  auto shift = [&](int cl, u32 n) {
    const int i = reg + 8 * wi + 24 * E + 96 * cl;
    const bool rot = reg < 4;
    if (!cl && !(n & 31)) {
      return;
    }
    const u8 rd = reg == 2 || reg == 3 ? CF : 0;
    const u8 may = rot ? CF | OF : ALLF;
    rmop(t_shift[i + 192], w, rd, may, cl ? 0 : may, t_shift[i]).op.imm = n;
  };
  switch (op) {
    case 0x06: case 0x0E: case 0x16: case 0x1E: emit(h_push_i<>).op.imm = 0x10; return false;
    case 0x07: case 0x17: case 0x1F: emit(h_pop_r<>).op.d = 36; return false;
    case 0x60: emit(o16 ? h_pusha16<> : h_pusha<>); return false;
    case 0x61: emit(o16 ? h_popa16<> : h_popa<>); return false;
    case 0x68: case 0x6A: {
      const u32 i = op == 0x6A ? (u32)fs8() : fimm(v);
      Rec& r = emit(o16 ? h_push16<> : h_push_i<>);
      r.op.imm = i, r.op.x = 1;
      return false;
    }
    case 0x69: case 0x6B: {
      modrm();
      const u32 imm = op == 0x6B ? (u32)fs8() : fimm(v);
      const int i = (o16 ? 1 : 0) + 2 * E + 8;
      Rec& r = rmop(t_imul[i + 16], v, 0, ALLF, ALLF, t_imul[i]);
      r.op.d = ro(reg, v), r.op.imm = imm;
      return false;
    }
    case 0x6C: case 0x6D: return sys(Sys::Ins, op);
    case 0x6E: case 0x6F: return sys(Sys::Outs, op);
    case 0x80: case 0x81: case 0x82: case 0x83: {
      modrm();
      const u32 i = op == 0x81 ? fimm(v) : op == 0x83 ? (o16 ? (u32)fs8() & 0xFFFF : (u32)fs8()) : f8();
      alu(reg, w, 2).op.imm = i;
      return false;
    }
    case 0x84: case 0x85: modrm(); alu(TEST, w, 0); return false;
    case 0x86: case 0x87: modrm(); rmop(t_xchg[wi + 3 * E], w).op.d = ro(reg, w); return false;
    case 0x88: case 0x89: modrm(); rmop(t_mov[wi + 3 * E], w).op.d = ro(reg, w); return false;
    case 0x8A: case 0x8B: modrm(); rmop(t_mov[wi + 3 * E + 12], w).op.d = ro(reg, w); return false;
    case 0x8C: modrm(); { Rec& r = rmop(t_mov[(E == EREG ? 2 : 1) + 3 * E + 24], 4); r.op.imm = reg == 1 ? 8 : reg == 4 ? 0x20 : 0x10; } return false;
    case 0x8E: modrm(); return reg == 4 || reg == 1 ? bad(op) : false;
    case 0x8D: modrm(); if (E == EREG) return bad(op); if (seg) disp -= c->fsbase; rmop(t_lea[E + (o16 ? 3 : 0)], 4).op.d = ro(reg, v); return false;
    case 0x8F: modrm(); rmop(o16 ? t_pop16[E] : t_pop[E], o16 ? 2 : 4); return false;
    case 0x90: return false;
    case 0x98: emit(o16 ? h_cbw<> : h_cwde<>); return false;
    case 0x99: emit(o16 ? h_cwd<> : h_cdq<>); return false;
    case 0x9B: return false;
    case 0x9C: emit(o16 ? h_pushf16<> : h_pushf<>, ALLF); return false;
    case 0x9D: emit(o16 ? h_popf16<> : h_popf<>, 0, ALLF, ALLF); return false;
    case 0x9E: emit(h_sahf<>, OF, CF | AF | ZSP, CF | AF | ZSP); return false;
    case 0x9F: emit(h_lahf<>, ALLF); return false;
    case 0xA0: case 0xA1: case 0xA2: case 0xA3:
      E = EABS, base = index = 32, scale = 0, disp = f32() + (seg ? c->fsbase : 0);
      rmop(t_mov[wi + (op & 2 ? 0 : 12)], w).op.d = 0;
      return false;
    case 0xA4: case 0xA5: return str(0);
    case 0xA6: case 0xA7: return str(3);
    case 0xA8: case 0xA9: { E = EREG, rm = 0; const u32 i = fimm(w); alu(TEST, w, 2).op.imm = i; return false; }
    case 0xAA: case 0xAB: return str(1);
    case 0xAC: case 0xAD: return str(2);
    case 0xAE: case 0xAF: return str(4);
    case 0xC0: case 0xC1: modrm(); shift(0, f8()); return false;
    case 0xD0: case 0xD1: modrm(); shift(0, 1); return false;
    case 0xD2: case 0xD3: modrm(); shift(1, 0); return false;
    case 0xC2: { const u32 n = f16(); emit(h_ret, ALLF).op.imm = n; return true; }
    case 0xC3: emit(h_ret, ALLF); return true;
    case 0xC6: case 0xC7: { modrm(); const u32 i = fimm(w); rmop(t_mov[wi + 3 * E + 24], w).op.imm = i; return false; }
    case 0xC8: { const u32 n = f16(); f8(); emit(h_enter<>).op.imm = n; return false; }
    case 0xC9: emit(h_leave<>); return false;
    case 0xCC: return sys(Sys::Int3);
    case 0xCD: return sys(Sys::Int, f8());
    case 0xCF: return sys(Sys::Iret);
    case 0xD6: emit(h_salc<>, CF); return false;
    case 0xD7: emit(h_xlat<>).op.disp = seg ? c->fsbase : 0; return false;
    case 0xE0: case 0xE1: case 0xE2: case 0xE3: {
      const s32 d = fs8();
      emit(t_loop[op & 3], ALLF);
      link(pc + (u32)d);
      link(pc);
      return true;
    }
    case 0xE4: case 0xE5: case 0xEC: case 0xED: return sys(Sys::In, op < 0xE8 ? op | f8() << 8 : op);
    case 0xE6: case 0xE7: case 0xEE: case 0xEF: return sys(Sys::Out, op < 0xE8 ? op | f8() << 8 : op);
    case 0xE8: {
      const u32 d = f32();
      emit(h_call, ALLF).op.imm = pc;
      link(pc + d);
      return true;
    }
    case 0xE9: case 0xEB: {
      const u32 d = op == 0xEB ? (u32)fs8() : f32();
      emit(h_jmp, ALLF);
      link(pc + d);
      return true;
    }
    case 0xF4: return sys(Sys::Hlt);
    case 0xF5: emit(h_cmc<>, CF, CF, CF); return false;
    case 0xF6: case 0xF7: {
      modrm();
      if (reg < 2) {
        const u32 i = fimm(w);
        alu(TEST, w, 2).op.imm = i;
      } else if (reg == 2) rmop(t_unary[wi + 3 * E], w);
      else if (reg == 3) rmop(t_unary[wi + 3 * E + 12], w, 0, ALLF, ALLF);
      else if (reg < 6) rmop(t_mul[wi + 3 * E + (reg == 5 ? 12 : 0)], w, 0, ALLF, ALLF);
      else rmop(t_div[wi + 3 * E + (reg == 7 ? 12 : 0)], w, ALLF);
      return false;
    }
    case 0xF8: emit(h_clc<>, 0, CF, CF); return false;
    case 0xF9: emit(h_stc<>, 0, CF, CF); return false;
    case 0xFA: return sys(Sys::Cli);
    case 0xFB: return sys(Sys::Sti);
    case 0xFC: emit(h_cld<>); return false;
    case 0xFD: emit(h_std<>); return false;
    case 0xFE: case 0xFF: {
      modrm();
      if (reg < 2) {
        const int i = wi + 3 * E + 12 * reg;
        rmop(t_inc[i + 24], w, 0, OF | AF | ZSP, OF | AF | ZSP, t_inc[i]);
        return false;
      }
      if (reg == 6 && op == 0xFF && o16) return rmop(t_push16[E], 2), false;
      if (op == 0xFE || o16) return bad(op);
      if (reg == 2) return rmop(t_callm[E], 4, ALLF).op.imm = pc, true;
      if (reg == 4) return rmop(t_jmpm[E], 4, ALLF), true;
      if (reg == 6) return rmop(t_push[E], 4), false;
      return bad(op);
    }
  }
  return bad(op);
}

static bool steady(Fn f) {
  static const std::unordered_set<Fn> s = [] {
    std::unordered_set<Fn> v{h_cwde<>, h_cbw<>, h_cdq<>, h_cwd<>, h_nop<>, h_bswap<>, h_clc<>, h_stc<>, h_cmc<>};
    for (int i = 0; i < 648; i++) if (i % 9 >= 7 || i / 108 % 3 == 1 || i / 27 % 4 == EREG) v.insert(t_alu[i]);
    for (int i = 0; i < 36; i++) if (i / 12 == 1 || i / 3 % 4 == EREG) v.insert(t_mov[i]);
    for (int i = 0; i < 48; i++) if (i / 3 % 4 == EREG) v.insert(t_inc[i]);
    for (int i = 0; i < 384; i++) if (i / 24 % 4 == EREG) v.insert(t_shift[i]);
    for (int i = 0; i < 24; i++) if (i / 3 % 4 == EREG) v.insert(t_unary[i]);
    for (int i = 0; i < 64; i++) if (i / 16 == EREG) v.insert(t_setcc[i]);
    for (int i = 0; i < 64; i++) if (i / 8 % 4 == 0) v.insert(t_bt[i]);
    v.insert(t_movx.begin(), t_movx.end());
    v.insert(t_lea.begin(), t_lea.end());
    v.insert(t_imul.begin(), t_imul.end());
    v.insert(t_cmov.begin(), t_cmov.end());
    v.insert(t_bsx.begin(), t_bsx.end());
    v.insert(t_jcc.begin(), t_jcc.end());
    v.insert(t_cmpj.begin(), t_cmpj.end());
    return v;
  }();
  return s.count(f) != 0;
}
static bool counts(const std::vector<Rec>& r, size_t i) {
  if (i < 3 || i + 1 >= r.size()) return false;
  const Op &a = r[i - 2].op, &b = r[i - 1].op, &w = r[i].op, &n = r[i + 1].op;
  const Fn load = t_mov[2 + 3 * EABS + 12];
  if (w.fn != t_mov[2 + 3 * EABS] || a.fn != load || a.disp != w.disp || a.d != w.d) return false;
  if ((b.fn != t_inc[2 + 3 * EREG] && b.fn != t_inc[2 + 3 * EREG + 12]) || b.b != w.d) return false;
  if (n.fn != load || n.d != w.d) return false;
  for (size_t j = 1; j < r.size(); j++) {
    if (j == i || j == i - 2) continue;
    const Fn f = r[j].op.fn;
    if (f == load ? r[j].op.disp - w.disp + 3 < 7 : j != i - 1 && j + 5 < r.size()) return false;
  }
  return true;
}
static bool waits(const std::vector<Rec>& r) {
  for (size_t i = 1; i < r.size(); i++) {
    const Fn f = r[i].op.fn;
    if (r[i].fuse == 9 || f == h_link) continue;
    if (!steady(f) && !counts(r, i)) return false;
  }
  return true;
}

static void fuse(Op* o, const std::vector<Rec>& r) {
  const size_t len = r.size();
  u8 cost[80] = {};
  for (size_t i = len; i-- > 0;) {
    cost[i] = (u8)(cost[i + 1] + 1);
    Seq q{};
    q.of[0] = r[i].op.fn;
    if (!q.of[0]) continue;
    for (size_t k = 1; k < kFuse && i + k < len && r[i + k].op.fn; k++) {
      q.of[k] = r[i + k].op.fn;
      if (const Fn f = fused(q); f && cost[i + k + 1] + 1 < cost[i]) {
        cost[i] = (u8)(cost[i + k + 1] + 1);
        o[i].fn = f;
      }
    }
  }
}

static const Op* translate(Cpu* c, u32 eip) {
  Cache& k = *c->cache;
  Slot& slot = c->slots[(eip ^ (eip >> kSlotBits)) & ((1u << kSlotBits) - 1)];
  const bool raw = c->bypassing && c->bypass == eip;
  if (auto it = k.map.find(eip); !raw && it != k.map.end()) {
    slot = {eip, 0, it->second};
    return it->second;
  }
  k.recs.clear();
  Decoder d{c, k, eip, eip};
  Rec& head = d.emit(h_block<>);
  head.op.eip = eip, head.op.x = kHead;
  u32 n = 0;
  bool end = false;
  if (!raw && c->hook && c->hook(c->opaque, eip)) {
    d.emit(h_hook);
    end = true;
  }
  while (!end && n < 64) {
    end = d.one(), n++;
    if (!end && c->hook && c->hook(c->opaque, d.pc)) break;
#if X86I_PAGES
    if (!end && ((d.pc + 14) ^ eip) >> 12 && !((u8**)c->mem)[(d.pc + 14) >> 12]) break;
#endif
  }
  if (!end) {
    d.start = d.pc;
    d.emit(h_jmp, ALLF);
    d.link(d.pc);
  }
  k.recs[0].op.imm = n;
  u8 live = ALLF;
  for (size_t i = k.recs.size(); i-- > 1;) {
    Rec& r = k.recs[i];
    if (r.nf && !(r.may & live)) r.op.fn = r.nf;
    live = (u8)((live & ~r.kill) | r.rd);
  }
  const size_t len = k.recs.size();
  if (!raw && len > 5 && k.recs[len - 3].op.fn == h_link && k.recs[len - 3].op.imm == eip && waits(k.recs)) {
    Op& t = k.recs[len - 3].op;
    t.fn = h_idle, t.imm = (u32)(len - 3), t.eip = eip;
  }
  if (k.arenas.empty() || k.used + len > kArena) {
    k.arenas.emplace_back(new Op[kArena]);
    k.used = 0;
  }
  Op* out = k.arenas.back().get() + k.used;
  k.used += len;
  for (size_t i = 0; i < len; i++) out[i] = k.recs[i].op;
  fuse(out, k.recs);
  for (size_t i = 0; i < len; i++)
    if (k.recs[i].fuse == 9) out[i].fn = (Fn)&out[i + 1];
  k.code[eip >> 12] = 1;
  if (d.pc != eip) k.code[(d.pc - 1) >> 12] = 1;
  k.nblocks++;
  if (raw) return out;
  k.map.emplace(eip, out);
  slot = {eip, 0, out};
  return out;
}

static void flush(Cpu* c) {
  Cache& k = *c->cache;
  k.map.clear();
  k.arenas.clear();
  k.used = 0;
  std::fill(k.code.begin(), k.code.end(), 0);
  memset(c->slots, 0, sizeof(Slot) << kSlotBits);
}

void run(Cpu* c) {
  c->stop = 0;
  jmp_buf back;
  c->unwind = &back;
  _setjmp(back);
  while (!c->stop) {
    if (__atomic_exchange_n(&c->flush, 0, __ATOMIC_ACQ_REL)) flush(c);
    if (const u32 q = c->irq.load(std::memory_order_acquire); q && !c->bypassing) {
      if (q & kIrqKick) c->irq.fetch_and(~kIrqKick, std::memory_order_acq_rel);
      if (q & kIrqLine && !c->sysop(c->opaque, c, Sys::Interrupt, 0)) break;
      if (__atomic_load_n(&c->flush, __ATOMIC_ACQUIRE)) continue;
    }
    if (c->bypassing && c->bypass != c->eip) c->bypassing = 0;
    const Op* e = translate(c, c->eip);
    c->bypassing = 0;
    if (e->x == kHead) {
      c->icount += e->imm;
      e++;
    }
    e->fn(c, e, c->mem, c->fr, c->fa);
  }
}

void abandon(Cpu* c) { _longjmp(*(jmp_buf*)c->unwind, 1); }

void invalidate(Cpu* c, u32 va, u32 len) {
  if (!len) return;
  const u32 b = (va + len - 1) >> 12;
  for (u32 p = va >> 12;; p++) {
    if (c->cache->code[p]) {
      __atomic_store_n(&c->flush, 1u, __ATOMIC_RELEASE);
      c->irq.fetch_or(kIrqKick, std::memory_order_acq_rel);
      return;
    }
    if (p == b) break;
  }
}

void set_fcw(Cpu* c, u32 v) {
  c->fcw = v & 0xFFFF;
  c->fsingle = ((v >> 8) & 3) == 0;
}
u32 eflags(const Cpu* c) { return pack(c->fr, c->fa) | c->iflag << 9 | (c->df < 0 ? 0x400 : 0) | c->misc; }
void set_eflags(Cpu* c, u32 f) {
  unpack(f, c->fr, c->fa);
  c->df = f & 0x400 ? -1 : 1;
  c->iflag = (f >> 9) & 1;
  c->misc = f & 0x247000;
}
void reset(Cpu* c, u32 eip, u32 esp) {
  memset(c->b, 0, sizeof(c->b));
  c->eip = eip;
  c->r[4] = esp;
  set_eflags(c, 0x202);
  finit(c);
  c->mxcsr = 0x1F80;
  memset(c->st, 0, sizeof(c->st));
  memset(c->ix, 0, sizeof(c->ix));
  memset(c->mm, 0, sizeof(c->mm));
  memset(c->xmm, 0, sizeof(c->xmm));
}
Cpu* create(u8* mem, u32 fsbase) {
  Cpu* c = (Cpu*)aligned_alloc(64, (sizeof(Cpu) + 63) & ~63ull);
  memset((void*)c, 0, sizeof(Cpu));
  c->mem = mem;
  c->fsbase = fsbase;
  c->slots = (Slot*)calloc(1u << kSlotBits, sizeof(Slot));
  c->cache = new Cache;
  reset(c, 0, 0);
  return c;
}
void destroy(Cpu* c) {
  delete c->cache;
  free(c->slots);
  free(c);
}
u64 unknown_ops(const Cpu* c) { return c->cache->unknown; }
u64 blocks(const Cpu* c) { return c->cache->nblocks; }

u64 survey(Cpu* c, u32 eip, u32 lo, u32 hi, u32* out, u32 max, u32* count) {
  Cache& k = *c->cache;
  std::vector<u32> todo{eip};
  u64 n = 0;
  while (!todo.empty()) {
    const u32 a = todo.back();
    todo.pop_back();
    if (a < lo || a >= hi || k.map.count(a)) continue;
    const u64 before = k.unknown;
    n += translate(c, a)->imm;
    if (k.unknown != before && *count < max) out[(*count)++] = k.recs[k.recs.size() - 1].op.eip;
    for (auto& r : k.recs) {
      if (r.op.fn == h_link) todo.push_back(r.op.imm);
      if (r.op.fn == h_call) todo.push_back(r.op.imm);
      for (auto f : t_callm) if (r.op.fn == f) todo.push_back(r.op.imm);
    }
  }
  return n;
}

}
