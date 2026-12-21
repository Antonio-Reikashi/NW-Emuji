// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <component/processor/z80/sega/base.hpp>

namespace ares {

struct MC8123 : SegaZ80 {
  u8 keyData[0x2000] = {};
  u16 encryptedSize = 0;
};

}
