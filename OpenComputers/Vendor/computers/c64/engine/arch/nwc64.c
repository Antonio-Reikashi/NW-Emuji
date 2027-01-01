// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vice.h"

#include <dirent.h>
#include <mach-o/getsect.h>
#include <mach-o/loader.h>
#include <strings.h>
#include <sys/stat.h>

#include "attach.h"
#include "c64.h"
#include "c64cart.h"
#include "c64model.h"
#include "cartridge.h"
#include "datasette.h"
#include "diskimage.h"
#include "drive.h"
#include "drivecpu.h"
#include "drivetypes.h"
#include "gcr.h"
#include "init.h"
#include "interrupt.h"
#include "joyport.h"
#include "keyboard.h"
#include "lib.h"
#include "log.h"
#include "machine-bus.h"
#include "machine-drive.h"
#include "machine-video.h"
#include "machine.h"
#include "maincpu.h"
#include "mem.h"
#include "monitor.h"
#include "palette.h"
#include "ram.h"
#include "resources.h"
#include "romset.h"
#include "sha1.h"
#include "sid.h"
#include "snapshot.h"
#include "sound.h"
#include "sysfile.h"
#include "tape.h"
#include "tapeport.h"
#include "uiapi.h"
#include "vdrive.h"
#include "vsync.h"

#include "NWComputer.h"
#include "nwcore.h"
#include "nwstate.h"

#define KEEP __attribute__((section("__DATA,__nwc64_keep")))
#define STATE_VERSION 1
#define HEADER 64
#define MAX_MEDIA 24
#define MEDIA_LIMIT ((size_t)24 << 20)
#define WARP 8

extern const struct mach_header_64 __dso_handle;

enum { NONE, D64, D71, D81, G64, G71, P64, T64, TAP, PRG, P00, CRT };
enum { DONE, BOOT, TYPE, SETTLE, WORK, FINISH };

typedef struct Medium {
    char path[1024];
    uint8_t hash[20];
    uint8_t *data;
    size_t size;
    int kind;
} Medium;

typedef struct Auto {
    int phase;
    int timer;
    int calm;
    int outside;
    int typed;
    char text[32];
    int second;
    int quiet;
    int idle;
    int motor;
    uint32_t release;
} Auto;

typedef struct Machine {
    Medium media[MAX_MEDIA];
    unsigned count;
    int index;
    int disk;
    Auto run;
    char writable[1024];
    char model[16];
    bool fast;
    bool ntsc;
    bool started;
    bool dead;
    bool true_drive;
    int drive_type;
    int roms;
    uint8_t rows[8];
    bool restore;
    int freeze;
    uint8_t game[20];
    uint8_t rom_hash[20];
    NWBuffer saved;
    uint64_t saved_at;
    bool saved_ok;
    unsigned width, height, stride;
    unsigned dirty_wait;
    bool changed;
    double aspect;
} Machine;

KEEP static uint8_t *pristine = NULL;
KEEP static size_t pristine_size = 0;
KEEP static bool busy_now = false;
KEEP static char last_error[256] = { 0 };

static Machine machine;

enum { ROM1541 = 1, ROM1541II = 2, ROM1571 = 4, ROM1581 = 8 };

static uint8_t *section(const char *name, size_t *size)
{
    unsigned long n = 0;
    uint8_t *p = getsectiondata(&__dso_handle, "__DATA", name, &n);
    *size = n;
    return p;
}

__attribute__((no_sanitize("address", "undefined"), noinline))
static void copy_raw(volatile uint8_t *to, const uint8_t *from, size_t size)
{
    size_t i = 0;
    for (; i + 8 <= size; i += 8) {
        *(volatile uint64_t *)(to + i) = from ? *(const uint64_t *)(from + i) : 0;
    }
    for (; i < size; i++) {
        to[i] = from ? from[i] : 0;
    }
}

static bool remember(void)
{
    size_t size;
    uint8_t *data;
    if (pristine) {
        return true;
    }
    data = section("__nwc64_data", &size);
    if (!data) {
        return false;
    }
    pristine = nw_host_alloc(size);
    if (!pristine) {
        return false;
    }
    copy_raw(pristine, data, size);
    pristine_size = size;
    return true;
}

static void forget(void)
{
    size_t size;
    uint8_t *p;
    nw_files_close();
    nw_arena_end();
    p = section("__nwc64_data", &size);
    if (p && size == pristine_size) {
        copy_raw(p, pristine, size);
    }
    p = section("__nwc64_bss", &size);
    if (p) {
        copy_raw(p, NULL, size);
    }
}

static void fail_text(const char *text)
{
    snprintf(last_error, sizeof last_error, "%s", text);
}

static const char *extension_of(const char *path)
{
    const char *dot = strrchr(path, '.');
    const char *slash = strrchr(path, '/');
    return dot && (!slash || dot > slash) ? dot + 1 : "";
}

static bool starts(const uint8_t *p, size_t n, const char *text)
{
    size_t k = strlen(text);
    return n >= k && !memcmp(p, text, k);
}

static int disk_by_size(uint64_t size)
{
    static const uint32_t d64[] = { 174848, 175531, 196608, 197376, 205312, 206114 };
    static const uint32_t d71[] = { 349696, 351062 };
    static const uint32_t d81[] = { 819200, 822400, 829440, 832680, 839680, 842960 };
    for (unsigned i = 0; i < 6; i++) {
        if (size == d64[i]) {
            return D64;
        }
        if (size == d81[i]) {
            return D81;
        }
    }
    return size == d71[0] || size == d71[1] ? D71 : NONE;
}

static int signature(const uint8_t *p, size_t n)
{
    if (starts(p, n, "GCR-1541")) {
        return G64;
    }
    if (starts(p, n, "GCR-1571")) {
        return G71;
    }
    if (starts(p, n, "P64-1541")) {
        return P64;
    }
    if (starts(p, n, "C64 CARTRIDGE   ")) {
        return CRT;
    }
    if (starts(p, n, "C64-TAPE-RAW")) {
        return TAP;
    }
    if (starts(p, n, "C64File") && n > 7 && !p[7]) {
        return P00;
    }
    if (starts(p, n, "C64S tape") || starts(p, n, "C64 tape")) {
        return T64;
    }
    return NONE;
}

static bool is_ext(const char *a, const char *b)
{
    return a && !strcasecmp(a[0] == '.' ? a + 1 : a, b);
}

static int kind_of(const uint8_t *p, size_t n, uint64_t size, const char *ext)
{
    int k = signature(p, n);
    if (k) {
        return k;
    }
    if (is_ext(ext, "prg") && size > 2 && size <= 65538) {
        return PRG;
    }
    return disk_by_size(size);
}

static bool listing(const uint8_t *p, size_t n)
{
    size_t i = 0;
    unsigned names = 0;
    if (n > 65536) {
        n = 65536;
    }
    while (i < n) {
        size_t a = i;
        while (i < n && p[i] != '\n' && p[i] != '\r') {
            if (p[i] < 32 && p[i] != '\t') {
                return false;
            }
            i++;
        }
        if (i > a && p[a] != '#') {
            names++;
        }
        i++;
    }
    return names > 0;
}

