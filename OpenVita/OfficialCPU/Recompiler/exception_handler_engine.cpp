// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "dynarmic/backend/exception_handler.h"

#include <algorithm>
#include <mutex>
#include <utility>
#include <vector>

#include <mcl/bit_cast.hpp>
#include <oaknut/code_block.hpp>

namespace Dynarmic::Backend {
namespace {
struct Code {
    u64 begin = 0;
    u64 end = 0;
    std::function<FakeCall(u64)> callback;
};
std::mutex g_mutex;
std::vector<Code> g_code;
}

struct ExceptionHandler::Impl final {
    u64 begin;
    u64 end;
    ~Impl() {
        std::lock_guard lock(g_mutex);
        std::erase_if(g_code, [this](const Code& code) { return code.begin == begin; });
    }
};

ExceptionHandler::ExceptionHandler() = default;
ExceptionHandler::~ExceptionHandler() = default;

void ExceptionHandler::Register(oaknut::CodeBlock& mem, std::size_t size) {
    const u64 begin = mcl::bit_cast<u64>(mem.ptr());
    impl = std::make_unique<Impl>(begin, begin + size);
}

bool ExceptionHandler::SupportsFastmem() const noexcept {
    return static_cast<bool>(impl);
}

void ExceptionHandler::SetFastmemCallback(std::function<FakeCall(u64)> callback) {
    std::lock_guard lock(g_mutex);
    std::erase_if(g_code, [this](const Code& code) { return code.begin == impl->begin; });
    g_code.push_back({impl->begin, impl->end, std::move(callback)});
}

}

bool nw_recompiler_fault(unsigned long long* pc) noexcept {
    using namespace Dynarmic::Backend;
    std::lock_guard lock(g_mutex);
    const auto code = std::find_if(g_code.begin(), g_code.end(), [&](const Code& c) { return *pc >= c.begin && *pc < c.end; });
    if (code == g_code.end() || !code->callback) return false;
    *pc = code->callback(*pc).call_pc;
    return true;
}
