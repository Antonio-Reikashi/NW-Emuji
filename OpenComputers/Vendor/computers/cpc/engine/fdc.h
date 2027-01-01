// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "disk.h"

#define BYTE_US 32
#define TRACK_BYTES 6250

enum { OP_READ_TRACK = 2, OP_SPECIFY = 3, OP_SENSE_DRIVE = 4, OP_WRITE = 5, OP_READ = 6, OP_RECALIBRATE = 7, OP_SENSE_INT = 8,
       OP_WRITE_DELETED = 9, OP_READ_ID = 10, OP_READ_DELETED = 12, OP_FORMAT = 13, OP_SEEK = 15,
       OP_SCAN_EQ = 17, OP_SCAN_LOW = 25, OP_SCAN_HIGH = 29 };

static uint16_t crcByte(uint16_t c, uint8_t v) {
    c ^= (uint16_t)(v << 8);
    for (int i = 0; i < 8; i++) c = c & 0x8000 ? (uint16_t)(c << 1 ^ 0x1021) : (uint16_t)(c << 1);
    return c;
}

static uint32_t rawFill(uint8_t *b, uint32_t at, uint8_t v, unsigned n) {
    while (n-- && at < RAW_MAX) b[at++] = v;
    return at;
}

static uint32_t rawMark(uint8_t *b, uint32_t at, uint8_t mark, const uint8_t *p, uint32_t n, bool crcOk, bool crc) {
    uint16_t c = 0xffff;
    at = rawFill(b, at, 0, 12);
    at = rawFill(b, at, 0xa1, 3);
    at = rawFill(b, at, mark, 1);
    for (int i = 0; i < 3; i++) c = crcByte(c, 0xa1);
    c = crcByte(c, mark);
    for (uint32_t i = 0; i < n && at < RAW_MAX; i++) {
        b[at++] = p[i];
        c = crcByte(c, p[i]);
    }
    if (!crc) return at;
    if (!crcOk) c ^= 0xffff;
    at = rawFill(b, at, c >> 8, 1);
    return rawFill(b, at, (uint8_t)c, 1);
}

static RawTrack *rawTrack(Machine *m, unsigned drive, unsigned cyl, unsigned head) {
    RawTrack *w = &m->raw;
    Disk *d = &m->disk[drive];
    if (w->valid && w->drive == drive && w->cyl == cyl && w->head == head && w->revision == d->revision) return w;
    w->valid = true;
    w->drive = (uint8_t)drive;
    w->cyl = (uint8_t)cyl;
    w->head = (uint8_t)head;
    w->revision = d->revision;
    w->length = TRACK_BYTES;
    if (cyl >= MAX_TRACKS) return w;
    const Track *t = &d->t[cyl][head];
    uint32_t need = 146;
    uint32_t each[MAX_SECTORS];
    for (int i = 0; i < t->count; i++) {
        const Sector *s = &t->s[i];
        uint32_t want = s->n > 7 ? 0 : 128u << s->n;
        w->copies[i] = 1;
        each[i] = s->size;
        if (want && s->size >= want * 2 && s->size % want == 0) {
            w->copies[i] = (uint8_t)(s->size / want > 255 ? 255 : s->size / want);
            each[i] = want;
        }
        need += 62 + each[i];
    }
    uint32_t gap = 0;
    if (t->count) {
        if (need < TRACK_BYTES) gap = (TRACK_BYTES - need) / t->count;
        if (gap > t->gap && t->gap) gap = t->gap;
        if (gap < 1) gap = 1;
    }
    uint32_t at = rawFill(w->bytes, 0, 0x4e, 80);
    at = rawFill(w->bytes, at, 0, 12);
    at = rawFill(w->bytes, at, 0xc2, 3);
    at = rawFill(w->bytes, at, 0xfc, 1);
    at = rawFill(w->bytes, at, 0x4e, 50);
    for (int i = 0; i < t->count; i++) {
        const Sector *s = &t->s[i];
        uint8_t id[4] = { s->c, s->h, s->r, s->n };
        bool idBad = (s->st1 & 0x20) && !(s->st2 & 0x20);
        w->idPos[i] = at + 16;
        at = rawMark(w->bytes, at, 0xfe, id, 4, !idBad, true);
        at = rawFill(w->bytes, at, 0x4e, 22);
        w->dataPos[i] = at + 16;
        if (w->dataPos[i] > RAW_MAX) w->dataPos[i] = RAW_MAX;
        if (w->idPos[i] > RAW_MAX - 4) w->idPos[i] = RAW_MAX - 4;
        if (s->st2 & 1) continue;
        uint32_t want = s->n > 7 ? 0 : 128u << s->n;
        at = rawMark(w->bytes, at, s->st2 & 0x40 ? 0xf8 : 0xfb, t->data + s->offset, each[i], !(s->st2 & 0x20), each[i] == want);
        at = rawFill(w->bytes, at, 0x4e, gap);
    }
    if (at < TRACK_BYTES) at = rawFill(w->bytes, at, 0x4e, TRACK_BYTES - at);
    w->length = at;
    return w;
}