static int probe(const uint8_t *head, size_t n, uint64_t size, const char *ext)
{
    int k;
    if (!head || !n) {
        return 0;
    }
    k = signature(head, n);
    if (k) {
        return k == P00 ? 90 : 98;
    }
    k = disk_by_size(size);
    if (k == D64 || k == D71) {
        if (is_ext(ext, "d64") || is_ext(ext, "d71")) {
            return 92;
        }
        return 45;
    }
    if (k == D81) {
        return is_ext(ext, "d81") ? 85 : 15;
    }
    if (is_ext(ext, "prg") && size > 2 && size <= 65538 && n >= 2) {
        unsigned at = head[0] | (unsigned)head[1] << 8;
        if (at == 0x0801) {
            return 85;
        }
        return at >= 0x0200 && at + size - 2 <= 0x10000 ? 55 : 0;
    }
    if (is_ext(ext, "m3u") && listing(head, n)) {
        char low[4096];
        size_t m = n < sizeof low - 1 ? n : sizeof low - 1;
        for (size_t i = 0; i < m; i++) {
            low[i] = (char)(head[i] >= 'A' && head[i] <= 'Z' ? head[i] + 32 : head[i] ? head[i] : ' ');
        }
        low[m] = 0;
        if (strstr(low, ".d64") || strstr(low, ".g64") || strstr(low, ".d71") || strstr(low, ".d81")
            || strstr(low, ".t64") || strstr(low, ".prg") || strstr(low, ".crt") || strstr(low, ".p64")) {
            return 90;
        }
    }
    return 0;
}

static void hash_bytes(const uint8_t *data, size_t size, uint8_t out[20])
{
    SHA1_CTX c;
    SHA1Init(&c);
    while (size) {
        uint32_t n = size > 1u << 20 ? 1u << 20 : (uint32_t)size;
        SHA1Update(&c, data, n);
        data += n;
        size -= n;
    }
    SHA1Final(out, &c);
}

static int medium_open(Medium *m)
{
    bool big = false;
    uint8_t *raw;
    if (m->data) {
        return NWC_OK;
    }
    raw = nw_host_read(m->path, MEDIA_LIMIT, &m->size, &big);
    if (!raw) {
        fail_text(m->path);
        return big ? NWC_UNSUPPORTED : NWC_MISSING;
    }
    m->kind = kind_of(raw, m->size, m->size, extension_of(m->path));
    if (m->kind) {
        m->data = lib_malloc(m->size + 1);
        memcpy(m->data, raw, m->size);
        hash_bytes(raw, m->size, m->hash);
    }
    nw_host_free(raw);
    if (!m->kind) {
        fail_text(m->path);
        return NWC_UNSUPPORTED;
    }
    return NWC_OK;
}

static void medium_close(Medium *m)
{
    lib_free(m->data);
    m->data = NULL;
}

static int media_list(const char *path)
{
    size_t size;
    bool big;
    uint8_t *raw;
    char folder[1024];
    char *slash;
    if (strlen(path) >= sizeof machine.media[0].path) {
        fail_text(path);
        return NWC_UNSUPPORTED;
    }
    if (strcasecmp(extension_of(path), "m3u") && strcasecmp(extension_of(path), "m3u8")) {
        strcpy(machine.media[0].path, path);
        machine.count = 1;
        return NWC_OK;
    }
    raw = nw_host_read(path, 1u << 20, &size, &big);
    if (!raw) {
        fail_text(path);
        return big ? NWC_UNSUPPORTED : NWC_MISSING;
    }
    strcpy(folder, path);
    slash = strrchr(folder, '/');
    if (slash) {
        slash[1] = 0;
    } else {
        folder[0] = 0;
    }
    for (size_t i = 0; i < size && machine.count < MAX_MEDIA;) {
        char line[1024];
        size_t n = 0;
        while (i < size && raw[i] != '\n' && raw[i] != '\r') {
            if (n < sizeof line - 1) {
                line[n++] = (char)raw[i];
            }
            i++;
        }
        i++;
        while (n && (line[n - 1] == ' ' || line[n - 1] == '\t')) {
            n--;
        }
        line[n] = 0;
        if (n > 3 && !memcmp(line, "\xef\xbb\xbf", 3)) {
            memmove(line, line + 3, n - 2);
        }
        if (line[0] && line[0] != '#') {
            char *out = machine.media[machine.count].path;
            char *bar = strrchr(line, '|');
            if (bar) {
                *bar = 0;
            }
            if (snprintf(out, sizeof machine.media[0].path, "%s%s", line[0] == '/' ? "" : folder, line)
                < (int)sizeof machine.media[0].path) {
                machine.count++;
            }
        }
    }
    nw_host_free(raw);
    if (!machine.count) {
        fail_text(path);
        return NWC_DAMAGED;
    }
    return NWC_OK;
}

typedef struct Rom {
    const char *target;
    size_t size;
    int bit;
    const char *names[8];
} Rom;

static const Rom roms[] = {
    { "/rom/kernal", 8192, 0, { "kernal-901227-03.bin", "901227-03.bin", "kernal.901227-03.bin", "kernal", "kernal.rom", "kernal.bin", "kernal_generic.rom" } },
    { "/rom/basic", 8192, 0, { "basic-901226-01.bin", "901226-01.bin", "basic.901226-01.bin", "basic", "basic.rom", "basic.bin", "basic_generic.rom" } },
    { "/rom/chargen", 4096, 0, { "chargen-901225-01.bin", "901225-01.bin", "characters.901225-01.bin", "chargen", "chargen.rom", "chargen.bin", "chargen_openroms.rom" } },
    { "/rom/dos1541", 16384, ROM1541, { "dos1541-325302-01+901229-05.bin", "dos1541", "dos1541.rom", "dos1541.bin", "1541.rom" } },
    { "/rom/dos1541", 16384, ROM1541, { "dos1541ii-251968-03.bin", "251968-03.bin", "1541-ii.251968-03.bin", "dos1541ii", "d1541II", "1541-ii.rom" } },
    { "/rom/dos1571", 32768, ROM1571, { "dos1571-310654-05.bin", "310654-05.bin", "1571-rom.310654-05.bin", "dos1571", "dos1571.rom", "1571.rom" } },
    { "/rom/dos1581", 32768, ROM1581, { "dos1581-318045-02.bin", "318045-02.bin", "1581-rom.318045-02.bin", "dos1581", "dos1581.rom", "1581.rom" } }
};

static uint8_t *find_rom(const char *folder, const Rom *rom)
{
    for (unsigned i = 0; i < 8 && rom->names[i]; i++) {
        DIR *d = opendir(folder);
        struct dirent *e;
        uint8_t *found = NULL;
        while (d && !found && (e = readdir(d))) {
            char path[1200];
            size_t size;
            if (strcasecmp(e->d_name, rom->names[i])
                || snprintf(path, sizeof path, "%s/%s", folder, e->d_name) >= (int)sizeof path) {
                continue;
            }
            found = nw_host_read(path, 65536, &size, NULL);
            if (found && size == rom->size + 2) {
                memmove(found, found + 2, rom->size);
            } else if (found && size != rom->size) {
                nw_host_free(found);
                found = NULL;
            }
        }
        if (d) {
            closedir(d);
        }
        if (found) {
            return found;
        }
    }
    return NULL;
}

static bool load_roms(const char *folder)
{
    uint8_t digest[20 * 3];
    memset(digest, 0, sizeof digest);
    for (unsigned i = 0; i < sizeof roms / sizeof roms[0]; i++) {
        uint8_t *p;
        if (nw_file_find(roms[i].target)) {
            continue;
        }
        p = folder ? find_rom(folder, &roms[i]) : NULL;
        if (p) {
            nw_file_make(roms[i].target, p, roms[i].size, false);
            if (i < 3) {
                hash_bytes(p, roms[i].size, digest + i * 20);
            }
            machine.roms |= roms[i].bit;
            nw_host_free(p);
        } else if (i < 3) {
            fail_text(roms[i].names[0]);
            return false;
        }
    }
    hash_bytes(digest, sizeof digest, machine.rom_hash);
    return true;
}

