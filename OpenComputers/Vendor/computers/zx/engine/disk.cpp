// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "disk.hpp"

namespace nwzx {

static constexpr size_t kLargestSector = 32768;

bool Disk::parse(const u8 *data, size_t size) {
    *this = Disk();
    bool ok;
    if (size >= 8 && (!memcmp(data, "MV - CPC", 8) || !memcmp(data, "EXTENDED", 8))) ok = parseTracks(data, size);
    else if (size >= 9 && !memcmp(data, "SINCLAIR", 8)) ok = parseFiles(data, size);
    else ok = parseBeta(data, size);
    if (!ok) *this = Disk();
    touched.assign(tracks.size(), false);
    return ok;
}

bool Disk::parseTracks(const u8 *data, size_t size) {
    if (size < 0x200) return false;
    bool extended = data[0] == 'E';
    unsigned c = data[0x30], h = data[0x31];
    if (!c || c > 100 || !h || h > 2) return false;
    kind = Plus3;
    cylinders = c;
    sides = h;
    tracks.resize(size_t(c) * h);
    size_t at = 0x100;
    size_t found = 0;
    for (size_t n = 0; n < tracks.size() && at < size; n++) {
        size_t span = extended ? size_t(0x34 + n < 0x100 ? data[0x34 + n] : 0) * 256 : get16(data + 0x32);
        if (!span) {
            if (extended) continue;
            return false;
        }
        size_t end = std::min(size, at + span);
        if (end - at >= 0x100 && !memcmp(data + at, "Track-Info", 10)) {
            const u8 *head = data + at;
            unsigned count = std::min<unsigned>(head[0x15], 29);
            size_t body = at + 0x100;
            for (unsigned s = 0; s < count; s++) {
                const u8 *info = head + 0x18 + s * 8;
                Sector x{info[0], info[1], info[2], info[3], u8(info[4] & 0x25), u8(info[5] & 0x61), {}};
                size_t length = extended ? get16(info + 6) : (head[0x14] < 8 ? size_t(128) << head[0x14] : 0);
                length = std::min(length, kLargestSector);
                size_t have = body < end ? std::min(length, end - body) : 0;
                x.data.assign(data + body, data + body + have);
                x.data.resize(length);
                body += length;
                if (body > end) body = end;
                tracks[n].sectors.push_back(std::move(x));
                found++;
            }
        }
        at += span;
    }
    return found > 0;
}

bool Disk::parseBeta(const u8 *data, size_t size) {
    if (size < 0x900 || size > 256u * 16 * 2 * 86 || data[0x8E7] != 0x10) return false;
    kind = Beta;
    u8 type = data[0x8E3];
    sides = type == 0x18 || type == 0x19 ? 1 : 2;
    cylinders = type == 0x17 || type == 0x19 ? 40 : 80;
    cylinders = std::max(cylinders, unsigned((size + 4096 * sides - 1) / (4096 * sides)));
    if (cylinders > 86 * (sides == 1 ? 2 : 1)) return false;
    tracks.resize(size_t(cylinders) * sides);
    for (size_t t = 0; t < tracks.size(); t++) {
        for (unsigned s = 0; s < 16; s++) {
            Sector x{u8(t / sides), 0, u8(s + 1), 1, 0, 0, Bytes(256)};
            size_t at = (t * 16 + s) * 256;
            if (at < size) memcpy(x.data.data(), data + at, std::min<size_t>(256, size - at));
            tracks[t].sectors.push_back(std::move(x));
        }
    }
    return true;
}

bool Disk::parseFiles(const u8 *data, size_t size) {
    unsigned count = data[8];
    size_t body = 9 + size_t(count) * 14;
    if (count > 128 || body > size) return false;
    Bytes image(655360);
    unsigned free = 16;
    size_t at = body;
    for (unsigned n = 0; n < count; n++) {
        const u8 *entry = data + 9 + n * 14;
        unsigned length = entry[13];
        if (free + length > 2560 || at + length * 256 > size) return false;
        memcpy(&image[n * 16], entry, 14);
        image[n * 16 + 14] = u8(free % 16);
        image[n * 16 + 15] = u8(free / 16);
        memcpy(&image[free * 256], data + at, length * 256);
        at += length * 256;
        free += length;
    }
    u8 *info = &image[0x800];
    info[0xE1] = u8(free % 16);
    info[0xE2] = u8(free / 16);
    info[0xE3] = 0x16;
    info[0xE4] = u8(count);
    info[0xE5] = u8(2560 - free);
    info[0xE6] = u8((2560 - free) >> 8);
    info[0xE7] = 0x10;
    memset(info + 0xEA, ' ', 9);
    memset(info + 0xF5, ' ', 8);
    return parseBeta(image.data(), image.size());
}

Bytes Disk::serialize() const {
    Bytes out;
    if (kind == Beta) {
        for (auto &t : tracks) {
            size_t at = out.size();
            out.resize(at + 4096);
            for (auto &s : t.sectors)
                if (s.r >= 1 && s.r <= 16 && s.data.size() == 256) memcpy(&out[at + (s.r - 1) * 256], s.data.data(), 256);
        }
        return out;
    }
    out.resize(0x100);
    memcpy(out.data(), "EXTENDED CPC DSK File\r\nDisk-Info\r\nNW-Emuji", 42);
    out[0x30] = u8(cylinders);
    out[0x31] = u8(sides);
    for (size_t n = 0; n < tracks.size(); n++) {
        auto &t = tracks[n];
        if (t.sectors.empty()) continue;
        size_t at = out.size();
        out.resize(at + 0x100);
        memcpy(&out[at], "Track-Info\r\n", 12);
        out[at + 0x10] = u8(n / sides);
        out[at + 0x11] = u8(n % sides);
        out[at + 0x14] = t.sectors[0].n;
        out[at + 0x15] = u8(t.sectors.size());
        out[at + 0x16] = 0x4E;
        out[at + 0x17] = 0xE5;
        for (size_t s = 0; s < t.sectors.size(); s++) {
            auto &x = t.sectors[s];
            u8 info[8] = {x.c, x.h, x.r, x.n, x.st1, x.st2, u8(x.data.size()), u8(x.data.size() >> 8)};
            memcpy(&out[at + 0x18 + s * 8], info, 8);
            out.insert(out.end(), x.data.begin(), x.data.end());
        }
        out.resize((out.size() + 255) & ~size_t(255));
        size_t pages = (out.size() - at) / 256;
        if (0x34 + n < 0x100) out[0x34 + n] = u8(std::min<size_t>(pages, 255));
    }
    return out;
}

void Disk::compare(const Disk &original) {
    for (size_t n = 0; n < tracks.size(); n++) touched[n] = n >= original.tracks.size() || !(tracks[n] == original.tracks[n]);
}

void Disk::save(Saver &s) {
    u16 count = u16(std::count(touched.begin(), touched.end(), true));
    s(count);
    for (u16 n = 0; n < tracks.size(); n++) {
        if (!touched[n]) continue;
        s(n);
        u8 sectors = u8(tracks[n].sectors.size());
        s(sectors);
        for (auto &x : tracks[n].sectors) {
            u8 info[6] = {x.c, x.h, x.r, x.n, x.st1, x.st2};
            s.bytes(info, 6);
            u16 size = u16(x.data.size());
            s(size);
            s.bytes(x.data.data(), size);
        }
    }
}

bool Disk::load(Loader &s) {
    u16 count = 0;
    s(count);
    for (u16 k = 0; k < count; k++) {
        u16 n = 0;
        u8 sectors = 0;
        s(n);
        s(sectors);
        if (!s.ok || n >= tracks.size() || sectors > 64) return false;
        Track t;
        for (u8 m = 0; m < sectors; m++) {
            u8 info[6] = {};
            u16 size = 0;
            s.bytes(info, 6);
            s(size);
            if (!s.ok || size > kLargestSector || s.size - s.at < size) return false;
            Sector x{info[0], info[1], info[2], info[3], info[4], info[5], Bytes(size)};
            s.bytes(x.data.data(), size);
            t.sectors.push_back(std::move(x));
        }
        tracks[n] = std::move(t);
        touched[n] = true;
    }
    return s.ok;
}

void Fdc::reset() {
    Disk *a = drive[0], *b = drive[1];
    *this = Fdc();
    drive[0] = a;
    drive[1] = b;
}

u32 Fdc::angle(const Track &t, size_t n) {
    u32 at = 146;
    u32 total = at;
    for (auto &s : t.sectors) total += 62 + u32(s.data.size());
    u32 gap = total < kTrack ? std::min<u32>(82, (kTrack - total) / u32(t.sectors.size() + 1)) : 0;
    for (size_t k = 0; k < n; k++) at += 62 + u32(t.sectors[k].data.size()) + gap;
    return total > kTrack ? u32(u64(at) * kTrack / (total + 1)) : at;
}

void Fdc::reply(std::initializer_list<u8> bytes) {
    results = 0;
    for (u8 b : bytes) result[results++] = b;
    taken = 0;
    phase = Result;
}

void Fdc::finish(u8 st0) {
    reply({u8(st0 | (command[1] & 7)), errors1, errors2, command[2], command[3], command[4], command[5]});
}

u8 Fdc::drive3() const {
    unsigned u = unit();
    const Disk *d = drive[u];
    u8 v = u8(command[1] & 7);
    if (d && d->kind == Disk::Plus3) {
        if (motor) v |= 0x20;
        if (d->sides == 2) v |= 0x08;
    }
    if (head[u] == 0) v |= 0x10;
    return v;
}

static bool dataCommand(u8 c) { return c == 0x06 || c == 0x0C || c == 0x05 || c == 0x09 || c == 0x02; }

void Fdc::advance(u64 t) {
    for (int u = 0; u < 2; u++) {
        if (seeking[u] && t >= seekDone[u]) {
            seeking[u] = false;
            pending[u] = 0x20;
        }
    }
    if (phase == Search && t >= due) {
        u8 c = command[0] & 0x1F;
        if (target == 0xFF) {
            finish(0x40);
        } else if (c == 0x0A) {
            Sector *s = sector();
            if (s) {
                command[2] = s->c;
                command[3] = s->h;
                command[4] = s->r;
                command[5] = s->n;
                finish(0);
            } else {
                finish(0x40);
            }
        } else {
            begin(t);
        }
    }
    if ((phase == Reading || phase == Writing) && t > due + kByte * 4) {
        errors1 |= 0x10;
        finish(0x40);
    }
}

void Fdc::search(u64 t) {
    active = t;
    u8 c = command[0] & 0x1F;
    phase = Search;
    target = 0xFF;
    Track *k = current();
    if (!k || k->sectors.empty()) {
        errors1 |= 0x01;
        due = t + u64(kByte) * kTrack * 2;
        return;
    }
    u32 now = u32((t / kByte) % kTrack);
    size_t count = k->sectors.size();
    size_t from = 0;
    while (from < count && angle(*k, from) <= now) from++;
    if (c == 0x02) from = 0;
    for (size_t n = 0; n < count; n++) {
        size_t at = (from + n) % count;
        Sector &s = k->sectors[at];
        bool match;
        if (c == 0x0A) match = true;
        else if (c == 0x0D) match = true;
        else if (c == 0x02) match = at == passes % count;
        else match = s.c == command[2] && s.h == command[3] && s.r == command[4] && s.n == command[5];
        if (!match) {
            if (c != 0x02 && s.c != command[2]) errors2 |= s.c == 0xFF ? 0x02 : 0x10;
            continue;
        }
        if (c != 0x0A && c != 0x0D) errors2 &= u8(~0x12);
        index = u32(at);
        target = 0;
        u32 there = angle(*k, at);
        u32 wait = there > now ? there - now : there + kTrack - now;
        if (c != 0x0A) wait += 44;
        due = t + u64(wait) * kByte;
        return;
    }
    errors1 |= 0x04;
    due = t + u64(kByte) * kTrack * 2;
}

void Fdc::begin(u64 t) {
    active = t;
    u8 c = command[0] & 0x1F;
    Sector *s = sector();
    if (!s) {
        errors1 |= 0x04;
        finish(0x40);
        return;
    }
    position = 0;
    if (c == 0x0D) {
        length = u32(command[3]) * 4;
        phase = Writing;
        incoming.assign(length, 0);
        due = t;
        if (!length) finish(0);
        return;
    }
    u8 n = command[5];
    length = n ? 128u << std::min<u8>(n, 8) : std::min<u32>(command[8], 128);
    if (!length) length = 128;
    length = std::min<u32>(length, kLargestSector);
    due = t;
    if (c == 0x05 || c == 0x09) {
        phase = Writing;
        incoming.assign(length, 0);
        return;
    }
    bool deleted = s->st2 & 0x40;
    if (c != 0x02 && deleted != (c == 0x0C)) {
        if (command[0] & 0x20) {
            if (command[4] == command[6]) {
                errors2 |= 0x40;
                finish(0);
            } else {
                command[4]++;
                search(t);
            }
            return;
        }
        errors2 |= 0x40;
    }
    phase = Reading;
    reads++;
}

void Fdc::complete(u64 t) {
    active = t;
    u8 c = command[0] & 0x1F;
    Disk *d = drive[unit()];
    if (c == 0x0D) {
        Track *k = current();
        if (k && d) {
            Track fresh;
            u8 n = std::min<u8>(command[2], 6);
            for (u32 s = 0; s + 4 <= length && s < 256; s += 4)
                fresh.sectors.push_back({incoming[s], incoming[s + 1], incoming[s + 2], incoming[s + 3], 0, 0, Bytes(size_t(128) << n, command[5])});
            *k = std::move(fresh);
            d->touch(cylinder, side);
        }
        finish(0);
        return;
    }
    Sector *s = sector();
    if (!s) {
        finish(0x40);
        return;
    }
    if (c == 0x05 || c == 0x09) {
        size_t size = std::min(incoming.size(), kLargestSector);
        s->data.assign(incoming.begin(), incoming.begin() + long(size));
        s->st1 = 0;
        s->st2 = c == 0x09 ? 0x40 : 0;
        d->touch(cylinder, side);
    } else if (s->st1 & 0x20) {
        errors1 |= 0x20;
        errors2 |= s->st2 & 0x20;
        if (c != 0x02) {
            finish(0x40);
            return;
        }
    }
    if ((errors2 & 0x40) && c != 0x02) {
        finish(0);
        return;
    }
    passes++;
    bool last = c == 0x02 ? passes >= command[6] : command[4] == command[6];
    if (!last) {
        command[4]++;
        search(t);
        return;
    }
    if ((command[0] & 0x80) && !(command[1] & 4) && d && d->sides == 2) {
        command[1] |= 4;
        command[3] = side = 1;
        command[4] = 1;
        search(t);
        return;
    }
    errors1 |= 0x80;
    finish(0x40);
}

void Fdc::execute(u64 t) {
    active = t;
    u8 c = command[0] & 0x1F;
    unsigned u = given > 1 ? unit() : 0;
    errors1 = errors2 = 0;
    passes = 0;
    first = false;
    switch (c) {
    case 0x03: phase = Idle; return;
    case 0x04: reply({drive3()}); return;
    case 0x08:
        for (int k = 0; k < 2; k++) {
            if (!pending[k]) continue;
            u8 st0 = u8(pending[k] | k);
            pending[k] = 0;
            reply({st0, head[k]});
            return;
        }
        reply({0x80});
        return;
    case 0x07:
    case 0x0F: {
        u8 to = c == 0x07 ? 0 : std::min<u8>(command[2], 83);
        u32 steps = u32(std::abs(int(to) - int(head[u])));
        head[u] = to;
        seeking[u] = true;
        seekDone[u] = t + 2000 + u64(steps) * 3500 * 6;
        phase = Idle;
        return;
    }
    default: break;
    }
    if (dataCommand(c) || c == 0x0A || c == 0x0D) {
        Disk *d = drive[u];
        if (!d || d->kind != Disk::Plus3 || !motor) {
            finish(0x48);
            return;
        }
        cylinder = head[u];
        side = command[1] >> 2 & 1;
        if (c == 0x0D && d->track(cylinder, side) && d->track(cylinder, side)->sectors.empty()) {
            d->track(cylinder, side)->sectors.push_back({cylinder, side, 1, 2, 0, 0, Bytes(512)});
        }
        search(t);
        return;
    }
    reply({0x80});
}

u8 Fdc::status(u64 t) {
    advance(t);
    u8 v = u8((seeking[0] ? 1 : 0) | (seeking[1] ? 2 : 0));
    switch (phase) {
    case Idle: return v | 0x80;
    case Command: return v | 0x90;
    case Search: return v | 0x30;
    case Reading: return v | 0x70 | (t >= due ? 0x80 : 0);
    case Writing: return v | 0x30 | (t >= due ? 0x80 : 0);
    default: return v | 0xD0;
    }
}

u8 Fdc::read(u64 t) {
    advance(t);
    if (phase == Result) {
        u8 v = result[taken++];
        if (taken >= results) phase = Idle;
        return v;
    }
    if (phase != Reading || t < due) return 0xFF;
    Sector *s = sector();
    u8 v = 0;
    if (s && !s->data.empty()) {
        size_t size = s->data.size();
        size_t copies = size / length;
        size_t at = position;
        if (copies > 1) at += (reads % copies) * length;
        v = at < size ? s->data[at] : 0;
    }
    active = t;
    due += kByte;
    if (++position >= length) complete(t);
    return v;
}

void Fdc::write(u64 t, u8 v) {
    advance(t);
    if (phase == Writing) {
        if (t < due) return;
        active = t;
        incoming[position++] = v;
        due += kByte;
        if (position >= length) complete(t);
        return;
    }
    if (phase == Idle) {
        static constexpr u8 sizes[32] = {1, 1, 9, 3, 2, 9, 9, 2, 1, 9, 2, 1, 9, 6, 1, 3, 1, 9, 1, 1, 1, 1, 1, 1, 1, 9, 1, 1, 1, 9, 1, 1};
        needed = sizes[v & 0x1F];
        given = 0;
        phase = Command;
    }
    if (phase != Command) return;
    command[given++] = v;
    if (given >= needed) execute(t);
}

void BetaDisk::reset() {
    BetaDisk fresh;
    std::copy(std::begin(drive), std::end(drive), fresh.drive);
    *this = std::move(fresh);
}

Sector *BetaDisk::find() {
    Track *t = track();
    if (!t) return nullptr;
    for (auto &s : t->sectors)
        if (s.r == sectorReg && s.c == trackReg) return &s;
    return nullptr;
}

void BetaDisk::done() {
    mode = None;
    statusReg &= u8(~3);
    interrupt = true;
    position = length = 0;
    buffer.clear();
}

void BetaDisk::start(u64 t) {
    active = t;
    Sector *s = find();
    if (!s) {
        statusReg = 0x10;
        done();
        return;
    }
    position = 0;
    length = u32(s->data.size());
    buffer = s->data;
    busyUntil = t + 113 * 60;
    if (!length) done();
}

void BetaDisk::format() {
    Track *t = track();
    Disk *d = disk();
    if (!t || !d) return;
    Track fresh;
    for (size_t n = 0; n + 7 < buffer.size(); n++) {
        if (buffer[n] != 0xFE) continue;
        u8 c = buffer[n + 1], h = buffer[n + 2], r = buffer[n + 3], z = buffer[n + 4];
        size_t m = n + 5;
        while (m < buffer.size() && m < n + 64 && buffer[m] != 0xFB && buffer[m] != 0xF8) m++;
        size_t size = size_t(128) << (z & 3);
        if (m + size >= buffer.size() || fresh.sectors.size() >= 32) break;
        fresh.sectors.push_back({c, h, r, u8(z & 3), 0, 0, Bytes(buffer.begin() + long(m + 1), buffer.begin() + long(m + 1 + size))});
        n = m + size;
    }
    if (fresh.sectors.empty()) return;
    *t = std::move(fresh);
    d->touch(head[system & 3], (system & 0x10) ? 0 : 1);
}

void BetaDisk::issue(u64 t, u8 v) {
    active = t;
    if ((v & 0xF0) == 0xD0) {
        mode = None;
        statusReg = 0;
        position = length = 0;
        buffer.clear();
        interrupt = v & 8;
        commandReg = 0;
        return;
    }
    if (mode != None && t < busyUntil) return;
    commandReg = v;
    interrupt = false;
    position = length = 0;
    buffer.clear();
    u8 &h = head[system & 3];
    if (!(v & 0x80)) {
        static constexpr u32 rate[4] = {6, 12, 20, 30};
        int moved = 1;
        switch (v >> 5) {
        case 0:
            if (v & 0x10) {
                moved = std::abs(int(dataReg) - int(trackReg));
                inward = dataReg > trackReg;
                h = u8(std::clamp(int(h) + int(dataReg) - int(trackReg), 0, 85));
                trackReg = dataReg;
            } else {
                moved = h;
                h = 0;
                trackReg = 0;
            }
            break;
        default:
            if (v >= 0x40) inward = v < 0x60;
            h = u8(std::clamp(int(h) + (inward ? 1 : -1), 0, 85));
            if (v & 0x10) trackReg = u8(trackReg + (inward ? 1 : -1));
            break;
        }
        mode = Step;
        statusReg = 1;
        busyUntil = t + 3000 + u64(moved) * rate[v & 3] * 3500;
        return;
    }
    if (!disk() || disk()->kind != Disk::Beta) {
        statusReg = 0x80;
        interrupt = true;
        return;
    }
    statusReg = 1;
    switch (v >> 4) {
    case 8:
    case 9: mode = ReadSector; start(t); return;
    case 10:
    case 11: mode = WriteSector; start(t); return;
    case 12: {
        mode = Address;
        Track *k = track();
        if (!k || k->sectors.empty()) {
            statusReg = 0x10;
            done();
            return;
        }
        const Sector &s = k->sectors[index++ % k->sectors.size()];
        buffer = {s.c, s.h, s.r, s.n, 0, 0};
        length = 6;
        busyUntil = t + 113 * 200;
        return;
    }
    case 15:
        mode = FormatTrack;
        length = 6250;
        buffer.assign(length, 0);
        busyUntil = t + 113 * 64;
        return;
    default:
        statusReg = 0;
        done();
        return;
    }
}

u8 BetaDisk::read(u64 t, u8 port) {
    if (mode == Step && t >= busyUntil) done();
    switch (port) {
    case 0x1F: {
        u8 v = statusReg;
        interrupt = false;
        if (!(commandReg & 0x80)) {
            v &= 1;
            if (!disk()) v |= 0x80;
            else if (t / 3500 % 200 < 4) v |= 2;
            if (head[system & 3] == 0) v |= 4;
            v |= 0x20;
        } else if (request(t)) {
            v |= 2;
        }
        return v;
    }
    case 0x3F: return trackReg;
    case 0x5F: return sectorReg;
    case 0x7F:
        if (request(t) && (mode == ReadSector || mode == Address)) {
            active = t;
            dataReg = buffer[position++];
            busyUntil = std::max(busyUntil + 113, t + 40);
            if (position >= length) {
                if (mode == Address) {
                    sectorReg = buffer[0];
                    done();
                } else if ((commandReg & 0x10) && sectorReg < 255) {
                    sectorReg++;
                    if (find()) start(t);
                    else {
                        statusReg = 0x10;
                        done();
                    }
                } else {
                    done();
                }
            }
        }
        return dataReg;
    default: return u8(0x3F | (interrupt ? 0x80 : 0) | (request(t) ? 0x40 : 0));
    }
}

void BetaDisk::write(u64 t, u8 port, u8 v) {
    if (mode == Step && t >= busyUntil) done();
    switch (port) {
    case 0x1F: issue(t, v); return;
    case 0x3F: trackReg = v; return;
    case 0x5F: sectorReg = v; return;
    case 0x7F:
        dataReg = v;
        if (request(t) && (mode == WriteSector || mode == FormatTrack)) {
            active = t;
            buffer[position++] = v;
            busyUntil = std::max(busyUntil + 113, t + 40);
            if (position < length) return;
            if (mode == FormatTrack) {
                format();
                done();
                return;
            }
            if (Sector *s = find()) {
                s->data = buffer;
                disk()->touch(head[system & 3], (system & 0x10) ? 0 : 1);
            }
            if ((commandReg & 0x10) && sectorReg < 255) {
                sectorReg++;
                if (find()) {
                    start(t);
                    return;
                }
                statusReg = 0x10;
            }
            done();
        }
        return;
    default:
        system = v;
        if (!(v & 4)) {
            u8 keep = v;
            Bytes().swap(buffer);
            mode = None;
            statusReg = 0;
            position = length = 0;
            interrupt = false;
            system = keep;
        }
        return;
    }
}

}
