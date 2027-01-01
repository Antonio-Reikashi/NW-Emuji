// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vice.h"

#include <string.h>

#include "alarm.h"
#include "attach.h"
#include "cbmdos.h"
#include "c64.h"
#include "cia.h"
#include "ciatimer.h"
#include "drive.h"
#include "drivetypes.h"
#include "iecbus.h"
#include "lib.h"
#include "machine.h"
#include "maincpu.h"
#include "rotation.h"
#include "serial.h"
#include "snapshot.h"
#include "types.h"
#include "vdrive.h"
#include "via.h"

#include "nwcore.h"
#include "nwstate.h"

#define N(x) num(p, &(x), sizeof(x))
#define F(x) flag(p, &(x))
#define A(x) raw(p, (x), sizeof(x))

typedef struct Pass {
    snapshot_module_t *m;
    bool read;
    bool ok;
} Pass;

extern uint64_t *nw64_rand_state(void);
extern uint8_t *nw64_iec_atn(void);
extern int nw64_iec_device(unsigned unit, uint8_t bytes[22], CLOCK *timeout, int restore);

static void num(Pass *p, void *field, size_t n)
{
    uint64_t v = 0;
    if (!p->ok) {
        return;
    }
    if (p->read) {
        p->ok = snapshot_module_read_qword(p->m, &v) >= 0;
        if (p->ok) {
            memcpy(field, &v, n);
        }
    } else {
        memcpy(&v, field, n);
        p->ok = snapshot_module_write_qword(p->m, v) >= 0;
    }
}

static void flag(Pass *p, bool *field)
{
    uint32_t v = *field;
    num(p, &v, sizeof v);
    if (p->read) {
        *field = v != 0;
    }
}

static void raw(Pass *p, void *data, size_t n)
{
    if (p->ok) {
        p->ok = (p->read ? SMR_BA(p->m, data, (unsigned)n) : SMW_BA(p->m, data, (unsigned)n)) >= 0;
    }
}

static size_t blob(Pass *p, uint8_t **data, size_t least)
{
    uint32_t n = !p->read && *data ? (uint32_t)nw64_size(*data) : 0;
    uint32_t some = *data != NULL;
    N(some);
    N(n);
    if (!p->ok || n > 1u << 20) {
        p->ok = false;
        return 0;
    }
    if (p->read) {
        lib_free(*data);
        *data = some ? lib_calloc(1, n > least ? n : least) : NULL;
    }
    if (some) {
        raw(p, *data, n);
    }
    return some ? (n > least ? n : least) : 0;
}

static void ring(Pass *p, struct alarm_s *a)
{
    CLOCK at = p->read || a->pending_idx < 0 ? 0 : a->context->pending_alarms[a->pending_idx].clk;
    N(at);
    if (p->read && p->ok) {
        alarm_unset(a);
        if (at) {
            alarm_set(a, at);
        }
    }
}

static void timer(Pass *p, ciat_t *t)
{
    N(t->alarmclk);
    ring(p, t->alarm);
}

static void cia(Pass *p, cia_context_t *c)
{
    timer(p, c->ta);
    timer(p, c->tb);
    ring(p, c->tod_alarm);
    ring(p, c->sdr_alarm);
    ring(p, c->idle_alarm);
    N(c->rdi);
    N(c->old_pa);
    N(c->old_pb);
    N(c->todticks);
    N(c->power_tickcounter);
    N(c->power_ticks);
    N(c->read_clk);
    N(c->read_offset);
    N(c->last_read);
}