static bool boot(void)
{
    lib_init();
    maincpu_early_init();
    machine_setup_context();
    drive_setup_context();
    machine_early_init();
    if (sysfile_init(machine_get_name()) || resources_init(machine_get_name()) || sysfile_resources_init() < 0
        || romset_resources_init() < 0 || ui_resources_init() < 0 || maincpu_resources_init() < 0
        || machine_common_resources_init() < 0 || vsync_resources_init() < 0 || sound_resources_init() < 0
        || machine_video_resources_init() < 0 || machine_resources_init() < 0
        || ram_resources_init() < 0 || monitor_resources_init() < 0) {
        return false;
    }
    resources_set_defaults();
    resources_set_int("Drive8Type", 0);
    resources_set_int("RAMInitRandomChance", 0);
    resources_set_int("RAMInitStartRandom", 0);
    resources_set_int("DatasetteTapeWobbleAmplitude", 0);
    resources_set_int("DatasetteTapeAzimuthError", 0);
    resources_set_int("Drive8WobbleAmplitude", 0);
    resources_set_int("SidEngine", SID_ENGINE_RESID);
    resources_set_int("SidResidSampling", NW_SAMPLING);
    romset_init();
    palette_init();
    drive_cpu_early_init_all();
    machine_bus_init();
    machine_maincpu_init();
    if (machine_init() < 0) {
        return false;
    }
    vdrive_init();
    resources_set_int("FileSystemDevice8", 1);
    resources_set_int("FileSystemDevice8", 0);
    for (int i = 9; i < 12; i++) {
        resources_set_int_sprintf("Drive%dType", 0, i);
        resources_set_int_sprintf("BusDevice%d", 0, i);
    }
    resources_set_int("JoyPort1Device", JOYPORT_ID_JOYSTICK);
    resources_set_int("JoyPort2Device", JOYPORT_ID_JOYSTICK);
    return true;
}

static void set_model(void)
{
    bool newer = !strcmp(machine.model, "c64c");
    if (machine.ntsc) {
        c64model_set(newer ? C64MODEL_C64C_NTSC : C64MODEL_C64_NTSC);
    } else {
        c64model_set(newer ? C64MODEL_C64C_PAL : C64MODEL_C64_PAL);
    }
}

static bool is_disk(int kind)
{
    return kind >= D64 && kind <= P64;
}

static const char *name_of(int kind)
{
    static const char *const names[] = { "", "d64", "d71", "d81", "g64", "g71", "p64", "t64", "tap", "prg", "p00", "crt" };
    return names[kind];
}

static int drive_for(int kind, const char **missing)
{
    *missing = NULL;
    switch (kind) {
        case D64:
        case G64:
        case P64:
            if (machine.roms & ROM1541) {
                return DRIVE_TYPE_1541;
            }
            if (machine.roms & ROM1571) {
                return DRIVE_TYPE_1571;
            }
            *missing = roms[3].names[0];
            break;
        case D71:
        case G71:
            if (machine.roms & ROM1571) {
                return DRIVE_TYPE_1571;
            }
            *missing = roms[5].names[0];
            break;
        case D81:
            if (machine.roms & ROM1581) {
                return DRIVE_TYPE_1581;
            }
            *missing = roms[6].names[0];
            break;
        default:
            break;
    }
    return 0;
}

static void set_drive(int type)
{
    if (type) {
        resources_set_int("BusDevice8", 0);
        if (type != machine.drive_type) {
            resources_set_int("Drive8Type", type);
        }
        resources_set_int("Drive8TrueEmulation", 1);
    } else {
        resources_set_int("Drive8TrueEmulation", 0);
        resources_set_int("Drive8Type", DRIVE_TYPE_1541);
        resources_set_int("BusDevice8", 1);
    }
    machine.drive_type = type;
    machine.true_drive = type != 0;
}

static void save_path(const Medium *m, char *out, size_t size)
{
    char text[41];
    for (int i = 0; i < 20; i++) {
        snprintf(text + i * 2, 3, "%02x", m->hash[i]);
    }
    if (!machine.writable[0] || snprintf(out, size, "%s/%s.%s", machine.writable, text, name_of(m->kind)) >= (int)size) {
        out[0] = 0;
    }
}

static NWFile *disk_file(void)
{
    char name[32];
    if (machine.disk < 0) {
        return NULL;
    }
    snprintf(name, sizeof name, "/disk.%s", name_of(machine.media[machine.disk].kind));
    return nw_file_find(name);
}

static void persist(void)
{
    char path[1200];
    NWFile *f = disk_file();
    if (!f) {
        return;
    }
    drive_gcr_data_writeback_all();
    if (!f->dirty) {
        return;
    }
    save_path(&machine.media[machine.disk], path, sizeof path);
    if (!path[0] || nw_host_write(path, f->data, f->size)) {
        f->dirty = false;
    }
}

static void eject(void)
{
    NWFile *f = disk_file();
    if (!f) {
        return;
    }
    persist();
    file_system_detach_disk(8, 0);
    nw_file_drop(f);
    machine.disk = -1;
    machine.changed = false;
}

static int attach_disk(int index, const uint8_t *content, size_t size)
{
    char name[32];
    char path[1200];
    uint8_t *kept = NULL;
    Medium *m = &machine.media[index];
    snprintf(name, sizeof name, "/disk.%s", name_of(m->kind));
    if (!content) {
        content = m->data;
        size = m->size;
        save_path(m, path, sizeof path);
        if (path[0]) {
            size_t n;
            kept = nw_host_read(path, m->size + (1u << 20), &n, NULL);
            if (kept && n >= m->size && kind_of(kept, n, n, name_of(m->kind)) == m->kind) {
                content = kept;
                size = n;
            }
        }
    }
    if (!nw_file_make(name, content, size, true)) {
        nw_host_free(kept);
        return NWC_UNSUPPORTED;
    }
    machine.changed = kept && (size != m->size || memcmp(content, m->data, size));
    if (file_system_attach_disk(8, 0, name) < 0) {
        nw_file_drop(nw_file_find(name));
        if (kept) {
            nw_host_free(kept);
            return attach_disk(index, m->data, m->size);
        }
        fail_text(m->path);
        return NWC_DAMAGED;
    }
    nw_host_free(kept);
    machine.disk = index;
    return NWC_OK;
}

static int use_disk(int index)
{
    const char *missing;
    int type = drive_for(machine.media[index].kind, &missing);
    if (!type && machine.media[index].kind >= G64) {
        fail_text(missing);
        return NWC_NEEDS_ROM;
    }
    if (missing) {
        fail_text(missing);
    }
    eject();
    if (type != machine.drive_type || !type) {
        set_drive(type);
    }
    return attach_disk(index, NULL, 0);
}

static int use_tape(int index)
{
    Medium *m = &machine.media[index];
    char name[32];
    tape_image_detach(1);
    snprintf(name, sizeof name, "/tape.%s", name_of(m->kind));
    if (!nw_file_make(name, m->data, m->size, false) || tape_image_attach(1, name) < 0) {
        fail_text(m->path);
        return NWC_DAMAGED;
    }
    return NWC_OK;
}

static uint32_t le16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const uint8_t *p) { return le16(p) | le16(p + 2) << 16; }

