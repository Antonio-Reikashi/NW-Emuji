// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "DiskMasher.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <memory>

namespace {

using Bytes = std::vector<uint8_t>;
struct Broken { };

constexpr size_t archiveHead = 56, trackHead = 20, largestTrack = 32000;
constexpr size_t doubleDensity = 901120, highDensity = 2 * doubleDensity;

uint16_t crc16(const uint8_t *data, size_t size) {
    uint16_t crc = 0;
    while (size--) {
        crc ^= *data++;
        for (int i = 0; i < 8; i++) crc = uint16_t(crc & 1 ? (crc >> 1) ^ 0xa001 : crc >> 1);
    }
    return crc;
}

unsigned word(const uint8_t *p) { return unsigned(p[0] << 8 | p[1]); }

struct Distance {
    uint8_t code[256], length[256];
    constexpr Distance() : code(), length() {
        constexpr int counts[] = { 1, 3, 8, 12, 24, 16 };
        int at = 0, value = 0;
        for (int group = 0; group < 6; group++)
            for (int i = 0; i < counts[group]; i++, value++)
                for (int n = 0; n < 32 >> group; n++, at++) { code[at] = uint8_t(value); length[at] = uint8_t(3 + group); }
    }
};
constexpr Distance distance;

struct Bits {
    const Bytes &data;
    size_t at = 0;
    unsigned take(unsigned count) {
        if (at + count > data.size() * 8) throw Broken();
        unsigned value = 0;
        while (count--) { value = value << 1 | (data[at >> 3] >> (7 - (at & 7)) & 1); at++; }
        return value;
    }
};

struct Codes {
    std::array<uint16_t, 32> count { };
    std::vector<uint16_t> symbols;
    int only = -1;
    void set(const std::vector<uint8_t> &lengths) {
        only = -1;
        count.fill(0);
        symbols.clear();
        uint64_t space = 0;
        for (auto length : lengths) if (length) { count[length]++; space += 1ull << (32 - length); }
        if (space != 1ull << 32) throw Broken();
        for (unsigned length = 1; length < 32; length++)
            for (size_t i = 0; i < lengths.size(); i++) if (lengths[i] == length) symbols.push_back(uint16_t(i));
    }
    unsigned read(Bits &bits) const {
        if (only >= 0) return unsigned(only);
        if (symbols.empty()) throw Broken();
        uint64_t code = 0, first = 0;
        size_t index = 0;
        for (unsigned length = 1; length < 32; length++) {
            code = code << 1 | bits.take(1);
            first <<= 1;
            if (code < first + count[length]) return symbols[index + size_t(code - first)];
            first += count[length];
            index += count[length];
        }
        throw Broken();
    }
};

class Adaptive {
    static constexpr int kinds = 314, size = 2 * kinds - 1, root = size - 1;
    std::array<uint16_t, size + 1> weight;
    std::array<uint16_t, size + kinds> parent;
    std::array<uint16_t, size> child;

    void rebuild() {
        int leaves = 0;
        for (int i = 0; i < size; i++) if (child[size_t(i)] >= size) {
            weight[size_t(leaves)] = uint16_t((weight[size_t(i)] + 1) / 2);
            child[size_t(leaves++)] = child[size_t(i)];
        }
        for (int i = 0, j = kinds; j < size; i += 2, j++) {
            const auto sum = uint16_t(weight[size_t(i)] + weight[size_t(i + 1)]);
            int k = j;
            while (k > 0 && sum < weight[size_t(k - 1)]) k--;
            std::copy_backward(weight.begin() + k, weight.begin() + j, weight.begin() + j + 1);
            std::copy_backward(child.begin() + k, child.begin() + j, child.begin() + j + 1);
            weight[size_t(k)] = sum;
            child[size_t(k)] = uint16_t(i);
        }
        for (int i = 0; i < size; i++) link(i);
    }

    void link(int node) {
        const unsigned below = child[size_t(node)];
        parent[below] = uint16_t(node);
        if (below < size) parent[below + 1] = uint16_t(node);
    }

