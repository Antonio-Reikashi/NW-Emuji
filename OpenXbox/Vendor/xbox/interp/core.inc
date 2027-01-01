// SPDX-License-Identifier: GPL-3.0-or-later
#define ARGS Cpu *__restrict c, const Op *o, u8 *m, u64 fr, u32 fa
#define TAIL(n) [[clang::musttail]] return (n)->fn(c, n, m, fr, fa)
#define NEXT                                              \
  do {                                                    \
    if constexpr (Nx) {                                   \
      [[clang::musttail]] return Nx(c, o + 1, m, fr, fa); \
    } else {                                              \
      TAIL(o + 1);                                        \
    }                                                     \
  } while (0)
#define SYNC() (c->fr = fr, c->fa = fa, c->eip = o->eip)
#define INL static inline __attribute__((always_inline))
#define COLD __attribute__((noinline, cold))

enum { ADD, OR, ADC, SBB, AND, SUB, XOR, CMP, TEST };
enum { CF = 1, OF = 2, AF = 4, ZSP = 8, ALLF = 15 };
enum { EABS, EB, EBX, EREG };

template <int W> struct Ty;
template <> struct Ty<1> { using U = u8; using S = s8; };
template <> struct Ty<2> { using U = u16; using S = s16; };
template <> struct Ty<4> { using U = u32; using S = s32; };
template <> struct Ty<8> { using U = u64; using S = s64; };

template <int W> INL u32 rg(const Cpu* c, u32 off) {
  typename Ty<W>::U v;
  memcpy(&v, c->b + off, W);
  return v;
}
template <int W> INL void wg(Cpu* c, u32 off, u32 v) {
  auto t = (typename Ty<W>::U)v;
  memcpy(c->b + off, &t, W);
}

#define MA Cpu *c, const Op *o, u8 *m, u64 fr, u32 fa
#define MV c, o, m, fr, fa
#if X86I_PAGES
constexpr u32 kWrite = 1u << 20;
COLD static u64 slow_read(MA, u32 a, u32 n) {
  u64 v = 0;
  if ((a & 0xFFF) + n <= 0x1000) {
    for (;;) {
      if (const u8* p = ((u8**)m)[a >> 12]) {
        memcpy(&v, p + (a & 0xFFF), n);
        return v;
      }
      SYNC();
      if (c->miss(c->opaque, c, a, n, false, &v)) return v;
    }
  }
  for (u32 i = 0; i < n; i++) v |= slow_read(MV, a + i, 1) << (8 * i);
  return v;
}
COLD static void slow_write(MA, u32 a, u32 n, u64 v) {
  if ((a & 0xFFF) + n <= 0x1000) {
    for (;;) {
      if (u8* p = ((u8**)m)[kWrite + (a >> 12)]) {
        memcpy(p + (a & 0xFFF), &v, n);
        return;
      }
      SYNC();
      if (c->miss(c->opaque, c, a, n, true, &v)) return;
    }
  }
  slow_read(MV, a + n - 1, 1);
  for (u32 i = 0; i < n; i++) slow_write(MV, a + i, 1, (u8)(v >> (8 * i)));
}
template <class T> INL T ldt(MA, u32 a) {
  const u8* p = ((u8**)m)[a >> 12];
  T v;
  if (__builtin_expect(!p || (sizeof(T) > 1 && (a & 0xFFF) > 0x1000 - sizeof(T)), 0)) {
    const u64 q = slow_read(MV, a, sizeof(T));
    memcpy(&v, &q, sizeof(T));
    return v;
  }
  memcpy(&v, p + (a & 0xFFF), sizeof(T));
  return v;
}
template <class T> INL void stt(MA, u32 a, T v) {
  u8* p = ((u8**)m)[kWrite + (a >> 12)];
  if (__builtin_expect(!p || (sizeof(T) > 1 && (a & 0xFFF) > 0x1000 - sizeof(T)), 0)) {
    u64 q = 0;
    memcpy(&q, &v, sizeof(T));
    slow_write(MV, a, sizeof(T), q);
    return;
  }
  memcpy(p + (a & 0xFFF), &v, sizeof(T));
}
#else
template <class T> INL T ldt(MA, u32 a) {
  T v;
  memcpy(&v, m + a, sizeof(T));
  return v;
}
template <class T> INL void stt(MA, u32 a, T v) { memcpy(m + a, &v, sizeof(T)); }
#endif

template <int W> INL u32 ld(MA, u32 a) { return ldt<typename Ty<W>::U>(MV, a); }
template <int W> INL void st(MA, u32 a, u32 v) { stt<typename Ty<W>::U>(MV, a, (typename Ty<W>::U)v); }
INL Vec ldv(MA, u32 a) {
  Vec v;
  v.q[0] = ldt<u64>(MV, a);
  v.q[1] = ldt<u64>(MV, a + 8);
  return v;
}
INL void stv(MA, u32 a, const Vec& v) {
  stt<u64>(MV, a, v.q[0]);
  stt<u64>(MV, a + 8, v.q[1]);
}

