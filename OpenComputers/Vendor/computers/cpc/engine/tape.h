// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "machine.h"

#define TAPE_MS 7000

enum { TP_NEXT, TP_PILOT, TP_SYNC1, TP_SYNC2, TP_DATA, TP_PULSES, TP_DIRECT, TP_CSW, TP_PAUSE_EDGE, TP_PAUSE, TP_GEN_PILOT, TP_GEN_DATA };

static uint32_t tapeBlockSize(const uint8_t *p, uint32_t room) {
    if (!room) return 0;
#define NEED(n) if (room < (uint32_t)(n)) return 0
    uint64_t n;
    switch (p[0]) {
    case 0x10: NEED(5); n = 5 + rd16(p + 3); break;
    case 0x11: NEED(19); n = 19 + rd24(p + 16); break;
    case 0x12: n = 5; break;
    case 0x13: NEED(2); n = 2 + p[1] * 2u; break;
    case 0x14: NEED(11); n = 11 + rd24(p + 8); break;
    case 0x15: NEED(9); n = 9 + rd24(p + 6); break;
    case 0x16:
    case 0x17: NEED(5); n = 1 + (uint64_t)rd32(p + 1); break;
    case 0x18:
    case 0x19:
    case 0x2a:
    case 0x2b: NEED(5); n = 5 + (uint64_t)rd32(p + 1); break;
    case 0x20: n = 3; break;
    case 0x21: NEED(2); n = 2 + p[1]; break;
    case 0x22:
    case 0x25:
    case 0x27: n = 1; break;
    case 0x23:
    case 0x24: n = 3; break;
    case 0x26: NEED(3); n = 3 + rd16(p + 1) * 2u; break;
    case 0x28: NEED(3); n = 3 + rd16(p + 1); break;
    case 0x30: NEED(2); n = 2 + p[1]; break;
    case 0x31: NEED(3); n = 3 + p[2]; break;
    case 0x32: NEED(3); n = 3 + rd16(p + 1); break;
    case 0x33: NEED(2); n = 2 + p[1] * 3u; break;
    case 0x34: n = 9; break;
    case 0x35: NEED(21); n = 21 + (uint64_t)rd32(p + 17); break;
    case 0x40: NEED(5); n = 5 + (uint64_t)rd24(p + 2); break;
    case 0x5a: n = 10; break;
    default: NEED(5); n = 5 + (uint64_t)rd32(p + 1);
    }
#undef NEED
    return n > room ? 0 : (uint32_t)n;
}

static uint32_t tapeGenTables(const uint8_t *b, uint32_t length, uint32_t *pilotRuns, uint32_t *dataDefs, uint32_t *stream) {
    if (length < 19) return 0;
    uint32_t totp = rd32(b + 7), npp = b[11], asp = b[12] ? b[12] : 256;
    uint32_t totd = rd32(b + 13), npd = b[17], asd = b[18] ? b[18] : 256;
    uint64_t at = 19;
    *pilotRuns = *dataDefs = *stream = 0;
    if (totp) {
        at += (uint64_t)asp * (1 + 2 * npp);
        *pilotRuns = (uint32_t)at;
        at += (uint64_t)totp * 3;
    }
    if (at > length) return 0;
    if (totd) {
        *dataDefs = (uint32_t)at;
        at += (uint64_t)asd * (1 + 2 * npd);
        *stream = (uint32_t)at;
        uint32_t bits = 0;
        while ((1u << bits) < asd) bits++;
        at += ((uint64_t)totd * bits + 7) / 8;
    }
    return at > length ? 0 : (uint32_t)at;
}

static int tapeCheck(const uint8_t *p, uint32_t size, uint32_t *valid) {
    if (size < 10 || memcmp(p, "ZXTape!\x1a", 8)) return NWC_UNSUPPORTED;
    uint32_t at = 10, blocks = 0;
    while (at < size) {
        uint32_t n = tapeBlockSize(p + at, size - at);
        if (!n) break;
        if (p[at] == 0x18 && (n < 15 || p[at + 10] != 1)) return NWC_UNSUPPORTED;
        if (p[at] == 0x19) {
            uint32_t a, b, c;
            if (!tapeGenTables(p + at, n, &a, &b, &c)) break;
        }
        if ((p[at] >= 0x10 && p[at] < 0x20)) blocks++;
        at += n;
    }
    *valid = at;
    return blocks ? NWC_OK : NWC_DAMAGED;
}

