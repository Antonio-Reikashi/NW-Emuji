Interpreter CPU of the PS Vita core

A static cached-IR interpreter for ARM and Thumb code, written for NW-Emuji: blocks are translated once by Dynarmic's A32 front end into
its intermediate representation, lowered to indexed operands and run from there. It emits no machine code and asks for no executable memory.

SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
SPDX-License-Identifier: GPL-2.0-or-later (COPYING.txt)

Libraries it links, under Dependencies/, each with its own licence file:
  Dynarmic, https://github.com/Vita3K/dynarmic 86458a0bd369d63ba4c2ef812cacbb6c9080c065: ISC; parts 0BSD, as their headers say
  mcl, bundled with Dynarmic: MIT
  fmt: MIT with its optional exception
  Boost, https://github.com/Vita3K/ext-boost ff5f55bd97a93b23d6e5cb6d192290fb49b3f002: Boost Software License 1.0
  Berkeley SoftFloat 3e, https://github.com/ucb-bar/berkeley-softfloat-3 07ebd29db0cfb55723a79fbbffe99103ef38e305: BSD-3-Clause

It implements the CPU interface of Vita3K (https://github.com/Vita3K/Vita3K b90e76305710304f45fcb02ef4741b64c290e59d).
OpenVita/Tools/build_engine.py applies the patch series in OpenVita/EngineBuild/patches/cpu and cpu-fixes to it.
