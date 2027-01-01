// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
struct VURegs;
struct _VURegsNum;
void _vuTestUpperStalls(VURegs*, const _VURegsNum*);
void _vuTestLowerStalls(VURegs*, const _VURegsNum*);
void _vuAddUpperStalls(VURegs*, const _VURegsNum*);
void _vuAddLowerStalls(VURegs*, const _VURegsNum*);
