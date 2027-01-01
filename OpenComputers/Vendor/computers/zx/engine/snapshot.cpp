// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "machine.hpp"
#include "../../common/NWComputer.h"
#include <zlib.h>

namespace nwzx {

u32 checksum(const u8 *data, size_t size) { return u32(crc32(0, data, uInt(size))); }

bool expand(const u8 *data, size_t size, Bytes &out, size_t limit) {
    out.clear();
    z_stream z{};
    z.next_in = const_cast<Bytef *>(data);
    z.avail_in = uInt(size);
    if (inflateInit(&z) != Z_OK) return false;
    int r = Z_OK;
    while (r == Z_OK && out.size() < limit) {
        size_t at = out.size();
        out.resize(std::min(limit, at + 65536));
        z.next_out = &out[at];
        z.avail_out = uInt(out.size() - at);
        r = inflate(&z, Z_NO_FLUSH);
        out.resize(out.size() - z.avail_out);
        if (r == Z_OK && z.avail_out && !z.avail_in) break;
    }
    inflateEnd(&z);
    return r == Z_STREAM_END;
}

static void setPair(u8 *g, int at, u16 v) {
    g[at] = u8(v >> 8);
    g[at + 1] = u8(v);
}

static int readSna(const u8 *d, size_t size, Snapshot &s) {
    if (size != 49179 && size != 131103 && size != 147487) return NWC_DAMAGED;
    s.i = d[0];
    setPair(s.alt, 4, get16(d + 1));
    setPair(s.alt, 2, get16(d + 3));
    setPair(s.alt, 0, get16(d + 5));
    s.alt[6] = d[7];
    s.alt[7] = d[8];
    setPair(s.g, 4, get16(d + 9));
    setPair(s.g, 2, get16(d + 11));
    setPair(s.g, 0, get16(d + 13));
    setPair(s.g, 10, get16(d + 15));
    setPair(s.g, 8, get16(d + 17));
    s.iff1 = s.iff2 = d[19] & 4;
    s.r = d[20];
    s.g[6] = d[21];
    s.g[7] = d[22];
    s.sp = get16(d + 23);
    s.im = d[25] & 3;
    s.border = d[26] & 7;
    const u8 *m = d + 27;
    auto put = [&](int bank, const u8 *from) {
        memcpy(s.ram[size_t(bank)].data(), from, 16384);
        s.present[bank] = true;
    };
    put(5, m);
    put(2, m + 16384);
    if (size == 49179) {
        s.model = Model::K48;
        put(0, m + 32768);
        if (s.sp < 0x4000) return NWC_DAMAGED;
        auto peek = [&](u16 a) { return m[(a - 0x4000) % 49152]; };
        s.pc = u16(peek(s.sp) | peek(u16(s.sp + 1) < 0x4000 ? 0x4000 : u16(s.sp + 1)) << 8);
        s.sp += 2;
        return NWC_OK;
    }
    s.model = Model::K128;
    s.pc = get16(d + 49179);
    s.page = d[49181];
    int current = s.page & 7;
    put(current, m + 32768);
    const u8 *rest = d + 49183;
    const u8 *end = d + size;
    for (int b = 0; b < 8; b++) {
        if (b == 5 || b == 2 || b == current) continue;
        if (end - rest < 16384) break;
        put(b, rest);
        rest += 16384;
    }
    return NWC_OK;
}

static bool unrle(const u8 *p, const u8 *end, u8 *out, size_t want) {
    size_t n = 0;
    while (n < want && p < end) {
        if (end - p >= 4 && p[0] == 0xED && p[1] == 0xED) {
            for (unsigned k = 0; k < p[2] && n < want; k++) out[n++] = p[3];
            p += 4;
        } else {
            out[n++] = *p++;
        }
    }
    return n == want;
}

static int readZ80(const u8 *d, size_t size, Snapshot &s) {
    if (size < 31) return NWC_DAMAGED;
    u8 flags = d[12] == 255 ? 1 : d[12];
    s.g[7] = d[0];
    s.g[6] = d[1];
    setPair(s.g, 0, get16(d + 2));
    setPair(s.g, 4, get16(d + 4));
    s.pc = get16(d + 6);
    s.sp = get16(d + 8);
    s.i = d[10];
    s.r = u8((d[11] & 0x7F) | flags << 7);
    s.border = flags >> 1 & 7;
    setPair(s.g, 2, get16(d + 13));
    setPair(s.alt, 0, get16(d + 15));
    setPair(s.alt, 2, get16(d + 17));
    setPair(s.alt, 4, get16(d + 19));
    s.alt[7] = d[21];
    s.alt[6] = d[22];
    setPair(s.g, 10, get16(d + 23));
    setPair(s.g, 8, get16(d + 25));
    s.iff1 = d[27];
    s.iff2 = d[28];
    s.im = d[29] & 3;
    static constexpr s8 sticks[4] = {s8(Stick::Cursor), s8(Stick::Kempston), s8(Stick::Sinclair2), s8(Stick::Sinclair1)};
    s.stick = sticks[d[29] >> 6];
    if (s.pc) {
        Bytes all(49152);
        if (flags & 0x20) {
            if (!unrle(d + 30, d + size, all.data(), all.size())) return NWC_DAMAGED;
        } else {
            if (size < 30 + 49152) return NWC_DAMAGED;
            memcpy(all.data(), d + 30, 49152);
        }
        static constexpr int banks[3] = {5, 2, 0};
        for (int n = 0; n < 3; n++) {
            memcpy(s.ram[size_t(banks[n])].data(), &all[size_t(n) * 16384], 16384);
            s.present[banks[n]] = true;
        }
        return NWC_OK;
    }
    unsigned extra = size >= 32 ? get16(d + 30) : 0;
    if ((extra != 23 && extra != 54 && extra != 55) || size < 32 + extra) return NWC_DAMAGED;
    s.pc = get16(d + 32);
    u8 kind = d[34];
    bool second = extra == 23, changed = d[37] & 0x80;
    if (second ? kind <= 2 : kind <= 3) s.model = Model::K48;
    else if (second ? kind <= 4 : kind <= 6) s.model = changed ? Model::Plus2 : Model::K128;
    else if (kind == 7 || kind == 8) s.model = changed ? Model::Plus2A : Model::Plus3;
    else if (kind == 9) s.model = Model::Pentagon;
    else if (kind == 12) s.model = Model::Plus2;
    else if (kind == 13) s.model = Model::Plus2A;
    else return NWC_UNSUPPORTED;
    s.page = d[35];
    s.toneSelect = d[38];
    memcpy(s.toneReg, d + 39, 16);
    s.tone = s.model != Model::K48;
    if (extra == 55) s.page3 = d[86];
    if (!second) {
        u32 quarter = kTimings[int(s.model)].line * kTimings[int(s.model)].lines / 4;
        u32 low = std::min<u32>(get16(d + 55), quarter - 1);
        s.t = ((d[57] + 1u) % 4) * quarter + quarter - 1 - low;
    }
    size_t at = 32 + extra;
    bool any = false;
    while (size - at >= 3) {
        unsigned length = get16(d + at);
        int id = d[at + 2];
        at += 3;
        bool plain = length == 0xFFFF;
        size_t take = plain ? 16384 : length;
        if (take > size - at) return NWC_DAMAGED;
        int bank = -1;
        if (s.model == Model::K48) bank = id == 4 ? 2 : id == 5 ? 0 : id == 8 ? 5 : -1;
        else if (id >= 3 && id <= 10) bank = id - 3;
        if (bank >= 0) {
            u8 *to = s.ram[size_t(bank)].data();
            if (plain) memcpy(to, d + at, 16384);
            else if (!unrle(d + at, d + at + take, to, 16384)) return NWC_DAMAGED;
            s.present[bank] = any = true;
        }
        at += take;
    }
    return any ? NWC_OK : NWC_DAMAGED;
}

static int readSzx(const u8 *d, size_t size, Snapshot &s) {
    if (size < 8) return NWC_DAMAGED;
    switch (d[6]) {
    case 0:
    case 1: s.model = Model::K48; break;
    case 2: s.model = Model::K128; break;
    case 3: s.model = Model::Plus2; break;
    case 4: s.model = Model::Plus2A; break;
    case 5:
    case 6: s.model = Model::Plus3; break;
    case 7: s.model = Model::Pentagon; break;
    default: return NWC_UNSUPPORTED;
    }
    size_t at = 8;
    bool cpu = false, memory = false;
    while (size - at >= 8) {
        const u8 *id = d + at;
        u32 length = get32(d + at + 4);
        at += 8;
        if (length > size - at) return NWC_DAMAGED;
        const u8 *p = d + at;
        at += length;
        if (!memcmp(id, "Z80R", 4)) {
            if (length < 37) return NWC_DAMAGED;
            s.g[6] = p[0];
            s.g[7] = p[1];
            for (int n = 0; n < 3; n++) {
                setPair(s.g, n * 2, get16(p + 2 + n * 2));
                setPair(s.alt, n * 2, get16(p + 10 + n * 2));
            }
            s.alt[6] = p[8];
            s.alt[7] = p[9];
            setPair(s.g, 8, get16(p + 16));
            setPair(s.g, 10, get16(p + 18));
            s.sp = get16(p + 20);
            s.pc = get16(p + 22);
            s.i = p[24];
            s.r = p[25];
            s.iff1 = p[26];
            s.iff2 = p[27];
            s.im = p[28];
            s.t = get32(p + 29);
            s.hold = p[34] & 1;
            s.halted = p[34] & 2;
            s.wz = get16(p + 35);
            cpu = true;
        } else if (!memcmp(id, "SPCR", 4)) {
            if (length < 4) return NWC_DAMAGED;
            s.border = p[0] & 7;
            s.page = p[1];
            s.page3 = p[2];
            s.fe = p[3];
        } else if (!memcmp(id, "RAMP", 4)) {
            if (length < 3) return NWC_DAMAGED;
            if (p[2] > 7) continue;
            auto &to = s.ram[p[2]];
            if (p[0] & 1) {
                Bytes out;
                if (!expand(p + 3, length - 3, out, 16385) || out.size() != 16384) return NWC_DAMAGED;
                to = std::move(out);
            } else {
                if (length - 3 != 16384) return NWC_DAMAGED;
                memcpy(to.data(), p + 3, 16384);
            }
            s.present[p[2]] = memory = true;
        } else if (!memcmp(id, "AY\0\0", 4)) {
            if (length < 18) return NWC_DAMAGED;
            s.tone = true;
            s.toneSelect = p[1];
            memcpy(s.toneReg, p + 2, 16);
        } else if (!memcmp(id, "JOY\0", 4)) {
            if (length < 6) return NWC_DAMAGED;
            static constexpr s8 sticks[5] = {s8(Stick::Kempston), -1, s8(Stick::Cursor), s8(Stick::Sinclair1), s8(Stick::Sinclair2)};
            if (p[4] < 5) s.stick = sticks[p[4]];
        } else if (!memcmp(id, "TAPE", 4)) {
            if (length < 28) return NWC_DAMAGED;
            s.tapeBlock = get16(p);
            if (!(p[2] & 1)) continue;
            u32 real = get32(p + 4);
            if (p[2] & 2) {
                if (real > (64u << 20) || !expand(p + 28, length - 28, s.tape, real)) return NWC_DAMAGED;
            } else {
                s.tape.assign(p + 28, p + length);
            }
        }
    }
    return cpu && memory ? NWC_OK : NWC_DAMAGED;
}

int readSnapshot(const u8 *data, size_t size, const std::string &extension, Snapshot &out) {
    if (size >= 4 && !memcmp(data, "ZXST", 4)) return readSzx(data, size, out);
    if (extension == "sna") return readSna(data, size, out);
    if (extension == "z80") return readZ80(data, size, out);
    return NWC_UNSUPPORTED;
}

}