static void via(Pass *p, via_context_t *v)
{
    N(v->tal);
    N(v->t2cl);
    N(v->t2ch);
    N(v->t1reload);
    N(v->t2zero);
    N(v->t1zero);
    F(v->t2xx00);
    N(v->t1_pb7);
    N(v->oldpa);
    N(v->oldpb);
    N(v->ila);
    N(v->ilb);
    F(v->ca2_out_state);
    F(v->cb1_in_state);
    F(v->cb1_out_state);
    F(v->cb2_in_state);
    F(v->cb2_out_state);
    F(v->cb1_is_input);
    F(v->cb2_is_input);
    N(v->shift_state);
    N(v->read_clk);
    N(v->read_offset);
    N(v->last_read);
    F(v->t2_irq_allowed);
    ring(p, v->t1_zero_alarm);
    ring(p, v->t2_zero_alarm);
    ring(p, v->t2_underflow_alarm);
    ring(p, v->t2_shift_alarm);
    ring(p, v->phi2_sr_alarm);
}

static void bus(Pass *p)
{
    A(iecbus.drv_bus);
    A(iecbus.drv_data);
    N(iecbus.drv_port);
    N(iecbus.cpu_bus);
    N(iecbus.cpu_port);
    N(iecbus.iec_fast_1541);
    raw(p, nw64_iec_atn(), 1);
}

static void true_drive(Pass *p)
{
    diskunit_context_t *u = diskunit_context[0];
    drive_t *d = u->drives[0];
    drivecpu_context_t *c = u->cpu;
    uint32_t zones[NUM_DISK_UNITS];
    unsigned head;
    int half = d->current_half_track;
    uint32_t type = u->type;

    N(type);
    if (p->read && type != u->type) {
        return;
    }
    rotation_table_get(zones);
    N(c->last_clk);
    N(c->last_exc_cycles);
    N(c->stop_clk);
    N(c->cycle_accum);
    N(c->cpu_last_data);
    N(d->snap_accum);
    N(d->snap_rotation_last_clk);
    N(d->snap_last_read_data);
    N(d->snap_last_write_data);
    N(d->snap_bit_counter);
    N(d->snap_zero_count);
    N(d->snap_seed);
    N(d->snap_speed_zone);
    N(d->snap_ue7_dcba);
    N(d->snap_ue7_counter);
    N(d->snap_uf4_counter);
    N(d->snap_fr_randcount);
    N(d->snap_filter_counter);
    N(d->snap_filter_state);
    N(d->snap_filter_last_state);
    N(d->snap_write_flux);
    N(d->snap_PulseHeadPosition);
    N(d->snap_xorShift32);
    N(d->snap_so_delay);
    N(d->snap_cycle_index);
    N(d->snap_ref_advance);
    N(d->snap_req_ref_cycles);
    if (p->read && p->ok) {
        zones[0] = d->snap_speed_zone;
        rotation_table_set(zones);
    }
    N(half);
    head = d->GCR_head_offset;
    N(head);
    if (p->read && p->ok) {
        if (half != d->current_half_track || head >= (d->GCR_current_track_size ? d->GCR_current_track_size : 1) * 8) {
            head = d->GCR_head_offset;
        }
        d->GCR_head_offset = head;
    }
    N(d->stepper_last_change_clk);
    N(d->stepper_new_position);
    N(d->byte_ready_level);
    N(d->byte_ready_edge);
    N(d->byte_ready_active);
    N(d->GCR_dirty_track);
    N(d->GCR_write_value);
    N(d->GCR_read);
    N(d->read_write_mode);
    N(d->complicated_image_loaded);
    N(d->led_status);
    N(d->led_last_change_clk);
    N(d->led_last_uiupdate_clk);
    N(d->led_active_ticks);
    N(d->led_last_pwm);
    N(d->wobble_sin_count);
    N(d->wobble_factor);
    switch (type) {
        case DRIVE_TYPE_1581:
            cia(p, u->cia1581);
            break;
        case DRIVE_TYPE_1571:
            cia(p, u->cia1571);
            via(p, u->via1d1541);
            via(p, u->via2);
            break;
        default:
            via(p, u->via1d1541);
            via(p, u->via2);
            break;
    }
}

static bool owns_slot(const bufferinfo_t *b)
{
    return b->mode == BUFFER_RELATIVE
        || (b->mode == BUFFER_SEQUENTIAL && (b->readmode & (CBMDOS_FAM_WRITE | CBMDOS_FAM_APPEND)));
}

