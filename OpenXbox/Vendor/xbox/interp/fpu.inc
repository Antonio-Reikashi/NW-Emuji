// SPDX-License-Identifier: GPL-3.0-or-later
INL double& ST(Cpu* c, u32 i) { return c->st[(c->top + i) & 7]; }
INL void fpush(Cpu* c, double v) {
  c->top = (c->top - 1) & 7;
  c->st[c->top] = v;
}
INL void fpop(Cpu* c) { c->top = (c->top + 1) & 7; }
INL double fround(const Cpu* c, double v) { return __builtin_expect(c->fsingle, 0) ? (double)(float)v : v; }
INL void setcc3(Cpu* c, u32 cc) { c->fsw = (c->fsw & ~0x4700u) | cc; }
INL void fcompare(Cpu* c, double a, double b) {
  setcc3(c, a > b ? 0 : a < b ? 0x100 : a == b ? 0x4000 : 0x4500);
}
INL double frnd(const Cpu* c, double v) {
  switch ((c->fcw >> 10) & 3) {
    case 0: return __builtin_roundeven(v);
    case 1: return floor(v);
    case 2: return ceil(v);
    default: return trunc(v);
  }
}
template <int OP> INL double farith(const Cpu* c, double a, double b) {
  double r = 0;
  if constexpr (OP == 0) r = a + b;
  if constexpr (OP == 1) r = a * b;
  if constexpr (OP == 4) r = a - b;
  if constexpr (OP == 5) r = b - a;
  if constexpr (OP == 6) r = a / b;
  if constexpr (OP == 7) r = b / a;
  return fround(c, r);
}

template <int OP, int SRC, int E, Fn Nx = nullptr> static X86I_CALL void h_fmem(ARGS) {
  const u32 a = ea<E>(c, o);
  double v;
  if constexpr (SRC == 0) v = ldt<float>(MV, a);
  if constexpr (SRC == 1) v = (s32)ld<4>(MV, a);
  if constexpr (SRC == 2) v = ldt<double>(MV, a);
  if constexpr (SRC == 3) v = (s16)ld<2>(MV, a);
  double& s = ST(c, 0);
  if constexpr (OP == 2 || OP == 3) {
    fcompare(c, s, v);
    if constexpr (OP == 3) fpop(c);
  } else {
    s = farith<OP>(c, s, v);
  }
  NEXT;
}
template <int OP, int DIR, bool POP, Fn Nx = nullptr> static X86I_CALL void h_freg(ARGS) {
  double &a = ST(c, 0), &b = ST(c, o->d);
  if constexpr (OP == 2 || OP == 3) {
    fcompare(c, a, b);
    if constexpr (OP == 3) fpop(c);
  } else if constexpr (DIR == 0) {
    a = farith<OP>(c, a, b);
  } else {
    b = farith<(OP >= 4 ? OP ^ 1 : OP)>(c, b, a);
  }
  if constexpr (POP) fpop(c);
  NEXT;
}

static double ld80(MA, u32 a) {
  const u64 q = ldt<u64>(MV, a);
  const u32 se = ld<2>(MV, a + 8);
  const u32 e = se & 0x7FFF;
  double v;
  if (e == 0x7FFF) v = (q << 1) ? __builtin_nan("") : __builtin_inf();
  else if (!q) v = 0;
  else v = ldexp((double)q, (int)e - 16383 - 63);
  return se & 0x8000 ? -v : v;
}
static void st80(MA, u32 a, double v) {
  u64 b;
  memcpy(&b, &v, 8);
  const u32 s = (u32)(b >> 63) << 15;
  const u32 e = (u32)(b >> 52) & 0x7FF;
  const u64 f = b & ((1ull << 52) - 1);
  u64 q;
  u32 x;
  if (e == 0x7FF) q = 1ull << 63 | f << 11, x = 0x7FFF;
  else if (e) q = 1ull << 63 | f << 11, x = e - 1023 + 16383;
  else if (f) {
    const int z = __builtin_clzll(f);
    q = f << z;
    x = 16383 - 1022 - 52 + 63 - z;
  } else q = 0, x = 0;
  stt<u64>(MV, a, q);
  st<2>(MV, a + 8, s | x);
}

