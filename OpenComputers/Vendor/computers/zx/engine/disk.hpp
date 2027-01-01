// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "common.hpp"

namespace nwzx {

struct Sector {
    u8 c, h, r, n, st1, st2;
    Bytes data;
    bool operator==(const Sector &) const = default;
};

struct Track {
    std::vector<Sector> sectors;
    bool operator==(const Track &) const = default;
};

struct Disk {
    enum Kind : u8 { None, Plus3, Beta };
    Kind kind = None;
    unsigned cylinders = 0, sides = 0;
    std::vector<Track> tracks;
    std::vector<bool> touched;
    bool dirty = false;

    bool parse(const u8 *data, size_t size);
    Bytes serialize() const;
    Track *track(unsigned c, unsigned h) {
        if (sides == 1) h = 0;
        size_t n = size_t(c) * sides + h;
        return c < cylinders && h < sides && n < tracks.size() ? &tracks[n] : nullptr;
    }
    void touch(unsigned c, unsigned h) {
        if (sides == 1) h = 0;
        touched[size_t(c) * sides + h] = true;
        dirty = true;
    }
    void compare(const Disk &original);
    void save(Saver &s);
    bool load(Loader &s);

private:
    bool parseTracks(const u8 *data, size_t size);
    bool parseBeta(const u8 *data, size_t size);
    bool parseFiles(const u8 *data, size_t size);
};

struct Fdc {
    Disk *drive[2] = {nullptr, nullptr};
    bool motor = false;
    u64 active = 0;

    void reset();
    u8 status(u64 t);
    u8 read(u64 t);
    void write(u64 t, u8 v);
    bool working() const { return phase >= Search && phase <= Writing; }

    template <class S> void sync(S &s) {
        s(motor);
        s(active);
        s(phase);
        s.bytes(command, sizeof command);
        s(given);
        s(needed);
        s.bytes(result, sizeof result);
        s(results);
        s(taken);
        s.bytes(head, 2);
        for (auto &x : seeking) s(x);
        for (auto &x : seekDone) s(x);
        s.bytes(pending, 2);
        s(due);
        s(cylinder);
        s(side);
        s(index);
        s(position);
        s(length);
        s(passes);
        s(first);
        s(errors1);
        s(errors2);
        s(target);
        s(reads);
        if (S::loading) {
            if (phase > Result) phase = Idle;
            given = std::min<u8>(given, 9);
            needed = std::min<u8>(needed, 9);
            results = std::min<u8>(results, 7);
            taken = std::min(taken, results);
            length = std::min(length, 32768u);
            position = std::min(position, length);
            if (phase == Writing || phase == Reading) {
                if (!sector()) phase = Idle;
            }
            incoming.resize(phase == Writing ? length : 0);
        }
        if (phase == Writing) s.bytes(incoming.data(), incoming.size());
    }

private:
    enum : u8 { Idle, Command, Search, Reading, Writing, Result };
    u8 phase = Idle;
    u8 command[9] = {}, given = 0, needed = 0;
    u8 result[7] = {}, results = 0, taken = 0;
    u8 head[2] = {};
    bool seeking[2] = {};
    u64 seekDone[2] = {};
    u8 pending[2] = {};
    u64 due = 0;
    u8 cylinder = 0, side = 0;
    u32 index = 0, position = 0, length = 0, passes = 0;
    bool first = false;
    u8 errors1 = 0, errors2 = 0;
    u8 target = 0;
    u32 reads = 0;
    Bytes incoming;

    static constexpr u32 kByte = 113, kTrack = 6250;
    unsigned unit() const { return command[1] & 1; }
    Track *current() { return drive[unit()] && motor ? drive[unit()]->track(cylinder, side) : nullptr; }
    Sector *sector() {
        Track *t = current();
        return t && index < t->sectors.size() ? &t->sectors[index] : nullptr;
    }
    static u32 angle(const Track &t, size_t n);
    void advance(u64 t);
    void execute(u64 t);
    void search(u64 t);
    void begin(u64 t);
    void complete(u64 t);
    void finish(u8 st0);
    void reply(std::initializer_list<u8> bytes);
    u8 drive3() const;
};

struct BetaDisk {
    Disk *drive[4] = {nullptr, nullptr, nullptr, nullptr};
    u64 active = 0;

    void reset();
    u8 read(u64 t, u8 port);
    void write(u64 t, u8 port, u8 v);

    template <class S> void sync(S &s) {
        s(active);
        s(system);
        s(trackReg);
        s(sectorReg);
        s(dataReg);
        s(commandReg);
        s(statusReg);
        s.bytes(head, 4);
        s(inward);
        s(busyUntil);
        s(mode);
        s(position);
        s(length);
        s(interrupt);
        s(index);
        if (S::loading) {
            if (mode > Address) mode = None;
            length = std::min(length, 16384u);
            position = std::min(position, length);
            buffer.resize(length);
        }
        s.bytes(buffer.data(), buffer.size());
    }

private:
    enum : u8 { None, Step, ReadSector, WriteSector, FormatTrack, Address };
    u8 system = 0, trackReg = 0, sectorReg = 1, dataReg = 0, commandReg = 0, statusReg = 0;
    u8 head[4] = {};
    bool inward = true;
    u64 busyUntil = 0;
    u8 mode = None;
    u32 position = 0, length = 0;
    bool interrupt = false;
    u32 index = 0;
    Bytes buffer;

    Disk *disk() { return drive[system & 3]; }
    Track *track() {
        Disk *d = disk();
        return d ? d->track(head[system & 3], (system & 0x10) ? 0 : 1) : nullptr;
    }
    Sector *find();
    void issue(u64 t, u8 v);
    void start(u64 t);
    void done();
    bool request(u64 t) const { return mode >= ReadSector && t >= busyUntil && position < length; }
    void format();
};

}
