// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "machine.h"

static void diskFree(Disk *d) {
    for (int t = 0; t < MAX_TRACKS; t++)
        for (int s = 0; s < 2; s++) free(d->t[t][s].data);
    memset(d, 0, sizeof *d);
}

static int diskParse(Disk *d, const uint8_t *p, uint32_t size) {
    if (size < 256) return NWC_DAMAGED;
    bool ext = !memcmp(p, "EXTENDED", 8);
    if (!ext && memcmp(p, "MV - CPC", 8)) return NWC_UNSUPPORTED;
    unsigned tracks = p[0x30], sides = p[0x31] & 3;
    if (!tracks || !sides || sides > 2) return NWC_DAMAGED;
    if (!ext && rd16(p + 0x32) < 256) return NWC_DAMAGED;
    unsigned stored = 0, good = 0;
    uint32_t at = 256;
    for (unsigned i = 0; i < tracks * sides; i++) {
        unsigned cyl = i / sides, side = i % sides;
        uint32_t length = rd16(p + 0x32);
        if (ext) {
            if (0x34 + i >= 256) break;
            length = p[0x34 + i] * 256u;
        }
        if (!length) continue;
        if (at + 256 > size) break;
        const uint8_t *h = p + at;
        uint32_t end = at + length;
        if (end > size) end = size;
        if (memcmp(h, "Track-Info", 10)) {
            at += length;
            continue;
        }
        if (cyl >= MAX_TRACKS) break;
        Track *t = &d->t[cyl][side];
        unsigned count = h[0x15] < MAX_SECTORS ? h[0x15] : MAX_SECTORS;
        t->gap = h[0x16];
        t->filler = h[0x17];
        uint32_t room = end - at - 256, pos = 0;
        if (!t->data) t->data = malloc(room ? room : 1);
        if (!t->data) return NWC_DAMAGED;
        memcpy(t->data, h + 256, room);
        t->size = room;
        for (unsigned k = 0; k < count; k++) {
            const uint8_t *e = h + 0x18 + k * 8;
            uint32_t n = ext ? rd16(e + 6) : 128u << (h[0x14] & 7);
            if (!ext && (h[0x14] & 7) >= 6) n = 6144;
            if (pos + n > room) n = room - pos;
            t->s[k] = (Sector){ e[0], e[1], e[2], e[3], e[4], e[5], pos, n };
            pos += n;
        }
        t->count = (uint8_t)count;
        stored += count;
        good++;
        if (cyl + 1 > d->tracks) d->tracks = (uint8_t)(cyl + 1);
        at += length;
    }
    if (!good || !stored) return NWC_DAMAGED;
    d->sides = (uint8_t)sides;
    d->present = true;
    return NWC_OK;
}

static uint32_t trackStored(const Track *t) {
    uint32_t n = 0;
    for (int i = 0; i < t->count; i++) n += t->s[i].size;
    return n;
}

static uint32_t diskWrite(const Disk *d, uint8_t *out) {
    uint32_t at = 256;
    uint8_t head[256] = "EXTENDED CPC DSK File\r\nDisk-Info\r\nNW-Emuji";
    head[0x30] = d->tracks;
    head[0x31] = d->sides;
    for (unsigned c = 0; c < d->tracks; c++)
        for (unsigned s = 0; s < d->sides; s++) {
            const Track *t = &d->t[c][s];
            uint32_t n = trackStored(t), length = (256 + n + 255) & ~255u;
            unsigned index = c * d->sides + s;
            if (!t->data || length > 0xff00 || 0x34 + index >= 256) continue;
            head[0x34 + index] = (uint8_t)(length >> 8);
            if (out) {
                uint8_t *h = out + at, *w = h + 256;
                memset(h, 0, length);
                memcpy(h, "Track-Info\r\n", 12);
                h[0x10] = (uint8_t)c;
                h[0x11] = (uint8_t)s;
                h[0x14] = t->count ? t->s[0].n : 2;
                h[0x15] = t->count;
                h[0x16] = t->gap;
                h[0x17] = t->filler;
                for (int k = 0; k < t->count; k++) {
                    const Sector *x = &t->s[k];
                    uint8_t *e = h + 0x18 + k * 8;
                    e[0] = x->c; e[1] = x->h; e[2] = x->r; e[3] = x->n; e[4] = x->st1; e[5] = x->st2;
                    e[6] = (uint8_t)x->size;
                    e[7] = (uint8_t)(x->size >> 8);
                    memcpy(w, t->data + x->offset, x->size);
                    w += x->size;
                }
            }
            at += length;
        }
    if (out) memcpy(out, head, 256);
    return at;
}

