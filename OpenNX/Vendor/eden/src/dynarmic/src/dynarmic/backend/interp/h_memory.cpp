// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <mutex>
#include <optional>
#include <type_traits>
#include <vector>

#include "common/container/unordered_map.h"
#include "common/container/unordered_set.h"
#include "dynarmic/backend/interp/engine.h"
#include "dynarmic/backend/interp/h_register.h"
#include "dynarmic/backend/interp/h_scalar.h"
#include "dynarmic/backend/interp/lower.h"
#include "dynarmic/common/atomic.h"
#include "dynarmic/frontend/A64/a64_location_descriptor.h"
#include "dynarmic/interface/exclusive_monitor.h"
#include "dynarmic/ir/acc_type.h"

namespace Dynarmic::Backend::Interp {

namespace {

using Opcode = IR::Opcode;
using Vector = A64::Vector;

template<std::size_t bits>
using UInt = std::conditional_t<bits == 8, u8, std::conditional_t<bits == 16, u16, std::conditional_t<bits == 32, u32, u64>>>;

inline void BarrierISH() {
    std::atomic_thread_fence(std::memory_order_seq_cst);
}

template<std::size_t bits, bool ordered>
inline bool CanAccessDirect(const u8* p) {
    if constexpr (ordered && bits > 8 && bits < 128) {
        return p != nullptr && (reinterpret_cast<uintptr_t>(p) & (bits / 8 - 1)) == 0;
    }
    return p != nullptr;
}

template<std::size_t bits>
inline u8* PageTableLookup(const State* s, u64 vaddr) {
    if constexpr (bits != 8) {
        if (s->detect_misaligned & bits) {
            if (!s->misaligned_only_on_page_boundary) {
                if (vaddr & (bits / 8 - 1)) {
                    return nullptr;
                }
            } else if ((vaddr & 0xfff) > 0x1000 - bits / 8) {
                return nullptr;
            }
        }
    }

    u64 index = vaddr >> 12;
    if (s->page_table_silent_mirror || s->page_table_unused_top_bits == 0) {
        index &= (u64(1) << s->page_table_index_bits) - 1;
    } else if (index >> s->page_table_index_bits) {
        return nullptr;
    }

    u64 entry = *reinterpret_cast<const u64*>(reinterpret_cast<const u8*>(s->page_table) + (index << s->page_table_log2_stride));
    if (entry & s->page_table_marked_mask) {
        return nullptr;
    }
    if (s->page_table_pointer_mask) {
        entry &= s->page_table_pointer_mask;
    }
    if (s->page_table_has_sign_extension) {
        const u32 shift = 63 - s->page_table_sign_extension;
        entry = static_cast<u64>(static_cast<s64>(entry << shift) >> shift);
    }
    if (entry == 0) {
        return nullptr;
    }
    return s->page_table_absolute_offset ? reinterpret_cast<u8*>(entry + vaddr) : reinterpret_cast<u8*>(entry + (vaddr & 0xfff));
}

template<std::size_t bits, bool ordered>
inline void HostLoad(const u8* p, Slot& out) {
    if constexpr (bits == 128) {
        std::memcpy(&out, p, 16);
        if constexpr (ordered) {
            BarrierISH();
        }
    } else {
        using T = UInt<bits>;
        T value;
        if constexpr (ordered) {
            value = __atomic_load_n(reinterpret_cast<const T*>(p), __ATOMIC_ACQUIRE);
        } else {
            std::memcpy(&value, p, sizeof(T));
        }
        out.lo = value;
    }
}

template<bool quad, u32 index_bits>
inline void SetLoaded(Frame v, Off d, u64 value) {
    if constexpr (quad && index_bits == 20) {
        const u32 word = static_cast<u32>(value);
        std::memcpy(v.base + d, &word, sizeof(word));
    } else if constexpr (quad) {
        SetQ64(v, d, value, 0);
    } else {
        SetX(v, d, value);
    }
}

template<std::size_t bits, bool ordered>
inline void HostStore(u8* p, const Slot& in) {
    if constexpr (bits == 128) {
        if constexpr (ordered) {
            BarrierISH();
        }
        std::memcpy(p, &in, 16);
        if constexpr (ordered) {
            BarrierISH();
        }
    } else {
        using T = UInt<bits>;
        T value;
        std::memcpy(&value, &in, sizeof(T));
        if constexpr (ordered) {
            __atomic_store_n(reinterpret_cast<T*>(p), value, __ATOMIC_RELEASE);
        } else {
            std::memcpy(p, &value, sizeof(T));
        }
    }
}

template<std::size_t bits, bool ordered>
inline u64 LoadScalar(const u8* p) {
    using T = UInt<bits>;
    T value;
    if constexpr (ordered) {
        value = __atomic_load_n(reinterpret_cast<const T*>(p), __ATOMIC_ACQUIRE);
    } else {
        std::memcpy(&value, p, sizeof(T));
    }
    return value;
}

template<typename R>
inline u64 RecordImm(const R* op) {
    if constexpr (std::is_same_v<R, Op>) {
        return op->imm;
    } else {
        return static_cast<u64>(static_cast<s64>(op->imm));
    }
}

template<typename R>
inline Off StoredValue(const R* op) {
    if constexpr (std::is_same_v<R, Op>) {
        return op->b;
    } else {
        return op->d;
    }
}

inline u64 AbortPC(const State* s, u64 location) {
    if (s->a32) {
        return A32ExitLocation(*s->a32_conf, IR::LocationDescriptor{location});
    }
    return A64::LocationDescriptor{IR::LocationDescriptor{location}}.PC();
}

template<std::size_t bits>
inline void CallbackRead(State* s, u64 vaddr, Slot& out) {
    const GuestFPCR guest_fpcr{s};
    SpillFPSR(s);
    if constexpr (bits == 128) {
        const Vector value = s->cb->MemoryRead128(vaddr);
        out.lo = value[0];
        out.hi = value[1];
    } else {
        out.lo = static_cast<UInt<bits>>(s->cb->MemoryRead(vaddr, bits / 8));
    }
    WriteHostFPSR(0);
}

template<std::size_t bits, bool quad, u32 index_bits>
inline u64 ReadThroughCallback(State* s, u64 vaddr, Frame v, Off d) {
    if constexpr (quad && index_bits == 20) {
        Slot value{};
        CallbackRead<bits>(s, vaddr, value);
        SetLoaded<quad, index_bits>(v, d, value.lo);
        return value.lo;
    } else {
        CallbackRead<bits>(s, vaddr, v[d]);
        if constexpr (quad) {
            v[d].hi = 0;
        }
        return v[d].lo;
    }
}

template<std::size_t bits>
inline void CallbackWrite(State* s, u64 vaddr, const Slot& in) {
    const GuestFPCR guest_fpcr{s};
    SpillFPSR(s);
    if (s->written != nullptr) [[unlikely]] {
        s->written->Note(*s, vaddr, bits / 8, false);
    }
    if constexpr (bits == 128) {
        s->cb->MemoryWrite128(vaddr, Vector{in.lo, in.hi});
    } else {
        s->cb->MemoryWrite(vaddr, static_cast<UInt<bits>>(in.lo), bits / 8);
    }
    WriteHostFPSR(0);
}

template<std::size_t bits, bool ordered>
IH_EXTERN(H_Read) {
    const u64 vaddr = X(v, op->a);
    if (const u8* p = PageTableLookup<bits>(s, vaddr); INTERP_LIKELY((CanAccessDirect<bits, ordered>(p)))) {
        HostLoad<bits, ordered>(p, v[op->d]);
        NEXT();
    }
    CallbackRead<bits>(s, vaddr, v[op->d]);
    if constexpr (ordered) {
        BarrierISH();
    }
    if (s->check_halt_on_memory_access && (Atomic::Load(&s->halt_word) & static_cast<u32>(HaltReason::MemoryAbort))) {
        s->pc = AbortPC(s, op->imm);
        return;
    }
    NEXT();
}

template<std::size_t bits, bool ordered>
IH_EXTERN(H_Write) {
    const u64 vaddr = X(v, op->a);
    if (u8* p = PageTableLookup<bits>(s, vaddr); INTERP_LIKELY((CanAccessDirect<bits, ordered>(p)))) {
        HostStore<bits, ordered>(p, v[op->b]);
        NEXT();
    }
    if constexpr (ordered) {
        BarrierISH();
    }
    CallbackWrite<bits>(s, vaddr, v[op->b]);
    if constexpr (ordered) {
        BarrierISH();
    }
    if (s->check_halt_on_memory_access && (Atomic::Load(&s->halt_word) & static_cast<u32>(HaltReason::MemoryAbort))) {
        s->pc = AbortPC(s, op->imm);
        return;
    }
    NEXT();
}

constexpr u64 known_pointer_mask = 0x00FF'FFFF'FFFF'F000ull;
constexpr u32 known_sign_bit = 55;

template<bool sign_extend>
inline u64 KnownEntryAt(const State* s, u64 vaddr) {
    u64 entry = static_cast<u64*>(static_cast<void*>(s->page_table))[vaddr >> 12];
    if (entry & 1) {
        return 0;
    }
    entry &= known_pointer_mask;
    if constexpr (sign_extend) {
        entry = static_cast<u64>(static_cast<s64>(entry << (63 - known_sign_bit)) >> (63 - known_sign_bit));
    }
    return entry;
}

template<std::size_t bits, bool check_misaligned, bool sign_extend, u32 index_bits>
inline u64 KnownPageEntry(const State* s, u64 vaddr) {
    constexpr u64 range_mask = ~((u64(1) << (12 + index_bits)) - 1);
    constexpr u64 align_mask = bits != 8 && check_misaligned ? bits / 8 - 1 : 0;
    if (INTERP_UNLIKELY(vaddr & (range_mask | align_mask))) {
        if (vaddr & range_mask) {
            return 0;
        }
        if (check_misaligned && (vaddr & 0xfff) > 0x1000 - bits / 8) {
            return 0;
        }
    }
    return KnownEntryAt<sign_extend>(s, vaddr);
}

template<std::size_t bits, bool check_misaligned, bool sign_extend, u32 index_bits, bool ordered = false>
inline u64 FastPageEntry(const State* s, u64 vaddr) {
    if constexpr (index_bits != 0) {
        if constexpr (ordered && bits > 8 && bits < 128) {
            constexpr u64 mask = ~((u64{1} << (12 + index_bits)) - 1) | (bits / 8 - 1);
            return INTERP_UNLIKELY(vaddr & mask) ? 0 : KnownEntryAt<sign_extend>(s, vaddr);
        }
        return KnownPageEntry<bits, check_misaligned, sign_extend, index_bits>(s, vaddr);
    }
    if constexpr (bits != 8 && check_misaligned) {
        if ((vaddr & 0xfff) > 0x1000 - bits / 8) {
            return 0;
        }
    }
    const u64 index = vaddr >> 12;
    if (index >> s->page_table_index_bits) {
        return 0;
    }
    u64 entry = static_cast<u64*>(static_cast<void*>(s->page_table))[index];
    if (entry & s->page_table_marked_mask) {
        return 0;
    }
    entry &= s->page_table_pointer_mask;
    if constexpr (sign_extend) {
        const u32 shift = 63 - s->page_table_sign_extension;
        entry = static_cast<u64>(static_cast<s64>(entry << shift) >> shift);
    }
    if constexpr (ordered && bits > 8 && bits < 128) {
        if ((entry + vaddr) & (bits / 8 - 1)) {
            return 0;
        }
    }
    return entry;
}

template<u32 index_bits, bool offset, typename R>
inline u64 AccessAddress(u64 base, const R* op) {
    const u64 address = offset ? base + RecordImm(op) : base;
    if constexpr (index_bits == 20) {
        return static_cast<u32>(address);
    }
    return address;
}

template<std::size_t bits, bool ordered, bool check_misaligned, bool sign_extend, bool offset, u32 index_bits, typename R = Op, bool kAcc = false, bool quad = false, Handler kNext = nullptr>
void H_ReadFast(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC {
    const R* const op = reinterpret_cast<const R*>(op_);
    const u64 base = kAcc ? pacc : X(v, op->a);
    const u64 vaddr = AccessAddress<index_bits, offset>(base, op);
    if (const u64 entry = FastPageEntry<bits, check_misaligned, sign_extend, index_bits, ordered>(s, vaddr); INTERP_LIKELY(entry != 0)) {
        if constexpr (bits <= 64) {
            const u64 value = LoadScalar<bits, ordered>(reinterpret_cast<const u8*>(entry + vaddr));
            SetLoaded<quad, index_bits>(v, op->d, value);
            NEXT_ACC(value);
        } else {
            HostLoad<bits, ordered>(reinterpret_cast<const u8*>(entry + vaddr), v[op->d]);
            NEXT();
        }
    }
    const u64 loaded = ReadThroughCallback<bits, quad, index_bits>(s, vaddr, v, op->d);
    if constexpr (ordered) {
        BarrierISH();
    }
    if constexpr (!offset) {
        if (s->check_halt_on_memory_access && (Atomic::Load(&s->halt_word) & static_cast<u32>(HaltReason::MemoryAbort))) {
            s->pc = AbortPC(s, RecordImm(op));
            return;
        }
    }
    if constexpr (bits <= 64) {
        NEXT_ACC(loaded);
    } else {
        NEXT();
    }
}

template<std::size_t bits, bool ordered, bool check_misaligned, bool sign_extend, bool offset, u32 index_bits, typename R = Op, bool kAcc = false, Handler kNext = nullptr>
void H_WriteFast(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC {
    const R* const op = reinterpret_cast<const R*>(op_);
    const u64 base = kAcc ? pacc : X(v, op->a);
    const u64 vaddr = AccessAddress<index_bits, offset>(base, op);
    if (const u64 entry = FastPageEntry<bits, check_misaligned, sign_extend, index_bits, ordered>(s, vaddr); INTERP_LIKELY(entry != 0)) {
        HostStore<bits, ordered>(reinterpret_cast<u8*>(entry + vaddr), v[StoredValue(op)]);
        NEXT();
    }
    if constexpr (ordered) {
        BarrierISH();
    }
    CallbackWrite<bits>(s, vaddr, v[StoredValue(op)]);
    if constexpr (ordered) {
        BarrierISH();
    }
    if constexpr (!offset) {
        if (s->check_halt_on_memory_access && (Atomic::Load(&s->halt_word) & static_cast<u32>(HaltReason::MemoryAbort))) {
            s->pc = AbortPC(s, RecordImm(op));
            return;
        }
    }
    NEXT();
}

template<std::size_t bits, u32 index_bits>
inline bool PairInOnePage(u64 vaddr) {
    constexpr u64 bytes = bits / 8;
    constexpr u64 range_mask = ~((u64(1) << (12 + index_bits)) - 1);
    if (INTERP_LIKELY(!(vaddr & (range_mask | (2 * bytes - 1))))) {
        return true;
    }
    return !(vaddr & range_mask) && (vaddr & 0xfff) <= 0x1000 - 2 * bytes;
}

template<std::size_t bits, u32 to>
inline void ExtendLoaded(Slot& slot) {
    if constexpr (to == 32) {
        slot.lo = static_cast<u32>(static_cast<s32>(static_cast<std::make_signed_t<UInt<bits>>>(slot.lo)));
    } else if constexpr (to == 64) {
        slot.lo = static_cast<u64>(static_cast<s64>(static_cast<std::make_signed_t<UInt<bits>>>(slot.lo)));
    }
}

template<std::size_t bits, u32 to, bool check_misaligned, bool sign_extend, bool offset, u32 index_bits, Handler kNext = nullptr>
IH(H_ReadExtended) {
    const u64 vaddr = AccessAddress<index_bits, offset>(X(v, op->a), op);
    if (const u64 entry = FastPageEntry<bits, check_misaligned, sign_extend, index_bits>(s, vaddr); INTERP_LIKELY(entry != 0)) {
        using S = std::make_signed_t<UInt<bits>>;
        S value;
        std::memcpy(&value, reinterpret_cast<const u8*>(entry + vaddr), sizeof(S));
        const u64 extended = to == 32 ? static_cast<u64>(static_cast<u32>(static_cast<s32>(value))) : static_cast<u64>(static_cast<s64>(value));
        SetX(v, op->d, extended);
        NEXT_ACC(extended);
    }
    CallbackRead<bits>(s, vaddr, v[op->d]);
    ExtendLoaded<bits, to>(v[op->d]);
    NEXT_ACC(X(v, op->d));
}

using IndexExtension = FusedIndexAddress::Extension;
template<IndexExtension ext>
inline u64 ExtendIndex(u64 index) {
    if constexpr (ext == IndexExtension::UXTW) {
        return static_cast<u32>(index);
    } else if constexpr (ext == IndexExtension::SXTW) {
        return static_cast<u64>(static_cast<s64>(static_cast<s32>(index)));
    }
    return index;
}

template<bool write, typename R>
inline Off IndexSlot(const R* op) {
    if constexpr (std::is_same_v<R, Op>) {
        return write ? op->c : op->b;
    } else {
        return op->c;
    }
}

template<typename R>
inline u64 IndexedAddress(const R* op, Frame v, Off index, u64 (*extend)(u64)) {
    if constexpr (std::is_same_v<R, Op>) {
        return X(v, op->a) + (extend(X(v, index)) << op->imm);
    } else {
        return X(v, op->a) + (extend(X(v, index)) << op->e);
    }
}

template<std::size_t bits, u32 to, bool check_misaligned, bool sign_extend, u32 index_bits,
         IndexExtension ext = IndexExtension::None, typename R = Op, bool quad = false, Handler kNext = nullptr>
static void H_ReadIndexed(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC {
    const R* const op = reinterpret_cast<const R*>(op_);
    const u64 address = IndexedAddress(op, v, IndexSlot<false>(op), ExtendIndex<ext>);
    const u64 vaddr = index_bits == 20 ? static_cast<u32>(address) : address;
    if (const u64 entry = FastPageEntry<bits, check_misaligned, sign_extend, index_bits>(s, vaddr); INTERP_LIKELY(entry != 0)) {
        if constexpr (to != 0) {
            using S = std::make_signed_t<UInt<bits>>;
            S value;
            std::memcpy(&value, reinterpret_cast<const u8*>(entry + vaddr), sizeof(S));
            const u64 extended = to == 32 ? static_cast<u64>(static_cast<u32>(static_cast<s32>(value))) : static_cast<u64>(static_cast<s64>(value));
            SetX(v, op->d, extended);
            NEXT_ACC(extended);
        } else if constexpr (bits <= 64) {
            const u64 value = LoadScalar<bits, false>(reinterpret_cast<const u8*>(entry + vaddr));
            SetLoaded<quad, index_bits>(v, op->d, value);
            NEXT_ACC(value);
        } else {
            HostLoad<bits, false>(reinterpret_cast<const u8*>(entry + vaddr), v[op->d]);
            NEXT();
        }
    }
    const u64 loaded = ReadThroughCallback<bits, quad, index_bits>(s, vaddr, v, op->d);
    if constexpr (to != 0) {
        ExtendLoaded<bits, to>(v[op->d]);
        NEXT_ACC(X(v, op->d));
    } else if constexpr (bits <= 64) {
        NEXT_ACC(loaded);
    } else {
        NEXT();
    }
}

template<std::size_t bits, bool check_misaligned, bool sign_extend, u32 index_bits,
         IndexExtension ext = IndexExtension::None, typename R = Op, Handler kNext = nullptr>
static void H_WriteIndexed(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC {
    const R* const op = reinterpret_cast<const R*>(op_);
    const u64 address = IndexedAddress(op, v, IndexSlot<true>(op), ExtendIndex<ext>);
    const u64 vaddr = index_bits == 20 ? static_cast<u32>(address) : address;
    if (const u64 entry = FastPageEntry<bits, check_misaligned, sign_extend, index_bits>(s, vaddr); INTERP_LIKELY(entry != 0)) {
        HostStore<bits, false>(reinterpret_cast<u8*>(entry + vaddr), v[StoredValue(op)]);
        NEXT();
    }
    CallbackWrite<bits>(s, vaddr, v[StoredValue(op)]);
    NEXT();
}

template<std::size_t bits, bool check_misaligned, bool sign_extend, u32 index_bits, bool quad, Handler kNext = nullptr>
IH(H_ReadConstant) {
    const u64 vaddr = op->imm;
    if (const u64 entry = FastPageEntry<bits, check_misaligned, sign_extend, index_bits>(s, vaddr); INTERP_LIKELY(entry != 0)) {
        if constexpr (bits <= 64) {
            const u64 value = LoadScalar<bits, false>(reinterpret_cast<const u8*>(entry + vaddr));
            SetLoaded<quad, index_bits>(v, op->d, value);
            NEXT_ACC(value);
        } else {
            HostLoad<bits, false>(reinterpret_cast<const u8*>(entry + vaddr), v[op->d]);
            NEXT();
        }
    }
    const u64 loaded = ReadThroughCallback<bits, quad, index_bits>(s, vaddr, v, op->d);
    if constexpr (bits <= 64) {
        NEXT_ACC(loaded);
    } else {
        NEXT();
    }
}

inline u64 GroupEntry(u64 entry, u64 vaddr, u32 info) {
    const u64 lowest = vaddr - (info >> 16);
    return (lowest & 0xfff) <= (info & 0xffff) ? entry : 0;
}

template<std::size_t bits, bool check_misaligned, bool sign_extend, bool offset, u32 index_bits, bool quad = false>
IH(H_ReadLead) {
    const u64 vaddr = offset ? X(v, op->a) + op->imm : X(v, op->a);
    const u64 entry = KnownPageEntry<bits, check_misaligned, sign_extend, index_bits>(s, vaddr);
    SetX(v, op->c, GroupEntry(entry, vaddr, static_cast<u32>(op->b)));
    if (INTERP_LIKELY(entry != 0)) {
        if constexpr (bits <= 64) {
            const u64 value = LoadScalar<bits, false>(reinterpret_cast<const u8*>(entry + vaddr));
            SetLoaded<quad, index_bits>(v, op->d, value);
            NEXT_ACC(value);
        } else {
            HostLoad<bits, false>(reinterpret_cast<const u8*>(entry + vaddr), v[op->d]);
            NEXT();
        }
    }
    const u64 loaded = ReadThroughCallback<bits, quad, index_bits>(s, vaddr, v, op->d);
    if constexpr (bits <= 64) {
        NEXT_ACC(loaded);
    } else {
        NEXT();
    }
}

template<std::size_t bits, bool check_misaligned, bool sign_extend, bool offset, u32 index_bits, Handler kNext = nullptr>
IH(H_WriteLead) {
    const u64 vaddr = offset ? X(v, op->a) + op->imm : X(v, op->a);
    const u64 entry = KnownPageEntry<bits, check_misaligned, sign_extend, index_bits>(s, vaddr);
    SetX(v, op->c, GroupEntry(entry, vaddr, static_cast<u32>(op->d)));
    if (INTERP_LIKELY(entry != 0)) {
        HostStore<bits, false>(reinterpret_cast<u8*>(entry + vaddr), v[op->b]);
        NEXT();
    }
    CallbackWrite<bits>(s, vaddr, v[op->b]);
    NEXT();
}

template<typename R>
inline u64 FollowOffset(const R* op) {
    if constexpr (std::is_same_v<R, Op>) {
        return op->imm;
    } else {
        return static_cast<u64>(static_cast<s64>(op->e));
    }
}

template<std::size_t bits, bool check_misaligned, bool sign_extend, u32 index_bits>
inline void ReadOne(State* s, u64 vaddr, Slot& out) {
    if (const u64 entry = FastPageEntry<bits, check_misaligned, sign_extend, index_bits>(s, vaddr); INTERP_LIKELY(entry != 0)) {
        HostLoad<bits, false>(reinterpret_cast<const u8*>(entry + vaddr), out);
    } else {
        CallbackRead<bits>(s, vaddr, out);
    }
}
template<std::size_t bits, bool quad, bool check_misaligned, bool sign_extend, u32 index_bits>
inline u64 ReadInto(State* s, u64 vaddr, Frame v, Off d) {
    if constexpr (quad && index_bits == 20) {
        Slot value{};
        ReadOne<bits, check_misaligned, sign_extend, index_bits>(s, vaddr, value);
        SetLoaded<quad, index_bits>(v, d, value.lo);
        return value.lo;
    } else {
        ReadOne<bits, check_misaligned, sign_extend, index_bits>(s, vaddr, v[d]);
        if constexpr (quad) {
            v[d].hi = 0;
        }
        return v[d].lo;
    }
}
template<std::size_t bits, bool check_misaligned, bool sign_extend, u32 index_bits>
inline void WriteOne(State* s, u64 vaddr, const Slot& in) {
    if (const u64 entry = FastPageEntry<bits, check_misaligned, sign_extend, index_bits>(s, vaddr); INTERP_LIKELY(entry != 0)) {
        HostStore<bits, false>(reinterpret_cast<u8*>(entry + vaddr), in);
    } else {
        CallbackWrite<bits>(s, vaddr, in);
    }
}

template<std::size_t bits, bool check_misaligned, bool sign_extend, bool offset, u32 index_bits, typename R, bool quad>
[[gnu::noinline]] void H_ReadFollowSlow(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC {
    const R* const op = reinterpret_cast<const R*>(op_);
    const u64 loaded = ReadInto<bits, quad, check_misaligned, sign_extend, index_bits>(s, X(v, op->a) + (offset ? FollowOffset(op) : 0), v, op->d);
    if constexpr (bits <= 64) {
        NEXT_ACC(loaded);
    } else {
        NEXT();
    }
}
template<std::size_t bits, bool check_misaligned, bool sign_extend, bool offset, u32 index_bits, typename R>
[[gnu::noinline]] void H_WriteFollowSlow(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC {
    const R* const op = reinterpret_cast<const R*>(op_);
    WriteOne<bits, check_misaligned, sign_extend, index_bits>(s, X(v, op->a) + (offset ? FollowOffset(op) : 0), v[StoredValue(op)]);
    NEXT();
}

template<std::size_t bits, bool check_misaligned, bool sign_extend, bool offset, u32 index_bits, typename R = Op, bool quad = false, Handler kNext = nullptr>
static void H_ReadFollow(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC {
    const R* const op = reinterpret_cast<const R*>(op_);
    const u64 vaddr = X(v, op->a) + (offset ? FollowOffset(op) : 0);
    if (const u64 entry = X(v, op->c); INTERP_LIKELY(entry != 0)) {
        if constexpr (bits <= 64) {
            const u64 value = LoadScalar<bits, false>(reinterpret_cast<const u8*>(entry + vaddr));
            SetLoaded<quad, index_bits>(v, op->d, value);
            NEXT_ACC(value);
        } else {
            HostLoad<bits, false>(reinterpret_cast<const u8*>(entry + vaddr), v[op->d]);
            NEXT();
        }
    }
    [[clang::musttail]] return H_ReadFollowSlow<bits, check_misaligned, sign_extend, offset, index_bits, R, quad>(op_, v, s, pacc);
}

template<std::size_t bits, bool check_misaligned, bool sign_extend, bool offset, u32 index_bits, typename R = Op, Handler kNext = nullptr>
static void H_WriteFollow(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC {
    const R* const op = reinterpret_cast<const R*>(op_);
    const u64 vaddr = X(v, op->a) + (offset ? FollowOffset(op) : 0);
    if (const u64 entry = X(v, op->c); INTERP_LIKELY(entry != 0)) {
        HostStore<bits, false>(reinterpret_cast<u8*>(entry + vaddr), v[StoredValue(op)]);
        NEXT();
    }
    [[clang::musttail]] return H_WriteFollowSlow<bits, check_misaligned, sign_extend, offset, index_bits, R>(op_, v, s, pacc);
}

enum class PairRole { Plain, Lead, Follow };

template<PairRole role>
struct PackedPair {
    using Rec = std::conditional_t<role == PairRole::Lead, Op, OpCP>;
    static u64 Offset(const Rec* op) {
        if constexpr (role == PairRole::Lead) {
            return static_cast<u64>(static_cast<s64>(op->e));
        } else {
            return static_cast<u64>(static_cast<s64>(op->e >> 3) * 4);
        }
    }
};

template<u32 index_bits>
inline u64 WrapAddress(u64 address) {
    return index_bits == 20 ? static_cast<u32>(address) : address;
}

template<std::size_t bits, bool write, PairRole role, bool check_misaligned, bool sign_extend, u32 index_bits, bool quad>
[[gnu::noinline]] void H_PackedPairSlow(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC {
    using Rec = typename PackedPair<role>::Rec;
    const Rec* const op = reinterpret_cast<const Rec*>(op_);
    const u64 vaddr = WrapAddress<index_bits>(X(v, op->a) + PackedPair<role>::Offset(op));
    const u64 second = WrapAddress<index_bits>(vaddr + bits / 8);
    if constexpr (role == PairRole::Lead) {
        const u64 entry = KnownPageEntry<bits, check_misaligned, sign_extend, index_bits>(s, vaddr);
        SetX(v, op->c, GroupEntry(entry, vaddr, static_cast<u32>(op->imm >> 32)));
    }
    if constexpr (write) {
        WriteOne<bits, check_misaligned, sign_extend, index_bits>(s, vaddr, v[op->d]);
        WriteOne<bits, check_misaligned, sign_extend, index_bits>(s, second, v[op->b]);
        NEXT();
    } else {
        ReadInto<bits, quad, check_misaligned, sign_extend, index_bits>(s, vaddr, v, op->d);
        const u64 loaded = ReadInto<bits, quad, check_misaligned, sign_extend, index_bits>(s, second, v, op->b);
        if constexpr (bits <= 64) {
            NEXT_ACC(loaded);
        } else {
            NEXT();
        }
    }
}

template<std::size_t bits, bool write, PairRole role, bool check_misaligned, bool sign_extend, u32 index_bits, bool quad, Handler kNext = nullptr>
void H_PackedPair(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC {
    using Rec = typename PackedPair<role>::Rec;
    const Rec* const op = reinterpret_cast<const Rec*>(op_);
    constexpr u64 bytes = bits / 8;
    const u64 vaddr = X(v, op->a) + PackedPair<role>::Offset(op);
    u64 entry;
    if constexpr (role == PairRole::Follow) {
        entry = s->page_entry[op->e & 7];
    } else {
        if (!PairInOnePage<bits, index_bits>(vaddr)) {
            [[clang::musttail]] return H_PackedPairSlow<bits, write, role, check_misaligned, sign_extend, index_bits, quad>(op_, v, s, pacc);
        }
        entry = KnownEntryAt<sign_extend>(s, vaddr);
    }
    if (INTERP_UNLIKELY(entry == 0)) {
        [[clang::musttail]] return H_PackedPairSlow<bits, write, role, check_misaligned, sign_extend, index_bits, quad>(op_, v, s, pacc);
    }
    if constexpr (role == PairRole::Lead) {
        SetX(v, op->c, GroupEntry(entry, vaddr, static_cast<u32>(op->imm >> 32)));
    }
    if constexpr (write) {
        u8* const p = reinterpret_cast<u8*>(entry + vaddr);
        HostStore<bits, false>(p, v[op->d]);
        HostStore<bits, false>(p + bytes, v[op->b]);
        NEXT();
    } else {
        const u8* const p = reinterpret_cast<const u8*>(entry + vaddr);
        if constexpr (bits <= 64) {
            SetLoaded<quad, index_bits>(v, op->d, LoadScalar<bits, false>(p));
            const u64 value = LoadScalar<bits, false>(p + bytes);
            SetLoaded<quad, index_bits>(v, op->b, value);
            NEXT_ACC(value);
        } else {
            HostLoad<bits, false>(p, v[op->d]);
            HostLoad<bits, false>(p + bytes, v[op->b]);
            NEXT();
        }
    }
}

constexpr u32 min_run = 2;
constexpr u32 max_run = 14;

template<u32 count, bool write, bool apart>
struct RegisterRun {
    static constexpr u32 total = count + (apart ? 1 : 0);

    static Off SlotOf(const OpCP* op, u32 i) {
        return i < count ? op->d + static_cast<Off>(i * sizeof(u64)) : op->b;
    }
    static u64 Address(const OpCP* op, Frame v) {
        return static_cast<u32>(X(v, op->a) + static_cast<u64>(static_cast<s64>(op->e) * 4));
    }

    [[gnu::noinline]] static void Slow(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC {
        const OpCP* const op = reinterpret_cast<const OpCP*>(op_);
        const u64 first = Address(op, v);
        for (u32 i = 0; i < total; i++) {
            const u64 vaddr = WrapAddress<20>(first + i * sizeof(u32));
            if constexpr (write) {
                WriteOne<32, true, true, 20>(s, vaddr, v[SlotOf(op, i)]);
            } else {
                ReadOne<32, true, true, 20>(s, vaddr, v[SlotOf(op, i)]);
            }
        }
        if constexpr (write) {
            NEXT();
        } else {
            NEXT_ACC(X(v, SlotOf(op, total - 1)));
        }
    }

    static void Run(const Op* op_, Frame v, State* s, u64 pacc) INTERP_CC {
        const OpCP* const op = reinterpret_cast<const OpCP*>(op_);
        const u64 vaddr = Address(op, v);
        if (INTERP_UNLIKELY((vaddr & 0xfff) > 0x1000 - total * sizeof(u32))) {
            [[clang::musttail]] return Slow(op_, v, s, pacc);
        }
        const u64 entry = KnownEntryAt<true>(s, vaddr);
        if (INTERP_UNLIKELY(entry == 0)) {
            [[clang::musttail]] return Slow(op_, v, s, pacc);
        }
        if constexpr (write) {
            u8* const p = reinterpret_cast<u8*>(entry + vaddr);
            for (u32 i = 0; i < total; i++) {
                const u32 value = W(v, SlotOf(op, i));
                std::memcpy(p + i * sizeof(u32), &value, sizeof(value));
            }
            NEXT();
        } else {
            const u8* const p = reinterpret_cast<const u8*>(entry + vaddr);
            u64* const r = &X(v, op->d);
            u32 i = 0;
            for (; i + 4 <= count; i += 4) {
                const uint32x4_t words = vreinterpretq_u32_u8(vld1q_u8(p + i * sizeof(u32)));
                vst1q_u64(r + i, vmovl_u32(vget_low_u32(words)));
                vst1q_u64(r + i + 2, vmovl_high_u32(words));
            }
            if (i + 2 <= count) {
                vst1q_u64(r + i, vmovl_u32(vreinterpret_u32_u8(vld1_u8(p + i * sizeof(u32)))));
                i += 2;
            }
            if (i < count) {
                r[i] = LoadScalar<32, false>(p + i * sizeof(u32));
            }
            if constexpr (apart) {
                const u64 value = LoadScalar<32, false>(p + count * sizeof(u32));
                SetX(v, op->b, value);
                NEXT_ACC(value);
            } else {
                NEXT_ACC(r[count - 1]);
            }
        }
    }
};

template<bool write, bool apart, u32... counts>
constexpr std::array<Handler, sizeof...(counts)> RegisterRunHandlers(std::integer_sequence<u32, counts...>) {
    return {RegisterRun<min_run + counts, write, apart>::Run...};
}
using RunCounts = std::make_integer_sequence<u32, max_run - min_run + 1>;
constexpr std::array<std::array<std::array<Handler, max_run - min_run + 1>, 2>, 2> register_runs{{
    {{RegisterRunHandlers<false, false>(RunCounts{}), RegisterRunHandlers<false, true>(RunCounts{})}},
    {{RegisterRunHandlers<true, false>(RunCounts{}), RegisterRunHandlers<true, true>(RunCounts{})}},
}};

struct RunShape {
    u32 count;
    bool write;
    bool apart;
};
const ::Common::unordered_map<Handler, RunShape>& RunsByHandler() {
    static const ::Common::unordered_map<Handler, RunShape> runs = [] {
        ::Common::unordered_map<Handler, RunShape> r;
        for (u32 write = 0; write < 2; write++) {
            for (u32 apart = 0; apart < 2; apart++) {
                for (u32 i = 0; i < register_runs[write][apart].size(); i++) {
                    r.emplace(register_runs[write][apart][i], RunShape{min_run + i, write != 0, apart != 0});
                }
            }
        }
        return r;
    }();
    return runs;
}

struct PairEntry {
    Handler first;
    Handler second;
    Handler pair;
    u32 bytes;
    bool write;
    bool first_without_offset;
    PairRole role;
};

template<std::size_t bits, bool check_misaligned, bool sign_extend, u32 index_bits, bool quad>
constexpr std::array<PairEntry, 6> LoadPairEntries() {
    constexpr u32 bytes = bits / 8;
    constexpr Handler read = H_ReadFast<bits, false, check_misaligned, sign_extend, true, index_bits, Op, false, quad>;
    constexpr Handler read_base = H_ReadFast<bits, false, check_misaligned, sign_extend, false, index_bits, Op, false, quad>;
    constexpr Handler lead = H_ReadLead<bits, check_misaligned, sign_extend, true, index_bits, quad>;
    constexpr Handler lead_base = H_ReadLead<bits, check_misaligned, sign_extend, false, index_bits, quad>;
    constexpr Handler follow = H_ReadFollow<bits, check_misaligned, sign_extend, true, index_bits, Op, quad>;
    constexpr Handler follow_base = H_ReadFollow<bits, check_misaligned, sign_extend, false, index_bits, Op, quad>;
    constexpr Handler pair = H_PackedPair<bits, false, PairRole::Plain, check_misaligned, sign_extend, index_bits, quad>;
    constexpr Handler pair_lead = H_PackedPair<bits, false, PairRole::Lead, check_misaligned, sign_extend, index_bits, quad>;
    constexpr Handler pair_follow = H_PackedPair<bits, false, PairRole::Follow, check_misaligned, sign_extend, index_bits, quad>;
    return {{
        {read, read, pair, bytes, false, false, PairRole::Plain},
        {read_base, read, pair, bytes, false, true, PairRole::Plain},
        {lead, follow, pair_lead, bytes, false, false, PairRole::Lead},
        {lead_base, follow, pair_lead, bytes, false, true, PairRole::Lead},
        {follow, follow, pair_follow, bytes, false, false, PairRole::Follow},
        {follow_base, follow, pair_follow, bytes, false, true, PairRole::Follow},
    }};
}

template<std::size_t bits, bool check_misaligned, bool sign_extend, u32 index_bits>
constexpr std::array<PairEntry, 6> StorePairEntries() {
    constexpr u32 bytes = bits / 8;
    constexpr Handler write = H_WriteFast<bits, false, check_misaligned, sign_extend, true, index_bits>;
    constexpr Handler write_base = H_WriteFast<bits, false, check_misaligned, sign_extend, false, index_bits>;
    constexpr Handler lead = H_WriteLead<bits, check_misaligned, sign_extend, true, index_bits>;
    constexpr Handler lead_base = H_WriteLead<bits, check_misaligned, sign_extend, false, index_bits>;
    constexpr Handler follow = H_WriteFollow<bits, check_misaligned, sign_extend, true, index_bits>;
    constexpr Handler follow_base = H_WriteFollow<bits, check_misaligned, sign_extend, false, index_bits>;
    constexpr Handler pair = H_PackedPair<bits, true, PairRole::Plain, check_misaligned, sign_extend, index_bits, false>;
    constexpr Handler pair_lead = H_PackedPair<bits, true, PairRole::Lead, check_misaligned, sign_extend, index_bits, false>;
    constexpr Handler pair_follow = H_PackedPair<bits, true, PairRole::Follow, check_misaligned, sign_extend, index_bits, false>;
    return {{
        {write, write, pair, bytes, true, false, PairRole::Plain},
        {write_base, write, pair, bytes, true, true, PairRole::Plain},
        {lead, follow, pair_lead, bytes, true, false, PairRole::Lead},
        {lead_base, follow, pair_lead, bytes, true, true, PairRole::Lead},
        {follow, follow, pair_follow, bytes, true, false, PairRole::Follow},
        {follow_base, follow, pair_follow, bytes, true, true, PairRole::Follow},
    }};
}

template<std::size_t bits, bool check_misaligned, bool sign_extend, u32 index_bits>
void AddPairEntriesFor(std::vector<PairEntry>& out) {
    const auto add = [&](const auto& list) { out.insert(out.end(), list.begin(), list.end()); };
    add(LoadPairEntries<bits, check_misaligned, sign_extend, index_bits, false>());
    if constexpr ((index_bits != 20 ? bits <= 64 : bits == 32) && check_misaligned && sign_extend) {
        add(LoadPairEntries<bits, check_misaligned, sign_extend, index_bits, true>());
    }
    add(StorePairEntries<bits, check_misaligned, sign_extend, index_bits>());
}

template<std::size_t bits, u32 index_bits>
void AddPairEntries(std::vector<PairEntry>& out) {
    AddPairEntriesFor<bits, false, false, index_bits>(out);
    AddPairEntriesFor<bits, false, true, index_bits>(out);
    AddPairEntriesFor<bits, true, false, index_bits>(out);
    AddPairEntriesFor<bits, true, true, index_bits>(out);
}

const std::vector<PairEntry>& PairTable() {
    static const std::vector<PairEntry> table = [] {
        std::vector<PairEntry> r;
        AddPairEntries<32, 24>(r);
        AddPairEntries<64, 24>(r);
        AddPairEntries<128, 24>(r);
        AddPairEntries<32, 27>(r);
        AddPairEntries<64, 27>(r);
        AddPairEntries<128, 27>(r);
        AddPairEntries<32, 20>(r);
        AddPairEntries<64, 20>(r);
        return r;
    }();
    return table;
}

}

static const ::Common::unordered_map<Handler, const PairEntry*>& PairsByHandler() {
    static const ::Common::unordered_map<Handler, const PairEntry*> entries = [] {
        ::Common::unordered_map<Handler, const PairEntry*> r;
        for (const PairEntry& entry : PairTable()) {
            r.emplace(entry.pair, &entry);
        }
        return r;
    }();
    return entries;
}

std::size_t FuseRegisterRuns(Op* ops, std::size_t count) {
    constexpr Handler read = H_ReadFast<32, false, true, true, true, 20>;
    constexpr Handler read_base = H_ReadFast<32, false, true, true, false, 20>;
    constexpr Handler write = H_WriteFast<32, false, true, true, true, 20>;
    constexpr Handler write_base = H_WriteFast<32, false, true, true, false, 20>;
    const auto is_register = [](Off slot) { return slot >= RegOffset(0) && slot < RegOffset(15); };
    std::size_t fused = 0;
    for (std::size_t i = 0; i + min_run < count; i++) {
        Op& first = ops[i];
        const bool stores = first.fn == write || first.fn == write_base;
        if (!stores && first.fn != read && first.fn != read_base) {
            continue;
        }
        const s64 offset = first.fn == read || first.fn == write ? static_cast<s64>(first.imm) : 0;
        if (offset % 4 != 0 || offset / 4 != static_cast<s16>(offset / 4) || !FitsU16(first.a)) {
            continue;
        }
        const auto slot = [&](std::size_t k) { return stores ? ops[k].b : ops[k].d; };
        const auto follows = [&](std::size_t k) {
            return k < count && ops[k].fn == (stores ? write : read) && ops[k].a == first.a
                && static_cast<s64>(ops[k].imm) == offset + static_cast<s64>((k - i) * 4) && (stores || slot(k - 1) != first.a);
        };
        if (!is_register(slot(i))) {
            continue;
        }
        u32 run = 1;
        while (run < max_run && follows(i + run) && slot(i + run) == slot(i) + static_cast<Off>(run * sizeof(u64)) && is_register(slot(i + run))) {
            run++;
        }
        const bool apart = run >= min_run && follows(i + run) && FitsU16(slot(i + run));
        const u32 total = run + (apart ? 1 : 0);
        if (run < min_run || total < 3) {
            continue;
        }
        first.fn = register_runs[stores][apart][run - min_run];
        first.imm = static_cast<u64>(offset);
        fused++;
        i += total - 1;
    }
    return fused;
}

u32 PackRegisterRun(const Op* op, OpC& out) {
    const auto it = RunsByHandler().find(op->fn);
    if (it == RunsByHandler().end()) {
        return 0;
    }
    const RunShape& shape = it->second;
    std::memset(&out, 0, sizeof(out));
    auto& c = reinterpret_cast<OpCP&>(out);
    c.fn = op->fn;
    c.d = static_cast<u16>(shape.write ? op->b : op->d);
    c.a = static_cast<u16>(op->a);
    if (shape.apart) {
        c.b = static_cast<u16>(shape.write ? op[shape.count].b : op[shape.count].d);
    }
    c.e = static_cast<s16>(static_cast<s64>(op->imm) / 4);
    return shape.count + (shape.apart ? 1 : 0);
}

std::size_t FuseMemoryPairs(Op* ops, std::size_t count) {
    std::size_t fused = 0;
    for (std::size_t i = 0; i + 1 < count; i++) {
        Op& first = ops[i];
        if (const auto run = RunsByHandler().find(first.fn); run != RunsByHandler().end()) {
            i += run->second.count + (run->second.apart ? 1 : 0) - 1;
            continue;
        }
        const Op& second = ops[i + 1];
        if (first.a != second.a) {
            continue;
        }
        for (const PairEntry& entry : PairTable()) {
            if (entry.first != first.fn || entry.second != second.fn) {
                continue;
            }
            const u64 first_offset = entry.first_without_offset ? 0 : first.imm;
            if (second.imm == first_offset + entry.bytes && (entry.write || first.d != first.a)) {
                Op packed;
                bool is_full;
                first.fn = entry.pair;
                first.imm = first_offset;
                if (PackPair(&first, packed, is_full)) {
                    fused++;
                    i++;
                } else {
                    first.fn = entry.first;
                }
            }
            break;
        }
    }
    return fused;
}

bool PackPair(const Op* op, Op& out, bool& is_full) {
    const auto it = PairsByHandler().find(op->fn);
    if (it == PairsByHandler().end()) {
        return false;
    }
    const PairEntry& entry = *it->second;
    const Off first = entry.write ? op[0].b : op[0].d;
    const Off second = entry.write ? op[1].b : op[1].d;
    const s64 offset = static_cast<s64>(op->imm);
    std::memset(&out, 0, sizeof(out));
    out.fn = entry.pair;
    if (entry.role == PairRole::Lead) {
        if (!FitsS32(offset)) {
            return false;
        }
        is_full = true;
        out.d = first;
        out.a = op->a;
        out.b = second;
        out.c = op->c;
        out.imm = (u64(static_cast<u32>(entry.write ? op->d : op->b)) << 32) | static_cast<u32>(offset);
        return true;
    }
    const s64 packed_offset = (offset / 4) * 8 + (entry.role == PairRole::Follow ? (op->c - static_cast<Off>(offsetof(State, page_entry))) / 8 : 0);
    if (offset % 4 != 0 || packed_offset != static_cast<s16>(packed_offset) || !FitsU16(first) || !FitsU16(second) || !FitsU16(op->a)) {
        return false;
    }
    is_full = false;
    auto& c = reinterpret_cast<OpCP&>(out);
    c.d = static_cast<u16>(first);
    c.a = static_cast<u16>(op->a);
    c.b = static_cast<u16>(second);
    c.e = static_cast<s16>(packed_offset);
    return true;
}

bool UsesFastA32Layout(const A64::UserConfig& conf) {
    return UsesFastPageTable(conf) && conf.page_table_address_space_bits == 32
        && conf.page_table_marked_bit == std::optional<std::uint8_t>{0}
        && conf.page_table_pointer_mask == known_pointer_mask
        && (!conf.page_table_sign_extension || *conf.page_table_sign_extension == known_sign_bit);
}

bool HasSingleLoads(const A64::UserConfig& conf) {
    return UsesFastA32Layout(conf) && conf.page_table_sign_extension.has_value()
        && conf.detect_misaligned_access_via_page_table == (16 | 32 | 64 | 128);
}

bool UsesFastPageTable(const A64::UserConfig& conf) {
    return conf.page_table && conf.absolute_offset_page_table && !conf.silently_mirror_page_table
        && conf.page_table_address_space_bits < 64 && conf.page_table_log2_stride == 3
        && conf.page_table_pointer_mask != 0
        && (conf.only_detect_misalignment_via_page_table_on_page_boundary || conf.detect_misaligned_access_via_page_table == 0);
}

namespace {

template<template<std::size_t, bool, bool, bool, bool, u32> class H, std::size_t bits, bool ordered, bool offset, u32 index_bits>
Handler PickFast(bool misaligned, bool sext) {
    if (misaligned) {
        return sext ? H<bits, ordered, true, true, offset, index_bits>::fn : H<bits, ordered, true, false, offset, index_bits>::fn;
    }
    return sext ? H<bits, ordered, false, true, offset, index_bits>::fn : H<bits, ordered, false, false, offset, index_bits>::fn;
}

template<std::size_t bits, bool ordered, bool check_misaligned, bool sign_extend, bool offset, u32 index_bits>
struct ReadFastFn {
    static constexpr Handler fn = H_ReadFast<bits, ordered, check_misaligned, sign_extend, offset, index_bits>;
};
template<std::size_t bits, bool ordered, bool check_misaligned, bool sign_extend, bool offset, u32 index_bits>
struct WriteFastFn {
    static constexpr Handler fn = H_WriteFast<bits, ordered, check_misaligned, sign_extend, offset, index_bits>;
};

u32 KnownLayoutIndexBits(const A64::UserConfig& conf) {
    if (conf.page_table_marked_bit != std::optional<std::uint8_t>{0} || conf.page_table_pointer_mask != known_pointer_mask) {
        return 0;
    }
    if (conf.page_table_sign_extension && *conf.page_table_sign_extension != known_sign_bit) {
        return 0;
    }
    if (conf.page_table_address_space_bits == 36 || conf.page_table_address_space_bits == 39) {
        return conf.page_table_address_space_bits - 12;
    }
    return 0;
}

}

bool HasQuadLoads(const A64::UserConfig& conf) {
    return UsesFastPageTable(conf) && KnownLayoutIndexBits(conf) != 0 && conf.page_table_sign_extension.has_value()
        && conf.detect_misaligned_access_via_page_table == (16 | 32 | 64 | 128);
}

namespace {

template<std::size_t bits, bool ordered, bool offset>
Handler FastReadHandler(LowerContext& ctx) {
    const auto& conf = ctx.conf;
    const bool misaligned = bits != 8 && (conf.detect_misaligned_access_via_page_table & bits) != 0;
    const bool sext = conf.page_table_sign_extension.has_value();
    if constexpr (bits <= 64) {
        if (ctx.engine.A32Config() && UsesFastA32Layout(conf)) {
            return PickFast<ReadFastFn, bits, ordered, offset, 20>(misaligned, sext);
        }
    }
    switch (KnownLayoutIndexBits(conf)) {
    case 24:
        return PickFast<ReadFastFn, bits, ordered, offset, 24>(misaligned, sext);
    case 27:
        return PickFast<ReadFastFn, bits, ordered, offset, 27>(misaligned, sext);
    default:
        return PickFast<ReadFastFn, bits, ordered, offset, 0>(misaligned, sext);
    }
}

template<std::size_t bits, bool ordered, bool offset>
Handler FastWriteHandler(LowerContext& ctx) {
    const auto& conf = ctx.conf;
    const bool misaligned = bits != 8 && (conf.detect_misaligned_access_via_page_table & bits) != 0;
    const bool sext = conf.page_table_sign_extension.has_value();
    if constexpr (bits <= 64) {
        if (ctx.engine.A32Config() && UsesFastA32Layout(conf)) {
            return PickFast<WriteFastFn, bits, ordered, offset, 20>(misaligned, sext);
        }
    }
    switch (KnownLayoutIndexBits(conf)) {
    case 24:
        return PickFast<WriteFastFn, bits, ordered, offset, 24>(misaligned, sext);
    case 27:
        return PickFast<WriteFastFn, bits, ordered, offset, 27>(misaligned, sext);
    default:
        return PickFast<WriteFastFn, bits, ordered, offset, 0>(misaligned, sext);
    }
}

inline u8* FastmemAddress(const State* s, u64 vaddr) {
    const u32 bits = s->fastmem_address_space_bits;
    if (bits == 64) {
        return s->fastmem_base + vaddr;
    }
    if (bits == 32 && s->fastmem_mirror) {
        return s->fastmem_base + static_cast<u32>(vaddr);
    }
    if (s->fastmem_mirror) {
        return s->fastmem_base + (vaddr & ((u64(1) << bits) - 1));
    }
    if (vaddr >> bits) {
        return nullptr;
    }
    return s->fastmem_base + vaddr;
}

template<std::size_t bits, bool ordered>
IH_EXTERN(H_ReadFastmem) {
    const u64 vaddr = X(v, op->a);
    if (const u8* p = FastmemAddress(s, vaddr); INTERP_LIKELY((CanAccessDirect<bits, ordered>(p)))) {
        HostLoad<bits, ordered>(p, v[op->d]);
        NEXT();
    }
    CallbackRead<bits>(s, vaddr, v[op->d]);
    if constexpr (ordered) {
        BarrierISH();
    }
    if (s->check_halt_on_memory_access && (Atomic::Load(&s->halt_word) & static_cast<u32>(HaltReason::MemoryAbort))) {
        s->pc = AbortPC(s, op->imm);
        return;
    }
    NEXT();
}

template<std::size_t bits, bool ordered>
IH_EXTERN(H_WriteFastmem) {
    const u64 vaddr = X(v, op->a);
    if (u8* p = FastmemAddress(s, vaddr); INTERP_LIKELY((CanAccessDirect<bits, ordered>(p)))) {
        HostStore<bits, ordered>(p, v[op->b]);
        NEXT();
    }
    if constexpr (ordered) {
        BarrierISH();
    }
    CallbackWrite<bits>(s, vaddr, v[op->b]);
    if constexpr (ordered) {
        BarrierISH();
    }
    if (s->check_halt_on_memory_access && (Atomic::Load(&s->halt_word) & static_cast<u32>(HaltReason::MemoryAbort))) {
        s->pc = AbortPC(s, op->imm);
        return;
    }
    NEXT();
}

template<std::size_t bits, bool ordered>
IH_EXTERN(H_ReadCallback) {
    CallbackRead<bits>(s, X(v, op->a), v[op->d]);
    if constexpr (ordered) {
        BarrierISH();
    }
    if (s->check_halt_on_memory_access && (Atomic::Load(&s->halt_word) & static_cast<u32>(HaltReason::MemoryAbort))) {
        s->pc = AbortPC(s, op->imm);
        return;
    }
    NEXT();
}

template<std::size_t bits, bool ordered>
IH_EXTERN(H_WriteCallback) {
    if constexpr (ordered) {
        BarrierISH();
    }
    CallbackWrite<bits>(s, X(v, op->a), v[op->b]);
    if constexpr (ordered) {
        BarrierISH();
    }
    if (s->check_halt_on_memory_access && (Atomic::Load(&s->halt_word) & static_cast<u32>(HaltReason::MemoryAbort))) {
        s->pc = AbortPC(s, op->imm);
        return;
    }
    NEXT();
}

template<std::size_t bits, u32 index_bits, bool sign_extend>
inline u8* ExclusivePage(const State* s, u64 vaddr) {
    if constexpr (index_bits == 0) {
        return PageTableLookup<bits>(s, vaddr);
    } else {
        const u64 entry = FastPageEntry<bits, false, sign_extend, index_bits, true>(s, vaddr);
        return entry ? reinterpret_cast<u8*>(entry + vaddr) : nullptr;
    }
}

template<std::size_t bits, bool ordered, u32 index_bits = 0, bool sign_extend = false>
IH_EXTERN(H_ExclusiveRead) {
    const u64 vaddr = X(v, op->a);
    s->exclusive_state = 1;
    const A64::UserConfig& conf = *s->conf;
    if constexpr (bits != 128) {
        using T = UInt<bits>;
        if (conf.page_table_exclusive_access && s->page_table && (vaddr & (sizeof(T) - 1)) == 0) {
            if (const u8* p = ExclusivePage<bits, index_bits, sign_extend>(s, vaddr); INTERP_LIKELY(p != nullptr)) {
                const T value = conf.global_monitor->MarkThenRead<T>(conf.processor_id, vaddr, [&]() -> T {
                    return __atomic_load_n(reinterpret_cast<const T*>(p), __ATOMIC_SEQ_CST);
                });
                SetX(v, op->d, value);
                if constexpr (ordered) {
                    BarrierISH();
                }
                NEXT();
            }
        }
    }
    SpillFPSR(s);
    if constexpr (bits == 128) {
        const Vector value = conf.global_monitor->ReadAndMark<Vector>(conf.processor_id, vaddr, [&]() -> Vector {
            return conf.callbacks->MemoryRead128(vaddr);
        });
        SetQ64(v, op->d, value[0], value[1]);
    } else {
        using T = UInt<bits>;
        const T value = conf.global_monitor->ReadAndMark<T>(conf.processor_id, vaddr, [&]() -> T {
            return static_cast<T>(conf.callbacks->MemoryRead(vaddr, sizeof(T)));
        });
        SetX(v, op->d, value);
    }
    WriteHostFPSR(0);
    if constexpr (ordered) {
        BarrierISH();
    }
    NEXT();
}

template<std::size_t bits, bool ordered, u32 index_bits = 0, bool sign_extend = false>
IH_EXTERN(H_ExclusiveWrite) {
    const u64 vaddr = X(v, op->a);
    if constexpr (ordered) {
        BarrierISH();
    }
    u32 result = 1;
    if (s->exclusive_state) {
        s->exclusive_state = 0;
        const A64::UserConfig& conf = *s->conf;
        const Slot value = v[op->b];
        if constexpr (bits != 128) {
            using T = UInt<bits>;
            if (conf.page_table_exclusive_access && s->page_table && (vaddr & (sizeof(T) - 1)) == 0) {
                if (u8* p = ExclusivePage<bits, index_bits, sign_extend>(s, vaddr); INTERP_LIKELY(p != nullptr)) {
                    const bool ok = conf.global_monitor->DoExclusiveOperationClearAfter<T>(conf.processor_id, vaddr, [&](T expected) -> bool {
                        return __atomic_compare_exchange_n(reinterpret_cast<T*>(p), &expected, static_cast<T>(value.lo), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
                    });
                    if constexpr (ordered) {
                        BarrierISH();
                    }
                    SetX(v, op->d, ok ? 0 : 1);
                    NEXT();
                }
            }
        }
        SpillFPSR(s);
        if (s->written != nullptr) [[unlikely]] {
            s->written->Note(*s, vaddr, bits / 8, true);
        }
        bool ok;
        if constexpr (bits == 128) {
            ok = conf.global_monitor->DoExclusiveOperationClearAfter<Vector>(conf.processor_id, vaddr, [&](Vector expected) -> bool {
                return conf.callbacks->MemoryWriteExclusive128(vaddr, Vector{value.lo, value.hi}, expected);
            });
        } else {
            using T = UInt<bits>;
            ok = conf.global_monitor->DoExclusiveOperationClearAfter<T>(conf.processor_id, vaddr, [&](T expected) -> bool {
                if constexpr (bits == 8) {
                    return conf.callbacks->MemoryWriteExclusive8(vaddr, static_cast<T>(value.lo), expected);
                } else if constexpr (bits == 16) {
                    return conf.callbacks->MemoryWriteExclusive16(vaddr, static_cast<T>(value.lo), expected);
                } else if constexpr (bits == 32) {
                    return conf.callbacks->MemoryWriteExclusive32(vaddr, static_cast<T>(value.lo), expected);
                } else {
                    return conf.callbacks->MemoryWriteExclusive64(vaddr, static_cast<T>(value.lo), expected);
                }
            });
        }
        WriteHostFPSR(0);
        result = ok ? 0 : 1;
        if constexpr (ordered) {
            BarrierISH();
        }
    }
    SetX(v, op->d, result);
    NEXT();
}

bool IsOrdered(IR::AccType acctype) {
    return acctype == IR::AccType::ORDERED || acctype == IR::AccType::ORDEREDRW || acctype == IR::AccType::LIMITEDORDERED;
}

constexpr s64 max_group_range = 512;
constexpr std::size_t page_entry_slots = std::tuple_size_v<decltype(State::page_entry)>;

struct PlainAccess {
    u32 bytes;
    bool write;
};

std::optional<PlainAccess> PlainAccessOf(const IR::Inst& inst) {
    PlainAccess r;
    switch (inst.GetOpcode()) {
    case Opcode::A64ReadMemory8: r = {1, false}; break;
    case Opcode::A64ReadMemory16: r = {2, false}; break;
    case Opcode::A64ReadMemory32: r = {4, false}; break;
    case Opcode::A64ReadMemory64: r = {8, false}; break;
    case Opcode::A64ReadMemory128: r = {16, false}; break;
    case Opcode::A64WriteMemory8: r = {1, true}; break;
    case Opcode::A64WriteMemory16: r = {2, true}; break;
    case Opcode::A64WriteMemory32: r = {4, true}; break;
    case Opcode::A64WriteMemory64: r = {8, true}; break;
    case Opcode::A64WriteMemory128: r = {16, true}; break;
    default:
        return std::nullopt;
    }
    if (IsOrdered(inst.GetArg(r.write ? 3 : 2).GetAccType())) {
        return std::nullopt;
    }
    return r;
}

void AnalyseMemoryGroups(LowerContext& ctx) {
    ctx.memory_groups_ready = true;
    if (!UsesFastPageTable(ctx.conf) || KnownLayoutIndexBits(ctx.conf) == 0 || ctx.conf.check_halt_on_memory_access) {
        return;
    }
    struct Member {
        IR::Inst* inst;
        s64 offset;
        u32 bytes;
        bool write;
        u32 position;
    };
    std::vector<std::vector<Member>> groups;
    ::Common::unordered_map<const IR::Inst*, std::size_t> group_of_base;
    u32 position = 0;
    for (auto& inst : ctx.block->instructions) {
        position++;
        const auto access = PlainAccessOf(inst);
        if (!access || ctx.SignExtendedLoad(&inst) != 0) {
            continue;
        }
        const IR::Value address = inst.GetArg(1);
        if (address.IsImmediate()) {
            continue;
        }
        IR::Inst* base = address.GetInst();
        s64 offset = 0;
        for (int depth = 0; depth < 4 && base->GetOpcode() == Opcode::Add64; depth++) {
            const IR::Value lhs = base->GetArg(0);
            const IR::Value rhs = base->GetArg(1);
            const IR::Value carry = base->GetArg(2);
            if (lhs.IsImmediate() || !rhs.IsImmediate() || !carry.IsImmediate() || carry.GetU1()) {
                break;
            }
            offset += static_cast<s64>(rhs.GetU64());
            base = lhs.GetInst();
        }
        if (offset < -(s64(1) << 32) || offset > (s64(1) << 32)) {
            continue;
        }
        auto [it, inserted] = group_of_base.try_emplace(base, groups.size());
        if (inserted) {
            groups.emplace_back();
        }
        groups[it->second].push_back({&inst, offset, access->bytes, access->write, position});
    }

    std::array<u32, page_entry_slots> busy_until{};
    for (const auto& members : groups) {
        if (members.size() < 2) {
            continue;
        }
        s64 lowest = members[0].offset;
        s64 highest = members[0].offset + members[0].bytes;
        for (const Member& m : members) {
            lowest = std::min(lowest, m.offset);
            highest = std::max<s64>(highest, m.offset + m.bytes);
        }
        if (highest - lowest > max_group_range) {
            continue;
        }
        std::size_t records = members.size();
        for (std::size_t i = 0; i + 1 < members.size(); i++) {
            const Member& a = members[i];
            const Member& b = members[i + 1];
            if (a.write == b.write && a.bytes == b.bytes && a.bytes >= 4 && b.offset == a.offset + a.bytes) {
                records--;
                i++;
            }
        }
        if (records < 2) {
            continue;
        }
        const u32 first = members.front().position;
        const u32 last = members.back().position;
        std::size_t slot = 0;
        while (slot < page_entry_slots && busy_until[slot] >= first) {
            slot++;
        }
        if (slot == page_entry_slots) {
            continue;
        }
        busy_until[slot] = last;
        for (std::size_t i = 0; i < members.size(); i++) {
            MemoryGroupMember g{};
            g.role = i == 0 ? MemoryGroupMember::Role::Lead : MemoryGroupMember::Role::Follow;
            g.slot = static_cast<u8>(slot);
            if (i == 0) {
                g.lead_offset = static_cast<u16>(members[0].offset - lowest);
                g.page_limit = static_cast<u16>(0x1000 - (highest - lowest));
            }
            ctx.memory_groups.emplace(members[i].inst, g);
        }
    }
}

const MemoryGroupMember* MemoryGroupOf(LowerContext& ctx, IR::Inst* inst) {
    if (!ctx.memory_groups_ready) {
        AnalyseMemoryGroups(ctx);
    }
    const auto it = ctx.memory_groups.find(inst);
    return it == ctx.memory_groups.end() ? nullptr : &it->second;
}

template<std::size_t bits, bool write, bool lead, bool offset, bool check_misaligned, bool sign_extend, u32 index_bits>
constexpr Handler GroupHandler() {
    if constexpr (write) {
        return lead ? H_WriteLead<bits, check_misaligned, sign_extend, offset, index_bits> : H_WriteFollow<bits, check_misaligned, sign_extend, offset, index_bits>;
    } else {
        return lead ? H_ReadLead<bits, check_misaligned, sign_extend, offset, index_bits> : H_ReadFollow<bits, check_misaligned, sign_extend, offset, index_bits>;
    }
}

template<std::size_t bits, bool write, bool lead, bool offset>
Handler PickGroupHandler(const A64::UserConfig& conf) {
    const bool misaligned = bits != 8 && (conf.detect_misaligned_access_via_page_table & bits) != 0;
    const bool sext = conf.page_table_sign_extension.has_value();
    const bool wide = KnownLayoutIndexBits(conf) == 27;
#define PICK(m, x)                                                                                          \
    if (misaligned == m && sext == x) {                                                                    \
        return wide ? GroupHandler<bits, write, lead, offset, m, x, 27>() : GroupHandler<bits, write, lead, offset, m, x, 24>(); \
    }
    PICK(false, false)
    PICK(false, true)
    PICK(true, false)
    PICK(true, true)
#undef PICK
    UNREACHABLE();
}

template<std::size_t bits, bool write, u32 to, bool check_misaligned, bool sign_extend, IndexExtension ext>
Handler IndexedHandlerFor(u32 index_bits) {
    switch (index_bits) {
    case 20:
        return write ? H_WriteIndexed<bits, check_misaligned, sign_extend, 20> : H_ReadIndexed<bits, to, check_misaligned, sign_extend, 20>;
    case 24:
        return write ? H_WriteIndexed<bits, check_misaligned, sign_extend, 24, ext> : H_ReadIndexed<bits, to, check_misaligned, sign_extend, 24, ext>;
    case 27:
        return write ? H_WriteIndexed<bits, check_misaligned, sign_extend, 27, ext> : H_ReadIndexed<bits, to, check_misaligned, sign_extend, 27, ext>;
    default:
        return write ? H_WriteIndexed<bits, check_misaligned, sign_extend, 0, ext> : H_ReadIndexed<bits, to, check_misaligned, sign_extend, 0, ext>;
    }
}

template<std::size_t bits, bool write, u32 to = 0, IndexExtension ext = IndexExtension::None>
Handler IndexedHandler(const A64::UserConfig& conf, bool a32 = false) {
    const bool misaligned = bits != 8 && (conf.detect_misaligned_access_via_page_table & bits) != 0;
    const bool sext = conf.page_table_sign_extension.has_value();
    const u32 index_bits = a32 ? 20 : KnownLayoutIndexBits(conf);
    if (misaligned) {
        return sext ? IndexedHandlerFor<bits, write, to, true, true, ext>(index_bits) : IndexedHandlerFor<bits, write, to, true, false, ext>(index_bits);
    }
    return sext ? IndexedHandlerFor<bits, write, to, false, true, ext>(index_bits) : IndexedHandlerFor<bits, write, to, false, false, ext>(index_bits);
}

template<std::size_t bits, bool write>
Handler SelectIndexedHandler(LowerContext& ctx, IndexExtension ext) {
    switch (ext) {
    case IndexExtension::UXTW:
        return IndexedHandler<bits, write, 0, IndexExtension::UXTW>(ctx.conf);
    case IndexExtension::SXTW:
        return IndexedHandler<bits, write, 0, IndexExtension::SXTW>(ctx.conf);
    default:
        return IndexedHandler<bits, write>(ctx.conf, ctx.engine.A32Config() != nullptr);
    }
}

template<std::size_t bits, u32 to, bool check_misaligned, bool sign_extend, bool offset>
Handler ExtendedHandlerFor(u32 index_bits) {
    switch (index_bits) {
    case 20:
        return H_ReadExtended<bits, to, check_misaligned, sign_extend, offset, 20>;
    case 24:
        return H_ReadExtended<bits, to, check_misaligned, sign_extend, offset, 24>;
    case 27:
        return H_ReadExtended<bits, to, check_misaligned, sign_extend, offset, 27>;
    default:
        return H_ReadExtended<bits, to, check_misaligned, sign_extend, offset, 0>;
    }
}

template<std::size_t bits, u32 to, bool offset>
Handler ExtendedHandler(const A64::UserConfig& conf, bool a32) {
    const bool misaligned = bits != 8 && (conf.detect_misaligned_access_via_page_table & bits) != 0;
    const bool sext = conf.page_table_sign_extension.has_value();
    const u32 index_bits = a32 ? 20 : KnownLayoutIndexBits(conf);
    if (misaligned) {
        return sext ? ExtendedHandlerFor<bits, to, true, true, offset>(index_bits) : ExtendedHandlerFor<bits, to, true, false, offset>(index_bits);
    }
    return sext ? ExtendedHandlerFor<bits, to, false, true, offset>(index_bits) : ExtendedHandlerFor<bits, to, false, false, offset>(index_bits);
}

template<std::size_t bits>
Handler SignExtendingRead(const A64::UserConfig& conf, bool a32, u32 to, bool indexed, bool offset) {
    if constexpr (bits == 8 || bits == 16 || bits == 32) {
        if (to == 64) {
            return indexed ? IndexedHandler<bits, false, 64>(conf, a32) : offset ? ExtendedHandler<bits, 64, true>(conf, a32) : ExtendedHandler<bits, 64, false>(conf, a32);
        }
        if constexpr (bits != 32) {
            if (to == 32) {
                return indexed ? IndexedHandler<bits, false, 32>(conf, a32) : offset ? ExtendedHandler<bits, 32, true>(conf, a32) : ExtendedHandler<bits, 32, false>(conf, a32);
            }
        }
    }
    UNREACHABLE();
}

template<std::size_t bits, bool write>
Handler GroupMemberHandler(LowerContext& ctx, IR::Inst* inst, bool offset, Off& slot, Off& info) {
    const MemoryGroupMember* g = MemoryGroupOf(ctx, inst);
    if (!g) {
        return nullptr;
    }
    slot = static_cast<Off>(offsetof(State, page_entry) + g->slot * sizeof(u64));
    const bool lead = g->role == MemoryGroupMember::Role::Lead;
    info = lead ? static_cast<Off>((u32(g->lead_offset) << 16) | g->page_limit) : 0;
    if (offset) {
        return lead ? PickGroupHandler<bits, write, true, true>(ctx.conf) : PickGroupHandler<bits, write, false, true>(ctx.conf);
    }
    return lead ? PickGroupHandler<bits, write, true, false>(ctx.conf) : PickGroupHandler<bits, write, false, false>(ctx.conf);
}

::Common::unordered_map<Handler, Handler>& QuadLoads() {
    static ::Common::unordered_map<Handler, Handler> loads;
    return loads;
}

}

bool WritesSingleRegister(Handler fn) {
    static const ::Common::unordered_set<Handler> loads = [] {
        constexpr auto reads = std::to_array<Handler>({
            H_ReadFast<32, false, true, true, true, 20, Op, false, true>, H_ReadFast<32, false, true, true, true, 20, Op, true, true>,
            H_ReadFast<32, false, true, true, false, 20, Op, false, true>, H_ReadFast<32, false, true, true, false, 20, Op, true, true>,
            H_ReadLead<32, true, true, true, 20, true>, H_ReadLead<32, true, true, false, 20, true>,
            H_ReadFollow<32, true, true, true, 20, Op, true>, H_ReadFollow<32, true, true, false, 20, Op, true>,
            H_ReadIndexed<32, 0, true, true, 20, IndexExtension::None, Op, true>,
            H_PackedPair<32, false, PairRole::Plain, true, true, 20, true>, H_PackedPair<32, false, PairRole::Lead, true, true, 20, true>,
            H_PackedPair<32, false, PairRole::Follow, true, true, 20, true>});
        return ::Common::unordered_set<Handler>(reads.begin(), reads.end());
    }();
    return WritesSingleResult(fn) || loads.contains(fn);
}

namespace {

Handler AsQuad(Handler load, bool quad) {
    return quad ? QuadLoads().at(load) : load;
}

template<std::size_t bits, bool quad>
Handler ConstantReadHandler(const A64::UserConfig& conf) {
    return KnownLayoutIndexBits(conf) == 27 ? H_ReadConstant<bits, bits != 8, true, 27, quad> : H_ReadConstant<bits, bits != 8, true, 24, quad>;
}

template<std::size_t bits>
void LowerRead(LowerContext& ctx, IR::Inst* inst) {
    const bool ordered = IsOrdered(inst->GetArg(2).GetAccType());
    const bool page_table = ctx.conf.page_table != nullptr;
    Handler fn;
    Off group_slot = 0;
    Off group_info = 0;
    const bool a32 = ctx.engine.A32Config() != nullptr;
    const u32 extend_to = ctx.SignExtendedLoad(inst);
    const bool quad = ctx.IsQuadLoad(inst);
    if (const auto indexed = ctx.FusedIndex(inst)) {
        ASSERT(UsesFastPageTable(ctx.conf) && !ordered);
        const Off a = ctx.ValueSlot(indexed->base);
        const Off b = ctx.ValueSlot(indexed->index);
        const Off d = ctx.Dst(inst);
        Op& op = ctx.Emit(AsQuad(extend_to ? SignExtendingRead<bits>(ctx.conf, a32, extend_to, true, false) : SelectIndexedHandler<bits, false>(ctx, indexed->extension), quad));
        op.d = d;
        op.a = a;
        op.b = b;
        op.imm = indexed->shift;
        return;
    }
    if (const IR::Value address = inst->GetArg(1); address.IsImmediate() && HasQuadLoads(ctx.conf) && !ordered && !extend_to
                                                   && !ctx.conf.check_halt_on_memory_access && !ctx.engine.A32Config()) {
        const Off d = ctx.Dst(inst);
        Op& op = ctx.Emit(quad ? ConstantReadHandler<bits, (bits == 32 || bits == 64)>(ctx.conf) : ConstantReadHandler<bits, false>(ctx.conf));
        op.d = d;
        op.imm = address.GetU64();
        return;
    }
    const auto fused = ctx.FusedAddress(inst);
    if (fused) {
        ASSERT(UsesFastPageTable(ctx.conf));
        fn = ordered ? FastReadHandler<bits, true, true>(ctx) : FastReadHandler<bits, false, true>(ctx);
        if (const Handler g = GroupMemberHandler<bits, false>(ctx, inst, true, group_slot, group_info)) {
            fn = g;
        } else if (extend_to) {
            fn = SignExtendingRead<bits>(ctx.conf, a32, extend_to, false, true);
        }
        const Off a = ctx.ValueSlot(fused->first);
        const Off d = ctx.Dst(inst);
        Op& op = ctx.Emit(AsQuad(fn, quad));
        op.d = d;
        op.a = a;
        op.b = group_info;
        op.c = group_slot;
        op.imm = fused->second;
        return;
    }
    if (UsesFastPageTable(ctx.conf)) {
        fn = ordered ? FastReadHandler<bits, true, false>(ctx) : FastReadHandler<bits, false, false>(ctx);
        if (const Handler g = GroupMemberHandler<bits, false>(ctx, inst, false, group_slot, group_info)) {
            fn = g;
        } else if (extend_to && !ordered) {
            fn = SignExtendingRead<bits>(ctx.conf, a32, extend_to, false, false);
        }
    } else if (page_table) {
        fn = ordered ? H_Read<bits, true> : H_Read<bits, false>;
    } else if (ctx.conf.fastmem_pointer) {
        fn = ordered ? H_ReadFastmem<bits, true> : H_ReadFastmem<bits, false>;
    } else {
        fn = ordered ? H_ReadCallback<bits, true> : H_ReadCallback<bits, false>;
    }
    const Off a = ctx.Arg(inst, 1);
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(AsQuad(fn, quad));
    op.d = d;
    op.a = a;
    op.b = group_info;
    op.c = group_slot;
    op.imm = ctx.conf.check_halt_on_memory_access ? inst->GetArg(0).GetU64() : 0;
}

template<std::size_t bits>
void LowerWrite(LowerContext& ctx, IR::Inst* inst) {
    const bool ordered = IsOrdered(inst->GetArg(3).GetAccType());
    const bool page_table = ctx.conf.page_table != nullptr;
    Handler fn;
    Off group_slot = 0;
    Off group_info = 0;
    if (const auto indexed = ctx.FusedIndex(inst)) {
        ASSERT(UsesFastPageTable(ctx.conf) && !ordered);
        const Off a = ctx.ValueSlot(indexed->base);
        const Off c = ctx.ValueSlot(indexed->index);
        const Off b = ctx.Arg(inst, 2);
        Op& op = ctx.Emit(SelectIndexedHandler<bits, true>(ctx, indexed->extension));
        op.a = a;
        op.b = b;
        op.c = c;
        op.imm = indexed->shift;
        return;
    }
    const auto fused = ctx.FusedAddress(inst);
    if (fused) {
        ASSERT(UsesFastPageTable(ctx.conf));
        fn = ordered ? FastWriteHandler<bits, true, true>(ctx) : FastWriteHandler<bits, false, true>(ctx);
        if (const Handler g = GroupMemberHandler<bits, true>(ctx, inst, true, group_slot, group_info)) {
            fn = g;
        }
        const Off a = ctx.ValueSlot(fused->first);
        const Off b = ctx.Arg(inst, 2);
        Op& op = ctx.Emit(fn);
        op.a = a;
        op.b = b;
        op.c = group_slot;
        op.d = group_info;
        op.imm = fused->second;
        return;
    }
    if (UsesFastPageTable(ctx.conf)) {
        fn = ordered ? FastWriteHandler<bits, true, false>(ctx) : FastWriteHandler<bits, false, false>(ctx);
        if (const Handler g = GroupMemberHandler<bits, true>(ctx, inst, false, group_slot, group_info)) {
            fn = g;
        }
    } else if (page_table) {
        fn = ordered ? H_Write<bits, true> : H_Write<bits, false>;
    } else if (ctx.conf.fastmem_pointer) {
        fn = ordered ? H_WriteFastmem<bits, true> : H_WriteFastmem<bits, false>;
    } else {
        fn = ordered ? H_WriteCallback<bits, true> : H_WriteCallback<bits, false>;
    }
    const Off a = ctx.Arg(inst, 1);
    const Off b = ctx.Arg(inst, 2);
    Op& op = ctx.Emit(fn);
    op.a = a;
    op.b = b;
    op.c = group_slot;
    op.d = group_info;
    op.imm = ctx.conf.check_halt_on_memory_access ? inst->GetArg(0).GetU64() : 0;
}

template<bool write, std::size_t bits>
Handler ExclusiveHandler(const A64::UserConfig& conf, bool ordered) {
    if (!ordered) {
        return write ? H_ExclusiveWrite<bits, false> : H_ExclusiveRead<bits, false>;
    }
    if constexpr (bits == 32) {
        if (conf.page_table_exclusive_access && UsesFastPageTable(conf)) {
            const bool sext = conf.page_table_sign_extension.has_value();
            switch (KnownLayoutIndexBits(conf)) {
            case 24:
                if (sext) {
                    return write ? H_ExclusiveWrite<bits, true, 24, true> : H_ExclusiveRead<bits, true, 24, true>;
                }
                return write ? H_ExclusiveWrite<bits, true, 24> : H_ExclusiveRead<bits, true, 24>;
            case 27:
                if (sext) {
                    return write ? H_ExclusiveWrite<bits, true, 27, true> : H_ExclusiveRead<bits, true, 27, true>;
                }
                return write ? H_ExclusiveWrite<bits, true, 27> : H_ExclusiveRead<bits, true, 27>;
            }
        }
    }
    return write ? H_ExclusiveWrite<bits, true> : H_ExclusiveRead<bits, true>;
}

template<std::size_t bits>
void LowerExclusiveRead(LowerContext& ctx, IR::Inst* inst) {
    const bool ordered = IsOrdered(inst->GetArg(2).GetAccType());
    const Off a = ctx.Arg(inst, 1);
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(ExclusiveHandler<false, bits>(ctx.conf, ordered));
    op.d = d;
    op.a = a;
}

template<std::size_t bits>
void LowerExclusiveWrite(LowerContext& ctx, IR::Inst* inst) {
    const bool ordered = IsOrdered(inst->GetArg(3).GetAccType());
    const Off a = ctx.Arg(inst, 1);
    const Off b = ctx.Arg(inst, 2);
    const Off d = ctx.Dst(inst);
    Op& op = ctx.Emit(ExclusiveHandler<true, bits>(ctx.conf, ordered));
    op.d = d;
    op.a = a;
    op.b = b;
}

}

namespace {

void RegisterQuadLoad(Handler load, Handler quad) {
    static std::mutex m;
    std::lock_guard lock{m};
    if (!QuadLoads().contains(load)) {
        QuadLoads().emplace(load, quad);
    }
}

template<std::size_t bits, bool check_misaligned, bool sign_extend, bool offset, u32 index_bits>
void RegisterPlainAccessForms() {
    constexpr Handler read = H_ReadFast<bits, false, check_misaligned, sign_extend, offset, index_bits>;
    constexpr Handler read_acc = H_ReadFast<bits, false, check_misaligned, sign_extend, offset, index_bits, Op, true>;
    constexpr Handler write = H_WriteFast<bits, false, check_misaligned, sign_extend, offset, index_bits>;
    constexpr Handler write_acc = H_WriteFast<bits, false, check_misaligned, sign_extend, offset, index_bits, Op, true>;
    RegisterCompactForm(read, H_ReadFast<bits, false, check_misaligned, sign_extend, offset, index_bits, OpC>, CompactLayout::DAImm);
    RegisterCompactForm(read_acc, H_ReadFast<bits, false, check_misaligned, sign_extend, offset, index_bits, OpC, true>, CompactLayout::DAImm);
    RegisterCompactForm(write, H_WriteFast<bits, false, check_misaligned, sign_extend, offset, index_bits, OpC>, CompactLayout::ABImm);
    RegisterCompactForm(write_acc, H_WriteFast<bits, false, check_misaligned, sign_extend, offset, index_bits, OpC, true>, CompactLayout::ABImm);
    if constexpr (bits <= 64) {
        RegisterAccForm(read, read_acc);
        RegisterAccForm(H_ReadFast<bits, true, check_misaligned, sign_extend, offset, index_bits>, nullptr);
        RegisterAccForm(read_acc, nullptr);
        if constexpr (index_bits != 20 && check_misaligned == (bits != 8) && sign_extend) {
            RegisterAccForm(H_ReadConstant<bits, check_misaligned, sign_extend, index_bits, false>, nullptr);
            if constexpr (bits >= 32) {
                RegisterAccForm(H_ReadConstant<bits, check_misaligned, sign_extend, index_bits, true>, nullptr);
            }
        }
        RegisterAccForm(H_ReadLead<bits, check_misaligned, sign_extend, offset, index_bits>, nullptr);
        RegisterAccForm(H_ReadFollow<bits, check_misaligned, sign_extend, offset, index_bits>, nullptr);
        if constexpr (bits <= 32) {
            RegisterAccForm(H_ReadExtended<bits, 64, check_misaligned, sign_extend, offset, index_bits>, nullptr);
            if constexpr (bits != 32) {
                RegisterAccForm(H_ReadExtended<bits, 32, check_misaligned, sign_extend, offset, index_bits>, nullptr);
            }
        }
    } else {
        RegisterAccForm(read, read_acc, false, false);
    }
    RegisterAccForm(write, write_acc, false, false);
    if constexpr ((bits == 32 || (bits == 64 && index_bits != 20)) && check_misaligned && sign_extend) {
        constexpr Handler quad = H_ReadFast<bits, false, check_misaligned, sign_extend, offset, index_bits, Op, false, true>;
        constexpr Handler quad_acc = H_ReadFast<bits, false, check_misaligned, sign_extend, offset, index_bits, Op, true, true>;
        constexpr Handler quad_lead = H_ReadLead<bits, check_misaligned, sign_extend, offset, index_bits, true>;
        constexpr Handler quad_follow = H_ReadFollow<bits, check_misaligned, sign_extend, offset, index_bits, Op, true>;
        RegisterCompactForm(quad, H_ReadFast<bits, false, check_misaligned, sign_extend, offset, index_bits, OpC, false, true>, CompactLayout::DAImm);
        RegisterCompactForm(quad_acc, H_ReadFast<bits, false, check_misaligned, sign_extend, offset, index_bits, OpC, true, true>, CompactLayout::DAImm);
        RegisterCompactForm(quad_follow, H_ReadFollow<bits, check_misaligned, sign_extend, offset, index_bits, OpCM, true>, CompactLayout::MemReadFollow);
        RegisterAccForm(quad, quad_acc);
        RegisterAccForm(quad_lead, nullptr);
        RegisterAccForm(quad_follow, nullptr);
        RegisterQuadLoad(read, quad);
        RegisterQuadLoad(H_ReadLead<bits, check_misaligned, sign_extend, offset, index_bits>, quad_lead);
        RegisterQuadLoad(H_ReadFollow<bits, check_misaligned, sign_extend, offset, index_bits>, quad_follow);
    }
    RegisterCompactForm(H_ReadFollow<bits, check_misaligned, sign_extend, offset, index_bits>,
                        H_ReadFollow<bits, check_misaligned, sign_extend, offset, index_bits, OpCM>, CompactLayout::MemReadFollow);
    RegisterCompactForm(H_WriteFollow<bits, check_misaligned, sign_extend, offset, index_bits>,
                        H_WriteFollow<bits, check_misaligned, sign_extend, offset, index_bits, OpCM>, CompactLayout::MemWriteFollow);
}

template<std::size_t bits, u32 to, bool check_misaligned, bool sign_extend, u32 index_bits, IndexExtension ext>
void RegisterIndexedReadCompact() {
    RegisterCompactForm(H_ReadIndexed<bits, to, check_misaligned, sign_extend, index_bits, ext>,
                        H_ReadIndexed<bits, to, check_misaligned, sign_extend, index_bits, ext, OpCM>, CompactLayout::MemReadIndexed);
}

template<std::size_t bits, bool check_misaligned, bool sign_extend, u32 index_bits, IndexExtension ext>
void RegisterIndexedCompact() {
    RegisterIndexedReadCompact<bits, 0, check_misaligned, sign_extend, index_bits, ext>();
    if constexpr ((bits == 32 || (bits == 64 && index_bits != 20)) && check_misaligned && sign_extend) {
        constexpr Handler quad = H_ReadIndexed<bits, 0, check_misaligned, sign_extend, index_bits, ext, Op, true>;
        RegisterCompactForm(quad, H_ReadIndexed<bits, 0, check_misaligned, sign_extend, index_bits, ext, OpCM, true>, CompactLayout::MemReadIndexed);
        RegisterAccForm(quad, nullptr);
        RegisterQuadLoad(H_ReadIndexed<bits, 0, check_misaligned, sign_extend, index_bits, ext>, quad);
    }
    if constexpr (ext == IndexExtension::None && bits <= 32) {
        RegisterIndexedReadCompact<bits, 64, check_misaligned, sign_extend, index_bits, ext>();
        if constexpr (bits != 32) {
            RegisterIndexedReadCompact<bits, 32, check_misaligned, sign_extend, index_bits, ext>();
        }
    }
    RegisterCompactForm(H_WriteIndexed<bits, check_misaligned, sign_extend, index_bits, ext>,
                        H_WriteIndexed<bits, check_misaligned, sign_extend, index_bits, ext, OpCM>, CompactLayout::MemWriteIndexed);
}

template<std::size_t bits, bool check_misaligned, bool sign_extend, u32 index_bits>
void RegisterIndexedForms() {
    RegisterIndexedCompact<bits, check_misaligned, sign_extend, index_bits, IndexExtension::None>();
    if constexpr (index_bits != 20) {
        RegisterIndexedCompact<bits, check_misaligned, sign_extend, index_bits, IndexExtension::UXTW>();
        RegisterIndexedCompact<bits, check_misaligned, sign_extend, index_bits, IndexExtension::SXTW>();
    }
    if constexpr (bits <= 64) {
        RegisterAccForm(H_ReadIndexed<bits, 0, check_misaligned, sign_extend, index_bits>, nullptr);
        if constexpr (bits <= 32) {
            RegisterAccForm(H_ReadIndexed<bits, 64, check_misaligned, sign_extend, index_bits>, nullptr);
            if constexpr (bits != 32) {
                RegisterAccForm(H_ReadIndexed<bits, 32, check_misaligned, sign_extend, index_bits>, nullptr);
            }
        }
    }
}

template<std::size_t bits, u32 index_bits>
void RegisterAccessFormsOfSize() {
    RegisterPlainAccessForms<bits, false, false, false, index_bits>();
    RegisterPlainAccessForms<bits, false, false, true, index_bits>();
    RegisterPlainAccessForms<bits, false, true, false, index_bits>();
    RegisterPlainAccessForms<bits, false, true, true, index_bits>();
    RegisterPlainAccessForms<bits, true, false, false, index_bits>();
    RegisterPlainAccessForms<bits, true, false, true, index_bits>();
    RegisterPlainAccessForms<bits, true, true, false, index_bits>();
    RegisterPlainAccessForms<bits, true, true, true, index_bits>();
    RegisterIndexedForms<bits, false, false, index_bits>();
    RegisterIndexedForms<bits, false, true, index_bits>();
    RegisterIndexedForms<bits, true, false, index_bits>();
    RegisterIndexedForms<bits, true, true, index_bits>();
}

template<u32 index_bits>
void RegisterAccessForms() {
    RegisterAccessFormsOfSize<8, index_bits>();
    RegisterAccessFormsOfSize<16, index_bits>();
    RegisterAccessFormsOfSize<32, index_bits>();
    RegisterAccessFormsOfSize<64, index_bits>();
    RegisterAccessFormsOfSize<128, index_bits>();
}

}

void RegisterMemory(LowerFn* t) {
    RegisterAccessFormsOfSize<8, 20>();
    RegisterAccessFormsOfSize<16, 20>();
    RegisterAccessFormsOfSize<32, 20>();
    RegisterAccessFormsOfSize<64, 20>();
    RegisterAccessForms<24>();
    RegisterAccessForms<27>();
#define REG(opc, fn) t[static_cast<std::size_t>(Opcode::opc)] = fn
    REG(A64ReadMemory8, LowerRead<8>);
    REG(A64ReadMemory16, LowerRead<16>);
    REG(A64ReadMemory32, LowerRead<32>);
    REG(A64ReadMemory64, LowerRead<64>);
    REG(A64ReadMemory128, LowerRead<128>);
    REG(A64WriteMemory8, LowerWrite<8>);
    REG(A64WriteMemory16, LowerWrite<16>);
    REG(A64WriteMemory32, LowerWrite<32>);
    REG(A64WriteMemory64, LowerWrite<64>);
    REG(A64WriteMemory128, LowerWrite<128>);
    REG(A64ExclusiveReadMemory8, LowerExclusiveRead<8>);
    REG(A64ExclusiveReadMemory16, LowerExclusiveRead<16>);
    REG(A64ExclusiveReadMemory32, LowerExclusiveRead<32>);
    REG(A64ExclusiveReadMemory64, LowerExclusiveRead<64>);
    REG(A64ExclusiveReadMemory128, LowerExclusiveRead<128>);
    REG(A64ExclusiveWriteMemory8, LowerExclusiveWrite<8>);
    REG(A64ExclusiveWriteMemory16, LowerExclusiveWrite<16>);
    REG(A64ExclusiveWriteMemory32, LowerExclusiveWrite<32>);
    REG(A64ExclusiveWriteMemory64, LowerExclusiveWrite<64>);
    REG(A64ExclusiveWriteMemory128, LowerExclusiveWrite<128>);
    REG(A32ReadMemory8, LowerRead<8>);
    REG(A32ReadMemory16, LowerRead<16>);
    REG(A32ReadMemory32, LowerRead<32>);
    REG(A32ReadMemory64, LowerRead<64>);
    REG(A32WriteMemory8, LowerWrite<8>);
    REG(A32WriteMemory16, LowerWrite<16>);
    REG(A32WriteMemory32, LowerWrite<32>);
    REG(A32WriteMemory64, LowerWrite<64>);
    REG(A32ExclusiveReadMemory8, LowerExclusiveRead<8>);
    REG(A32ExclusiveReadMemory16, LowerExclusiveRead<16>);
    REG(A32ExclusiveReadMemory32, LowerExclusiveRead<32>);
    REG(A32ExclusiveReadMemory64, LowerExclusiveRead<64>);
    REG(A32ExclusiveWriteMemory8, LowerExclusiveWrite<8>);
    REG(A32ExclusiveWriteMemory16, LowerExclusiveWrite<16>);
    REG(A32ExclusiveWriteMemory32, LowerExclusiveWrite<32>);
    REG(A32ExclusiveWriteMemory64, LowerExclusiveWrite<64>);
#undef REG
}

void AddMemoryFusedPairs(AddFused add) {
    using Follow = PackedPair<PairRole::Follow>::Rec;
    constexpr Handler load = H_PackedPair<64, false, PairRole::Follow, true, true, 27, false>;
    constexpr Handler store = H_PackedPair<64, true, PairRole::Follow, true, true, 27, false>;
    constexpr Handler load_lead = H_PackedPair<64, false, PairRole::Lead, true, true, 27, false>;
    constexpr Handler store_lead = H_PackedPair<64, true, PairRole::Lead, true, true, 27, false>;
    add(load, sizeof(Follow), load, H_PackedPair<64, false, PairRole::Follow, true, true, 27, false, load>);
    add(store, sizeof(Follow), store, H_PackedPair<64, true, PairRole::Follow, true, true, 27, false, store>);
    add(load_lead, sizeof(Op), load, H_PackedPair<64, false, PairRole::Lead, true, true, 27, false, load>);
    add(store_lead, sizeof(Op), store, H_PackedPair<64, true, PairRole::Lead, true, true, 27, false, store>);

    using Ext = IndexExtension;
    constexpr Handler add64imm = H_Add64Imm_T<OpC, false>;
    constexpr Handler add64reg = H_Add64Reg_T<OpC, false>;
    constexpr Handler add64reg_acc = H_Add64Reg_T<Op, true>;
    constexpr Handler sub32reg = H_Sub32Reg_T<OpC, false>;
    constexpr Handler setsp = H_SetSP_T<OpC, false>;
    constexpr Handler setx = H_SetX_T<OpCE, false>;
    constexpr Handler setw = H_SetW_T<OpCE, false>;
    constexpr Handler getd = H_GetD_T<OpCE, false>;
    constexpr Handler setx_imm = H_SetXImm_T<Op, false>;
    constexpr Handler write_q_acc = H_WriteFast<128, false, true, true, false, 27, OpC, true>;
    constexpr Handler write_q = H_WriteFast<128, false, true, true, false, 27, OpC, false>;
    constexpr Handler write_w_offset = H_WriteFast<32, false, true, true, true, 27, OpC, false>;
    constexpr Handler write_w = H_WriteFast<32, false, true, true, false, 27, OpC, false>;
    constexpr Handler read_x = H_ReadFast<64, false, true, true, false, 27, OpC, false, false>;
    constexpr Handler read_x_offset = H_ReadFast<64, false, true, true, true, 27, OpC, false, false>;
    constexpr Handler read_x_offset_acc = H_ReadFast<64, false, true, true, true, 27, OpC, true, false>;
    constexpr Handler read_w_offset = H_ReadFast<32, false, true, true, true, 27, OpC, false, false>;
    constexpr Handler follow_write_w = H_WriteFollow<32, true, true, true, 27, OpCM>;
    constexpr Handler follow_write_x = H_WriteFollow<64, true, true, true, 27, OpCM>;
    constexpr Handler follow_read_s = H_ReadFollow<32, true, true, true, 27, OpCM, true>;
    constexpr Handler follow_read_w = H_ReadFollow<32, true, true, true, 27, OpCM, false>;
    constexpr Handler follow_read_x_base = H_ReadFollow<64, true, true, false, 27, OpCM, false>;
    constexpr Handler indexed_read_x = H_ReadIndexed<64, 0, true, true, 27, Ext::None, OpCM, false>;
    constexpr Handler indexed_read_s = H_ReadIndexed<32, 0, true, true, 27, Ext::None, OpCM, true>;
    constexpr Handler indexed_write_w = H_WriteIndexed<32, true, true, 27, Ext::None, OpCM>;
    constexpr Handler lead_write_w = H_WriteLead<32, true, true, true, 27>;
    constexpr Handler lead_write_x_base = H_WriteLead<64, true, true, false, 27>;
    constexpr Handler constant_read_x = H_ReadConstant<64, true, true, 27, false>;
    constexpr Handler extended_read_w_offset = H_ReadExtended<32, 64, true, true, true, 27>;
    constexpr Handler extended_read_w = H_ReadExtended<32, 64, true, true, false, 27>;
    constexpr Handler extended_read_h_offset = H_ReadExtended<16, 64, true, true, true, 27>;
    constexpr Handler load_q = H_PackedPair<128, false, PairRole::Follow, true, true, 27, false>;
    constexpr Handler store_q = H_PackedPair<128, true, PairRole::Follow, true, true, 27, false>;
    constexpr Handler load_load = H_PackedPair<64, false, PairRole::Follow, true, true, 27, false, load>;
    constexpr Handler store_store = H_PackedPair<64, true, PairRole::Follow, true, true, 27, false, store>;
    constexpr Handler store_lead_store = H_PackedPair<64, true, PairRole::Lead, true, true, 27, false, store>;

    add(add64reg, sizeof(OpC), write_q_acc, H_Add64Reg_T<OpC, false, write_q_acc>);
    add(write_q_acc, sizeof(OpC), add64imm, H_WriteFast<128, false, true, true, false, 27, OpC, true, add64imm>);
    add(sub32reg, sizeof(OpC), write_w_offset, H_Sub32Reg_T<OpC, false, write_w_offset>);
    add(read_x, sizeof(OpC), indexed_read_s, H_ReadFast<64, false, true, true, false, 27, OpC, false, false, indexed_read_s>);
    add(read_x_offset, sizeof(OpC), add64imm, H_ReadFast<64, false, true, true, true, 27, OpC, false, false, add64imm>);
    add(read_w_offset, sizeof(OpC), add64reg_acc, H_ReadFast<32, false, true, true, true, 27, OpC, false, false, add64reg_acc>);
    add(setx, sizeof(OpCE), read_x_offset, H_SetX_T<OpCE, false, read_x_offset>);
    add(add64reg, sizeof(OpC), extended_read_h_offset, H_Add64Reg_T<OpC, false, extended_read_h_offset>);

    add(follow_write_w, sizeof(OpCM), follow_read_s, H_WriteFollow<32, true, true, true, 27, OpCM, follow_read_s>);
    add(follow_write_w, sizeof(OpCM), follow_read_w, H_WriteFollow<32, true, true, true, 27, OpCM, follow_read_w>);
    add(follow_read_w, sizeof(OpCM), follow_write_w, H_ReadFollow<32, true, true, true, 27, OpCM, false, follow_write_w>);
    add(follow_read_s, sizeof(OpCM), indexed_write_w, H_ReadFollow<32, true, true, true, 27, OpCM, true, indexed_write_w>);
    add(follow_read_x_base, sizeof(OpCM), add64imm, H_ReadFollow<64, true, true, false, 27, OpCM, false, add64imm>);
    add(follow_write_x, sizeof(OpCM), follow_write_x, H_WriteFollow<64, true, true, true, 27, OpCM, follow_write_x>);
    add(follow_write_x, sizeof(OpCM), setsp, H_WriteFollow<64, true, true, true, 27, OpCM, setsp>);
    add(follow_write_x, sizeof(OpCM), add64imm, H_WriteFollow<64, true, true, true, 27, OpCM, add64imm>);
    add(follow_write_x, sizeof(OpCM), store, H_WriteFollow<64, true, true, true, 27, OpCM, store>);
    add(lead_write_w, sizeof(Op), follow_read_s, H_WriteLead<32, true, true, true, 27, follow_read_s>);
    add(lead_write_x_base, sizeof(Op), follow_write_x, H_WriteLead<64, true, true, false, 27, follow_write_x>);
    add(lead_write_x_base, sizeof(Op), setsp, H_WriteLead<64, true, true, false, 27, setsp>);
    add(add64imm, sizeof(OpC), lead_write_x_base, H_Add64Imm_T<OpC, false, lead_write_x_base>);
    add(add64imm, sizeof(OpC), follow_write_x, H_Add64Imm_T<OpC, false, follow_write_x>);
    add(setsp, sizeof(OpC), follow_write_x, H_SetSP_T<OpC, false, follow_write_x>);

    add(indexed_read_x, sizeof(OpCM), indexed_read_s, H_ReadIndexed<64, 0, true, true, 27, Ext::None, OpCM, false, indexed_read_s>);
    add(indexed_read_x, sizeof(OpCM), add64imm, H_ReadIndexed<64, 0, true, true, 27, Ext::None, OpCM, false, add64imm>);
    add(indexed_read_s, sizeof(OpCM), lead_write_w, H_ReadIndexed<32, 0, true, true, 27, Ext::None, OpCM, true, lead_write_w>);
    add(indexed_write_w, sizeof(OpCM), add64imm, H_WriteIndexed<32, true, true, 27, Ext::None, OpCM, add64imm>);
    add(indexed_write_w, sizeof(OpCM), indexed_read_x, H_WriteIndexed<32, true, true, 27, Ext::None, OpCM, indexed_read_x>);
    add(constant_read_x, sizeof(Op), setx_imm, H_ReadConstant<64, true, true, 27, false, setx_imm>);
    add(constant_read_x, sizeof(Op), read_x_offset_acc, H_ReadConstant<64, true, true, 27, false, read_x_offset_acc>);
    add(extended_read_w_offset, sizeof(Op), extended_read_w, H_ReadExtended<32, 64, true, true, true, 27, extended_read_w>);

    add(load, sizeof(Follow), add64imm, H_PackedPair<64, false, PairRole::Follow, true, true, 27, false, add64imm>);
    add(load, sizeof(Follow), store, H_PackedPair<64, false, PairRole::Follow, true, true, 27, false, store>);
    add(store, sizeof(Follow), add64imm, H_PackedPair<64, true, PairRole::Follow, true, true, 27, false, add64imm>);
    add(store, sizeof(Follow), load, H_PackedPair<64, true, PairRole::Follow, true, true, 27, false, load>);
    add(store, sizeof(Follow), setx, H_PackedPair<64, true, PairRole::Follow, true, true, 27, false, setx>);
    add(store, sizeof(Follow), setw, H_PackedPair<64, true, PairRole::Follow, true, true, 27, false, setw>);
    add(store_lead, sizeof(Op), add64imm, H_PackedPair<64, true, PairRole::Lead, true, true, 27, false, add64imm>);
    add(load_q, sizeof(Follow), add64imm, H_PackedPair<128, false, PairRole::Follow, true, true, 27, false, add64imm>);
    add(store_q, sizeof(Follow), add64imm, H_PackedPair<128, true, PairRole::Follow, true, true, 27, false, add64imm>);
    add(store_q, sizeof(Follow), load_q, H_PackedPair<128, true, PairRole::Follow, true, true, 27, false, load_q>);
    add(add64imm, sizeof(OpC), store, H_Add64Imm_T<OpC, false, store>);
    add(add64imm, sizeof(OpC), store_lead, H_Add64Imm_T<OpC, false, store_lead>);
    add(setsp, sizeof(OpC), store, H_SetSP_T<OpC, false, store>);
    add(setx, sizeof(OpCE), store, H_SetX_T<OpCE, false, store>);
    add(getd, sizeof(OpCE), store, H_GetD_T<OpCE, false, store>);

    add(load, sizeof(Follow), load_load, H_PackedPair<64, false, PairRole::Follow, true, true, 27, false, load_load>);
    add(store, sizeof(Follow), store_store, H_PackedPair<64, true, PairRole::Follow, true, true, 27, false, store_store>);
    add(load_lead, sizeof(Op), load_load, H_PackedPair<64, false, PairRole::Lead, true, true, 27, false, load_load>);
    add(store_lead, sizeof(Op), store_store, H_PackedPair<64, true, PairRole::Lead, true, true, 27, false, store_store>);
    add(setsp, sizeof(OpC), store_store, H_SetSP_T<OpC, false, store_store>);
    add(add64imm, sizeof(OpC), store_store, H_Add64Imm_T<OpC, false, store_store>);
    add(add64imm, sizeof(OpC), store_lead_store, H_Add64Imm_T<OpC, false, store_lead_store>);

    constexpr Handler load_store = H_PackedPair<64, false, PairRole::Follow, true, true, 27, false, store>;
    constexpr Handler store_load = H_PackedPair<64, true, PairRole::Follow, true, true, 27, false, load>;
    constexpr Handler store_load_store = H_PackedPair<64, true, PairRole::Follow, true, true, 27, false, load_store>;
    constexpr Handler load_store_load = H_PackedPair<64, false, PairRole::Follow, true, true, 27, false, store_load>;
    add(load, sizeof(Follow), store_load, load_store_load);
    add(store, sizeof(Follow), load_store, store_load_store);
    add(load, sizeof(Follow), store_load_store, H_PackedPair<64, false, PairRole::Follow, true, true, 27, false, store_load_store>);
    add(load_lead, sizeof(Op), store_lead, H_PackedPair<64, false, PairRole::Lead, true, true, 27, false, store_lead>);
    add(store_lead, sizeof(Op), load_store_load, H_PackedPair<64, true, PairRole::Lead, true, true, 27, false, load_store_load>);

    constexpr Handler add64imm_if = H_Add64Imm_T<OpC, false, T_IfCompact>;
    constexpr Handler write_q_acc_if = H_WriteFast<128, false, true, true, false, 27, OpC, true, add64imm_if>;
    constexpr Handler add64reg_write_q_acc = H_Add64Reg_T<OpC, false, write_q_acc>;
    add(write_q_acc, sizeof(OpC), add64imm_if, write_q_acc_if);
    add(add64reg, sizeof(OpC), write_q_acc_if, H_Add64Reg_T<OpC, false, write_q_acc_if>);
    add(write_q_acc, sizeof(OpC), add64reg_write_q_acc, H_WriteFast<128, false, true, true, false, 27, OpC, true, add64reg_write_q_acc>);
    add(write_q, sizeof(OpC), add64reg_write_q_acc, H_WriteFast<128, false, true, true, false, 27, OpC, false, add64reg_write_q_acc>);
    add(indexed_write_w, sizeof(OpCM), T_IfCompact, H_WriteIndexed<32, true, true, 27, Ext::None, OpCM, T_IfCompact>);
    add(store_q, sizeof(Follow), add64imm_if, H_PackedPair<128, true, PairRole::Follow, true, true, 27, false, add64imm_if>);

    constexpr Handler indexed_read_x_s = H_ReadIndexed<64, 0, true, true, 27, Ext::None, OpCM, false, indexed_read_s>;
    constexpr Handler indexed_read_s_x_s = H_ReadIndexed<32, 0, true, true, 27, Ext::None, OpCM, true, indexed_read_x_s>;
    add(indexed_read_s, sizeof(OpCM), indexed_read_x_s, indexed_read_s_x_s);
    add(indexed_read_x, sizeof(OpCM), indexed_read_s_x_s, H_ReadIndexed<64, 0, true, true, 27, Ext::None, OpCM, false, indexed_read_s_x_s>);

    constexpr Handler fadd = H_FPAdd32_T<OpC, false, 16>;
    constexpr Handler fadd_acc = H_FPAdd32_T<Op, true, 16>;
    constexpr Handler fsub = H_FPSub32_T<OpC, false, 16>;
    constexpr Handler fmul = H_FPMul32_T<OpC, false, 16>;
    constexpr Handler fmul_fadd = H_FPMul32_T<OpC, false, 16, fadd>;
    constexpr Handler fsub_write = H_FPSub32_T<OpC, false, 16, indexed_write_w>;
    constexpr Handler fadd_fsub_write = H_FPAdd32_T<OpC, false, 16, fsub_write>;
    constexpr Handler fadd_acc_follow_write = H_FPAdd32_T<Op, true, 16, follow_write_w>;
    constexpr Handler follow_read_s_fadd = H_ReadFollow<32, true, true, true, 27, OpCM, true, fadd_acc>;
    add(follow_read_s, sizeof(OpCM), fadd_acc, follow_read_s_fadd);
    add(fadd_acc, sizeof(Op), follow_write_w, fadd_acc_follow_write);
    add(follow_read_s, sizeof(OpCM), fadd_acc_follow_write, H_ReadFollow<32, true, true, true, 27, OpCM, true, fadd_acc_follow_write>);
    add(follow_write_w, sizeof(OpCM), follow_read_s_fadd, H_WriteFollow<32, true, true, true, 27, OpCM, follow_read_s_fadd>);
    add(lead_write_w, sizeof(Op), follow_read_s_fadd, H_WriteLead<32, true, true, true, 27, follow_read_s_fadd>);
    add(fsub, sizeof(OpC), indexed_write_w, fsub_write);
    add(fadd, sizeof(OpC), fsub_write, fadd_fsub_write);
    add(indexed_read_s, sizeof(OpCM), fadd_fsub_write, H_ReadIndexed<32, 0, true, true, 27, Ext::None, OpCM, true, fadd_fsub_write>);
    add(fadd, sizeof(OpC), follow_read_s, H_FPAdd32_T<OpC, false, 16, follow_read_s>);
    add(fmul, sizeof(OpC), follow_read_s, H_FPMul32_T<OpC, false, 16, follow_read_s>);
    add(follow_read_s, sizeof(OpCM), fmul, H_ReadFollow<32, true, true, true, 27, OpCM, true, fmul>);
    add(follow_read_s, sizeof(OpCM), fmul_fadd, H_ReadFollow<32, true, true, true, 27, OpCM, true, fmul_fadd>);

    constexpr Handler pop_rsb = T_SetPCPopRSB64_T<OpC>;
    constexpr Handler add64imm_pop = H_Add64Imm_T<OpC, false, pop_rsb>;
    constexpr Handler setx_imm_dispatch = H_SetXImm_T<Op, false, T_SetPCDispatch64_T<OpC>>;
    add(constant_read_x, sizeof(Op), setx_imm_dispatch, H_ReadConstant<64, true, true, 27, false, setx_imm_dispatch>);
    add(follow_read_x_base, sizeof(OpCM), add64imm_pop, H_ReadFollow<64, true, true, false, 27, OpCM, false, add64imm_pop>);
    add(load, sizeof(Follow), add64imm_pop, H_PackedPair<64, false, PairRole::Follow, true, true, 27, false, add64imm_pop>);
    add(write_w, sizeof(OpC), pop_rsb, H_WriteFast<32, false, true, true, false, 27, OpC, false, pop_rsb>);
    add(read_x_offset_acc, sizeof(OpC), pop_rsb, H_ReadFast<64, false, true, true, true, 27, OpC, true, false, pop_rsb>);

    constexpr Handler follow_read_write_w = H_ReadFollow<32, true, true, true, 27, OpCM, false, follow_write_w>;
    constexpr Handler follow_write_read_w = H_WriteFollow<32, true, true, true, 27, OpCM, follow_read_w>;
    constexpr Handler follow_write_read_write_w = H_WriteFollow<32, true, true, true, 27, OpCM, follow_read_write_w>;
    add(follow_write_w, sizeof(OpCM), follow_read_write_w, follow_write_read_write_w);
    add(follow_read_w, sizeof(OpCM), follow_write_read_w, H_ReadFollow<32, true, true, true, 27, OpCM, false, follow_write_read_w>);
    add(follow_read_w, sizeof(OpCM), follow_write_read_write_w, H_ReadFollow<32, true, true, true, 27, OpCM, false, follow_write_read_write_w>);

    constexpr Handler getsp = H_GetSP_T<OpC, false>;
    constexpr Handler lead_setsp = H_WriteLead<64, true, true, false, 27, setsp>;
    constexpr Handler lead_follow = H_WriteLead<64, true, true, false, 27, follow_write_x>;
    constexpr Handler add64imm_lead_setsp = H_Add64Imm_T<OpC, false, lead_setsp>;
    constexpr Handler add64imm_lead_follow = H_Add64Imm_T<OpC, false, lead_follow>;
    add(add64imm, sizeof(OpC), lead_setsp, add64imm_lead_setsp);
    add(add64imm, sizeof(OpC), lead_follow, add64imm_lead_follow);
    add(getsp, sizeof(OpC), add64imm_lead_setsp, H_GetSP_T<OpC, false, add64imm_lead_setsp>);
    constexpr Handler follow_setsp = H_WriteFollow<64, true, true, true, 27, OpCM, setsp>;
    constexpr Handler lead_follow_setsp = H_WriteLead<64, true, true, false, 27, follow_setsp>;
    constexpr Handler add64imm_lead_follow_setsp = H_Add64Imm_T<OpC, false, lead_follow_setsp>;
    add(lead_write_x_base, sizeof(Op), follow_setsp, lead_follow_setsp);
    add(add64imm, sizeof(OpC), lead_follow_setsp, add64imm_lead_follow_setsp);
    add(getsp, sizeof(OpC), add64imm_lead_follow_setsp, H_GetSP_T<OpC, false, add64imm_lead_follow_setsp>);
    constexpr Handler getd_store = H_GetD_T<OpCE, false, store>;
    add(getd, sizeof(OpCE), getd, H_GetD_T<OpCE, false, getd>);
    add(getd, sizeof(OpCE), getd_store, H_GetD_T<OpCE, false, getd_store>);
    add(read_x, sizeof(OpC), read_x_offset_acc, H_ReadFast<64, false, true, true, false, 27, OpC, false, false, read_x_offset_acc>);
    constexpr Handler follow_write_x_full = H_WriteFollow<64, true, true, true, 27, Op>;
    add(follow_write_x_full, sizeof(Op), follow_write_x_full, H_WriteFollow<64, true, true, true, 27, Op, follow_write_x_full>);
}

}
