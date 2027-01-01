// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "disk.hpp"
#include "sound.hpp"
#include "tape.hpp"
#include <memory>

namespace nwzx {

enum class Model : u8 { K48, K128, Plus2, Plus2A, Plus3, Pentagon };
enum class Stick : u8 { Auto, Kempston, Sinclair1, Sinclair2, Cursor };

struct Timing {
    u32 clock, line, lines, screen, interrupt;
    u8 contention;
};

struct Snapshot {
    Model model = Model::K48;
    u8 g[12] = {}, alt[8] = {};
    u16 pc = 0, sp = 0, wz = 0;
    u8 i = 0, r = 0, im = 1, border = 7, page = 0, page3 = 0, fe = 0;
    bool iff1 = false, iff2 = false, halted = false, hold = false;
    u32 t = 0;
    bool tone = false;
    u8 toneReg[16] = {}, toneSelect = 0;
    int stick = -1;
    bool present[8] = {};
    std::vector<Bytes> ram = std::vector<Bytes>(8, Bytes(16384));
    Bytes tape;
    u32 tapeBlock = 0;
};

int readSnapshot(const u8 *data, size_t size, const std::string &extension, Snapshot &out);

struct Machine {
    static constexpr unsigned kWidth = 320, kHeight = 240;

    Model model;
    Timing timing;
    Stick stick = Stick::Auto;
    Stick hinted = Stick::Auto;
    bool fast = false;

    Z80<Machine> cpu;
    u32 T = 0;
    u64 frames = 0;
    u8 ram[8][16384];
    u8 rom[4][16384];
    u8 dos[16384];
    bool hasDos = false;
    bool dosPaged = false;
    u8 page = 0, page3 = 0, border = 7, last = 0;

    Mixer mixer;
    Tone tone;
    Tape tape;
    Disk disks[2];
    Fdc fdc;
    BetaDisk beta;

    u32 picture[kWidth * kHeight];

    explicit Machine(Model m);
    Machine(const Machine &) = delete;
    Machine &operator=(const Machine &) = delete;

    void reset(bool cold);
    void startLoading(bool disk);
    void apply(const Snapshot &s);
    void frame(bool draw);
    bool busy() const;
    void key(const char *id, bool down);
    void joystick(unsigned port, u32 mask) {
        if (port < 2) pads[port] = u8(mask);
    }
    void mouse(int dx, int dy, u32 buttons);
    void connect();
    u64 now() const { return base + T; }

    template <class S> void syncCpu(S &s);
    template <class S> void syncState(S &s);
    void afterLoad();
    void refresh();

    u8 fetch(u16 a) {
        unsigned s = a >> 14;
        if (contended[s]) T += delay[T];
        T += 4;
        return readable[s][a & 0x3FFF];
    }
    u8 read(u16 a) {
        unsigned s = a >> 14;
        if (contended[s]) {
            T += delay[T];
            busT = T + 3;
            bus = readable[s][a & 0x3FFF];
        }
        T += 3;
        return readable[s][a & 0x3FFF];
    }
    void write(u16 a, u8 v) {
        unsigned s = a >> 14;
        if (contended[s]) {
            T += delay[T];
            busT = T + 3;
            bus = v;
        }
        T += 3;
        u8 *p = writable[s] + (a & 0x3FFF);
        if (*p == v) return;
        if (writable[s] == screen && (a & 0x3FFF) < 0x1B00) drawScreen(T - 1);
        *p = v;
    }
    void idle(u16 a, int n) {
        if (contended[a >> 14] && idleContended) {
            while (n--) T += delay[T] + 1u;
        } else {
            T += u32(n);
        }
    }
    void wait(int n) { T += u32(n); }
    u8 in(u16 port);
    void out(u16 port, u8 v);

private:
    static constexpr u32 kDelayLength = 73728;
    u8 delay[kDelayLength];
    u8 *readable[4], *writable[4], *screen;
    u8 trash[16384];
    bool contended[4];
    bool idleContended, tapeRom, romLow;
    u64 base = 0;
    u32 busT = 0;
    u8 bus = 0xFF;

