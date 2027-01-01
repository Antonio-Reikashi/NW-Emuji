// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include "NWVU1MetadataKnownTables.h"

namespace NWVU1RegisterMetadata {
template <class Record, std::uint8_t LastPipe, std::size_t PairCount = 2048>
class Cache final
{
    static_assert(PairCount && !(PairCount & (PairCount - 1)));
    static constexpr std::uint8_t Key = 0x80, Upper = 1, Lower = 2;

public:
#if defined(NW_NOJIT_VU1_CONFLICT_PLAN) && NW_NOJIT_VU1_CONFLICT_PLAN
    struct ConflictPlan
    {
        std::uint8_t save_vf = 0;
        std::uint8_t flags = 0;
        static constexpr std::uint8_t SaveClip = 1, DiscardLower = 2;
    };
#endif
    struct Entry
    {
        Record upper{}, lower{};
        std::uint32_t pc = 0, lower_word = 0, upper_word = 0;
        std::uint8_t valid = 0;
#if defined(NW_NOJIT_VU1_CONFLICT_PLAN) && NW_NOJIT_VU1_CONFLICT_PLAN
        ConflictPlan conflict{};
#endif
#if defined(NW_NOJIT_VU1_EXECUTE_CACHE) && NW_NOJIT_VU1_EXECUTE_CACHE
        void (*upper_execute)() = nullptr;
        void (*lower_execute)() = nullptr;
#endif
    };

#if defined(NW_NOJIT_VU1_BORROW_METADATA) && NW_NOJIT_VU1_BORROW_METADATA
    static bool HasUpperMetadata(const Entry& entry) { return (entry.valid & Upper) != 0; }
    static bool HasLowerMetadata(const Entry& entry) { return (entry.valid & Lower) != 0; }
#endif

    Entry& BeginPair(std::uint32_t byte_pc, std::uint32_t lower, std::uint32_t upper)
    {
        Entry& entry = entries_[(byte_pc >> 3) & (PairCount - 1)];
        if (!(entry.valid & Key) || entry.pc != byte_pc ||
            entry.lower_word != lower || entry.upper_word != upper)
        {
            entry.pc = byte_pc;
            entry.lower_word = lower;
            entry.upper_word = upper;
            entry.valid = Key;
        }
        return entry;
    }

#if defined(NW_NOJIT_VU1_EXECUTE_CACHE) && NW_NOJIT_VU1_EXECUTE_CACHE
    template <class Resolver>
    static void ResolveExecute(Entry& entry, Resolver resolver)
    {
        if (!(entry.valid & 4u))
        {
            const auto dispatch = resolver(entry.lower_word, entry.upper_word);
            entry.upper_execute = dispatch.upper;
            entry.lower_execute = dispatch.lower;
            entry.valid |= 4u;
        }
    }
#endif

#if defined(NW_NOJIT_VU1_CONFLICT_PLAN) && NW_NOJIT_VU1_CONFLICT_PLAN
    static const ConflictPlan* TryConflictPlan(Entry& entry)
    {
        if ((entry.valid & (Key | Upper | Lower)) != (Key | Upper | Lower) ||
            (entry.upper_word & 0x80000000u) ||
            (entry.upper_word & 0x7ffu) == 0x2ffu)
            return nullptr;
        constexpr std::uint8_t Planned = 8;
        if (!(entry.valid & Planned))
        {
            if (!KnownUpper(entry.upper_word) || !KnownLower(entry.lower_word))
                return nullptr;
            constexpr std::uint32_t Clip = 1u << 18;
            const auto& upper = entry.upper;
            const auto& lower = entry.lower;
            ConflictPlan plan{};
            if (upper.VFwrite)
            {
                if (lower.VFwrite == upper.VFwrite)
                    plan.flags |= ConflictPlan::DiscardLower;
                if (lower.VFread0 == upper.VFwrite || lower.VFread1 == upper.VFwrite)
                    plan.save_vf = upper.VFwrite;
            }
            if (upper.VIwrite & Clip)
            {
                if (lower.VIwrite & Clip)
                    plan.flags |= ConflictPlan::DiscardLower;
                if (lower.VIread & Clip)
                    plan.flags |= ConflictPlan::SaveClip;
            }
            entry.conflict = plan;
            entry.valid |= Planned;
        }
        return &entry.conflict;
    }
#endif

    template <class Decoder>
    static void DecodeUpper(Entry& entry, Record& output, Decoder decoder)
    {
        Decode(entry, output, Upper, entry.upper, [&] { return KnownUpper(entry.upper_word); }, decoder);
    }

    template <class Decoder>
    static void DecodeLower(Entry& entry, Record& output, Decoder decoder)
    {
        if (entry.upper_word & 0x80000000u)
        {
            output = {};
            return;
        }
        Decode(entry, output, Lower, entry.lower, [&] { return KnownLower(entry.lower_word); }, decoder);
    }

private:
    template <class Known, class Decoder>
    static void Decode(Entry& entry, Record& output, std::uint8_t bit,
                       Record& saved, Known known, Decoder decoder)
    {
        if (entry.valid & bit)
        {
            output = saved;
            return;
        }
        if (!known())
        {
            decoder(&output);
            return;
        }
        Record decoded{};
        decoder(&decoded);
        output = decoded;
        if (decoded.pipe <= LastPipe)
        {
            saved = decoded;
            entry.valid |= bit;
        }
    }

    std::array<Entry, PairCount> entries_{};
};
}
