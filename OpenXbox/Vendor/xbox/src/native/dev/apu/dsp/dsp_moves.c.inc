/*
 * MCPX DSP emulator
 *
 * Copyright (c) 2015 espes
 *
 * Adapted from Hatari DSP M56001 emulation
 * (C) 2001-2008 ARAnyM developer team
 * Adaption to Hatari (C) 2008 by Thomas Huth
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */

#define DSP_INLINE static inline __attribute__((always_inline))

DSP_INLINE uint32_t move_read(dsp_core_t* dsp, int space, uint32_t addr)
{
    if (space == DSP_SPACE_X) {
        if (likely(addr < 0xc00)) return dsp->xram[addr];
    } else if (likely(addr < DSP_YRAM_SIZE)) {
        return dsp->yram[addr];
    }
    return dsp56k_read_memory(dsp, space, addr);
}

DSP_INLINE void move_write(dsp_core_t* dsp, int space, uint32_t addr, uint32_t value)
{
    if (space == DSP_SPACE_X) {
        if (likely(addr < 0xc00)) {
            dsp->xram[addr] = value;
            return;
        }
    } else if (likely(addr < DSP_YRAM_SIZE)) {
        dsp->yram[addr] = value;
        return;
    }
    dsp56k_write_memory(dsp, space, addr, value);
}

DSP_INLINE void move_step(dsp_core_t* dsp, uint32_t n, int32_t by)
{
    if (likely((uint16_t)dsp->registers[DSP_REG_M0+n] == 65535)) {
        dsp->registers[DSP_REG_R0+n] = (dsp->registers[DSP_REG_R0+n] + (uint32_t)by) & BITMASK(16);
    } else {
        emu_update_rn(dsp, n, (int16_t)by);
    }
}

DSP_INLINE uint32_t move_ea(dsp_core_t* dsp, int mode, uint32_t n)
{
    const uint32_t r = dsp->registers[DSP_REG_R0+n];
    if (mode == 0) move_step(dsp, n, -(int32_t)dsp->registers[DSP_REG_N0+n]);
    else if (mode == 1) move_step(dsp, n, (int32_t)dsp->registers[DSP_REG_N0+n]);
    else if (mode == 2) move_step(dsp, n, -1);
    else if (mode == 3) move_step(dsp, n, 1);
    else if (mode == 5) {
        dsp->instr_cycle += 2;
        move_step(dsp, n, (int32_t)dsp->registers[DSP_REG_N0+n]);
        const uint32_t a = dsp->registers[DSP_REG_R0+n];
        dsp->registers[DSP_REG_R0+n] = r;
        return a;
    } else if (mode == 7) {
        dsp->instr_cycle += 2;
        move_step(dsp, n, -1);
        return dsp->registers[DSP_REG_R0+n];
    }
    return r;
}

DSP_INLINE uint32_t move_get(dsp_core_t* dsp, uint32_t n)
{
    uint32_t v;
    if ((n & ~1u) != DSP_REG_A) return dsp->registers[n];
    emu_pm_read_accu24(dsp, n, &v);
    return v;
}

DSP_INLINE void move_put_accu(dsp_core_t* dsp, uint32_t n, uint32_t v)
{
    dsp->registers[DSP_REG_A0+(n & 1)] = 0;
    dsp->registers[DSP_REG_A1+(n & 1)] = v;
    dsp->registers[DSP_REG_A2+(n & 1)] = v & (1<<23) ? 0xff : 0;
}

DSP_INLINE void move_alu(dsp_core_t* dsp, uint32_t inst)
{
    if (inst & BITMASK(8)) opcodes_alu[inst & BITMASK(8)](dsp);
}

DSP_INLINE void move_one(dsp_core_t* dsp, int mode, int load, int space)
{
    const uint32_t inst = dsp->cur_inst;
    const uint32_t reg = ((inst>>16) & 7) | ((inst>>17) & 0x18);
    const uint32_t addr = mode == 8 ? (inst>>8) & BITMASK(6) : move_ea(dsp, mode, (inst>>8) & 7);
    const uint32_t v = load ? move_read(dsp, space, addr) : move_get(dsp, reg);

    move_alu(dsp, inst);

    if (!load) move_write(dsp, space, addr, v);
    else if ((reg & ~1u) == DSP_REG_A) move_put_accu(dsp, reg, v);
    else dsp->registers[reg] = v & BITMASK(registers_mask[reg]);
}