static unsigned fdcDrive(const FDC *f) { return f->cmd[1] & 1; }
static unsigned fdcHead(const FDC *f) { return f->cmd[1] >> 2 & 1; }

static bool fdcReady(const Machine *m, unsigned drive) {
    return m->fdc.motor && m->disk[drive].present;
}

static uint8_t fdcSt0(const FDC *f) { return (uint8_t)(f->cmd[1] & 7); }

static void fdcResult(FDC *f, const uint8_t *r, uint8_t n) {
    memcpy(f->res, r, n);
    f->resLen = n;
    f->resPos = 0;
    f->phase = FDC_RESULT;
}

static void fdcEnd(FDC *f, uint64_t when) {
    f->phase = FDC_FINISH;
    f->when = when;
}

static uint64_t fdcNextIndex(const RawTrack *w, uint64_t now) {
    uint64_t turn = (uint64_t)w->length * BYTE_US;
    return (now / turn + 1) * turn;
}

static void fdcSearch(Machine *m, uint64_t now) {
    FDC *f = &m->fdc;
    unsigned drive = fdcDrive(f), head = fdcHead(f);
    if (!fdcReady(m, drive)) {
        f->st0 |= 0x48;
        fdcEnd(f, now + 32);
        return;
    }
    unsigned cyl = f->cyl[drive];
    const RawTrack *w = rawTrack(m, drive, cyl, head);
    uint64_t turn = (uint64_t)w->length * BYTE_US, base = now / turn * turn;
    const Track *t = cyl < MAX_TRACKS ? &m->disk[drive].t[cyl][head] : NULL;
    unsigned count = t ? t->count : 0;
    if (f->op == OP_READ_TRACK) {
        if (f->sector < 0) base += turn;
        int next = f->sector + 1;
        if (next >= (int)count || f->trackCount >= f->eot || !f->eot) {
            f->st0 |= 0x40;
            f->st1 |= next >= (int)count ? 1 : 0x80;
            fdcEnd(f, now + 64);
            return;
        }
        const Sector *s = &t->s[next];
        if (s->c != f->c || s->h != f->h || s->r != f->r || s->n != f->n) f->st1 |= 4;
        f->sector = (int8_t)next;
        f->trackCount++;
        f->r++;
        f->when = base + (uint64_t)w->dataPos[next] * BYTE_US;
        if (f->when < now) f->when += turn;
        f->phase = FDC_SEARCH;
        return;
    }
    for (int lap = 0; lap < 3; lap++)
        for (unsigned i = 0; i < count; i++) {
            uint64_t at = base + (uint64_t)lap * turn + (uint64_t)w->idPos[i] * BYTE_US;
            if (at < now) continue;
            if (at >= base + 2 * turn) goto none;
            const Sector *s = &t->s[i];
            bool idBad = (s->st1 & 0x20) && !(s->st2 & 0x20);
            if (f->op == OP_READ_ID) {
                f->sector = (int8_t)i;
                f->c = s->c; f->h = s->h; f->r = s->r; f->n = s->n;
                if (idBad) { f->st0 |= 0x40; f->st1 |= 0x20; }
                fdcEnd(f, at + 6 * BYTE_US);
                return;
            }
            if (idBad) { f->st1 |= 0x20; continue; }
            if (s->c != f->c) {
                f->st2 |= s->c == 0xff ? 0x02 : 0x10;
                continue;
            }
            if (s->h != f->h || s->r != f->r || s->n != f->n) continue;
            f->sector = (int8_t)i;
            f->st1 &= ~0x20;
            f->st2 &= ~0x12;
            f->phase = FDC_SEARCH;
            f->when = base + (uint64_t)lap * turn + (uint64_t)w->dataPos[i] * BYTE_US;
            return;
        }
none:
    f->st0 |= 0x40;
    f->st1 |= count ? 4 : 1;
    f->sector = -1;
    fdcEnd(f, base + 2 * turn);
}