static bool program(const Medium *m, const uint8_t **data, size_t *size, unsigned *at)
{
    if (m->kind == PRG && m->size > 2) {
        *at = le16(m->data);
        *data = m->data + 2;
        *size = m->size - 2;
        return true;
    }
    if (m->kind == P00 && m->size > 28) {
        *at = le16(m->data + 26);
        *data = m->data + 28;
        *size = m->size - 28;
        return true;
    }
    if (m->kind == T64 && m->size > 96) {
        unsigned total = le16(m->data + 34);
        if (total > 256) {
            total = 256;
        }
        if (!total) {
            total = 1;
        }
        for (unsigned i = 0; i < total && 64 + (i + 1) * 32 <= m->size; i++) {
            const uint8_t *e = m->data + 64 + i * 32;
            uint32_t from = le32(e + 8);
            uint32_t start = le16(e + 2);
            uint32_t end = le16(e + 4);
            uint32_t next = (uint32_t)m->size;
            size_t n;
            if (!e[0] || from >= m->size || from < 64) {
                continue;
            }
            for (unsigned j = 0; j < total && 64 + (j + 1) * 32 <= m->size; j++) {
                uint32_t other = le32(m->data + 64 + j * 32 + 8);
                if (m->data[64 + j * 32] && other > from && other < next) {
                    next = other;
                }
            }
            n = end > start ? end - start : 0;
            if (!n || n > next - from || end == 0xc3c6) {
                n = next - from;
            }
            *at = start;
            *data = m->data + from;
            *size = n;
            return true;
        }
    }
    return false;
}

static void inject(void)
{
    const uint8_t *data;
    size_t size;
    unsigned at;
    machine.run.text[0] = 0;
    if (machine.index < 0 || !program(&machine.media[machine.index], &data, &size, &at)) {
        return;
    }
    if (at + size > 0x10000) {
        size = 0x10000 - at;
    }
    for (size_t i = 0; i < size; i++) {
        mem_ram[at + i] = data[i];
    }
    at += (unsigned)size;
    mem_ram[0x2d] = mem_ram[0x2f] = mem_ram[0x31] = mem_ram[0xae] = (uint8_t)at;
    mem_ram[0x2e] = mem_ram[0x30] = mem_ram[0x32] = mem_ram[0xaf] = (uint8_t)(at >> 8);
    at -= (unsigned)size;
    if (at <= 0x0801 && at + size > 0x0803) {
        strcpy(machine.run.text, "RUN\r");
    } else {
        snprintf(machine.run.text, sizeof machine.run.text, "SYS%u\r", at);
    }
}

static void auto_begin(void)
{
    int kind = machine.index >= 0 ? machine.media[machine.index].kind : NONE;
    memset(&machine.run, 0, sizeof machine.run);
    machine.run.idle = 1000;
    if (kind != NONE && kind != CRT) {
        machine.run.phase = BOOT;
    }
}

static bool prompt(void)
{
    static const uint8_t ready[6] = { 18, 5, 1, 4, 25, 46 };
    unsigned pc = maincpu_regs.pc;
    unsigned line = mem_ram[0xd1] | (unsigned)mem_ram[0xd2] << 8;
    bool seen = line >= 40 && line < 0xffc0 && mem_ram[0xd3] == 0 && !memcmp(mem_ram + line - 40, ready, 6);
    if (seen && mem_ram[0xcc] == 0 && mem_ram[0xc6] == 0 && pc >= 0xa000 && machine.run.timer > 2) {
        machine.run.calm++;
    } else {
        machine.run.calm = 0;
    }
    return machine.run.calm >= 6;
}

static void auto_next(int phase)
{
    machine.run.phase = phase;
    machine.run.timer = 0;
    machine.run.calm = 0;
    machine.run.outside = 0;
    machine.run.typed = 0;
}

static void auto_step(void)
{
    Auto *a = &machine.run;
    int kind = machine.index >= 0 ? machine.media[machine.index].kind : NONE;
    unsigned pc = maincpu_regs.pc;
    if (a->phase == DONE) {
        return;
    }
    a->timer++;
    switch (a->phase) {
        case BOOT:
            if (prompt()) {
                if (is_disk(kind)) {
                    strcpy(a->text, "LOAD\"*\",8,1\r");
                    a->second = 1;
                } else if (kind == TAP) {
                    strcpy(a->text, "LOAD\"\",1\r");
                    a->second = 1;
                } else {
                    inject();
                    a->second = 0;
                }
                auto_next(a->text[0] ? TYPE : DONE);
            } else if (a->timer > 1500) {
                auto_next(DONE);
            }
            break;
        case TYPE:
            if (mem_ram[0xc6] == 0) {
                int n = (int)strlen(a->text + a->typed);
                if (n > 10) {
                    n = 10;
                }
                if (!n) {
                    if (a->second && kind == TAP) {
                        datasette_control(TAPEPORT_PORT_1, DATASETTE_CONTROL_START);
                    }
                    auto_next(a->second ? WORK : FINISH);
                    break;
                }
                memcpy(mem_ram + 0x277, a->text + a->typed, (size_t)n);
                mem_ram[0xc6] = (uint8_t)n;
                a->typed += n;
            } else if (a->timer > 500) {
                auto_next(DONE);
            }
            break;
        case WORK:
            if (a->timer > 20 && prompt()) {
                strcpy(a->text, "RUN\r");
                a->second = 0;
                auto_next(TYPE);
                break;
            }
            if ((pc >= 0x0200 && pc < 0xa000) || (pc >= 0xc000 && pc < 0xd000)) {
                a->outside++;
            } else {
                a->outside = 0;
            }
            if (a->outside > 10 || a->timer > 60000) {
                auto_next(DONE);
            }
            break;
        case FINISH:
            if (a->timer > 3) {
                auto_next(DONE);
            }
            break;
        default:
            break;
    }
}

static bool motor_on(void)
{
    if (nw_tape_motor && nw_file_find("/tape.tap")) {
        return true;
    }
    if (machine.true_drive && machine.disk >= 0) {
        diskunit_context_t *u = diskunit_context[0];
        if (u->enable && u->drives[0]) {
            if (u->type == DRIVE_TYPE_1581) {
                return nw_disk_led != 0;
            }
            return (u->drives[0]->byte_ready_active & BRA_MOTOR_ON) != 0;
        }
    }
    return false;
}

static bool hurry(void)
{
    Auto *a = &machine.run;
    if (!machine.fast) {
        return false;
    }
    if (a->phase != DONE) {
        return true;
    }
    return a->motor && a->quiet > 25 && a->idle > 100;
}

static void one_frame(void)
{
    const int16_t *p;
    size_t before, n;
    int low = 32767, high = -32768;
    nw_keys_apply(machine.rows, machine.restore);
    if (machine.freeze) {
        machine.freeze = 0;
        cartridge_trigger_freeze();
    }
    nw_frame_done = 0;
    maincpu_mainloop();
    before = nw_sound_ready();
    nw_sound_frame();
    n = nw_sound_ready();
    p = nw_sound_peek();
    if (before > n) {
        before = 0;
    }
    for (size_t i = before; i < n; i++) {
        low = p[i] < low ? p[i] : low;
        high = p[i] > high ? p[i] : high;
    }
    if (high - low > 200) {
        machine.run.quiet = 0;
    } else if (machine.run.quiet < 10000) {
        machine.run.quiet++;
    }
    if (machine.run.idle < 10000) {
        machine.run.idle++;
    }
    machine.run.motor = motor_on();
    auto_step();
    machine.started = true;
    if (machine.run.motor) {
        machine.dirty_wait = 0;
    } else if (++machine.dirty_wait == 60) {
        persist();
    }
}

