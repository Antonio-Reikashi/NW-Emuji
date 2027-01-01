#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
# SPDX-License-Identifier: GPL-3.0-or-later
from pathlib import Path
import re


def sub(path, pairs):
    text = path.read_text()
    for old, new, count in pairs:
        if text.count(old) != count:
            raise RuntimeError(f'Source no longer matches: {path}: {old[:60]!r}')
        text = text.replace(old, new)
    path.write_text(text)


def use_pool(dynarmic, oaknut_header):
    oak, src = Path(oaknut_header), Path(dynarmic) / 'src/dynarmic'
    sub(oak,[
    ("namespace oaknut {\n\nclass CodeBlock {","#if NW_SIDELOAD_JIT\n#    include \"NWJITPool.h\"\n#endif\n\nnamespace oaknut {\n\nclass CodeBlock {",1),
    ("        : m_size(size)\n    {\n#if defined(_WIN32)","        : m_size(size)\n    {\n#if NW_SIDELOAD_JIT\n        if (!NWJITPoolLease(size, &m_lease))\n            throw std::bad_alloc{};\n        m_memory = reinterpret_cast<std::uint32_t*>(m_lease.rx);\n#elif defined(_WIN32)",1),
    ("            return;\n\n#if defined(_WIN32)\n        VirtualFree","            return;\n\n#if NW_SIDELOAD_JIT\n        NWJITPoolRelease(&m_lease);\n#elif defined(_WIN32)\n        VirtualFree",1),
    ("    void protect()\n    {\n#if defined(__APPLE__)","    std::uint32_t* wptr() const\n    {\n#if NW_SIDELOAD_JIT\n        return reinterpret_cast<std::uint32_t*>(m_lease.rw);\n#else\n        return m_memory;\n#endif\n    }\n\n    void protect()\n    {\n#if NW_SIDELOAD_JIT\n#elif defined(__APPLE__)",1),
    ("    void unprotect()\n    {\n#if defined(__APPLE__)","    void unprotect()\n    {\n#if NW_SIDELOAD_JIT\n#elif defined(__APPLE__)",1),
    ("    std::uint32_t* m_memory;\n","#if NW_SIDELOAD_JIT\n    NWJITLease m_lease{};\n#endif\n    std::uint32_t* m_memory;\n",1)])
    b=src/'backend/arm64/address_space.cpp'
    sub(b,[("code(mem.ptr(), mem.ptr())","code(mem.wptr(), mem.ptr())",1),("CodeGenerator c{mem.ptr(), mem.ptr()};","CodeGenerator c{mem.wptr(), mem.ptr()};",2)])
    k=src/'common/spin_lock_arm64.cpp'
    if k.exists() and 'SpinLockImpl' in k.read_text():
        sub(k,[("namespace {\n\nstruct SpinLockImpl {","#if NW_SIDELOAD_JIT\n\nvoid SpinLock::Lock() {\n    while (__atomic_exchange_n(&storage, 1, __ATOMIC_ACQUIRE)) {\n        while (__atomic_load_n(&storage, __ATOMIC_RELAXED))\n            __builtin_arm_yield();\n    }\n}\n\nvoid SpinLock::Unlock() {\n    __atomic_store_n(&storage, 0, __ATOMIC_RELEASE);\n}\n\n#else\n\nnamespace {\n\nstruct SpinLockImpl {",1),
        ("    impl.unlock(&storage);\n}\n","    impl.unlock(&storage);\n}\n\n#endif\n",1)])