static void fdcAdvance(Machine *m, uint64_t now) {
    FDC *f = &m->fdc;
    if (f->op == OP_READ_TRACK) {
        fdcSearch(m, now);
        return;
    }
    if (f->r == f->eot) {
        if ((f->cmd[0] & 0x80) && !(f->cmd[1] & 4) && f->op != OP_WRITE && m->disk[fdcDrive(f)].sides > 1) {
            f->cmd[1] |= 4;
            f->st0 |= 4;
            f->h ^= 1;
            f->r = 1;
            fdcSearch(m, now);
            return;
        }
        f->st0 |= 0x40;
        f->st1 |= 0x80;
        fdcEnd(f, now + 2 * BYTE_US);
        return;
    }
    f->r++;
    fdcSearch(m, now);
}

static Sector *fdcSector(Machine *m) {
    FDC *f = &m->fdc;
    unsigned cyl = f->cyl[fdcDrive(f)];
    if (f->sector < 0 || cyl >= MAX_TRACKS) return NULL;
    Track *t = &m->disk[fdcDrive(f)].t[cyl][fdcHead(f)];
    return f->sector < t->count ? &t->s[f->sector] : NULL;
}

static void fdcSectorStart(Machine *m) {
    FDC *f = &m->fdc;
    Sector *s = fdcSector(m);
    f->index = 0;
    f->length = f->n ? 128u << (f->n & 7) : f->cmd[8] && f->cmd[8] < 128 ? f->cmd[8] : 128;
    if (!s) {
        f->st0 |= 0x40;
        f->st1 |= 4;
        fdcEnd(f, f->when);
        return;
    }
    if (f->op == OP_WRITE || f->op == OP_WRITE_DELETED) {
        f->phase = FDC_WRITE;
        return;
    }
    if (s->st2 & 1 || !s->size) {
        f->st0 |= 0x40;
        f->st1 |= 1;
        f->st2 |= 1;
        fdcEnd(f, f->when);
        return;
    }
    bool deleted = s->st2 & 0x40, wanted = f->op == OP_READ_DELETED;
    if (f->op != OP_READ_TRACK && deleted != wanted) {
        if (f->cmd[0] & 0x20) {
            fdcAdvance(m, f->when);
            return;
        }
        f->st2 |= 0x40;
    }
    f->phase = f->op >= OP_SCAN_EQ ? FDC_WRITE : FDC_READ;
    f->scanHit = 1;
    f->when += BYTE_US;
}

