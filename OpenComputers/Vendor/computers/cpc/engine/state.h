// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "bus.h"

#define STATE_VERSION 1
#define STATE_HEAD 24

typedef struct {
    uint8_t *data;
    size_t size, at, limit;
    bool load, bad;
} Stream;

static void ioRaw(Stream *s, void *p, size_t n) {
    if (s->load) {
        if (s->limit - s->at < n) {
            s->at = s->limit;
            return;
        }
        memcpy(p, s->data + s->at, n);
    } else if (s->data) {
        if (s->size - s->at < n) {
            s->bad = true;
            return;
        }
        memcpy(s->data + s->at, p, n);
    }
    s->at += n;
}

static uint64_t ioInt(Stream *s, uint64_t v, unsigned n) {
    uint8_t b[8];
    for (unsigned i = 0; i < n; i++) b[i] = (uint8_t)(v >> i * 8);
    ioRaw(s, b, n);
    if (!s->load) return v;
    uint64_t r = 0;
    for (unsigned i = 0; i < n; i++) r |= (uint64_t)b[i] << i * 8;
    return r;
}

#define IO8(x) ((x) = (uint8_t)ioInt(s, (uint8_t)(x), 1))
#define IOB(x) ((x) = ioInt(s, (x) ? 1 : 0, 1) != 0)
#define IO16(x) ((x) = (uint16_t)ioInt(s, (uint16_t)(x), 2))
#define IO32(x) ((x) = (uint32_t)ioInt(s, (uint32_t)(x), 4))
#define IOS32(x) ((x) = (int32_t)(uint32_t)ioInt(s, (uint32_t)(x), 4))
#define IO64(x) ((x) = ioInt(s, (uint64_t)(x), 8))
#define IOS64(x) ((x) = (int64_t)ioInt(s, (uint64_t)(x), 8))

static bool ioMachine(Machine *m, Stream *s) {
    IO8(m->model); IO8(m->crtc.type); IOB(m->ntsc); IO64(m->now);
    return m->model <= MODEL_6128 && m->crtc.type < 5 && m->now < 1ull << 60;
}

static bool ioCpu(Machine *m, Stream *s) {
    CPU *c = &m->cpu;
    IO16(c->af); IO16(c->bc); IO16(c->de); IO16(c->hl); IO16(c->ix); IO16(c->iy); IO16(c->wz);
    IO16(c->af2); IO16(c->bc2); IO16(c->de2); IO16(c->hl2); IO16(c->sp); IO16(c->pc);
    IO8(c->i); IO8(c->r); IO8(c->im); IOB(c->iff1); IOB(c->iff2); IOB(c->halted); IOB(c->eiDelay);
    return c->im < 3;
}

static bool ioMemory(Machine *m, Stream *s) {
    for (int i = 0; i < (m->model == MODEL_6128 ? 8 : 4); i++) ioRaw(s, m->ram[i], 0x4000);
    return true;
}

static bool ioVideo(Machine *m, Stream *s) {
    CRTC *c = &m->crtc;
    GateArray *g = &m->ga;
    Beam *b = &m->beam;
    IO8(c->sel);
    ioRaw(s, c->reg, 32);
    IO8(c->c0); IO8(c->c9); IO8(c->c4); IO8(c->hsCount); IO8(c->vsCount); IO8(c->adjust); IO16(c->ma); IO16(c->maRow);
    IOB(c->hs); IOB(c->vs); IOB(c->hde); IOB(c->vde); IOB(c->inAdjust); IO8(c->deDelay);
    IO8(g->pen);
    ioRaw(s, g->ink, 17);
    IO8(g->config); IO8(g->mode); IO8(g->ram); IO8(g->rom); IO8(g->intCount); IO8(g->hsSinceVs); IO8(g->hsTicks); IOB(g->irq);
    IOS32(b->x); IOS32(b->y); IOS32(b->sinceSync);
    for (int i = 0; i < 17; i++) if (g->ink[i] > 31) return false;
    for (int i = 0; i < 16; i++) if (c->reg[i] & ~crtcMask[i]) return false;
    return c->sel < 32 && c->ma < 0x4000 && c->maRow < 0x4000 && g->pen < 17 && g->mode < 4 && g->ram < 8 && g->intCount < 64 &&
        b->x >= -4096 && b->x < 4096 && b->y >= 0 && b->y < 400 && b->sinceSync >= 0 && b->sinceSync < 4096;
}

