// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <memory>

#include "common/assert.h"
#include "dynarmic/backend/a32_runner.h"
#include "dynarmic/interface/A32/a32.h"

namespace Dynarmic::A32 {

namespace {

std::unique_ptr<Backend::A32Runner> MakeRunner(const UserConfig& conf) {
#ifdef DYNARMIC_A32_CODE_EMITTER
    if (!conf.use_interpreter && !Backend::InterpreterOverride()) {
        return Backend::MakeA32JitRunner(conf);
    }
#endif
    return Backend::MakeA32InterpreterRunner(conf);
}

}

struct Jit::Impl final {
    explicit Impl(const UserConfig& conf)
            : runner{MakeRunner(conf)} {}

    std::unique_ptr<Backend::A32Runner> runner;
};

Jit::Jit(UserConfig conf)
        : impl{std::make_unique<Jit::Impl>(conf)} {}

Jit::~Jit() = default;

const std::uint64_t* Jit::ExecutedInstructions() const {
    return impl->runner->ExecutedInstructions();
}

HaltReason Jit::Run() {
    ASSERT(!is_executing);
    is_executing = true;
    const HaltReason hr = impl->runner->Run();
    is_executing = false;
    return hr;
}

HaltReason Jit::Step() {
    ASSERT(!is_executing);
    is_executing = true;
    const HaltReason hr = impl->runner->Step();
    is_executing = false;
    return hr;
}

void Jit::ClearCache() {
    impl->runner->ClearCache();
}

void Jit::InvalidateCacheRange(std::uint32_t start_address, std::size_t length) {
    impl->runner->InvalidateCacheRange(start_address, length);
}

void Jit::Reset() {
    impl->runner->Reset();
}

void Jit::HaltExecution(HaltReason hr) {
    impl->runner->HaltExecution(hr);
}

void Jit::ClearHalt(HaltReason hr) {
    impl->runner->ClearHalt(hr);
}

std::array<std::uint32_t, 16>& Jit::Regs() {
    return impl->runner->Regs();
}

const std::array<std::uint32_t, 16>& Jit::Regs() const {
    return impl->runner->Regs();
}

std::array<std::uint32_t, 64>& Jit::ExtRegs() {
    return impl->runner->ExtRegs();
}

const std::array<std::uint32_t, 64>& Jit::ExtRegs() const {
    return impl->runner->ExtRegs();
}

std::uint32_t Jit::Cpsr() const {
    return impl->runner->Cpsr();
}

void Jit::SetCpsr(std::uint32_t value) {
    impl->runner->SetCpsr(value);
}

std::uint32_t Jit::Fpscr() const {
    return impl->runner->Fpscr();
}

void Jit::SetFpscr(std::uint32_t value) {
    impl->runner->SetFpscr(value);
}

void Jit::ClearExclusiveState() {
    impl->runner->ClearExclusiveState();
}

std::string Jit::Disassemble() const {
    return impl->runner->Disassemble();
}

}