static void frame(void *context, bool draw)
{
    if (context != &machine || machine.dead) {
        return;
    }
    if (setjmp(*nw_guard_buffer())) {
        machine.dead = true;
        fail_text("engine stopped");
        return;
    }
    machine.saved_ok = false;
    one_frame();
    for (int i = 1; i < WARP && hurry(); i++) {
        nw_sound_drop(0);
        one_frame();
    }
    if (draw) {
        nw_video_convert(&machine.width, &machine.height, &machine.stride);
    }
    nw_guard_leave();
}

static const uint32_t *pixels(void *context, unsigned *width, unsigned *height, unsigned *stride)
{
    const uint32_t *p = nw_video_convert(&machine.width, &machine.height, &machine.stride);
    if (width) {
        *width = machine.width;
    }
    if (height) {
        *height = machine.height;
    }
    if (stride) {
        *stride = machine.stride;
    }
    return p;
}

static double aspect(void *context)
{
    double pixel = machine.ntsc ? 0.75 : 0.93650794;
    if (!machine.width || !machine.height) {
        return 4.0 / 3.0;
    }
    return pixel * machine.width / machine.height;
}

static double rate(void *context)
{
    return vsync_get_refresh_frequency();
}

static size_t audio(void *context, int16_t *stereo, size_t frames)
{
    if (context != &machine || !stereo) {
        return 0;
    }
    return nw_sound_take(stereo, frames);
}

static void joystick(void *context, unsigned port, uint32_t mask)
{
    if (port < 2 && nw_joy_get(port) != mask) {
        machine.run.idle = 0;
        nw_joy_apply(port, mask);
    }
}

typedef struct Key {
    const char *id;
    uint8_t row;
    uint8_t column;
    uint8_t shift;
} Key;

static const Key matrix[] = {
    { "del", 0, 0, 0 }, { "return", 0, 1, 0 }, { "crsrright", 0, 2, 0 }, { "f7", 0, 3, 0 },
    { "f1", 0, 4, 0 }, { "f3", 0, 5, 0 }, { "f5", 0, 6, 0 }, { "crsrdown", 0, 7, 0 },
    { "3", 1, 0, 0 }, { "w", 1, 1, 0 }, { "a", 1, 2, 0 }, { "4", 1, 3, 0 },
    { "z", 1, 4, 0 }, { "s", 1, 5, 0 }, { "e", 1, 6, 0 }, { "lshift", 1, 7, 0 },
    { "5", 2, 0, 0 }, { "r", 2, 1, 0 }, { "d", 2, 2, 0 }, { "6", 2, 3, 0 },
    { "c", 2, 4, 0 }, { "f", 2, 5, 0 }, { "t", 2, 6, 0 }, { "x", 2, 7, 0 },
    { "7", 3, 0, 0 }, { "y", 3, 1, 0 }, { "g", 3, 2, 0 }, { "8", 3, 3, 0 },
    { "b", 3, 4, 0 }, { "h", 3, 5, 0 }, { "u", 3, 6, 0 }, { "v", 3, 7, 0 },
    { "9", 4, 0, 0 }, { "i", 4, 1, 0 }, { "j", 4, 2, 0 }, { "0", 4, 3, 0 },
    { "m", 4, 4, 0 }, { "k", 4, 5, 0 }, { "o", 4, 6, 0 }, { "n", 4, 7, 0 },
    { "plus", 5, 0, 0 }, { "p", 5, 1, 0 }, { "l", 5, 2, 0 }, { "minus", 5, 3, 0 },
    { "period", 5, 4, 0 }, { "colon", 5, 5, 0 }, { "at", 5, 6, 0 }, { "comma", 5, 7, 0 },
    { "pound", 6, 0, 0 }, { "asterisk", 6, 1, 0 }, { "semicolon", 6, 2, 0 }, { "home", 6, 3, 0 },
    { "rshift", 6, 4, 0 }, { "equals", 6, 5, 0 }, { "arrowup", 6, 6, 0 }, { "slash", 6, 7, 0 },
    { "1", 7, 0, 0 }, { "arrowleft", 7, 1, 0 }, { "ctrl", 7, 2, 0 }, { "2", 7, 3, 0 },
    { "space", 7, 4, 0 }, { "commodore", 7, 5, 0 }, { "q", 7, 6, 0 }, { "runstop", 7, 7, 0 },
    { "down", 0, 7, 0 }, { "right", 0, 2, 0 }, { "up", 0, 7, 1 }, { "left", 0, 2, 1 },
    { "f2", 0, 4, 1 }, { "f4", 0, 5, 1 }, { "f6", 0, 6, 1 }, { "f8", 0, 3, 1 }, { "inst", 0, 0, 1 }
};

#define KEYS (sizeof matrix / sizeof matrix[0])
static bool held[KEYS + 1];

static void key(void *context, const char *id, bool down)
{
    if (!id) {
        return;
    }
    if (!strcmp(id, "restore")) {
        machine.restore = down;
        machine.run.idle = 0;
        return;
    }
    if (!strcmp(id, "freeze")) {
        machine.freeze = down;
        return;
    }
    for (size_t i = 0; i < KEYS; i++) {
        if (!strcmp(matrix[i].id, id)) {
            held[i] = down;
            machine.run.idle = 0;
            break;
        }
    }
    memset(machine.rows, 0, sizeof machine.rows);
    for (size_t i = 0; i < KEYS; i++) {
        if (held[i]) {
            machine.rows[matrix[i].row] |= (uint8_t)(1 << matrix[i].column);
            if (matrix[i].shift) {
                machine.rows[1] |= 0x80;
            }
        }
    }
}

static void mouse(void *context, int dx, int dy, uint32_t buttons)
{
}

static void reset(void *context, bool cold)
{
    if (machine.dead) {
        return;
    }
    if (setjmp(*nw_guard_buffer())) {
        machine.dead = true;
        return;
    }
    machine.saved_ok = false;
    if (cold) {
        persist();
        if (nw_file_find("/tape.tap")) {
            datasette_control(TAPEPORT_PORT_1, DATASETTE_CONTROL_STOP);
            datasette_control(TAPEPORT_PORT_1, DATASETTE_CONTROL_RESET);
        }
        if (machine.count && machine.disk >= 0 && machine.disk != machine.index) {
            use_disk(machine.index);
        }
        machine_trigger_reset(MACHINE_RESET_MODE_POWER_CYCLE);
        auto_begin();
    } else {
        machine_trigger_reset(MACHINE_RESET_MODE_RESET_CPU);
        memset(&machine.run, 0, sizeof machine.run);
    }
    nw_guard_leave();
}

static unsigned media_count(void *context)
{
    return machine.count;
}

static int insert(void *context, unsigned drive, const char *path)
{
    unsigned i;
    int result;
    static Medium spare;
    if (drive) {
        return NWC_UNSUPPORTED;
    }
    if (machine.dead) {
        return NWC_DAMAGED;
    }
    if (setjmp(*nw_guard_buffer())) {
        machine.dead = true;
        return NWC_DAMAGED;
    }
    machine.saved_ok = false;
    if (!path || !path[0]) {
        eject();
        nw_guard_leave();
        return NWC_OK;
    }
    for (i = 0; i < machine.count && strcmp(machine.media[i].path, path); i++) {
    }
    if (i == machine.count) {
        if (i >= MAX_MEDIA || strlen(path) >= sizeof spare.path) {
            nw_guard_leave();
            return NWC_UNSUPPORTED;
        }
        memset(&machine.media[i], 0, sizeof machine.media[i]);
        strcpy(machine.media[i].path, path);
    }
    result = medium_open(&machine.media[i]);
    if (result == NWC_OK) {
        if (is_disk(machine.media[i].kind)) {
            result = use_disk((int)i);
        } else if (machine.media[i].kind == TAP || machine.media[i].kind == T64) {
            result = use_tape((int)i);
        } else {
            result = NWC_UNSUPPORTED;
        }
    }
    if (result == NWC_OK && i == machine.count) {
        machine.count++;
    }
    nw_guard_leave();
    return result;
}

