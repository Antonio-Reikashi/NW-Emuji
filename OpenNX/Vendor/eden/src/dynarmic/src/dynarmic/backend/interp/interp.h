// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <arm_neon.h>

#include <array>
#include <utility>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "common/common_types.h"
#include "dynarmic/backend/interp/counter_poll.h"
#include "dynarmic/backend/interp/loop_wait.h"
#include "dynarmic/interface/A64/config.h"
#include "dynarmic/interface/halt_reason.h"
#include "dynarmic/ir/cond.h"
#include "dynarmic/ir/location_descriptor.h"
#include "dynarmic/ir/opcodes.h"

namespace Dynarmic::A32 {
struct UserConfig;
}

namespace Dynarmic::IR {
class Block;
class Inst;
}

namespace Dynarmic::Backend::Interp {

#if defined(__has_attribute)
#    if __has_attribute(preserve_none)
#        define INTERP_CC __attribute__((preserve_none))
#    endif
#endif
#ifndef INTERP_CC
#    define INTERP_CC
#endif

#define INTERP_LIKELY(x) __builtin_expect(!!(x), 1)
#define INTERP_UNLIKELY(x) __builtin_expect(!!(x), 0)

struct alignas(8) Slot {
    u64 lo;
    u64 hi;
};

struct Op;
struct State;
struct Block;
class Engine;

using Off = s32;

struct Frame {
    u8* base;
    Slot& operator[](Off o) const {
        return *reinterpret_cast<Slot*>(base + o);
    }
};

typedef void(INTERP_CC* Handler)(const Op*, Frame, State*, u64);

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-anonymous-struct"
#pragma clang diagnostic ignored "-Wnested-anon-types"
struct Op {
    Handler fn;
    union {
        struct {
            Off d, a, b, c;
        };
        u64 w[2];
    };
    union {
        u64 imm;
        struct {
            Off e;
            u16 f;
            u8 g, h;
        };
    };
};
#pragma clang diagnostic pop
static_assert(sizeof(Op) == 32);

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wgnu-anonymous-struct"
#pragma clang diagnostic ignored "-Wnested-anon-types"
struct OpC {
    Handler fn;
    u16 d, a;
    union {
        struct {
            u16 b, c;
        };
        s32 imm;
    };
};
struct OpCE {
    Handler fn;
    u16 d, a, b, e;
};
struct OpCEa {
    Handler fn;
    u16 d, e, b, c;
};
struct OpCW {
    Handler fn;
    u16 d, e;
    s32 w[1];
};
#pragma clang diagnostic pop
struct OpCM {
    Handler fn;
    u16 d, a, c;
    s16 e;
};
struct OpCP {
    Handler fn;
    u16 d, a, b;
    s16 e;
};
static_assert(sizeof(OpC) == 16 && sizeof(OpCE) == 16 && sizeof(OpCEa) == 16 && sizeof(OpCW) == 16);
static_assert(sizeof(OpCM) == 16 && sizeof(OpCP) == 16);

enum class CompactLayout : u8 { DABC, DABCNoImm, DAImm, DAImmTrunc, DABE, DEBC, EW, ABImm, MemReadFollow, MemWriteFollow, MemReadIndexed, MemWriteIndexed };

void RegisterCompactForm(Handler full, Handler compact, CompactLayout layout);
void RegisterAccForm(Handler full, Handler acc_a, bool commutative = false, bool produces = true);

constexpr u32 store_count_shift = 48;

struct RSBEntry {
    u64 location;
    Block* block;
};
constexpr std::size_t rsb_count = 8;

struct FastEntry {
    u64 location;
    Block* block;
};
constexpr std::size_t fast_cache_size = 4096;
inline std::size_t FastIndex(u64 location) {
    return ((location >> 2) ^ (location >> 37)) & (fast_cache_size - 1);
}

struct Block {
    IR::LocationDescriptor location{0};
    u32 num_ops = 0;
    bool valid = true;
    u64 counts = 0;
    alignas(32) Op ops[1];
};
static_assert(offsetof(Block, ops) == 32);

struct LinkData {
    u64 location;
    u64 target;
};
static_assert(offsetof(Op, imm) == offsetof(Op, w) + 2 * sizeof(u64));

inline const LinkData* LinkOf(const Op* op) {
    return reinterpret_cast<const LinkData*>(&op->w[1]);
}

inline Block* LoadLink(const LinkData* link) {
#if defined(__has_feature)
#    if __has_feature(thread_sanitizer)
    return reinterpret_cast<Block*>(__atomic_load_n(&link->target, __ATOMIC_ACQUIRE));
#    endif
#endif
    return reinterpret_cast<Block*>(__atomic_load_n(&link->target, __ATOMIC_RELAXED));
}

struct alignas(16) State {
    std::array<u64, 31> reg{};
    u64 sp = 0;
    u64 pc = 0;
    u32 cpsr_nzcv = 0;
    alignas(16) std::array<u64, 64> vec{};
    u32 exclusive_state = 0;
    u32 fpsr = 0;
    u32 fpcr = 0;

