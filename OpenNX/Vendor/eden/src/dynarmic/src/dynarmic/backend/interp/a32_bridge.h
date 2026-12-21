// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <array>
#include <cstring>

#include "common/assert.h"
#include "dynarmic/backend/interp/interp.h"
#include "dynarmic/interface/A32/config.h"
#include "dynarmic/interface/A64/config.h"

namespace Dynarmic::Backend::Interp {

class A32Bridge final : public A64::UserCallbacks {
public:
    explicit A32Bridge(A32::UserCallbacks* cb)
            : cb{cb} {}

    void Attach(State* s) { state = s; }

    void Publish() {
        for (std::size_t i = 0; i < 15; i++) {
            regs[i] = static_cast<u32>(state->reg[i]);
        }
        regs[15] = static_cast<u32>(state->pc);
    }

    void Reload() {
        for (std::size_t i = 0; i < 15; i++) {
            state->reg[i] = regs[i];
        }
        state->pc = (state->pc & ~u64{0xFFFF'FFFF}) | regs[15];
    }

    void RaiseException(u32 pc, A32::Exception exception) {
        Publish();
        cb->ExceptionRaised(pc, exception);
        Reload();
    }

    std::optional<std::uint32_t> MemoryReadCode(A64::VAddr vaddr) override {
        return cb->MemoryReadCode(static_cast<u32>(vaddr));
    }
    std::uint64_t MemoryRead(A64::VAddr vaddr, std::size_t size) override {
        return cb->MemoryRead(static_cast<u32>(vaddr), size);
    }
    A64::Vector MemoryRead128(A64::VAddr vaddr) override {
        return {cb->MemoryRead(static_cast<u32>(vaddr), 8), cb->MemoryRead(static_cast<u32>(vaddr + 8), 8)};
    }
    void MemoryWrite(A64::VAddr vaddr, std::uint64_t value, std::size_t size) override {
        cb->MemoryWrite(static_cast<u32>(vaddr), value, size);
    }
    void MemoryWrite128(A64::VAddr vaddr, A64::Vector value) override {
        cb->MemoryWrite(static_cast<u32>(vaddr), value[0], 8);
        cb->MemoryWrite(static_cast<u32>(vaddr + 8), value[1], 8);
    }
    bool MemoryWriteExclusive8(A64::VAddr vaddr, std::uint8_t value, std::uint8_t expected) override {
        return cb->MemoryWriteExclusive8(static_cast<u32>(vaddr), value, expected);
    }
    bool MemoryWriteExclusive16(A64::VAddr vaddr, std::uint16_t value, std::uint16_t expected) override {
        return cb->MemoryWriteExclusive16(static_cast<u32>(vaddr), value, expected);
    }
    bool MemoryWriteExclusive32(A64::VAddr vaddr, std::uint32_t value, std::uint32_t expected) override {
        return cb->MemoryWriteExclusive32(static_cast<u32>(vaddr), value, expected);
    }
    bool MemoryWriteExclusive64(A64::VAddr vaddr, std::uint64_t value, std::uint64_t expected) override {
        return cb->MemoryWriteExclusive64(static_cast<u32>(vaddr), value, expected);
    }
    bool IsReadOnlyMemory(A64::VAddr vaddr) override {
        return cb->IsReadOnlyMemory(static_cast<u32>(vaddr));
    }
    void CallSVC(std::uint32_t swi) override {
        Publish();
        cb->CallSVC(swi);
        Reload();
    }
    void ExceptionRaised(A64::VAddr, A64::Exception) override {
        UNREACHABLE();
    }
    void InstructionSynchronizationBarrierRaised() override {
        cb->InstructionSynchronizationBarrierRaised();
    }
    void AddTicks(std::uint64_t ticks) override {
        cb->AddTicks(ticks);
    }
    std::uint64_t GetTicksRemaining() override {
        return cb->GetTicksRemaining();
    }
    std::uint64_t GetCNTPCT() override {
        return 0;
    }
    void CounterPollSlept(std::uint64_t ns, std::uint64_t awake_before_ns) override {
        cb->CounterPollSlept(ns, awake_before_ns);
    }

    std::array<std::uint32_t, 16> regs{};

private:
    A32::UserCallbacks* const cb;
    State* state = nullptr;
};

}
