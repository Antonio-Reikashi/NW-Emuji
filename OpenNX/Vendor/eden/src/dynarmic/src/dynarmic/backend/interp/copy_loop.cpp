// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dynarmic/backend/interp/copy_loop.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace Dynarmic::Backend::Interp {

namespace {

constexpr u64 max_turns = 256;
constexpr u64 page_mask = 0xfff;

template<std::size_t bytes>
inline u8* Direct(const State* s, u64 vaddr) {
    if ((vaddr & page_mask) > page_mask + 1 - bytes) {
        return nullptr;
    }
    u64 index = vaddr >> 12;
    if (index >> s->page_table_index_bits) {
        return nullptr;
    }
    u64 entry = __atomic_load_n(static_cast<const u64*>(static_cast<const void*>(s->page_table)) + index, __ATOMIC_RELAXED);
    if (entry & s->page_table_marked_mask) {
        return nullptr;
    }
    entry &= s->page_table_pointer_mask;
    if (s->page_table_has_sign_extension) {
        const u32 shift = 63 - s->page_table_sign_extension;
        entry = static_cast<u64>(static_cast<s64>(entry << shift) >> shift);
    }
    return entry == 0 ? nullptr : reinterpret_cast<u8*>(entry + vaddr);
}

inline void Account(State* s, const Op* op, u64 turns) {
    __atomic_store_n(&s->executed_instructions, s->executed_instructions + op->imm * turns, __ATOMIC_RELAXED);
}

IH_EXTERN(H_Copy64) {
    u64& source = s->reg[op->a];
    u64& target = s->reg[op->d];
    u64& count = s->reg[op->b];
    const u64 turns = std::min(count == 0 ? 0 : (count - 1) / 64, max_turns);
    if (turns != 0) {
        u8* const values = reinterpret_cast<u8*>(&s->reg[op->c]);
        uint8x16_t r0 = vld1q_u8(values), r1 = vld1q_u8(values + 16), r2 = vld1q_u8(values + 32), r3 = vld1q_u8(values + 48);
        u64 from = source + 16, to = target + 16, done = 0;
        for (; done < turns; done++, from += 64, to += 64) {
            const u8* const p = Direct<64>(s, from);
            u8* const q = Direct<64>(s, to);
            if (p == nullptr || q == nullptr) {
                break;
            }
            vst1q_u8(q, r0);
            asm volatile("" ::: "memory");
            r0 = vld1q_u8(p);
            asm volatile("" ::: "memory");
            vst1q_u8(q + 16, r1);
            asm volatile("" ::: "memory");
            r1 = vld1q_u8(p + 16);
            asm volatile("" ::: "memory");
            vst1q_u8(q + 32, r2);
            asm volatile("" ::: "memory");
            r2 = vld1q_u8(p + 32);
            asm volatile("" ::: "memory");
            vst1q_u8(q + 48, r3);
            asm volatile("" ::: "memory");
            r3 = vld1q_u8(p + 48);
        }
        vst1q_u8(values, r0);
        vst1q_u8(values + 16, r1);
        vst1q_u8(values + 32, r2);
        vst1q_u8(values + 48, r3);
        source += done * 64;
        target += done * 64;
        count -= done * 64;
        Account(s, op, done);
    }
    NEXT();
}

inline u64 Turns32(u64 count) {
    return std::min(count < 64 ? 0 : count / 32 - 1, max_turns);
}

template<bool backward>
IH_EXTERN(H_Copy32) {
    u64& source = s->reg[op->a];
    u64& target = s->reg[op->d];
    u64& count = s->reg[op->b];
    const u64 turns = Turns32(count);
    constexpr u64 step = backward ? ~u64{31} : 32;
    u64 from = source, to = target, done = 0;
    for (; done < turns; done++) {
        const u64 from_first = backward ? from + step : from;
        const u64 to_first = backward ? to + step : to;
        const u8* const p = Direct<32>(s, from_first);
        u8* const q = Direct<32>(s, to_first);
        if (p == nullptr || q == nullptr) {
            break;
        }
        const uint64x2x2_t value = vld1q_u64_x2(reinterpret_cast<const u64*>(p));
        asm volatile("" ::: "memory");
        vst1q_u64_x2(reinterpret_cast<u64*>(q), value);
        asm volatile("" ::: "memory");
        from += step;
        to += step;
    }
    if (done != 0) {
        source = from;
        target = to;
        count -= done * 32;
        Account(s, op, done);
    }
    NEXT();
}

IH_EXTERN(H_Fill32) {
    u64& target = s->reg[op->d];
    u64& count = s->reg[op->b];
    const u64 turns = Turns32(count);
    const uint8x16_t value = vreinterpretq_u8_u64(vdupq_n_u64(op->c == 31 ? 0 : s->reg[op->c]));
    u64 to = target, done = 0;
    for (; done < turns; done++, to += 32) {
        u8* const q = Direct<32>(s, to);
        if (q == nullptr) {
            break;
        }
        vst1q_u8(q, value);
        vst1q_u8(q + 16, value);
    }
    if (done != 0) {
        target = to;
        count -= done * 32;
        Account(s, op, done);
    }
    NEXT();
}

IH_EXTERN(H_Fill128) {
    u64& target = s->reg[op->d];
    u64& count = s->reg[op->b];
    const u64 turns = count % 4 != 0 || count == 0 ? 0 : std::min(count / 4 - 1, max_turns);
    const uint8x16_t value = vld1q_u8(reinterpret_cast<const u8*>(&s->vec[std::size_t{2} * static_cast<std::size_t>(op->c)]));
    u64 to = target - 64, done = 0;
    for (; done < turns; done++, to += 128) {
        u8* const q = Direct<128>(s, to);
        if (q == nullptr) {
            break;
        }
        for (std::size_t i = 0; i < 128; i += 16) {
            vst1q_u8(q + i, value);
        }
    }
    if (done != 0) {
        target = to + 64;
        count -= done * 4;
        Account(s, op, done);
    }
    NEXT();
}

constexpr u64 max_float_elements = 4096;

inline float32x4_t AddLanes(float32x4_t a, float32x4_t b) {
    float32x4_t r;
    asm volatile("fadd %0.4s, %1.4s, %2.4s" : "=w"(r) : "w"(a), "w"(b));
    return r;
}

inline float AddScalar(float a, float b) {
    float r;
    asm volatile("fadd %s0, %s1, %s2" : "=w"(r) : "w"(a), "w"(b));
    return r;
}

IH_EXTERN(H_SplitComplexAdd32) {
    u64& index = s->reg[op->b];
    const u32 first = static_cast<u32>(index);
    const u32 end = static_cast<u32>(s->reg[op->c]);
    const u64 total = first < end ? std::min<u64>(end - first - 1, max_float_elements) : 0;
    const u64 slot = s->reg[op->a] + static_cast<u64>(op->d);
    const u8* const pointers = total != 0 ? Direct<16>(s, slot) : nullptr;
    if (pointers != nullptr) {
        u64 sum = 0, addend = 0;
        std::memcpy(&sum, pointers, sizeof(sum));
        std::memcpy(&addend, pointers + 8, sizeof(addend));
        const u64 last = u64{first} + total - 1;
        const u64 low = (u64{first} >> 2) * 32;
        const u64 high = ((last >> 2) + 1) * 32;
        const bool in_range = sum + high > sum && addend + high > addend;
        const bool pointers_kept = slot + 16 <= sum + low || sum + high <= slot;
        const bool separate = sum == addend || addend + high <= sum + low || sum + high <= addend + low;
        if (in_range && pointers_kept && separate) {
            u64 done = 0;
            u64 at = first;
            while (done < total) {
                const u64 chunk = (at >> 2) * 32;
                u8* const p = Direct<32>(s, sum + chunk);
                const u8* const q = Direct<32>(s, addend + chunk);
                if (p == nullptr || q == nullptr) {
                    break;
                }
                const u64 lane = at & 3;
                const u64 lanes = std::min<u64>(4 - lane, total - done);
                if (lanes == 4) {
                    const float32x4_t re = AddLanes(vld1q_f32(reinterpret_cast<const float*>(q)), vld1q_f32(reinterpret_cast<const float*>(p)));
                    vst1q_f32(reinterpret_cast<float*>(p), re);
                    const float32x4_t im = AddLanes(vld1q_f32(reinterpret_cast<const float*>(q + 16)), vld1q_f32(reinterpret_cast<const float*>(p + 16)));
                    vst1q_f32(reinterpret_cast<float*>(p + 16), im);
                } else {
                    for (u64 i = lane; i < lane + lanes; i++) {
                        float x, y;
                        std::memcpy(&x, q + i * 4, 4);
                        std::memcpy(&y, p + i * 4, 4);
                        const float re = AddScalar(x, y);
                        std::memcpy(p + i * 4, &re, 4);
                        std::memcpy(&x, q + 16 + i * 4, 4);
                        std::memcpy(&y, p + 16 + i * 4, 4);
                        const float im = AddScalar(x, y);
                        std::memcpy(p + 16 + i * 4, &im, 4);
                    }
                }
                done += lanes;
                at += lanes;
            }
            if (done != 0) {
                index = static_cast<u32>(at);
                Account(s, op, done);
            }
        }
    }
    NEXT();
}

constexpr u64 max_multiply_turns = 512;

inline float32x4_t MulLanes(float32x4_t a, float32x4_t b) {
    float32x4_t r;
    asm volatile("fmul %0.4s, %1.4s, %2.4s" : "=w"(r) : "w"(a), "w"(b));
    return r;
}

inline float32x4_t MulSubLanes(float32x4_t d, float32x4_t n, float32x4_t m) {
    asm volatile("fmls %0.4s, %1.4s, %2.4s" : "+w"(d) : "w"(n), "w"(m));
    return d;
}

inline float32x4_t MulAddLanes(float32x4_t d, float32x4_t n, float32x4_t m) {
    asm volatile("fmla %0.4s, %1.4s, %2.4s" : "+w"(d) : "w"(n), "w"(m));
    return d;
}

constexpr bool SameOrApart(u64 a, u64 b, u64 bytes) {
    return a == b || a + bytes <= b || b + bytes <= a;
}

IH_EXTERN(H_SplitComplexMultiply32) {
    u64& left = s->reg[op->a];
    u64& count = s->reg[op->b];
    u64& right = s->reg[op->c];
    u64& out = s->reg[op->d];
    const u64 total = count >= 2 ? std::min<u64>(count - 1, max_multiply_turns) : 0;
    const u64 bytes = total * 128;
    const u64 l = left - 64, r = right - 64, o = out - 64;
    if (total != 0 && l + bytes > l && r + bytes > r && o + bytes > o && SameOrApart(o, l, bytes) && SameOrApart(o, r, bytes)) {
        u64 done = 0;
        for (; done < total; done++) {
            const u8* const p = Direct<128>(s, l + done * 128);
            const u8* const q = Direct<128>(s, r + done * 128);
            u8* const d = Direct<128>(s, o + done * 128);
            if (p == nullptr || q == nullptr || d == nullptr) {
                break;
            }
            float32x4_t result[8];
            for (std::size_t g = 0; g < 4; g++) {
                const float32x4_t ar = vld1q_f32(reinterpret_cast<const float*>(p + g * 32));
                const float32x4_t ai = vld1q_f32(reinterpret_cast<const float*>(p + g * 32 + 16));
                const float32x4_t br = vld1q_f32(reinterpret_cast<const float*>(q + g * 32));
                const float32x4_t bi = vld1q_f32(reinterpret_cast<const float*>(q + g * 32 + 16));
                result[g * 2] = MulSubLanes(MulLanes(ar, br), bi, ai);
                result[g * 2 + 1] = MulAddLanes(MulLanes(ar, bi), br, ai);
            }
            asm volatile("" ::: "memory");
            for (std::size_t i = 0; i < 8; i++) {
                vst1q_f32(reinterpret_cast<float*>(d + i * 16), result[i]);
            }
            asm volatile("" ::: "memory");
        }
        if (done != 0) {
            left += done * 128;
            right += done * 128;
            out += done * 128;
            count -= done;
            Account(s, op, done);
        }
    }
    NEXT();
}

constexpr u32 LoadPairQ(u32 first, u32 second, u32 base, s32 offset) { return 0xAD400000 | (static_cast<u32>(offset / 16) & 0x7f) << 15 | second << 10 | base << 5 | first; }
constexpr u32 StorePairQ(u32 first, u32 second, u32 base, s32 offset) { return 0xAD000000 | (static_cast<u32>(offset / 16) & 0x7f) << 15 | second << 10 | base << 5 | first; }

constexpr u32 LoadPairX(u32 first, u32 second, u32 base, u32 offset) { return 0xA9400000 | (offset / 8) << 15 | second << 10 | base << 5 | first; }
constexpr u32 ShiftRight2W(u32 rd, u32 rn) { return 0x53027C00 | rn << 5 | rd; }
constexpr u32 And3W(u32 rd, u32 rn) { return 0x12000400 | rn << 5 | rd; }
constexpr u32 Add1W(u32 rd) { return 0x11000400 | rd << 5 | rd; }
constexpr u32 CompareW(u32 rn, u32 rm) { return 0x6B00001F | rm << 16 | rn << 5; }
constexpr u32 AddShift5(u32 rd, u32 rn, u32 rm) { return 0x8B001400 | rm << 16 | rn << 5 | rd; }
constexpr u32 AddUxtw2(u32 rd, u32 rn, u32 rm) { return 0x8B204800 | rm << 16 | rn << 5 | rd; }
constexpr u32 LoadSIndex(u32 rt, u32 rn, u32 rm) { return 0xBC605800 | rm << 16 | rn << 5 | rt; }
constexpr u32 StoreSIndex(u32 rt, u32 rn, u32 rm) { return 0xBC205800 | rm << 16 | rn << 5 | rt; }
constexpr u32 LoadS16(u32 rt, u32 rn) { return 0xBD401000 | rn << 5 | rt; }
constexpr u32 StoreS16(u32 rt, u32 rn) { return 0xBD001000 | rn << 5 | rt; }
constexpr u32 AddS(u32 rd, u32 rn, u32 rm) { return 0x1E202800 | rm << 16 | rn << 5 | rd; }
constexpr u32 BranchNotEqual(s32 back) { return 0x54000001 | (static_cast<u32>(-back) & 0x7ffff) << 5; }

enum class Pair : u32 { Load = 0xA9400000, Store = 0xA9000000, LoadPre = 0xA9C00000, StorePre = 0xA9800000, StoreQ = 0xAD000000 };
constexpr u32 PairOf(Pair kind, u32 first, u32 second, u32 base, s32 offset, s32 scale = 8) {
    return static_cast<u32>(kind) | (static_cast<u32>(offset / scale) & 0x7f) << 15 | second << 10 | base << 5 | first;
}
constexpr u32 AddImm(u32 rd, u32 imm) { return 0x91000000 | imm << 10 | rd << 5 | rd; }
constexpr u32 SubImm(u32 rd, u32 imm) { return 0xD1000000 | imm << 10 | rd << 5 | rd; }
constexpr u32 SubsImm(u32 rd, u32 rn, u32 imm) { return 0xF1000000 | imm << 10 | rn << 5 | rd; }
constexpr u32 LoadX(u32 rt, u32 base, u32 offset) { return 0xF9400000 | (offset / 8) << 10 | base << 5 | rt; }
constexpr u32 StoreX(u32 rt, u32 base, u32 offset) { return 0xF9000000 | (offset / 8) << 10 | base << 5 | rt; }
constexpr u32 LoadXPre(u32 rt, u32 base, s32 offset) { return 0xF8400C00 | (static_cast<u32>(offset) & 0x1ff) << 12 | base << 5 | rt; }
constexpr u32 StoreXPre(u32 rt, u32 base, s32 offset) { return 0xF8000C00 | (static_cast<u32>(offset) & 0x1ff) << 12 | base << 5 | rt; }
constexpr u32 BranchHigher(s32 back) { return 0x54000000 | (static_cast<u32>(-back) & 0x7ffff) << 5 | 8; }
constexpr u32 BranchNotZero(u32 rt, s32 back) { return 0xB5000000 | (static_cast<u32>(-back) & 0x7ffff) << 5 | rt; }

constexpr u32 First(u32 word) { return word & 31; }
constexpr u32 Base(u32 word) { return (word >> 5) & 31; }
constexpr u32 Second(u32 word) { return (word >> 10) & 31; }

template<typename... R>
bool Distinct(R... regs) {
    u32 seen = u32{1} << 31;
    bool good = true;
    ((good = good && !(seen >> regs & 1), seen |= u32{1} << regs), ...);
    return good;
}

template<std::size_t n>
bool Same(std::span<const u32> words, const std::array<u32, n>& wanted) {
    return words.size() >= n && std::equal(wanted.begin(), wanted.end(), words.begin());
}

}