static void tapeRewind(Tape *t, uint64_t now) {
    t->time = now;
    t->ended = !t->data;
    t->level = false;
    t->block = t->next = 10;
    t->stage = TP_NEXT;
    t->type = 0;
    t->remain = 0;
    t->loopCount = t->callCount = t->pulses = 0;
}

static void tapeClear(Tape *t) {
    free(t->data);
    bool motor = t->motor;
    uint64_t now = t->time;
    memset(t, 0, sizeof *t);
    t->ended = true;
    t->motor = motor;
    t->time = now;
}

static int tapeOpen(Tape *t, const char *path, uint64_t now) {
    uint8_t *p;
    uint32_t n, valid = 0;
    int e = readFile(path, 4u * 1024 * 1024, &p, &n);
    if (e) return e;
    e = tapeCheck(p, n, &valid);
    if (e) {
        free(p);
        return e;
    }
    bool motor = t->motor;
    tapeClear(t);
    t->data = p;
    t->size = valid;
    t->id = hashBytes(p, n, HASH_START);
    t->motor = motor;
    snprintf(t->path, sizeof t->path, "%s", path);
    tapeRewind(t, now);
    return NWC_OK;
}

static uint32_t tapeBlockAt(const Tape *t, int32_t index) {
    uint32_t at = 10;
    while (index > 0 && at < t->size) {
        uint32_t n = tapeBlockSize(t->data + at, t->size - at);
        if (!n) return t->size;
        at += n;
        index--;
    }
    return index < 0 ? t->size : at;
}

static int32_t tapeIndexOf(const Tape *t, uint32_t position) {
    uint32_t at = 10;
    int32_t i = 0;
    while (at < position) {
        uint32_t n = tapeBlockSize(t->data + at, t->size - at);
        if (!n) break;
        at += n;
        i++;
    }
    return i;
}

static void tapeData(Tape *t, uint32_t at, uint32_t n, uint8_t bits) {
    t->dataPos = at;
    t->dataLen = n;
    t->lastBits = bits && bits <= 8 ? bits : 8;
    t->bit = 0;
    t->half = 0;
}