static bool ioInput(Machine *m, Stream *s) {
    IO8(m->ppi.a); IO8(m->ppi.b); IO8(m->ppi.c); IO8(m->ppi.control);
    ioRaw(s, m->typed, 10);
    Typist *t = &m->typist;
    ioRaw(s, t->text, sizeof t->text);
    IO8(t->length); IO8(t->pos); IO8(t->stage); IO16(t->wait);
    return t->length <= sizeof t->text && t->pos <= t->length;
}

static bool ioSound(Machine *m, Stream *s) {
    PSG *p = &m->psg;
    IO8(p->sel);
    ioRaw(s, p->reg, 16);
    IO64(p->time);
    for (int i = 0; i < 3; i++) { IO16(p->tone[i]); IO8(p->out[i]); }
    IO16(p->envCount); IO8(p->noise); IO8(p->half); IO8(p->envStep); IO32(p->lfsr); IOB(p->envHold); IO8(p->envAttack);
    for (int i = 0; i < FIR_TAPS; i++) for (int k = 0; k < 2; k++) p->hist[i][k] = (int16_t)(uint16_t)ioInt(s, (uint16_t)p->hist[i][k], 2);
    IO8(p->histPos); IO16(p->phase);
    for (int k = 0; k < 2; k++) { IOS32(p->dcIn[k]); IOS32(p->dcOut[k]); }
    for (int k = 0; k < 2; k++) if (p->dcOut[k] > 1 << 26 || p->dcOut[k] < -(1 << 26) || p->dcIn[k] > 1 << 18 || p->dcIn[k] < -(1 << 18)) return false;
    return p->time <= m->now && m->now - p->time < 200000 && p->histPos < FIR_TAPS && p->phase < 125 && p->envStep < 16 && p->envAttack < 16 &&
        p->out[0] < 2 && p->out[1] < 2 && p->out[2] < 2;
}

static bool ioFloppy(Machine *m, Stream *s) {
    FDC *f = &m->fdc;
    ioRaw(s, f->cmd, 9);
    IO8(f->cmdLen); IO8(f->cmdNeed);
    ioRaw(s, f->res, 7);
    IO8(f->resLen); IO8(f->resPos); IO8(f->phase); IO8(f->op); IO8(f->st0); IO8(f->st1); IO8(f->st2); IO8(f->srt); IOB(f->motor);
    for (int i = 0; i < 4; i++) {
        IO8(f->cyl[i]); IO8(f->seekTarget[i]); IOB(f->seeking[i]); IOB(f->seekDone[i]); IOB(f->seekFail[i]); IO64(f->seekTime[i]);
    }
    IO64(f->when); IO64(f->activity); IO32(f->index); IO32(f->length);
    IO8(f->c); IO8(f->h); IO8(f->r); IO8(f->n); IO8(f->eot);
    f->sector = (int8_t)(uint8_t)ioInt(s, (uint8_t)f->sector, 1);
    IO8(f->trackCount); IO8(f->weak); IO8(f->scanHit);
    ioRaw(s, f->fmt, sizeof f->fmt);
    if (f->phase > FDC_RESULT || f->cmdLen >= 9 || f->cmdNeed > 9 || f->resLen > 7 || f->index > 65536 || f->length > 65536) return false;
    if (f->phase == FDC_RESULT && f->resPos >= f->resLen) return false;
    if (f->phase == FDC_COMMAND && f->cmdLen && f->cmdLen >= f->cmdNeed) return false;
    if (f->phase == FDC_FORMAT && (f->length > sizeof f->fmt || f->index >= f->length)) return false;
    if (f->sector < -1 || f->sector >= MAX_SECTORS || f->activity > m->now) return false;
    return (f->phase != FDC_READ && f->phase != FDC_WRITE) || f->sector >= 0;
}

