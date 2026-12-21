// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <component/processor/z80/z80.hpp>

namespace ares {

struct SegaZ80 {
  virtual ~SegaZ80() = default;
  virtual auto decrypt(n16 address, n8 source, bool opcode) const -> n8 { return source; }
};

}
