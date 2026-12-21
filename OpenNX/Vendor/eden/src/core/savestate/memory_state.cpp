// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <exception>
#include <format>
#include <map>
#include <mutex>
#include <set>
#include <system_error>
#include <thread>
#include <sys/mman.h>
#include <unistd.h>

#include "common/cityhash.h"
#include "common/zstd_compression.h"
#include "core/core.h"
#include "core/hle/kernel/k_memory_block.h"
#include "core/hle/kernel/k_process.h"
#include "core/memory.h"
#include "core/savestate/memory_state.h"

namespace Core::SaveState {

namespace {

constexpr u64 PageSize = 0x1000;
constexpr u64 MaxBlocks = 1u << 20;

}

bool BlockHoldsData(u32 state) {
    using Kernel::KMemoryState;
    const auto s = static_cast<KMemoryState>(state);
    if (s == KMemoryState::ThreadLocal) {
        return true;
    }
    if (False(s & KMemoryState::FlagMapped)) {
        return false;
    }
    const auto base = static_cast<u32>(s & KMemoryState::Mask);
    return base != static_cast<u32>(Kernel::Svc::MemoryState::Io) &&
           base != static_cast<u32>(Kernel::Svc::MemoryState::Static);
}

ProcessLayout CaptureLayout(Kernel::KProcess& process) {
    const auto& pt = process.GetPageTable().GetBasePageTable();
    ProcessLayout l;
    l.address_space_start = GetInteger(pt.GetAddressSpaceStart());
    l.address_space_end = l.address_space_start + pt.GetAddressSpaceSize();
    l.code_region_start = GetInteger(pt.GetCodeRegionStart());
    l.code_region_end = l.code_region_start + pt.GetCodeRegionSize();
    l.heap_region_start = GetInteger(pt.GetHeapRegionStart());
    l.heap_region_end = l.heap_region_start + pt.GetHeapRegionSize();
    l.alias_region_start = GetInteger(pt.GetAliasRegionStart());
    l.alias_region_end = l.alias_region_start + pt.GetAliasRegionSize();
    l.stack_region_start = GetInteger(pt.GetStackRegionStart());
    l.stack_region_end = l.stack_region_start + pt.GetStackRegionSize();
    l.kernel_map_region_start = GetInteger(pt.GetKernelMapRegionStart());
    l.kernel_map_region_end = l.kernel_map_region_start + pt.GetKernelMapRegionSize();
    l.alias_code_region_start = GetInteger(pt.GetAliasCodeRegionStart());
    l.alias_code_region_end = l.alias_code_region_start + pt.GetAliasCodeRegionSize();
    l.current_heap_end = GetInteger(pt.GetCurrentHeapEnd());
    l.mapped_physical_memory_size = pt.GetMappedPhysicalMemorySize();
    l.max_heap_size = pt.GetMaxHeapSize();
    return l;
}

std::vector<SavedBlock> CaptureBlocks(Kernel::KProcess& process) {
    auto& page_table = process.GetPageTable();
    std::vector<SavedBlock> blocks;
    const u64 end = GetInteger(page_table.GetAddressSpaceStart()) + page_table.GetAddressSpaceSize();
    for (u64 addr = 0; addr < end;) {
        Kernel::KMemoryInfo info{};
        Kernel::Svc::PageInfo page_info{};
        if (page_table.QueryInfo(&info, &page_info, addr).IsError() || info.m_size == 0) {
            break;
        }
        if (static_cast<u32>(info.m_state) != static_cast<u32>(Kernel::KMemoryState::Free)) {
            SavedBlock b;
            b.address = info.m_address;
            b.size = info.m_size;
            b.state = static_cast<u32>(info.m_state);
            b.permission = static_cast<u8>(info.m_permission);
            b.attribute = static_cast<u8>(info.m_attribute);
            b.original_permission = static_cast<u8>(info.m_original_permission);
            b.disable_merge_attribute = static_cast<u8>(info.m_disable_merge_attribute);
            b.ipc_lock_count = info.m_ipc_lock_count;
            b.device_use_count = info.m_device_use_count;
            blocks.push_back(b);
        }
        addr = info.m_address + info.m_size;
    }

    std::map<u64, std::pair<u64, u64>> locked_by_physical;
    for (const auto& b : blocks) {
        if ((b.attribute & static_cast<u8>(Kernel::KMemoryAttribute::Locked)) == 0 ||
            !BlockHoldsData(b.state)) {
            continue;
        }
        for (u64 off = 0; off < b.size; off += PageSize) {
            Kernel::KPhysicalAddress pa{};
            if (page_table.GetPhysicalAddress(&pa, b.address + off)) {
                locked_by_physical[GetInteger(pa)] = {b.address + off, PageSize};
            }
        }
    }
    if (!locked_by_physical.empty()) {
        for (auto& b : blocks) {
            if ((b.attribute & static_cast<u8>(Kernel::KMemoryAttribute::Locked)) != 0 ||
                !BlockHoldsData(b.state)) {
                continue;
            }
            Kernel::KPhysicalAddress pa{};
            if (!page_table.GetPhysicalAddress(&pa, b.address)) {
                continue;
            }
            if (auto it = locked_by_physical.find(GetInteger(pa)); it != locked_by_physical.end()) {
                b.alias_source = it->second.first;
            }
        }
    }
    return blocks;
}

namespace {

template <typename F>
bool ParallelFor(size_t count, F&& fn) {
    const unsigned workers =
        std::max(1u, std::min({4u, std::thread::hardware_concurrency(), unsigned(count)}));
    std::atomic<size_t> next{0};
    std::atomic<bool> ok{true};
    std::mutex failure_mutex;
    std::exception_ptr failure;
    const auto work = [&] {
        try {
            for (size_t i = next++; i < count && ok; i = next++) {
                if (!fn(i)) {
                    ok = false;
                }
            }
        } catch (...) {
            ok = false;
            std::scoped_lock lk{failure_mutex};
            failure = std::current_exception();
        }
    };
    {
        std::vector<std::jthread> threads;
        threads.reserve(workers);
        for (unsigned w = 0; w < workers; ++w) {
            try {
                threads.emplace_back(work);
            } catch (const std::system_error&) {
                if (threads.empty()) {
                    throw;
                }
                break;
            }
        }
    }
    if (failure) {
        std::rethrow_exception(failure);
    }
    return ok;
}

struct PieceRange {
    u64 address;
    u64 size;
    bool steady{};
};

class FirstPlaces {
public:
    u64 FindOrAdd(const u128& hash, u64 address) {
        auto& part = m_parts[hash[0] % m_parts.size()];
        std::scoped_lock lk{part.mutex};
        const auto [it, added] = part.places.try_emplace(hash, address);
        return added ? 0 : it->second;
    }

private:
    struct Part {
        std::mutex mutex;
        std::map<u128, u64> places;
    };
    std::array<Part, 16> m_parts;
};

bool IsState(const SavedBlock& b, Kernel::Svc::MemoryState state) {
    return (b.state & static_cast<u32>(Kernel::KMemoryState::Mask)) == static_cast<u32>(state);
}

bool HasOwnContents(const SavedBlock& b) {
    return BlockHoldsData(b.state) && b.alias_source == 0 &&
           !IsState(b, Kernel::Svc::MemoryState::Code);
}

std::vector<PieceRange> PiecesOf(const MemoryMap& map) {
    std::vector<PieceRange> out;
    for (const auto& b : map.blocks) {
        if (!HasOwnContents(b)) {
            continue;
        }
        for (u64 off = 0; off < b.size; off += MemoryPieceBytes) {
            out.push_back({b.address + off, std::min(MemoryPieceBytes, b.size - off),
                           !IsState(b, Kernel::Svc::MemoryState::Shared)});
        }
    }
    return out;
}

template <typename F>
bool ForEachHostRun(Kernel::KProcess& process, u64 address, u64 size, F&& fn) {
    auto& memory = process.GetMemory();
    u8* run = nullptr;
    u64 run_offset = 0;
    u64 run_size = 0;
    for (u64 off = 0; off < size; off += PageSize) {
        u8* const p = memory.GetPointerSilent(address + off);
        if (p == nullptr) {
            return false;
        }
        if (run != nullptr && p == run + run_size) {
            run_size += PageSize;
            continue;
        }
        if (run != nullptr) {
            fn(run, run_offset, run_size);
        }
        run = p;
        run_offset = off;
        run_size = PageSize;
    }
    if (run != nullptr) {
        fn(run, run_offset, run_size);
    }
    return true;
}

template <typename F>
void ForEachTouchedPart(u8* base, u64 size, F&& fn) {
    static const u64 host_page = static_cast<u64>(::getpagesize());
    const uintptr_t start = reinterpret_cast<uintptr_t>(base) & ~(host_page - 1);
    const uintptr_t end = reinterpret_cast<uintptr_t>(base) + size;
    std::vector<char> present((end - start + host_page - 1) / host_page);
#ifdef __APPLE__
    const bool known = ::mincore(reinterpret_cast<void*>(start), end - start, present.data()) == 0;
    constexpr int touched_mask = MINCORE_INCORE | MINCORE_PAGED_OUT;
#else
    const bool known = false;
    constexpr int touched_mask = 1;
#endif
    u64 done = 0;
    while (done < size) {
        const uintptr_t at = reinterpret_cast<uintptr_t>(base) + done;
        size_t index = (at - start) / host_page;
        const bool touched = !known || (present[index] & touched_mask) != 0;
        uintptr_t stop = at;
        while (stop < end && (!known || ((present[index] & touched_mask) != 0)) == touched) {
            stop = std::min<uintptr_t>(end, start + (index + 1) * host_page);
            ++index;
        }
        const u64 part = stop - at;
        fn(base + done, done, part, touched);
        done += part;
    }
}

bool IsZero(const u8* p, u64 size) {
    return size == 0 || (p[0] == 0 && std::memcmp(p, p + 1, size - 1) == 0);
}

}

MemoryMap CaptureMap(Kernel::KProcess& process) {
    return {CaptureLayout(process), CaptureBlocks(process)};
}

bool WriteContents(Kernel::KProcess& process, const MemoryMap& map, StateFileWriter& file,
                   std::vector<EqualMemory>& equal, MemoryStats& stats,
                   const std::atomic<bool>* cancel) {
    const auto pieces = PiecesOf(map);
    FirstPlaces first_places;
    std::mutex equal_mutex;
    std::atomic<u64> read{0};
    std::atomic<u64> stored{0};
    const bool ok = ParallelFor(pieces.size(), [&](size_t i) {
        if (cancel != nullptr && cancel->load()) {
            return false;
        }
        const auto& piece = pieces[i];
        thread_local std::vector<u8> buffer;
        bool empty = true;
        const bool mapped = ForEachHostRun(
            process, piece.address, piece.size, [&](u8* p, u64 offset, u64 size) {
                ForEachTouchedPart(p, size, [&](u8* part, u64 at, u64 bytes, bool touched) {
                    if (!touched) {
                        return;
                    }
                    read += bytes;
                    if (empty) {
                        if (IsZero(part, bytes)) {
                            return;
                        }
                        buffer.assign(piece.size, 0);
                        empty = false;
                    }
                    std::memcpy(buffer.data() + offset + at, part, bytes);
                });
            });
        if (!mapped) {
            return false;
        }
        if (empty) {
            return file.AddMemory(piece.address, piece.size, {});
        }
        if (piece.steady) {
            thread_local std::vector<u8> other;
            other.resize(EqualMemoryBytes);
            for (u64 at = 0; at + EqualMemoryBytes <= piece.size; at += EqualMemoryBytes) {
                u8* const block = buffer.data() + at;
                if (IsZero(block, EqualMemoryBytes)) {
                    continue;
                }
                const auto hash = Common::CityHash128(reinterpret_cast<const char*>(block),
                                                      EqualMemoryBytes);
                const u64 source = first_places.FindOrAdd(hash, piece.address + at);
                if (source == 0 ||
                    !process.GetMemory().ReadBlockUnsafe(source, other.data(), other.size()) ||
                    std::memcmp(other.data(), block, EqualMemoryBytes) != 0) {
                    continue;
                }
                std::memset(block, 0, EqualMemoryBytes);
                std::scoped_lock lk{equal_mutex};
                equal.push_back({piece.address + at, source});
            }
        }
        const auto packed =
            Common::Compression::CompressDataZSTD(buffer.data(), buffer.size(), 1);
        stored += packed.size();
        return !packed.empty() && file.AddMemory(piece.address, piece.size, packed);
    });
    stats.pieces = pieces.size();
    stats.read_bytes = read;
    stats.stored_bytes = stored;
    stats.equal_bytes = equal.size() * EqualMemoryBytes;
    for (const auto& p : pieces) {
        stats.mapped_bytes += p.size;
    }
    std::sort(equal.begin(), equal.end(),
              [](const auto& a, const auto& b) { return a.address < b.address; });
    return ok;
}

bool ContentsMatchMap(const MemoryMap& map, const StateFileReader& file) {
    auto expected = PiecesOf(map);
    const auto& found = file.Pieces();
    if (expected.size() != found.size()) {
        return false;
    }
    std::vector<PieceRange> actual;
    for (const auto& p : found) {
        actual.push_back({p.address, p.raw_size});
    }
    const auto by_address = [](const PieceRange& a, const PieceRange& b) {
        return a.address < b.address;
    };
    std::sort(expected.begin(), expected.end(), by_address);
    std::sort(actual.begin(), actual.end(), by_address);
    return std::equal(expected.begin(), expected.end(), actual.begin(),
                      [](const PieceRange& a, const PieceRange& b) {
                          return a.address == b.address && a.size == b.size;
                      });
}

bool EqualMemoryFits(const MemoryMap& map, std::span<const EqualMemory> equal) {
    const auto pieces = PiecesOf(map);
    const auto inside = [&](u64 address) {
        const auto next = std::upper_bound(pieces.begin(), pieces.end(), address,
                                           [](u64 a, const PieceRange& p) { return a < p.address; });
        if (next == pieces.begin()) {
            return false;
        }
        const auto& p = *(next - 1);
        const u64 at = address - p.address;
        return at % EqualMemoryBytes == 0 && at < p.size && p.size - at >= EqualMemoryBytes;
    };
    std::set<u64> places;
    for (const auto& e : equal) {
        if (!inside(e.address) || !inside(e.source) || !places.insert(e.address).second) {
            return false;
        }
    }
    return std::none_of(equal.begin(), equal.end(),
                        [&](const EqualMemory& e) { return places.contains(e.source); });
}

bool ReadContents(Kernel::KProcess& process, const MemoryMap& map, const StateFileReader& file,
                  std::span<const EqualMemory> equal, MemoryStats& stats) {
    const auto& pieces = file.Pieces();
    std::atomic<u64> written{0};
    bool ok = ParallelFor(pieces.size(), [&](size_t i) {
        const auto& piece = pieces[i];
        thread_local std::vector<u8> scratch;
        thread_local std::vector<u8> buffer;
        buffer.resize(piece.raw_size);
        if (!file.ReadPiece(piece, scratch, buffer)) {
            return false;
        }
        return ForEachHostRun(
            process, piece.address, piece.raw_size, [&](u8* p, u64 offset, u64 size) {
                ForEachTouchedPart(p, size, [&](u8* part, u64 at, u64 bytes, bool touched) {
                    for (u64 done = 0; done < bytes;) {
                        const u64 step = std::min<u64>(bytes - done, 16 * PageSize);
                        const u8* const from = buffer.data() + offset + at + done;
                        if (touched || !IsZero(from, step)) {
                            std::memcpy(part + done, from, step);
                            written += step;
                        }
                        done += step;
                    }
                });
            });
    });
    constexpr size_t together = 64;
    ok = ok && ParallelFor((equal.size() + together - 1) / together, [&](size_t i) {
        thread_local std::vector<u8> buffer;
        buffer.resize(EqualMemoryBytes);
        auto& memory = process.GetMemory();
        for (const auto& e : equal.subspan(i * together).first(
                 std::min(together, equal.size() - i * together))) {
            if (!memory.ReadBlockUnsafe(e.source, buffer.data(), buffer.size()) ||
                !memory.WriteBlockUnsafe(e.address, buffer.data(), buffer.size())) {
                return false;
            }
        }
        return true;
    });
    written += equal.size() * EqualMemoryBytes;
    stats.equal_bytes = equal.size() * EqualMemoryBytes;
    stats.pieces = pieces.size();
    stats.read_bytes = written;
    for (const auto& p : pieces) {
        stats.mapped_bytes += p.raw_size;
        stats.stored_bytes += p.stored_size;
    }
    return ok;
}

u64 ChecksumContents(Kernel::KProcess& process, const MemoryMap& map) {
    MemoryMap own{map.layout, {}};
    for (const auto& b : map.blocks) {
        if ((b.state & static_cast<u32>(Kernel::KMemoryState::Mask)) !=
            static_cast<u32>(Kernel::Svc::MemoryState::Shared)) {
            own.blocks.push_back(b);
        }
    }
    const auto pieces = PiecesOf(own);
    std::vector<u64> sums(pieces.size());
    (void)ParallelFor(pieces.size(), [&](size_t i) {
        thread_local std::vector<u8> buffer;
        buffer.assign(pieces[i].size, 0);
        ForEachHostRun(process, pieces[i].address, pieces[i].size,
                       [&](u8* p, u64 offset, u64 size) {
                           ForEachTouchedPart(p, size, [&](u8* part, u64 at, u64 bytes, bool touched) {
                               if (touched) {
                                   std::memcpy(buffer.data() + offset + at, part, bytes);
                               }
                           });
                       });
        sums[i] = Common::CityHash64(reinterpret_cast<const char*>(buffer.data()), buffer.size());
        return true;
    });
    return Common::CityHash64(reinterpret_cast<const char*>(sums.data()), sums.size() * sizeof(u64));
}

void WriteMemoryMap(StateWriter& w, const MemoryMap& map) {
    w.Put(map.layout);
    w.PutVector(map.blocks);
}

bool ReadMemoryMap(StateReader& r, MemoryMap& map, std::string& error) {
    map.layout = r.Get<ProcessLayout>();
    map.blocks = r.GetVector<SavedBlock>(MaxBlocks);
    if (!r.Ok()) {
        error = "memory section is damaged";
        return false;
    }
    u64 last_end = 0;
    for (const auto& b : map.blocks) {
        if (b.size == 0 || b.size % PageSize != 0 || b.address % PageSize != 0 ||
            b.address < last_end || b.address + b.size < b.address) {
            error = "memory section is damaged";
            return false;
        }
        last_end = b.address + b.size;
    }
    return true;
}

std::string CompareBlocks(const std::vector<SavedBlock>& expected,
                          const std::vector<SavedBlock>& actual) {
    const auto text = [](const SavedBlock& b) {
        return std::format("{:#x}+{:#x} state {:#x} perm {:#x} attr {:#x}", b.address, b.size,
                           b.state, b.permission, b.attribute);
    };
    constexpr int MaxListed = 16;
    std::string out;
    int count = 0;
    const auto add = [&](const char* what, const SavedBlock& b) {
        if (count++ < MaxListed) {
            out += std::format("{}{} {}", out.empty() ? "" : "; ", what, text(b));
        }
    };
    size_t i = 0;
    size_t j = 0;
    while (i < expected.size() || j < actual.size()) {
        if (i < expected.size() && j < actual.size() && expected[i].SameLayout(actual[j])) {
            ++i;
            ++j;
        } else if (j == actual.size() ||
                   (i < expected.size() && expected[i].address <= actual[j].address)) {
            add("missing", expected[i++]);
        } else {
            add("extra", actual[j++]);
        }
    }
    if (count > MaxListed) {
        out += std::format("; {} more", count - MaxListed);
    }
    return out;
}

}