static bool tapeOpenBlock(Tape *t) {
    if (t->next >= t->size) return false;
    const uint8_t *b = t->data + t->next;
    uint32_t n = tapeBlockSize(b, t->size - t->next);
    if (!n) return false;
    t->block = t->next;
    t->next = t->block + n;
    t->type = b[0];
    t->pause = 0;
    switch (b[0]) {
    case 0x10:
        t->pause = rd16(b + 1);
        tapeData(t, t->block + 5, rd16(b + 3), 8);
        t->pulseLen = 2168;
        t->pulses = t->dataLen && b[5] < 128 ? 8063 : 3223;
        t->sync1 = 667; t->sync2 = 735; t->zero = 855; t->one = 1710;
        t->stage = TP_PILOT;
        break;
    case 0x11:
        t->pulseLen = rd16(b + 1);
        t->sync1 = rd16(b + 3); t->sync2 = rd16(b + 5); t->zero = rd16(b + 7); t->one = rd16(b + 9);
        t->pulses = rd16(b + 11);
        t->pause = rd16(b + 14);
        tapeData(t, t->block + 19, rd24(b + 16), b[13]);
        t->stage = TP_PILOT;
        break;
    case 0x12:
        t->pulseLen = rd16(b + 1);
        t->pulses = rd16(b + 3);
        t->dataLen = 0;
        t->stage = TP_PILOT;
        break;
    case 0x13:
        t->dataPos = t->block + 2;
        t->pulses = b[1];
        t->stage = TP_PULSES;
        break;
    case 0x14:
        t->zero = rd16(b + 1); t->one = rd16(b + 3);
        t->pause = rd16(b + 6);
        tapeData(t, t->block + 11, rd24(b + 8), b[5]);
        t->stage = TP_DATA;
        break;
    case 0x15:
        t->zero = rd16(b + 1);
        t->pause = rd16(b + 3);
        tapeData(t, t->block + 9, rd24(b + 6), b[5]);
        t->stage = TP_DIRECT;
        break;
    case 0x18:
        t->pause = rd16(b + 5);
        t->zero = rd24(b + 7);
        t->dataPos = t->block + 15;
        t->dataLen = n - 15;
        t->stage = TP_CSW;
        break;
    case 0x19: {
        uint32_t runs, defs, stream;
        if (!tapeGenTables(b, n, &runs, &defs, &stream)) break;
        t->pause = rd16(b + 5);
        t->symPos = t->symIndex = t->symRep = t->symPulse = 0;
        t->stage = runs ? TP_GEN_PILOT : TP_GEN_DATA;
        break;
    }
    case 0x20:
        t->pause = rd16(b + 1);
        t->stage = t->pause ? TP_PAUSE_EDGE : TP_NEXT;
        break;
    case 0x23:
        t->next = tapeBlockAt(t, tapeIndexOf(t, t->block) + (int16_t)rd16(b + 1));
        break;
    case 0x24:
        t->loopStart = t->next;
        t->loopCount = rd16(b + 1);
        break;
    case 0x25:
        if (t->loopCount > 1) {
            t->loopCount--;
            t->next = t->loopStart;
        } else {
            t->loopCount = 0;
        }
        break;
    case 0x26:
        t->callPos = t->block;
        t->callIndex = 0;
        t->callCount = rd16(b + 1);
        if (t->callCount) t->next = tapeBlockAt(t, tapeIndexOf(t, t->block) + (int16_t)rd16(b + 3));
        break;
    case 0x27:
        if (t->callCount) {
            const uint8_t *k = t->data + t->callPos;
            if (++t->callIndex < t->callCount) {
                t->next = tapeBlockAt(t, tapeIndexOf(t, t->callPos) + (int16_t)rd16(k + 3 + t->callIndex * 2));
            } else {
                t->next = t->callPos + tapeBlockSize(k, t->size - t->callPos);
                t->callCount = 0;
            }
        }
        break;
    case 0x2b:
        t->level = rd32(b + 1) && b[5];
        break;
    default: break;
    }
    return true;
}

static void tapePulse(Tape *t, uint32_t length) {
    t->level = !t->level;
    t->remain += (int64_t)length * 2;
}

static void tapeGenerate(Tape *t, bool pilot) {
    const uint8_t *b = t->data + t->block;
    uint32_t runs, defs, stream;
    if (!tapeGenTables(b, t->next > t->block ? t->next - t->block : 0, &runs, &defs, &stream)) {
        t->stage = TP_NEXT;
        return;
    }
    uint32_t total = pilot ? rd32(b + 7) : rd32(b + 13), width = pilot ? b[11] : b[17];
    uint32_t alphabet = pilot ? b[12] : b[18], symbol, repeat = 1;
    if (!alphabet) alphabet = 256;
    if (t->symIndex >= total) {
        t->stage = pilot ? TP_GEN_DATA : TP_PAUSE_EDGE;
        t->symIndex = t->symRep = t->symPulse = 0;
        return;
    }
    if (pilot) {
        const uint8_t *r = b + runs + t->symIndex * 3;
        symbol = r[0];
        repeat = rd16(r + 1);
    } else {
        uint32_t bits = 0;
        while ((1u << bits) < alphabet) bits++;
        uint64_t at = (uint64_t)t->symIndex * bits;
        symbol = 0;
        for (uint32_t i = 0; i < bits; i++, at++) symbol = symbol << 1 | (b[stream + at / 8] >> (7 - at % 8) & 1);
    }
    const uint8_t *d = b + (pilot ? 19 : defs) + (symbol < alphabet ? symbol : 0) * (1 + 2 * width);
    uint32_t length = t->symPulse < width ? rd16(d + 1 + t->symPulse * 2) : 0;
    if (length && repeat) {
        if (!t->symPulse) {
            uint8_t edge = d[0] & 3;
            if (edge == 0) t->level = !t->level;
            else if (edge > 1) t->level = edge == 3;
            t->remain += (int64_t)length * 2;
        } else {
            tapePulse(t, length);
        }
        t->symPulse++;
        return;
    }
    t->symPulse = 0;
    if (++t->symRep >= repeat) {
        t->symRep = 0;
        t->symIndex++;
    }
}

