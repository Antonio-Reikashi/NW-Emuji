#ifndef XENIA_CPU_BACKEND_INTERP_INTERP_OPS_H_
#define XENIA_CPU_BACKEND_INTERP_INTERP_OPS_H_

#include <cmath>
#include <cstring>
#include <type_traits>
#include <unordered_map>

#include "interp.h"

namespace xe {
namespace cpu {
namespace backend {
namespace interp {

extern uint8_t* g_membase;
extern bool g_remap;
extern std::atomic<uint64_t> g_executed;

#ifdef INTERP_COUNT
struct ThreadCounts {
  uint64_t records = 0;
  uint64_t guest = 0;
  std::unordered_map<const void*, uint64_t>* hist = nullptr;
  std::unordered_map<const void*, std::unordered_map<const void*, uint64_t>>* pairs = nullptr;
  const void* last = nullptr;
  uint64_t range_records = 0, range_guest = 0;
  std::unordered_map<uint64_t, uint64_t>* range_blocks = nullptr;
};
extern bool g_profile_range;
extern bool g_profile_fn;
extern const Rec* volatile g_profile_fn_lo;
extern const Rec* volatile g_profile_fn_hi;
ThreadCounts* RegisterThreadCounts();
inline ThreadCounts& Counts() {
  static thread_local ThreadCounts* t = RegisterThreadCounts();
  return *t;
}
#define COUNT()                                                   \
  do {                                                            \
    ThreadCounts& counts_ = Counts();                             \
    ++counts_.records;                                            \
    if (counts_.hist && (!g_profile_range ||                      \
                         (Ld<int32_t>(c, kSlotProfileDepth) > 0 &&  \
                          (++counts_.range_records, true))) &&      \
        (!g_profile_fn || (r >= g_profile_fn_lo && r < g_profile_fn_hi))) [[unlikely]] { \
      const void* h_ = reinterpret_cast<const void*>(r->h);       \
      ++(*counts_.hist)[h_];                                      \
      if (counts_.pairs) ++(*counts_.pairs)[counts_.last][h_];    \
      counts_.last = h_;                                          \
    }                                                             \
  } while (0)
#else
#define COUNT() (void)0
#endif

constexpr Handler kNext = nullptr;
#define NEXT()                                         \
  do {                                                 \
    if constexpr (kNext != nullptr) {                  \
      [[clang::musttail]] return kNext(r + 1, c, m);   \
    } else {                                           \
      [[clang::musttail]] return r[1].h(r + 1, c, m);  \
    }                                                  \
  } while (0)
#define JUMP(t)                                \
  do {                                         \
    const Rec* t_ = (t);                       \
    [[clang::musttail]] return t_->h(t_, c, m);\
  } while (0)

template <typename T>
inline T Ld(const uint8_t* c, int32_t o) {
  T v;
  std::memcpy(&v, c + o, sizeof(T));
  return v;
}
template <typename T>
inline void St(uint8_t* c, int32_t o, T v) {
  std::memcpy(c + o, &v, sizeof(T));
}

enum FpMode : uint8_t { kFpUnknown = 0, kFpScalar = 1, kFpVector = 2 };
inline void WriteFpcr(uint64_t v) { asm volatile("msr fpcr, %0" : : "r"(v) : "memory"); }
inline uint64_t ReadFpcr() {
  uint64_t v;
  asm volatile("mrs %0, fpcr" : "=r"(v) : : "memory");
  return v;
}
inline void EnsureScalarFp(uint8_t* c) {
  if (c[kSlotFpMode] != kFpScalar) [[unlikely]] {
    WriteFpcr(Ld<uint32_t>(c, kSlotFpScalarFpcr));
    c[kSlotFpMode] = kFpScalar;
  }
}
inline void EnsureVectorFp(uint8_t* c) {
  if (c[kSlotFpMode] != kFpVector) [[unlikely]] {
    WriteFpcr(Ld<uint32_t>(c, kSlotFpVectorFpcr));
    c[kSlotFpMode] = kFpVector;
  }
}

inline uint8_t* Host(uint8_t* m, uint32_t a) {
  const uint32_t shift = (((a >> 29) + 1) & 8) << 9;
  return m + uint32_t(a + shift);
}

enum Kind { kRR = 0, kRI = 1, kIR = 2 };

template <typename T>
inline T Imm(const Rec* r) {
  T v;
  uint64_t bits = r->imm;
  std::memcpy(&v, &bits, sizeof(T));
  return v;
}
template <typename T, int K>
inline T SrcA(const Rec* r, const uint8_t* c) {
  return K == kIR ? Imm<T>(r) : Ld<T>(c, r->a);
}
template <typename T, int K>
inline T SrcB(const Rec* r, const uint8_t* c) {
  return K == kRI ? Imm<T>(r) : Ld<T>(c, r->b);
}

template <typename T>
inline T ByteSwap(T v) {
  if constexpr (sizeof(T) == 1) {
    return v;
  } else if constexpr (sizeof(T) == 2) {
    uint16_t u;
    std::memcpy(&u, &v, 2);
    u = __builtin_bswap16(u);
    std::memcpy(&v, &u, 2);
    return v;
  } else if constexpr (sizeof(T) == 4) {
    uint32_t u;
    std::memcpy(&u, &v, 4);
    u = __builtin_bswap32(u);
    std::memcpy(&v, &u, 4);
    return v;
  } else {
    uint64_t u;
    std::memcpy(&u, &v, 8);
    u = __builtin_bswap64(u);
    std::memcpy(&v, &u, 8);
    return v;
  }
}

template <typename T>
using U = std::make_unsigned_t<T>;
template <typename T>
using S = std::make_signed_t<T>;

enum BinOp {
  kAdd, kSub, kMul, kAnd, kOr, kXor, kAndNot, kShl, kShr, kSha, kRotl,
  kMulHiS, kMulHiU, kDivS, kDivU,
  kFAdd, kFSub, kFMul, kFDiv, kFMax, kFMin, kMaxS, kMinS,
};

template <typename T>
inline T Quiet(T v) {
  if constexpr (sizeof(T) == 8) {
    uint64_t u;
    std::memcpy(&u, &v, 8);
    u |= 1ull << 51;
    std::memcpy(&v, &u, 8);
  } else {
    uint32_t u;
    std::memcpy(&u, &v, 4);
    u |= 1u << 22;
    std::memcpy(&v, &u, 4);
  }
  return v;
}
template <typename T>
inline T PpcNan(T result, T a, T b) {
  if (result == result) [[likely]] return result;
  if (a != a) return Quiet(a);
  if (b != b) return Quiet(b);
  return result;
}

template <typename T, int OP>
inline T Bin(T a, T b) {
  if constexpr (std::is_floating_point_v<T>) {
    if constexpr (OP == kFAdd) return PpcNan(a + b, a, b);
    if constexpr (OP == kFSub) return PpcNan(a - b, a, b);
    if constexpr (OP == kFMul) return PpcNan(a * b, a, b);
    if constexpr (OP == kFDiv) return PpcNan(a / b, a, b);
    if constexpr (OP == kFMax) return std::fmax(a, b);
    if constexpr (OP == kFMin) return std::fmin(a, b);
    return a;
  } else if constexpr (OP == kMaxS) {
    return S<T>(a) > S<T>(b) ? a : b;
  } else if constexpr (OP == kMinS) {
    return S<T>(a) < S<T>(b) ? a : b;
  } else {
    using UT = U<T>;
    using ST = S<T>;
    constexpr unsigned W = sizeof(T) * 8;
    const UT ua = UT(a), ub = UT(b);
    if constexpr (OP == kAdd) return T(UT(ua + ub));
    if constexpr (OP == kSub) return T(UT(ua - ub));
    if constexpr (OP == kMul) return T(UT(ua * ub));
    if constexpr (OP == kAnd) return T(ua & ub);
    if constexpr (OP == kOr) return T(ua | ub);
    if constexpr (OP == kXor) return T(ua ^ ub);
    if constexpr (OP == kAndNot) return T(ua & UT(~ub));
    if constexpr (OP == kShl) return T(UT(ua << (unsigned(b) & (W - 1))));
    if constexpr (OP == kShr) return T(UT(ua >> (unsigned(b) & (W - 1))));
    if constexpr (OP == kSha) return T(ST(ST(a) >> (unsigned(b) & (W - 1))));
    if constexpr (OP == kRotl) {
      const unsigned n = unsigned(b) & (W - 1);
      return n ? T(UT((ua << n) | (ua >> (W - n)))) : a;
    }
    if constexpr (OP == kMulHiS) {
      if constexpr (W == 64) {
        return T(uint64_t((__int128(int64_t(a)) * __int128(int64_t(b))) >> 64));
      } else {
        return T(UT((int64_t(ST(a)) * int64_t(ST(b))) >> W));
      }
    }
    if constexpr (OP == kMulHiU) {
      if constexpr (W == 64) {
        return T(uint64_t((unsigned __int128)uint64_t(a) * uint64_t(b) >> 64));
      } else {
        return T(UT((uint64_t(ua) * uint64_t(ub)) >> W));
      }
    }
    if constexpr (OP == kDivS) {
      if (ST(b) == 0) return T(0);
      if (ST(b) == ST(-1)) return T(UT(UT(0) - ua));
      return T(ST(a) / ST(b));
    }
    if constexpr (OP == kDivU) {
      if (ub == 0) return T(0);
      return T(ua / ub);
    }
    return a;
  }
}

inline bool OutOfSingleRange(double x) {
  const double a = std::fabs(x);
  return x != 0 && a == a && a != INFINITY && (a < 0x1p-149 || a >= 0x1p128);
}
inline bool InfOrNan(double x) { return !(std::fabs(x) < INFINITY); }
inline bool SingleRangeQuirk(std::initializer_list<double> ops) {
  bool out = false;
  for (double x : ops) {
    if (InfOrNan(x)) return false;
    out |= OutOfSingleRange(x);
  }
  return out;
}
inline double DefaultNan() {
  uint64_t u = 0x7FF8000000000000ull;
  double d;
  std::memcpy(&d, &u, 8);
  return d;
}

INTERP_CC inline void HSingleRangeQuirk(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  St<uint8_t>(c, r->d, SingleRangeQuirk({Ld<double>(c, r->a), Ld<double>(c, r->b), Ld<double>(c, r->e)}));
  NEXT();
}

template <int OP, int K, Handler kNext = nullptr>
INTERP_CC void HFBinSR(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureScalarFp(c);
  const double a = SrcA<double, K>(r, c), b = SrcB<double, K>(r, c);
  St<double>(c, r->d, SingleRangeQuirk({a, b}) ? DefaultNan() : Bin<double, OP>(a, b));
  NEXT();
}

template <typename T, int OP, int K, Handler kNext = nullptr>
INTERP_CC void HBin(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  if constexpr (std::is_floating_point_v<T>) EnsureScalarFp(c);
  St<T>(c, r->d, Bin<T, OP>(SrcA<T, K>(r, c), SrcB<T, K>(r, c)));
  NEXT();
}

template <typename T, int OP, int K, Handler kNext = nullptr>
INTERP_CC void HShift(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const T a = K == kIR ? Imm<T>(r) : Ld<T>(c, r->a);
  const T b = T(K == kRI ? uint8_t(r->imm) : Ld<uint8_t>(c, r->b));
  St<T>(c, r->d, Bin<T, OP>(a, b));
  NEXT();
}

enum CmpOp { kEq, kNe, kSlt, kSle, kSgt, kSge, kUlt, kUle, kUgt, kUge };

template <typename T, int CMP>
inline bool Cmp(T a, T b) {
  if constexpr (std::is_floating_point_v<T>) {
    if constexpr (CMP == kEq) return a == b;
    if constexpr (CMP == kNe) return a != b;
    if constexpr (CMP == kSlt || CMP == kUlt) return a < b;
    if constexpr (CMP == kSle || CMP == kUle) return a <= b;
    if constexpr (CMP == kSgt || CMP == kUgt) return a > b;
    if constexpr (CMP == kSge || CMP == kUge) return a >= b;
  } else {
    using ST = S<T>;
    using UT = U<T>;
    if constexpr (CMP == kEq) return a == b;
    if constexpr (CMP == kNe) return a != b;
    if constexpr (CMP == kSlt) return ST(a) < ST(b);
    if constexpr (CMP == kSle) return ST(a) <= ST(b);
    if constexpr (CMP == kSgt) return ST(a) > ST(b);
    if constexpr (CMP == kSge) return ST(a) >= ST(b);
    if constexpr (CMP == kUlt) return UT(a) < UT(b);
    if constexpr (CMP == kUle) return UT(a) <= UT(b);
    if constexpr (CMP == kUgt) return UT(a) > UT(b);
    if constexpr (CMP == kUge) return UT(a) >= UT(b);
  }
  return false;
}

template <typename T, int CMP, int K, Handler kNext = nullptr>
INTERP_CC void HCmp(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  if constexpr (std::is_floating_point_v<T>) EnsureScalarFp(c);
  St<uint8_t>(c, r->d, Cmp<T, CMP>(SrcA<T, K>(r, c), SrcB<T, K>(r, c)));
  NEXT();
}
template <typename T, int CMP, int K, Handler kNext = nullptr>
INTERP_CC void HCmpSo(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  if constexpr (std::is_floating_point_v<T>) EnsureScalarFp(c);
  St<uint8_t>(c, r->d, Cmp<T, CMP>(SrcA<T, K>(r, c), SrcB<T, K>(r, c)));
  St<uint8_t>(c, r->e, Ld<uint8_t>(c, int32_t(offsetof(ppc::PPCContext, xer_so))));
  NEXT();
}

template <typename T, int CMP, int K, bool WHEN, Handler kNext = nullptr>
INTERP_CC void HCmpBr(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  if constexpr (std::is_floating_point_v<T>) EnsureScalarFp(c);
  if (Cmp<T, CMP>(SrcA<T, K>(r, c), SrcB<T, K>(r, c)) == WHEN) {
    JUMP(r->BranchTarget());
  }
  NEXT();
}

template <typename T, int K, bool UNSIGNED, Handler kNext = nullptr>
INTERP_CC void HCrField(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const T a = SrcA<T, K>(r, c), b = SrcB<T, K>(r, c);
  uint8_t f[4];
  if constexpr (UNSIGNED) {
    f[0] = U<T>(a) < U<T>(b);
    f[1] = U<T>(a) > U<T>(b);
  } else {
    f[0] = S<T>(a) < S<T>(b);
    f[1] = S<T>(a) > S<T>(b);
  }
  f[2] = a == b;
  if (r->e != INT32_MIN) {
    f[3] = Ld<uint8_t>(c, r->e);
    std::memcpy(c + r->d, f, 4);
  } else {
    std::memcpy(c + r->d, f, 3);
  }
  NEXT();
}

template <typename T, int K, Handler kNext = nullptr>
INTERP_CC void HMov(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  St<T>(c, r->d, K == kIR ? Imm<T>(r) : Ld<T>(c, r->a));
  NEXT();
}

template <typename From, typename To, Handler kNext = nullptr>
INTERP_CC void HZext(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  St<To>(c, r->d, To(U<From>(Ld<From>(c, r->a))));
  NEXT();
}
template <typename From, typename To, Handler kNext = nullptr>
INTERP_CC void HSext(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  St<To>(c, r->d, To(S<To>(S<From>(Ld<From>(c, r->a)))));
  NEXT();
}

template <typename T, Handler kNext = nullptr>
INTERP_CC void HNot(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  St<T>(c, r->d, T(~U<T>(Ld<T>(c, r->a))));
  NEXT();
}
template <typename T, Handler kNext = nullptr>
INTERP_CC void HNeg(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  if constexpr (std::is_floating_point_v<T>) {
    St<T>(c, r->d, -Ld<T>(c, r->a));
  } else {
    St<T>(c, r->d, T(U<T>(0) - U<T>(Ld<T>(c, r->a))));
  }
  NEXT();
}
template <typename T>
INTERP_CC void HByteSwap(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  St<T>(c, r->d, ByteSwap(Ld<T>(c, r->a)));
  NEXT();
}
template <typename T, Handler kNext = nullptr>
INTERP_CC void HCntlz(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const U<T> v = U<T>(Ld<T>(c, r->a));
  constexpr int W = sizeof(T) * 8;
  int n;
  if constexpr (W == 64) {
    n = v ? __builtin_clzll(v) : 64;
  } else {
    n = v ? __builtin_clz(uint32_t(v)) - (32 - W) : W;
  }
  St<uint8_t>(c, r->d, uint8_t(n));
  NEXT();
}

template <typename T, typename C, Handler kNext = nullptr>
INTERP_CC void HSelect(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const bool cond = Ld<C>(c, r->a) != 0;
  T v;
  const int32_t off = cond ? r->b : r->e;
  if (off == INT32_MIN) {
    const RecordPair pair = r->Pair();
    const uint64_t bits = cond ? pair.lo : pair.hi;
    std::memcpy(&v, &bits, sizeof(T));
  } else {
    v = Ld<T>(c, off);
  }
  St<T>(c, r->d, v);
  NEXT();
}

template <typename T, int K>
INTERP_CC void HAddCarry(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const U<T> a = U<T>(SrcA<T, K>(r, c)), b = U<T>(SrcB<T, K>(r, c));
#if INTERP_REC32
  const U<T> carry = r->e <= INT32_MIN + 1 ? U<T>(r->e & 1) : U<T>(Ld<uint8_t>(c, r->e));
#else
  const U<T> carry = r->e == INT32_MIN ? U<T>(r->aux & 1) : U<T>(Ld<uint8_t>(c, r->e));
#endif
  St<T>(c, r->d, T(U<T>(a + b + carry)));
  NEXT();
}

enum OffKind { kNoOff = 0, kImmOff = 1, kRegOff = 2 };
template <int OFF>
inline uint32_t Addr(const Rec* r, const uint8_t* c) {
  uint32_t a = Ld<uint32_t>(c, r->a);
  if constexpr (OFF == kImmOff) a += r->Immediate32();
  if constexpr (OFF == kRegOff) a += Ld<uint32_t>(c, r->b);
  return a;
}
template <typename T, bool SWAP, int OFF, Handler kNext = nullptr>
INTERP_CC void HLoad(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  T v;
  std::memcpy(&v, Host(m, Addr<OFF>(r, c)), sizeof(T));
  if constexpr (SWAP) v = ByteSwap(v);
  St<T>(c, r->d, v);
  NEXT();
}
template <Handler kNext = nullptr>
INTERP_CC void HLoadRun(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t a = Addr<kImmOff>(r, c);
  for (int32_t k = 0; k < r->e; ++k) {
    uint64_t v;
    std::memcpy(&v, Host(m, a + 8 * uint32_t(k)), 8);
    St<uint64_t>(c, r->d + 8 * k, ByteSwap(v));
  }
  NEXT();
}
template <Handler kNext = nullptr>
INTERP_CC void HStoreRun(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t a = Addr<kImmOff>(r, c);
  for (int32_t k = 0; k < r->d; ++k) {
    const uint64_t v = ByteSwap(Ld<uint64_t>(c, r->e + 8 * k));
    std::memcpy(Host(m, a + 8 * uint32_t(k)), &v, 8);
  }
  NEXT();
}
template <typename T, bool SWAP, int OFF, typename To, bool SIGN, Handler kNext = nullptr>
INTERP_CC void HLoadX(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  T v;
  std::memcpy(&v, Host(m, Addr<OFF>(r, c)), sizeof(T));
  if constexpr (SWAP) v = ByteSwap(v);
  if constexpr (SIGN) {
    St<To>(c, r->d, To(S<To>(S<T>(v))));
  } else {
    St<To>(c, r->d, To(v));
  }
  NEXT();
}
template <typename T, bool SWAP, int OFF, bool VIMM, Handler kNext = nullptr>
INTERP_CC void HStore(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  T v = VIMM ? Imm<T>(r) : Ld<T>(c, r->e);
  if constexpr (SWAP) v = ByteSwap(v);
  std::memcpy(Host(m, Addr<OFF>(r, c)), &v, sizeof(T));
  NEXT();
}

template <typename T, Handler kNext = nullptr>
INTERP_CC void HIsNan(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const T v = Ld<T>(c, r->a);
  St<uint8_t>(c, r->d, v != v);
  NEXT();
}

template <Handler kNext = nullptr>
INTERP_CC void HUnpackSingle(const Rec* r, uint8_t* c, uint8_t* m);
template <Handler kNext = nullptr>
INTERP_CC void HPackSingle(const Rec* r, uint8_t* c, uint8_t* m);
template <Handler kNext = nullptr>
INTERP_CC void HToSingle(const Rec* r, uint8_t* c, uint8_t* m);
template <Handler kNext = nullptr>
INTERP_CC void HToSingleKeepNan(const Rec* r, uint8_t* c, uint8_t* m);

}
}
}
}

#endif