static uint8_t fdcDiskByte(Machine *m) {
    FDC *f = &m->fdc;
    unsigned drive = fdcDrive(f);
    const RawTrack *w = rawTrack(m, drive, f->cyl[drive], fdcHead(f));
    const Sector *s = fdcSector(m);
    if (!s) return 0;
    const Track *t = &m->disk[drive].t[f->cyl[drive]][fdcHead(f)];
    uint32_t want = s->n > 7 ? 0 : 128u << s->n, copies = w->copies[f->sector], offset = 0;
    uint32_t span = s->size;
    if (copies > 1) {
        offset = f->weak % copies * want;
        span = want;
    }
    if (f->index < span) return t->data[s->offset + offset + f->index];
    uint32_t at = w->dataPos[f->sector] + f->index;
    return w->bytes[at % w->length];
}

static void fdcSectorEnd(Machine *m, uint64_t now) {
    FDC *f = &m->fdc;
    const Sector *s = fdcSector(m);
    f->weak++;
    if (s && f->op != OP_WRITE && f->op != OP_WRITE_DELETED) {
        if ((s->st1 & 0x20) && (s->st2 & 0x20)) {
            f->st1 |= 0x20;
            f->st2 |= 0x20;
            if (f->op != OP_READ_TRACK) {
                f->st0 |= 0x40;
                fdcEnd(f, now + 2 * BYTE_US);
                return;
            }
        }
        if (f->st2 & 0x40 && f->op != OP_READ_TRACK) {
            f->st0 |= f->r == f->eot ? 0x40 : 0;
            f->st1 |= f->r == f->eot ? 0x80 : 0;
            fdcEnd(f, now + 2 * BYTE_US);
            return;
        }
        if (f->op >= OP_SCAN_EQ && f->scanHit) {
            f->st2 |= f->scanHit == 1 ? 8 : 0;
            fdcEnd(f, now + 2 * BYTE_US);
            return;
        }
        if (f->op >= OP_SCAN_EQ && f->r == f->eot) f->st2 |= 4;
    }
    fdcAdvance(m, now + 2 * BYTE_US);
}

static void fdcSync(Machine *m) {
    FDC *f = &m->fdc;
    uint64_t now = m->now;
    for (int i = 0; i < 4; i++)
        if (f->seeking[i] && now >= f->seekTime[i]) {
            f->seeking[i] = false;
            f->seekDone[i] = true;
            f->cyl[i] = f->seekTarget[i];
        }
    for (int guard = 0; guard < 64; guard++) {
        switch (f->phase) {
        case FDC_SEARCH:
            if (now < f->when) return;
            fdcSectorStart(m);
            break;
        case FDC_READ:
        case FDC_WRITE:
        case FDC_FORMAT:
            if (now < f->when + BYTE_US) return;
            f->st0 |= 0x40;
            f->st1 |= 0x10;
            fdcEnd(f, f->when + BYTE_US);
            break;
        case FDC_FINISH: {
            if (now < f->when) return;
            uint8_t r[7] = { f->st0, f->st1, f->st2, f->c, f->h, f->r, f->n };
            fdcResult(f, r, 7);
            return;
        }
        default: return;
        }
    }
}


static void fdcSeek(Machine *m, uint8_t target) {
    FDC *f = &m->fdc;
    unsigned unit = f->cmd[1] & 3, drive = unit & 1;
    unsigned from = f->cyl[unit], steps = from > target ? from - target : target - from;
    f->seekFail[unit] = !fdcReady(m, drive);
    if (f->seekFail[unit]) {
        steps = 0;
        target = (uint8_t)from;
    }
    f->seeking[unit] = true;
    f->seekDone[unit] = false;
    f->seekTarget[unit] = target;
    f->seekTime[unit] = m->now + 60 + (uint64_t)steps * (16u - (f->srt >> 4)) * 2000u;
    f->phase = FDC_COMMAND;
}

