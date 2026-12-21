// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>

#include "common/zbic_compression.h"

namespace Common::Compression {
namespace {

constexpr u32 ZstandardMagic = 0xFD2FB528;
constexpr u32 ZbicMagic = 0x4349425A;
constexpr u32 SkippableMagicMask = 0xFFFFFFF0;
constexpr u32 SkippableMagic = 0x184D2A50;
constexpr size_t MaxBlockSize = 128 * 1024;
constexpr u32 MaxHuffmanBits = 11;

enum class Format { Zstandard, Zbic };

u32 Load32(const u8* p) {
    return u32(p[0]) | u32(p[1]) << 8 | u32(p[2]) << 16 | u32(p[3]) << 24;
}

u64 Load64(const u8* p) {
    return u64(Load32(p)) | u64(Load32(p + 4)) << 32;
}

u32 HighBit(u32 v) {
    return 31 - u32(std::countl_zero(v));
}

class Xxh64 {
public:
    static u64 Hash(const u8* data, size_t size) {
        const u8* p = data;
        const u8* const end = data + size;
        u64 acc;
        if (size >= 32) {
            u64 v1 = Prime1 + Prime2;
            u64 v2 = Prime2;
            u64 v3 = 0;
            u64 v4 = 0 - Prime1;
            do {
                v1 = Round(v1, Load64(p));
                v2 = Round(v2, Load64(p + 8));
                v3 = Round(v3, Load64(p + 16));
                v4 = Round(v4, Load64(p + 24));
                p += 32;
            } while (end - p >= 32);
            acc = std::rotl(v1, 1) + std::rotl(v2, 7) + std::rotl(v3, 12) + std::rotl(v4, 18);
            acc = Merge(acc, v1);
            acc = Merge(acc, v2);
            acc = Merge(acc, v3);
            acc = Merge(acc, v4);
        } else {
            acc = Prime5;
        }
        acc += size;
        while (end - p >= 8) {
            acc ^= Round(0, Load64(p));
            acc = std::rotl(acc, 27) * Prime1 + Prime4;
            p += 8;
        }
        if (end - p >= 4) {
            acc ^= u64(Load32(p)) * Prime1;
            acc = std::rotl(acc, 23) * Prime2 + Prime3;
            p += 4;
        }
        while (p < end) {
            acc ^= u64(*p++) * Prime5;
            acc = std::rotl(acc, 11) * Prime1;
        }
        acc ^= acc >> 33;
        acc *= Prime2;
        acc ^= acc >> 29;
        acc *= Prime3;
        acc ^= acc >> 32;
        return acc;
    }

private:
    static constexpr u64 Prime1 = 0x9E3779B185EBCA87ULL;
    static constexpr u64 Prime2 = 0xC2B2AE3D27D4EB4FULL;
    static constexpr u64 Prime3 = 0x165667B19E3779F9ULL;
    static constexpr u64 Prime4 = 0x85EBCA77C2B2AE63ULL;
    static constexpr u64 Prime5 = 0x27D4EB2F165667C5ULL;

    static u64 Round(u64 acc, u64 input) {
        acc += input * Prime2;
        return std::rotl(acc, 31) * Prime1;
    }
    static u64 Merge(u64 acc, u64 value) {
        acc ^= Round(0, value);
        return acc * Prime1 + Prime4;
    }
};

class ReverseBits {
public:
    bool Init(const u8* data, size_t size) {
        if (size == 0 || data[size - 1] == 0) {
            return false;
        }
        bytes = data;
        length = size;
        remaining = s64(8 * (size - 1) + HighBit(data[size - 1]));
        return true;
    }

    u32 Peek(u32 count) const {
        if (count == 0) {
            return 0;
        }
        const s64 start = remaining - s64(count);
        if (start >= 0) {
            return Extract(u64(start), count);
        }
        const u32 available = u32(std::max<s64>(remaining, 0));
        if (available == 0) {
            return 0;
        }
        return Extract(0, available) << (count - available);
    }

    void Skip(u32 count) {
        remaining -= count;
    }

