#ifndef XENIA_CPU_BACKEND_INTERP_INTERP_VEC_H_
#define XENIA_CPU_BACKEND_INTERP_INTERP_VEC_H_

#include <arm_neon.h>

#include "interp_estimates.h"
#include "xenia/cpu/hir/opcodes.h"
#include "xenia/cpu/ppc/ppc_context.h"
#include "xenia/cpu/ppc/ppc_estimates.h"

namespace xe {
namespace cpu {
namespace backend {
namespace interp {

inline uint8x16_t LdV(const uint8_t* c, int32_t o) { return vld1q_u8(c + o); }
inline void StV(uint8_t* c, int32_t o, uint8x16_t v) { vst1q_u8(c + o, v); }
inline uint8x16_t ImmV(const Rec* r) {
  const RecordPair pair = r->Pair();
  uint64x2_t v = {pair.lo, pair.hi};
  return vreinterpretq_u8_u64(v);
}
template <int K>
inline uint8x16_t VA(const Rec* r, const uint8_t* c) {
  return K == kIR ? ImmV(r) : LdV(c, r->a);
}
template <int K>
inline uint8x16_t VB(const Rec* r, const uint8_t* c) {
  return K == kRI ? ImmV(r) : LdV(c, r->b);
}
inline uint8x16_t Rev32(uint8x16_t v) { return vrev32q_u8(v); }

template <int K, Handler kNext = nullptr>
INTERP_CC void HVMov(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  StV(c, r->d, K == kIR ? ImmV(r) : LdV(c, r->a));
  NEXT();
}

template <bool SWAP, int OFF>
INTERP_CC void HVLoad(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  uint8x16_t v = vld1q_u8(Host(m, Addr<OFF>(r, c)));
  if constexpr (SWAP) v = Rev32(v);
  StV(c, r->d, v);
  NEXT();
}
template <bool SWAP, int OFF, Handler kNext = nullptr>
INTERP_CC void HVStore(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  uint8x16_t v = LdV(c, r->e);
  if constexpr (SWAP) v = Rev32(v);
  vst1q_u8(Host(m, Addr<OFF>(r, c)), v);
  NEXT();
}

inline uint8_t* BlockOf(uint8_t* m, uint32_t addr) {
  uint8_t* h = Host(m, addr);
  return reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(h) & ~uintptr_t(15));
}
template <Handler kNext = nullptr>
INTERP_CC inline void HLvl(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t addr = Ld<uint32_t>(c, r->a);
  const uint8x16_t block = vld1q_u8(BlockOf(m, addr));
  static const uint8x16_t base = {3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12};
  const uint8x16_t ctrl = vaddq_u8(base, vdupq_n_u8(uint8_t(addr & 15)));
  StV(c, r->d, vqtbl1q_u8(block, ctrl));
  NEXT();
}
template <Handler kNext = nullptr>
INTERP_CC inline void HLvr(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t addr = Ld<uint32_t>(c, r->a);
  const uint32_t o = addr & 15;
  if (!o) {
    StV(c, r->d, vdupq_n_u8(0));
    NEXT();
  }
  static const uint8x16_t base = {3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12};
  const auto indices = vsubq_u8(base, vdupq_n_u8(uint8_t(16 - o)));
  StV(c, r->d, vqtbl1q_u8(vld1q_u8(BlockOf(m, addr)), indices));
  NEXT();
}
template <Handler kNext = nullptr>
INTERP_CC void HStvl(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t addr = Ld<uint32_t>(c, r->a);
  uint8_t src[16];
  vst1q_u8(src, Rev32(LdV(c, r->e)));
  std::memcpy(Host(m, addr), src, 16 - (addr & 15));
  NEXT();
}
template <Handler kNext = nullptr>
INTERP_CC void HStvr(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t addr = Ld<uint32_t>(c, r->a);
  const uint32_t o = addr & 15;
  if (o) {
    uint8_t src[16];
    vst1q_u8(src, Rev32(LdV(c, r->e)));
    std::memcpy(BlockOf(m, addr), src + 16 - o, o);
  }
  NEXT();
}

template <bool RIGHT, Handler kNext = nullptr>
INTERP_CC void HLoadVectorShift(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  static const uint8x16_t shl = {3, 2, 1, 0, 7, 6, 5, 4, 11, 10, 9, 8, 15, 14, 13, 12};
  static const uint8x16_t shr = {19, 18, 17, 16, 23, 22, 21, 20, 27, 26, 25, 24, 31, 30, 29, 28};
  const uint8_t s = r->a == INT32_MIN ? uint8_t(r->imm) : Ld<uint8_t>(c, r->a);
  StV(c, r->d, RIGHT ? vsubq_u8(shr, vdupq_n_u8(s)) : vaddq_u8(shl, vdupq_n_u8(s)));
  NEXT();
}

template <typename T>
INTERP_CC void HExtract(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t idx = r->b == INT32_MIN ? uint32_t(r->imm) : Ld<uint8_t>(c, r->b);
  const uint32_t byte = ((idx * sizeof(T)) & 15) ^ (4 - sizeof(T));
  T out;
  std::memcpy(&out, c + r->a + byte, sizeof(T));
  St<T>(c, r->d, out);
  NEXT();
}
template <typename T>
INTERP_CC void HInsert(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  uint8_t v[16];
  vst1q_u8(v, LdV(c, r->a));
  const uint32_t idx = uint32_t(r->imm);
  const T part = r->e == INT32_MIN ? T(r->Immediate32()) : Ld<T>(c, r->e);
  if constexpr (sizeof(T) == 1) {
    v[(idx ^ 3) & 15] = part;
  } else if constexpr (sizeof(T) == 2) {
    std::memcpy(v + 2 * ((idx & 7) ^ 1), &part, 2);
  } else {
    std::memcpy(v + 4 * (idx & 3), &part, 4);
  }
  StV(c, r->d, vld1q_u8(v));
  NEXT();
}
template <typename T, Handler kNext = nullptr>
INTERP_CC void HSplat(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const T s = r->a == INT32_MIN ? Imm<T>(r) : Ld<T>(c, r->a);
  if constexpr (sizeof(T) == 1) {
    StV(c, r->d, vdupq_n_u8(uint8_t(s)));
  } else if constexpr (sizeof(T) == 2) {
    StV(c, r->d, vreinterpretq_u8_u16(vdupq_n_u16(uint16_t(s))));
  } else {
    uint32_t u;
    std::memcpy(&u, &s, 4);
    StV(c, r->d, vreinterpretq_u8_u32(vdupq_n_u32(u)));
  }
  NEXT();
}
inline void PermuteBytes(uint8_t* c, int32_t dst, uint8x16_t control,
                         int32_t left, int32_t right) {
  const auto ctrl = vandq_u8(control, vdupq_n_u8(0x1F));
  uint8x16x2_t t;
  t.val[0] = LdV(c, left);
  t.val[1] = LdV(c, right);
  StV(c, dst, vqtbl2q_u8(t, veorq_u8(ctrl, vdupq_n_u8(3))));
}
template <Handler kNext = nullptr>
INTERP_CC inline void HPermuteBytes(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  PermuteBytes(c, r->d, r->a == INT32_MIN ? ImmV(r) : LdV(c, r->a), r->b, r->e);
  NEXT();
}
template <Handler kNext = nullptr>
INTERP_CC inline void HPermuteTable(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  uint8x16x2_t t;
  t.val[0] = LdV(c, r->b);
  t.val[1] = LdV(c, r->e);
  StV(c, r->d, vqtbl2q_u8(t, ImmV(r)));
  NEXT();
}
template <Handler kNext = nullptr>
INTERP_CC void HBroadcastWord(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t word = Ld<uint32_t>(c, r->a);
  StV(c, r->d, vreinterpretq_u8_u32(vdupq_n_u32(word)));
  NEXT();
}
template <Handler kNext = nullptr>
INTERP_CC void HSwizzle(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  StV(c, r->d, vqtbl1q_u8(LdV(c, r->a), ImmV(r)));
  NEXT();
}
INTERP_CC inline void HVSelectScalar(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  StV(c, r->d, Ld<uint8_t>(c, r->a) ? LdV(c, r->b) : LdV(c, r->e));
  NEXT();
}
template <Handler kNext = nullptr>
INTERP_CC inline void HVSelect(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  StV(c, r->d, vbslq_u8(LdV(c, r->a), LdV(c, r->e), LdV(c, r->b)));
  NEXT();
}

enum VBitOp { kVAnd, kVOr, kVXor, kVAndNot };
template <int OP, int K, Handler kNext = nullptr>
INTERP_CC void HVBit(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint8x16_t a = VA<K>(r, c), b = VB<K>(r, c);
  uint8x16_t v;
  if constexpr (OP == kVAnd) v = vandq_u8(a, b);
  if constexpr (OP == kVOr) v = vorrq_u8(a, b);
  if constexpr (OP == kVXor) v = veorq_u8(a, b);
  if constexpr (OP == kVAndNot) v = vbicq_u8(a, b);
  StV(c, r->d, v);
  NEXT();
}
INTERP_CC inline void HVNot(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  StV(c, r->d, vmvnq_u8(LdV(c, r->a)));
  NEXT();
}
template <Handler kNext = nullptr>
INTERP_CC void HVByteSwap(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  StV(c, r->d, Rev32(LdV(c, r->a)));
  NEXT();
}
INTERP_CC inline void HVAllSet(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  St<uint8_t>(c, r->d, vminvq_u32(vreinterpretq_u32_u8(LdV(c, r->a))) == 0xFFFFFFFFu);
  NEXT();
}
template <bool ANY>
INTERP_CC void HVNoneSet(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const bool any = vmaxvq_u32(vreinterpretq_u32_u8(LdV(c, r->a))) != 0;
  St<uint8_t>(c, r->d, ANY ? any : !any);
  NEXT();
}

enum VIntOp {
  kViAdd, kViSub, kViAddSatS, kViAddSatU, kViSubSatS, kViSubSatU,
  kViMaxS, kViMaxU, kViMinS, kViMinU, kViAvgS, kViAvgU,
  kViEq, kViGtS, kViGeS, kViGtU, kViGeU,
  kViShl, kViShr, kViSha, kViRotl,
};
template <int W, int OP>
inline uint8x16_t VInt(uint8x16_t a8, uint8x16_t b8) {
  if constexpr (W == 8) {
    const uint8x16_t a = a8, b = b8;
    const int8x16_t sa = vreinterpretq_s8_u8(a), sb = vreinterpretq_s8_u8(b);
    if constexpr (OP == kViAdd) return vaddq_u8(a, b);
    if constexpr (OP == kViSub) return vsubq_u8(a, b);
    if constexpr (OP == kViAddSatS) return vreinterpretq_u8_s8(vqaddq_s8(sa, sb));
    if constexpr (OP == kViAddSatU) return vqaddq_u8(a, b);
    if constexpr (OP == kViSubSatS) return vreinterpretq_u8_s8(vqsubq_s8(sa, sb));
    if constexpr (OP == kViSubSatU) return vqsubq_u8(a, b);
    if constexpr (OP == kViMaxS) return vreinterpretq_u8_s8(vmaxq_s8(sa, sb));
    if constexpr (OP == kViMaxU) return vmaxq_u8(a, b);
    if constexpr (OP == kViMinS) return vreinterpretq_u8_s8(vminq_s8(sa, sb));
    if constexpr (OP == kViMinU) return vminq_u8(a, b);
    if constexpr (OP == kViAvgS) return vreinterpretq_u8_s8(vrhaddq_s8(sa, sb));
    if constexpr (OP == kViAvgU) return vrhaddq_u8(a, b);
    if constexpr (OP == kViEq) return vceqq_u8(a, b);
    if constexpr (OP == kViGtS) return vcgtq_s8(sa, sb);
    if constexpr (OP == kViGeS) return vcgeq_s8(sa, sb);
    if constexpr (OP == kViGtU) return vcgtq_u8(a, b);
    if constexpr (OP == kViGeU) return vcgeq_u8(a, b);
    const int8x16_t n = vreinterpretq_s8_u8(vandq_u8(b, vdupq_n_u8(7)));
    if constexpr (OP == kViShl) return vshlq_u8(a, n);
    if constexpr (OP == kViShr) return vshlq_u8(a, vnegq_s8(n));
    if constexpr (OP == kViSha) return vreinterpretq_u8_s8(vshlq_s8(sa, vnegq_s8(n)));
    if constexpr (OP == kViRotl)
      return vorrq_u8(vshlq_u8(a, n), vshlq_u8(a, vnegq_s8(vsubq_s8(vdupq_n_s8(8), n))));
  } else if constexpr (W == 16) {
    const uint16x8_t a = vreinterpretq_u16_u8(a8), b = vreinterpretq_u16_u8(b8);
    const int16x8_t sa = vreinterpretq_s16_u16(a), sb = vreinterpretq_s16_u16(b);
    if constexpr (OP == kViAdd) return vreinterpretq_u8_u16(vaddq_u16(a, b));
    if constexpr (OP == kViSub) return vreinterpretq_u8_u16(vsubq_u16(a, b));
    if constexpr (OP == kViAddSatS) return vreinterpretq_u8_s16(vqaddq_s16(sa, sb));
    if constexpr (OP == kViAddSatU) return vreinterpretq_u8_u16(vqaddq_u16(a, b));
    if constexpr (OP == kViSubSatS) return vreinterpretq_u8_s16(vqsubq_s16(sa, sb));
    if constexpr (OP == kViSubSatU) return vreinterpretq_u8_u16(vqsubq_u16(a, b));
    if constexpr (OP == kViMaxS) return vreinterpretq_u8_s16(vmaxq_s16(sa, sb));
    if constexpr (OP == kViMaxU) return vreinterpretq_u8_u16(vmaxq_u16(a, b));
    if constexpr (OP == kViMinS) return vreinterpretq_u8_s16(vminq_s16(sa, sb));
    if constexpr (OP == kViMinU) return vreinterpretq_u8_u16(vminq_u16(a, b));
    if constexpr (OP == kViAvgS) return vreinterpretq_u8_s16(vrhaddq_s16(sa, sb));
    if constexpr (OP == kViAvgU) return vreinterpretq_u8_u16(vrhaddq_u16(a, b));
    if constexpr (OP == kViEq) return vreinterpretq_u8_u16(vceqq_u16(a, b));
    if constexpr (OP == kViGtS) return vreinterpretq_u8_u16(vcgtq_s16(sa, sb));
    if constexpr (OP == kViGeS) return vreinterpretq_u8_u16(vcgeq_s16(sa, sb));
    if constexpr (OP == kViGtU) return vreinterpretq_u8_u16(vcgtq_u16(a, b));
    if constexpr (OP == kViGeU) return vreinterpretq_u8_u16(vcgeq_u16(a, b));
    const int16x8_t n = vreinterpretq_s16_u16(vandq_u16(b, vdupq_n_u16(15)));
    if constexpr (OP == kViShl) return vreinterpretq_u8_u16(vshlq_u16(a, n));
    if constexpr (OP == kViShr) return vreinterpretq_u8_u16(vshlq_u16(a, vnegq_s16(n)));
    if constexpr (OP == kViSha) return vreinterpretq_u8_s16(vshlq_s16(sa, vnegq_s16(n)));
    if constexpr (OP == kViRotl)
      return vreinterpretq_u8_u16(vorrq_u16(vshlq_u16(a, n),
                                            vshlq_u16(a, vnegq_s16(vsubq_s16(vdupq_n_s16(16), n)))));
  } else {
    const uint32x4_t a = vreinterpretq_u32_u8(a8), b = vreinterpretq_u32_u8(b8);
    const int32x4_t sa = vreinterpretq_s32_u32(a), sb = vreinterpretq_s32_u32(b);
    if constexpr (OP == kViAdd) return vreinterpretq_u8_u32(vaddq_u32(a, b));
    if constexpr (OP == kViSub) return vreinterpretq_u8_u32(vsubq_u32(a, b));
    if constexpr (OP == kViAddSatS) return vreinterpretq_u8_s32(vqaddq_s32(sa, sb));
    if constexpr (OP == kViAddSatU) return vreinterpretq_u8_u32(vqaddq_u32(a, b));
    if constexpr (OP == kViSubSatS) return vreinterpretq_u8_s32(vqsubq_s32(sa, sb));
    if constexpr (OP == kViSubSatU) return vreinterpretq_u8_u32(vqsubq_u32(a, b));
    if constexpr (OP == kViMaxS) return vreinterpretq_u8_s32(vmaxq_s32(sa, sb));
    if constexpr (OP == kViMaxU) return vreinterpretq_u8_u32(vmaxq_u32(a, b));
    if constexpr (OP == kViMinS) return vreinterpretq_u8_s32(vminq_s32(sa, sb));
    if constexpr (OP == kViMinU) return vreinterpretq_u8_u32(vminq_u32(a, b));
    if constexpr (OP == kViAvgS) return vreinterpretq_u8_s32(vrhaddq_s32(sa, sb));
    if constexpr (OP == kViAvgU) return vreinterpretq_u8_u32(vrhaddq_u32(a, b));
    if constexpr (OP == kViEq) return vreinterpretq_u8_u32(vceqq_u32(a, b));
    if constexpr (OP == kViGtS) return vreinterpretq_u8_u32(vcgtq_s32(sa, sb));
    if constexpr (OP == kViGeS) return vreinterpretq_u8_u32(vcgeq_s32(sa, sb));
    if constexpr (OP == kViGtU) return vreinterpretq_u8_u32(vcgtq_u32(a, b));
    if constexpr (OP == kViGeU) return vreinterpretq_u8_u32(vcgeq_u32(a, b));
    const int32x4_t n = vreinterpretq_s32_u32(vandq_u32(b, vdupq_n_u32(31)));
    if constexpr (OP == kViShl) return vreinterpretq_u8_u32(vshlq_u32(a, n));
    if constexpr (OP == kViShr) return vreinterpretq_u8_u32(vshlq_u32(a, vnegq_s32(n)));
    if constexpr (OP == kViSha) return vreinterpretq_u8_s32(vshlq_s32(sa, vnegq_s32(n)));
    if constexpr (OP == kViRotl)
      return vreinterpretq_u8_u32(vorrq_u32(vshlq_u32(a, n),
                                            vshlq_u32(a, vnegq_s32(vsubq_s32(vdupq_n_s32(32), n)))));
  }
  return a8;
}
template <int W, int OP, int K, Handler kNext = nullptr>
INTERP_CC void HVInt(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  StV(c, r->d, VInt<W, OP>(VA<K>(r, c), VB<K>(r, c)));
  NEXT();
}

template <bool LEFT>
INTERP_CC void HVShiftBits(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint8x16_t v = LdV(c, r->a);
  const uint8x16_t n = r->b == INT32_MIN ? ImmV(r) : LdV(c, r->b);
  static constexpr uint8x16_t next = {7, 0, 1, 2, 11, 4, 5, 6, 15, 8, 9, 10, 255, 12, 13, 14};
  static constexpr uint8x16_t prev = {1, 2, 3, 255, 5, 6, 7, 0, 9, 10, 11, 4, 13, 14, 15, 8};
  const uint8x16_t other = vqtbl1q_u8(v, LEFT ? next : prev);
  const int8x16_t count = vreinterpretq_s8_u8(vandq_u8(n, vdupq_n_u8(7)));
  const int8x16_t spill = vsubq_s8(count, vdupq_n_s8(8));
  const uint8x16_t lo = vshlq_u8(v, LEFT ? count : vnegq_s8(count));
  const uint8x16_t hi = vshlq_u8(other, LEFT ? spill : vnegq_s8(spill));
  StV(c, r->d, vorrq_u8(lo, hi));
  NEXT();
}

INTERP_CC inline void HDidSaturate(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  St<uint8_t>(c, r->d, vmaxvq_u32(vreinterpretq_u32_u8(LdV(c, r->a))) != 0);
  NEXT();
}

inline float32x4_t F(uint8x16_t v) { return vreinterpretq_f32_u8(v); }
inline uint8x16_t Bits(float32x4_t v) { return vreinterpretq_u8_f32(v); }
inline float32x4_t FMaxNm(float32x4_t a, float32x4_t b) {
  float32x4_t d;
  asm("fmaxnm %0.4s, %1.4s, %2.4s" : "=w"(d) : "w"(a), "w"(b));
  return d;
}
inline float32x4_t FMinNm(float32x4_t a, float32x4_t b) {
  float32x4_t d;
  asm("fminnm %0.4s, %1.4s, %2.4s" : "=w"(d) : "w"(a), "w"(b));
  return d;
}
inline float32x4_t FMax(float32x4_t a, float32x4_t b) {
  float32x4_t d;
  asm("fmax %0.4s, %1.4s, %2.4s" : "=w"(d) : "w"(a), "w"(b));
  return d;
}
inline float32x4_t FMin(float32x4_t a, float32x4_t b) {
  float32x4_t d;
  asm("fmin %0.4s, %1.4s, %2.4s" : "=w"(d) : "w"(a), "w"(b));
  return d;
}
inline uint32x4_t NotNan(float32x4_t v) { return vceqq_f32(v, v); }
inline float32x4_t QuietNaN(float32x4_t v) {
  const uint32x4_t q = vbicq_u32(vdupq_n_u32(0x00400000u), NotNan(v));
  return vreinterpretq_f32_u32(vorrq_u32(vreinterpretq_u32_f32(v), q));
}
inline float32x4_t PpcNanV(float32x4_t res, float32x4_t a, float32x4_t b) {
  if (vminvq_u32(NotNan(res))) return res;
  res = vbslq_f32(NotNan(b), res, b);
  res = vbslq_f32(NotNan(a), res, a);
  return QuietNaN(res);
}
enum VFloatOp { kVfAdd, kVfSub, kVfMul, kVfDiv, kVfMax, kVfMin, kVfEq, kVfGt, kVfGe };
template <int OP, int K, Handler kNext = nullptr>
INTERP_CC void HVFloat(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureVectorFp(c);
  const float32x4_t a = F(VA<K>(r, c)), b = F(VB<K>(r, c));
  uint8x16_t out;
  if constexpr (OP == kVfAdd) out = Bits(PpcNanV(vaddq_f32(a, b), a, b));
  if constexpr (OP == kVfSub) out = Bits(PpcNanV(vsubq_f32(a, b), a, b));
  if constexpr (OP == kVfMul) out = Bits(PpcNanV(vmulq_f32(a, b), a, b));
  if constexpr (OP == kVfDiv) out = Bits(PpcNanV(vdivq_f32(a, b), a, b));
  if constexpr (OP == kVfMax || OP == kVfMin) {
    float32x4_t v = OP == kVfMax ? FMax(a, b) : FMin(a, b);
    if (!vminvq_u32(NotNan(v))) [[unlikely]] {
      const float32x4_t pick = QuietNaN(vbslq_f32(NotNan(a), b, a));
      v = vbslq_f32(NotNan(v), v, pick);
    }
    out = Bits(v);
  }
  if constexpr (OP == kVfEq) out = vreinterpretq_u8_u32(vceqq_f32(a, b));
  if constexpr (OP == kVfGt) out = vreinterpretq_u8_u32(vcgtq_f32(a, b));
  if constexpr (OP == kVfGe) out = vreinterpretq_u8_u32(vcgeq_f32(a, b));
  StV(c, r->d, out);
  NEXT();
}
template <bool SUB, bool NEG, Handler kNext = nullptr>
INTERP_CC void HVFma(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureVectorFp(c);
  const float32x4_t a = F(LdV(c, r->a)), cc = F(LdV(c, r->b)), b = F(LdV(c, r->e));
  float32x4_t v = vfmaq_f32(SUB ? vnegq_f32(b) : b, a, cc);
  if constexpr (NEG) v = vnegq_f32(v);
  if (vminvq_u32(NotNan(v)) == 0) [[unlikely]] {
    v = vbslq_f32(NotNan(cc), v, cc);
    v = vbslq_f32(NotNan(b), v, b);
    v = vbslq_f32(NotNan(a), v, a);
    v = QuietNaN(v);
  }
  StV(c, r->d, Bits(v));
  NEXT();
}
enum VFloatUnary { kVfAbs, kVfNeg, kVfSqrt, kVfRoundZ, kVfRoundN, kVfRoundM, kVfRoundP, kVfRoundI };
template <int OP>
INTERP_CC void HVFloatUnary(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureVectorFp(c);
  const float32x4_t a = F(LdV(c, r->a));
  float32x4_t v;
  if constexpr (OP == kVfAbs) v = vabsq_f32(a);
  if constexpr (OP == kVfNeg) v = vnegq_f32(a);
  if constexpr (OP == kVfSqrt) v = vsqrtq_f32(a);
  if constexpr (OP == kVfRoundZ) v = vrndq_f32(a);
  if constexpr (OP == kVfRoundN) v = vrndnq_f32(a);
  if constexpr (OP == kVfRoundM) v = vrndmq_f32(a);
  if constexpr (OP == kVfRoundP) v = vrndpq_f32(a);
  if constexpr (OP == kVfRoundI) v = vrndiq_f32(a);
  StV(c, r->d, Bits(v));
  NEXT();
}
template <bool UNSIGNED, Handler kNext = nullptr>
INTERP_CC void HVConvertI2F(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureVectorFp(c);
  const uint32x4_t a = vreinterpretq_u32_u8(LdV(c, r->a));
  StV(c, r->d, Bits(UNSIGNED ? vcvtq_f32_u32(a) : vcvtq_f32_s32(vreinterpretq_s32_u32(a))));
  NEXT();
}
template <bool UNSIGNED, Handler kNext = nullptr>
INTERP_CC void HVConvertF2I(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureVectorFp(c);
  const float32x4_t a = F(LdV(c, r->a));
  StV(c, r->d, UNSIGNED ? vreinterpretq_u8_u32(vcvtq_u32_f32(a))
                        : vreinterpretq_u8_s32(vcvtq_s32_f32(a)));
  NEXT();
}
INTERP_CC inline void HVDenormFlush(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32x4_t a = vreinterpretq_u32_u8(LdV(c, r->a));
  const uint32x4_t zero_exp = vceqq_u32(vandq_u32(a, vdupq_n_u32(0x7F800000u)), vdupq_n_u32(0));
  StV(c, r->d, vreinterpretq_u8_u32(vbslq_u32(zero_exp, vandq_u32(a, vdupq_n_u32(0x80000000u)), a)));
  NEXT();
}
template <bool FOUR, Handler kNext = nullptr>
INTERP_CC void HVDot(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureVectorFp(c);
  const float32x4_t a = F(LdV(c, r->a)), b = F(LdV(c, r->b));
  float64x2_t t0, t1, t2, t3;
  double sum;
  if constexpr (FOUR) {
    asm("fcvtl2 %1.2d, %5.4s\n\t"
        "fcvtl2 %2.2d, %6.4s\n\t"
        "fmul %1.2d, %1.2d, %2.2d\n\t"
        "fcvtl %3.2d, %5.2s\n\t"
        "fcvtl %4.2d, %6.2s\n\t"
        "fmul %3.2d, %3.2d, %4.2d\n\t"
        "fadd %3.2d, %3.2d, %1.2d\n\t"
        "faddp %d0, %3.2d"
        : "=&w"(sum), "=&w"(t0), "=&w"(t1), "=&w"(t2), "=&w"(t3)
        : "w"(a), "w"(b));
  } else {
    asm("fcvtl2 %1.2d, %5.4s\n\t"
        "fcvtl2 %2.2d, %6.4s\n\t"
        "fmul %1.2d, %1.2d, %2.2d\n\t"
        "fcvtl %3.2d, %5.2s\n\t"
        "fcvtl %4.2d, %6.2s\n\t"
        "fmul %3.2d, %3.2d, %4.2d\n\t"
        "fadd %d0, %d3, %d1\n\t"
        "dup %d4, %3.d[1]\n\t"
        "fadd %d0, %d0, %d4"
        : "=&w"(sum), "=&w"(t0), "=&w"(t1), "=&w"(t2), "=&w"(t3)
        : "w"(a), "w"(b));
  }
  uint64_t bits;
  std::memcpy(&bits, &sum, 8);
  bits &= 0xFFFFFFFFE0000000ull;
  std::memcpy(&sum, &bits, 8);
  float f;
  asm("fcvt %s0, %d1" : "=w"(f) : "w"(sum));
  if (std::fabs(f) == INFINITY && std::fabs(sum) != INFINITY) {
    uint32_t q = 0x7FC00000u;
    std::memcpy(&f, &q, 4);
  }
  StV(c, r->d, Bits(vdupq_n_f32(f)));
  NEXT();
}
template <bool BROADCAST>
INTERP_CC void HVRsqrte(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const bool flush = (Ld<uint32_t>(c, kSlotFpVectorFpcr) & (1u << 24)) != 0;
  const auto* table = GetNormalVRsqrteTable();
  if constexpr (BROADCAST) {
    const auto value = VRsqrteBits(Ld<uint32_t>(c, r->a), flush, table);
    StV(c, r->d, vreinterpretq_u8_u32(vdupq_n_u32(value)));
  } else {
    uint32_t lanes[4];
    vst1q_u32(lanes, vreinterpretq_u32_u8(LdV(c, r->a)));
    for (auto& lane : lanes) lane = VRsqrteBits(lane, flush, table);
    StV(c, r->d, vreinterpretq_u8_u32(vld1q_u32(lanes)));
  }
  NEXT();
}

enum VEstimate { kVeRecip, kVeLog2, kVePow2 };
template <int OP, Handler kNext = nullptr>
INTERP_CC void HVEstimate(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  uint32_t v[4];
  vst1q_u32(v, vreinterpretq_u32_u8(LdV(c, r->a)));
  for (uint32_t& x : v) {
    if constexpr (OP == kVeRecip) x = ppc::EstimateReciprocal(x);
    if constexpr (OP == kVeLog2) x = ppc::EstimateLog2(x);
    if constexpr (OP == kVePow2) x = ppc::EstimatePow2(x);
  }
  StV(c, r->d, vreinterpretq_u8_u32(vld1q_u32(v)));
  NEXT();
}


inline uint32x4_t C64(uint64_t lo, uint64_t hi) {
  return vreinterpretq_u32_u64(uint64x2_t{lo, hi});
}
inline uint32x4_t SplatU(uint32_t v) { return vdupq_n_u32(v); }
inline float32x4_t SplatF(uint32_t v) { return vreinterpretq_f32_u32(vdupq_n_u32(v)); }
inline void SetSatIfClamped(uint8_t* c, float32x4_t clamped, float32x4_t src, bool low_two) {
  const uint32x4_t moved = vbicq_u32(vceqq_f32(src, src), vceqq_f32(clamped, src));
  const bool any = low_two ? vgetq_lane_u64(vreinterpretq_u64_u32(moved), 0) != 0
                           : vmaxvq_u32(moved) != 0;
  if (any) reinterpret_cast<ppc::PPCContext*>(c)->vscr_sat = 1;
}
inline uint32x4_t FloatToXenosHalf4(uint32x4_t v) {
  const uint32x4_t sign = vshlq_n_u32(vshrq_n_u32(v, 31), 15);
  const uint32x4_t abs = vshrq_n_u32(vshlq_n_u32(v, 1), 1);
  uint32x4_t normal = vandq_u32(vshrq_n_u32(vaddq_u32(abs, SplatU(0xC8000000u)), 13), SplatU(0x7FFFu));
  uint32x4_t out = vbslq_u32(vcgeq_u32(abs, SplatU(0x47FFE000u)), SplatU(0x7FFFu), normal);
  out = vbicq_u32(out, vcgtq_u32(SplatU(0x38800000u), abs));
  return vorrq_u32(out, sign);
}
inline uint32x4_t XenosHalfToFloat4(uint32x4_t v) {
  const uint32x4_t abs = vandq_u32(v, SplatU(0x7FFFu));
  const uint32x4_t biased = vaddq_u32(vshlq_n_u32(abs, 13), SplatU(0x38000000u));
  const uint32x4_t sign = vshlq_n_u32(vshrq_n_u32(v, 15), 31);
  const uint32x4_t value = vorrq_u32(sign, biased);
  const uint32x4_t zero_exp = vceqq_u32(vshrq_n_u32(abs, 10), SplatU(0));
  return vrev64q_u32(vbslq_u32(zero_exp, sign, value));
}
inline uint8x16_t Tbl1(uint8x16_t t, uint64_t lo, uint64_t hi) {
  return vqtbl1q_u8(t, vreinterpretq_u8_u64(uint64x2_t{lo, hi}));
}

template <int TYPE, Handler kNext = nullptr>
INTERP_CC void HPack(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t flags = uint32_t(r->imm);
  const bool set_sat = flags & hir::PACK_TYPE_SET_SAT;
  const uint8x16_t s8 = LdV(c, r->a);
  const float32x4_t s = F(s8);
  uint8x16_t out;
  if constexpr (TYPE == hir::PACK_TYPE_D3DCOLOR) {
    float32x4_t d = FMaxNm(s, s);
    d = FMaxNm(d, vdupq_n_f32(3.0f));
    d = FMinNm(d, SplatF(0x404000FFu));
    if (set_sat) SetSatIfClamped(c, d, s, false);
    out = Tbl1(Bits(d), 0xFFFFFFFFFFFFFFFFull, 0x0C000408FFFFFFFFull);
  } else if constexpr (TYPE == hir::PACK_TYPE_SHORT_2 || TYPE == hir::PACK_TYPE_SHORT_4) {
    float32x4_t d = FMin(FMax(s, SplatF(0x403F8001u)), SplatF(0x40407FFFu));
    if (set_sat) SetSatIfClamped(c, d, s, TYPE == hir::PACK_TYPE_SHORT_2);
    d = FMaxNm(d, SplatF(0x403F8000u));
    out = TYPE == hir::PACK_TYPE_SHORT_2
              ? Tbl1(Bits(d), 0xFFFFFFFFFFFFFFFFull, 0x01000504FFFFFFFFull)
              : Tbl1(Bits(d), 0xFFFFFFFFFFFFFFFFull, 0x09080D0C01000504ull);
  } else if constexpr (TYPE == hir::PACK_TYPE_FLOAT16_2 || TYPE == hir::PACK_TYPE_FLOAT16_4) {
    const uint16x4_t h = vrev32_u16(vmovn_u32(FloatToXenosHalf4(vreinterpretq_u32_u8(s8))));
    uint32x4_t d = SplatU(0);
    if constexpr (TYPE == hir::PACK_TYPE_FLOAT16_2) {
      d = vsetq_lane_u32(vget_lane_u32(vreinterpret_u32_u16(h), 0), d, 3);
    } else {
      d = vreinterpretq_u32_u64(vsetq_lane_u64(vget_lane_u64(vreinterpret_u64_u16(h), 0),
                                               vreinterpretq_u64_u32(d), 1));
    }
    out = vreinterpretq_u8_u32(d);
  } else if constexpr (TYPE == hir::PACK_TYPE_UINT_2101010) {
    float32x4_t d = FMax(s, vreinterpretq_f32_u32(C64(0x403FFE01403FFE01ull, 0x40400000403FFE01ull)));
    d = FMin(d, vreinterpretq_f32_u32(C64(0x404001FF404001FFull, 0x40400003404001FFull)));
    if (set_sat) SetSatIfClamped(c, d, s, false);
    d = FMaxNm(d, vreinterpretq_f32_u32(C64(0x403FFE00403FFE00ull, 0x40400000403FFE00ull)));
    uint32x4_t u = vandq_u32(vreinterpretq_u32_f32(d), C64(0x000003FF000003FFull, 0x00000003000003FFull));
    u = vshlq_u32(u, vreinterpretq_s32_u32(C64(0x0000000A00000000ull, 0x0000001E00000014ull)));
    u = vorrq_u32(u, vextq_u32(u, u, 1));
    u = vorrq_u32(u, vextq_u32(u, u, 2));
    out = vreinterpretq_u8_u32(u);
  } else if constexpr (TYPE == hir::PACK_TYPE_ULONG_4202020) {
    float32x4_t d = FMax(s, vreinterpretq_f32_u32(C64(0x4038000140380001ull, 0x4040000040380001ull)));
    d = FMin(d, vreinterpretq_f32_u32(C64(0x4047FFFF4047FFFFull, 0x4040000F4047FFFFull)));
    if (set_sat) SetSatIfClamped(c, d, s, false);
    d = FMaxNm(d, vreinterpretq_f32_u32(C64(0x4038000040380000ull, 0x4040000040380000ull)));
    const uint32x4_t u = vreinterpretq_u32_f32(d);
    const uint64_t x = vgetq_lane_u32(u, 0) & 0xFFFFF, y = vgetq_lane_u32(u, 1) & 0xFFFFF;
    const uint64_t z = vgetq_lane_u32(u, 2) & 0xFFFFF, w = vgetq_lane_u32(u, 3) & 0xF;
    uint64_t v = x | (y << 20) | (z << 40) | (w << 60);
    v = (v >> 32) | (v << 32);
    out = vreinterpretq_u8_u64(uint64x2_t{0, v});
  } else {
    const bool sat = hir::IsPackOutSaturate(flags);
    const bool in_u = hir::IsPackInUnsigned(flags), out_u = hir::IsPackOutUnsigned(flags);
    const uint8x16_t b8 = LdV(c, r->b);
    if constexpr (TYPE == hir::PACK_TYPE_8_IN_16) {
      const uint16x8_t a = vreinterpretq_u16_u8(s8), b = vreinterpretq_u16_u8(b8);
      uint8x16_t v;
      if (!sat) v = vmovn_high_u16(vmovn_u16(a), b);
      else if (in_u == out_u) {
        v = in_u ? vqmovn_high_u16(vqmovn_u16(a), b)
                 : vreinterpretq_u8_s8(vqmovn_high_s16(vqmovn_s16(vreinterpretq_s16_u16(a)),
                                                       vreinterpretq_s16_u16(b)));
      } else if (!in_u && out_u) {
        v = vqmovun_high_s16(vqmovun_s16(vreinterpretq_s16_u16(a)), vreinterpretq_s16_u16(b));
      } else {
        v = vqmovn_high_u16(vqmovn_u16(a), b);
      }
      out = vreinterpretq_u8_u16(vrev32q_u16(vreinterpretq_u16_u8(v)));
    } else {
      const uint32x4_t a = vreinterpretq_u32_u8(s8), b = vreinterpretq_u32_u8(b8);
      uint16x8_t v;
      if (!sat) v = vmovn_high_u32(vmovn_u32(a), b);
      else if (in_u == out_u) {
        v = in_u ? vqmovn_high_u32(vqmovn_u32(a), b)
                 : vreinterpretq_u16_s16(vqmovn_high_s32(vqmovn_s32(vreinterpretq_s32_u32(a)),
                                                         vreinterpretq_s32_u32(b)));
      } else if (!in_u && out_u) {
        v = vqmovun_high_s32(vqmovun_s32(vreinterpretq_s32_u32(a)), vreinterpretq_s32_u32(b));
      } else {
        v = vqmovn_high_u32(vqmovn_u32(a), b);
      }
      out = vreinterpretq_u8_u16(vrev32q_u16(v));
    }
  }
  StV(c, r->d, out);
  NEXT();
}

template <int TYPE, Handler kNext = nullptr>
INTERP_CC void HUnpack(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t flags = uint32_t(r->imm);
  const uint8x16_t s8 = LdV(c, r->a);
  const uint32x4_t s = vreinterpretq_u32_u8(s8);
  const uint32x4_t one = SplatU(0x3F800000u);
  uint32x4_t out;
  auto overflow = [](uint32x4_t v, uint32_t magic) {
    return vbslq_u32(vceqq_u32(v, SplatU(magic)), SplatU(0x7FC00000u), v);
  };
  if constexpr (TYPE == hir::PACK_TYPE_D3DCOLOR) {
    out = vorrq_u32(vreinterpretq_u32_u8(Tbl1(s8, 0xFFFFFF0DFFFFFF0Eull, 0xFFFFFF0FFFFFFF0Cull)), one);
  } else if constexpr (TYPE == hir::PACK_TYPE_FLOAT16_2) {
    const uint16x8_t e = vreinterpretq_u16_u8(vextq_u8(s8, s8, 12));
    out = XenosHalfToFloat4(vmovl_u16(vget_low_u16(e)));
    out = vsetq_lane_u32(0, out, 2);
    out = vsetq_lane_u32(0x3F800000u, out, 3);
  } else if constexpr (TYPE == hir::PACK_TYPE_FLOAT16_4) {
    out = XenosHalfToFloat4(vmovl_high_u16(vreinterpretq_u16_u8(s8)));
  } else if constexpr (TYPE == hir::PACK_TYPE_SHORT_2) {
    const int16x8_t e = vreinterpretq_s16_u8(vextq_u8(s8, s8, 12));
    uint32x4_t v = vaddq_u32(vreinterpretq_u32_s32(vmovl_s16(vget_low_s16(e))), SplatU(0x40400000u));
    v = vrev64q_u32(v);
    v = vsetq_lane_u32(0, v, 2);
    v = vsetq_lane_u32(0x3F800000u, v, 3);
    out = overflow(v, 0x403F8000u);
  } else if constexpr (TYPE == hir::PACK_TYPE_SHORT_4) {
    uint32x4_t v = vaddq_u32(vreinterpretq_u32_s32(vmovl_high_s16(vreinterpretq_s16_u8(s8))),
                             SplatU(0x40400000u));
    out = overflow(vrev64q_u32(v), 0x403F8000u);
  } else if constexpr (TYPE == hir::PACK_TYPE_UINT_2101010) {
    uint32x4_t v = vandq_u32(vdupq_laneq_u32(s, 3), C64(0x000FFC00000003FFull, 0xC00000003FF00000ull));
    v = vshlq_u32(v, vreinterpretq_s32_u32(C64(0xFFFFFFF600000000ull, 0xFFFFFFE2FFFFFFECull)));
    v = vreinterpretq_u32_s32(vshrq_n_s32(vreinterpretq_s32_u32(vshlq_n_u32(v, 22)), 22));
    v = vaddq_u32(v, C64(0x4040000040400000ull, 0x3F80000040400000ull));
    out = overflow(v, 0x403FFE00u);
  } else if constexpr (TYPE == hir::PACK_TYPE_ULONG_4202020) {
    uint64_t x0 = vgetq_lane_u64(vreinterpretq_u64_u32(s), 1);
    x0 = (x0 >> 32) | (x0 << 32);
    auto sbfx = [](uint64_t v, int lsb) { return uint32_t(int64_t(v << (64 - lsb - 20)) >> 44); };
    uint32x4_t v = {sbfx(x0, 0) + 0x40400000u, sbfx(x0, 20) + 0x40400000u,
                    sbfx(x0, 40) + 0x40400000u, uint32_t((x0 >> 60) & 0xF) + 0x3F800000u};
    out = overflow(v, 0x40380000u);
  } else if constexpr (TYPE == hir::PACK_TYPE_8_IN_16) {
    const bool uns = hir::IsPackOutUnsigned(flags), hi = hir::IsPackToHi(flags);
    const uint8x16_t v = vreinterpretq_u8_u16(vrev32q_u16(vreinterpretq_u16_u8(s8)));
    uint16x8_t w;
    if (hi) w = uns ? vmovl_u8(vget_low_u8(v)) : vreinterpretq_u16_s16(vmovl_s8(vget_low_s8(vreinterpretq_s8_u8(v))));
    else w = uns ? vmovl_high_u8(v) : vreinterpretq_u16_s16(vmovl_high_s8(vreinterpretq_s8_u8(v)));
    out = vreinterpretq_u32_u16(w);
  } else {
    const bool uns = hir::IsPackOutUnsigned(flags), hi = hir::IsPackToHi(flags);
    const uint16x8_t h = vreinterpretq_u16_u8(s8);
    uint32x4_t w;
    if (hi) w = uns ? vmovl_u16(vget_low_u16(h)) : vreinterpretq_u32_s32(vmovl_s16(vget_low_s16(vreinterpretq_s16_u16(h))));
    else w = uns ? vmovl_high_u16(h) : vreinterpretq_u32_s32(vmovl_high_s16(vreinterpretq_s16_u16(h)));
    out = vrev64q_u32(w);
  }
  StV(c, r->d, vreinterpretq_u8_u32(out));
  NEXT();
}

}
}
}
}

#endif
