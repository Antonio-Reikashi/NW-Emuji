// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef NW_C64_STATE_H
#define NW_C64_STATE_H
#include <stdbool.h>

#include "snapshot.h"
int nw_machine_write(snapshot_t *s);
int nw_machine_read(snapshot_t *s);
int nw_extra_write(snapshot_t *s);
int nw_extra_read(snapshot_t *s);
int nw_detail_write(snapshot_t *s, bool real);
int nw_detail_read(snapshot_t *s, bool real);
int nw_sound_write(snapshot_t *s);
int nw_sound_read(snapshot_t *s);
#endif