def growing_cache(dynarmic):
    src = Path(dynarmic) / 'src/dynarmic'
    sub(src/'interface/A32/config.h',[("    size_t code_cache_size = 128 * 1024 * 1024;  // bytes\n","    size_t code_cache_size = 128 * 1024 * 1024;  // bytes\n    size_t code_cache_limit = 0;\n",1)])
    sub(src/'backend/arm64/address_space.h',[("    void ClearCache();\n","    void ClearCache();\n\n    bool TakeOverflow() {\n        return std::exchange(overflowed, false);\n    }\n\n    bool Overflowed() const {\n        return overflowed;\n    }\n\n    void MoveTo(size_t larger_size);\n\n    void StopWhenFull(volatile u32* reason) {\n        stop_reason = reason;\n    }\n",1),
    ("    const size_t code_cache_size;\n","    size_t code_cache_size;\n    bool overflowed = false;\n    volatile u32* stop_reason = nullptr;\n",1),("#include <map>\n","#include <map>\n#include <utility>\n",1)])
    sub(src/'backend/arm64/address_space.cpp',[("    if (GetRemainingSize() < 1024 * 1024) {\n        ClearCache();\n","    const size_t margin = std::min<size_t>(1024 * 1024, code_cache_size / 4);\n    if (stop_reason && GetRemainingSize() >= margin / 4) {\n        if (GetRemainingSize() < margin && !overflowed) {\n            overflowed = true;\n            Atomic::Or(stop_reason, static_cast<u32>(HaltReason::CacheInvalidation));\n        }\n    } else if (GetRemainingSize() < margin) {\n        ClearCache();\n",1),("#include <cstdio>\n","#include <algorithm>\n#include <cstdio>\n",1),
    ("#include \"dynarmic/common/cast_util.h\"\n","#include \"dynarmic/common/atomic.h\"\n#include \"dynarmic/common/cast_util.h\"\n",1),("#include \"dynarmic/interface/exclusive_monitor.h\"\n","#include \"dynarmic/interface/exclusive_monitor.h\"\n#include \"dynarmic/interface/halt_reason.h\"\n",1)])
    p=src/'backend/arm64/a32_interface.cpp'
    s=p.read_text()
    s=s.replace("current_address_space.","current_address_space->").replace("core.Run(current_address_space,","core.Run(*current_address_space,").replace("core.Step(current_address_space,","core.Step(*current_address_space,")
    p.write_text(s)
    sub(p,[("            , current_address_space(conf)\n","            , current_address_space(std::make_unique<A32AddressSpace>(conf))\n",1),
    ("    A32AddressSpace current_address_space;\n","    std::unique_ptr<A32AddressSpace> current_address_space;\n",1),
    ("        PerformRequestedCacheInvalidation(static_cast<HaltReason>(Atomic::Load(&halt_reason)));\n","        PerformRequestedCacheInvalidation(static_cast<HaltReason>(Atomic::Load(&halt_reason)));\n        Grow();\n",2),
    ("            , core(conf) {}\n","            , core(conf) {\n        current_address_space->StopWhenFull(&halt_reason);\n    }\n",1),
    ("    HaltReason Run() {\n","    HaltReason Run() {\n        HaltReason hr;\n        do {\n            hr = RunUntilHalt();\n        } while (hr == HaltReason::CacheInvalidation && current_address_space->Overflowed());\n        return hr;\n    }\n\n    HaltReason RunUntilHalt() {\n",1),
    ("    HaltReason Step() {\n","    HaltReason Step() {\n        HaltReason hr;\n        do {\n            hr = StepUntilHalt();\n        } while (hr == HaltReason::CacheInvalidation && current_address_space->Overflowed());\n        return hr;\n    }\n\n    HaltReason StepUntilHalt() {\n",1),
    ("private:\n    void PerformRequestedCacheInvalidation","""private:
    void Grow() {
        if (!current_address_space->TakeOverflow()) {
            return;
        }
        if (conf.code_cache_size < conf.code_cache_limit) {
            const size_t larger_size = std::min(conf.code_cache_size * 2, conf.code_cache_limit);
            try {
                current_address_space->MoveTo(larger_size);
                conf.code_cache_size = larger_size;
                return;
            } catch (const std::bad_alloc&) {
                conf.code_cache_limit = conf.code_cache_size;
            }
        }
        current_address_space->ClearCache();
    }

    void PerformRequestedCacheInvalidation""",1),
    ("#include <memory>\n","#include <algorithm>\n#include <memory>\n#include <new>\n",1)])


