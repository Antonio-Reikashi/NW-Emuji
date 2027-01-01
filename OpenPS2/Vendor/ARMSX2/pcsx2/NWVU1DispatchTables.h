// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
struct _VURegsNum;
namespace NWVU1DispatchTables {
using Execute=void(*)();
using Registers=void(*)(_VURegsNum*);
struct Row {Execute execute; Registers registers;};
struct Dispatch {Execute upper,lower;Registers upperRegisters,lowerRegisters;};
Dispatch Resolve(std::uint32_t lower,std::uint32_t upper);
}
