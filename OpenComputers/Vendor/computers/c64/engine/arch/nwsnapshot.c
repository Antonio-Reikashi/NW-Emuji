// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vice.h"

#include "c64-snapshot.h"
#include "c64-snapshot.h"
#include "c64.h"
#include "c64gluelogic.h"
#include "c64memsnapshot.h"
#include "c64-memory-hacks.h"
#include "cia.h"
#include "drive-snapshot.h"
#include "drive.h"
#include "drivecpu.h"
#include "joyport.h"
#include "lib.h"
#include "machine.h"
#include "maincpu.h"
#include "sid-snapshot.h"
#include "serial.h"
#include "snapshot.h"
#include "sound.h"
#include "tapeport.h"
#include "types.h"
#include "userport.h"
#include "vice-event.h"
#include "vicii.h"

#include "nwcore.h"
#include "nwstate.h"

#define ENTRY 22

struct snapshot_module_s {
    snapshot_t *owner;
    bool write;
    bool failed;
    size_t start;
    size_t position;
    size_t end;
};

struct snapshot_s {
    NWBuffer *out;
    const uint8_t *data;
    size_t size;
    snapshot_module_t module;
    snapshot_module_t extra[3];
};

static int error_code;

static snapshot_module_t *take(snapshot_t *s)
{
    if (!s->module.owner) {
        return &s->module;
    }
    for (int i = 0; i < 3; i++) {
        if (!s->extra[i].owner) {
            return &s->extra[i];
        }
    }
    return NULL;
}

static uint32_t get32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int snapshot_get_error(void)
{
    return error_code;
}

void snapshot_set_error(int error)
{
    error_code = error;
}

snapshot_module_t *snapshot_module_create(snapshot_t *s, const char *name, uint8_t major, uint8_t minor)
{
    snapshot_module_t *m = s->out ? take(s) : NULL;
    uint8_t entry[ENTRY] = { 0 };
    if (!m) {
        return NULL;
    }
    strncpy((char *)entry, name, 16);
    entry[16] = major;
    entry[17] = minor;
    m->owner = s;
    m->write = true;
    m->failed = false;
    m->start = s->out->size;
    nw_buffer_bytes(s->out, entry, ENTRY);
    return m;
}

snapshot_module_t *snapshot_module_open(snapshot_t *s, const char *name, uint8_t *major, uint8_t *minor)
{
    size_t at = 0;
    char key[16] = { 0 };
    if (s->out) {
        return NULL;
    }
    strncpy(key, name, 16);
    while (at + ENTRY <= s->size) {
        size_t length = get32(s->data + at + 18);
        if (length > s->size - at - ENTRY) {
            break;
        }
        if (!memcmp(s->data + at, key, 16)) {
            snapshot_module_t *m = take(s);
            if (!m) {
                return NULL;
            }
            m->owner = s;
            m->write = false;
            m->failed = false;
            m->position = at + ENTRY;
            m->end = at + ENTRY + length;
            *major = s->data[at + 16];
            *minor = s->data[at + 17];
            return m;
        }
        at += ENTRY + length;
    }
    error_code = SNAPSHOT_MODULE_NOT_FOUND_ERROR;
    return NULL;
}

int snapshot_module_close(snapshot_module_t *m)
{
    int result = 0;
    if (m->write) {
        NWBuffer *b = m->owner->out;
        if (b->failed) {
            result = -1;
        } else {
            uint32_t n = (uint32_t)(b->size - m->start - ENTRY);
            uint8_t *p = b->data + m->start + 18;
            p[0] = (uint8_t)n;
            p[1] = (uint8_t)(n >> 8);
            p[2] = (uint8_t)(n >> 16);
            p[3] = (uint8_t)(n >> 24);
        }
    }
    memset(m, 0, sizeof *m);
    return result;
}

static int put(snapshot_module_t *m, uint64_t v, int n)
{
    uint8_t c[8];
    for (int i = 0; i < n; i++) {
        c[i] = (uint8_t)(v >> (8 * i));
    }
    nw_buffer_bytes(m->owner->out, c, (size_t)n);
    return m->owner->out->failed ? -1 : 0;
}

static int get(snapshot_module_t *m, uint64_t *v, int n)
{
    *v = 0;
    if (m->write || m->end - m->position < (size_t)n) {
        error_code = SNAPSHOT_READ_OUT_OF_BOUNDS_ERROR;
        m->failed = true;
        return -1;
    }
    for (int i = 0; i < n; i++) {
        *v |= (uint64_t)m->owner->data[m->position++] << (8 * i);
    }
    return 0;
}