def movable_code(dynarmic, oaknut_header):
    sub(Path(oaknut_header), [("    void invalidate_all()\n", """    void swap(CodeBlock& other) noexcept
    {
#if NW_SIDELOAD_JIT
        std::swap(m_lease, other.m_lease);
#endif
        std::swap(m_memory, other.m_memory);
        std::swap(m_size, other.m_size);
    }

    void invalidate_all()
""", 1), ("#include <new>\n", "#include <new>\n#include <utility>\n", 1)])
    path = Path(dynarmic) / 'src/dynarmic/backend/arm64/address_space.cpp'
    sub(path, [("FakeCall AddressSpace::FastmemCallback(u64 host_pc) {\n", """void AddressSpace::MoveTo(size_t larger_size) {
    const size_t used = static_cast<size_t>(code.offset());
    ASSERT(larger_size >= used);
    oaknut::CodeBlock larger{larger_size};
    const u64 delta = mcl::bit_cast<u64>(larger.ptr()) - mcl::bit_cast<u64>(mem.ptr());
    ASSERT(delta % 4096 == 0);

    larger.unprotect();
    std::memcpy(larger.wptr(), mem.wptr(), used);

    const auto move = [delta](auto pointer) {
        return pointer ? mcl::bit_cast<decltype(pointer)>(mcl::bit_cast<u64>(pointer) + delta) : pointer;
    };
    move_pointers(prelude_info, move);
    const u64 dispatcher = mcl::bit_cast<u64>(prelude_info.return_to_dispatcher);
    std::memcpy(reinterpret_cast<u8*>(larger.wptr()) + prelude_info.end_of_prelude - sizeof(u64), &dispatcher, sizeof(u64));

    for (auto iter = block_entries.begin(); iter != block_entries.end(); ++iter) {
        iter.value() = move(iter->second);
    }
    std::map<CodePtr, IR::LocationDescriptor> moved_reverse;
    for (const auto& [entry, location] : reverse_block_entries) {
        moved_reverse.emplace_hint(moved_reverse.end(), move(entry), location);
    }
    reverse_block_entries = std::move(moved_reverse);
    tsl::robin_map<CodePtr, EmittedBlockInfo> moved_infos;
    moved_infos.reserve(block_infos.size());
    for (auto iter = block_infos.begin(); iter != block_infos.end(); ++iter) {
        EmittedBlockInfo info = std::move(iter.value());
        info.entry_point = move(info.entry_point);
        for (auto patch = info.fastmem_patch_info.begin(); patch != info.fastmem_patch_info.end(); ++patch) {
            patch.value().fc.call_pc += delta;
        }
        moved_infos.insert({move(iter->first), std::move(info)});
    }
    block_infos = std::move(moved_infos);
    for (auto iter = block_references.begin(); iter != block_references.end(); ++iter) {
        tsl::robin_set<CodePtr> moved_references;
        for (const CodePtr entry : iter->second) {
            moved_references.insert(move(entry));
        }
        iter.value() = std::move(moved_references);
    }

    mem.swap(larger);
    std::destroy_at(&code);
    std::construct_at(&code, mem.wptr(), mem.ptr());
    code.set_offset(static_cast<std::ptrdiff_t>(used));
    code_cache_size = larger_size;
    exception_handler.Register(mem, code_cache_size);
    exception_handler.SetFastmemCallback([this](u64 host_pc) {
        return FastmemCallback(host_pc);
    });
    mem.invalidate(mem.ptr(), used);
    ProtectCodeMemory();
}

FakeCall AddressSpace::FastmemCallback(u64 host_pc) {
""", 1),
        ("namespace Dynarmic::Backend::Arm64 {\n\nAddressSpace::AddressSpace(", "namespace Dynarmic::Backend::Arm64 {\n\n@MOVE@AddressSpace::AddressSpace(", 1),
        ("#include <cstdio>\n", "#include <cstdio>\n#include <cstring>\n#include <memory>\n", 1)])
    header = path.with_suffix('.h').read_text()
    prelude = header[header.index('    struct PreludeInfo {'):header.index('    } prelude_info;')]
    names = re.findall(r'^        (?:RunCodeFuncType|void\*) (\w+);$', prelude, re.M)
    if len(names) != prelude.count(';') - 2:
        raise RuntimeError('A field of the prelude is not known')
    fields = ''.join(f'    prelude.{n} = move(prelude.{n});\n' for n in names)
    path.write_text(path.read_text().replace('@MOVE@', 'template<typename Prelude, typename Move>\nstatic void move_pointers(Prelude& prelude, Move move) {\n' + fields + '}\n\n'))


