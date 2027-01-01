// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "vaconfig.h"
#include "Amiga.h"
#include "Codecs.h"
#include "Emulator.h"
#include "DiskMasher.h"
#include "FloppyDisk.h"
#include "Media.h"
#include "Images/ADF/ADFFile.h"
#include "Images/EADF/EADFFile.h"
#include "Images/HDF/HDFFile.h"
#include "../../common/NWComputer.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <unistd.h>
#include <vector>
#include <zlib.h>

namespace {

using namespace vamiga;
using retro::vault::ADFFile;
using retro::vault::EADFFile;
using retro::vault::FloppyDiskImage;
using retro::vault::HDFFile;
using retro::vault::ImageFormat;
namespace files = std::filesystem;
using Bytes = std::vector<uint8_t>;
using std::string;

constexpr uint32_t stateVersion = 1;
constexpr uint32_t containerVersion = 1;
constexpr size_t largestFloppyFile = 32u << 20;
constexpr size_t largestFloppyImage = 6u << 20;
constexpr uint64_t largestHardDisk = 4ull << 30;
constexpr int firstLinePAL = 28, linesPAL = 284, firstLineNTSC = 22, linesNTSC = 240;
constexpr int firstPixel = 4 * 0x24, hiresWidth = 720;

thread_local string lastErrorText;

struct Failure {
    int code;
    string text;
};

[[noreturn]] void fail(int code, string text) { throw Failure { code, std::move(text) }; }

string upper(string text) {
    for (char &c : text) c = char(std::toupper((unsigned char)c));
    return text;
}

uint32_t crcOf(const uint8_t *data, size_t size, uint32_t seed = 0) {
    uLong crc = seed;
    while (size) {
        const uInt part = uInt(std::min<size_t>(size, 1u << 30));
        crc = crc32(crc, data, part);
        data += part;
        size -= part;
    }
    return uint32_t(crc);
}

struct File {
    FILE *handle;
    File(const files::path &path, const char *mode) : handle(std::fopen(path.c_str(), mode)) {}
    ~File() { if (handle) std::fclose(handle); }
    File(const File &) = delete;
    File &operator=(const File &) = delete;
    bool close() {
        if (!handle) return false;
        bool good = !std::ferror(handle) && !std::fflush(handle) && !fsync(fileno(handle));
        good = !std::fclose(handle) && good;
        handle = nullptr;
        return good;
    }
};

Bytes readFile(const files::path &path, size_t limit) {
    std::error_code ec;
    const auto size = files::file_size(path, ec);
    if (ec || !files::is_regular_file(path, ec)) fail(NWC_MISSING, "File not found: " + path.filename().string());
    if (!size || size > limit) fail(NWC_DAMAGED, "Unexpected file size: " + path.filename().string());
    Bytes data(size);
    File file(path, "rb");
    if (!file.handle || std::fread(data.data(), 1, data.size(), file.handle) != data.size()) fail(NWC_MISSING, "File not readable: " + path.filename().string());
    return data;
}

bool replaceFile(const files::path &path, const std::vector<std::pair<const uint8_t *, size_t>> &parts) {
    auto temporary = path;
    temporary += ".new";
    std::error_code ec;
    {
        File file(temporary, "wb");
        if (!file.handle) return false;
        for (auto &part : parts) if (part.second) std::fwrite(part.first, 1, part.second, file.handle);
        if (!file.close()) { files::remove(temporary, ec); return false; }
    }
    files::rename(temporary, path, ec);
    if (ec) { files::remove(temporary, ec); return false; }
    return true;
}

bool startsWith(const uint8_t *data, size_t size, const char *text) {
    const size_t length = std::strlen(text);
    return size >= length && !std::memcmp(data, text, length);
}

bool isGzip(const uint8_t *data, size_t size) { return size > 18 && data[0] == 0x1f && data[1] == 0x8b && data[2] == 8; }

template <class Sink> void inflateGzip(const uint8_t *data, size_t size, uint64_t limit, Sink sink) {
    z_stream stream { };
    if (inflateInit2(&stream, 15 + 16) != Z_OK) fail(NWC_UNSUPPORTED, "Out of memory");
    std::unique_ptr<z_stream, void (*)(z_stream *)> guard(&stream, [](z_stream *s) { inflateEnd(s); });
    Bytes block(1u << 16);
    uint64_t total = 0;
    int result = Z_OK;
    while (result != Z_STREAM_END) {
        if (!stream.avail_in) {
            if (!size) fail(NWC_DAMAGED, "Truncated compressed file");
            stream.next_in = const_cast<Bytef *>(data);
            stream.avail_in = uInt(std::min<size_t>(size, 1u << 30));
            data += stream.avail_in;
            size -= stream.avail_in;
        }
        stream.next_out = block.data();
        stream.avail_out = uInt(block.size());
        result = inflate(&stream, Z_NO_FLUSH);
        if (result != Z_OK && result != Z_STREAM_END) fail(NWC_DAMAGED, "Damaged compressed file");
        const size_t count = block.size() - stream.avail_out;
        total += count;
        if (total > limit) fail(NWC_DAMAGED, "The compressed file is too large");
        sink(block.data(), count);
    }
}

struct Writer {
    Bytes bytes;
    void u8(uint8_t v) { bytes.push_back(v); }
    void u16(uint16_t v) { for (int i = 0; i < 2; i++) u8(uint8_t(v >> (8 * i))); }
    void u32(uint32_t v) { for (int i = 0; i < 4; i++) u8(uint8_t(v >> (8 * i))); }
    void u64(uint64_t v) { for (int i = 0; i < 8; i++) u8(uint8_t(v >> (8 * i))); }
    void text(const string &v) { u16(uint16_t(std::min<size_t>(v.size(), 0xffff))); bytes.insert(bytes.end(), v.begin(), v.begin() + std::min<size_t>(v.size(), 0xffff)); }
};

struct Reader {
    const uint8_t *at, *end;
    uint64_t number(int width) {
        if (end - at < width) fail(NWC_DAMAGED, "Truncated state");
        uint64_t v = 0;
        for (int i = 0; i < width; i++) v |= uint64_t(*at++) << (8 * i);
        return v;
    }
    uint32_t u32() { return uint32_t(number(4)); }
    string text() {
        const auto size = size_t(number(2));
        if (size_t(end - at) < size) fail(NWC_DAMAGED, "Truncated state");
        string v(reinterpret_cast<const char *>(at), size);
        at += size;
        return v;
    }
};

struct Floppy {
    std::unique_ptr<FloppyDiskImage> image;
    string stem;
    uint32_t identity = 0;
};

std::unique_ptr<FloppyDiskImage> parseFloppy(const Bytes &data, int depth = 0) {
    const auto *p = data.data();
    const auto n = data.size();
    try {
        if (isGzip(p, n)) {
            if (depth) fail(NWC_DAMAGED, "Nested compression");
            Bytes plain;
            inflateGzip(p, n, largestFloppyImage, [&](const uint8_t *d, size_t c) { plain.insert(plain.end(), d, d + c); });
            return parseFloppy(plain, 1);
        }
        if (startsWith(p, n, "DMS!")) {
            Bytes disk;
            switch (unpackDiskMasher(p, n, disk)) {
                case DiskMasherResult::Good: return std::make_unique<ADFFile>(disk.data(), isize(disk.size()));
                case DiskMasherResult::Protected: fail(NWC_UNSUPPORTED, "Password protected disk archives are not supported");
                case DiskMasherResult::NotADisk: fail(NWC_UNSUPPORTED, "The archive does not contain a disk");
                default: fail(NWC_DAMAGED, "The disk archive is damaged");
            }
        }
        if (startsWith(p, n, "CAPS")) fail(NWC_UNSUPPORTED, "IPF images are not supported");
        if (startsWith(p, n, "SCP")) fail(NWC_UNSUPPORTED, "SCP images are not supported");
        if (n > 7 && p[2] == '-' && p[3] == 'l' && p[4] == 'h' && p[6] == '-') fail(NWC_UNSUPPORTED, "LHA archives are not supported");
        if (n < 12) fail(NWC_DAMAGED, "The disk image is damaged");
        if (startsWith(p, n, "UAE-1ADF")) return std::make_unique<EADFFile>(p, isize(n));
        return std::make_unique<ADFFile>(p, isize(n));
    } catch (Failure &) {
        throw;
    } catch (std::exception &) {
        fail(NWC_DAMAGED, "The disk image is damaged or not supported");
    }
}

string cleanStem(const files::path &path) {
    string stem = path.stem().string();
    for (char &c : stem) if (c == '/' || c == ':' || (unsigned char)c < 32) c = '_';
    if (stem.size() > 120) {
        size_t cut = 120;
        while (cut && ((unsigned char)stem[cut] & 0xc0) == 0x80) cut--;
        stem.resize(cut);
    }
    return stem.empty() ? "disk" : stem;
}

files::path changedPath(const files::path &folder, const string &stem, uint32_t identity, const char *extension) {
    char suffix[24];
    std::snprintf(suffix, sizeof suffix, "-%08x.%s", identity, extension);
    return folder / (stem + suffix);
}

Floppy openFloppy(const files::path &path, const files::path &writable) {
    Floppy floppy;
    const Bytes data = readFile(path, largestFloppyFile);
    floppy.image = parseFloppy(data);
    floppy.stem = cleanStem(path);
    floppy.identity = crcOf(data.data(), data.size());
    if (writable.empty()) return floppy;
    const auto changed = changedPath(writable, floppy.stem, floppy.identity, "adf");
    std::error_code ec;
    if (files::exists(changed, ec)) {
        try { floppy.image = parseFloppy(readFile(changed, largestFloppyFile)); } catch (Failure &) {}
    }
    return floppy;
}

std::vector<files::path> readPlaylist(const files::path &path) {
    const Bytes data = readFile(path, 1u << 20);
    std::vector<files::path> entries;
    string text(data.begin(), data.end());
    if (text.starts_with("\xef\xbb\xbf")) text.erase(0, 3);
    size_t at = 0;
    while (at < text.size()) {
        size_t stop = text.find_first_of("\r\n", at);
        if (stop == string::npos) stop = text.size();
        string line = text.substr(at, stop - at);
        at = stop + 1;
        while (!line.empty() && std::isspace((unsigned char)line.back())) line.pop_back();
        while (!line.empty() && std::isspace((unsigned char)line.front())) line.erase(0, 1);
        if (line.empty() || line[0] == '#' || line.find('\0') != string::npos) continue;
        files::path entry(line);
        entries.push_back(entry.is_absolute() ? entry : path.parent_path() / entry);
        if (entries.size() > 64) fail(NWC_DAMAGED, "Too many entries in the list");
    }
    if (entries.empty()) fail(NWC_DAMAGED, "The list is empty");
    return entries;
}

bool hasExtension(const files::path &path, std::initializer_list<const char *> list) {
    const auto extension = upper(path.extension().string());
    for (auto item : list) if (extension == item) return true;
    return false;
}

enum Need : uint8_t { Any, Needs020 };

struct KnownRom {
    uint32_t crc;
    uint8_t rank[4];
    Need need;
};

constexpr KnownRom knownRoms[] = {
    { 0xC4F0F55F, { 9, 6, 5, 2 }, Any }, { 0xE0F37258, { 8, 5, 4, 1 }, Any },
    { 0xA6CE1636, { 7, 4, 3, 0 }, Any }, { 0x9ED783D0, { 6, 4, 3, 0 }, Any }, { 0xDB4C8033, { 5, 3, 2, 0 }, Any },
    { 0xC3BDB240, { 5, 9, 7, 3 }, Any }, { 0x4C0C1603, { 3, 7, 7, 3 }, Any }, { 0x83028FB5, { 3, 7, 8, 3 }, Any },
    { 0x64466C2A, { 3, 7, 8, 3 }, Any }, { 0x43B0DF7B, { 3, 7, 9, 3 }, Any }, { 0xFC24AE0D, { 4, 8, 8, 5 }, Any },
    { 0x1483A091, { 0, 0, 0, 9 }, Needs020 }, { 0x1D9AA278, { 0, 0, 0, 8 }, Needs020 }, { 0x6C9B07D2, { 0, 0, 0, 8 }, Needs020 },
    { 0x9E6AC152, { 0, 0, 0, 0 }, Needs020 }, { 0xD6BAE334, { 0, 0, 0, 0 }, Needs020 }, { 0x3ADDF0D6, { 0, 0, 0, 0 }, Needs020 },
    { 0xEFB239CC, { 0, 0, 0, 0 }, Needs020 }, { 0x917100A0, { 0, 0, 0, 0 }, Needs020 }, { 0x1E62D4A5, { 0, 0, 0, 4 }, Needs020 },
};

struct RomSet {
    Bytes rom, ext;
    uint32_t crc = 0;
    bool replacement = false;
};

RomSet findRoms(const files::path &folder, int model) {
    RomSet best;
    int bestRank = -1;
    Bytes arosRom, arosExt;
    bool encrypted = false;
    std::error_code ec;
    std::vector<files::path> candidates;
    if (!folder.empty())
        for (files::directory_iterator it(folder, files::directory_options::skip_permission_denied, ec), last; !ec && it != last && candidates.size() < 512; it.increment(ec)) candidates.push_back(it->path());
    std::sort(candidates.begin(), candidates.end());
    for (auto &path : candidates) {
        std::error_code ignored;
        if (!files::is_regular_file(path, ignored)) continue;
        const auto size = files::file_size(path, ignored);
        if (size == 262144 + 11 || size == 524288 + 11) { encrypted = true; continue; }
        if (ignored || (size != 262144 && size != 524288 && size != 1048576)) continue;
        Bytes data;
        try { data = readFile(path, 1u << 20); } catch (Failure &) { continue; }
        for (size_t at = 0; at + 524288 <= data.size(); at += 524288) {
            if (!std::memcmp(&data[at + 0x18], "AROS ROM", 8)) arosRom.assign(data.begin() + at, data.begin() + at + 524288);
            if (!std::memcmp(&data[at + 0x18], "AROS EXT", 8)) arosExt.assign(data.begin() + at, data.begin() + at + 524288);
        }
        if (data.size() == 1048576 || !std::memcmp(&data[0x18], "AROS", 4)) continue;
        if (data.size() == 524288 && !std::memcmp(&data[0], &data[262144], 262144)) data.resize(262144);
        if (data[0] != 0x11 || (data[1] != 0x11 && data[1] != 0x14) || data[2] != 0x4e || data[3] != 0xf9) continue;
        const uint32_t crc = crcOf(data.data(), data.size());
        int rank = data.size() == 262144 || model < 3 ? 1 : 2;
        bool usable = true;
        for (auto &known : knownRoms) {
            if (known.crc != crc) continue;
            rank = 10 * known.rank[model] + 3;
            usable = known.need == Any || model == 3;
        }
        if (!usable || rank <= bestRank) continue;
        bestRank = rank;
        best = RomSet { std::move(data), { }, crc, false };
    }
    if (bestRank >= 0) return best;
    if (!arosRom.empty() && !arosExt.empty()) {
        const uint32_t crc = crcOf(arosExt.data(), arosExt.size(), crcOf(arosRom.data(), arosRom.size()));
        return RomSet { std::move(arosRom), std::move(arosExt), crc, true };
    }
    fail(NWC_NEEDS_ROM, encrypted ? "kick.rom (the file found is encrypted)" : "kick.rom");
}

struct Key {
    NWComputerKey key;
    uint8_t code;
};

#define K(id, label, shifted, row, width, sticky, code) { { id, label, shifted, row, width, sticky }, code }
constexpr Key keyTable[] = {
    K("esc", "Esc", nullptr, 0, 4, false, 0x45), K("f1", "F1", nullptr, 0, 4, false, 0x50), K("f2", "F2", nullptr, 0, 4, false, 0x51), K("f3", "F3", nullptr, 0, 4, false, 0x52),
    K("f4", "F4", nullptr, 0, 4, false, 0x53), K("f5", "F5", nullptr, 0, 4, false, 0x54), K("f6", "F6", nullptr, 0, 4, false, 0x55), K("f7", "F7", nullptr, 0, 4, false, 0x56),
    K("f8", "F8", nullptr, 0, 4, false, 0x57), K("f9", "F9", nullptr, 0, 4, false, 0x58), K("f10", "F10", nullptr, 0, 4, false, 0x59), K("fwddel", "\u2326", nullptr, 0, 4, false, 0x46),
    K("help", "Help", nullptr, 0, 5, false, 0x5f),
    K("backquote", "`", "~", 1, 4, false, 0x00), K("1", "1", "!", 1, 4, false, 0x01), K("2", "2", "@", 1, 4, false, 0x02), K("3", "3", "#", 1, 4, false, 0x03),
    K("4", "4", "$", 1, 4, false, 0x04), K("5", "5", "%", 1, 4, false, 0x05), K("6", "6", "^", 1, 4, false, 0x06), K("7", "7", "&", 1, 4, false, 0x07),
    K("8", "8", "*", 1, 4, false, 0x08), K("9", "9", "(", 1, 4, false, 0x09), K("0", "0", ")", 1, 4, false, 0x0a), K("minus", "-", "_", 1, 4, false, 0x0b),
    K("equal", "=", "+", 1, 4, false, 0x0c), K("backslash", "\\", "|", 1, 4, false, 0x0d), K("backspace", "\u232b", nullptr, 1, 5, false, 0x41),
    K("tab", "Tab", nullptr, 2, 6, false, 0x42), K("q", "Q", nullptr, 2, 4, false, 0x10), K("w", "W", nullptr, 2, 4, false, 0x11), K("e", "E", nullptr, 2, 4, false, 0x12),
    K("r", "R", nullptr, 2, 4, false, 0x13), K("t", "T", nullptr, 2, 4, false, 0x14), K("y", "Y", nullptr, 2, 4, false, 0x15), K("u", "U", nullptr, 2, 4, false, 0x16),
    K("i", "I", nullptr, 2, 4, false, 0x17), K("o", "O", nullptr, 2, 4, false, 0x18), K("p", "P", nullptr, 2, 4, false, 0x19), K("lbracket", "[", "{", 2, 4, false, 0x1a),
    K("rbracket", "]", "}", 2, 4, false, 0x1b), K("return", "Return", nullptr, 2, 7, false, 0x44),
    K("ctrl", "Ctrl", nullptr, 3, 4, true, 0x63), K("capslock", "Caps", nullptr, 3, 4, true, 0x62), K("a", "A", nullptr, 3, 4, false, 0x20), K("s", "S", nullptr, 3, 4, false, 0x21),
    K("d", "D", nullptr, 3, 4, false, 0x22), K("f", "F", nullptr, 3, 4, false, 0x23), K("g", "G", nullptr, 3, 4, false, 0x24), K("h", "H", nullptr, 3, 4, false, 0x25),
    K("j", "J", nullptr, 3, 4, false, 0x26), K("k", "K", nullptr, 3, 4, false, 0x27), K("l", "L", nullptr, 3, 4, false, 0x28), K("semicolon", ";", ":", 3, 4, false, 0x29),
    K("quote", "'", "\"", 3, 4, false, 0x2a), K("isohash", "\u00a3", nullptr, 3, 4, false, 0x2b),
    K("lshift", "Shift", nullptr, 4, 6, true, 0x60), K("isoless", "<", ">", 4, 4, false, 0x30), K("z", "Z", nullptr, 4, 4, false, 0x31), K("x", "X", nullptr, 4, 4, false, 0x32),
    K("c", "C", nullptr, 4, 4, false, 0x33), K("v", "V", nullptr, 4, 4, false, 0x34), K("b", "B", nullptr, 4, 4, false, 0x35), K("n", "N", nullptr, 4, 4, false, 0x36),
    K("m", "M", nullptr, 4, 4, false, 0x37), K("comma", ",", "<", 4, 4, false, 0x38), K("period", ".", ">", 4, 4, false, 0x39), K("slash", "/", "?", 4, 4, false, 0x3a),
    K("rshift", "Shift", nullptr, 4, 6, true, 0x61), K("up", "\u2191", nullptr, 4, 4, false, 0x4c),
    K("lalt", "Alt", nullptr, 5, 5, true, 0x64), K("lamiga", "A", nullptr, 5, 5, true, 0x66), K("space", "", nullptr, 5, 24, false, 0x40), K("ramiga", "A", nullptr, 5, 5, true, 0x67),
    K("ralt", "Alt", nullptr, 5, 5, true, 0x65), K("left", "\u2190", nullptr, 5, 4, false, 0x4f), K("down", "\u2193", nullptr, 5, 4, false, 0x4d), K("right", "\u2192", nullptr, 5, 4, false, 0x4e),
    K("kp7", "7", nullptr, 6, 4, false, 0x3d), K("kp8", "8", nullptr, 6, 4, false, 0x3e), K("kp9", "9", nullptr, 6, 4, false, 0x3f), K("kp4", "4", nullptr, 6, 4, false, 0x2d),
    K("kp5", "5", nullptr, 6, 4, false, 0x2e), K("kp6", "6", nullptr, 6, 4, false, 0x2f), K("kp1", "1", nullptr, 6, 4, false, 0x1d), K("kp2", "2", nullptr, 6, 4, false, 0x1e),
    K("kp3", "3", nullptr, 6, 4, false, 0x1f), K("kp0", "0", nullptr, 6, 4, false, 0x0f),
    K("kplparen", "(", nullptr, 7, 4, false, 0x5a), K("kprparen", ")", nullptr, 7, 4, false, 0x5b), K("kpslash", "/", nullptr, 7, 4, false, 0x5c), K("kpasterisk", "*", nullptr, 7, 4, false, 0x5d),
    K("kpminus", "-", nullptr, 7, 4, false, 0x4a), K("kpplus", "+", nullptr, 7, 4, false, 0x5e), K("kpperiod", ".", nullptr, 7, 4, false, 0x3c), K("kpenter", "Enter", nullptr, 7, 6, false, 0x43),
};
#undef K
constexpr size_t keyTotal = sizeof keyTable / sizeof *keyTable;
constexpr auto keyList = [] {
    std::array<NWComputerKey, keyTotal> list { };
    for (size_t i = 0; i < keyTotal; i++) list[i] = keyTable[i].key;
    return list;
}();

struct Model {
    NWComputerModel model;
    ModelPreset preset;
    FilterType filter;
};
constexpr Model modelTable[] = {
    { { "a500", "Amiga 500" }, ModelPreset::A500, FilterType::A500 },
    { { "a500plus", "Amiga 500 Plus" }, ModelPreset::A500P, FilterType::A500 },
    { { "a600", "Amiga 600" }, ModelPreset::A600, FilterType::A500 },
    { { "a1200", "Amiga 1200" }, ModelPreset::A1200, FilterType::A1200 },
};
constexpr NWComputerModel modelList[] = { modelTable[0].model, modelTable[1].model, modelTable[2].model, modelTable[3].model };
constexpr const char *extensionList[] = { "adf", "adz", "dms", "hdf", "hdz", nullptr };

struct Slot {
    string stem;
    uint32_t identity = 0;
    int age = 0;
};

class Machine {
public:
    Machine(const NWComputerConfig &config);
    ~Machine();