std::optional<CopyLoop> MatchCopyLoop(std::span<const u32> w) {
    if (w.size() < 7) {
        return std::nullopt;
    }
    const auto found = [](Handler fn, u32 s, u32 d, u32 c, u32 v, std::size_t length) {
        return CopyLoop{fn, static_cast<u8>(s), static_cast<u8>(d), static_cast<u8>(c), static_cast<u8>(v), length};
    };
    if (w.size() >= 10) {
        const u32 d = Base(w[0]), v = First(w[0]), s = Base(w[1]), c = First(w[8]);
        if (v <= 23 && Distinct(d, s, c, v, v + 1, v + 2, v + 3, v + 4, v + 5, v + 6, v + 7)
            && Same(w, std::array{PairOf(Pair::Store, v, v + 1, d, 16), PairOf(Pair::Load, v, v + 1, s, 16),
                                  PairOf(Pair::Store, v + 2, v + 3, d, 32), PairOf(Pair::Load, v + 2, v + 3, s, 32),
                                  PairOf(Pair::Store, v + 4, v + 5, d, 48), PairOf(Pair::Load, v + 4, v + 5, s, 48),
                                  PairOf(Pair::StorePre, v + 6, v + 7, d, 64), PairOf(Pair::LoadPre, v + 6, v + 7, s, 64),
                                  SubsImm(c, c, 64), BranchHigher(9)})) {
            return found(H_Copy64, s, d, c, v, 10);
        }
    }
    if (w.size() >= 9) {
        {
            const u32 s = Base(w[0]), a = First(w[0]), b = Second(w[0]), e = First(w[1]), f = Second(w[1]), c = First(w[2]), d = Base(w[3]);
            if (Distinct(s, a, b, e, f, c, d)
                && Same(w, std::array{PairOf(Pair::Load, a, b, s, 0), PairOf(Pair::Load, e, f, s, 16), SubImm(c, 32),
                                      PairOf(Pair::Store, a, b, d, 0), AddImm(s, 32), PairOf(Pair::Store, e, f, d, 16),
                                      AddImm(d, 32), SubsImm(31, c, 31), BranchHigher(8)})) {
                return found(H_Copy32<false>, s, d, c, a, 9);
            }
        }
        {
            const u32 s = Base(w[0]), a = First(w[0]), b = Second(w[0]), c = First(w[1]), e = First(w[2]), f = Second(w[2]), d = Base(w[5]);
            if (Distinct(s, a, b, e, f, c, d)
                && Same(w, std::array{PairOf(Pair::Load, a, b, s, 0), SubImm(c, 32), PairOf(Pair::Load, e, f, s, 16),
                                      AddImm(s, 32), SubsImm(31, c, 31), PairOf(Pair::Store, a, b, d, 0),
                                      PairOf(Pair::Store, e, f, d, 16), AddImm(d, 32), BranchHigher(8)})) {
                return found(H_Copy32<false>, s, d, c, a, 9);
            }
        }
        {
            const u32 s = Base(w[0]), a = First(w[0]), e = First(w[1]), f = Second(w[1]), c = First(w[2]), b = First(w[3]), d = Base(w[5]);
            if (Distinct(s, a, b, e, f, c, d)
                && Same(w, std::array{LoadXPre(a, s, -32), PairOf(Pair::Load, e, f, s, 16), SubImm(c, 32), LoadX(b, s, 8),
                                      SubsImm(31, c, 31), StoreXPre(a, d, -32), PairOf(Pair::Store, e, f, d, 16), StoreX(b, d, 8),
                                      BranchHigher(8)})) {
                return found(H_Copy32<true>, s, d, c, a, 9);
            }
        }
    }
    {
        const u32 v = First(w[0]), d = Base(w[0]), c = First(w[1]);
        const bool zero = v == 31;
        if (Distinct(d, c) && (zero || Distinct(v, d, c))
            && Same(w.first(6), std::array{PairOf(Pair::Store, v, v, d, 0), SubImm(c, 32), PairOf(Pair::Store, v, v, d, 16),
                                           AddImm(d, 32), SubsImm(31, c, 31), BranchHigher(5)})) {
            return found(H_Fill32, d, d, c, v, 6);
        }
    }
    {
        const u32 v = First(w[0]), d = Base(w[0]), c = First(w[1]);
        if (Distinct(d, c)
            && Same(w.first(7), std::array{PairOf(Pair::StoreQ, v, v, d, -64, 16), SubImm(c, 4), PairOf(Pair::StoreQ, v, v, d, -32, 16),
                                           PairOf(Pair::StoreQ, v, v, d, 0, 16), PairOf(Pair::StoreQ, v, v, d, 32, 16), AddImm(d, 128),
                                           BranchNotZero(c, 6)})) {
            return found(H_Fill128, d, d, c, v, 7);
        }
    }
    return std::nullopt;
}

