// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <bitset>
#include <list>
#include <mutex>
#include <new>
#include <vector>

namespace {
struct Recompiler {
    std::unique_ptr<Dynarmic::A32::Jit> jit;
    std::unique_ptr<ArmDynarmicCallback> cb;
    std::shared_ptr<ArmDynarmicCP15> cp15;
    std::size_t slot;
    Address entry;
    bool optimized;
};

thread_local Address starting_entry = 0;

class RecompilerShelf {
public:
    std::uint64_t generation() {
        const std::lock_guard lock(mutex);
        return current;
    }

    std::size_t take_slot() {
        const std::lock_guard lock(mutex);
        for (std::size_t i = 0; i < kSlots; i++) {
            if (!slots[i]) {
                slots[i] = true;
                return i;
            }
        }
        throw std::bad_alloc{};
    }

    void free_slot(std::size_t slot) {
        const std::lock_guard lock(mutex);
        slots[slot] = false;
    }

    void add(Dynarmic::A32::Jit *jit) {
        const std::lock_guard lock(mutex);
        known.push_back(jit);
    }

    void remove(Dynarmic::A32::Jit *jit) {
        const std::lock_guard lock(mutex);
        std::erase(known, jit);
    }

    bool take(Address entry, bool optimized, Recompiler &out) {
        const std::lock_guard lock(mutex);
        const auto it = std::ranges::find_if(shelf, [&](const Recompiler &r) { return r.entry == entry && r.optimized == optimized; });
        if (it == shelf.end())
            return false;
        out = std::move(*it);
        shelf.erase(it);
        return true;
    }

    bool put(Recompiler &recompiler, std::uint64_t made_in) {
        const std::lock_guard lock(mutex);
        if (made_in != current || shelf.size() >= kShelved)
            return false;
        shelf.push_front(std::move(recompiler));
        return true;
    }

    bool drop_oldest() {
        std::list<Recompiler> dropped;
        {
            const std::lock_guard lock(mutex);
            if (shelf.empty())
                return false;
            dropped.splice(dropped.begin(), shelf, std::prev(shelf.end()));
        }
        destroy(dropped.front());
        return true;
    }

    void clear() {
        {
            const std::lock_guard lock(mutex);
            current++;
        }
        while (drop_oldest()) {
        }
    }

    void invalidate(Address start, size_t length) {
        const std::lock_guard lock(mutex);
        for (auto *jit : known)
            jit->InvalidateCacheRange(start, length);
    }

    void destroy(Recompiler &recompiler) {
        remove(recompiler.jit.get());
        recompiler.jit.reset();
        free_slot(recompiler.slot);
    }

    static constexpr std::size_t kSlots = 256;

private:
    static constexpr std::size_t kShelved = 64;
    std::mutex mutex;
    std::bitset<kSlots> slots;
    std::vector<Dynarmic::A32::Jit *> known;
    std::list<Recompiler> shelf;
    std::uint64_t current = 1;
};

RecompilerShelf &shelf() {
    static RecompilerShelf instance;
    return instance;
}
}

void nw_recompiler_entry(Address entry) { starting_entry = entry; }
void nw_recompiler_clear() { shelf().clear(); }
bool nw_recompiler_drop_oldest() { return shelf().drop_oldest(); }
void nw_recompiler_invalidate(Address start, size_t length) {
    if (length)
        shelf().invalidate(start, length);
}

DynarmicCPU::DynarmicCPU(MemState &mem, SceUID thread_id, std::size_t processor_id, bool cpu_opt)
    : CPUState(mem, thread_id, processor_id)
    , cpu_opt(cpu_opt)
    , entry(std::exchange(starting_entry, 0))
    , generation(shelf().generation()) {
    Recompiler kept;
    if (entry && shelf().take(entry, cpu_opt, kept)) {
        jit = std::move(kept.jit);
        cb = std::move(kept.cb);
        cp15 = std::move(kept.cp15);
        slot = kept.slot;
        cb->use(*this);
        cp15->tpidruro = cp15->tpidrurw = cp15->sctlr = cp15->dacr = 0;
        jit->Reset();
        jit->ClearHalt(HALT_STOP | HALT_RETURN | HALT_BREAKPOINT | HALT_FAULT | HALT_IMPORT | Dynarmic::HaltReason::Step);
        shared_monitor.ClearProcessor(slot);
        return;
    }
    cb = std::make_unique<ArmDynarmicCallback>(*this);
    cp15 = std::make_shared<ArmDynarmicCP15>();
    slot = shelf().take_slot();
    try {
        replace_jit();
    } catch (...) {
        shelf().free_slot(slot);
        throw;
    }
}

DynarmicCPU::~DynarmicCPU() {
    Recompiler recompiler{ std::move(jit), std::move(cb), std::move(cp15), slot, entry, cpu_opt };
    if (!entry || log_code || log_mem || !shelf().put(recompiler, generation))
        shelf().destroy(recompiler);
}

void DynarmicCPU::replace_jit() {
    auto made = make_jit();
    if (jit)
        shelf().remove(jit.get());
    jit = std::move(made);
    shelf().add(jit.get());
}
