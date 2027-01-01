// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vice.h"

#include "lib.h"
#include "log.h"
#include "maincpu.h"
#include "machine.h"
#include "sid.h"
#include "snapshot.h"
#include "sound.h"
#include "types.h"

#include "nwcore.h"
#include "nwstate.h"

#define RATE 48000
#define ROOM 16384

log_t sound_log = LOG_DEFAULT;
int sound_state_changed;
int sound_playdev_reopen;
int sid_state_changed;

static sound_chip_t *chips[SOUND_CHIPS_MAX];
static unsigned chip_count;
static sound_t *psid[SOUND_SIDS_MAX];
static unsigned clock_rate;
static CLOCK last_clock;
static int16_t work[ROOM];
static int work_size;
static int16_t queue[ROOM];
static size_t queue_size;

uint16_t sound_chip_register(sound_chip_t *chip)
{
    if (chip_count < SOUND_CHIPS_MAX) {
        chips[chip_count] = chip;
        return (uint16_t)(chip_count++ << 5);
    }
    return 0;
}

static bool tune(void)
{
    bool ok = true;
    for (unsigned i = 0; i < chip_count; i++) {
        if (chips[i]->init) {
            ok = chips[i]->init(psid[0], RATE, (int)clock_rate) && ok;
        }
    }
    return ok;
}

int sound_open(void)
{
    if (psid[0] || !clock_rate) {
        return 0;
    }
    for (unsigned i = 0; i < chip_count; i++) {
        if (chips[i]->open) {
            sound_t *p = chips[i]->open(0);
            if (i == 0) {
                psid[0] = p;
            }
        }
    }
    last_clock = maincpu_clk;
    sid_state_changed = 0;
    sound_state_changed = 0;
    return psid[0] && tune() ? 0 : 1;
}

void sound_close(void)
{
    if (psid[0]) {
        for (unsigned i = 0; i < chip_count; i++) {
            if (chips[i]->close) {
                chips[i]->close(psid[0]);
            }
        }
        psid[0] = NULL;
    }
    sound_state_changed = 0;
}

bool nw_sound_boot(void)
{
    sid_sound_machine_enable(1);
    return sound_open() == 0 && psid[0];
}

static void run(void)
{
    if (sound_state_changed) {
        sound_close();
    }
    if (!psid[0]) {
        sound_open();
    }
    if (!psid[0]) {
        return;
    }
    if (sid_state_changed) {
        tune();
        sid_state_changed = 0;
    }
    if (maincpu_clk < last_clock) {
        last_clock = maincpu_clk;
    }
    while (last_clock < maincpu_clk) {
        CLOCK want = maincpu_clk - last_clock;
        CLOCK delta;
        CLOCK other;
        int made;
        if (want > 20000) {
            want = 20000;
        }
        if (work_size > ROOM - 2048) {
            work_size = 0;
        }
        delta = want;
        made = chips[0]->calculate_samples(psid, work + work_size, ROOM - work_size, 1, 1, &delta);
        for (unsigned i = 1; i < chip_count; i++) {
            if (chips[i]->chip_enabled && made > 0) {
                other = want;
                chips[i]->calculate_samples(psid, work + work_size, made, 1, 1, &other);
            }
        }
        if (made > 0) {
            work_size += made;
        }
        last_clock += want;
    }
}

void nw_sound_frame(void)
{
    run();
    if (queue_size + (size_t)work_size > ROOM) {
        size_t drop = queue_size + (size_t)work_size - ROOM;
        if (drop > queue_size) {
            drop = queue_size;
        }
        memmove(queue, queue + drop, (queue_size - drop) * 2);
        queue_size -= drop;
    }
    if (nw_frames < 12) {
        memset(work, 0, (size_t)work_size * 2);
    }
    memcpy(queue + queue_size, work, (size_t)work_size * 2);
    queue_size += (size_t)work_size;
    work_size = 0;
}

size_t nw_sound_ready(void)
{
    return queue_size;
}

const int16_t *nw_sound_peek(void)
{
    return queue;
}

void nw_sound_drop(size_t keep)
{
    if (queue_size > keep) {
        queue_size = keep;
    }
}