static inline double widen(float f) {
#if defined(__aarch64__)
  double d;
  __asm__("fcvt %d0, %s1" : "=w"(d) : "w"(f));
  return d;
#elif defined(__x86_64__)
  double d;
  __asm__("cvtss2sd %1, %0" : "=x"(d) : "x"(f));
  return d;
#else
  volatile float v = f;
  return v;
#endif
}

template <int T, int E, Fn Nx = nullptr> static X86I_CALL void h_fld(ARGS) {
  const u32 a = ea<E>(c, o);
  if constexpr (T == 0) fpush(c, widen(ldt<float>(MV, a)));
  if constexpr (T == 1) fpush(c, ldt<double>(MV, a));
  if constexpr (T == 2) fpush(c, ld80(MV, a));
  if constexpr (T == 3) fpush(c, (s16)ld<2>(MV, a));
  if constexpr (T == 4) fpush(c, (s32)ld<4>(MV, a));
  if constexpr (T == 5) {
    const s64 v = ldt<s64>(MV, a);
    fpush(c, (double)v);
    c->ix[c->top] = v;
  }
  NEXT;
}
template <int T, bool POP, int E, Fn Nx = nullptr> static X86I_CALL void h_fst(ARGS) {
  const u32 a = ea<E>(c, o);
  const double v = ST(c, 0);
  if constexpr (T == 0) stt<float>(MV, a, (float)v);
  if constexpr (T == 1) stt<double>(MV, a, v);
  if constexpr (T == 2) st80(MV, a, v);
  if constexpr (T == 3) {
    const double q = frnd(c, v);
    st<2>(MV, a, q >= -32768.0 && q <= 32767.0 ? (u32)(s32)q : 0x8000u);
  }
  if constexpr (T == 4) {
    const double q = frnd(c, v);
    st<4>(MV, a, q >= -2147483648.0 && q <= 2147483647.0 ? (u32)(s32)q : 0x80000000u);
  }
  if constexpr (T == 5) {
    const u32 p = c->top;
    const double q = frnd(c, v);
    s64 r;
    if ((double)c->ix[p] == v) r = c->ix[p];
    else r = q >= -9223372036854775808.0 && q < 9223372036854775808.0 ? (s64)q : (s64)(1ull << 63);
    stt<s64>(MV, a, r);
  }
  if constexpr (POP) fpop(c);
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_fld_r(ARGS) {
  const double v = ST(c, o->d);
  const s64 i = c->ix[(c->top + o->d) & 7];
  fpush(c, v);
  c->ix[c->top] = i;
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_fxch(ARGS) {
  const u32 p = c->top, q = (p + o->d) & 7;
  const double v = c->st[p];
  c->st[p] = c->st[q];
  c->st[q] = v;
  const s64 i = c->ix[p];
  c->ix[p] = c->ix[q];
  c->ix[q] = i;
  NEXT;
}
template <bool POP, Fn Nx = nullptr> static X86I_CALL void h_fst_r(ARGS) {
  ST(c, o->d) = ST(c, 0);
  c->ix[(c->top + o->d) & 7] = c->ix[c->top];
  if constexpr (POP) fpop(c);
  NEXT;
}
template <int CC, bool NEG, Fn Nx = nullptr> static X86I_CALL void h_fcmov(ARGS) {
  constexpr int k[4] = {2, 4, 6, 10};
  if (cond<k[CC] | NEG>(fr, fa)) ST(c, 0) = ST(c, o->d);
  NEXT;
}
template <bool POP, Fn Nx = nullptr> static X86I_CALL void h_fcomi(ARGS) {
  const double a = ST(c, 0), b = ST(c, o->d);
  unpack(a > b ? 0 : a < b ? 1 : a == b ? 0x40 : 0x45, fr, fa);
  if constexpr (POP) fpop(c);
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_fcompp(ARGS) {
  fcompare(c, ST(c, 0), ST(c, 1));
  c->top = (c->top + 2) & 7;
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_fstsw_ax(ARGS) {
  c->h[0] = (u16)((c->fsw & ~0x3800u) | c->top << 11);
  NEXT;
}
template <int E, Fn Nx = nullptr> static X86I_CALL void h_fstsw_m(ARGS) {
  st<2>(MV, ea<E>(c, o), (c->fsw & ~0x3800u) | c->top << 11);
  NEXT;
}
template <int E, Fn Nx = nullptr> static X86I_CALL void h_fldcw(ARGS) {
  set_fcw(c, ld<2>(MV, ea<E>(c, o)));
  NEXT;
}
template <int E, Fn Nx = nullptr> static X86I_CALL void h_fstcw(ARGS) {
  st<2>(MV, ea<E>(c, o), c->fcw);
  NEXT;
}
static void finit(Cpu* c) {
  set_fcw(c, 0x37F);
  c->fsw = 0;
  c->top = 0;
  c->ftag = 0xFFFF;
}
static u32 stenv(MA, u32 a) {
  st<4>(MV, a, c->fcw | 0xFFFF0000u);
  st<4>(MV, a + 4, (c->fsw & ~0x3800u) | c->top << 11 | 0xFFFF0000u);
  st<4>(MV, a + 8, c->ftag | 0xFFFF0000u);
  for (int i = 0; i < 4; i++) st<4>(MV, a + 12 + 4 * i, 0);
  return a + 28;
}
static u32 ldenv(MA, u32 a) {
  set_fcw(c, ld<2>(MV, a));
  c->fsw = ld<2>(MV, a + 4);
  c->top = (c->fsw >> 11) & 7;
  c->ftag = ld<2>(MV, a + 8);
  return a + 28;
}
template <int K, int E, Fn Nx = nullptr> static X86I_CALL void h_fenv(ARGS) {
  u32 a = ea<E>(c, o);
  if constexpr (K == 0) stenv(MV, a);
  if constexpr (K == 1) ldenv(MV, a);
  if constexpr (K == 2) {
    a = stenv(MV, a);
    for (u32 i = 0; i < 8; i++) st80(MV, a + 10 * i, ST(c, i));
    finit(c);
  }
  if constexpr (K == 3) {
    a = ldenv(MV, a);
    for (u32 i = 0; i < 8; i++) ST(c, i) = ld80(MV, a + 10 * i);
  }
  if constexpr (K == 4) {
    st<2>(MV, a, c->fcw);
    st<2>(MV, a + 2, (c->fsw & ~0x3800u) | c->top << 11);
    st<2>(MV, a + 4, 0xFF);
    st<4>(MV, a + 24, c->mxcsr);
    for (u32 i = 0; i < 8; i++) st80(MV, a + 32 + 16 * i, ST(c, i));
    for (u32 i = 0; i < 8; i++) stv(MV, a + 160 + 16 * i, c->xmm[i]);
  }
  if constexpr (K == 5) {
    set_fcw(c, ld<2>(MV, a));
    c->fsw = ld<2>(MV, a + 2);
    c->top = (c->fsw >> 11) & 7;
    c->mxcsr = ld<4>(MV, a + 24);
    for (u32 i = 0; i < 8; i++) ST(c, i) = ld80(MV, a + 32 + 16 * i);
    for (u32 i = 0; i < 8; i++) c->xmm[i] = ldv(MV, a + 160 + 16 * i);
  }
  NEXT;
}

static void fprem_do(Cpu* c, bool ieee) {
  const double a = ST(c, 0), b = ST(c, 1);
  int q = 0;
  double r;
  if (ieee) r = remquo(a, b, &q);
  else {
    r = fmod(a, b);
    const double k = fabs(trunc(a / b));
    q = k < 1e15 ? (int)((s64)k & 7) : 0;
  }
  q = abs(q);
  ST(c, 0) = r;
  c->fsw = (c->fsw & ~0x4700u) | (q & 1) << 9 | (q & 2) << 13 | (q & 4) << 6;
}
template <int K, Fn Nx = nullptr> static X86I_CALL void h_f1(ARGS) {
  double& s = ST(c, 0);
  if constexpr (K == 0x20) s = -s;
  if constexpr (K == 0x21) s = fabs(s);
  if constexpr (K == 0x24) fcompare(c, s, 0.0);
  if constexpr (K == 0x25) {
    const u32 sg = signbit(s) ? 0x200 : 0;
    const int k = fpclassify(s);
    setcc3(c, sg | (k == FP_NAN ? 0x100 : k == FP_INFINITE ? 0x500 : k == FP_ZERO ? 0x4000 : k == FP_SUBNORMAL ? 0x4400 : 0x400));
  }
  if constexpr (K == 0x28) fpush(c, 1.0);
  if constexpr (K == 0x29) fpush(c, 3.3219280948873623479);
  if constexpr (K == 0x2A) fpush(c, 1.4426950408889634074);
  if constexpr (K == 0x2B) fpush(c, 3.1415926535897932385);
  if constexpr (K == 0x2C) fpush(c, 0.30102999566398119521);
  if constexpr (K == 0x2D) fpush(c, 0.69314718055994530942);
  if constexpr (K == 0x2E) fpush(c, 0.0);
  if constexpr (K == 0x30) s = expm1(s * 0.69314718055994530942);
  if constexpr (K == 0x31) {
    const double r = ST(c, 1) * log2(s);
    fpop(c);
    ST(c, 0) = r;
  }
  if constexpr (K == 0x32) {
    s = tan(s);
    c->fsw &= ~0x400u;
    fpush(c, 1.0);
  }
  if constexpr (K == 0x33) {
    const double r = atan2(ST(c, 1), s);
    fpop(c);
    ST(c, 0) = r;
  }
  if constexpr (K == 0x34) {
    const double v = s;
    if (v == 0) s = -__builtin_inf(), fpush(c, v);
    else {
      const double e = logb(v);
      s = e;
      fpush(c, scalbn(v, -(int)e));
    }
  }
  if constexpr (K == 0x35) fprem_do(c, true);
  if constexpr (K == 0x36) c->top = (c->top - 1) & 7;
  if constexpr (K == 0x37) c->top = (c->top + 1) & 7;
  if constexpr (K == 0x38) fprem_do(c, false);
  if constexpr (K == 0x39) {
    const double r = ST(c, 1) * (log1p(s) * 1.4426950408889634074);
    fpop(c);
    ST(c, 0) = r;
  }
  if constexpr (K == 0x3A) s = fround(c, sqrt(s));
  if constexpr (K == 0x3B) {
    const double v = s;
    s = sin(v);
    c->fsw &= ~0x400u;
    fpush(c, cos(v));
  }
  if constexpr (K == 0x3C) s = frnd(c, s);
  if constexpr (K == 0x3D) {
    const double e = trunc(ST(c, 1));
    s = ldexp(s, e > 5000 ? 5000 : e < -5000 ? -5000 : (int)e);
  }
  if constexpr (K == 0x3E) s = sin(s), c->fsw &= ~0x400u;
  if constexpr (K == 0x3F) s = cos(s), c->fsw &= ~0x400u;
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_fninit(ARGS) { finit(c); NEXT; }
template <Fn Nx = nullptr> static X86I_CALL void h_fnclex(ARGS) { c->fsw &= ~0x80FFu; NEXT; }

INL float32x4_t vf(const Vec& v) { return vld1q_f32(v.f); }
INL void sv(Vec& d, float32x4_t v) { vst1q_f32(d.f, v); }
INL Vec& X(Cpu* c, u32 i) { return c->xmm[i]; }

template <int E> INL Vec src128(MA) {
  if constexpr (E == EREG) return X(c, o->b);
  else return ldv(MV, ea<E>(c, o));
}
template <int E> INL float srcss(MA) {
  if constexpr (E == EREG) return X(c, o->b).f[0];
  else return ldt<float>(MV, ea<E>(c, o));
}
template <int K> INL float32x4_t vop(float32x4_t a, float32x4_t b) {
  if constexpr (K == 0x51) return vsqrtq_f32(b);
  if constexpr (K == 0x52) return vdivq_f32(vdupq_n_f32(1.0f), vsqrtq_f32(b));
  if constexpr (K == 0x53) return vdivq_f32(vdupq_n_f32(1.0f), b);
  if constexpr (K == 0x58) return vaddq_f32(a, b);
  if constexpr (K == 0x59) return vmulq_f32(a, b);
  if constexpr (K == 0x5C) return vsubq_f32(a, b);
  if constexpr (K == 0x5D) return vbslq_f32(vcltq_f32(a, b), a, b);
  if constexpr (K == 0x5E) return vdivq_f32(a, b);
  if constexpr (K == 0x5F) return vbslq_f32(vcgtq_f32(a, b), a, b);
  const uint32x4_t x = vreinterpretq_u32_f32(a), y = vreinterpretq_u32_f32(b);
  if constexpr (K == 0x54) return vreinterpretq_f32_u32(vandq_u32(x, y));
  if constexpr (K == 0x55) return vreinterpretq_f32_u32(vbicq_u32(y, x));
  if constexpr (K == 0x56) return vreinterpretq_f32_u32(vorrq_u32(x, y));
  if constexpr (K == 0x57) return vreinterpretq_f32_u32(veorq_u32(x, y));
  if constexpr (K == 0x14) return vzip1q_f32(a, b);
  if constexpr (K == 0x15) return vzip2q_f32(a, b);
  return a;
}
template <int K, int E, Fn Nx = nullptr> static X86I_CALL void h_ps(ARGS) {
  const Vec v = src128<E>(MV);
  Vec& d = X(c, o->d);
  sv(d, vop<K>(vf(d), vf(v)));
  NEXT;
}
template <int K, int E, Fn Nx = nullptr> static X86I_CALL void h_ss(ARGS) {
  const float b = srcss<E>(MV);
  Vec& d = X(c, o->d);
  const float a = d.f[0];
  float r = 0;
  if constexpr (K == 0x51) r = __builtin_sqrtf(b);
  if constexpr (K == 0x52) r = 1.0f / __builtin_sqrtf(b);
  if constexpr (K == 0x53) r = 1.0f / b;
  if constexpr (K == 0x58) r = a + b;
  if constexpr (K == 0x59) r = a * b;
  if constexpr (K == 0x5C) r = a - b;
  if constexpr (K == 0x5D) r = a < b ? a : b;
  if constexpr (K == 0x5E) r = a / b;
  if constexpr (K == 0x5F) r = a > b ? a : b;
  d.f[0] = r;
  NEXT;
}
INL uint32x4_t vcmp(u32 k, float32x4_t a, float32x4_t b) {
  uint32x4_t r;
  switch (k & 3) {
    case 0: r = vceqq_f32(a, b); break;
    case 1: r = vcltq_f32(a, b); break;
    case 2: r = vcleq_f32(a, b); break;
    default: r = vmvnq_u32(vandq_u32(vceqq_f32(a, a), vceqq_f32(b, b))); break;
  }
  return k & 4 ? vmvnq_u32(r) : r;
}
template <bool SS, int E, Fn Nx = nullptr> static X86I_CALL void h_cmpps(ARGS) {
  Vec v;
  if constexpr (SS) v.f[0] = srcss<E>(MV), v.u[1] = v.u[2] = v.u[3] = 0;
  else v = src128<E>(MV);
  Vec& d = X(c, o->d);
  const uint32x4_t r = vcmp(o->imm, vf(d), vf(v));
  if constexpr (SS) d.u[0] = vgetq_lane_u32(r, 0);
  else vst1q_u32(d.u, r);
  NEXT;
}
template <int E, Fn Nx = nullptr> static X86I_CALL void h_shufps(ARGS) {
  const Vec v = src128<E>(MV), d = X(c, o->d);
  Vec& r = X(c, o->d);
  const u32 i = o->imm;
  r.u[0] = d.u[i & 3];
  r.u[1] = d.u[(i >> 2) & 3];
  r.u[2] = v.u[(i >> 4) & 3];
  r.u[3] = v.u[(i >> 6) & 3];
  NEXT;
}
template <int K, int E, Fn Nx = nullptr> static X86I_CALL void h_movps(ARGS) {
  Vec& d = X(c, o->d);
  if constexpr (K == 0) d = src128<E>(MV);
  if constexpr (K == 1) {
    if constexpr (E == EREG) X(c, o->b) = d;
    else stv(MV, ea<E>(c, o), d);
  }
  if constexpr (K == 2) {
    if constexpr (E == EREG) d.u[0] = X(c, o->b).u[0];
    else {
      const u32 v = ld<4>(MV, ea<E>(c, o));
      d.q[0] = v;
      d.q[1] = 0;
    }
  }
  if constexpr (K == 3) {
    if constexpr (E == EREG) X(c, o->b).u[0] = d.u[0];
    else st<4>(MV, ea<E>(c, o), d.u[0]);
  }
  if constexpr (K == 4) {
    if constexpr (E == EREG) d.q[0] = X(c, o->b).q[1];
    else d.q[0] = ldt<u64>(MV, ea<E>(c, o));
  }
  if constexpr (K == 5 && E != EREG) stt<u64>(MV, ea<E>(c, o), d.q[0]);
  if constexpr (K == 6) {
    if constexpr (E == EREG) d.q[1] = X(c, o->b).q[0];
    else d.q[1] = ldt<u64>(MV, ea<E>(c, o));
  }
  if constexpr (K == 7 && E != EREG) stt<u64>(MV, ea<E>(c, o), d.q[1]);
  NEXT;
}
template <int E, Fn Nx = nullptr> static X86I_CALL void h_comiss(ARGS) {
  const float a = X(c, o->d).f[0], b = srcss<E>(MV);
  unpack(a > b ? 0 : a < b ? 1 : a == b ? 0x40 : 0x45, fr, fa);
  NEXT;
}
INL u32 f2i(const Cpu* c, float v, bool tr) {
  double q = v;
  if (tr) q = trunc(q);
  else switch ((c->mxcsr >> 13) & 3) {
    case 0: q = __builtin_roundeven(q); break;
    case 1: q = floor(q); break;
    case 2: q = ceil(q); break;
    default: q = trunc(q); break;
  }
  return q >= -2147483648.0 && q <= 2147483647.0 ? (u32)(s32)q : 0x80000000u;
}
template <int K, int E, Fn Nx = nullptr> static X86I_CALL void h_cvt(ARGS) {
  if constexpr (K == 0) {
    u64 v;
    if constexpr (E == EREG) v = c->mm[o->b];
    else v = ldt<u64>(MV, ea<E>(c, o));
    Vec& d = X(c, o->d);
    d.f[0] = (float)(s32)v;
    d.f[1] = (float)(s32)(v >> 32);
  }
  if constexpr (K == 1 || K == 2) {
    Vec v;
    if constexpr (E == EREG) v = X(c, o->b);
    else v.q[0] = ldt<u64>(MV, ea<E>(c, o));
    c->mm[o->d] = f2i(c, v.f[0], K == 1) | (u64)f2i(c, v.f[1], K == 1) << 32;
  }
  if constexpr (K == 3) X(c, o->d).f[0] = (float)(s32)rdm<4, E>(MV, ea<E>(c, o));
  if constexpr (K == 4 || K == 5) wg<4>(c, o->d, f2i(c, srcss<E>(MV), K == 4));
  NEXT;
}
template <Fn Nx = nullptr> static X86I_CALL void h_movmskps(ARGS) {
  const Vec& v = X(c, o->b);
  wg<4>(c, o->d, v.u[0] >> 31 | (v.u[1] >> 31) << 1 | (v.u[2] >> 31) << 2 | (v.u[3] >> 31) << 3);
  NEXT;
}
template <bool STORE, int E, Fn Nx = nullptr> static X86I_CALL void h_mxcsr(ARGS) {
  const u32 a = ea<E>(c, o);
  if constexpr (STORE) st<4>(MV, a, c->mxcsr);
  else c->mxcsr = ld<4>(MV, a);
  NEXT;
}

template <int K> INL u64 mmxop(u64 a64, u64 b64) {
  const uint8x8_t a = vcreate_u8(a64), b = vcreate_u8(b64);
#define R8(x) vget_lane_u64(vreinterpret_u64_u8(x), 0)
#define R16(x) vget_lane_u64(vreinterpret_u64_u16(x), 0)
#define R32(x) vget_lane_u64(vreinterpret_u64_u32(x), 0)
#define S16(x) vget_lane_u64(vreinterpret_u64_s16(x), 0)
#define S32(x) vget_lane_u64(vreinterpret_u64_s32(x), 0)
#define S8(x) vget_lane_u64(vreinterpret_u64_s8(x), 0)
  const uint16x4_t ah = vreinterpret_u16_u8(a), bh = vreinterpret_u16_u8(b);
  const uint32x2_t aw = vreinterpret_u32_u8(a), bw = vreinterpret_u32_u8(b);
  const int8x8_t as = vreinterpret_s8_u8(a), bs = vreinterpret_s8_u8(b);
  const int16x4_t ahs = vreinterpret_s16_u8(a), bhs = vreinterpret_s16_u8(b);
  const int32x2_t aws = vreinterpret_s32_u8(a), bws = vreinterpret_s32_u8(b);
  switch (K) {
    case 0x60: return R8(vzip1_u8(a, b));
    case 0x61: return R16(vzip1_u16(ah, bh));
    case 0x62: return R32(vzip1_u32(aw, bw));
    case 0x63: return S8(vqmovn_s16(vcombine_s16(ahs, bhs)));
    case 0x64: return R8(vcgt_s8(as, bs));
    case 0x65: return R16(vcgt_s16(ahs, bhs));
    case 0x66: return R32(vcgt_s32(aws, bws));
    case 0x67: return R8(vqmovun_s16(vcombine_s16(ahs, bhs)));
    case 0x68: return R8(vzip2_u8(a, b));
    case 0x69: return R16(vzip2_u16(ah, bh));
    case 0x6A: return R32(vzip2_u32(aw, bw));
    case 0x6B: return S16(vqmovn_s32(vcombine_s32(aws, bws)));
    case 0x74: return R8(vceq_u8(a, b));
    case 0x75: return R16(vceq_u16(ah, bh));
    case 0x76: return R32(vceq_u32(aw, bw));
    case 0xD1: return b64 > 15 ? 0 : R16(vshl_u16(ah, vdup_n_s16(-(s16)b64)));
    case 0xD2: return b64 > 31 ? 0 : R32(vshl_u32(aw, vdup_n_s32(-(s32)b64)));
    case 0xD3: return b64 > 63 ? 0 : a64 >> b64;
    case 0xD5: return S16(vmul_s16(ahs, bhs));
    case 0xD8: return R8(vqsub_u8(a, b));
    case 0xD9: return R16(vqsub_u16(ah, bh));
    case 0xDA: return R8(vmin_u8(a, b));
    case 0xDB: return a64 & b64;
    case 0xDC: return R8(vqadd_u8(a, b));
    case 0xDD: return R16(vqadd_u16(ah, bh));
    case 0xDE: return R8(vmax_u8(a, b));
    case 0xDF: return ~a64 & b64;
    case 0xE0: return R8(vrhadd_u8(a, b));
    case 0xE1: return S16(vshl_s16(ahs, vdup_n_s16(-(s16)(b64 > 15 ? 15 : b64))));
    case 0xE2: return S32(vshl_s32(aws, vdup_n_s32(-(s32)(b64 > 31 ? 31 : b64))));
    case 0xE3: return R16(vrhadd_u16(ah, bh));
    case 0xE4: return R16(vshrn_n_u32(vmull_u16(ah, bh), 16));
    case 0xE5: return S16(vshrn_n_s32(vmull_s16(ahs, bhs), 16));
    case 0xE8: return S8(vqsub_s8(as, bs));
    case 0xE9: return S16(vqsub_s16(ahs, bhs));
    case 0xEA: return S16(vmin_s16(ahs, bhs));
    case 0xEB: return a64 | b64;
    case 0xEC: return S8(vqadd_s8(as, bs));
    case 0xED: return S16(vqadd_s16(ahs, bhs));
    case 0xEE: return S16(vmax_s16(ahs, bhs));
    case 0xEF: return a64 ^ b64;
    case 0xF1: return b64 > 15 ? 0 : R16(vshl_u16(ah, vdup_n_s16((s16)b64)));
    case 0xF2: return b64 > 31 ? 0 : R32(vshl_u32(aw, vdup_n_s32((s32)b64)));
    case 0xF3: return b64 > 63 ? 0 : a64 << b64;
    case 0xF5: {
      const int32x4_t p = vmull_s16(ahs, bhs);
      return S32(vpadd_s32(vget_low_s32(p), vget_high_s32(p)));
    }
    case 0xF6: return vaddlv_u8(vabd_u8(a, b));
    case 0xF8: return R8(vsub_u8(a, b));
    case 0xF9: return R16(vsub_u16(ah, bh));
    case 0xFA: return R32(vsub_u32(aw, bw));
    case 0xFC: return R8(vadd_u8(a, b));
    case 0xFD: return R16(vadd_u16(ah, bh));
    case 0xFE: return R32(vadd_u32(aw, bw));
  }
  return a64;
}
template <int K, int E, Fn Nx = nullptr> static X86I_CALL void h_mmx(ARGS) {
  u64 b;
  if constexpr (E == EREG) b = c->mm[o->b];
  else b = (K == 0x60 || K == 0x61 || K == 0x62) ? ld<4>(MV, ea<E>(c, o)) : ldt<u64>(MV, ea<E>(c, o));
  c->mm[o->d] = mmxop<K>(c->mm[o->d], b);
  NEXT;
}
template <int K, Fn Nx = nullptr> static X86I_CALL void h_mmxi(ARGS) {
  c->mm[o->b] = mmxop<K>(c->mm[o->b], o->imm);
  NEXT;
}
template <int K, int E, Fn Nx = nullptr> static X86I_CALL void h_mmov(ARGS) {
  if constexpr (K == 0) c->mm[o->d] = rdm<4, E>(MV, ea<E>(c, o));
  if constexpr (K == 1) wrm<4, E>(MV, ea<E>(c, o), (u32)c->mm[o->d]);
  if constexpr (K == 2) {
    if constexpr (E == EREG) c->mm[o->d] = c->mm[o->b];
    else c->mm[o->d] = ldt<u64>(MV, ea<E>(c, o));
  }
  if constexpr (K == 3) {
    if constexpr (E == EREG) c->mm[o->b] = c->mm[o->d];
    else stt<u64>(MV, ea<E>(c, o), c->mm[o->d]);
  }
  if constexpr (K == 4) {
    u64 v;
    if constexpr (E == EREG) v = c->mm[o->b];
    else v = ldt<u64>(MV, ea<E>(c, o));
    u64 r = 0;
    for (int i = 0; i < 4; i++) r |= ((v >> (16 * ((o->imm >> (2 * i)) & 3))) & 0xFFFF) << (16 * i);
    c->mm[o->d] = r;
  }
  if constexpr (K == 5) {
    const u32 v = rdm<2, E>(MV, ea<E>(c, o)), sh = 16 * (o->imm & 3);
    c->mm[o->d] = (c->mm[o->d] & ~(0xFFFFull << sh)) | (u64)v << sh;
  }
  if constexpr (K == 6) wg<4>(c, o->d, (u32)(c->mm[o->b] >> (16 * (o->imm & 3))) & 0xFFFF);
  if constexpr (K == 7) {
    u32 r = 0;
    for (int i = 0; i < 8; i++) r |= (u32)((c->mm[o->b] >> (8 * i + 7)) & 1) << i;
    wg<4>(c, o->d, r);
  }
  if constexpr (K == 8)
    for (int i = 0; i < 8; i++)
      if ((c->mm[o->b] >> (8 * i + 7)) & 1) st<1>(MV, c->r[7] + i, (u32)(c->mm[o->d] >> (8 * i)) & 0xFF);
  NEXT;
}