    void frame(bool draw);
    const uint32_t *pixels(unsigned *w, unsigned *h, unsigned *stride) const { *w = unsigned(width); *h = unsigned(height); *stride = unsigned(width); return screen.data(); }
    double aspect() const { return ntsc ? 1.289 : 1.320; }
    double rate() const { return ntsc ? 60000.0 / 1001 : 50.0; }
    size_t audio(int16_t *out, size_t max);
    void joystick(unsigned port, uint32_t mask);
    void key(const char *id, bool down);
    void mouse(int dx, int dy, uint32_t buttons);
    void reset(bool cold);
    unsigned mediaCount() const { return unsigned(playlist.size()); }
    void insert(unsigned drive, const char *path);
    bool busy() const { return activity > 0; }
    size_t stateSize();
    size_t stateSave(uint8_t *data, size_t capacity);
    void stateLoad(const uint8_t *data, size_t size);

private:
    std::unique_ptr<Emulator> emulator = std::make_unique<Emulator>();
    Amiga &amiga = emulator->machine();
    files::path writable;
    std::vector<files::path> playlist;
    int model = 0;
    bool ntsc = false, fast = false, broken = false, hardDisk = false, resync = false;
    uint32_t romCrc = 0, gameIdentity = 0;
    Slot slots[2], hard;
    uint64_t savedWrites = 0;
    int activity = 0;