static bool ioTape(Machine *m, Stream *s) {
    Tape *t = &m->tape;
    IO64(t->time); IOB(t->motor); IOB(t->ended); IOB(t->level); IO32(t->block); IO32(t->next); IO8(t->stage); IO8(t->type);
    IOS64(t->remain); IO32(t->pulses); IO32(t->pulseLen); IO32(t->dataPos); IO32(t->dataLen); IO8(t->bit); IO8(t->half); IO8(t->lastBits);
    IO32(t->zero); IO32(t->one); IO32(t->sync1); IO32(t->sync2); IO32(t->pause);
    IO32(t->loopStart); IO32(t->loopCount); IO32(t->callPos); IO32(t->callIndex); IO32(t->callCount);
    IO32(t->symPos); IO32(t->symIndex); IO32(t->symRep); IO32(t->symPulse);
    if (t->time > m->now) return false;
    return true;
}

static bool tapeValid(const Tape *t) {
    if (!t->data) return true;
    if (t->stage > TP_GEN_DATA || t->bit > 7 || t->half > 1 || t->block < 10 || t->next < 10 || t->block > t->size || t->next > t->size) return false;
    if (t->dataPos > t->size || t->dataLen > t->size - t->dataPos) return false;
    if (t->remain < 0 || t->remain > (int64_t)1 << 50) return false;
    if (t->loopCount && (t->loopStart < 10 || t->loopStart > t->size)) return false;
    if (t->stage == TP_PULSES && (uint64_t)t->pulses * 2 > t->size - t->dataPos) return false;
    if (t->callCount) {
        if (t->callPos < 10 || t->callPos >= t->size || t->data[t->callPos] != 0x26) return false;
        uint32_t n = tapeBlockSize(t->data + t->callPos, t->size - t->callPos);
        if (!n || rd16(t->data + t->callPos + 1) != t->callCount) return false;
    }
    if (t->stage == TP_GEN_PILOT || t->stage == TP_GEN_DATA) {
        if (t->block >= t->size || t->data[t->block] != 0x19) return false;
        uint32_t n = tapeBlockSize(t->data + t->block, t->size - t->block), a, b, c;
        if (!n || t->next != t->block + n || !tapeGenTables(t->data + t->block, n, &a, &b, &c)) return false;
        if (t->stage == TP_GEN_PILOT && !a) return false;
    }
    return true;
}

typedef struct {
    uint64_t id;
    bool present, modified;
    uint32_t size;
} DiskRecord;

static void ioDiskHead(Stream *s, DiskRecord *r) {
    IO64(r->id); IOB(r->present); IOB(r->modified); IO32(r->size);
}

typedef bool (*Section)(Machine *, Stream *);
static const struct { char tag[5]; Section io; } sections[] = {
    { "MACH", ioMachine }, { "CPU ", ioCpu }, { "MEM ", ioMemory }, { "VID ", ioVideo }, { "INP ", ioInput },
    { "SND ", ioSound }, { "FDC ", ioFloppy }, { "TAPE", ioTape }
};
#define SECTION_COUNT (sizeof sections / sizeof *sections)

static size_t sectionOpen(Stream *s, const char *tag) {
    uint8_t name[4];
    memcpy(name, tag, 4);
    ioRaw(s, name, 4);
    ioInt(s, 1, 2);
    ioInt(s, 0, 4);
    return s->at;
}

static void sectionClose(Stream *s, size_t start) {
    if (!s->data || s->bad) return;
    size_t n = s->at - start;
    for (int i = 0; i < 4; i++) s->data[start - 4 + i] = (uint8_t)(n >> i * 8);
}