static void fdcExecute(Machine *m) {
    FDC *f = &m->fdc;
    unsigned drive = fdcDrive(f);
    f->activity = m->now;
    f->st0 = fdcSt0(f);
    f->st1 = f->st2 = 0;
    f->sector = -1;
    f->trackCount = 0;
    f->cmdLen = 0;
    switch (f->op) {
    case OP_SPECIFY:
        f->srt = f->cmd[1];
        f->phase = FDC_COMMAND;
        return;
    case OP_SENSE_DRIVE: {
        uint8_t s = f->cmd[1] & 7;
        if (fdcReady(m, drive)) s |= 0x20;
        if (m->disk[drive].sides > 1) s |= 8;
        if (!f->cyl[f->cmd[1] & 3]) s |= 0x10;
        if (!m->disk[drive].present) s |= 0x40;
        fdcResult(f, &s, 1);
        return;
    }
    case OP_SENSE_INT:
        for (uint8_t i = 0; i < 4; i++)
            if (f->seekDone[i]) {
                uint8_t r[2] = { (uint8_t)(0x20 | i | (f->seekFail[i] ? 0x48 : 0)), f->cyl[i] };
                f->seekDone[i] = false;
                fdcResult(f, r, 2);
                return;
            }
        {
            uint8_t r = 0x80;
            fdcResult(f, &r, 1);
        }
        return;
    case OP_RECALIBRATE: fdcSeek(m, 0); return;
    case OP_SEEK: fdcSeek(m, f->cmd[2]); return;
    case OP_READ_ID:
        f->c = f->h = f->r = f->n = 0;
        fdcSearch(m, m->now);
        return;
    case OP_FORMAT:
        f->n = f->cmd[2];
        f->index = 0;
        f->length = f->cmd[3] * 4u;
        if (!fdcReady(m, drive) || f->length > sizeof f->fmt || !f->length) {
            f->st0 |= 0x48;
            fdcEnd(f, m->now + 32);
            return;
        }
        f->when = fdcNextIndex(rawTrack(m, drive, f->cyl[drive], fdcHead(f)), m->now) + 100 * BYTE_US;
        f->phase = FDC_FORMAT;
        return;
    default:
        f->c = f->cmd[2];
        f->h = f->cmd[3];
        f->r = f->cmd[4];
        f->n = f->cmd[5];
        f->eot = f->cmd[6];
        if (f->n > 7) f->n &= 7;
        fdcSearch(m, m->now);
    }
}

static uint8_t fdcCommandLength(uint8_t op) {
    switch (op) {
    case OP_SPECIFY: return 3;
    case OP_SENSE_DRIVE:
    case OP_RECALIBRATE:
    case OP_READ_ID: return 2;
    case OP_SENSE_INT: return 1;
    case OP_FORMAT: return 6;
    case OP_SEEK: return 3;
    case OP_READ_TRACK:
    case OP_WRITE:
    case OP_READ:
    case OP_WRITE_DELETED:
    case OP_READ_DELETED:
    case OP_SCAN_EQ:
    case OP_SCAN_LOW:
    case OP_SCAN_HIGH: return 9;
    default: return 0;
    }
}

static uint8_t fdcStatus(Machine *m) {
    FDC *f = &m->fdc;
    fdcSync(m);
    uint8_t s = 0;
    for (int i = 0; i < 4; i++) if (f->seeking[i]) s |= 1 << i;
    switch (f->phase) {
    case FDC_COMMAND: return s | 0x80 | (f->cmdLen ? 0x10 : 0);
    case FDC_RESULT: return s | 0xd0;
    case FDC_READ: return s | 0x30 | (m->now >= f->when ? 0xc0 : 0);
    case FDC_WRITE:
    case FDC_FORMAT: return s | 0x30 | (m->now >= f->when ? 0x80 : 0);
    default: return s | 0x10 | (f->op == OP_READ_ID ? 0 : 0x20);
    }
}