    s64 ticks = 0;
    u64 executed_instructions = 0;
    u64 cycles_to_run = 0;
    volatile u32* halt_reason = nullptr;
    volatile u32 halt_word = 0;
    u32 check_bit = 0;
    u32 rsb_ptr = 0;
    u64 fpcr_location = 0;
    FastEntry* fast_cache = nullptr;
    std::array<RSBEntry, rsb_count> rsb{};
    std::array<u64, 8> page_entry{};
    CounterPoll poll;
    WrittenWords* written = nullptr;

    void** page_table = nullptr;
    u64 page_table_pointer_mask = 0;
    u64 page_table_marked_mask = 0;
    u32 page_table_index_bits = 0;
    u32 page_table_unused_top_bits = 0;
    u32 page_table_log2_stride = 3;
    u32 page_table_sign_extension = 0;
    u8 detect_misaligned = 0;
    bool page_table_silent_mirror = true;
    bool page_table_absolute_offset = false;
    bool page_table_has_sign_extension = false;
    bool misaligned_only_on_page_boundary = false;
    bool check_halt_on_memory_access = false;
    u8* fastmem_base = nullptr;
    u32 fastmem_address_space_bits = 64;
    bool fastmem_mirror = true;
    bool cycle_counting = true;

    Engine* engine = nullptr;
    A64::UserCallbacks* cb = nullptr;
    const A64::UserConfig* conf = nullptr;
    u64* tpidr_el0 = nullptr;
    const u64* tpidrro_el0 = nullptr;

    bool a32 = false;
    u32 cpsr_q = 0;
    u32 cpsr_ge = 0;
    u32 cpsr_jaifm = 0;
    u32 fpsr_nzcv = 0;
    const A32::UserConfig* a32_conf = nullptr;