size_t nw_sound_take(int16_t *stereo, size_t frames)
{
    size_t n = frames < queue_size ? frames : queue_size;
    for (size_t i = 0; i < n; i++) {
        stereo[i * 2] = queue[i];
        stereo[i * 2 + 1] = queue[i];
    }
    memmove(queue, queue + n, (queue_size - n) * 2);
    queue_size -= n;
    return n;
}

int sound_read(uint16_t addr, int chipno)
{
    unsigned i = addr >> 5;
    run();
    if (!psid[0] || i >= chip_count || !chips[i]->read) {
        return -1;
    }
    return chips[i]->read(psid[0], addr & 0x1f);
}

void sound_store(uint16_t addr, uint8_t val, int chipno)
{
    unsigned i = addr >> 5;
    run();
    if (!psid[0] || i >= chip_count || !chips[i]->store) {
        return;
    }
    chips[i]->store(psid[0], addr & 0x1f, val);
}

void sound_reset(void)
{
    run();
    for (unsigned i = 0; i < chip_count; i++) {
        if (chips[i]->reset) {
            chips[i]->reset(psid[0], maincpu_clk);
        }
    }
    last_clock = maincpu_clk;
}

sound_t *sound_get_psid(unsigned int channel)
{
    return channel ? NULL : psid[0];
}

void sound_set_machine_parameter(long rate, long ticks_per_frame)
{
    clock_rate = (unsigned)rate;
    sid_state_changed = 1;
}

void sound_init(unsigned int rate, unsigned int ticks_per_frame)
{
    clock_rate = rate;
}

void sound_snapshot_prepare(void)
{
    run();
}

void sound_snapshot_finish(void)
{
    last_clock = maincpu_clk;
}

int nw_sound_write(snapshot_t *s)
{
    snapshot_module_t *m;
    run();
    m = snapshot_module_create(s, "NWSOUND", 1, 0);
    if (!m) {
        return -1;
    }
    SMW_CLOCK(m, maincpu_clk - last_clock);
    SMW_DW(m, (uint32_t)work_size);
    SMW_WA(m, (uint16_t *)work, (unsigned)work_size);
    if (snapshot_module_close(m) < 0) {
        return -1;
    }
    return nw_sid_write(psid[0], s);
}

int nw_sound_read(snapshot_t *s)
{
    uint8_t major, minor;
    uint64_t behind;
    uint32_t n;
    snapshot_module_t *m = snapshot_module_open(s, "NWSOUND", &major, &minor);
    last_clock = maincpu_clk;
    work_size = 0;
    queue_size = 0;
    sid_state_changed = 0;
    sound_state_changed = 0;
    if (m) {
        if (major == 1 && SMR_CLOCK(m, &behind) >= 0 && SMR_DW(m, &n) >= 0 && n <= ROOM - 2048
            && behind < 20000 && behind <= maincpu_clk && SMR_WA(m, (uint16_t *)work, n) >= 0) {
            work_size = (int)n;
            last_clock = maincpu_clk - behind;
        }
        snapshot_module_close(m);
    }
    return nw_sid_read(psid[0], s);
}

void sound_dac_init(sound_dac_t *dac, int speed)
{
    dac->output = 0.0f;
    dac->alpha = 0.0f;
    dac->value = 0;
}

int sound_dac_calculate_samples(sound_dac_t *dac, int16_t *pbuf, int value, int nr, int soc, int scc)
{
    if (!value && !dac->value) {
        return nr;
    }
    for (int i = 0; i < nr; i++) {
        pbuf[i * soc] = sound_audio_mix(pbuf[i * soc], value);
    }
    dac->value = value;
    return nr;
}

void sound_suspend(void) {}
void sound_resume(void) {}
bool sound_flush(void) { return false; }
void sound_stop_recording(void) {}
int sound_is_recording(void) { return 0; }
void sound_set_warp_mode(int value) {}
void sound_set_relative_speed(int value) {}
int sound_resources_init(void) { return 0; }
void sound_resources_shutdown(void) {}
int sound_cmdline_options_init(void) { return 0; }
int sound_dump(int chipno) { return -1; }
long sound_sample_position(void) { return 0; }