static uint8_t fdcRead(Machine *m) {
    FDC *f = &m->fdc;
    fdcSync(m);
    if (f->phase == FDC_RESULT) {
        uint8_t v = f->res[f->resPos++];
        if (f->resPos >= f->resLen) f->phase = FDC_COMMAND;
        return v;
    }
    if (f->phase != FDC_READ || m->now < f->when) return 0xff;
    f->activity = m->now;
    uint8_t v = fdcDiskByte(m);
    uint64_t at = f->when;
    f->when += BYTE_US;
    if (++f->index >= f->length) fdcSectorEnd(m, at);
    return v;
}

static void fdcWrite(Machine *m, uint8_t v) {
    FDC *f = &m->fdc;
    fdcSync(m);
    if (f->phase == FDC_COMMAND) {
        if (!f->cmdLen) {
            f->op = v & 31;
            f->cmdNeed = fdcCommandLength(f->op);
            memset(f->cmd, 0, sizeof f->cmd);
            if (!f->cmdNeed) {
                uint8_t r = 0x80;
                fdcResult(f, &r, 1);
                return;
            }
        }
        f->cmd[f->cmdLen++] = v;
        if (f->cmdLen >= f->cmdNeed) fdcExecute(m);
        return;
    }
    if (m->now < f->when) return;
    unsigned drive = fdcDrive(f), cyl = f->cyl[drive];
    Disk *d = &m->disk[drive];
    if (f->phase == FDC_FORMAT) {
        f->activity = m->now;
        f->fmt[f->index++ % sizeof f->fmt] = v;
        f->when += BYTE_US;
        if (f->index < f->length) return;
        if (!diskFormat(d, cyl, fdcHead(f), f->n & 7, f->length / 4, f->cmd[4], f->cmd[5], f->fmt)) {
            f->st0 |= 0x40;
            f->st1 |= 0x10;
        }
        const uint8_t *last = f->fmt + f->length - 4;
        f->c = last[0]; f->h = last[1]; f->r = last[2]; f->n = last[3];
        fdcEnd(f, fdcNextIndex(rawTrack(m, drive, cyl, fdcHead(f)), m->now));
        return;
    }
    if (f->phase != FDC_WRITE) return;
    f->activity = m->now;
    uint64_t at = f->when;
    if (f->op >= OP_SCAN_EQ) {
        uint8_t x = fdcDiskByte(m);
        if (v != 0xff && x != 0xff && x != v) {
            bool pass = f->op == OP_SCAN_LOW ? x < v : f->op == OP_SCAN_HIGH && x > v;
            if (f->scanHit == 1) f->scanHit = pass ? 2 : 0;
        }
    } else {
        Sector *s = fdcSector(m);
        if (s && f->index < s->size) {
            uint8_t *p = d->t[cyl][fdcHead(f)].data + s->offset;
            uint32_t want = s->n > 7 ? s->size : 128u << s->n;
            for (uint32_t i = f->index; i < s->size; i += want) p[i] = v;
            uint8_t mark = f->op == OP_WRITE_DELETED ? 0x40 : 0;
            if (!f->index) {
                s->st1 &= ~0x20;
                s->st2 = (uint8_t)((s->st2 & ~0x60) | mark);
                d->modified = true;
            }
            d->dirty = true;
            if (f->index + 1 == f->length) d->revision++;
        }
    }
    f->when += BYTE_US;
    if (++f->index >= f->length) fdcSectorEnd(m, at);
}

static void fdcMotor(Machine *m, bool on) {
    FDC *f = &m->fdc;
    fdcSync(m);
    f->motor = on;
    if (!on && f->phase != FDC_COMMAND && f->phase != FDC_RESULT && f->phase != FDC_FINISH) {
        f->st0 |= 0x48;
        fdcEnd(f, m->now + 32);
    }
}

static bool fdcBusy(const Machine *m) {
    const FDC *f = &m->fdc;
    return f->motor && f->activity && m->now - f->activity < 300000;
}