    bool drawing = false;
    u32 screenAt = 0, borderAt = 0;

    int speaker = 0, tapeSound = 0;
    u32 tapeAt = 0;

    u8 rows[8];
    u8 pressed[8] = {};
    u8 pads[2] = {};
    struct Held {
        u8 frames, count;
        bool release;
    };
    Held held[48] = {};
    bool mouseUsed = false;
    u8 mouseX = 0, mouseY = 0, mouseButtons = 0;

    u64 kempstonAt = 0;
    u64 loaderAt = 0, readAt = 0;
    u16 readPc = 0;
    u8 readReg[8] = {};
    u16 successive = 0, foreign = 0;
    u32 romLoads = 0;

    u8 autoPhase = 0, autoStep = 0;
    u16 autoCount = 0;
    u8 autoKey = 0;

    bool plus3() const { return model == Model::Plus2A || model == Model::Plus3; }
    void buildDelay();
    void paging();
    void drawScreen(u32 t);
    void drawBorder(u32 t);
    void runTape(u32 t);
    static constexpr int kTapeLevel = 900;
    static int speakerLevel(u8 v) { return ((v & 0x10) ? 9000 : 0) + ((v & 8) ? 1200 : 0); }
    void sound(int level);
    void watchTape(u16 port);
    u8 readUla(u16 port);
    u8 floating();
    void romHook();
    bool instantLoad();
    void poke(u16 a, u8 v);
    void keyboard();
    void automatic();
    void single(bool draw);
    bool hurry() const;
    Stick activeStick() const;
};

inline constexpr Timing kTimings[6] = {
    {3500000, 224, 312, 14336, 32, 1}, {3546900, 228, 311, 14362, 36, 1}, {3546900, 228, 311, 14362, 36, 1},
    {3546900, 228, 311, 14365, 32, 3}, {3546900, 228, 311, 14365, 32, 3}, {3584000, 224, 320, 17988, 36, 0},
};

struct KeyPlace {
    const char *id;
    s8 row, bit;
    s8 shift;
};
extern const KeyPlace kKeys[];
extern const unsigned kKeyCount;

template <class S> void Machine::syncCpu(S &s) {
    s.bytes(cpu.g, sizeof cpu.g);
    s.bytes(cpu.alt, sizeof cpu.alt);
    s(cpu.pc);
    s(cpu.sp);
    s(cpu.wz);
    s(cpu.i);
    s(cpu.r);
    s(cpu.r7);
    s(cpu.im);
    s(cpu.q);
    s(cpu.lastQ);
    s(cpu.pending);
    s(cpu.iff1);
    s(cpu.iff2);
    s(cpu.halted);
    s(cpu.hold);
    s(cpu.loadedIR);
    if (S::loading) {
        cpu.im = std::min<u8>(cpu.im, 2);
        if (cpu.pending != cpu.XH && cpu.pending != cpu.YH) cpu.pending = 0;
    }
}

template <class S> void Machine::syncState(S &s) {
    s(T);
    s(frames);
    s(base);
    s(page);
    s(page3);
    s(border);
    s(last);
    s(dosPaged);
    s(busT);
    s(bus);
    s(speaker);
    s(tapeSound);
    s(tapeAt);
    s.bytes(pressed, 8);
    for (auto &h : held) {
        s(h.frames);
        s(h.count);
        s(h.release);
    }
    s(mouseUsed);
    s(mouseX);
    s(mouseY);
    s(mouseButtons);
    s(kempstonAt);
    s(loaderAt);
    s(readAt);
    s(readPc);
    s.bytes(readReg, 8);
    s(successive);
    s(foreign);
    s(romLoads);
    s(autoPhase);
    s(autoStep);
    s(autoCount);
    s(autoKey);
    s(hinted);
    if (S::loading) {
        T = std::min(T, 1000u);
        tapeAt = std::min(tapeAt, T);
        border &= 7;
        speaker = speakerLevel(last);
        tapeSound = tapeSound ? kTapeLevel : 0;
        if (u8(hinted) > u8(Stick::Cursor)) hinted = Stick::Auto;
    }
}

}