    void raise(unsigned symbol) {
        if (weight[root] == 0x8000) rebuild();
        unsigned node = parent[symbol + size];
        do {
            const unsigned value = ++weight[node];
            if (value > weight[node + 1]) {
                unsigned other = node + 1;
                while (value > weight[other + 1]) other++;
                weight[node] = weight[other];
                weight[other] = uint16_t(value);
                std::swap(child[node], child[other]);
                link(int(node));
                link(int(other));
                node = other;
            }
        } while ((node = parent[node]) != 0);
    }

public:
    void reset() {
        for (int i = 0; i < kinds; i++) {
            weight[size_t(i)] = 1;
            child[size_t(i)] = uint16_t(i + size);
            parent[size_t(i + size)] = uint16_t(i);
        }
        for (int i = 0, j = kinds; j < size; i += 2, j++) {
            weight[size_t(j)] = uint16_t(weight[size_t(i)] + weight[size_t(i + 1)]);
            child[size_t(j)] = uint16_t(i);
            parent[size_t(i)] = parent[size_t(i + 1)] = uint16_t(j);
        }
        weight[size] = 0xffff;
        parent[root] = 0;
    }
    unsigned read(Bits &bits) {
        unsigned node = child[root];
        while (node < size) node = child[node + bits.take(1)];
        node -= size;
        raise(node);
        return node;
    }
};

class Unpacker {
    std::array<uint8_t, 0x4000> history;
    unsigned quick, medium, deep, heavy, lastDistance;
    Adaptive tree;
    Codes literals, distances;
    unsigned distanceKinds = 0;

    static void copy(Bytes &out, std::array<uint8_t, 0x4000> &history, unsigned &place, unsigned mask, unsigned back, unsigned count) {
        unsigned from = place - back - 1;
        while (count--) {
            const uint8_t value = history[from++ & mask];
            history[place++ & mask] = value;
            out.push_back(value);
        }
    }
    static void put(Bytes &out, std::array<uint8_t, 0x4000> &history, unsigned &place, unsigned mask, unsigned value) {
        history[place++ & mask] = uint8_t(value);
        out.push_back(uint8_t(value));
    }
    static unsigned spread(Bits &bits, unsigned index) {
        const unsigned length = distance.length[index];
        return ((index << length) | bits.take(length)) & 0xff;
    }

    static Bytes runs(const Bytes &in, size_t size) {
        Bytes out;
        size_t at = 0;
        auto next = [&]() -> uint8_t { if (at >= in.size()) throw Broken(); return in[at++]; };
        while (out.size() < size) {
            const uint8_t value = next();
            if (value != 0x90) { out.push_back(value); continue; }
            size_t count = next();
            if (!count) { out.push_back(value); continue; }
            const uint8_t filler = next();
            if (count == 0xff) { count = size_t(next()) << 8; count |= next(); }
            if (count > size - out.size()) throw Broken();
            out.insert(out.end(), count, filler);
        }
        return out;
    }

    Bytes unpackQuick(const Bytes &in, size_t size) {
        Bits bits { in };
        Bytes out;
        while (out.size() < size) {
            if (bits.take(1)) { put(out, history, quick, 0xff, bits.take(8)); continue; }
            const unsigned count = bits.take(2) + 2;
            copy(out, history, quick, 0xff, bits.take(8), count);
        }
        quick = (quick + 5) & 0xff;
        return out;
    }

    Bytes unpackMedium(const Bytes &in, size_t size) {
        Bits bits { in };
        Bytes out;
        while (out.size() < size) {
            if (bits.take(1)) { put(out, history, medium, 0x3fff, bits.take(8)); continue; }
            const unsigned head = bits.take(8), count = distance.code[head] + 3u, high = spread(bits, head);
            const unsigned low = spread(bits, high);
            copy(out, history, medium, 0x3fff, unsigned(distance.code[high]) << 8 | low, count);
        }
        medium = (medium + 66) & 0x3fff;
        return out;
    }

    Bytes unpackDeep(const Bytes &in, size_t size) {
        Bits bits { in };
        Bytes out;
        while (out.size() < size) {
            const unsigned symbol = tree.read(bits);
            if (symbol < 256) { put(out, history, deep, 0x3fff, symbol); continue; }
            const unsigned high = bits.take(8), low = spread(bits, high);
            copy(out, history, deep, 0x3fff, unsigned(distance.code[high]) << 8 | low, symbol - 253);
        }
        deep = (deep + 60) & 0x3fff;
        return out;
    }