namespace {

std::optional<FloatLoop> MatchComplexMultiply(std::span<const u32> w) {
    constexpr std::size_t length = 33;
    if (w.size() < length) {
        return std::nullopt;
    }
    const u32 left = (w[0] >> 5) & 31, count = w[1] & 31, right = (w[2] >> 5) & 31, out = (w[22] >> 5) & 31;
    if (!Distinct(left, count, right, out)) {
        return std::nullopt;
    }
    if (!Same(w, std::array{LoadPairQ(0, 1, left, -64), SubsImm(count, count, 1), LoadPairQ(16, 17, right, -64), u32{0x6E30DC12},
                            u32{0x4EA1CE32}, u32{0x6E31DC00}, u32{0x4E21CE00}, LoadPairQ(2, 3, left, -32), LoadPairQ(4, 5, left, 0),
                            LoadPairQ(6, 7, left, 32), AddImm(left, 128), LoadPairQ(19, 20, right, -32), u32{0x6E33DC55}, u32{0x4EA3CE95},
                            u32{0x6E34DC42}, u32{0x4E23CE62}, LoadPairQ(22, 23, right, 0), u32{0x6E36DC98}, u32{0x4EA5CEF8},
                            LoadPairQ(25, 16, right, 32), u32{0x6E39DCC1}, u32{0x4EA7CE01}, StorePairQ(18, 0, out, -64), AddImm(right, 128),
                            u32{0x6E37DC80}, u32{0x4E25CEC0}, u32{0x6E30DCC4}, u32{0x4E27CF24}, StorePairQ(21, 2, out, -32),
                            StorePairQ(24, 0, out, 0), StorePairQ(1, 4, out, 32), AddImm(out, 128), BranchNotEqual(32)})) {
        return std::nullopt;
    }
    return FloatLoop{H_SplitComplexMultiply32, static_cast<s32>(left), static_cast<s32>(count), static_cast<s32>(right), static_cast<s32>(out),
                     length};
}

std::optional<FloatLoop> MatchComplexAdd(std::span<const u32> w) {
    constexpr std::size_t length = 21;
    if (w.size() < length) {
        return std::nullopt;
    }
    const u32 sum = w[0] & 31, addend = (w[0] >> 10) & 31, base = (w[0] >> 5) & 31, offset = ((w[0] >> 15) & 0x7f) * 8;
    const u32 chunk = w[1] & 31, index = (w[1] >> 5) & 31, lane = w[2] & 31, end = (w[4] >> 5) & 31;
    const u32 x = w[6] & 31, y = w[8] & 31;
    if (offset > 0x1f0 || x == y || !Distinct(base, sum, addend, index, chunk, lane, end)) {
        return std::nullopt;
    }
    if (!Same(w, std::array{LoadPairX(sum, addend, base, offset), ShiftRight2W(chunk, index), And3W(lane, index), Add1W(index),
                            CompareW(end, index), AddShift5(addend, addend, chunk), LoadSIndex(x, addend, lane),
                            AddShift5(addend, sum, chunk), LoadSIndex(y, addend, lane), AddS(x, x, y), StoreSIndex(x, addend, lane),
                            LoadPairX(sum, addend, base, offset), AddShift5(addend, addend, chunk), AddShift5(chunk, sum, chunk),
                            AddUxtw2(addend, addend, lane), AddUxtw2(chunk, chunk, lane), LoadS16(x, addend), LoadS16(y, chunk),
                            AddS(x, x, y), StoreS16(x, chunk), BranchNotEqual(20)})) {
        return std::nullopt;
    }
    return FloatLoop{H_SplitComplexAdd32, static_cast<s32>(base), static_cast<s32>(index), static_cast<s32>(end), static_cast<s32>(offset), length};
}

}

std::optional<FloatLoop> MatchFloatLoop(std::span<const u32> w) {
    if (const auto loop = MatchComplexAdd(w)) {
        return loop;
    }
    return MatchComplexMultiply(w);
}

}