static bool busy(void *context)
{
    return machine.run.phase != DONE || machine.run.motor;
}

int nw_machine_write(snapshot_t *s)
{
    snapshot_module_t *m;
    NWFile *f = disk_file();
    int result = 0;
    drive_gcr_data_writeback_all();
    m = snapshot_module_create(s, "NWMACHINE", 1, 0);
    if (!m) {
        return -1;
    }
    SMW_STR(m, machine.model);
    SMW_B(m, machine.ntsc);
    SMW_W(m, (uint16_t)machine.drive_type);
    SMW_BA(m, machine.rom_hash, 20);
    SMW_DW(m, (uint32_t)(machine.disk + 1));
    SMW_STR(m, machine.disk >= 0 ? machine.media[machine.disk].path : "");
    SMW_BA(m, machine.disk >= 0 ? machine.media[machine.disk].hash : machine.game, 20);
    result = snapshot_module_close(m);
    if (result >= 0 && f) {
        Medium *o = &machine.media[machine.disk];
        uint32_t blocks = 0;
        m = snapshot_module_create(s, "NWDISK", 1, 0);
        if (!m) {
            return -1;
        }
        for (size_t at = 0; at < f->size; at += 256) {
            size_t n = f->size - at < 256 ? f->size - at : 256;
            blocks += at + n > o->size || memcmp(f->data + at, o->data + at, n) ? 1 : 0;
        }
        SMW_DW(m, (uint32_t)f->size);
        SMW_DW(m, blocks);
        SMW_B(m, f->dirty);
        for (size_t at = 0; at < f->size; at += 256) {
            size_t n = f->size - at < 256 ? f->size - at : 256;
            if (at + n > o->size || memcmp(f->data + at, o->data + at, n)) {
                uint8_t block[256] = { 0 };
                memcpy(block, f->data + at, n);
                SMW_DW(m, (uint32_t)at);
                SMW_BA(m, block, 256);
            }
        }
        result = snapshot_module_close(m);
        if (result >= 0 && blocks && machine.true_drive && diskunit_context[0]->drives[0]->GCR_image_loaded) {
            gcr_t *g = diskunit_context[0]->drives[0]->gcr;
            m = snapshot_module_create(s, "NWTRACKS", 1, 0);
            if (!m) {
                return -1;
            }
            SMW_DW(m, MAX_GCR_TRACKS);
            for (int i = 0; i < MAX_GCR_TRACKS; i++) {
                uint32_t n = g->tracks[i].data ? (uint32_t)g->tracks[i].size : 0;
                SMW_DW(m, n);
                SMW_BA(m, g->tracks[i].data, n);
            }
            result = snapshot_module_close(m);
        }
    }
    return result;
}

static int read_tracks(snapshot_t *s)
{
    uint8_t major, minor;
    uint32_t count;
    gcr_t *g = diskunit_context[0]->drives[0]->gcr;
    snapshot_module_t *m = snapshot_module_open(s, "NWTRACKS", &major, &minor);
    int result = 0;
    if (!m) {
        return 0;
    }
    if (major != 1 || SMR_DW(m, &count) < 0 || count > MAX_GCR_TRACKS || !g) {
        snapshot_module_close(m);
        return -1;
    }
    for (uint32_t i = 0; i < count && result >= 0; i++) {
        uint32_t n;
        if (SMR_DW(m, &n) < 0 || n > 65536) {
            result = -1;
        } else {
            lib_free(g->tracks[i].data);
            g->tracks[i].data = n ? lib_calloc(1, n) : NULL;
            g->tracks[i].size = (int)n;
            result = SMR_BA(m, g->tracks[i].data, n);
        }
    }
    snapshot_module_close(m);
    return result;
}

static int read_disk(snapshot_t *s, int index)
{
    uint8_t major, minor, dirty = 0;
    uint32_t size = 0, blocks = 0;
    uint8_t *content;
    int result = -1;
    Medium *o = &machine.media[index];
    snapshot_module_t *m = snapshot_module_open(s, "NWDISK", &major, &minor);
    if (!m) {
        return -1;
    }
    if (major != 1 || SMR_DW(m, &size) < 0 || SMR_DW(m, &blocks) < 0 || SMR_B(m, &dirty) < 0
        || size > MEDIA_LIMIT || size < o->size || blocks > size / 256 + 1) {
        snapshot_module_close(m);
        return -1;
    }
    content = lib_calloc(1, (size_t)size + 256);
    memcpy(content, o->data, o->size);
    result = 0;
    for (uint32_t i = 0; i < blocks && result >= 0; i++) {
        uint32_t at;
        if (SMR_DW(m, &at) < 0 || at >= size) {
            result = -1;
        } else {
            result = SMR_BA(m, content + at, 256);
        }
    }
    snapshot_module_close(m);
    if (result >= 0) {
        NWFile *f = disk_file();
        bool same = f && machine.disk == index && !machine.changed && !blocks && f->size == size
            && !memcmp(f->data, content, size);
        if (!same) {
            eject();
            result = attach_disk(index, content, size) == NWC_OK ? 0 : -1;
            machine.changed = blocks != 0;
        }
        f = disk_file();
        if (f && dirty) {
            f->dirty = true;
        }
        if (result >= 0 && machine.true_drive) {
            result = read_tracks(s);
        }
    }
    lib_free(content);
    return result;
}

int nw_machine_read(snapshot_t *s)
{
    uint8_t major, minor, ntsc = 0;
    uint16_t type = 0;
    uint32_t disk = 0;
    char *model = NULL;
    char *path = NULL;
    uint8_t hash[20], rom[20];
    int result = -1;
    snapshot_module_t *m = snapshot_module_open(s, "NWMACHINE", &major, &minor);
    if (!m) {
        return -1;
    }
    if (major == 1 && SMR_STR(m, &model) >= 0 && SMR_B(m, &ntsc) >= 0 && SMR_W(m, &type) >= 0
        && SMR_BA(m, rom, 20) >= 0 && SMR_DW(m, &disk) >= 0 && SMR_STR(m, &path) >= 0 && SMR_BA(m, hash, 20) >= 0) {
        result = 0;
    }
    snapshot_module_close(m);
    drive_gcr_data_writeback_all();
    if (result >= 0 && memcmp(rom, machine.rom_hash, 20)) {
        fail_text("system files differ");
        result = -1;
    }
    if (result >= 0 && (type != 0 && !(machine.roms & (type == DRIVE_TYPE_1581 ? ROM1581 : type == DRIVE_TYPE_1571 ? ROM1571 : ROM1541)))) {
        fail_text("drive system file missing");
        result = -1;
    }
    if (result >= 0 && model && (strcmp(model, machine.model) || ntsc != machine.ntsc)) {
        snprintf(machine.model, sizeof machine.model, "%s", model);
        machine.ntsc = ntsc != 0;
        set_model();
    }
    if (result >= 0 && disk) {
        int index = -1;
        for (unsigned i = 0; i < machine.count && index < 0; i++) {
            if (medium_open(&machine.media[i]) == NWC_OK && !memcmp(machine.media[i].hash, hash, 20)) {
                index = (int)i;
            }
        }
        if (index < 0 && path && machine.count < MAX_MEDIA && strlen(path) < sizeof machine.media[0].path) {
            Medium *n = &machine.media[machine.count];
            memset(n, 0, sizeof *n);
            strcpy(n->path, path);
            if (medium_open(n) == NWC_OK && !memcmp(n->hash, hash, 20)) {
                index = (int)machine.count++;
            }
        }
        if (index < 0) {
            fail_text(path ? path : "disk");
            result = -1;
        } else {
            if (type != machine.drive_type) {
                eject();
                set_drive(type);
            }
            result = read_disk(s, index);
        }
    } else if (result >= 0) {
        eject();
        if (type != machine.drive_type) {
            set_drive(type);
        }
    }
    lib_free(model);
    lib_free(path);
    return result;
}

