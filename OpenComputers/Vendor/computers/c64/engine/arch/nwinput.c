// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vice.h"

#include "joyport.h"
#include "joystick.h"
#include "kbdbuf.h"
#include "keyboard.h"
#include "machine.h"
#include "types.h"

#include "NWComputer.h"
#include "nwcore.h"

int keyarr[KBD_ROWS];
int rev_keyarr[KBD_COLS];
static uint32_t joy[2];
static bool restore_down;

void nw_keys_apply(const uint8_t rows[8], bool restore)
{
    for (int r = 0; r < KBD_ROWS; r++) {
        keyarr[r] = r < 8 ? rows[r] : 0;
    }
    for (int c = 0; c < KBD_COLS; c++) {
        rev_keyarr[c] = 0;
        for (int r = 0; r < 8; r++) {
            if (rows[r] & (1 << c)) {
                rev_keyarr[c] |= 1 << r;
            }
        }
    }
    if (restore != restore_down) {
        restore_down = restore;
        machine_set_restore_key(restore);
    }
}

void nw_joy_apply(unsigned port, uint32_t mask)
{
    if (port < 2) {
        joy[port] = mask;
    }
}

uint32_t nw_joy_get(unsigned port)
{
    return port < 2 ? joy[port] : 0;
}

uint16_t get_joystick_value(int index)
{
    uint32_t m = index >= 0 && index < 2 ? joy[index] : 0;
    uint16_t v = 0;
    v |= m & NWC_UP ? 1 : 0;
    v |= m & NWC_DOWN ? 2 : 0;
    v |= m & NWC_LEFT ? 4 : 0;
    v |= m & NWC_RIGHT ? 8 : 0;
    v |= m & NWC_FIRE1 ? 16 : 0;
    v |= m & NWC_FIRE2 ? 32 : 0;
    v |= m & NWC_FIRE3 ? 64 : 0;
    return v;
}

static int enable(int port, int val)
{
    return 0;
}

static uint8_t lines(int port)
{
    return (uint8_t)~(get_joystick_value(port) & 0x1f);
}

static uint8_t pot_x(int port)
{
    return get_joystick_value(port) & 32 ? 0x00 : 0xff;
}

static uint8_t pot_y(int port)
{
    return get_joystick_value(port) & 64 ? 0x00 : 0xff;
}

static joyport_t device = {
    "Joystick",
    JOYPORT_RES_ID_NONE,
    JOYPORT_IS_NOT_LIGHTPEN,
    JOYPORT_POT_OPTIONAL,
    JOYPORT_5VDC_NOT_NEEDED,
    JOYSTICK_ADAPTER_ID_NONE,
    JOYPORT_DEVICE_JOYSTICK,
    0,
    enable,
    lines,
    NULL,
    pot_x,
    pot_y,
    NULL,
    NULL,
    NULL,
    NULL,
    0
};

int joystick_joyport_register(void)
{
    return joyport_device_register(JOYPORT_ID_JOYSTICK, &device);
}

void joystick_close(void) {}
int joystick_cmdline_options_init(void) { return 0; }
uint8_t joystick_get_axis_value(unsigned int port, unsigned int pot) { return 0xff; }
int joystick_init(void) { return 0; }
void joystick_register_machine(joystick_machine_func_t func) {}
int joystick_resources_init(void) { return 0; }
void joystick_resources_shutdown(void) {}
void joystick_set_hook(int port, int val, uint16_t mask) {}
void joystick_set_snes_mapping(int port) {}

int keyboard_get_shiftlock(void) { return 0; }
void keyboard_register_joy_keypad(key_joy_keypad_func_t func) {}
void keyboard_register_machine(keyboard_machine_func_t func) {}
void keyboard_shutdown(void) {}

void kbdbuf_abort(void) {}
int kbdbuf_cmdline_options_init(void) { return 0; }
void kbdbuf_init(int location, int plocation, int buffer_size, CLOCK mincycles) {}
int kbdbuf_resources_init(void) { return 0; }
void kbdbuf_shutdown(void) {}