def quick_translation(dynarmic):
    src = Path(dynarmic) / 'src/dynarmic'
    sub(src / 'backend/arm64/address_space.cpp', [
        ("                LinkBlockLinks(block_info.entry_point, target_ptr, relocation_iter->second);\n            }\n\n"
         "            mem.invalidate(reinterpret_cast<u32*>(block_info.entry_point), block_info.size);\n",
         "                LinkBlockLinks(block_info.entry_point, target_ptr, relocation_iter->second);\n"
         "                for (const auto& [offset, type] : relocation_iter->second) {\n"
         "                    mem.invalidate(reinterpret_cast<u32*>(block_info.entry_point + offset), type == BlockRelocationType::Branch ? 4 : 8);\n"
         "                }\n            }\n", 1)])
    sub(src / 'backend/arm64/emit_arm64.cpp', [("        reg_alloc.AssertAllUnlocked();\n", '', 1)])
    sub(src / 'ir/location_descriptor.h', [("        return std::hash<u64>()(x.Value());\n", "        const u64 mixed = x.Value() * 0x9E3779B97F4A7C15;\n        return static_cast<size_t>(mixed ^ (mixed >> 32));\n", 1)])
    path = src / 'backend/arm64/a32_address_space.cpp'
    sub(path, [("    Optimization::IdentityRemovalPass(ir_block);\n    Optimization::VerificationPass(ir_block);\n", "    Optimization::IdentityRemovalPass(ir_block);\n", 1),
        ("    mem.invalidate_all();\n", "    mem.invalidate(mem.ptr(), static_cast<size_t>(prelude_info.end_of_prelude));\n", 1)])


def private_reservations(dynarmic):
    src = Path(dynarmic) / 'src/dynarmic'
    sub(src / 'interface/exclusive_monitor.h', [
        ("""        Lock();
        exclusive_addresses[processor_id] = masked_address;
        const T value = op();
        std::memcpy(exclusive_values[processor_id].data(), &value, sizeof(T));
        Unlock();
        return value;
""", """        Reservation& own = reservations[processor_id];
        const T value = op();
        std::memcpy(own.value.data(), &value, sizeof(T));
        own.address.store(masked_address, std::memory_order_relaxed);
        return value;
""", 1),
        ("""        std::memcpy(&saved_value, exclusive_values[processor_id].data(), sizeof(T));
        const bool result = op(saved_value);

        Unlock();
        return result;
""", """        std::memcpy(&saved_value, reservations[processor_id].value.data(), sizeof(T));
        return op(saved_value);
""", 1),
        ("""    void Lock();
    void Unlock();

    friend volatile int* GetExclusiveMonitorLockPointer(ExclusiveMonitor*);
    friend size_t GetExclusiveMonitorProcessorCount(ExclusiveMonitor*);
    friend VAddr* GetExclusiveMonitorAddressPointer(ExclusiveMonitor*, size_t index);
    friend Vector* GetExclusiveMonitorValuePointer(ExclusiveMonitor*, size_t index);

""", '', 1),
        ("""    SpinLock lock;
    std::vector<VAddr> exclusive_addresses;
    std::vector<Vector> exclusive_values;
""", """    struct alignas(128) Reservation {
        std::atomic<VAddr> address{INVALID_EXCLUSIVE_ADDRESS};
        Vector value{};
    };
    std::vector<Reservation> reservations;
""", 1),
        ('#include <dynarmic/common/spin_lock.h>\n\n', '', 1)])
    path = src / 'backend/arm64/exclusive_monitor.cpp'
    text = path.read_text()
    start = text.index('ExclusiveMonitor::ExclusiveMonitor(')
    path.write_text(text[:start] + """ExclusiveMonitor::ExclusiveMonitor(size_t processor_count)
        : reservations(processor_count) {}

size_t ExclusiveMonitor::GetProcessorCount() const {
    return reservations.size();
}

bool ExclusiveMonitor::CheckAndClear(size_t processor_id, VAddr address) {
    Reservation& own = reservations[processor_id];
    if (own.address.load(std::memory_order_relaxed) != (address & RESERVATION_GRANULE_MASK)) {
        return false;
    }
    own.address.store(INVALID_EXCLUSIVE_ADDRESS, std::memory_order_relaxed);
    return true;
}

void ExclusiveMonitor::Clear() {
    for (Reservation& reservation : reservations) {
        reservation.address.store(INVALID_EXCLUSIVE_ADDRESS, std::memory_order_relaxed);
    }
}

void ExclusiveMonitor::ClearProcessor(size_t processor_id) {
    reservations[processor_id].address.store(INVALID_EXCLUSIVE_ADDRESS, std::memory_order_relaxed);
}

}  // namespace Dynarmic
""")