int snapshot_module_write_byte(snapshot_module_t *m, uint8_t v) { return put(m, v, 1); }
int snapshot_module_write_word(snapshot_module_t *m, uint16_t v) { return put(m, v, 2); }
int snapshot_module_write_dword(snapshot_module_t *m, uint32_t v) { return put(m, v, 4); }
int snapshot_module_write_qword(snapshot_module_t *m, uint64_t v) { return put(m, v, 8); }

int snapshot_module_write_double(snapshot_module_t *m, double v)
{
    uint64_t bits;
    memcpy(&bits, &v, 8);
    return put(m, bits, 8);
}

int snapshot_module_write_padded_string(snapshot_module_t *m, const char *s, uint8_t pad, int length)
{
    bool ended = false;
    for (int i = 0; i < length; i++) {
        ended = ended || !s[i];
        put(m, ended ? pad : (uint8_t)s[i], 1);
    }
    return m->owner->out->failed ? -1 : 0;
}

int snapshot_module_write_byte_array(snapshot_module_t *m, const uint8_t *data, unsigned int n)
{
    nw_buffer_bytes(m->owner->out, data, n);
    return m->owner->out->failed ? -1 : 0;
}

int snapshot_module_write_word_array(snapshot_module_t *m, const uint16_t *data, unsigned int n)
{
    for (unsigned i = 0; i < n; i++) {
        put(m, data[i], 2);
    }
    return m->owner->out->failed ? -1 : 0;
}

int snapshot_module_write_dword_array(snapshot_module_t *m, const uint32_t *data, unsigned int n)
{
    for (unsigned i = 0; i < n; i++) {
        put(m, data[i], 4);
    }
    return m->owner->out->failed ? -1 : 0;
}

int snapshot_module_write_string(snapshot_module_t *m, const char *s)
{
    size_t n = s ? strlen(s) + 1 : 0;
    if (n > 65535) {
        return -1;
    }
    if (put(m, n, 2) < 0) {
        return -1;
    }
    nw_buffer_bytes(m->owner->out, s, n);
    return m->owner->out->failed ? -1 : (int)n + 2;
}

#define READER(name, type, bytes) \
    int name(snapshot_module_t *m, type *out) \
    { \
        uint64_t v; \
        if (get(m, &v, bytes) < 0) { \
            return -1; \
        } \
        *out = (type)v; \
        return 0; \
    }

READER(snapshot_module_read_byte, uint8_t, 1)
READER(snapshot_module_read_word, uint16_t, 2)
READER(snapshot_module_read_dword, uint32_t, 4)
READER(snapshot_module_read_qword, uint64_t, 8)
READER(snapshot_module_read_byte_into_int, int, 1)
READER(snapshot_module_read_byte_into_uint, unsigned int, 1)
READER(snapshot_module_read_word_into_int, int, 2)
READER(snapshot_module_read_word_into_uint, unsigned int, 2)
READER(snapshot_module_read_dword_into_ulong, unsigned long, 4)
READER(snapshot_module_read_dword_into_int, int, 4)
READER(snapshot_module_read_dword_into_uint, unsigned int, 4)
READER(snapshot_module_read_qword_into_int64, int64_t, 8)

int snapshot_module_read_double(snapshot_module_t *m, double *out)
{
    uint64_t v;
    if (get(m, &v, 8) < 0) {
        return -1;
    }
    memcpy(out, &v, 8);
    return 0;
}

int snapshot_module_read_byte_array(snapshot_module_t *m, uint8_t *out, unsigned int n)
{
    if (m->write || m->end - m->position < n) {
        error_code = SNAPSHOT_READ_OUT_OF_BOUNDS_ERROR;
        m->failed = true;
        return -1;
    }
    if (n) {
        memcpy(out, m->owner->data + m->position, n);
    }
    m->position += n;
    return 0;
}

int snapshot_module_read_word_array(snapshot_module_t *m, uint16_t *out, unsigned int n)
{
    for (unsigned i = 0; i < n; i++) {
        if (snapshot_module_read_word(m, out + i) < 0) {
            return -1;
        }
    }
    return 0;
}

int snapshot_module_read_dword_array(snapshot_module_t *m, uint32_t *out, unsigned int n)
{
    for (unsigned i = 0; i < n; i++) {
        if (snapshot_module_read_dword(m, out + i) < 0) {
            return -1;
        }
    }
    return 0;
}