static void channel(Pass *p, vdrive_t *v, bufferinfo_t *b)
{
    uint8_t *slot = owns_slot(b) ? b->slot : NULL;
    size_t size, sides, at, sector, update, more, extra;
    N(b->mode);
    N(b->readmode);
    N(b->bufptr);
    N(b->track);
    N(b->sector);
    N(b->length);
    N(b->record);
    N(b->partition);
    N(b->partstart);
    N(b->partend);
    N(b->small);
    N(b->timemode);
    A(b->dir.buffer);
    N(b->dir.find_length);
    A(b->dir.find_nslot);
    N(b->dir.find_type);
    N(b->dir.slot);
    N(b->dir.track);
    N(b->dir.sector);
    N(b->dir.time_low);
    N(b->dir.time_high);
    N(b->super_side_sector_track);
    N(b->super_side_sector_sector);
    N(b->track_next);
    N(b->sector_next);
    N(b->record_max);
    N(b->record_next);
    N(b->needsupdate);
    N(b->super_side_sector_needsupdate);
    size = blob(p, &b->buffer, 256);
    more = blob(p, &slot, 32);
    sides = blob(p, &b->side_sector, 256);
    at = blob(p, &b->side_sector_track, 1);
    sector = blob(p, &b->side_sector_sector, 1);
    update = blob(p, &b->side_sector_needsupdate, 1);
    blob(p, &b->super_side_sector, 256);
    extra = blob(p, &b->buffer_next, 256);
    if (p->read) {
        b->dir.vdrive = v;
        b->slot = slot;
        if (b->mode != BUFFER_NOT_IN_USE
            && (!size || (owns_slot(b) && !more) || b->bufptr > size || (b->mode != BUFFER_RELATIVE && b->length > size)
                || (b->mode == BUFFER_RELATIVE
                    && (!extra || !sides || at < sides / 256 || sector < sides / 256 || update < sides / 256)))) {
            b->mode = BUFFER_NOT_IN_USE;
        }
    }
}

static void virtual_drive(Pass *p)
{
    vdrive_t *v = file_system_get_vdrive(8);
    serial_t *s = serial_device_get(8);
    uint8_t line[22];
    CLOCK timeout = 0;
    unsigned track = 0, sector = 0;
    uint8_t *last = NULL;
    uint8_t copy[256];
    uint32_t bam;

    if (!p->read) {
        nw64_iec_device(8, line, &timeout, 0);
    }
    A(line);
    N(timeout);
    if (p->read && p->ok) {
        nw64_iec_device(8, line, &timeout, 1);
    }
    for (int i = 0; i < 16; i++) {
        N(s->isopen[i]);
        N(s->nextbyte[i]);
        N(s->nextok[i]);
        N(s->nextst[i]);
        N(s->lastbyte[i]);
        N(s->lastok[i]);
        N(s->lastst[i]);
    }
    vdrive_get_last_read(&track, &sector, &last);
    memcpy(copy, last, sizeof copy);
    N(track);
    N(sector);
    A(copy);
    if (p->read && p->ok) {
        vdrive_set_last_read(track, sector, copy);
    }
    bam = v->image ? v->bam_size : 0;
    N(bam);
    if (p->read) {
        if (bam) {
            vdrive_switch(v, 0);
        } else {
            vdrive_refresh(8);
        }
    }
    if (p->read && bam != (v->image ? v->bam_size : 0)) {
        p->ok = false;
        return;
    }
    if (bam) {
        N(v->Bam_Track);
        N(v->Bam_Sector);
        N(v->bam_name);
        N(v->bam_id);
        for (int i = 0; i < VDRIVE_BAM_MAX_STATES; i++) {
            N(v->bam_state[i]);
            N(v->bam_tracks[i]);
            N(v->bam_sectors[i]);
        }
        N(v->Header_Track);
        N(v->Header_Sector);
        N(v->Dir_Track);
        N(v->Dir_Sector);
        N(v->Part_Start);
        N(v->Part_End);
        N(v->current_offset);
        raw(p, v->bam, bam);
    }
    for (int i = 0; i < 2; i++) {
        N(v->cheadertrack[i]);
        N(v->cheadersector[i]);
        N(v->cdirtrack[i]);
        N(v->cdirsector[i]);
        N(v->cpartstart[i]);
        N(v->cpartend[i]);
    }
    N(v->selected_part);
    N(v->dir_part);
    N(v->dir_count);
    N(v->last_code);
    A(v->mem_buf);
    N(v->mem_length);
    if (v->mem_length > sizeof v->mem_buf) {
        v->mem_length = 0;
    }
    if (p->read) {
        memset(v->ram, 0, sizeof v->ram);
    }
    for (unsigned at = 0; at < sizeof v->ram; at += 256) {
        static const uint8_t zero[256];
        uint32_t used = memcmp(v->ram + at, zero, 256) != 0;
        N(used);
        if (used) {
            raw(p, v->ram + at, 256);
        }
    }
    for (int i = 0; i < 16; i++) {
        channel(p, v, v->buffers + i);
    }
}

