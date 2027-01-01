// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "tape.hpp"

namespace nwzx {

static constexpr u8 kPlain = 0x01;
static constexpr u32 kMillisecond = 3500;
static constexpr size_t kUnpackedLimit = 16u << 20;

bool Tape::add(const u8 *data, size_t size) {
    if (!size || size > (64u << 20) || raw.size() + size > (128u << 20)) return false;
    u32 from = u32(raw.size());
    size_t before = blocks.size();
    raw.insert(raw.end(), data, data + size);
    bool ok = size >= 10 && !memcmp(data, "ZXTape!\x1A", 8) ? addMarked(from + 10) : addPlain(from);
    if (ok && blocks.size() > before) return true;
    raw.resize(from);
    blocks.resize(before);
    return false;
}

bool Tape::addPlain(u32 from) {
    u32 end = u32(raw.size());
    bool first = true;
    while (end - from >= 2) {
        u32 size = word(from);
        from += 2;
        u32 real = std::min(size, end - from);
        if (first && (size < 2 || real != size)) return false;
        first = false;
        if (real) blocks.push_back({kPlain, from, real});
        from += real;
    }
    return !first;
}

bool Tape::addMarked(u32 at) {
    u32 end = u32(raw.size());
    while (at < end) {
        u8 type = raw[at++];
        u32 rest = end - at;
        u64 size;
        switch (type) {
        case 0x10: size = 4 + u64(word(at + 2)); break;
        case 0x11: size = 0x12 + u64(word(at + 0x0F) | byte(at + 0x11) << 16); break;
        case 0x12: size = 4; break;
        case 0x13: size = 1 + 2 * u64(byte(at)); break;
        case 0x14: size = 0x0A + u64(word(at + 7) | byte(at + 9) << 16); break;
        case 0x15: size = 8 + u64(word(at + 5) | byte(at + 7) << 16); break;
        case 0x16:
        case 0x17: size = std::max<u64>(4, wide(at)); break;
        case 0x20:
        case 0x23:
        case 0x24: size = 2; break;
        case 0x21:
        case 0x30: size = 1 + u64(byte(at)); break;
        case 0x22:
        case 0x25:
        case 0x27: size = 0; break;
        case 0x26: size = 2 + 2 * u64(word(at)); break;
        case 0x28:
        case 0x32: size = 2 + u64(word(at)); break;
        case 0x31: size = 2 + u64(byte(at + 1)); break;
        case 0x33: size = 1 + 3 * u64(byte(at)); break;
        case 0x34: size = 8; break;
        case 0x35: size = 0x14 + u64(wide(at + 0x10)); break;
        case 0x40: size = 4 + u64(word(at + 1) | byte(at + 3) << 16); break;
        case 0x5A: size = 9; break;
        default: size = 4 + u64(wide(at)); break;
        }
        u32 real = u32(std::min<u64>(size, rest));
        blocks.push_back({type, at, real});
        if (type == 0x33) {
            for (u32 n = 0; n < byte(at); n++) {
                u8 kind = byte(at + 1 + n * 3), id = byte(at + 2 + n * 3), use = byte(at + 3 + n * 3);
                if (kind) continue;
                if (id <= 2 && use == 3) hardware = std::max(hardware, 1);
                if ((id == 3 || id == 4) && use == 1) hardware = 1;
                if (id == 5 && use == 1 && hardware < 0) hardware = 1;
            }
        }
        if (type == 0x18 && real > 14 && byte(at + 9) == 2) {
            Bytes out;
            expand(&raw[at + 14], real - 14, out, kUnpackedLimit);
            unpacked[at] = std::move(out);
        }
        at += real;
    }
    return !blocks.empty();
}

void Tape::rewind() {
    playing = false;
    level = false;
    left = 0;
    block = 0;
    phase = Enter;
    loopLeft = 0;
    callAt = ~0u;
}

void Tape::seek(u32 to) {
    rewind();
    block = std::min(to, u32(blocks.size()));
}

void Tape::play() {
    if (ended()) rewind();
    playing = true;
}

void Tape::prepare() {
    const TapeBlock &b = blocks[block];
    signal = {};
    switch (b.type) {
    case kPlain:
    case 0x10: {
        u32 skip = b.type == kPlain ? 0 : std::min(4u, b.size);
        signal = {2168, byte(b.at + skip) < 128 ? 8063u : 3223u, 667, 735, 855, 1710, b.at + skip, (b.size - skip) * 8, b.type == kPlain ? 1000 : word(b.at)};
        break;
    }
    case 0x11: {
        u32 size = b.size > 0x12 ? b.size - 0x12 : 0;
        u32 last = std::clamp<u32>(byte(b.at + 0x0C), 1, 8);
        signal = {word(b.at), word(b.at + 0x0A), word(b.at + 2), word(b.at + 4), word(b.at + 6), word(b.at + 8), b.at + 0x12, size ? size * 8 - 8 + last : 0, word(b.at + 0x0D)};
        break;
    }
    case 0x12: signal.pilot = word(b.at); signal.pilotCount = word(b.at + 2); break;
    case 0x14: {
        u32 size = b.size > 0x0A ? b.size - 0x0A : 0;
        u32 last = std::clamp<u32>(byte(b.at + 4), 1, 8);
        signal.zero = word(b.at);
        signal.one = word(b.at + 2);
        signal.at = b.at + 0x0A;
        signal.bits = size ? size * 8 - 8 + last : 0;
        signal.pause = word(b.at + 5);
        break;
    }
    case 0x15: {
        u32 size = b.size > 8 ? b.size - 8 : 0;
        u32 last = std::clamp<u32>(byte(b.at + 4), 1, 8);
        signal.zero = word(b.at) ? word(b.at) : 79;
        signal.at = b.at + 8;
        signal.bits = size ? size * 8 - 8 + last : 0;
        signal.pause = word(b.at + 2);
        break;
    }
    case 0x18: signal.pause = word(b.at + 4); break;
    case 0x19: signal.pause = word(b.at + 4); break;
    case 0x20: signal.pause = word(b.at); break;
    default: break;
    }
}

void Tape::enter(bool is48) {
    const TapeBlock &b = blocks[block];
    index = run = pulse = symbol = 0;
    second = false;
    prepare();
    switch (b.type) {
    case kPlain:
    case 0x10:
    case 0x11:
    case 0x12: phase = Pilot; return;
    case 0x13: phase = Pulses; return;
    case 0x14: phase = Data; return;
    case 0x15: phase = Samples; return;
    case 0x18: phase = Packed; return;
    case 0x19: phase = General; return;
    case 0x20:
        if (!signal.pause) {
            forward();
            playing = false;
            return;
        }
        phase = PauseTail;
        run = signal.pause;
        return;
    case 0x23: {
        int32_t jump = int16_t(word(b.at));
        int64_t to = int64_t(block) + (jump ? jump : 1);
        block = u32(std::clamp<int64_t>(to, 0, int64_t(blocks.size())));
        phase = Enter;
        return;
    }
    case 0x24:
        loopLeft = word(b.at);
        forward();
        loopAt = block;
        return;
    case 0x25:
        if (loopLeft > 1) {
            loopLeft--;
            block = std::min(loopAt, u32(blocks.size()));
            phase = Enter;
        } else {
            loopLeft = 0;
            forward();
        }
        return;
    case 0x26:
        callAt = block;
        callIndex = 0;
        [[fallthrough]];
    case 0x27: {
        if (callAt >= blocks.size() || blocks[callAt].type != 0x26) {
            forward();
            return;
        }
        const TapeBlock &c = blocks[callAt];
        if (callIndex >= word(c.at)) {
            block = callAt + 1;
            callAt = ~0u;
        } else {
            int64_t to = int64_t(callAt) + int16_t(word(c.at + 2 + 2 * callIndex++));
            block = u32(std::clamp<int64_t>(to, 0, int64_t(blocks.size())));
            if (block == callAt) block++;
        }
        phase = Enter;
        return;
    }
    case 0x2A:
        forward();
        if (is48) playing = false;
        return;
    case 0x2B:
        level = byte(b.at + 4) & 1;
        forward();
        return;
    default: forward(); return;
    }
}

u32 Tape::generalPulse(bool pilot, u32 sym, u32 n, u8 &edge) const {
    const TapeBlock &b = blocks[block];
    u32 pilotPulses = byte(b.at + 10), pilotSymbols = byte(b.at + 11);
    u32 dataPulses = byte(b.at + 16);
    if (!pilotSymbols) pilotSymbols = 256;
    u32 at = b.at + 18, wideness = 1 + 2 * pilotPulses;
    if (!pilot) {
        u32 total = wide(b.at + 6);
        if (total) at += pilotSymbols * wideness + u32(std::min<u64>(u64(total) * 3, raw.size()));
        wideness = 1 + 2 * dataPulses;
    }
    at += sym * wideness;
    edge = byte(at) & 3;
    return n < (pilot ? pilotPulses : dataPulses) ? word(at + 1 + n * 2) : 0;
}

bool Tape::generalNext() {
    const TapeBlock &b = blocks[block];
    u32 pilotTotal = wide(b.at + 6), pilotPulses = byte(b.at + 10), pilotSymbols = byte(b.at + 11);
    u32 dataTotal = wide(b.at + 12), dataPulses = byte(b.at + 16), dataSymbols = byte(b.at + 17);
    if (!pilotSymbols) pilotSymbols = 256;
    if (!dataSymbols) dataSymbols = 256;
    u32 table = b.at + 18;
    if (pilotTotal) table += pilotSymbols * (1 + 2 * pilotPulses);
    for (int guard = 0; guard < 4096; guard++) {
        bool pilot = !second;
        u32 sym;
        if (pilot) {
            if (index >= pilotTotal || u64(table) + u64(index) * 3 >= raw.size()) {
                second = true;
                index = run = pulse = 0;
                continue;
            }
            u32 at = table + index * 3;
            if (run >= word(at + 1)) {
                index++;
                run = pulse = 0;
                continue;
            }
            sym = byte(at);
        } else {
            if (index >= dataTotal) return false;
            u32 width = 0;
            while ((1u << width) < dataSymbols) width++;
            u64 at = u64(table) + (pilotTotal ? u64(pilotTotal) * 3 : 0) + (dataTotal ? dataSymbols * (1 + 2 * dataPulses) : 0);
            u64 bit = u64(index) * width;
            if (at + bit / 8 >= std::min<u64>(raw.size(), u64(b.at) + b.size)) return false;
            sym = 0;
            for (u32 n = 0; n < width; n++, bit++) sym = sym << 1 | (byte(u32(at + bit / 8)) >> (7 - (bit & 7)) & 1);
        }
        u8 edge;
        u32 t = generalPulse(pilot, sym, pulse, edge);
        if (!t) {
            pulse = 0;
            if (pilot) run++;
            else index++;
            continue;
        }
        bool v = !level;
        if (!pulse) v = edge == 0 ? !level : edge == 1 ? level : edge == 3;
        pulse++;
        hold(t, v);
        return true;
    }
    left = 35000;
    return true;
}

void Tape::next(bool is48) {
    left = 0;
    for (int guard = 0; guard < 100000 && playing && !left; guard++) {
        if (ended()) {
            playing = false;
            level = false;
            return;
        }
        const TapeBlock &b = blocks[block];
        switch (phase) {
        case Enter: enter(is48); break;
        case Pilot:
            if (index < signal.pilotCount && signal.pilot) {
                index++;
                hold(signal.pilot, !level);
            } else if (b.type == 0x12) {
                forward();
            } else {
                index = 0;
                phase = Sync1;
            }
            break;
        case Sync1:
            phase = Sync2;
            if (signal.sync1) hold(signal.sync1, !level);
            break;
        case Sync2:
            phase = Data;
            if (signal.sync2) hold(signal.sync2, !level);
            break;
        case Data: {
            if (index >= signal.bits) {
                phase = PauseHead;
                break;
            }
            bool one = byte(signal.at + index / 8) >> (7 - (index & 7)) & 1;
            u32 t = one ? signal.one : signal.zero;
            if (second) index++;
            second = !second;
            if (t) hold(t, !level);
            break;
        }
        case Pulses:
            if (index >= byte(b.at)) {
                forward();
                break;
            }
            {
                u32 t = word(b.at + 1 + 2 * index++);
                if (t) hold(t, !level);
                else level = !level;
            }
            break;
        case Samples: {
            if (index >= signal.bits) {
                phase = PauseHead;
                break;
            }
            auto sample = [&](u32 n) { return bool(byte(signal.at + n / 8) >> (7 - (n & 7)) & 1); };
            bool v = sample(index);
            u32 count = 0;
            while (index < signal.bits && count < 256 && sample(index) == v) {
                index++;
                count++;
            }
            hold(count * signal.zero, v);
            break;
        }
        case Packed: {
            u32 rate = std::max(1u, u32(word(b.at + 6) | byte(b.at + 8) << 16));
            const u8 *p = b.size > 14 ? &raw[b.at + 14] : nullptr;
            u32 size = b.size > 14 ? b.size - 14 : 0;
            auto it = unpacked.find(b.at);
            if (it != unpacked.end()) {
                p = it->second.data();
                size = u32(it->second.size());
            }
            if (index >= size) {
                phase = PauseHead;
                break;
            }
            u32 count = p[index++];
            if (!count) {
                if (size - index < 4) {
                    index = size;
                    break;
                }
                count = get32(p + index);
                index += 4;
            }
            hold(u32(std::min<u64>(u64(count) * 3500000 / rate + 1, 350000000)), !level);
            break;
        }
        case General:
            if (!generalNext()) phase = PauseHead;
            break;
        case PauseHead:
            if (!signal.pause) {
                forward();
                break;
            }
            phase = PauseTail;
            run = signal.pause - 1;
            hold(kMillisecond, !level);
            break;
        case PauseTail:
            forward();
            if (run) hold(run * kMillisecond, false);
            break;
        default: forward(); break;
        }
    }
    if (playing && !left) playing = false;
}

bool Tape::standard(const u8 *&data, u32 &size) {
    u32 n = block;
    if (phase == PauseHead || phase == PauseTail) n++;
    else if (phase != Enter && phase != Pilot) return false;
    for (; n < blocks.size(); n++) {
        const TapeBlock &b = blocks[n];
        u32 skip;
        switch (b.type) {
        case kPlain: skip = 0; break;
        case 0x10: skip = 4; break;
        case 0x11: {
            auto close = [](u32 v, u32 want) { return v > want * 9 / 10 && v < want * 11 / 10; };
            if (!close(word(b.at), 2168) || !close(word(b.at + 6), 855) || !close(word(b.at + 8), 1710) || byte(b.at + 0x0C) != 8 || word(b.at + 0x0A) < 256) return false;
            skip = 0x12;
            break;
        }
        case 0x20:
        case 0x21:
        case 0x22:
        case 0x2A:
        case 0x30:
        case 0x31:
        case 0x32:
        case 0x33:
        case 0x34:
        case 0x35:
        case 0x5A: continue;
        default: return false;
        }
        if (b.size <= skip) return false;
        data = &raw[b.at + skip];
        size = b.size - skip;
        block = n;
        phase = Enter;
        return true;
    }
    return false;
}

void Tape::consume() {
    if (!ended()) block++;
    phase = Enter;
    playing = false;
    level = false;
    left = 0;
}

}
