// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "machine.hpp"

namespace nwzx {

static constexpr u32 rgb(u32 v) {
    u32 on = (v & 8) ? 0xFF : 0xCD;
    return 0xFF000000u | ((v & 1) ? on << 16 : 0) | ((v & 4) ? on << 8 : 0) | ((v & 2) ? on : 0);
}
static constexpr u32 kColors[16] = {rgb(0), rgb(1), rgb(2), rgb(3), rgb(4), rgb(5), rgb(6), rgb(7), rgb(8), rgb(9), rgb(10), rgb(11), rgb(12), rgb(13), rgb(14), rgb(15)};

const KeyPlace kKeys[] = {
    {"1", 3, 0, -1}, {"2", 3, 1, -1}, {"3", 3, 2, -1}, {"4", 3, 3, -1}, {"5", 3, 4, -1},
    {"6", 4, 4, -1}, {"7", 4, 3, -1}, {"8", 4, 2, -1}, {"9", 4, 1, -1}, {"0", 4, 0, -1},
    {"q", 2, 0, -1}, {"w", 2, 1, -1}, {"e", 2, 2, -1}, {"r", 2, 3, -1}, {"t", 2, 4, -1},
    {"y", 5, 4, -1}, {"u", 5, 3, -1}, {"i", 5, 2, -1}, {"o", 5, 1, -1}, {"p", 5, 0, -1},
    {"a", 1, 0, -1}, {"s", 1, 1, -1}, {"d", 1, 2, -1}, {"f", 1, 3, -1}, {"g", 1, 4, -1},
    {"h", 6, 4, -1}, {"j", 6, 3, -1}, {"k", 6, 2, -1}, {"l", 6, 1, -1}, {"enter", 6, 0, -1},
    {"caps", 0, 0, -1}, {"z", 0, 1, -1}, {"x", 0, 2, -1}, {"c", 0, 3, -1}, {"v", 0, 4, -1},
    {"b", 7, 4, -1}, {"n", 7, 3, -1}, {"m", 7, 2, -1}, {"symbol", 7, 1, -1}, {"space", 7, 0, -1},
    {"left", 3, 4, 0}, {"down", 4, 4, 0}, {"up", 4, 3, 0}, {"right", 4, 2, 0},
    {"delete", 4, 0, 0}, {"edit", 3, 0, 0}, {"break", 7, 0, 0},
};
const unsigned kKeyCount = sizeof kKeys / sizeof *kKeys;

enum : u8 { kKeyEnter = 29, kKeyJ = 26, kKeyP = 19, kKeySymbol = 38, kKeyDelete = 44, kKeyL = 28, kKeyO = 18, kKeyA = 20, kKeyD = 22 };
static constexpr u8 kTypeKeyword[] = {kKeyJ, 0x80 | kKeyP, 0x80 | kKeyP, kKeyEnter};
static constexpr u8 kTypeLetters[] = {kKeyDelete, kKeyL, kKeyO, kKeyA, kKeyD, 0x80 | kKeyP, 0x80 | kKeyP, kKeyEnter};

Machine::Machine(Model m) : model(m), timing(kTimings[int(m)]) {
    memset(ram, 0, sizeof ram);
    memset(rom, 0xFF, sizeof rom);
    memset(dos, 0xFF, sizeof dos);
    memset(trash, 0, sizeof trash);
    memset(rows, 0xFF, sizeof rows);
    std::fill(std::begin(picture), std::end(picture), 0xFF000000u);
    cpu.bus = this;
    cpu.reset();
    tone.reset();
    mixer.start(timing.clock);
    buildDelay();
    connect();
    paging();
}

void Machine::connect() {
    fdc.drive[0] = model == Model::Plus3 ? &disks[0] : nullptr;
    fdc.drive[1] = model == Model::Plus3 && disks[1].kind != Disk::None ? &disks[1] : nullptr;
    beta.drive[0] = disks[0].kind == Disk::Beta ? &disks[0] : nullptr;
    beta.drive[1] = disks[1].kind == Disk::Beta ? &disks[1] : nullptr;
}

void Machine::buildDelay() {
    memset(delay, 0, sizeof delay);
    idleContended = timing.contention == 1;
    if (!timing.contention) return;
    static constexpr u8 first[8] = {6, 5, 4, 3, 2, 1, 0, 0};
    static constexpr u8 later[8] = {1, 0, 7, 6, 5, 4, 3, 2};
    u32 start = timing.screen - (timing.contention == 1 ? 1 : 4);
    for (u32 y = 0; y < 192; y++)
        for (u32 x = 0; x < 128; x += 8) memcpy(delay + start + y * timing.line + x, timing.contention == 1 ? first : later, 8);
}

void Machine::paging() {
    int low = -1, bank[4] = {0, 5, 2, 0};
    if (model == Model::K48) {
        low = 0;
    } else {
        bank[3] = page & 7;
        low = page >> 4 & 1;
        if (plus3()) {
            low |= page3 >> 1 & 2;
            if (page3 & 1) {
                static constexpr u8 special[4][4] = {{0, 1, 2, 3}, {4, 5, 6, 7}, {4, 5, 6, 3}, {4, 7, 6, 3}};
                low = -1;
                for (int n = 0; n < 4; n++) bank[n] = special[page3 >> 1 & 3][n];
            }
        }
    }
    for (int n = 0; n < 4; n++) {
        int b = bank[n];
        readable[n] = writable[n] = ram[b];
        contended[n] = timing.contention == 1 ? (model == Model::K48 ? b == 5 : b & 1) : timing.contention == 3 ? b >= 4 : false;
    }
    tapeRom = false;
    romLow = low >= 0;
    if (low >= 0) {
        readable[0] = dosPaged ? dos : rom[low];
        writable[0] = trash;
        contended[0] = false;
        const u8 *r = readable[0];
        tapeRom = r[0x56B] == 0xC0 && r[0x56C] == 0xCD && r[0x56D] == 0xE7 && r[0x56E] == 0x05 && r[0x5E2] == 0xC9;
    }
    screen = ram[model != Model::K48 && (page & 8) ? 7 : 5];
}

void Machine::reset(bool cold) {
    if (cold) memset(ram, 0, sizeof ram);
    cpu.reset();
    page = page3 = 0;
    dosPaged = false;
    tone.run(T, mixer);
    if (tone.current) mixer.step(T, -tone.current);
    tone.reset();
    tone.next = T + 16;
    fdc.reset();
    beta.reset();
    connect();
    tape.stop();
    successive = foreign = 0;
    autoPhase = 0;
    romLoads = 0;
    hinted = Stick::Auto;
    paging();
}

void Machine::startLoading(bool disk) {
    if (disk && model == Model::Pentagon) {
        page = 0x10;
        dosPaged = true;
        paging();
        return;
    }
    autoPhase = 1;
    autoCount = 0;
    autoStep = 0;
}

void Machine::apply(const Snapshot &s) {
    reset(true);
    for (int n = 0; n < 8; n++)
        if (s.present[n]) memcpy(ram[n], s.ram[size_t(n)].data(), 16384);
    memcpy(cpu.g, s.g, sizeof s.g);
    memcpy(cpu.alt, s.alt, sizeof s.alt);
    cpu.pc = s.pc;
    cpu.sp = s.sp;
    cpu.wz = s.wz;
    cpu.i = s.i;
    cpu.setR(s.r);
    cpu.im = std::min<u8>(s.im, 2);
    cpu.iff1 = s.iff1;
    cpu.iff2 = s.iff2;
    cpu.hold = s.hold;
    page = model == Model::K48 ? 0 : s.page;
    page3 = plus3() ? s.page3 : 0;
    if (model != Model::K48 && s.model == Model::K48) page = 0x30;
    if (plus3() && s.model == Model::K48) page3 = 4;
    fdc.motor = page3 & 8;
    border = s.border & 7;
    T = std::min(s.t, timing.line * timing.lines - 1);
    tapeAt = T;
    tone.next = T + 16;
    if (s.tone) tone.setAll(s.toneReg, s.toneSelect);
    if (s.stick >= 0) hinted = Stick(s.stick);
    paging();
    if (s.halted && readable[s.pc >> 14][s.pc & 0x3FFF] != 0x76) cpu.halted = true;
}

void Machine::drawBorder(u32 t) {
    if (!drawing) return;
    u32 left = timing.screen - 24 * timing.line - 16;
    u32 color = kColors[border];
    unsigned step = model == Model::Pentagon ? 1 : 4;
    while (borderAt < 240 * 160) {
        u32 y = borderAt / 160, x = borderAt % 160;
        if (left + y * timing.line + x + step > t) return;
        if (y < 24 || y >= 216 || x < 16 || x >= 144) {
            u32 *p = picture + y * kWidth + x * 2;
            for (unsigned n = 0; n < step * 2; n++) p[n] = color;
        }
        borderAt += step;
    }
}

void Machine::drawScreen(u32 t) {
    if (!drawing) return;
    bool flash = frames & 16;
    while (screenAt < 192 * 32) {
        u32 y = screenAt / 32, x = screenAt % 32;
        u32 at = timing.screen + y * timing.line + (x >> 1) * 8 + ((x & 1) ? 5 : 3);
        if (at > t) return;
        u8 bits = screen[(y & 0xC0) << 5 | (y & 7) << 8 | (y & 0x38) << 2 | x];
        u8 attr = screen[0x1800 | (y >> 3) << 5 | x];
        u32 ink = kColors[(attr & 7) | (attr >> 3 & 8)], paper = kColors[attr >> 3 & 15];
        if (flash && (attr & 0x80)) std::swap(ink, paper);
        u32 *p = picture + (y + 24) * kWidth + 32 + x * 8;
        for (int n = 0; n < 8; n++) p[n] = (bits & (0x80 >> n)) ? ink : paper;
        screenAt++;
    }
}

u8 Machine::floating() {
    int64_t at = int64_t(T) - timing.screen;
    if (at < 0) return 0xFF;
    u32 y = u32(at / timing.line), x = u32(at % timing.line);
    if (y >= 192 || x >= 128) return 0xFF;
    u32 column = x / 8 * 2, pixels = (y & 0xC0) << 5 | (y & 7) << 8 | (y & 0x38) << 2, colors = 0x1800 | (y >> 3) << 5;
    switch (x & 7) {
    case 2: return screen[pixels | column];
    case 3: return screen[colors | column];
    case 4: return screen[pixels | (column + 1)];
    case 5: return screen[colors | (column + 1)];
    default: return 0xFF;
    }
}

void Machine::sound(int level) {
    if (level != speaker) {
        mixer.step(T, level - speaker);
        speaker = level;
    }
}

void Machine::runTape(u32 t) {
    if (!tape.playing) {
        tapeAt = t;
        return;
    }
    while (tape.playing) {
        if (tape.left > t - tapeAt) {
            tape.left -= t - tapeAt;
            tapeAt = t;
            break;
        }
        tapeAt += u32(tape.left);
        tape.next(model == Model::K48);
        int level = tape.level ? kTapeLevel : 0;
        if (level != tapeSound) {
            mixer.step(tapeAt, level - tapeSound);
            tapeSound = level;
        }
    }
    tapeAt = t;
}

void Machine::watchTape(u16 port) {
    u64 t = now();
    u64 passed = t - readAt;
    readAt = t;
    bool same = readPc == cpu.pc;
    readPc = cpu.pc;
    u8 high = u8(port >> 8);
    u8 b = u8(cpu.g[0] - readReg[0]);
    bool counted = false;
    for (int n = 1; n < 6; n++) {
        u8 d = u8(cpu.g[n] - readReg[n]);
        counted |= d == 1 || d == 0xFF;
    }
    memcpy(readReg, cpu.g, 8);
    if (!tape.loaded()) return;
    bool close = passed <= 1000;
    bool probe = high >= 0x7F;
    bool scan = port == cpu.pair(cpu.B);
    bool near = close && !scan && (b == 1 || b == 0xFF);
    bool byB = near && same;
    bool byOther = close && same && probe && counted;
    if (tape.playing) {
        if (near || byOther) {
            foreign = 0;
            loaderAt = t;
        } else if (++foreign >= 10 && t - loaderAt > timing.clock) {
            foreign = 0;
            runTape(T);
            tape.stop();
        }
        return;
    }
    if (byB) successive += 6;
    else if (byOther) successive++;
    else successive = 0;
    if (successive >= 64) {
        successive = 0;
        foreign = 0;
        loaderAt = t;
        tapeAt = T;
        tape.play();
    }
}

u8 Machine::readUla(u16 port) {
    watchTape(port);
    u8 v = 0x1F;
    for (int n = 0; n < 8; n++)
        if (!(port >> (8 + n) & 1)) v &= rows[n];
    bool ear = model == Model::K48 && (last & 0x10);
    if (tape.playing) {
        runTape(T);
        ear = tape.level;
    }
    return u8(v | 0xA0 | (ear ? 0x40 : 0));
}

u8 Machine::in(u16 port) {
    bool inside = timing.contention == 1 && contended[port >> 14];
    if (inside) T += delay[T];
    T++;
    if (timing.contention == 1) {
        if (!(port & 1)) {
            T += delay[T] + 2u;
        } else if (inside) {
            T += delay[T] + 1u;
            T += delay[T] + 1u;
            T += delay[T];
        } else {
            T += 2;
        }
    } else {
        T += 2;
    }
    u8 v = 0xFF;
    u8 low = u8(port);
    if (dosPaged && (low == 0x1F || low == 0x3F || low == 0x5F || low == 0x7F || low == 0xFF)) {
        v = beta.read(now(), low);
    } else if (!(port & 1)) {
        v = readUla(port);
    } else if (model != Model::K48 && (port & 0xC002) == 0xC000) {
        v = tone.read();
    } else if (model == Model::Plus3 && (port & 0xF002) == 0x2000) {
        v = fdc.status(now());
    } else if (model == Model::Plus3 && (port & 0xF002) == 0x3000) {
        v = fdc.read(now());
    } else if (mouseUsed && low == 0xDF) {
        v = !(port & 0x100) ? mouseButtons : (port & 0x400) ? mouseY : mouseX;
    } else if (!(port & 0xE0)) {
        kempstonAt = now();
        u8 pad = activeStick() == Stick::Kempston ? pads[0] : 0;
        v = u8((pad >> 3 & 1) | (pad >> 1 & 2) | (pad << 1 & 4) | (pad << 3 & 8) | (pad & 0x10));
    } else if (plus3()) {
        if ((port & 0xF003) == 1 && !(page & 0x20)) {
            v = bus;
            int64_t at = int64_t(T) - timing.screen;
            if (at >= 2) {
                u32 y = std::min<u32>(u32(at / timing.line), 191);
                u32 x = u32(std::min<int64_t>(at - int64_t(y) * timing.line, 125));
                if ((x & 7) < 2 && x >= 8) x = (x & ~7u) - 3;
                else if ((x & 7) > 5) x = (x & ~7u) + 5;
                if (x >= 2 && timing.screen + y * timing.line + x >= busT) {
                    u32 keep = T;
                    T = timing.screen + y * timing.line + x;
                    v = floating();
                    T = keep;
                }
            }
            v |= 1;
        }
    } else if (model != Model::Pentagon) {
        v = floating();
    }
    T++;
    return v;
}

void Machine::out(u16 port, u8 v) {
    bool inside = timing.contention == 1 && contended[port >> 14];
    if (inside) T += delay[T];
    T++;
    u8 low = u8(port);
    if (dosPaged && (low == 0x1F || low == 0x3F || low == 0x5F || low == 0x7F || low == 0xFF)) {
        beta.write(now(), low, v);
    } else {
        if (!(port & 1)) {
            if ((v & 7) != border) {
                drawBorder(T);
                border = v & 7;
            }
            last = v;
            sound(speakerLevel(v));
        }
        if (model != Model::K48) {
            if ((port & 0xC002) == 0xC000) {
                tone.selected = v & 15;
            } else if ((port & 0xC002) == 0x8000) {
                tone.write(T, v, mixer);
            } else if (!(port & 0x8002) && (!plus3() || (port & 0x4000))) {
                if (!(page & 0x20)) {
                    if ((page ^ v) & 8) drawScreen(T);
                    page = v;
                    paging();
                }
            } else if (plus3() && (port & 0xF002) == 0x1000) {
                if (fdc.motor != bool(v & 8)) {
                    fdc.status(now());
                    fdc.motor = v & 8;
                }
                if (!(page & 0x20)) {
                    page3 = v;
                    paging();
                }
            } else if (model == Model::Plus3 && (port & 0xF002) == 0x3000) {
                fdc.write(now(), v);
            }
        }
    }
    if (timing.contention == 1) {
        if (!(port & 1)) {
            T += delay[T] + 3u;
        } else if (inside) {
            for (int n = 0; n < 3; n++) T += delay[T] + 1u;
        } else {
            T += 3;
        }
    } else {
        T += 3;
    }
}

void Machine::poke(u16 a, u8 v) { writable[a >> 14][a & 0x3FFF] = v; }

bool Machine::instantLoad() {
    const u8 *data;
    u32 size;
    if (tape.playing && tape.left > 0) runTape(T);
    if (!tape.standard(data, size)) return false;
    drawScreen(T);
    u16 at = cpu.pair(cpu.XH), length = cpu.pair(cpu.D);
    bool load = cpu.alt[6] & 1, good = false;
    u8 parity = data[0], value = data[0];
    u32 used = 1;
    if (value == cpu.alt[7]) {
        while (length && used < size) {
            value = data[used++];
            parity ^= value;
            if (load) poke(at, value);
            else if (readable[at >> 14][at & 0x3FFF] != value) break;
            at++;
            length--;
        }
        if (!length && used < size) {
            value = data[used];
            parity ^= value;
            good = parity == 0;
        }
    }
    cpu.setPair(cpu.XH, at);
    cpu.setPair(cpu.D, length);
    cpu.g[cpu.H] = parity;
    cpu.g[cpu.L] = value;
    cpu.g[cpu.B] = 0xB0;
    cpu.g[cpu.A] = parity;
    cpu.g[cpu.F] = good ? 0x93 : 0x10;
    cpu.pc = 0x5E2;
    tape.consume();
    if (tapeSound) {
        mixer.step(T, -tapeSound);
        tapeSound = 0;
    }
    return true;
}

void Machine::romHook() {
    if (hasDos && !dosPaged && cpu.pc >= 0x3D00 && cpu.pc < 0x3E00 && (page & 0x10) && romLow) {
        dosPaged = true;
        paging();
        return;
    }
    if (tapeRom && cpu.pc == 0x56C && tape.loaded()) {
        romLoads++;
        if (tape.ended()) tape.rewind();
        if (fast && instantLoad()) return;
        if (!tape.playing) {
            tapeAt = T;
            loaderAt = now();
            foreign = 0;
            tape.play();
        }
    }
}

Stick Machine::activeStick() const {
    if (stick != Stick::Auto) return stick;
    if (hinted != Stick::Auto) return hinted;
    if (kempstonAt && now() - kempstonAt < u64(timing.clock) * 3) return Stick::Kempston;
    return Stick::Sinclair1;
}

void Machine::key(const char *id, bool down) {
    if (!id) return;
    for (unsigned n = 0; n < kKeyCount; n++) {
        if (strcmp(id, kKeys[n].id)) continue;
        Held &h = held[n];
        if (down) {
            if (!h.count) h.frames = 0;
            h.count = 1;
            h.release = false;
        } else if (h.count) {
            if (h.frames >= 3) h.count = 0;
            else h.release = true;
        }
        return;
    }
}

void Machine::mouse(int dx, int dy, u32 buttons) {
    if (dx || dy || buttons) mouseUsed = true;
    mouseX = u8(mouseX + dx);
    mouseY = u8(mouseY - dy);
    mouseButtons = u8(~((buttons & 1) << 1 | (buttons >> 1 & 1) | (buttons & 4)));
}

void Machine::keyboard() {
    memset(rows, 0xFF, sizeof rows);
    auto press = [&](int row, int bit) { rows[row] &= u8(~(1 << bit)); };
    for (unsigned n = 0; n < kKeyCount; n++) {
        Held &h = held[n];
        if (!h.count) continue;
        press(kKeys[n].row, kKeys[n].bit);
        if (kKeys[n].shift >= 0) press(kKeys[n].shift, 0);
        if (h.frames < 255) h.frames++;
        if (h.release && h.frames >= 3) h.count = 0;
    }
    if (autoKey) {
        const KeyPlace &k = kKeys[(autoKey & 0x7F) - 1];
        press(k.row, k.bit);
        if (k.shift >= 0) press(k.shift, 0);
        if (autoKey & 0x80) press(7, 1);
    }
    static constexpr s8 map[3][5][2] = {
        {{4, 1}, {4, 2}, {4, 4}, {4, 3}, {4, 0}},
        {{3, 3}, {3, 2}, {3, 0}, {3, 1}, {3, 4}},
        {{4, 3}, {4, 4}, {3, 4}, {4, 2}, {4, 0}},
    };
    Stick one = activeStick();
    Stick two = one == Stick::Sinclair2 ? Stick::Sinclair1 : one == Stick::Sinclair1 ? Stick::Sinclair2 : Stick::Sinclair1;
    for (int p = 0; p < 2; p++) {
        u8 pad = pads[p];
        Stick s = p ? two : one;
        if (s >= Stick::Sinclair1)
            for (int n = 0; n < 5; n++)
                if (pad >> n & 1) press(map[int(s) - int(Stick::Sinclair1)][n][0], map[int(s) - int(Stick::Sinclair1)][n][1]);
        if (pad & 0x20) press(7, 0);
        if (pad & 0x40) press(6, 0);
        if (pad & 0x80) press(3, 0);
    }
}

void Machine::automatic() {
    autoKey = 0;
    if (!autoPhase) return;
    bool ready = cpu.im == 1 && cpu.iff1 && cpu.pair(cpu.YH) == 0x5C3A;
    if (autoPhase == 1) {
        autoCount = ready ? autoCount + 1 : 0;
        if (autoCount < (model == Model::K48 ? 25 : 60)) return;
        autoPhase = model == Model::K48 ? 2 : 4;
        autoCount = autoStep = 0;
    }
    u16 editing = get16(ram[5] + 0x1C59);
    u8 typed = editing >= 0x4000 ? readable[editing >> 14][editing & 0x3FFF] : 0;
    switch (autoPhase) {
    case 2:
    case 3: {
        const u8 *keys = autoPhase == 2 ? kTypeKeyword : kTypeLetters;
        u8 total = autoPhase == 2 ? sizeof kTypeKeyword : sizeof kTypeLetters;
        if (autoCount < 5) autoKey = u8(keys[autoStep] + 1);
        if (++autoCount < 12) return;
        autoCount = 0;
        if (autoPhase == 2 && autoStep == 0 && typed != 0xEF) {
            autoPhase = 3;
            return;
        }
        if (++autoStep >= total) autoPhase = 0;
        return;
    }
    case 4:
        if (autoCount < 6) autoKey = kKeyEnter + 1;
        if (++autoCount < 150) return;
        autoCount = autoStep = 0;
        autoPhase = !romLoads && tape.loaded() && ready && tapeRom && !fdc.active ? 2 : 0;
        return;
    default: autoPhase = 0; return;
    }
}

bool Machine::hurry() const {
    if (!fast) return false;
    u64 t = now(), window = u64(timing.clock) / 16;
    if (autoPhase) return true;
    if (tape.playing && t - loaderAt < window) return true;
    if (fdc.active && t - fdc.active < window) return true;
    return beta.active && t - beta.active < window;
}

bool Machine::busy() const {
    u64 t = now(), window = timing.clock;
    return autoPhase || (tape.playing && t - loaderAt < window) || (fdc.active && t - fdc.active < window) || (beta.active && t - beta.active < window);
}

void Machine::frame(bool draw) {
    static constexpr int kHurry = 24;
    for (int n = 1; n < kHurry && hurry(); n++) single(false);
    single(draw);
}

void Machine::single(bool draw) {
    u32 length = timing.line * timing.lines;
    automatic();
    keyboard();
    drawing = draw;
    screenAt = borderAt = 0;
    while (T < length) {
        if (T < timing.interrupt && cpu.interrupt()) continue;
        if (cpu.pc < 0x4000) romHook();
        else if (dosPaged) {
            dosPaged = false;
            paging();
        }
        if (cpu.halted && !contended[cpu.pc >> 14] && (T >= timing.interrupt || !cpu.iff1)) {
            u32 n = (length - T + 3) / 4;
            T += n * 4;
            cpu.r = u8(cpu.r + n);
            cpu.hold = cpu.loadedIR = false;
            cpu.q = 0;
            break;
        }
        cpu.step();
    }
    drawScreen(length + 1000);
    drawBorder(length + 1000);
    drawing = false;
    runTape(T);
    tone.run(length - 1, mixer);
    mixer.finish(length);
    T -= length;
    tapeAt -= length;
    tapeAt = T;
    tone.next -= length;
    busT = busT > length ? busT - length : 0;
    base += length;
    frames++;
}

void Machine::refresh() {
    drawing = true;
    screenAt = borderAt = 0;
    drawScreen(timing.line * timing.lines + 1000);
    drawBorder(timing.line * timing.lines + 1000);
    drawing = false;
}

void Machine::afterLoad() {
    connect();
    paging();
}

}
