// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef WG_GAME_SWITCH_H
#define WG_GAME_SWITCH_H

#define SC_PROG 3
#define OV_RESULT 7
enum { HK_BTN, HK_GLYPH, HK_MSEL, HK_HSEL };

static void sw_hit(float x, float y, float w, float h, int kind, int val);
static void sw_touch(void);
static int sw_update(float dt);
static int sw_draw_scene(void);
static int sw_draw_overlay(float a);
static void game_save(void);
static void game_load(void);

#endif