int snapshot_module_read_string(snapshot_module_t *m, char **s)
{
    uint16_t n;
    lib_free(*s);
    *s = NULL;
    if (snapshot_module_read_word(m, &n) < 0) {
        return -1;
    }
    if (n) {
        char *p = lib_malloc(n);
        if (snapshot_module_read_byte_array(m, (uint8_t *)p, n) < 0) {
            lib_free(p);
            return -1;
        }
        p[n - 1] = 0;
        *s = p;
    }
    return 0;
}

int snapshot_version_is_equal(uint8_t major, uint8_t minor, uint8_t a, uint8_t b)
{
    return major == a && minor == b;
}

int snapshot_version_is_bigger(uint8_t major, uint8_t minor, uint8_t a, uint8_t b)
{
    return major > a || (major == a && minor > b);
}

int snapshot_version_is_smaller(uint8_t major, uint8_t minor, uint8_t a, uint8_t b)
{
    return major < a || (major == a && minor < b);
}

int c64_snapshot_write(const char *name, int save_roms, int save_disks, int event_mode)
{
    return -1;
}

int c64_snapshot_read(const char *name, int event_mode)
{
    return -1;
}

bool nw_state_write(NWBuffer *out)
{
    snapshot_t s;
    memset(&s, 0, sizeof s);
    s.out = out;
    drive_cpu_execute_all(maincpu_clk);
    return nw_machine_write(&s) >= 0
        && maincpu_snapshot_write_module(&s) >= 0
        && c64_snapshot_write_module(&s, 0) >= 0
        && ciacore_snapshot_write_module(machine_context.cia1, &s) >= 0
        && ciacore_snapshot_write_module(machine_context.cia2, &s) >= 0
        && sid_snapshot_write_module(&s) >= 0
        && drive_snapshot_write_module(&s, 0, 0) >= 0
        && fsdrive_snapshot_write_module(&s) >= 0
        && vicii_snapshot_write_module(&s) >= 0
        && c64_glue_snapshot_write_module(&s) >= 0
        && memhacks_snapshot_write_modules(&s) >= 0
        && tapeport_snapshot_write_module(&s, 0) >= 0
        && joyport_snapshot_write_module(&s, JOYPORT_1) >= 0
        && joyport_snapshot_write_module(&s, JOYPORT_2) >= 0
        && userport_snapshot_write_module(&s) >= 0
        && nw_extra_write(&s) >= 0
        && !out->failed;
}

bool nw_state_check(const uint8_t *data, size_t size)
{
    size_t at = 0;
    unsigned count = 0;
    while (at < size) {
        size_t length;
        if (size - at < ENTRY) {
            return false;
        }
        length = get32(data + at + 18);
        if (length > size - at - ENTRY) {
            return false;
        }
        at += ENTRY + length;
        count++;
    }
    return count > 0;
}

static int step(int result, const char *name)
{
    if (result < 0) {
        nw_say("state: %s", name);
    }
    return result;
}

bool nw_state_read(const uint8_t *data, size_t size)
{
    snapshot_t s;
    memset(&s, 0, sizeof s);
    s.data = data;
    s.size = size;
    if (step(nw_machine_read(&s), "machine") < 0) {
        return false;
    }
    vicii_snapshot_prepare();
    joyport_clear_devices();
    if (step(maincpu_snapshot_read_module(&s), "cpu") < 0
        || step(c64_snapshot_read_module(&s), "memory") < 0
        || step(ciacore_snapshot_read_module(machine_context.cia1, &s), "cia1") < 0
        || step(ciacore_snapshot_read_module(machine_context.cia2, &s), "cia2") < 0
        || step(sid_snapshot_read_module(&s), "sid") < 0
        || step(drive_snapshot_read_module(&s), "drive") < 0
        || step(fsdrive_snapshot_read_module(&s), "fsdrive") < 0
        || step(vicii_snapshot_read_module(&s), "video") < 0
        || step(c64_glue_snapshot_read_module(&s), "glue") < 0
        || step(memhacks_snapshot_read_modules(&s), "memhacks") < 0
        || step(tapeport_snapshot_read_module(&s), "tape") < 0
        || step(joyport_snapshot_read_module(&s, JOYPORT_1), "port1") < 0
        || step(joyport_snapshot_read_module(&s, JOYPORT_2), "port2") < 0
        || step(userport_snapshot_read_module(&s), "userport") < 0
        || step(nw_extra_read(&s), "extra") < 0) {
        return false;
    }
    maincpu_resync_limits();
    return true;
}