    Bytes held = Bytes(128, 0);
    uint32_t sticks[2] = { }, clicks = 0;

    std::vector<uint32_t> screen;
    int width = hiresWidth, height = linesPAL;
    int field = -1;
    std::deque<int16_t> sound;

    void setup(const files::path &support);
    void applySpeed();
    void openHardDisk(const files::path &path);
    void loadHardChanges();
    void saveHardChanges();
    void saveFloppy(int drive);
    void afterFrame();
    void compose();
    void collectSound();
    void applyStick(int port, uint32_t mask);
    void applyClicks(uint32_t buttons);
    void synchronize();
    Bytes describe();
    void loadSections(const uint8_t *data, size_t size, bool check);
    HDFFile *hardImage() const { return amiga.hd0.getImage(); }
    int lines() const { return ntsc ? linesNTSC : linesPAL; }
    int firstLine() const { return ntsc ? firstLineNTSC : firstLinePAL; }
};

Machine::Machine(const NWComputerConfig &config) {
    const files::path media = config.media ? config.media : "";
    if (config.writable && *config.writable) {
        writable = config.writable;
        std::error_code ec;
        files::create_directories(writable, ec);
    }
    ntsc = config.ntsc;
    fast = config.fastLoad;

    if (!media.empty()) {
        if (hasExtension(media, { ".M3U", ".M3U8" })) playlist = readPlaylist(media);
        else playlist = { media };
        hardDisk = hasExtension(playlist[0], { ".HDF", ".HDZ" });
        if (!hardDisk && !hasExtension(playlist[0], { ".ADF", ".ADZ", ".DMS" })) {
            uint8_t head[4] = { };
            File file(playlist[0], "rb");
            if (file.handle && std::fread(head, 1, 4, file.handle) == 4 && !std::memcmp(head, "RDSK", 4)) hardDisk = true;
        }
    }

    const string wanted = config.model ? config.model : "";
    model = hardDisk ? 3 : 0;
    if (!wanted.empty()) {
        model = -1;
        for (int i = 0; i < 4; i++) if (wanted == modelTable[i].model.id) model = i;
        if (model < 0) fail(NWC_UNSUPPORTED, "Unknown model: " + wanted);
    }

    Floppy disks[2];
    if (!hardDisk) for (size_t i = 0; i < 2 && i < playlist.size(); i++) disks[i] = openFloppy(playlist[i], writable);

    setup(config.support ? config.support : "");

    if (hardDisk) openHardDisk(playlist[0]);
    for (int i = 0; i < 2; i++) {
        if (!disks[i].image) continue;
        try { amiga.df[i]->insertImage(*disks[i].image, false); } catch (std::exception &) { fail(NWC_DAMAGED, "The disk image is damaged or not supported"); }
        slots[i] = Slot { disks[i].stem, disks[i].identity, 0 };
    }
    gameIdentity = hardDisk ? hard.identity : slots[0].identity;

    emulator->powerOn();
    emulator->run();
    screen.assign(size_t(width) * size_t(height = lines()), 0xff000000u);
}

void Machine::setup(const files::path &support) {
    RomSet roms = findRoms(support, model);
    romCrc = roms.crc;

    emulator->initialize();
    for (auto &[option, value, id] : Amiga::presetOptions(modelTable[model].preset)) {
        if (id >= 0) emulator->set(option, value, { id }); else emulator->set(option, value);
    }
    emulator->set(Opt::HOST_TEX_FORMAT, i64(TexFormat::ABGR));
    emulator->set(Opt::HOST_SAMPLE_RATE, 48000);
    emulator->set(Opt::MON_PALETTE, i64(Palette::RGB));
    emulator->set(Opt::MEM_SAVE_ROMS, 0);
    emulator->set(Opt::AMIGA_VIDEO_FORMAT, i64(ntsc ? TV::NTSC : TV::PAL));
    emulator->set(Opt::AMIGA_WARP_MODE, i64(Warp::NEVER));
    emulator->set(Opt::AUD_ASR, 0);
    emulator->set(Opt::AUD_FILTER_TYPE, i64(modelTable[model].filter));
    emulator->set(Opt::MOUSE_SHAKE_DETECTION, 0);
    emulator->set(Opt::DENISE_CLX_SPR_SPR, 1);
    emulator->set(Opt::DENISE_CLX_SPR_PLF, 1);
    emulator->set(Opt::DENISE_CLX_PLF_PLF, 1);
    emulator->set(Opt::JOY_TYPE, i64(model == 3 ? JoystickType::CD32_PAD : JoystickType::STANDARD), { 1 });
    for (isize i = 0; i < 4; i++) {
        emulator->set(Opt::DRIVE_CONNECT, i == 0 || (i == 1 && !hardDisk && playlist.size() > 1), { i });
        emulator->set(Opt::HDC_CONNECT, i == 0 && hardDisk, { i });
    }
    #ifdef NW_AMIGA_TUNING
    if (const char *list = std::getenv("NW_AMIGA_OPTIONS")) {
        for (string rest = list; !rest.empty();) {
            const auto comma = rest.find(',');
            const auto item = rest.substr(0, comma);
            rest = comma == string::npos ? "" : rest.substr(comma + 1);
            const auto equal = item.find('=');
            amiga.set(Opt(utl::parseEnum<OptEnum>(item.substr(0, equal))), std::atoll(item.c_str() + equal + 1));
        }
    }
#endif
    amiga.audioPort.setSampleRate(48000);
    amiga.denise.pixelEngine.setVisible(2 * firstPixel, 2 * (firstPixel + hiresWidth));

    try {
        amiga.mem.loadRom(roms.rom.data(), isize(roms.rom.size()));
        if (!roms.ext.empty()) amiga.mem.loadExt(roms.ext.data(), isize(roms.ext.size()));
    } catch (std::exception &) {
        fail(NWC_NEEDS_ROM, "kick.rom");
    }
    applySpeed();
    emulator->hardReset();
}

void Machine::applySpeed() {
    const i64 speed = fast ? 8 : 1;
    if (emulator->get(Opt::DC_SPEED) != speed) emulator->set(Opt::DC_SPEED, speed);
}

Machine::~Machine() {
    try {
        for (int i = 0; i < 2; i++) saveFloppy(i);
        saveHardChanges();
    } catch (...) {}
}

void Machine::openHardDisk(const files::path &path) {
    auto source = path;
    std::error_code ec;
    if (!files::is_regular_file(path, ec)) fail(NWC_MISSING, "File not found: " + path.filename().string());
    hard.stem = cleanStem(path);
    Bytes head(1u << 16);
    uint64_t bytes = files::file_size(path, ec);
    {
        File file(path, "rb");
        if (!file.handle) fail(NWC_MISSING, "File not readable: " + path.filename().string());
        head.resize(std::fread(head.data(), 1, head.size(), file.handle));
    }
    if (isGzip(head.data(), head.size())) {
        if (writable.empty()) fail(NWC_UNSUPPORTED, "A compressed hard disk needs a writable folder");
        const Bytes packed = readFile(path, 1u << 30);
        hard.identity = crcOf(packed.data(), packed.size());
        source = changedPath(writable, hard.stem, hard.identity, "base.hdf");
        if (!files::exists(source, ec)) {
            auto temporary = source;
            temporary += ".new";
            try {
                File file(temporary, "wb");
                if (!file.handle) fail(NWC_UNSUPPORTED, "The writable folder cannot be used");
                inflateGzip(packed.data(), packed.size(), largestHardDisk, [&](const uint8_t *d, size_t c) {
                    if (std::fwrite(d, 1, c, file.handle) != c) fail(NWC_UNSUPPORTED, "Not enough space");
                });
                if (!file.close()) fail(NWC_UNSUPPORTED, "Not enough space");
            } catch (Failure &) {
                files::remove(temporary, ec);
                throw;
            }
            files::rename(temporary, source, ec);
            if (ec) fail(NWC_UNSUPPORTED, "The writable folder cannot be used");
        }
        bytes = files::file_size(source, ec);
    } else {
        uint32_t crc = crcOf(head.data(), head.size());
        File file(path, "rb");
        Bytes sample(4096);
        for (int i = 1; file.handle && i < 256; i++) {
            if (fseeko(file.handle, off_t(bytes / 256 * uint64_t(i)), SEEK_SET)) break;
            const auto count = std::fread(sample.data(), 1, sample.size(), file.handle);
            crc = crcOf(sample.data(), count, crc);
        }
        hard.identity = crc ^ uint32_t(bytes) ^ uint32_t(bytes >> 32);
    }
    if (bytes < 32768 || bytes > largestHardDisk) fail(NWC_DAMAGED, "Unexpected hard disk size");
    try {
        auto image = std::make_unique<HDFFile>();
        image->sizeLimit = isize(std::min<uint64_t>(largestHardDisk, bytes + (64u << 20)));
        image->init(source);
        amiga.hd0.init(std::move(image));
    } catch (std::exception &) {
        fail(NWC_DAMAGED, "The hard disk image is damaged or not supported");
    }
    loadHardChanges();
}

constexpr char hardMagic[8] = { 'N', 'W', 'A', 'H', 'D', 'C', 'H', '1' };

void Machine::loadHardChanges() {
    savedWrites = hardImage()->writeCount();
    if (writable.empty()) return;
    const auto path = changedPath(writable, hard.stem, hard.identity, "changes");
    std::error_code ec;
    if (!files::exists(path, ec)) return;
    try {
        const Bytes data = readFile(path, size_t(largestHardDisk));
        if (data.size() < 28 || std::memcmp(data.data(), hardMagic, 8)) return;
        Reader reader { data.data() + 8, data.data() + 28 };
        const auto size = reader.number(8);
        const auto crc = reader.u32();
        const auto count = (data.size() - 28) / size_t(HDFFile::changeSize);
        if (size != uint64_t(hardImage()->getSize()) || count * size_t(HDFFile::changeSize) != data.size() - 28 || reader.at != data.data() + 20 || crc != crcOf(data.data() + 28, data.size() - 28)) return;
        hardImage()->importChanges(data.data() + 28, isize(count));
        savedWrites = hardImage()->writeCount();
    } catch (...) {}
}

void Machine::saveHardChanges() {
    if (!hardDisk || writable.empty() || !hardImage() || hardImage()->writeCount() == savedWrites) return;
    Bytes changes(size_t(hardImage()->changeCount() * HDFFile::changeSize));
    hardImage()->exportChanges(changes.data());
    Writer head;
    head.bytes.assign(hardMagic, hardMagic + 8);
    head.u64(uint64_t(hardImage()->getSize()));
    head.u32(crcOf(changes.data(), changes.size()));
    head.u64(0);
    if (replaceFile(changedPath(writable, hard.stem, hard.identity, "changes"), { { head.bytes.data(), head.bytes.size() }, { changes.data(), changes.size() } })) savedWrites = hardImage()->writeCount();
}

void Machine::saveFloppy(int drive) {
    auto &df = *amiga.df[drive];
    slots[drive].age = 0;
    if (!df.hasDisk() || !df.hasModifiedDisk()) return;
    if (!writable.empty() && slots[drive].identity) {
        std::unique_ptr<FloppyDiskImage> image;
        try { image = Codec::makeADF(df); } catch (std::exception &) {
            try { image = Codec::makeEADF(df); } catch (std::exception &) {}
        }
        if (image) {
            auto bytes = image->byteView(0, image->getSize());
            replaceFile(changedPath(writable, slots[drive].stem, slots[drive].identity, "adf"), { { bytes.data(), size_t(bytes.size()) } });
        }
    }
    df.setModificationFlag(false);
}

void Machine::insert(unsigned drive, const char *text) {
    if (drive > 1 || hardDisk || !amiga.df[drive]->isConnected()) fail(NWC_UNSUPPORTED, "This drive is not available");
    auto &df = *amiga.df[drive];
    if (!text || !*text) {
        saveFloppy(int(drive));
        df.ejectDisk();
        slots[drive] = Slot { };
        return;
    }
    Floppy floppy = openFloppy(text, writable);
    const unsigned other = 1 - drive;
    if (slots[other].identity == floppy.identity && amiga.df[other]->hasDisk()) {
        saveFloppy(int(other));
        floppy = openFloppy(text, writable);
        amiga.df[other]->ejectDisk();
        slots[other] = Slot { };
    }
    saveFloppy(int(drive));
    if (slots[drive].identity == floppy.identity) floppy = openFloppy(text, writable);
    try { df.insertImage(*floppy.image, false); } catch (std::exception &) { fail(NWC_UNSUPPORTED, "This disk does not fit into the drive"); }
    slots[drive] = Slot { floppy.stem, floppy.identity, 0 };
}

void Machine::afterFrame() {
    if (amiga.paula.diskController.getState() != DriveDmaState::OFF) activity = 12;
    else if (hardDisk && amiga.hd0.isBusy()) activity = 12;
    else if (activity) activity--;

    for (int i = 0; i < 2; i++) {
        if (!amiga.df[i]->hasModifiedDisk() || amiga.df[i]->isWriting()) { slots[i].age = 0; continue; }
        if (++slots[i].age >= 100) saveFloppy(i);
    }
    if (hardDisk) {
        if (hardImage()->writeCount() == savedWrites || activity) hard.age = 0;
        else if (++hard.age >= 150) { saveHardChanges(); hard.age = 0; }
    }
}

void Machine::applyStick(int port, uint32_t mask) {
    auto &stick = port ? amiga.controlPort2.joystick : amiga.controlPort1.joystick;
    stick.trigger(mask & NWC_UP ? GamePadAction::PULL_UP : mask & NWC_DOWN ? GamePadAction::PULL_DOWN : GamePadAction::RELEASE_Y);
    stick.trigger(mask & NWC_LEFT ? GamePadAction::PULL_LEFT : mask & NWC_RIGHT ? GamePadAction::PULL_RIGHT : GamePadAction::RELEASE_X);
    stick.trigger(mask & NWC_FIRE1 ? GamePadAction::PRESS_FIRE : GamePadAction::RELEASE_FIRE);
    stick.trigger(mask & NWC_FIRE2 ? GamePadAction::PRESS_FIRE2 : GamePadAction::RELEASE_FIRE2);
    if (stick.isCD32Pad()) {
        stick.trigger(mask & NWC_FIRE3 ? GamePadAction::PRESS_GREEN : GamePadAction::RELEASE_GREEN);
        stick.trigger(mask & NWC_FIRE4 ? GamePadAction::PRESS_YELLOW : GamePadAction::RELEASE_YELLOW);
    } else {
        stick.trigger(mask & NWC_FIRE3 ? GamePadAction::PRESS_FIRE3 : GamePadAction::RELEASE_FIRE3);
    }
}

void Machine::joystick(unsigned port, uint32_t mask) {
    if (port > 1 || sticks[port] == mask) return;
    sticks[port] = mask;
    if (!resync) applyStick(int(port), mask);
}

void Machine::applyClicks(uint32_t buttons) {
    auto &device = amiga.controlPort1.mouse;
    if (device.leftDown() != bool(buttons & 1)) device.setLeftButton(buttons & 1);
    if (device.rightDown() != bool(buttons & 2)) device.setRightButton(buttons & 2);
    if (device.middleDown() != bool(buttons & 4)) device.setMiddleButton(buttons & 4);
}

void Machine::mouse(int dx, int dy, uint32_t buttons) {
    auto &device = amiga.controlPort1.mouse;
    if (dx || dy) device.setDxDy(std::clamp(dx, -120, 120), std::clamp(dy, -120, 120));
    clicks = buttons;
    if (!resync) applyClicks(buttons);
}

void Machine::key(const char *id, bool down) {
    if (!id) return;
    for (auto &item : keyTable) {
        if (std::strcmp(item.key.id, id)) continue;
        held[item.code] = down;
        if (!resync) down ? amiga.keyboard.press(item.code) : amiga.keyboard.release(item.code);
        if (down && held[0x63] && held[0x66] && held[0x67]) emulator->softReset();
        return;
    }
}

void Machine::synchronize() {
    if (!resync) return;
    resync = false;
    for (uint8_t code = 0; code < 128; code++) {
        if (amiga.keyboard.isPressed(code) == bool(held[code])) continue;
        held[code] ? amiga.keyboard.press(code) : amiga.keyboard.release(code);
    }
    for (int port = 0; port < 2; port++) if ((port ? amiga.controlPort2 : amiga.controlPort1).hasJoystick() || sticks[port]) applyStick(port, sticks[port]);
    applyClicks(clicks);
}

void Machine::reset(bool cold) {
    for (int i = 0; i < 2; i++) saveFloppy(i);
    cold ? emulator->hardReset() : emulator->softReset();
    broken = false;
    resync = true;
}

void Machine::compose() {
    auto &engine = amiga.denise.pixelEngine;
    const Texture &texture = engine.getStableBuffer();
    const bool full = engine.usedFullWidth(), woven = texture.lof != texture.prevlof;
    const int newWidth = full ? 2 * hiresWidth : hiresWidth, rows = lines(), newHeight = woven ? 2 * rows : rows;
    const bool fresh = newWidth != width || newHeight != height || (woven && field < 0);
    if (fresh) {
        width = newWidth;
        height = newHeight;
        screen.assign(size_t(width) * size_t(height), 0xff000000u);
    }
    const int parity = texture.lof ? 0 : 1;
    const auto *base = reinterpret_cast<const uint32_t *>(texture.pixels.ptr) + size_t(firstLine()) * 2 * HPIXELS;
    for (int y = 0; y < rows; y++, base += 2 * HPIXELS) {
        uint32_t *line = &screen[size_t(woven ? 2 * y + parity : y) * size_t(width)];
        const bool packed = texture.packed[size_t(firstLine() + y)];
        if (packed && !full) std::memcpy(line, base + firstPixel, size_t(width) * 4);
        else if (full && !packed) std::memcpy(line, base + 2 * firstPixel, size_t(width) * 4);
        else for (int x = 0; x < hiresWidth; x++) {
            if (full) line[2 * x] = line[2 * x + 1] = base[firstPixel + x]; else line[x] = base[2 * (firstPixel + x)];
        }
        if (woven && (fresh || field == parity)) std::memcpy(&screen[size_t(2 * y + 1 - parity) * size_t(width)], line, size_t(width) * 4);
    }
    field = woven ? parity : -1;
}

void Machine::collectSound() {
    auto &stream = amiga.audioPort.stream;
    while (!stream.isEmpty()) {
        const auto pair = stream.read();
        for (float value : { pair.l, pair.r }) sound.push_back(std::isfinite(value) ? int16_t(std::clamp(value * 65534.0f, -32767.0f, 32767.0f)) : int16_t(0));
    }
    while (sound.size() > 2 * 9600) sound.erase(sound.begin(), sound.begin() + long(sound.size() - 2 * 9600));
}

size_t Machine::audio(int16_t *out, size_t max) {
    const size_t count = std::min(max, sound.size() / 2);
    std::copy_n(sound.begin(), 2 * count, out);
    sound.erase(sound.begin(), sound.begin() + long(2 * count));
    return count;
}

void Machine::frame(bool draw) {
    if (broken) return;
    try {
        synchronize();
        amiga.denise.pixelEngine.setDrawing(draw);
        emulator->computeFrame();
        if (draw) compose();
        collectSound();
        afterFrame();
    } catch (std::exception &error) {
        broken = true;
        lastErrorText = string("The machine has stopped: ") + error.what();
    }
}

constexpr char stateMagic[8] = { 'N', 'W', 'A', 'M', 'I', 'G', 'A', 'S' };
constexpr size_t stateHead = 24, sectionHead = 14;

Bytes Machine::describe() {
    Writer w;
    w.u32(gameIdentity);
    w.text(modelTable[model].model.id);
    w.u8(ntsc);
    w.u8(hardDisk);
    w.u32(romCrc);
    for (auto &slot : slots) { w.text(slot.stem); w.u32(slot.identity); w.u32(uint32_t(slot.age)); }
    w.u32(uint32_t(hard.age));
    w.u32(uint32_t(activity));
    return w.bytes;
}

size_t Machine::stateSize() {
    return stateHead + 3 * sectionHead + 1024 + size_t(amiga.stateSize()) + (field >= 0 ? compressBound(uLong(screen.size() * 2)) + 16 : 0);
}

size_t Machine::stateSave(uint8_t *data, size_t capacity) {
    if (capacity < stateSize()) fail(NWC_UNSUPPORTED, "Not enough room for the state");
    synchronize();
    uint8_t *at = data + stateHead;
    auto open = [&](const char *name, uint16_t version, uint64_t size) {
        Writer w;
        w.bytes.assign(name, name + 4);
        w.u16(version);
        w.u64(size);
        std::memcpy(at, w.bytes.data(), sectionHead);
        at += sectionHead;
    };
    const Bytes meta = describe();
    open("META", 1, meta.size());
    std::memcpy(at, meta.data(), meta.size());
    at += meta.size();
    const auto size = size_t(amiga.stateSize());
    open("MACH", 1, size);
    amiga.saveState(at);
    at += size;
    if (field >= 0) {
        std::vector<uint32_t> rows(size_t(width) * size_t(height / 2));
        for (int y = 0; y < height / 2; y++) std::memcpy(&rows[size_t(y) * size_t(width)], &screen[size_t(2 * y + field) * size_t(width)], size_t(width) * 4);
        uLongf packed = compressBound(uLong(rows.size() * 4));
        Bytes body(packed);
        if (compress2(body.data(), &packed, reinterpret_cast<const Bytef *>(rows.data()), uLong(rows.size() * 4), 1) == Z_OK) {
            Writer w;
            w.u32(uint32_t(width));
            w.u32(uint32_t(height));
            w.u32(uint32_t(field));
            open("FELD", 1, w.bytes.size() + packed);
            std::memcpy(at, w.bytes.data(), w.bytes.size());
            at += w.bytes.size();
            std::memcpy(at, body.data(), packed);
            at += packed;
        }
    }
    const auto length = size_t(at - data) - stateHead;
    Writer head;
    head.bytes.assign(stateMagic, stateMagic + 8);
    head.u32(containerVersion);
    head.u64(length);
    head.u32(crcOf(data + stateHead, length));
    std::memcpy(data, head.bytes.data(), stateHead);
    return stateHead + length;
}

void Machine::loadSections(const uint8_t *data, size_t size, bool check) {
    Reader reader { data, data + size };
    bool described = false, loaded = false;
    int newField = -1;
    while (reader.at < reader.end) {
        if (reader.end - reader.at < long(sectionHead)) fail(NWC_DAMAGED, "Truncated state");
        const string name(reinterpret_cast<const char *>(reader.at), 4);
        reader.at += 4;
        const auto version = reader.number(2);
        const auto length = reader.number(8);
        if (length > uint64_t(reader.end - reader.at)) fail(NWC_DAMAGED, "Truncated state");
        Reader body { reader.at, reader.at + length };
        reader.at += length;
        if (name == "META") {
            if (version > 1) fail(NWC_OTHER_VERSION, "The state comes from a newer version");
            if (body.u32() != gameIdentity) fail(NWC_OTHER_GAME, "The state belongs to another disk");
            if (body.text() != modelTable[model].model.id) fail(NWC_OTHER_GAME, "The state belongs to another model");
            if (bool(body.number(1)) != ntsc || bool(body.number(1)) != hardDisk) fail(NWC_OTHER_GAME, "The state belongs to another configuration");
            if (body.u32() != romCrc) fail(NWC_OTHER_GAME, "The state needs another Kickstart");
            Slot list[2];
            for (auto &slot : list) { slot.stem = body.text(); slot.identity = body.u32(); slot.age = int(body.u32()); }
            const int age = int(body.u32()), recent = int(body.u32());
            if (!check) { slots[0] = list[0]; slots[1] = list[1]; hard.age = age; activity = recent; }
            described = true;
        } else if (name == "MACH") {
            if (!described) fail(NWC_DAMAGED, "Incomplete state");
            if (version > 1) fail(NWC_OTHER_VERSION, "The state comes from a newer version");
            if (!check) amiga.loadState(body.at, isize(length));
            loaded = true;
        } else if (name == "FELD" && version == 1 && !check) {
            const auto w = body.u32(), h = body.u32(), f = body.u32();
            if ((w != hiresWidth && w != 2 * hiresWidth) || h != uint32_t(2 * lines()) || f > 1) fail(NWC_DAMAGED, "Damaged state");
            std::vector<uint32_t> rows(size_t(w) * h / 2);
            uLongf plain = uLong(rows.size() * 4);
            if (uncompress(reinterpret_cast<Bytef *>(rows.data()), &plain, body.at, uLong(body.end - body.at)) != Z_OK || plain != rows.size() * 4) fail(NWC_DAMAGED, "Damaged state");
            width = int(w);
            height = int(h);
            screen.resize(size_t(w) * h);
            for (size_t y = 0; y < h; y++) std::memcpy(&screen[y * w], &rows[y / 2 * w], w * 4);
            newField = int(f);
        }
    }
    if (!loaded) fail(NWC_DAMAGED, "Incomplete state");
    if (!check) field = newField;
}

void Machine::stateLoad(const uint8_t *data, size_t size) {
    if (!data || size < stateHead || std::memcmp(data, stateMagic, 8)) fail(NWC_DAMAGED, "This is not a state of this machine");
    Reader reader { data + 8, data + stateHead };
    const auto container = reader.u32();
    const auto length = reader.number(8);
    const auto crc = reader.u32();
    if (container > containerVersion) fail(NWC_OTHER_VERSION, "The state comes from a newer version");
    if (length != size - stateHead || crc != crcOf(data + stateHead, size - stateHead)) fail(NWC_DAMAGED, "The state is damaged");
    loadSections(data + stateHead, size - stateHead, true);

    const bool wasBroken = broken;
    Bytes backup(stateSize());
    backup.resize(stateSave(backup.data(), backup.size()));
    try {
        for (int i = 0; i < 2; i++) saveFloppy(i);
        saveHardChanges();
        loadSections(data + stateHead, size - stateHead, false);
    } catch (...) {
        loadSections(backup.data() + stateHead, backup.size() - stateHead, false);
        broken = wasBroken;
        applySpeed();
        fail(NWC_DAMAGED, "The state cannot be used");
    }
    applySpeed();
    broken = false;
    resync = true;
    sound.clear();
}

template <class F> int guarded(F body) {
    try {
        body();
        return NWC_OK;
    } catch (Failure &failure) {
        lastErrorText = failure.text;
        return failure.code;
    } catch (std::bad_alloc &) {
        lastErrorText = "Out of memory";
        return NWC_UNSUPPORTED;
    } catch (std::exception &error) {
        lastErrorText = error.what();
        return NWC_DAMAGED;
    } catch (...) {
        lastErrorText = "Unknown error";
        return NWC_DAMAGED;
    }
}

Machine *self(void *p) { return static_cast<Machine *>(p); }

int probe(const uint8_t *head, size_t size, uint64_t total, const char *extension) {
    const string ext = upper(extension ? (*extension == '.' ? extension + 1 : extension) : "");
    if (!head || size < 4) return 0;
    if (startsWith(head, size, "DMS!")) return 98;
    if (startsWith(head, size, "UAE-1ADF")) return 98;
    if (startsWith(head, size, "UAE--ADF")) return 0;
    for (size_t at = 0; at < 16 * 512 && at + 4 <= size; at += 512) if (!std::memcmp(head + at, "RDSK", 4)) return 98;
    if (isGzip(head, size)) return ext == "ADZ" ? 85 : ext == "HDZ" ? 80 : 0;
    const bool dos = !std::memcmp(head, "DOS", 3) && head[3] < 8;
    const uint64_t even = total & ~1ull;
    const bool floppy = (even >= 901120 && even <= 946176 && even % 11264 == 0) || even == 1802240;
    if (floppy) {
        if (dos) return 97;
        if (ext == "ADF") return 80;
        return !std::memcmp(head, "NDOS", 4) || !std::memcmp(head, "PFS", 3) ? 60 : 0;
    }
    if (ext == "ADF") return dos && total && total % 512 == 0 && total < 901120 ? 60 : 0;
    if (total >= 32768 && total % 512 == 0) {
        if (dos || !std::memcmp(head, "PFS", 3) || !std::memcmp(head, "SFS", 3)) return ext == "HDF" ? 95 : 55;
        if (ext == "HDF") return 45;
    }
    return 0;
}

void *create(const NWComputerConfig *config, int *error) {
    Machine *machine = nullptr;
    lastErrorText.clear();
    const int code = config ? guarded([&] { machine = new Machine(*config); }) : NWC_UNSUPPORTED;
    if (error) *error = code;
    return machine;
}

constexpr NWComputerCore core = {
    .system = "amiga",
    .extensions = extensionList,
    .models = modelList,
    .modelCount = sizeof modelList / sizeof *modelList,
    .keys = keyList.data(),
    .keyCount = unsigned(keyTotal),
    .stateVersion = stateVersion,
    .probe = probe,
    .create = create,
    .destroy = [](void *p) { delete self(p); },
    .frame = [](void *p, bool draw) { self(p)->frame(draw); },
    .pixels = [](void *p, unsigned *w, unsigned *h, unsigned *s) { return self(p)->pixels(w, h, s); },
    .aspect = [](void *p) { return self(p)->aspect(); },
    .rate = [](void *p) { return self(p)->rate(); },
    .audio = [](void *p, int16_t *out, size_t max) { return self(p)->audio(out, max); },
    .joystick = [](void *p, unsigned port, uint32_t mask) { guarded([&] { self(p)->joystick(port, mask); }); },
    .key = [](void *p, const char *id, bool down) { guarded([&] { self(p)->key(id, down); }); },
    .mouse = [](void *p, int dx, int dy, uint32_t buttons) { guarded([&] { self(p)->mouse(dx, dy, buttons); }); },
    .reset = [](void *p, bool cold) { guarded([&] { self(p)->reset(cold); }); },
    .mediaCount = [](void *p) { return self(p)->mediaCount(); },
    .insert = [](void *p, unsigned drive, const char *path) { return guarded([&] { self(p)->insert(drive, path); }); },
    .busy = [](void *p) { return self(p)->busy(); },
    .stateSize = [](void *p) -> size_t { size_t size = 0; guarded([&] { size = self(p)->stateSize(); }); return size; },
    .stateSave = [](void *p, uint8_t *data, size_t capacity, size_t *written) { return guarded([&] { const size_t size = self(p)->stateSave(data, capacity); if (written) *written = size; }); },
    .stateLoad = [](void *p, const uint8_t *data, size_t size) { return guarded([&] { self(p)->stateLoad(data, size); }); },
    .lastError = []() -> const char * { return lastErrorText.c_str(); },
};

}

extern "C" __attribute__((visibility("default"))) const NWComputerCore *NWComputerAmiga(void) { return &core; }