    static void readCodes(Bits &bits, Codes &codes, unsigned kinds, unsigned countBits, unsigned lengthBits) {
        const unsigned count = bits.take(countBits);
        if (count > kinds) throw Broken();
        if (!count) {
            const unsigned only = bits.take(countBits);
            if (only >= kinds) throw Broken();
            codes.only = int(only);
            return;
        }
        std::vector<uint8_t> lengths(kinds);
        for (unsigned i = 0; i < count; i++) lengths[i] = uint8_t(bits.take(lengthBits));
        codes.set(lengths);
    }

    Bytes unpackHeavy(const Bytes &in, size_t size, bool large, bool fresh) {
        const unsigned mask = large ? 0x1fff : 0x0fff, kinds = large ? 15 : 14;
        Bits bits { in };
        if (fresh) {
            readCodes(bits, literals, 510, 9, 5);
            readCodes(bits, distances, kinds, 5, 4);
            distanceKinds = kinds;
        }
        if (distanceKinds != kinds) throw Broken();
        Bytes out;
        while (out.size() < size) {
            const unsigned symbol = literals.read(bits);
            if (symbol < 256) { put(out, history, heavy, mask, symbol); continue; }
            const unsigned slot = distances.read(bits);
            if (slot != kinds - 1) lastDistance = slot ? 1u << (slot - 1) | bits.take(slot - 1) : 0;
            copy(out, history, heavy, mask, lastDistance, symbol - 253);
        }
        return out;
    }

public:
    Unpacker() { restart(); }

    void restart() {
        history.fill(0);
        quick = 251;
        medium = 0x3fbe;
        deep = 0x3fc4;
        heavy = lastDistance = 0;
        tree.reset();
    }

    Bytes track(const Bytes &in, unsigned mode, unsigned flags, size_t middle, size_t size) {
        Bytes out;
        switch (mode) {
            case 0: out = in; break;
            case 1: out = runs(in, size); break;
            case 2: out = runs(unpackQuick(in, middle), size); break;
            case 3: out = runs(unpackMedium(in, middle), size); break;
            case 4: out = runs(unpackDeep(in, middle), size); break;
            case 5: case 6:
                out = unpackHeavy(in, middle, mode == 6, flags & 2);
                if (flags & 4) out = runs(out, size);
                break;
            default: throw Broken();
        }
        out.resize(size);
        if (!(flags & 1)) restart();
        return out;
    }
};

}

DiskMasherResult unpackDiskMasher(const uint8_t *data, size_t size, std::vector<uint8_t> &disk) {
    if (size < archiveHead || std::memcmp(data, "DMS!", 4)) return DiskMasherResult::NotADisk;
    if (crc16(data + 4, archiveHead - 6) != word(data + archiveHead - 2)) return DiskMasherResult::Damaged;
    if (word(data + 50) == 7) return DiskMasherResult::NotADisk;
    if (data[11] & 2) return DiskMasherResult::Protected;
    disk.clear();
    size_t at = archiveHead, cylinder = 0;
    auto unpacker = std::make_unique<Unpacker>();
    try {
        while (at < size) {
            const uint8_t *head = data + at;
            if (size - at < 2 || head[0] != 'T' || head[1] != 'R') break;
            if (size - at < trackHead || crc16(head, trackHead - 2) != word(head + 18)) return DiskMasherResult::Damaged;
            const size_t number = word(head + 2), packed = word(head + 6), middle = word(head + 8), length = word(head + 10);
            at += trackHead;
            if (packed > largestTrack || middle > largestTrack || length > largestTrack || packed > size - at) return DiskMasherResult::Damaged;
            if (crc16(data + at, packed) != word(head + 16)) return DiskMasherResult::Damaged;
            const Bytes in(data + at, data + at + packed);
            at += packed;
            if (number >= 80 || length <= 2048) continue;
            const Bytes out = unpacker->track(in, head[13], head[12], middle, length);
            unsigned sum = 0;
            for (auto value : out) sum += value;
            if (uint16_t(sum) != word(head + 14)) return DiskMasherResult::Damaged;
            if (!cylinder) cylinder = length;
            const size_t start = number * cylinder;
            if (disk.size() < start + length) disk.resize(start + length);
            std::copy(out.begin(), out.end(), disk.begin() + long(start));
        }
    } catch (Broken &) {
        return DiskMasherResult::Damaged;
    }
    if (disk.empty() || disk.size() > highDensity) return DiskMasherResult::Damaged;
    disk.resize(disk.size() > doubleDensity ? highDensity : doubleDensity);
    return DiskMasherResult::Good;
}