    IR::LocationDescriptor GetLocationDescriptor() const;
    void SetFpcr(u32 value);
};

static_assert(offsetof(State, vec) - offsetof(State, cpsr_nzcv) >= sizeof(u64));

constexpr Off discard_slot = static_cast<Off>((sizeof(State) + 63) & ~std::size_t(63));

constexpr Off RegOffset(std::size_t reg) {
    return static_cast<Off>(offsetof(State, reg) + reg * sizeof(u64));
}
constexpr Off VecOffset(std::size_t vec) {
    return static_cast<Off>(offsetof(State, vec) + vec * 2 * sizeof(u64));
}
constexpr Off SPOffset() {
    return static_cast<Off>(offsetof(State, sp));
}

#define IH(name) static void name(const Op* op, Frame v, State* s, u64 pacc) INTERP_CC
#define IH_EXTERN(name) void name(const Op* op, Frame v, State* s, u64 pacc) INTERP_CC
inline constexpr Handler kNext = nullptr;

#define NEXT()                                                                                     \
    do {                                                                                           \
        if constexpr (kNext != nullptr) {                                                          \
            [[clang::musttail]] return kNext(reinterpret_cast<const Op*>(op + 1), v, s, pacc);     \
        } else {                                                                                   \
            [[clang::musttail]] return op[1].fn(reinterpret_cast<const Op*>(op + 1), v, s, pacc);  \
        }                                                                                          \
    } while (0)

#define IH_R(name) template<typename RecT, bool kAcc = false, Handler kNext = nullptr> static void name##_T(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC
#define R_OP const RecT* const op = reinterpret_cast<const RecT*>(op_)
#define IH_ACC(name) template<bool kAcc> static void name(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC
#define IH_EXTERN_R(name) void name(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC
#define NEXT_ACC(value)                                                                                 \
    do {                                                                                                \
        const u64 next_acc_ = (value);                                                                  \
        if constexpr (kNext != nullptr) {                                                               \
            [[clang::musttail]] return kNext(reinterpret_cast<const Op*>(op + 1), v, s, next_acc_);     \
        } else {                                                                                        \
            [[clang::musttail]] return op[1].fn(reinterpret_cast<const Op*>(op + 1), v, s, next_acc_);  \
        }                                                                                               \
    } while (0)
#define OPA_X (kAcc ? pacc : X(v, op->a))
#define OPA_W (kAcc ? static_cast<u32>(pacc) : W(v, op->a))
#define JUMP(target)                                                     \
    do {                                                                 \
        const Op* jump_target_ = (target);                               \
        [[clang::musttail]] return jump_target_->fn(jump_target_, v, s, pacc); \
    } while (0)
#define ENTER_BLOCK(blk)                                                         \
    do {                                                                         \
        Block* const enter_block_ = (blk);                                       \
        __atomic_store_n(&s->executed_instructions, s->executed_instructions + enter_block_->counts, __ATOMIC_RELAXED); \
        [[clang::musttail]] return enter_block_->ops[0].fn(enter_block_->ops, v, s, pacc); \
    } while (0)

inline u64& X(Frame v, Off i) {
    return v[i].lo;
}
inline u32 W(Frame v, Off i) {
    u32 value;
    std::memcpy(&value, v.base + i, sizeof(value));
    return value;
}
inline void SetW(Frame v, Off i, u32 x) {
    v[i].lo = x;
}
inline void SetX(Frame v, Off i, u64 x) {
    v[i].lo = x;
}
inline uint8x16_t Q(Frame v, Off i) {
    return vld1q_u8(reinterpret_cast<const u8*>(&v[i]));
}
inline void SetQ(Frame v, Off i, uint8x16_t x) {
    vst1q_u8(reinterpret_cast<u8*>(&v[i]), x);
}
inline void SetQ64(Frame v, Off i, u64 lo, u64 hi) {
    v[i].lo = lo;
    v[i].hi = hi;
}

inline u64 ReadHostFPSR() {
    u64 r;
    asm volatile("mrs %0, fpsr" : "=r"(r)::"memory");
    return r;
}
inline void WriteHostFPSR(u64 x) {
    asm volatile("msr fpsr, %0" ::"r"(x) : "memory");
}
inline u64 ReadHostFPCR() {
    u64 r;
    asm volatile("mrs %0, fpcr" : "=r"(r)::"memory");
    return r;
}
inline void WriteHostFPCR(u64 x) {
    asm volatile("msr fpcr, %0" ::"r"(x) : "memory");
}
struct FPCRSwitch {
    static constexpr u64 enter = u64{1} << 32;
    static constexpr u64 leave = 1;
    static u64 Make(u32 wanted, u32 block) { return (u64{wanted} << 32) | block | enter | leave; }
    static void Enter(u64 imm) {
        if (imm & enter) {
            WriteHostFPCR((imm >> 32) & ~u64{1});
        }
    }
    static void Leave(u64 imm) {
        if (imm & leave) {
            WriteHostFPCR(static_cast<u32>(imm) & ~u32{1});
        }
    }
};
class GuestFPCR {
public:
    explicit GuestFPCR(const State* s)
            : installed{ReadHostFPCR()}, other{installed != s->fpcr} {
        if (other) {
            WriteHostFPCR(s->fpcr);
        }
    }
    ~GuestFPCR() {
        if (other) {
            WriteHostFPCR(installed);
        }
    }
    GuestFPCR(const GuestFPCR&) = delete;
    GuestFPCR& operator=(const GuestFPCR&) = delete;

private:
    const u64 installed;
    const bool other;
};
inline void SpillFPSR(State* s) {
    s->fpsr |= static_cast<u32>(ReadHostFPSR());
    WriteHostFPSR(0);
}

bool ConditionPassed(u32 nzcv, IR::Cond cond);
extern const u16 condition_table[16];
inline bool CondPassed(u32 nzcv, u32 cond) {
    return (condition_table[cond] >> (nzcv >> 28)) & 1;
}
enum class ShiftedOperandKind : u32 { LSL = 0, LSR = 1, ASR = 2 };

inline u16 CondMask(IR::Cond cond) {
    return condition_table[static_cast<u32>(cond)];
}
inline bool MaskPassed(u32 nzcv, u32 mask) {
    return (mask >> (nzcv >> 28)) & 1;
}

inline bool HaltRequested(const State* s) {
    return __atomic_load_n(&s->halt_word, __ATOMIC_RELAXED) != 0;
}

IH_EXTERN(T_LinkResolve);
IH_EXTERN(T_Dispatch);

bool HasNarrowForm(IR::Opcode op);
Handler NarrowForm(Handler fn);
bool WritesSingleRegister(Handler fn);
bool WritesSingleResult(Handler fn);
bool ReadsSingles(Handler fn);

#define FOLLOW_LINK(link)                                                                                         \
    do {                                                                                                          \
        const LinkData* const follow_link_ = (link);                                                              \
        if (Block* const follow_block_ = LoadLink(follow_link_); INTERP_LIKELY(follow_block_ != nullptr)) {    \
            ENTER_BLOCK(follow_block_);                                                                           \
        }                                                                                                         \
        [[clang::musttail]] return T_LinkResolve(reinterpret_cast<const Op*>(follow_link_), v, s, pacc);       \
    } while (0)
#define FOLLOW_LINK_UNLESS_HALTED(link)                                                                           \
    do {                                                                                                          \
        const LinkData* const exit_link_ = (link);                                                                \
        if (INTERP_UNLIKELY(HaltRequested(s))) {                                                                  \
            [[clang::musttail]] return T_LinkResolve(reinterpret_cast<const Op*>(exit_link_), v, s, pacc);     \
        }                                                                                                         \
        FOLLOW_LINK(exit_link_);                                                                                  \
    } while (0)

#define TAKE_LINK(cond, then_op, else_op)                \
    do {                                                 \
        if (cond) {                                      \
            asm volatile("// then exit");                \
            FOLLOW_LINK_UNLESS_HALTED(LinkOf(then_op));  \
        }                                                \
        asm volatile("// else exit");                    \
        FOLLOW_LINK_UNLESS_HALTED(LinkOf(else_op));      \
    } while (0)
#define TAKE_COMPACT_EXIT(cond)                          \
    do {                                                 \
        if (cond) {                                      \
            asm volatile("// then exit");                \
            FOLLOW_LINK_UNLESS_HALTED(ExitLinks(op));    \
        }                                                \
        asm volatile("// else exit");                    \
        FOLLOW_LINK_UNLESS_HALTED(ExitLinks(op) + 1);    \
    } while (0)

struct CompactExit {
    OpC record;
    u32 covered = 0;
    u32 num_links = 0;
    std::array<u32, 2> links{};
};
inline const LinkData* ExitLinks(const OpC* op) {
    return reinterpret_cast<const LinkData*>(op + 1);
}
bool PackTestExit(const Op* op, bool acc, CompactExit& out);
bool PackCompareExit(const Op* op, bool acc, CompactExit& out);
bool PackCheckBitExit(const Op* op, CompactExit& out);

constexpr bool FitsU16(s64 x) {
    return x >= 0 && x <= 0xffff;
}
constexpr bool FitsS32(s64 x) {
    return x == static_cast<s32>(x);
}

#define FOR_EACH_CONDITION(M) \
    M(0, "eq") M(1, "ne") M(2, "cs") M(3, "cc") M(4, "mi") M(5, "pl") M(6, "vs") M(7, "vc") \
    M(8, "hi") M(9, "ls") M(10, "ge") M(11, "lt") M(12, "gt") M(13, "le")
constexpr u32 num_conditions = 14;

using AddFused = void (*)(Handler first, std::size_t first_bytes, Handler next, Handler fused);
void AddA64FusedPairs(AddFused add);
void AddDataFusedPairs(AddFused add);
void AddVectorFusedPairs(AddFused add);
void AddVectorFPFusedPairs(AddFused add);
void AddFloatingPointFusedPairs(AddFused add);
void AddMemoryFusedPairs(AddFused add);
Handler BroadcastElement32();
inline u32 ConditionOfMask(u32 mask) {
    u32 cond = 0;
    while (cond < num_conditions && condition_table[cond] != mask) {
        cond++;
    }
    return cond;
}

Handler FlagsThenBranch(Handler fn);
Handler BranchThenLinks(Handler fn, std::size_t& first_link);
Handler TestThenBranch(Handler fn);
Handler CheckBitBranchLinks(Handler fn);
Handler CompareThenBranch(Handler fn);
Handler CompareBranchLinks(Handler fn);
bool IsSetPC(Handler fn);
bool IsA32BranchExchange(Handler fn);
bool IsSetX(Handler fn);
bool IsSetXImm(Handler fn);
Handler SetCheckBitThenBranch(Handler fn);
std::size_t FuseMemoryPairs(Op* ops, std::size_t count);
std::size_t FuseRegisterRuns(Op* ops, std::size_t count);
u32 PackRegisterRun(const Op* op, OpC& out);
bool PackPair(const Op* op, Op& out, bool& is_full);

bool UsesFastPageTable(const A64::UserConfig& conf);
bool HasQuadLoads(const A64::UserConfig& conf);
bool UsesFastA32Layout(const A64::UserConfig& conf);
bool HasSingleLoads(const A64::UserConfig& conf);

void RewriteA32Block(IR::Block& block);
void SinkBaseUpdates(IR::Block& block);
u64 A32ExitLocation(const A32::UserConfig& conf, IR::LocationDescriptor location);
inline u64 A32BranchLocation(u32 target, u32 upper) {
    const u32 thumb = target & 1;
    return (u64{upper | thumb} << 32) | (target & (thumb ? 0xFFFF'FFFEu : 0xFFFF'FFFCu));
}

class LowerContext;
using LowerFn = void (*)(LowerContext& ctx, IR::Inst* inst);

void RegisterDataProcessing(LowerFn* table);
void RegisterA64(LowerFn* table);
void RegisterA32(LowerFn* table);
void RegisterPacked(LowerFn* table);
void RegisterMemory(LowerFn* table);
void RegisterFloatingPoint(LowerFn* table);
void RegisterVector(LowerFn* table);
void RegisterVectorFloatingPoint(LowerFn* table);
void RegisterSaturation(LowerFn* table);
void RegisterCrypto(LowerFn* table);

}