template <int E> INL u32 ea(const Cpu* c, const Op* o) {
  if constexpr (E == EABS) return o->disp;
  if constexpr (E == EB) return rg<4>(c, o->b) + o->disp;
  if constexpr (E == EBX) return rg<4>(c, o->b) + (rg<4>(c, o->x) << o->s) + o->disp;
  return 0;
}
template <int W, int E> INL u32 rdm(MA, u32 a) {
  if constexpr (E == EREG) return rg<W>(c, o->b);
  else return ld<W>(MV, a);
}
template <int W, int E> INL void wrm(MA, u32 a, u32 v) {
  if constexpr (E == EREG) wg<W>(c, o->b, v);
  else st<W>(MV, a, v);
}

template <int W> INL u64 sx(u32 r) { return (u64)(s64)(typename Ty<W>::S)r; }
template <int W> INL u32 aux(u32 k) {
  if constexpr (W == 4) return k;
  else return (k << (32 - 8 * W)) | (k & 8);
}
INL u32 cf_of(u32 cf, u32 of) { return (cf << 31) | ((cf ^ of) << 30); }
INL u32 getcf(u32 fa) { return fa >> 31; }
INL u32 getof(u32 fa) { return ((fa >> 31) ^ (fa >> 30)) & 1; }
INL u32 getzf(u64 fr) { return (u32)fr == 0; }
INL u32 getsf(u64 fr) { return (u32)(fr >> 63); }
INL u32 getpf(u64 fr) { return !(__builtin_popcount((u32)(fr ^ (fr >> 32)) & 0xFF) & 1); }

INL u32 pack(u64 fr, u32 fa) {
  return getcf(fa) | 2 | getpf(fr) << 2 | ((fa >> 3) & 1) << 4 | getzf(fr) << 6 | getsf(fr) << 7 | getof(fa) << 11;
}
INL void unpack(u32 f, u64& fr, u32& fa) {
  const u32 zf = (f >> 6) & 1, pf = (f >> 2) & 1, cf = f & 1, of = (f >> 11) & 1;
  fr = (u64)(zf ^ 1) | (u64)(zf ^ pf) << 32 | (u64)((f >> 7) & 1) << 63;
  fa = cf_of(cf, of) | ((f >> 4) & 1) << 3;
}

template <int CC> INL bool cond(u64 fr, u32 fa) {
  bool v = false;
  if constexpr ((CC >> 1) == 0) v = getof(fa);
  if constexpr ((CC >> 1) == 1) v = getcf(fa);
  if constexpr ((CC >> 1) == 2) v = getzf(fr);
  if constexpr ((CC >> 1) == 3) v = getcf(fa) | getzf(fr);
  if constexpr ((CC >> 1) == 4) v = getsf(fr);
  if constexpr ((CC >> 1) == 5) v = getpf(fr);
  if constexpr ((CC >> 1) == 6) v = getsf(fr) ^ getof(fa);
  if constexpr ((CC >> 1) == 7) v = getzf(fr) | (getsf(fr) ^ getof(fa));
  return v ^ (CC & 1);
}

template <int OP, int W, bool F> INL u32 alu(u32 a, u32 b, u64& fr, u32& fa) {
  u32 r = 0;
  if constexpr (OP == ADD) r = a + b;
  if constexpr (OP == ADC) r = a + b + getcf(fa);
  if constexpr (OP == SBB) r = a - b - getcf(fa);
  if constexpr (OP == SUB || OP == CMP) r = a - b;
  if constexpr (OP == OR) r = a | b;
  if constexpr (OP == AND || OP == TEST) r = a & b;
  if constexpr (OP == XOR) r = a ^ b;
  if constexpr (F) {
    fr = sx<W>(r);
    if constexpr (OP == ADD || OP == ADC) fa = aux<W>((a & b) | ((a | b) & ~r));
    else if constexpr (OP == SBB || OP == SUB || OP == CMP) fa = aux<W>((~a & b) | ((~a | b) & r));
    else fa = 0;
  }
  return r;
}

template <int OP, int W, int E, int D, bool F, Fn Nx = nullptr> static X86I_CALL void h_alu(ARGS) {
  const u32 a = ea<E>(c, o);
  const u32 x = rdm<W, E>(MV, a);
  if constexpr (D == 1) {
    const u32 r = alu<OP, W, F>(rg<W>(c, o->d), x, fr, fa);
    if constexpr (OP < CMP) wg<W>(c, o->d, r);
  } else {
    const u32 r = alu<OP, W, F>(x, D == 0 ? rg<W>(c, o->d) : o->imm, fr, fa);
    if constexpr (OP < CMP) wrm<W, E>(MV, a, r);
  }
  NEXT;
}

