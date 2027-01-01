// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "common.hpp"
#include <map>

namespace nwzx {

struct TapeBlock {
    u8 type;
    u32 at, size;
};

struct Tape {
    Bytes raw;
    std::vector<TapeBlock> blocks;
    std::map<u32, Bytes> unpacked;
    int hardware = -1;

    bool playing = false;
    bool level = false;
    u64 left = 0;

    bool add(const u8 *data, size_t size);
    bool loaded() const { return !blocks.empty(); }
    bool ended() const { return block >= blocks.size(); }
    void clear() { *this = Tape(); }
    void rewind();
    void play();
    void stop() { playing = false; }
    void next(bool is48);
    bool standard(const u8 *&data, u32 &size);
    void consume();
    u32 position() const { return block; }
    void seek(u32 index);

    template <class S> void sync(S &s) {
        s(playing);
        s(level);
        s(left);
        s(block);
        s(phase);
        s(index);
        s(second);
        s(run);
        s(pulse);
        s(symbol);
        s(loopAt);
        s(loopLeft);
        s(callAt);
        s(callIndex);
        if (S::loading) {
            block = std::min(block, u32(blocks.size()));
            left = std::min<u64>(left, u64(1) << 40);
            if (phase > Done) phase = Enter;
            if (phase != Enter && !ended()) prepare();
        }
    }

private:
    enum : u8 { Enter, Pilot, Sync1, Sync2, Data, Pulses, Samples, Packed, General, PauseHead, PauseTail, Done };
    struct Signal {
        u32 pilot, pilotCount, sync1, sync2, zero, one, at, bits, pause;
    };
    u32 block = 0, index = 0, run = 0, pulse = 0, symbol = 0;
    u8 phase = Enter;
    bool second = false;
    u32 loopAt = 0, loopLeft = 0, callAt = ~0u, callIndex = 0;
    Signal signal{};

    u8 byte(u32 at) const { return at < raw.size() ? raw[at] : 0; }
    u32 word(u32 at) const { return u32(byte(at) | byte(at + 1) << 8); }
    u32 wide(u32 at) const { return word(at) | word(at + 2) << 16; }
    bool addPlain(u32 from);
    bool addMarked(u32 from);
    void prepare();
    void enter(bool is48);
    void forward() {
        block++;
        phase = Enter;
    }
    void hold(u32 t, bool v) {
        left = t;
        level = v;
    }
    u32 generalPulse(bool pilot, u32 sym, u32 n, u8 &edge) const;
    bool generalNext();
};

}