int nw_extra_write(snapshot_t *s)
{
    Auto *a = &machine.run;
    snapshot_module_t *m = snapshot_module_create(s, "NWEXTRA", 1, 0);
    if (!m) {
        return -1;
    }
    SMW_DW(m, nw_rand_get());
    snapshot_module_write_qword(m, nw_frames);
    SMW_DW(m, (uint32_t)a->phase);
    SMW_DW(m, (uint32_t)a->timer);
    SMW_DW(m, (uint32_t)a->calm);
    SMW_DW(m, (uint32_t)a->outside);
    SMW_DW(m, (uint32_t)a->typed);
    SMW_BA(m, (uint8_t *)a->text, sizeof a->text);
    SMW_DW(m, (uint32_t)a->second);
    SMW_DW(m, (uint32_t)a->quiet);
    SMW_DW(m, (uint32_t)a->idle);
    SMW_DW(m, (uint32_t)a->motor);
    SMW_DW(m, (uint32_t)nw_tape_motor);
    SMW_DW(m, (uint32_t)nw_disk_led);
    SMW_DW(m, machine.dirty_wait);
    if (snapshot_module_close(m) < 0) {
        return -1;
    }
    return nw_sound_write(s) >= 0 && nw_detail_write(s, machine.true_drive) >= 0 ? 0 : -1;
}

int nw_extra_read(snapshot_t *s)
{
    Auto a;
    uint8_t major, minor;
    uint32_t seed = 1, wait = 0;
    uint64_t frames = 0;
    int tape = 0, led = 0;
    snapshot_module_t *m = snapshot_module_open(s, "NWEXTRA", &major, &minor);
    memset(&a, 0, sizeof a);
    if (m) {
        int result = major == 1 && SMR_DW(m, &seed) >= 0 && snapshot_module_read_qword(m, &frames) >= 0
            && SMR_DW_INT(m, &a.phase) >= 0 && SMR_DW_INT(m, &a.timer) >= 0 && SMR_DW_INT(m, &a.calm) >= 0
            && SMR_DW_INT(m, &a.outside) >= 0 && SMR_DW_INT(m, &a.typed) >= 0
            && SMR_BA(m, (uint8_t *)a.text, sizeof a.text) >= 0 && SMR_DW_INT(m, &a.second) >= 0
            && SMR_DW_INT(m, &a.quiet) >= 0 && SMR_DW_INT(m, &a.idle) >= 0 && SMR_DW_INT(m, &a.motor) >= 0
            && SMR_DW_INT(m, &tape) >= 0 && SMR_DW_INT(m, &led) >= 0 && SMR_DW(m, &wait) >= 0;
        snapshot_module_close(m);
        if (!result) {
            return -1;
        }
        a.text[sizeof a.text - 1] = 0;
        if (a.phase < DONE || a.phase > FINISH || a.typed < 0 || a.typed > (int)strlen(a.text)) {
            a.phase = DONE;
            a.typed = 0;
        }
        nw_rand_set(seed);
        nw_frames = frames;
        nw_tape_motor = tape;
        nw_disk_led = led;
        machine.dirty_wait = wait;
    }
    machine.run = a;
    return nw_sound_read(s) >= 0 && nw_detail_read(s, machine.true_drive) >= 0 ? 0 : -1;
}

static uint32_t checksum(const uint8_t *p, size_t n)
{
    uint32_t a = 1, b = 0;
    while (n) {
        size_t k = n < 5552 ? n : 5552;
        n -= k;
        while (k--) {
            a += *p++;
            b += a;
        }
        a %= 65521;
        b %= 65521;
    }
    return b << 16 | a;
}

static void put32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++) {
        p[i] = (uint8_t)(v >> (8 * i));
    }
}

static bool state_build(void)
{
    static const uint8_t blank[HEADER];
    uint8_t *h;
    if (machine.saved_ok) {
        return true;
    }
    if (!machine.started) {
        one_frame();
    }
    machine.saved.size = 0;
    machine.saved.failed = false;
    nw_buffer_bytes(&machine.saved, blank, HEADER);
    if (machine.saved.failed || !nw_state_write(&machine.saved) || machine.saved.failed) {
        return false;
    }
    h = machine.saved.data;
    memcpy(h, "NWC64STA", 8);
    put32(h + 8, STATE_VERSION);
    put32(h + 12, (uint32_t)(machine.saved.size - HEADER));
    put32(h + 16, checksum(h + HEADER, machine.saved.size - HEADER));
    memcpy(h + 20, machine.game, 20);
    put32(h + 60, checksum(h, 60));
    machine.saved_ok = true;
    return true;
}

static size_t state_size(void *context)
{
    size_t n = 0;
    if (machine.dead) {
        return 0;
    }
    if (setjmp(*nw_guard_buffer())) {
        machine.dead = true;
        return 0;
    }
    if (state_build()) {
        n = machine.saved.size;
    }
    nw_guard_leave();
    return n;
}

static int state_save(void *context, uint8_t *data, size_t capacity, size_t *written)
{
    size_t n = state_size(context);
    if (written) {
        *written = 0;
    }
    if (!n) {
        return NWC_UNSUPPORTED;
    }
    if (!data || capacity < n) {
        return NWC_UNSUPPORTED;
    }
    memcpy(data, machine.saved.data, n);
    if (written) {
        *written = n;
    }
    return NWC_OK;
}

static int state_load(void *context, const uint8_t *data, size_t size)
{
    NWBuffer backup = { 0 };
    bool ok;
    if (machine.dead) {
        return NWC_DAMAGED;
    }
    if (!data || size < HEADER || memcmp(data, "NWC64STA", 8) || le32(data + 60) != checksum(data, 60)) {
        return NWC_DAMAGED;
    }
    if (le32(data + 8) > STATE_VERSION) {
        return NWC_OTHER_VERSION;
    }
    if (le32(data + 12) != size - HEADER || le32(data + 16) != checksum(data + HEADER, size - HEADER)) {
        return NWC_DAMAGED;
    }
    if (memcmp(data + 20, machine.game, 20)) {
        return NWC_OTHER_GAME;
    }
    if (!nw_state_check(data + HEADER, size - HEADER)) {
        return NWC_DAMAGED;
    }
    if (setjmp(*nw_guard_buffer())) {
        machine.dead = true;
        return NWC_DAMAGED;
    }
    if (!state_build()) {
        nw_guard_leave();
        return NWC_UNSUPPORTED;
    }
    nw_buffer_bytes(&backup, machine.saved.data + HEADER, machine.saved.size - HEADER);
    machine.saved_ok = false;
    ok = !backup.failed && nw_state_read(data + HEADER, size - HEADER);
    if (!ok && !backup.failed) {
        if (nw_message[0]) {
            fail_text(nw_message);
        }
        nw_state_read(backup.data, backup.size);
    }
    lib_free(backup.data);
    nw_guard_leave();
    return ok ? NWC_OK : NWC_DAMAGED;
}