static size_t stateWrite(Machine *m, uint8_t *out, size_t capacity) {
    Stream st = { out, capacity, 0, 0, false, false }, *s = &st;
    psgSync(m);
    tapeSync(m);
    fdcSync(m);
    uint8_t magic[8] = { 'N', 'W', 'C', 'P', 'C', 'S', 'T', 0 };
    ioRaw(s, magic, 8);
    ioInt(s, STATE_VERSION, 4);
    ioInt(s, 0, 4);
    ioInt(s, m->gameId, 8);
    for (size_t i = 0; i < SECTION_COUNT; i++) {
        size_t at = sectionOpen(s, sections[i].tag);
        sections[i].io(m, s);
        sectionClose(s, at);
    }
    for (int d = 0; d < 2; d++) {
        Disk *k = &m->disk[d];
        DiskRecord r = { k->id, k->present, k->modified, 0 };
        if (k->present && k->modified) r.size = diskWrite(k, NULL);
        size_t at = sectionOpen(s, d ? "DSKB" : "DSKA");
        ioDiskHead(s, &r);
        if (r.size) {
            if (s->data && s->size - s->at < r.size) s->bad = true;
            if (s->data && !s->bad) diskWrite(k, s->data + s->at);
            s->at += r.size;
        }
        sectionClose(s, at);
    }
    size_t at = sectionOpen(s, "CASS");
    ioInt(s, m->tape.data ? m->tape.id : 0, 8);
    sectionClose(s, at);
    if (out && !s->bad) {
        uint64_t h = hashBytes(out + STATE_HEAD, s->at - STATE_HEAD, HASH_START);
        uint32_t sum = (uint32_t)(h ^ h >> 32);
        for (int i = 0; i < 4; i++) out[12 + i] = (uint8_t)(sum >> i * 8);
    }
    return s->bad ? 0 : s->at;
}

static const Media *mediaById(const Machine *m, uint64_t id, uint8_t type) {
    for (unsigned i = 0; i < m->mediaCount; i++) if (m->media[i].id == id && m->media[i].type == type) return &m->media[i];
    return NULL;
}

static int loadRoms(Machine *m, uint8_t model, bool needDos);