static bool tapeAdvance(Tape *t) {
    const uint8_t *d = t->data;
    switch (t->stage) {
    case TP_NEXT: return tapeOpenBlock(t);
    case TP_PILOT:
        if (t->pulses) {
            t->pulses--;
            tapePulse(t, t->pulseLen);
        } else {
            t->stage = t->type == 0x12 ? TP_NEXT : TP_SYNC1;
        }
        return true;
    case TP_SYNC1:
        if (t->sync1) tapePulse(t, t->sync1);
        t->stage = TP_SYNC2;
        return true;
    case TP_SYNC2:
        if (t->sync2) tapePulse(t, t->sync2);
        t->stage = TP_DATA;
        return true;
    case TP_DATA: {
        if (!t->dataLen) {
            t->stage = TP_PAUSE_EDGE;
            return true;
        }
        uint32_t len = d[t->dataPos] >> (7 - t->bit) & 1 ? t->one : t->zero;
        tapePulse(t, len);
        if (t->half ^= 1) return true;
        if (++t->bit >= (t->dataLen == 1 ? t->lastBits : 8)) {
            t->bit = 0;
            t->dataPos++;
            t->dataLen--;
        }
        return true;
    }
    case TP_PULSES:
        if (!t->pulses) {
            t->stage = TP_NEXT;
            return true;
        }
        t->pulses--;
        tapePulse(t, rd16(d + t->dataPos));
        t->dataPos += 2;
        return true;
    case TP_DIRECT:
        if (!t->dataLen) {
            t->stage = TP_PAUSE_EDGE;
            return true;
        }
        t->level = d[t->dataPos] >> (7 - t->bit) & 1;
        t->remain += (int64_t)t->zero * 2;
        if (++t->bit >= (t->dataLen == 1 ? t->lastBits : 8)) {
            t->bit = 0;
            t->dataPos++;
            t->dataLen--;
        }
        return true;
    case TP_CSW: {
        if (!t->dataLen || !t->zero) {
            t->stage = TP_PAUSE_EDGE;
            return true;
        }
        uint32_t n = d[t->dataPos++];
        t->dataLen--;
        if (!n) {
            if (t->dataLen < 4) {
                t->dataLen = 0;
                return true;
            }
            n = rd32(d + t->dataPos);
            t->dataPos += 4;
            t->dataLen -= 4;
        }
        t->level = !t->level;
        t->remain += (int64_t)((uint64_t)n * 7000000 / t->zero);
        return true;
    }
    case TP_PAUSE_EDGE:
        if (!t->pause) {
            t->stage = TP_NEXT;
            return true;
        }
        tapePulse(t, 3500);
        t->stage = TP_PAUSE;
        return true;
    case TP_PAUSE:
        t->level = false;
        t->remain += (int64_t)(t->pause - 1) * TAPE_MS;
        t->pause = 0;
        t->stage = TP_NEXT;
        return true;
    case TP_GEN_PILOT: tapeGenerate(t, true); return true;
    case TP_GEN_DATA: tapeGenerate(t, false); return true;
    default: return false;
    }
}

static void tapeSync(Machine *m) {
    Tape *t = &m->tape;
    int64_t span = (int64_t)(m->now - t->time);
    t->time = m->now;
    if (!t->motor || t->ended || !t->data) return;
    t->remain -= span * 7;
    int idle = 0;
    while (t->remain <= 0) {
        int64_t before = t->remain;
        if (!tapeAdvance(t) || idle > 20000) {
            t->ended = true;
            t->level = false;
            t->remain = 0;
            return;
        }
        idle = t->remain == before ? idle + (t->type == 0x23 || t->type == 0x26 || t->type == 0x27 ? 500 : 1) : 0;
    }
}

static void tapeMotor(Machine *m, bool on) {
    if (m->tape.motor == on) return;
    tapeSync(m);
    m->tape.motor = on;
}

static bool tapeBusy(const Machine *m) {
    return m->tape.motor && !m->tape.ended && m->tape.data;
}