    u32 Read(u32 count) {
        const u32 value = Peek(count);
        Skip(count);
        return value;
    }

    bool Overflowed() const {
        return remaining < 0;
    }
    bool Finished() const {
        return remaining == 0;
    }

private:
    u32 Extract(u64 start, u32 count) const {
        const size_t first = size_t(start >> 3);
        u64 window = 0;
        if (length - first >= 8) {
            window = Load64(bytes + first);
            return u32((window >> (start & 7)) & ((u64(1) << count) - 1));
        }
        for (size_t i = 0; i < length - first; ++i) {
            window |= u64(bytes[first + i]) << (8 * i);
        }
        return u32((window >> (start & 7)) & ((u64(1) << count) - 1));
    }

    const u8* bytes = nullptr;
    size_t length = 0;
    s64 remaining = 0;
};

struct Distribution {
    std::array<s16, 64> counts{};
    u32 symbols = 0;
    u32 accuracy_log = 0;
};

struct FseEntry {
    u16 baseline;
    u8 symbol;
    u8 bits;
};

struct FseTable {
    std::array<FseEntry, 1 << 9> entries{};
    u32 accuracy_log = 0;
    bool valid = false;

    bool Build(const Distribution& dist) {
        const u32 size = 1u << dist.accuracy_log;
        const u32 mask = size - 1;
        std::array<u16, 64> next{};
        std::array<u8, 1 << 9> spread{};
        u32 high = size - 1;
        for (u32 s = 0; s < dist.symbols; ++s) {
            if (dist.counts[s] == -1) {
                spread[high--] = u8(s);
                next[s] = 1;
            } else {
                next[s] = u16(dist.counts[s]);
            }
        }
        const u32 step = (size >> 1) + (size >> 3) + 3;
        u32 position = 0;
        for (u32 s = 0; s < dist.symbols; ++s) {
            for (s32 i = 0; i < dist.counts[s]; ++i) {
                spread[position] = u8(s);
                do {
                    position = (position + step) & mask;
                } while (position > high);
            }
        }
        if (position != 0) {
            return false;
        }
        for (u32 state = 0; state < size; ++state) {
            const u8 symbol = spread[state];
            const u32 counter = next[symbol]++;
            const u32 bits = dist.accuracy_log - HighBit(counter);
            entries[state] = {u16((counter << bits) - size), symbol, u8(bits)};
        }
        accuracy_log = dist.accuracy_log;
        valid = true;
        return true;
    }
};

class FseState {
public:
    void Init(const FseTable& t, ReverseBits& bits) {
        table = &t;
        state = bits.Read(t.accuracy_log);
    }
    u8 Symbol() const {
        return table->entries[state].symbol;
    }
    void Update(ReverseBits& bits) {
        const FseEntry& e = table->entries[state];
        state = e.baseline + bits.Read(e.bits);
    }

private:
    const FseTable* table = nullptr;
    u32 state = 0;
};

std::optional<size_t> ReadStandardTableDescription(const u8* src, size_t size, u32 max_symbol,
                                                   u32 max_log, Distribution& dist) {
    size_t pos = 0;
    u32 bit = 0;
    const auto peek = [&](u32 count) -> u32 {
        u64 window = 0;
        for (size_t i = 0; i < 5 && pos + i < size; ++i) {
            window |= u64(src[pos + i]) << (8 * i);
        }
        return u32((window >> bit) & ((u64(1) << count) - 1));
    };
    const auto skip = [&](u32 count) {
        bit += count;
        pos += bit >> 3;
        bit &= 7;
    };
    if (size == 0) {
        return std::nullopt;
    }
    const u32 log = peek(4) + 5;
    skip(4);
    if (log > max_log) {
        return std::nullopt;
    }
    s32 remaining = (1 << log) + 1;
    s32 threshold = 1 << log;
    u32 bits = log + 1;
    u32 symbol = 0;
    while (remaining > 1) {
        if (symbol > max_symbol || pos >= size) {
            return std::nullopt;
        }
        const s32 max = 2 * threshold - 1 - remaining;
        s32 value;
        if (s32(peek(bits - 1)) < max) {
            value = s32(peek(bits - 1));
            skip(bits - 1);
        } else {
            value = s32(peek(bits));
            if (value >= threshold) {
                value -= max;
            }
            skip(bits);
        }
        const s32 count = value - 1;
        dist.counts[symbol++] = s16(count);
        remaining -= count < 0 ? -count : count;
        if (remaining < 1) {
            return std::nullopt;
        }
        if (count == 0) {
            for (;;) {
                const u32 repeat = peek(2);
                skip(2);
                if (symbol + repeat > max_symbol + 1) {
                    return std::nullopt;
                }
                for (u32 i = 0; i < repeat; ++i) {
                    dist.counts[symbol++] = 0;
                }
                if (repeat != 3) {
                    break;
                }
            }
        }
        while (remaining < threshold && threshold > 1) {
            --bits;
            threshold >>= 1;
        }
    }
    if (remaining != 1 || pos + (bit ? 1 : 0) > size) {
        return std::nullopt;
    }
    dist.symbols = symbol;
    dist.accuracy_log = log;
    return pos + (bit ? 1 : 0);
}

std::optional<size_t> ReadZbicTableDescription(const u8* src, size_t size, u32 max_symbol,
                                               u32 max_log, Distribution& dist) {
    if (size == 0) {
        return std::nullopt;
    }
    const bool shifted = (src[0] & 0x80) != 0;
    const size_t length = src[0] & 0x7F;
    if (length == 0 || length + 1 > size) {
        return std::nullopt;
    }
    const u8* const body = src + 1;
    ptrdiff_t next = ptrdiff_t(length) - 1;
    u64 state = 0;
    const auto refill = [&] {
        while (state < (u64(1) << 40) && next >= 0) {
            state = (state << 8) | body[next--];
        }
    };
    const auto field = [&](u64 range) -> u32 {
        const u64 value = state % range;
        state /= range;
        refill();
        return u32(value);
    };
    refill();
    const u32 largest = field(52) + 1;
    const u32 log = field(8) + 5;
    if (largest > max_symbol || log > max_log) {
        return std::nullopt;
    }
    const u32 symbols = largest + 1;
    const s32 sum = s32(field(u64(1) << log)) + 1;
    u32 span = 1;
    while (span < symbols) {
        span <<= 1;
    }

    struct Part {
        u32 low, high;
        s32 share;
    };
    std::array<Part, 16> stack;
    size_t depth = 0;
    stack[depth++] = {0, span, shifted ? sum + s32(symbols) : sum};
    while (depth > 0) {
        const Part part = stack[--depth];
        if (part.high - part.low == 1) {
            if (part.low < symbols) {
                dist.counts[part.low] = s16(shifted ? part.share - 1 : part.share);
            } else if (part.share != 0) {
                return std::nullopt;
            }
            continue;
        }
        const u32 middle = (part.low + part.high) / 2;
        const s32 lower = s32(field(u64(part.share) + 1));
        stack[depth++] = {part.low, middle, lower};
        stack[depth++] = {middle, part.high, part.share - lower};
    }

    s32 slots = 0;
    for (u32 s = 0; s < symbols; ++s) {
        slots += dist.counts[s] < 0 ? 1 : dist.counts[s];
    }
    if (slots != (1 << log)) {
        return std::nullopt;
    }
    dist.symbols = symbols;
    dist.accuracy_log = log;
    return length + 1;
}

std::optional<size_t> ReadTableDescription(Format format, const u8* src, size_t size,
                                           u32 max_symbol, u32 max_log, Distribution& dist) {
    dist = {};
    return format == Format::Zbic
               ? ReadZbicTableDescription(src, size, max_symbol, max_log, dist)
               : ReadStandardTableDescription(src, size, max_symbol, max_log, dist);
}

struct HuffmanTable {
    struct Entry {
        u8 symbol;
        u8 bits;
    };
    std::array<Entry, 1 << MaxHuffmanBits> entries{};
    u32 max_bits = 0;
    bool valid = false;
};

std::optional<size_t> ReadHuffmanTable(Format format, const u8* src, size_t size,
                                       HuffmanTable& table) {
    if (size == 0) {
        return std::nullopt;
    }
    std::array<u8, 256> weights{};
    u32 count = 0;
    const u32 header = src[0];
    size_t used;
    if (header >= 128) {
        count = header - 127;
        used = 1 + (count + 1) / 2;
        if (used > size) {
            return std::nullopt;
        }
        for (u32 i = 0; i < count; ++i) {
            const u8 byte = src[1 + i / 2];
            weights[i] = (i & 1) ? (byte & 15) : (byte >> 4);
        }
    } else {
        used = 1 + header;
        if (header == 0 || used > size) {
            return std::nullopt;
        }
        Distribution dist;
        const auto described =
            ReadTableDescription(format, src + 1, header, MaxHuffmanBits + 1, 6, dist);
        if (!described) {
            return std::nullopt;
        }
        FseTable fse;
        if (!fse.Build(dist)) {
            return std::nullopt;
        }
        ReverseBits bits;
        if (!bits.Init(src + 1 + *described, header - *described)) {
            return std::nullopt;
        }
        FseState even, odd;
        even.Init(fse, bits);
        odd.Init(fse, bits);
        for (;;) {
            if (count + 2 > 255) {
                return std::nullopt;
            }
            weights[count++] = even.Symbol();
            even.Update(bits);
            if (bits.Overflowed()) {
                weights[count++] = odd.Symbol();
                break;
            }
            weights[count++] = odd.Symbol();
            odd.Update(bits);
            if (bits.Overflowed()) {
                weights[count++] = even.Symbol();
                break;
            }
        }
    }

    u32 total = 0;
    for (u32 i = 0; i < count; ++i) {
        if (weights[i] > MaxHuffmanBits) {
            return std::nullopt;
        }
        if (weights[i] != 0) {
            total += 1u << (weights[i] - 1);
        }
    }
    if (total == 0) {
        return std::nullopt;
    }
    const u32 max_bits = HighBit(total) + 1;
    const u32 rest = (1u << max_bits) - total;
    if (max_bits > MaxHuffmanBits || !std::has_single_bit(rest)) {
        return std::nullopt;
    }
    weights[count++] = u8(HighBit(rest) + 1);

    std::array<u32, MaxHuffmanBits + 2> start{};
    for (u32 i = 0; i < count; ++i) {
        if (weights[i] != 0) {
            start[weights[i]] += 1u << (weights[i] - 1);
        }
    }
    u32 position = 0;
    for (u32 w = 1; w <= MaxHuffmanBits + 1; ++w) {
        const u32 span = start[w];
        start[w] = position;
        position += span;
    }
    for (u32 i = 0; i < count; ++i) {
        const u32 w = weights[i];
        if (w == 0) {
            continue;
        }
        const u32 span = 1u << (w - 1);
        for (u32 j = 0; j < span; ++j) {
            table.entries[start[w] + j] = {u8(i), u8(max_bits + 1 - w)};
        }
        start[w] += span;
    }
    table.max_bits = max_bits;
    table.valid = true;
    return used;
}

bool DecodeHuffmanStream(const HuffmanTable& table, const u8* src, size_t size, u8* dst,
                         size_t count) {
    ReverseBits bits;
    if (!bits.Init(src, size)) {
        return false;
    }
    for (size_t i = 0; i < count; ++i) {
        const auto& e = table.entries[bits.Peek(table.max_bits)];
        dst[i] = e.symbol;
        bits.Skip(e.bits);
    }
    return bits.Finished();
}

constexpr std::array<u32, 36> LiteralLengthBase = {
    0,  1,  2,  3,  4,  5,  6,  7,  8,   9,   10,  11,   12,   13,   14,   15,    16,    18,
    20, 22, 24, 28, 32, 40, 48, 64, 128, 256, 512, 1024, 2048, 4096, 8192, 16384, 32768, 65536};
constexpr std::array<u8, 36> LiteralLengthBits = {0, 0, 0, 0, 0, 0,  0,  0,  0,  0,  0,  0,
                                                  0, 0, 0, 0, 1, 1,  1,  1,  2,  2,  3,  3,
                                                  4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
constexpr std::array<u32, 53> MatchLengthBase = {
    3,  4,  5,  6,  7,  8,  9,  10,  11,  12,  13,   14,   15,   16,   17,    18,    19,   20,
    21, 22, 23, 24, 25, 26, 27, 28,  29,  30,  31,   32,   33,   34,   35,    37,    39,   41,
    43, 47, 51, 59, 67, 83, 99, 131, 259, 515, 1027, 2051, 4099, 8195, 16387, 32771, 65539};
constexpr std::array<u8, 53> MatchLengthBits = {
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,  0,  0,  0,  0,  0,  0, 0,
    0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 3, 3, 4, 4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};

Distribution Predefined(std::initializer_list<s16> counts, u32 log) {
    Distribution d;
    std::copy(counts.begin(), counts.end(), d.counts.begin());
    d.symbols = u32(counts.size());
    d.accuracy_log = log;
    return d;
}

const FseTable& PredefinedTable(u32 kind) {
    static const std::array<FseTable, 3> tables = [] {
        std::array<FseTable, 3> t;
        t[0].Build(Predefined({4, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1,  1,  2,  2,
                               2, 2, 2, 2, 2, 2, 2, 3, 2, 1, 1, 1, 1, 1, -1, -1, -1, -1},
                              6));
        t[1].Build(Predefined({1, 1, 1, 1, 1, 1, 2, 2, 2, 1,  1,  1,  1,  1, 1,
                               1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1},
                              5));
        t[2].Build(Predefined({1, 4, 3, 2, 2, 2, 2, 2, 2, 1, 1,  1,  1,  1,  1,  1,  1, 1,
                               1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1,  1,  1,  1,  1,  1,  1, 1,
                               1, 1, 1, 1, 1, 1, 1, 1, 1, 1, -1, -1, -1, -1, -1, -1, -1},
                              6));
        return t;
    }();
    return tables[kind];
}

class FrameDecoder {
public:
    FrameDecoder(Format format_, u8* out_, size_t capacity_)
        : format{format_}, out{out_}, capacity{capacity_} {}

    std::optional<size_t> DecodeAll(const u8* src, size_t size) {
        const u32 magic = format == Format::Zbic ? ZbicMagic : ZstandardMagic;
        size_t pos = 0;
        while (pos < size) {
            if (size - pos < 4) {
                return std::nullopt;
            }
            const u32 m = Load32(src + pos);
            if ((m & SkippableMagicMask) == SkippableMagic) {
                if (size - pos < 8) {
                    return std::nullopt;
                }
                const u64 skip = Load32(src + pos + 4);
                if (skip > size - pos - 8) {
                    return std::nullopt;
                }
                pos += 8 + size_t(skip);
                continue;
            }
            if (m != magic) {
                return std::nullopt;
            }
            const auto used = DecodeFrame(src + pos + 4, size - pos - 4);
            if (!used) {
                return std::nullopt;
            }
            pos += 4 + *used;
        }
        return written;
    }

private:
    std::optional<size_t> DecodeFrame(const u8* src, size_t size) {
        if (size < 1) {
            return std::nullopt;
        }
        const u8 descriptor = src[0];
        const u32 size_flag = descriptor >> 6;
        const bool single_segment = (descriptor >> 5) & 1;
        const bool checksum = (descriptor >> 2) & 1;
        const u32 dict_flag = descriptor & 3;
        if (descriptor & 0x08) {
            return std::nullopt;
        }
        size_t pos = 1;
        if (!single_segment) {
            if (pos >= size) {
                return std::nullopt;
            }
            if ((src[pos] >> 3) + 10 > 31) {
                return std::nullopt;
            }
            ++pos;
        }
        static constexpr std::array<size_t, 4> DictSizes = {0, 1, 2, 4};
        const size_t dict_size = DictSizes[dict_flag];
        if (size - pos < dict_size) {
            return std::nullopt;
        }
        u32 dict_id = 0;
        for (size_t i = 0; i < dict_size; ++i) {
            dict_id |= u32(src[pos + i]) << (8 * i);
        }
        if (dict_id != 0) {
            return std::nullopt;
        }
        pos += dict_size;
        static constexpr std::array<size_t, 4> ContentSizes = {0, 2, 4, 8};
        const size_t content_bytes =
            (size_flag == 0 && single_segment) ? 1 : ContentSizes[size_flag];
        std::optional<u64> content_size;
        if (content_bytes > 0) {
            if (size - pos < content_bytes) {
                return std::nullopt;
            }
            u64 value = 0;
            for (size_t i = 0; i < content_bytes; ++i) {
                value |= u64(src[pos + i]) << (8 * i);
            }
            if (content_bytes == 2) {
                value += 256;
            }
            content_size = value;
            pos += content_bytes;
        }

        frame_start = written;
        repeat = {1, 4, 8};
        huffman.valid = false;
        for (auto& t : tables) {
            t.valid = false;
        }

        for (;;) {
            if (size - pos < 3) {
                return std::nullopt;
            }
            const u32 header = u32(src[pos]) | u32(src[pos + 1]) << 8 | u32(src[pos + 2]) << 16;
            pos += 3;
            const bool last = header & 1;
            const u32 type = (header >> 1) & 3;
            const size_t block_size = header >> 3;
            switch (type) {
            case 0:
                if (block_size > MaxBlockSize || size - pos < block_size ||
                    capacity - written < block_size) {
                    return std::nullopt;
                }
                std::memcpy(out + written, src + pos, block_size);
                written += block_size;
                pos += block_size;
                break;
            case 1:
                if (block_size > MaxBlockSize || size - pos < 1 ||
                    capacity - written < block_size) {
                    return std::nullopt;
                }
                std::memset(out + written, src[pos], block_size);
                written += block_size;
                pos += 1;
                break;
            case 2:
                if (block_size > MaxBlockSize || size - pos < block_size ||
                    !DecodeBlock(src + pos, block_size)) {
                    return std::nullopt;
                }
                pos += block_size;
                break;
            default:
                return std::nullopt;
            }
            if (last) {
                break;
            }
        }

        if (content_size && *content_size != written - frame_start) {
            return std::nullopt;
        }
        if (checksum) {
            if (size - pos < 4) {
                return std::nullopt;
            }
            const u64 hash = Xxh64::Hash(out + frame_start, written - frame_start);
            if (u32(hash) != Load32(src + pos)) {
                return std::nullopt;
            }
            pos += 4;
        }
        return pos;
    }

    bool DecodeBlock(const u8* src, size_t size) {
        const size_t block_start = written;
        const auto literal_bytes = DecodeLiterals(src, size);
        if (!literal_bytes) {
            return false;
        }
        return DecodeSequences(src + *literal_bytes, size - *literal_bytes) &&
               written - block_start <= MaxBlockSize;
    }

    std::optional<size_t> DecodeLiterals(const u8* src, size_t size) {
        if (size == 0) {
            return std::nullopt;
        }
        const u32 type = src[0] & 3;
        const u32 size_format = (src[0] >> 2) & 3;
        if (type == 0 || type == 1) {
            size_t header, regenerated;
            if (size_format == 0 || size_format == 2) {
                header = 1;
                regenerated = src[0] >> 3;
            } else if (size_format == 1) {
                header = 2;
                if (size < 2) {
                    return std::nullopt;
                }
                regenerated = (src[0] >> 4) | (size_t(src[1]) << 4);
            } else {
                header = 3;
                if (size < 3) {
                    return std::nullopt;
                }
                regenerated = (src[0] >> 4) | (size_t(src[1]) << 4) | (size_t(src[2]) << 12);
            }
            if (regenerated > MaxBlockSize) {
                return std::nullopt;
            }
            literal_count = regenerated;
            if (type == 0) {
                if (size - header < regenerated) {
                    return std::nullopt;
                }
                std::memcpy(literals.data(), src + header, regenerated);
                return header + regenerated;
            }
            if (size - header < 1) {
                return std::nullopt;
            }
            std::memset(literals.data(), src[header], regenerated);
            return header + 1;
        }

        size_t header;
        u32 field_bits;
        bool four_streams = true;
        switch (size_format) {
        case 0:
            four_streams = false;
            header = 3;
            field_bits = 10;
            break;
        case 1:
            header = 3;
            field_bits = 10;
            break;
        case 2:
            header = 4;
            field_bits = 14;
            break;
        default:
            header = 5;
            field_bits = 18;
            break;
        }
        if (size < header) {
            return std::nullopt;
        }
        u64 fields = 0;
        for (size_t i = 0; i < header; ++i) {
            fields |= u64(src[i]) << (8 * i);
        }
        const u64 mask = (u64(1) << field_bits) - 1;
        const size_t regenerated = size_t((fields >> 4) & mask);
        const size_t compressed = size_t((fields >> (4 + field_bits)) & mask);
        if (regenerated > MaxBlockSize || compressed > size - header) {
            return std::nullopt;
        }
        const u8* data = src + header;
        size_t data_size = compressed;
        if (type == 2) {
            const auto tree = ReadHuffmanTable(format, data, data_size, huffman);
            if (!tree) {
                huffman.valid = false;
                return std::nullopt;
            }
            data += *tree;
            data_size -= *tree;
        } else if (!huffman.valid) {
            return std::nullopt;
        }
        if (!four_streams) {
            if (!DecodeHuffmanStream(huffman, data, data_size, literals.data(), regenerated)) {
                return std::nullopt;
            }
        } else {
            if (data_size < 6) {
                return std::nullopt;
            }
            const size_t s1 = data[0] | size_t(data[1]) << 8;
            const size_t s2 = data[2] | size_t(data[3]) << 8;
            const size_t s3 = data[4] | size_t(data[5]) << 8;
            if (s1 + s2 + s3 > data_size - 6) {
                return std::nullopt;
            }
            const size_t s4 = data_size - 6 - s1 - s2 - s3;
            const size_t part = (regenerated + 3) / 4;
            if (part * 3 > regenerated) {
                return std::nullopt;
            }
            const u8* stream = data + 6;
            const std::array<size_t, 4> sizes = {s1, s2, s3, s4};
            for (size_t i = 0; i < 4; ++i) {
                const size_t count = i < 3 ? part : regenerated - 3 * part;
                if (!DecodeHuffmanStream(huffman, stream, sizes[i], literals.data() + i * part,
                                         count)) {
                    return std::nullopt;
                }
                stream += sizes[i];
            }
        }
        literal_count = regenerated;
        return header + compressed;
    }

    bool ReadTableMode(u32 mode, u32 kind, const u8* src, size_t size, size_t& pos) {
        static constexpr std::array<u32, 3> MaxSymbols = {35, 31, 52};
        static constexpr std::array<u32, 3> MaxLogs = {9, 8, 9};
        FseTable& table = tables[kind];
        switch (mode) {
        case 0:
            table = PredefinedTable(kind);
            return true;
        case 1:
            if (pos >= size || src[pos] > MaxSymbols[kind]) {
                return false;
            }
            table.entries[0] = {0, src[pos], 0};
            table.accuracy_log = 0;
            table.valid = true;
            ++pos;
            return true;
        case 2: {
            Distribution d;
            const auto used = ReadTableDescription(format, src + pos, size - pos, MaxSymbols[kind],
                                                   MaxLogs[kind], d);
            if (!used || !table.Build(d)) {
                table.valid = false;
                return false;
            }
            pos += *used;
            return true;
        }
        default:
            return table.valid;
        }
    }

    bool DecodeSequences(const u8* src, size_t size) {
        if (size == 0) {
            return false;
        }
        size_t count = src[0];
        size_t pos = 1;
        if (count >= 128) {
            if (count < 255) {
                if (size < 2) {
                    return false;
                }
                count = ((count - 128) << 8) + src[1];
                pos = 2;
            } else {
                if (size < 3) {
                    return false;
                }
                count = src[1] + (size_t(src[2]) << 8) + 0x7F00;
                pos = 3;
            }
        }
        if (count == 0) {
            return pos == size && CopyLiterals(0, literal_count);
        }
        if (pos >= size) {
            return false;
        }
        const u8 modes = src[pos++];
        if (modes & 3) {
            return false;
        }
        if (!ReadTableMode(modes >> 6, 0, src, size, pos) ||
            !ReadTableMode((modes >> 4) & 3, 1, src, size, pos) ||
            !ReadTableMode((modes >> 2) & 3, 2, src, size, pos)) {
            return false;
        }

        ReverseBits bits;
        if (!bits.Init(src + pos, size - pos)) {
            return false;
        }
        FseState ll, of, ml;
        ll.Init(tables[0], bits);
        of.Init(tables[1], bits);
        ml.Init(tables[2], bits);
        size_t literal_pos = 0;
        for (size_t i = 0; i < count; ++i) {
            const u32 of_code = of.Symbol();
            const u32 ml_code = ml.Symbol();
            const u32 ll_code = ll.Symbol();
            if (of_code > 31) {
                return false;
            }
            const u64 offset_value = (u64(1) << of_code) + bits.Read(of_code);
            const size_t match = MatchLengthBase[ml_code] + bits.Read(MatchLengthBits[ml_code]);
            const size_t literal =
                LiteralLengthBase[ll_code] + bits.Read(LiteralLengthBits[ll_code]);

            u64 offset;
            if (offset_value > 3) {
                offset = offset_value - 3;
                repeat = {offset, repeat[0], repeat[1]};
            } else {
                const u64 index = literal == 0 ? offset_value + 1 : offset_value;
                if (index == 1) {
                    offset = repeat[0];
                } else if (index == 2) {
                    offset = repeat[1];
                    repeat = {offset, repeat[0], repeat[2]};
                } else if (index == 3) {
                    offset = repeat[2];
                    repeat = {offset, repeat[0], repeat[1]};
                } else {
                    offset = repeat[0] - 1;
                    if (offset == 0) {
                        return false;
                    }
                    repeat = {offset, repeat[0], repeat[1]};
                }
            }

            if (literal > literal_count - literal_pos || !CopyLiterals(literal_pos, literal)) {
                return false;
            }
            literal_pos += literal;
            if (offset > written - frame_start || match > capacity - written) {
                return false;
            }
            const u8* from = out + written - offset;
            u8* to = out + written;
            if (offset >= match) {
                std::memcpy(to, from, match);
            } else {
                for (size_t j = 0; j < match; ++j) {
                    to[j] = from[j];
                }
            }
            written += match;

            if (i + 1 < count) {
                ll.Update(bits);
                ml.Update(bits);
                of.Update(bits);
            }
        }
        if (!bits.Finished()) {
            return false;
        }
        return CopyLiterals(literal_pos, literal_count - literal_pos);
    }

    bool CopyLiterals(size_t from, size_t count) {
        if (count > capacity - written) {
            return false;
        }
        std::memcpy(out + written, literals.data() + from, count);
        written += count;
        return true;
    }

    Format format;
    u8* out;
    size_t capacity;
    size_t written = 0;
    size_t frame_start = 0;
    std::array<u64, 3> repeat{};
    HuffmanTable huffman;
    std::array<FseTable, 3> tables;
    std::array<u8, MaxBlockSize> literals{};
    size_t literal_count = 0;
};

std::optional<size_t> Decode(Format format, std::span<u8> dst, std::span<const u8> src) {
    auto decoder = std::make_unique<FrameDecoder>(format, dst.data(), dst.size());
    return decoder->DecodeAll(src.data(), src.size());
}

}

bool IsZBIC(std::span<const u8> src) {
    return src.size() >= sizeof(u32) && Load32(src.data()) == ZbicMagic;
}

int DecompressDataZBIC(std::span<u8> dst, std::span<const u8> src) {
    if (dst.empty() || src.empty()) {
        return -1;
    }
    const auto produced = Decode(Format::Zbic, dst, src);
    if (!produced || *produced > size_t(std::numeric_limits<int>::max())) {
        return -1;
    }
    return static_cast<int>(*produced);
}

} // namespace Common::Compression