static const char *state_error(void)
{
    return last_error;
}

static void destroy(void *context)
{
    if (context != &machine || !busy_now) {
        return;
    }
    if (!machine.dead && !setjmp(*nw_guard_buffer())) {
        eject();
    }
    nw_guard_leave();
    forget();
    busy_now = false;
}

static int start(const NWComputerConfig *config)
{
    int result;
    machine.disk = -1;
    machine.index = -1;
    machine.fast = config->fastLoad;
    machine.ntsc = config->ntsc;
    snprintf(machine.model, sizeof machine.model, "%s", config->model && !strcmp(config->model, "c64c") ? "c64c" : "c64");
    if (config->writable && strlen(config->writable) < sizeof machine.writable) {
        strcpy(machine.writable, config->writable);
    }
    if (config->media && config->media[0]) {
        result = media_list(config->media);
        if (result == NWC_OK) {
            result = medium_open(&machine.media[0]);
        }
        if (result != NWC_OK) {
            return result;
        }
        machine.index = 0;
        memcpy(machine.game, machine.media[0].hash, 20);
    }
    if (!load_roms(config->support)) {
        return NWC_NEEDS_ROM;
    }
    if (!boot() || !nw_sound_boot()) {
        fail_text("engine");
        return NWC_UNSUPPORTED;
    }
    set_model();
    if (machine.index >= 0) {
        Medium *m = &machine.media[0];
        const uint8_t *data;
        size_t size;
        unsigned at;
        if (is_disk(m->kind)) {
            result = use_disk(0);
        } else if (m->kind == CRT) {
            nw_file_make("/cart.crt", m->data, m->size, false);
            result = cartridge_attach_image(CARTRIDGE_CRT, "/cart.crt") < 0 ? NWC_DAMAGED : NWC_OK;
        } else if (m->kind == TAP) {
            result = use_tape(0);
        } else {
            result = program(m, &data, &size, &at) ? NWC_OK : NWC_DAMAGED;
            if (result == NWC_OK && m->kind == T64) {
                use_tape(0);
            }
        }
        if (result != NWC_OK) {
            if (result == NWC_DAMAGED) {
                fail_text(m->path);
            }
            return result;
        }
    }
    auto_begin();
    nw_video_convert(&machine.width, &machine.height, &machine.stride);
    return NWC_OK;
}

static void *create(const NWComputerConfig *config, int *error)
{
    int ignored;
    int result;
    if (!error) {
        error = &ignored;
    }
    *error = NWC_UNSUPPORTED;
    if (!config || busy_now || !remember()) {
        fail_text("busy");
        return NULL;
    }
    busy_now = true;
    last_error[0] = 0;
    if (setjmp(*nw_guard_buffer())) {
        result = NWC_DAMAGED;
        fail_text("engine stopped");
    } else {
        result = start(config);
    }
    nw_guard_leave();
    *error = result;
    if (result != NWC_OK) {
        forget();
        busy_now = false;
        return NULL;
    }
    return &machine;
}

static const char *const extensions[] = { "d64", "d71", "d81", "g64", "g71", "p64", "t64", "tap", "prg", "p00", "crt", "m3u", NULL };
static const NWComputerModel models[] = { { "c64", "Commodore 64" }, { "c64c", "Commodore 64C" } };

static const NWComputerKey keys[] = {
    { "f1", "F1", "F2", 0, 6, false }, { "f3", "F3", "F4", 0, 6, false }, { "f5", "F5", "F6", 0, 6, false },
    { "f7", "F7", "F8", 0, 6, false }, { "crsrdown", "CRSR \xe2\x86\x93", "\xe2\x86\x91", 0, 6, false },
    { "crsrright", "CRSR \xe2\x86\x92", "\xe2\x86\x90", 0, 6, false }, { "restore", "RESTORE", NULL, 0, 8, false },
    { "arrowleft", "\xe2\x86\x90", NULL, 1, 4, false }, { "1", "1", "!", 1, 4, false }, { "2", "2", "\"", 1, 4, false },
    { "3", "3", "#", 1, 4, false }, { "4", "4", "$", 1, 4, false }, { "5", "5", "%", 1, 4, false },
    { "6", "6", "&", 1, 4, false }, { "7", "7", "'", 1, 4, false }, { "8", "8", "(", 1, 4, false },
    { "9", "9", ")", 1, 4, false }, { "0", "0", NULL, 1, 4, false }, { "plus", "+", NULL, 1, 4, false },
    { "minus", "-", NULL, 1, 4, false }, { "pound", "\xc2\xa3", NULL, 1, 4, false },
    { "home", "HOME", "CLR", 1, 4, false }, { "del", "DEL", "INST", 1, 4, false },
    { "ctrl", "CTRL", NULL, 2, 6, true }, { "q", "Q", NULL, 2, 4, false }, { "w", "W", NULL, 2, 4, false },
    { "e", "E", NULL, 2, 4, false }, { "r", "R", NULL, 2, 4, false }, { "t", "T", NULL, 2, 4, false },
    { "y", "Y", NULL, 2, 4, false }, { "u", "U", NULL, 2, 4, false }, { "i", "I", NULL, 2, 4, false },
    { "o", "O", NULL, 2, 4, false }, { "p", "P", NULL, 2, 4, false }, { "at", "@", NULL, 2, 4, false },
    { "asterisk", "*", NULL, 2, 4, false }, { "arrowup", "\xe2\x86\x91", "\xcf\x80", 2, 4, false },
    { "runstop", "RUN STOP", NULL, 3, 6, false }, { "a", "A", NULL, 3, 4, false }, { "s", "S", NULL, 3, 4, false },
    { "d", "D", NULL, 3, 4, false }, { "f", "F", NULL, 3, 4, false }, { "g", "G", NULL, 3, 4, false },
    { "h", "H", NULL, 3, 4, false }, { "j", "J", NULL, 3, 4, false }, { "k", "K", NULL, 3, 4, false },
    { "l", "L", NULL, 3, 4, false }, { "colon", ":", "[", 3, 4, false }, { "semicolon", ";", "]", 3, 4, false },
    { "equals", "=", NULL, 3, 4, false }, { "return", "RETURN", NULL, 3, 8, false },
    { "commodore", "C=", NULL, 4, 4, true }, { "lshift", "SHIFT", NULL, 4, 6, true }, { "z", "Z", NULL, 4, 4, false },
    { "x", "X", NULL, 4, 4, false }, { "c", "C", NULL, 4, 4, false }, { "v", "V", NULL, 4, 4, false },
    { "b", "B", NULL, 4, 4, false }, { "n", "N", NULL, 4, 4, false }, { "m", "M", NULL, 4, 4, false },
    { "comma", ",", "<", 4, 4, false }, { "period", ".", ">", 4, 4, false }, { "slash", "/", "?", 4, 4, false },
    { "rshift", "SHIFT", NULL, 4, 6, true }, { "space", "SPACE", NULL, 5, 36, false }
};

static const NWComputerCore core = {
    "c64", extensions, models, sizeof models / sizeof models[0], keys, sizeof keys / sizeof keys[0], STATE_VERSION,
    probe, create, destroy, frame, pixels, aspect, rate, audio, joystick, key, mouse, reset, media_count, insert, busy,
    state_size, state_save, state_load, state_error
};

__attribute__((visibility("default"))) const NWComputerCore *NWComputerC64(void)
{
    return &core;
}