template <int W, int E, int D, Fn Nx = nullptr> static X86I_CALL void h_mov(ARGS) {
  const u32 a = ea<E>(c, o);
  if constexpr (D == 0) wrm<W, E>(MV, a, rg<W>(c, o->d));
  if constexpr (D == 1) wg<W>(c, o->d, rdm<W, E>(MV, a));
  if constexpr (D == 2) wrm<W, E>(MV, a, o->imm);
  NEXT;
}

template <int W, int E, bool S, int DW, Fn Nx = nullptr> static X86I_CALL void h_movx(ARGS) {
  const u32 v = rdm<W, E>(MV, ea<E>(c, o));
  wg<DW>(c, o->d, S ? (u32)sx<W>(v) : v);
  NEXT;
}

template <int E, int W, Fn Nx = nullptr> static X86I_CALL void h_lea(ARGS) {
  wg<W>(c, o->d, ea<E>(c, o));
  NEXT;
}

template <Fn Nx = nullptr> static X86I_CALL void h_push_r(ARGS) {
  const u32 v = rg<4>(c, o->d), sp = c->r[4] - 4;
  st<4>(MV, sp, v);
  c->r[4] = sp;
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_push_i(ARGS) {
  const u32 sp = c->r[4] - 4;
  st<4>(MV, sp, o->imm);
  c->r[4] = sp;
  NEXT;
}
template <int E, Fn Nx = nullptr> static X86I_CALL void h_push_m(ARGS) {
  const u32 v = rdm<4, E>(MV, ea<E>(c, o)), sp = c->r[4] - 4;
  st<4>(MV, sp, v);
  c->r[4] = sp;
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_push16(ARGS) {
  const u32 v = o->x ? o->imm : rg<2>(c, o->d), sp = c->r[4] - 2;
  st<2>(MV, sp, v);
  c->r[4] = sp;
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_pop16(ARGS) {
  const u32 v = ld<2>(MV, c->r[4]);
  c->r[4] += 2;
  wg<2>(c, o->d, v);
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_pop_r(ARGS) {
  const u32 v = ld<4>(MV, c->r[4]);
  c->r[4] += 4;
  wg<4>(c, o->d, v);
  NEXT;
}
template <int E, Fn Nx = nullptr> static X86I_CALL void h_pop_m(ARGS) {
  const u32 v = ld<4>(MV, c->r[4]);
  c->r[4] += 4;
  wrm<4, E>(MV, ea<E>(c, o), v);
  NEXT;
}

template <int W, int E, bool DEC, bool F, Fn Nx = nullptr> static X86I_CALL void h_incdec(ARGS) {
  const u32 a = ea<E>(c, o), x = rdm<W, E>(MV, a);
  const u32 r = DEC ? x - 1 : x + 1;
  if constexpr (F) {
    const u32 k = aux<W>(DEC ? (~x & 1) | ((~x | 1) & r) : (x & 1) | ((x | 1) & ~r));
    const u32 cf = getcf(fa);
    fa = cf_of(cf, getof(k)) | (k & 8);
    fr = sx<W>(r);
  }
  wrm<W, E>(MV, a, r);
  NEXT;
}

template <int K, int W, int E, bool CL, bool F, Fn Nx = nullptr> static X86I_CALL void h_shift(ARGS) {
  constexpr u32 bits = W * 8;
  const u32 a = ea<E>(c, o);
  const u32 n = (CL ? c->b[4] : o->imm) & 31;
  if (CL && !n) NEXT;
  const u32 x = rdm<W, E>(MV, a);
  u32 r = x;
  if constexpr (K == 0 || K == 1) {
    const u32 k = n & (bits - 1);
    if constexpr (K == 0) r = k ? (x << k) | (x >> (bits - k)) : x;
    else r = k ? (x >> k) | (x << (bits - k)) : x;
    if constexpr (F) {
      const u32 top = (r >> (bits - 1)) & 1;
      if constexpr (K == 0) fa = cf_of(r & 1, top ^ (r & 1)) | (fa & 8);
      else fa = cf_of(top, top ^ ((r >> (bits - 2)) & 1)) | (fa & 8);
    }
  } else if constexpr (K == 2 || K == 3) {
    const u32 k = n % (bits + 1);
    u64 v = (u64)x | (u64)getcf(fa) << bits;
    if (k) {
      const u64 mask = (1ull << (bits + 1)) - 1;
      if constexpr (K == 2) v = ((v << k) | (v >> (bits + 1 - k))) & mask;
      else v = ((v >> k) | (v << (bits + 1 - k))) & mask;
    }
    r = (u32)v;
    if constexpr (F) {
      const u32 cf = (u32)(v >> bits) & 1, top = (r >> (bits - 1)) & 1;
      fa = cf_of(cf, K == 2 ? top ^ cf : top ^ ((r >> (bits - 2)) & 1)) | (fa & 8);
    }
  } else {
    u32 cf;
    if constexpr (K == 4 || K == 6) {
      const u64 v = (u64)x << n;
      r = (u32)v;
      cf = (u32)(v >> bits) & 1;
    } else if constexpr (K == 5) {
      r = x >> n;
      cf = (x >> (n - 1)) & 1;
    } else {
      const s32 v = (s32)sx<W>(x);
      r = (u32)(v >> n);
      cf = (u32)(v >> (n - 1)) & 1;
    }
    if constexpr (F) {
      const u32 top = (r >> (bits - 1)) & 1;
      const u32 of = K == 5 ? (x >> (bits - 1)) & 1 : K == 7 ? 0 : top ^ cf;
      fa = cf_of(cf, of);
      fr = sx<W>(r);
    }
  }
  wrm<W, E>(MV, a, r);
  NEXT;
}

template <bool RIGHT, int W, int E, bool CL, Fn Nx = nullptr> static X86I_CALL void h_shd(ARGS) {
  constexpr u32 bits = W * 8;
  const u32 a = ea<E>(c, o), n = (CL ? c->b[4] : o->imm) & 31;
  if (!n) NEXT;
  const u32 x = rdm<W, E>(MV, a), y = rg<W>(c, o->d);
  u32 r, cf;
  if constexpr (W == 4) {
    if constexpr (RIGHT) r = (x >> n) | (y << (32 - n)), cf = (x >> (n - 1)) & 1;
    else r = (x << n) | (y >> (32 - n)), cf = (x >> (32 - n)) & 1;
  } else {
    if constexpr (RIGHT) {
      const u64 v = (u64)x | (u64)y << 16 | (u64)x << 32;
      r = (u32)(v >> n), cf = (u32)(v >> (n - 1)) & 1;
    } else {
      const u64 v = (u64)x << 32 | (u64)y << 16 | x;
      r = (u32)((v << n) >> 32), cf = (u32)((v << n) >> 48) & 1;
    }
  }
  fr = sx<W>(r);
  fa = cf_of(cf, ((r ^ x) >> (bits - 1)) & 1);
  wrm<W, E>(MV, a, r);
  NEXT;
}

template <int W, int E, int K, Fn Nx = nullptr> static X86I_CALL void h_unary(ARGS) {
  const u32 a = ea<E>(c, o), x = rdm<W, E>(MV, a);
  if constexpr (K == 0) wrm<W, E>(MV, a, ~x);
  else wrm<W, E>(MV, a, alu<SUB, W, true>(0, x, fr, fa));
  NEXT;
}

template <int W, int E, bool S, Fn Nx = nullptr> static X86I_CALL void h_mul(ARGS) {
  const u32 x = rdm<W, E>(MV, ea<E>(c, o));
  u32 ov;
  if constexpr (W == 1) {
    const u32 p = S ? (u32)((s32)(s8)x * (s8)c->b[0]) : x * c->b[0];
    c->h[0] = (u16)p;
    ov = S ? (s32)p != (s8)p : p > 0xFF;
    fr = sx<1>(p);
  } else if constexpr (W == 2) {
    const u32 p = S ? (u32)((s32)(s16)x * (s16)c->h[0]) : x * c->h[0];
    c->h[0] = (u16)p;
    c->h[4] = (u16)(p >> 16);
    ov = S ? (s32)p != (s16)p : p > 0xFFFF;
    fr = sx<2>(p);
  } else {
    const u64 p = S ? (u64)((s64)(s32)x * (s32)c->r[0]) : (u64)x * c->r[0];
    c->r[0] = (u32)p;
    c->r[2] = (u32)(p >> 32);
    ov = S ? (s64)p != (s32)p : (p >> 32) != 0;
    fr = sx<4>((u32)p);
  }
  fa = cf_of(ov, ov);
  NEXT;
}

COLD static X86I_CALL void fault_de(ARGS) {
  SYNC();
  c->sysop(c->opaque, c, Sys::Int, 0);
}

template <int W, int E, bool S, Fn Nx = nullptr> static X86I_CALL void h_div(ARGS) {
  const u32 x = rdm<W, E>(MV, ea<E>(c, o));
  if (!x) [[clang::musttail]] return fault_de(c, o, m, fr, fa);
  if constexpr (W == 1) {
    const u32 n = c->h[0];
    if constexpr (S) {
      const s32 q = (s32)(s16)n / (s8)x, r = (s32)(s16)n % (s8)x;
      if (q != (s8)q) [[clang::musttail]] return fault_de(c, o, m, fr, fa);
      c->b[0] = (u8)q, c->b[1] = (u8)r;
    } else {
      if (n / x > 0xFF) [[clang::musttail]] return fault_de(c, o, m, fr, fa);
      c->b[0] = (u8)(n / x), c->b[1] = (u8)(n % x);
    }
  } else if constexpr (W == 2) {
    const u32 n = c->h[0] | (u32)c->h[4] << 16;
    if constexpr (S) {
      const s64 q = (s64)(s32)n / (s16)x, r = (s64)(s32)n % (s16)x;
      if (q != (s16)q) [[clang::musttail]] return fault_de(c, o, m, fr, fa);
      c->h[0] = (u16)q, c->h[4] = (u16)r;
    } else {
      if (n / x > 0xFFFF) [[clang::musttail]] return fault_de(c, o, m, fr, fa);
      c->h[0] = (u16)(n / x), c->h[4] = (u16)(n % x);
    }
  } else {
    const u64 n = c->r[0] | (u64)c->r[2] << 32;
    if constexpr (S) {
      if (n == 0x8000000000000000ull && x == ~0u) [[clang::musttail]] return fault_de(c, o, m, fr, fa);
      const s64 q = (s64)n / (s32)x, r = (s64)n % (s32)x;
      if (q != (s32)q) [[clang::musttail]] return fault_de(c, o, m, fr, fa);
      c->r[0] = (u32)q, c->r[2] = (u32)r;
    } else {
      const u64 q = n / x;
      if (q >> 32) [[clang::musttail]] return fault_de(c, o, m, fr, fa);
      c->r[0] = (u32)q, c->r[2] = (u32)(n - q * x);
    }
  }
  NEXT;
}

template <int W, int E, bool IMM, bool F, Fn Nx = nullptr> static X86I_CALL void h_imul(ARGS) {
  const u32 x = rdm<W, E>(MV, ea<E>(c, o)), y = IMM ? o->imm : rg<W>(c, o->d);
  const s64 p = (s64)(typename Ty<W>::S)x * (typename Ty<W>::S)y;
  if constexpr (F) {
    const u32 ov = p != (typename Ty<W>::S)p;
    fa = cf_of(ov, ov);
    fr = sx<W>((u32)p);
  }
  wg<W>(c, o->d, (u32)p);
  NEXT;
}

template <int W, int E, Fn Nx = nullptr> static X86I_CALL void h_xchg(ARGS) {
  const u32 a = ea<E>(c, o), x = rdm<W, E>(MV, a), y = rg<W>(c, o->d);
  wrm<W, E>(MV, a, y);
  wg<W>(c, o->d, x);
  NEXT;
}
template <int W, int E, Fn Nx = nullptr> static X86I_CALL void h_xadd(ARGS) {
  const u32 a = ea<E>(c, o), x = rdm<W, E>(MV, a), y = rg<W>(c, o->d);
  const u32 r = alu<ADD, W, true>(x, y, fr, fa);
  wg<W>(c, o->d, x);
  wrm<W, E>(MV, a, r);
  NEXT;
}
template <int W, int E, Fn Nx = nullptr> static X86I_CALL void h_cmpxchg(ARGS) {
  const u32 a = ea<E>(c, o), x = rdm<W, E>(MV, a), acc = rg<W>(c, 0);
  alu<CMP, W, true>(acc, x, fr, fa);
  if (acc == x) wrm<W, E>(MV, a, rg<W>(c, o->d));
  else wg<W>(c, 0, x);
  NEXT;
}

template <Fn Nx = nullptr> static X86I_CALL void h_cwde(ARGS) { c->r[0] = (u32)(s32)(s16)c->h[0]; NEXT; }
template <Fn Nx = nullptr> static X86I_CALL void h_cbw(ARGS) { c->h[0] = (u16)(s16)(s8)c->b[0]; NEXT; }
template <Fn Nx = nullptr> static X86I_CALL void h_cdq(ARGS) { c->r[2] = (u32)((s32)c->r[0] >> 31); NEXT; }
template <Fn Nx = nullptr> static X86I_CALL void h_cwd(ARGS) { c->h[4] = (u16)((s16)c->h[0] >> 15); NEXT; }
template <Fn Nx = nullptr> static X86I_CALL void h_nop(ARGS) { NEXT; }
template <Fn Nx = nullptr> static X86I_CALL void h_bswap(ARGS) { wg<4>(c, o->d, __builtin_bswap32(rg<4>(c, o->d))); NEXT; }

template <int CC, int E, Fn Nx = nullptr> static X86I_CALL void h_setcc(ARGS) {
  wrm<1, E>(MV, ea<E>(c, o), cond<CC>(fr, fa));
  NEXT;
}
template <int CC, int E, int W, Fn Nx = nullptr> static X86I_CALL void h_cmov(ARGS) {
  const u32 x = rdm<W, E>(MV, ea<E>(c, o));
  wg<W>(c, o->d, cond<CC>(fr, fa) ? x : rg<W>(c, o->d));
  NEXT;
}

template <int W, int E, int K, bool IMM, Fn Nx = nullptr> static X86I_CALL void h_bt(ARGS) {
  constexpr u32 bits = W * 8;
  u32 a = ea<E>(c, o);
  const u32 n = IMM ? o->imm : rg<W>(c, o->d);
  if constexpr (E != EREG && !IMM) a += (u32)(((s32)sx<W>(n) >> (W == 4 ? 5 : 4)) * W);
  const u32 x = rdm<W, E>(MV, a), bit = 1u << (n & (bits - 1));
  const u32 cf = (x & bit) != 0;
  fa = cf_of(cf, getof(fa)) | (fa & 8);
  if constexpr (K == 1) wrm<W, E>(MV, a, x | bit);
  if constexpr (K == 2) wrm<W, E>(MV, a, x & ~bit);
  if constexpr (K == 3) wrm<W, E>(MV, a, x ^ bit);
  NEXT;
}
template <int W, int E, bool REV, Fn Nx = nullptr> static X86I_CALL void h_bsx(ARGS) {
  const u32 x = rdm<W, E>(MV, ea<E>(c, o));
  if (x) wg<W>(c, o->d, REV ? 31 - __builtin_clz(x) : __builtin_ctz(x));
  fr = x != 0;
  fa = 0;
  NEXT;
}

template <Fn Nx = nullptr> static X86I_CALL void h_pushf(ARGS) {
  const u32 sp = c->r[4] - 4;
  st<4>(MV, sp, pack(fr, fa) | c->iflag << 9 | (c->df < 0 ? 0x400 : 0) | c->misc);
  c->r[4] = sp;
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_popf(ARGS) {
  const u32 f = ld<4>(MV, c->r[4]);
  c->r[4] += 4;
  unpack(f, fr, fa);
  c->df = f & 0x400 ? -1 : 1;
  c->iflag = (f >> 9) & 1;
  c->misc = f & 0x247000;
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_sahf(ARGS) {
  unpack((c->b[1] & 0xD5) | getof(fa) << 11, fr, fa);
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_lahf(ARGS) {
  c->b[1] = (u8)pack(fr, fa);
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_clc(ARGS) { fa = cf_of(0, getof(fa)) | (fa & 8); NEXT; }
template <Fn Nx = nullptr> static X86I_CALL void h_stc(ARGS) { fa = cf_of(1, getof(fa)) | (fa & 8); NEXT; }
template <Fn Nx = nullptr> static X86I_CALL void h_cmc(ARGS) { fa = cf_of(getcf(fa) ^ 1, getof(fa)) | (fa & 8); NEXT; }
template <Fn Nx = nullptr> static X86I_CALL void h_cld(ARGS) { c->df = 1; NEXT; }
template <Fn Nx = nullptr> static X86I_CALL void h_std(ARGS) { c->df = -1; NEXT; }
template <Fn Nx = nullptr> static X86I_CALL void h_salc(ARGS) { c->b[0] = getcf(fa) ? 0xFF : 0; NEXT; }
template <Fn Nx = nullptr> static X86I_CALL void h_xlat(ARGS) { c->b[0] = (u8)ld<1>(MV, c->r[3] + c->b[0] + o->disp); NEXT; }
template <Fn Nx = nullptr> static X86I_CALL void h_pusha(ARGS) {
  const u32 sp = c->r[4];
  for (int i = 0; i < 8; i++) st<4>(MV, sp - 4 - 4 * i, c->r[i]);
  c->r[4] = sp - 32;
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_popa(ARGS) {
  const u32 sp = c->r[4];
  for (int i = 0; i < 8; i++)
    if (i != 3) c->r[7 - i] = ld<4>(MV, sp + 4 * i);
  c->r[4] = sp + 32;
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_pusha16(ARGS) {
  const u32 sp = c->r[4];
  for (int i = 0; i < 8; i++) st<2>(MV, sp - 2 - 2 * i, rg<2>(c, i * 4));
  c->r[4] = sp - 16;
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_popa16(ARGS) {
  const u32 sp = c->r[4];
  for (int i = 0; i < 8; i++)
    if (i != 3) wg<2>(c, (7 - i) * 4, ld<2>(MV, sp + 2 * i));
  c->r[4] = sp + 16;
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_pushf16(ARGS) {
  const u32 sp = c->r[4] - 2;
  st<2>(MV, sp, pack(fr, fa) | c->iflag << 9 | (c->df < 0 ? 0x400 : 0) | (c->misc & 0x7000));
  c->r[4] = sp;
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_popf16(ARGS) {
  const u32 f = ld<2>(MV, c->r[4]);
  c->r[4] += 2;
  unpack(f, fr, fa);
  c->df = f & 0x400 ? -1 : 1;
  c->iflag = (f >> 9) & 1;
  c->misc = (c->misc & ~0x7000u) | (f & 0x7000);
  NEXT;
}
template <int E, Fn Nx = nullptr> static X86I_CALL void h_push_m16(ARGS) {
  const u32 v = rdm<2, E>(MV, ea<E>(c, o)), sp = c->r[4] - 2;
  st<2>(MV, sp, v);
  c->r[4] = sp;
  NEXT;
}
template <int E, Fn Nx = nullptr> static X86I_CALL void h_pop_m16(ARGS) {
  const u32 v = ld<2>(MV, c->r[4]);
  c->r[4] += 2;
  wrm<2, E>(MV, ea<E>(c, o), v);
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_leave(ARGS) {
  const u32 bp = c->r[5];
  c->r[5] = ld<4>(MV, bp);
  c->r[4] = bp + 4;
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_enter(ARGS) {
  const u32 sp = c->r[4] - 4;
  st<4>(MV, sp, c->r[5]);
  c->r[5] = sp;
  c->r[4] = sp - o->imm;
  NEXT;
}
template <int E, Fn Nx = nullptr> static X86I_CALL void h_cmpxchg8b(ARGS) {
  const u32 a = ea<E>(c, o);
  const u64 x = ldt<u64>(MV, a), acc = c->r[0] | (u64)c->r[2] << 32;
  u32 f = pack(fr, fa) & ~0x40u;
  if (x == acc) {
    stt<u64>(MV, a, c->r[3] | (u64)c->r[1] << 32);
    f |= 0x40;
  } else {
    c->r[0] = (u32)x;
    c->r[2] = (u32)(x >> 32);
  }
  unpack(f, fr, fa);
  NEXT;
}

template <int K, int W, int REP, Fn Nx = nullptr> static X86I_CALL void h_str(ARGS) {
  const s32 step = c->df * W;
  u32 n = REP ? c->r[1] : 1;
  u32 si = c->r[6], di = c->r[7];
  if constexpr (K == 0 || K == 1) {
#if !X86I_PAGES
    if (REP && step > 0 && n > 8) {
      const u64 len = (u64)n * W;
      if (K == 0 && (di + len <= si || si + len <= di)) {
        memcpy(m + di, m + si, len);
        si += (u32)len, di += (u32)len, n = 0;
      } else if (K == 1 && (W == 1 || c->r[0] == (c->r[0] & 0xFF) * 0x01010101u)) {
        memset(m + di, c->b[0], len);
        di += (u32)len, n = 0;
      }
    }
#endif
    for (; n; n--) {
      if constexpr (K == 0) st<W>(MV, di, ld<W>(MV, si)), si += step;
      else st<W>(MV, di, rg<W>(c, 0));
      di += step;
    }
  } else if constexpr (K == 2) {
    for (; n; n--) wg<W>(c, 0, ld<W>(MV, si)), si += step;
  } else {
    while (n) {
      const u32 b = ld<W>(MV, di);
      const u32 a = K == 3 ? ld<W>(MV, si) : rg<W>(c, 0);
      alu<CMP, W, true>(a, b, fr, fa);
      if constexpr (K == 3) si += step;
      di += step;
      n--;
      if constexpr (REP == 1) if (a != b) break;
      if constexpr (REP == 2) if (a == b) break;
    }
  }
  if constexpr (REP) c->r[1] = n;
  c->r[6] = si;
  c->r[7] = di;
  NEXT;
}

#define GOTO(slot)                          \
  {                                         \
    const Op* t = (const Op*)(slot)->fn;    \
    TAIL(t);                                \
  }

template <Fn Nx = nullptr> static X86I_CALL void h_block(ARGS) {
  c->icount += o->imm;
  if (__builtin_expect(c->irq.load(std::memory_order_relaxed), 0)) {
    SYNC();
    return;
  }
  NEXT;
}

INL const Op* find(Cpu* c, u32 eip) {
  const Slot& s = c->slots[(eip ^ (eip >> kSlotBits)) & ((1u << kSlotBits) - 1)];
  if (__builtin_expect(s.eip == eip && s.op, 1)) return s.op;
  return nullptr;
}
static const Op* translate(Cpu* c, u32 eip);

COLD static X86I_CALL void h_link(ARGS) {
  const Op* t = translate(c, o->imm);
  const_cast<Op*>(o)[-1].fn = (Fn)t;
  TAIL(t);
}
COLD static X86I_CALL void miss(ARGS) {
  const Op* t = translate(c, c->eip);
  TAIL(t);
}
#define JUMP(addr)                                               \
  {                                                              \
    const u32 dst = (addr);                                       \
    const Op* t = find(c, dst);                                   \
    if (__builtin_expect(!t, 0)) {                               \
      c->eip = dst;                                              \
      [[clang::musttail]] return miss(c, o, m, fr, fa);          \
    }                                                            \
    TAIL(t);                                                     \
  }

static X86I_CALL void h_idle(ARGS) {
  const Op* t = o - o->imm;
  const uint32x4_t d = vorrq_u32(veorq_u32(vld1q_u32(c->r), vld1q_u32(c->seen)), veorq_u32(vld1q_u32(c->r + 4), vld1q_u32(c->seen + 4)));
  if (!vmaxvq_u32(d) && fr == c->seen_fr && fa == c->seen_fa && c->seen_eip == o->eip) {
    if (++c->seen_n >= kIdleAfter && c->idle) {
      SYNC();
      c->idle(c->opaque, c->seen_n - kIdleAfter);
    }
  } else {
    memcpy(c->seen, c->r, sizeof(c->seen));
    c->seen_fr = fr, c->seen_fa = fa, c->seen_eip = o->eip, c->seen_n = 0;
  }
  TAIL(t);
}

static X86I_CALL void h_jmp(ARGS) GOTO(o + 1)
template <int CC> static X86I_CALL void h_jcc(ARGS) {
  if (cond<CC>(fr, fa)) GOTO(o + 1);
  GOTO(o + 3);
}
template <int CC, bool TST> INL bool direct(u32 a, u32 b) {
  constexpr int K = CC >> 1;
  bool v = false;
  const u32 r = TST ? a & b : a - b;
  if constexpr (K == 0) v = TST ? false : (((a ^ b) & (a ^ r)) >> 31);
  if constexpr (K == 1) v = TST ? false : a < b;
  if constexpr (K == 2) v = r == 0;
  if constexpr (K == 3) v = TST ? r == 0 : a <= b;
  if constexpr (K == 4) v = (s32)r < 0;
  if constexpr (K == 5) v = !(__builtin_popcount(r & 0xFF) & 1);
  if constexpr (K == 6) v = TST ? (s32)r < 0 : (s32)a < (s32)b;
  if constexpr (K == 7) v = TST ? (s32)r <= 0 : (s32)a <= (s32)b;
  return v ^ (CC & 1);
}
template <int CC, int E, int D, bool TST> static X86I_CALL void h_cmpj(ARGS) {
  const u32 x = rdm<4, E>(MV, ea<E>(c, o)), y = D == 2 ? o->imm : rg<4>(c, o->d);
  const u32 a = D == 1 ? y : x, b = D == 1 ? x : y;
  alu<TST ? TEST : CMP, 4, true>(a, b, fr, fa);
  if (direct<CC, TST>(a, b)) GOTO(o + 1);
  GOTO(o + 3);
}
template <int K> static X86I_CALL void h_loop(ARGS) {
  bool t;
  if constexpr (K == 3) t = c->r[1] == 0;
  else {
    t = --c->r[1] != 0;
    if constexpr (K == 0) t = t && !getzf(fr);
    if constexpr (K == 1) t = t && getzf(fr);
  }
  if (t) GOTO(o + 1);
  GOTO(o + 3);
}
static X86I_CALL void h_call(ARGS) {
  const u32 sp = c->r[4] - 4;
  st<4>(MV, sp, o->imm);
  c->r[4] = sp;
  GOTO(o + 1);
}
template <int E> static X86I_CALL void h_call_m(ARGS) {
  const u32 to = rdm<4, E>(MV, ea<E>(c, o)), sp = c->r[4] - 4;
  st<4>(MV, sp, o->imm);
  c->r[4] = sp;
  JUMP(to);
}
template <int E> static X86I_CALL void h_jmp_m(ARGS) JUMP((rdm<4, E>(MV, ea<E>(c, o))))
static X86I_CALL void h_ret(ARGS) {
  const u32 to = ld<4>(MV, c->r[4]);
  c->r[4] += 4 + o->imm;
  JUMP(to);
}

template <Sys S> static X86I_CALL void h_sys(ARGS) {
  SYNC();
  c->syslen = o->x;
  if (!c->sysop(c->opaque, c, S, o->imm)) c->stop = 1;
}
COLD static X86I_CALL void h_hook(ARGS) {
  SYNC();
  c->syslen = 0;
  if (!c->sysop(c->opaque, c, Sys::Hook, 0)) c->stop = 1;
}
static X86I_CALL void h_bad(ARGS) {
  SYNC();
  c->syslen = o->x;
  if (!c->sysop(c->opaque, c, Sys::Ud, o->imm)) c->stop = 1;
}