DSP_INLINE void move_two(dsp_core_t* dsp, int m1, int m2, int load1, int load2)
{
    const uint32_t inst = dsp->cur_inst;
    const uint32_t n1 = (inst>>8) & 7, n2 = ((inst>>13) & 3) | (n1 & 4 ? 0 : 4);
    const uint32_t f1 = (inst>>18) & 3, f2 = (inst>>16) & 3;
    const uint32_t r1 = f1 < 2 ? DSP_REG_X0 + f1 : DSP_REG_A + f1 - 2;
    const uint32_t r2 = f2 < 2 ? DSP_REG_Y0 + f2 : DSP_REG_A + f2 - 2;
    const uint32_t a1 = move_ea(dsp, m1, n1);
    const uint32_t a2 = move_ea(dsp, m2, n2);
    const uint32_t v1 = load1 ? move_read(dsp, DSP_SPACE_X, a1) : move_get(dsp, r1);
    const uint32_t v2 = load2 ? move_read(dsp, DSP_SPACE_Y, a2) : move_get(dsp, r2);

    move_alu(dsp, inst);

    if (!load1) move_write(dsp, DSP_SPACE_X, a1, v1);
    else if (f1 & 2) move_put_accu(dsp, r1, v1);
    else dsp->registers[r1] = v1;
    if (!load2) move_write(dsp, DSP_SPACE_Y, a2, v2);
    else if (f2 & 2) move_put_accu(dsp, r2, v2);
    else dsp->registers[r2] = v2;
}

DSP_INLINE void move_step_only(dsp_core_t* dsp, int mode)
{
    move_ea(dsp, mode, (dsp->cur_inst>>8) & 7);
    move_alu(dsp, dsp->cur_inst);
}

#define ONE(m, l, s) static void move_one_##m##l##s(dsp_core_t* dsp) { move_one(dsp, m, l, s); }
#define ONES(m) ONE(m, 0, 0) ONE(m, 0, 1) ONE(m, 1, 0) ONE(m, 1, 1)
ONES(0) ONES(1) ONES(2) ONES(3) ONES(4) ONES(5) ONES(7) ONES(8)
#define ONE_ROW(m) { { move_one_##m##00, move_one_##m##01 }, { move_one_##m##10, move_one_##m##11 } }
static const emu_func_t move_ones[9][2][2] = {
    ONE_ROW(0), ONE_ROW(1), ONE_ROW(2), ONE_ROW(3), ONE_ROW(4), ONE_ROW(5),
    { { emu_pm_5, emu_pm_5 }, { emu_pm_5, emu_pm_5 } }, ONE_ROW(7), ONE_ROW(8)
};

#define TWO(a, b, l, k) static void move_two_##a##b##l##k(dsp_core_t* dsp) { move_two(dsp, a, b, l, k); }
#define TWOS(a, b) TWO(a, b, 0, 0) TWO(a, b, 0, 1) TWO(a, b, 1, 0) TWO(a, b, 1, 1)
#define TWO_ALL(a) TWOS(a, 1) TWOS(a, 2) TWOS(a, 3) TWOS(a, 4)
TWO_ALL(1) TWO_ALL(2) TWO_ALL(3) TWO_ALL(4)
#define TWO_CELL(a, b) { { move_two_##a##b##00, move_two_##a##b##01 }, { move_two_##a##b##10, move_two_##a##b##11 } }
#define TWO_ROW(a) { TWO_CELL(a, 4), TWO_CELL(a, 1), TWO_CELL(a, 2), TWO_CELL(a, 3) }
static const emu_func_t move_twos[4][4][2][2] = { TWO_ROW(4), TWO_ROW(1), TWO_ROW(2), TWO_ROW(3) };

static void move_step_0(dsp_core_t* dsp) { move_step_only(dsp, 0); }
static void move_step_1(dsp_core_t* dsp) { move_step_only(dsp, 1); }
static void move_step_2(dsp_core_t* dsp) { move_step_only(dsp, 2); }
static void move_step_3(dsp_core_t* dsp) { move_step_only(dsp, 3); }
static const emu_func_t move_steps[4] = { move_step_0, move_step_1, move_step_2, move_step_3 };

static emu_func_t select_parmove(uint32_t inst)
{
    const uint32_t kind = (inst>>20) & BITMASK(4);
    if (kind >= 8) return move_twos[(inst>>11) & 3][(inst>>20) & 3][(inst>>15) & 1][(inst>>22) & 1];
    if (kind == 2) {
        if ((inst & 0xffe000) == 0x204000) return move_steps[(inst>>11) & 3];
        if ((inst & 0xfc0000) == 0x200000) return emu_pm_2_2;
        return emu_pm_3;
    }
    if (kind == 4 && (inst & 0xf40000) == 0x400000) return emu_pm_4x;
    if (kind >= 4) return move_ones[inst & (1<<14) ? (inst>>11) & 7 : 8][(inst>>15) & 1][(inst>>19) & 1];
    return opcodes_parmove[kind];
}

static bool is_straight(uint32_t inst)
{
    const uint32_t kind = (inst>>20) & BITMASK(4);
    if (kind < 2 || opcodes_alu[inst & BITMASK(8)] == emu_undefined) return false;
    if (kind == 2 || kind == 3 || kind >= 8) return true;
    return !(inst & (1<<14)) || ((inst>>11) & 7) != 6;
}