static void order(Pass *p, alarm_context_t *c)
{
    uint32_t count = c->num_pending_alarms;
    unsigned place = 0;
    N(count);
    if (count > ALARM_CONTEXT_MAX_PENDING_ALARMS) {
        p->ok = false;
        return;
    }
    for (uint32_t i = 0; i < count && p->ok; i++) {
        char name[32] = { 0 };
        if (!p->read) {
            strncpy(name, c->pending_alarms[i].alarm->name, sizeof name - 1);
        }
        A(name);
        for (unsigned j = place; p->read && p->ok && j < c->num_pending_alarms; j++) {
            if (!strncmp(c->pending_alarms[j].alarm->name, name, sizeof name - 1)) {
                pending_alarms_t swap = c->pending_alarms[j];
                c->pending_alarms[j] = c->pending_alarms[place];
                c->pending_alarms[place] = swap;
                c->pending_alarms[j].alarm->pending_idx = (int)j;
                c->pending_alarms[place].alarm->pending_idx = (int)place;
                place++;
                break;
            }
        }
    }
    char next[32] = { 0 };
    if (!p->read && count) {
        strncpy(next, c->pending_alarms[c->next_pending_alarm_idx].alarm->name, sizeof next - 1);
    }
    A(next);
    if (p->read && p->ok) {
        alarm_context_update_next_pending(c);
        for (unsigned i = 0; i < c->num_pending_alarms; i++) {
            if (c->pending_alarms[i].clk == c->next_pending_alarm_clk
                && !strncmp(c->pending_alarms[i].alarm->name, next, sizeof next - 1)) {
                c->next_pending_alarm_idx = (int)i;
            }
        }
    }
}

static bool all(Pass *p, bool real)
{
    uint32_t kind = real;
    num(p, nw64_rand_state(), 8);
    cia(p, machine_context.cia1);
    cia(p, machine_context.cia2);
    N(kind);
    if (kind != (uint32_t)real) {
        return false;
    }
    if (real) {
        true_drive(p);
    } else {
        virtual_drive(p);
    }
    bus(p);
    order(p, maincpu_alarm_context);
    if (real) {
        order(p, diskunit_context[0]->cpu->alarm_context);
    }
    return p->ok;
}

int nw_detail_write(snapshot_t *s, bool real)
{
    Pass p = { snapshot_module_create(s, "NWDETAIL", 1, 0), false, true };
    bool ok = p.m && all(&p, real);
    return p.m && snapshot_module_close(p.m) >= 0 && ok ? 0 : -1;
}

int nw_detail_read(snapshot_t *s, bool real)
{
    uint8_t major, minor;
    Pass p = { snapshot_module_open(s, "NWDETAIL", &major, &minor), true, true };
    bool ok;
    if (!p.m) {
        return 0;
    }
    ok = major != 1 || all(&p, real);
    snapshot_module_close(p.m);
    return ok ? 0 : -1;
}