static void diskOverlayPath(const Machine *m, const Disk *d, char *out, size_t n) {
    const char *name = strrchr(d->path, '/');
    name = name ? name + 1 : d->path;
    char clean[96];
    size_t k = 0;
    for (; name[k] && k < sizeof clean - 1; k++) {
        char c = name[k];
        clean[k] = (unsigned char)c < 32 || c == ':' || c == '/' ? '_' : c;
    }
    while (k && ((unsigned char)clean[k - 1] & 0xc0) == 0x80 && k == sizeof clean - 1) k--;
    clean[k] = 0;
    snprintf(out, n, "%s/%s.%016llx.dsk", m->writable, clean, (unsigned long long)d->id);
}

static bool diskFlush(Machine *m, Disk *d) {
    if (!d->present || !d->dirty) return true;
    if (!m->writable[0]) return false;
    char path[PATH_MAX_LEN * 2], temp[PATH_MAX_LEN * 2 + 8];
    diskOverlayPath(m, d, path, sizeof path);
    snprintf(temp, sizeof temp, "%s.tmp", path);
    uint32_t n = diskWrite(d, NULL);
    uint8_t *p = malloc(n);
    if (!p) return false;
    diskWrite(d, p);
    FILE *f = fopen(temp, "wb");
    bool ok = f && fwrite(p, 1, n, f) == n;
    if (f && fclose(f)) ok = false;
    free(p);
    if (ok) ok = rename(temp, path) == 0;
    if (!ok) remove(temp);
    else d->dirty = false;
    return ok;
}

static int diskOpen(Machine *m, Disk *d, const char *path, bool overlay) {
    Disk *fresh = calloc(1, sizeof *fresh);
    uint8_t *p;
    uint32_t n;
    if (!fresh) return NWC_DAMAGED;
    int e = readFile(path, MEDIA_LIMIT, &p, &n);
    if (!e) {
        e = diskParse(fresh, p, n);
        fresh->id = hashBytes(p, n, HASH_START);
        free(p);
    }
    if (e) {
        diskFree(fresh);
        free(fresh);
        return e;
    }
    snprintf(fresh->path, sizeof fresh->path, "%s", path);
    if (overlay && m->writable[0]) {
        char over[PATH_MAX_LEN * 2];
        diskOverlayPath(m, fresh, over, sizeof over);
        if (!readFile(over, MEDIA_LIMIT, &p, &n)) {
            Disk *saved = calloc(1, sizeof *saved);
            if (saved && !diskParse(saved, p, n)) {
                saved->id = fresh->id;
                saved->modified = true;
                memcpy(saved->path, fresh->path, sizeof saved->path);
                diskFree(fresh);
                *fresh = *saved;
            } else if (saved) {
                diskFree(saved);
            }
            free(saved);
            free(p);
        }
    }
    uint32_t revision = d->revision + 1;
    diskFree(d);
    *d = *fresh;
    d->revision = revision;
    free(fresh);
    return NWC_OK;
}

static bool diskFormat(Disk *d, unsigned cyl, unsigned side, unsigned n, unsigned count, uint8_t gap, uint8_t filler, const uint8_t *ids) {
    if (cyl >= MAX_TRACKS || side > 1 || count > MAX_SECTORS || !count) return false;
    uint32_t each = n > 5 ? 6144 : 128u << n;
    if (each * count > 7000) return false;
    uint8_t *p = malloc(each * count);
    if (!p) return false;
    memset(p, filler, each * count);
    Track *t = &d->t[cyl][side];
    free(t->data);
    memset(t, 0, sizeof *t);
    t->data = p;
    t->size = each * count;
    t->count = (uint8_t)count;
    t->gap = gap;
    t->filler = filler;
    for (unsigned i = 0; i < count; i++) t->s[i] = (Sector){ ids[i * 4], ids[i * 4 + 1], ids[i * 4 + 2], ids[i * 4 + 3], 0, 0, i * each, each };
    if (cyl >= d->tracks) d->tracks = (uint8_t)(cyl + 1);
    if (side >= d->sides) d->sides = (uint8_t)(side + 1);
    d->modified = d->dirty = true;
    d->revision++;
    return true;
}

static const Sector *diskFind(const Disk *d, unsigned cyl, unsigned side, uint8_t r, const uint8_t **data) {
    if (cyl >= MAX_TRACKS) return NULL;
    const Track *t = &d->t[cyl][side];
    for (int i = 0; i < t->count; i++)
        if (t->s[i].r == r) {
            *data = t->data + t->s[i].offset;
            return &t->s[i];
        }
    return NULL;
}
