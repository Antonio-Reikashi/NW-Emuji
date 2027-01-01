// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cpu/state.h>
#include <string>

CPUStatePtr create_official_interpreter_cpu(MemState& mem, SceUID thread_id,
    std::size_t processor_id, bool optimize);

std::string official_interpreter_diagnostic(CPUState& cpu);