static int stateRead(Machine *m, const uint8_t *p, size_t size) {
    if (size < STATE_HEAD || memcmp(p, "NWCPCST", 8)) return fail(NWC_DAMAGED, "state");
    uint32_t version = rd32(p + 8);
    if (version > STATE_VERSION || !version) return fail(NWC_OTHER_VERSION, "state version");
    uint64_t h = hashBytes(p + STATE_HEAD, size - STATE_HEAD, HASH_START);
    if ((uint32_t)(h ^ h >> 32) != rd32(p + 12)) return fail(NWC_DAMAGED, "state checksum");
    uint64_t game = rd32(p + 16) | (uint64_t)rd32(p + 20) << 32;
    if (game != m->gameId) return fail(NWC_OTHER_GAME, "state of another game");

    struct { size_t at, length; } found[SECTION_COUNT], disks[2] = { { 0, 0 } }, cassette = { 0, 0 };
    memset(found, 0, sizeof found);
    for (size_t at = STATE_HEAD; at < size;) {
        if (size - at < 10) return fail(NWC_DAMAGED, "state section");
        size_t n = rd32(p + at + 6), body = at + 10;
        if (n > size - body) return fail(NWC_DAMAGED, "state section");
        for (size_t i = 0; i < SECTION_COUNT; i++) if (!memcmp(p + at, sections[i].tag, 4)) { found[i].at = body; found[i].length = n; }
        if (!memcmp(p + at, "DSKA", 4)) { disks[0].at = body; disks[0].length = n; }
        if (!memcmp(p + at, "DSKB", 4)) { disks[1].at = body; disks[1].length = n; }
        if (!memcmp(p + at, "CASS", 4)) { cassette.at = body; cassette.length = n; }
        at = body + n;
    }
    for (size_t i = 0; i < SECTION_COUNT; i++) if (!found[i].at) return fail(NWC_DAMAGED, "state incomplete");
    if (!disks[0].at || !disks[1].at || !cassette.at) return fail(NWC_DAMAGED, "state incomplete");

    Machine *w = malloc(sizeof *w);
    if (!w) return fail(NWC_DAMAGED, "memory");
    *w = *m;
    memset(w->disk, 0, sizeof w->disk);
    memset(&w->tape, 0, sizeof w->tape);
    int e = NWC_OK;
    for (size_t i = 0; i < SECTION_COUNT && !e; i++) {
        Stream s = { (uint8_t *)(uintptr_t)p, size, found[i].at, found[i].at + found[i].length, true, false };
        if (!sections[i].io(w, &s)) e = fail(NWC_DAMAGED, sections[i].tag);
    }
    if (!e && w->model != m->model) e = loadRoms(w, w->model, m->hasDos);
    for (int d = 0; d < 2 && !e; d++) {
        Stream s = { (uint8_t *)(uintptr_t)p, size, disks[d].at, disks[d].at + disks[d].length, true, false };
        DiskRecord r = { 0, false, false, 0 };
        ioDiskHead(&s, &r);
        if (!r.present) continue;
        Disk *k = &w->disk[d];
        const Disk *old = &m->disk[d];
        const Media *known = mediaById(m, r.id, MEDIA_DISK);
        const char *path = old->present && old->id == r.id ? old->path : known ? known->path : NULL;
        if (!path) { e = fail(NWC_MISSING, "disk"); break; }
        if (r.modified) {
            if (r.size > s.limit - s.at || diskParse(k, p + s.at, r.size)) { e = fail(NWC_DAMAGED, "disk"); break; }
            k->id = r.id;
            k->modified = true;
            snprintf(k->path, sizeof k->path, "%s", path);
        } else {
            e = diskOpen(w, k, path, false);
            if (e) { fail(e, "disk"); break; }
            if (k->id != r.id) { e = fail(NWC_MISSING, "disk"); break; }
        }
    }
    if (!e) {
        Stream s = { (uint8_t *)(uintptr_t)p, size, cassette.at, cassette.at + cassette.length, true, false };
        uint64_t id = ioInt(&s, 0, 8);
        if (id) {
            const Media *known = mediaById(m, id, MEDIA_TAPE);
            const char *path = m->tape.data && m->tape.id == id ? m->tape.path : known ? known->path : NULL;
            Tape t;
            memset(&t, 0, sizeof t);
            if (!path || tapeOpen(&t, path, 0) || t.id != id) {
                free(t.data);
                e = fail(NWC_MISSING, "tape");
            } else {
                w->tape.data = t.data;
                w->tape.size = t.size;
                w->tape.id = t.id;
                memcpy(w->tape.path, t.path, sizeof t.path);
                if (!tapeValid(&w->tape)) e = fail(NWC_DAMAGED, "tape");
            }
        } else {
            w->tape.ended = true;
        }
    }
    if (e) {
        for (int d = 0; d < 2; d++) diskFree(&w->disk[d]);
        free(w->tape.data);
        free(w);
        return e;
    }
    for (int d = 0; d < 2; d++) {
        diskFlush(m, &m->disk[d]);
        w->disk[d].revision = m->disk[d].revision + 1;
        diskFree(&m->disk[d]);
    }
    free(m->tape.data);
    *m = *w;
    free(w);
    m->raw.valid = false;
    m->audioCount = 0;
    m->frameDone = false;
    memset(m->keys, 0, sizeof m->keys);
    memset(m->keysHit, 0, sizeof m->keysHit);
    memset(m->keysUp, 0, sizeof m->keysUp);
    m->joy[0] = m->joy[1] = 0;
    memoryMap(m);
    return NWC_OK;
}
