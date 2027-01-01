// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <atomic>
#include <cstring>
#include <memory>

#include "dynarmic/backend/a64_runner.h"
#include "dynarmic/interface/A64/a64.h"

namespace Dynarmic::Backend {

namespace {
std::atomic<bool> interpreter_override{false};
}

void SetInterpreterOverride(bool enabled) {
    interpreter_override.store(enabled, std::memory_order_relaxed);
}

bool InterpreterOverride() {
    return interpreter_override.load(std::memory_order_relaxed);
}

}

namespace Dynarmic::A64 {

struct Jit::Impl final {
#ifdef DYNARMIC_A64_CODE_EMITTER
    explicit Impl(const UserConfig& conf)
            : runner{conf.use_interpreter || Backend::interpreter_override.load(std::memory_order_relaxed)
                         ? Backend::MakeA64InterpreterRunner(conf)
                         : Backend::MakeA64JitRunner(conf)} {}
#else
    explicit Impl(const UserConfig& conf)
            : runner{Backend::MakeA64InterpreterRunner(conf)} {}
#endif

    std::unique_ptr<Backend::A64Runner> runner;
};

Jit::Jit(UserConfig conf)
        : impl{std::make_unique<Jit::Impl>(conf)} {}

Jit::~Jit() = default;

HaltReason Jit::Run() {
    return impl->runner->Run();
}

HaltReason Jit::Step() {
    return impl->runner->Step();
}

void Jit::ClearCache() {
    impl->runner->ClearCache();
}

void Jit::InvalidateCacheRange(std::uint64_t start_address, std::size_t length) {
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

std::uint64_t Jit::GetSP() const {
    return impl->runner->SP();
}

void Jit::SetSP(std::uint64_t value) {
    impl->runner->SetSP(value);
}

std::uint64_t Jit::GetPC() const {
    return impl->runner->PC();
}

void Jit::SetPC(std::uint64_t value) {
    impl->runner->SetPC(value);
}

std::uint64_t Jit::GetRegister(std::size_t index) const {
    return impl->runner->Regs()[index];
}

void Jit::SetRegister(size_t index, std::uint64_t value) {
    impl->runner->Regs()[index] = value;
}

std::array<std::uint64_t, 31> Jit::GetRegisters() const {
    return impl->runner->Regs();
}

void Jit::SetRegisters(const std::array<std::uint64_t, 31>& value) {
    impl->runner->Regs() = value;
}

Vector Jit::GetVector(std::size_t index) const {
    const auto& vec = impl->runner->VecRegs();
    return {vec[index * 2], vec[index * 2 + 1]};
}

void Jit::SetVector(std::size_t index, Vector value) {
    auto& vec = impl->runner->VecRegs();
    vec[index * 2] = value[0];
    vec[index * 2 + 1] = value[1];
}

std::array<Vector, 32> Jit::GetVectors() const {
    std::array<Vector, 32> ret;
    std::memcpy(ret.data(), impl->runner->VecRegs().data(), sizeof(ret));
    return ret;
}

void Jit::SetVectors(const std::array<Vector, 32>& value) {
    std::memcpy(impl->runner->VecRegs().data(), value.data(), sizeof(value));
}

std::uint32_t Jit::GetFpcr() const {
    return impl->runner->Fpcr();
}

void Jit::SetFpcr(std::uint32_t value) {
    impl->runner->SetFpcr(value);
}

std::uint32_t Jit::GetFpsr() const {
    return impl->runner->Fpsr();
}

void Jit::SetFpsr(std::uint32_t value) {
    impl->runner->SetFpsr(value);
}

std::uint32_t Jit::GetPstate() const {
    return impl->runner->Pstate();
}

void Jit::SetPstate(std::uint32_t value) {
    impl->runner->SetPstate(value);
}

void Jit::ClearExclusiveState() {
    impl->runner->ClearExclusiveState();
}

bool Jit::IsExecuting() const {
    return impl->runner->IsExecuting();
}

std::string Jit::Disassemble() const {
    return impl->runner->Disassemble();
}

const std::uint64_t* Jit::ExecutedInstructions() const {
    return impl->runner->ExecutedInstructions();
}

}
