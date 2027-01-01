// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#import <Metal/Metal.h>

#include <cstdint>
#include <string>
#include <vector>

namespace nwvk {

struct Place {
    static constexpr uint32_t Size = 16;
    uint32_t value = 0;
    static uint32_t Name(const std::string& joined);
    uint32_t group() const { return value / Size; }
    uint32_t index() const { return value % Size; }
};

struct Text {
    std::string name, source;
};

inline thread_local bool SinglePipeline = false;

id<MTLLibrary> CompileLibrary(id<MTLDevice> gpu, NSString* text, MTLCompileOptions* options, NSError** error);

std::string Join(const std::vector<const Text*>& texts);
std::vector<id<MTLFunction>> CompileGroup(id<MTLDevice> gpu, const std::vector<const Text*>& texts);
id<MTLFunction> CompileAlone(id<MTLDevice> gpu, const Text& text);

void LimitCompilations(uint32_t count);

id<MTLFunction> CompileWaiting(id<MTLDevice> gpu, const Text& text, Place& place);

class CompilerTurn {
public:
    CompilerTurn();
    ~CompilerTurn();
    CompilerTurn(const CompilerTurn&) = delete;
    CompilerTurn& operator=(const CompilerTurn&) = delete;
};

}
