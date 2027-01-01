// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "machine.hpp"
#include "../../common/NWComputer.h"
#include <cstdio>
#include <dirent.h>
#include <new>
#include <strings.h>
#include <unistd.h>

namespace nwzx {

static thread_local char gError[512];

static int fail(int code, const std::string &text) {
    snprintf(gError, sizeof gError, "%s", text.c_str());
    return code;
}

static std::string lower(std::string s) {
    for (auto &c : s)
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    return s;
}

static std::string fileName(const std::string &path) {
    size_t at = path.find_last_of('/');
    return at == std::string::npos ? path : path.substr(at + 1);
}

static std::string extensionOf(const std::string &path) {
    std::string name = fileName(path);
    size_t at = name.find_last_of('.');
    return at == std::string::npos ? "" : lower(name.substr(at + 1));
}

static bool readFile(const std::string &path, Bytes &out, size_t limit = 64u << 20) {
    out.clear();
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) return false;
    bool ok = fseek(f, 0, SEEK_END) == 0;
    long size = ok ? ftell(f) : -1;
    ok = size >= 0 && size_t(size) <= limit && fseek(f, 0, SEEK_SET) == 0;
    if (ok) {
        out.resize(size_t(size));
        ok = fread(out.data(), 1, out.size(), f) == out.size();
    }
    fclose(f);
    if (!ok) out.clear();
    return ok;
}

static bool writeFile(const std::string &path, const Bytes &data) {
    std::string part = path + ".part";
    FILE *f = fopen(part.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(data.data(), 1, data.size(), f) == data.size();
    ok = fclose(f) == 0 && ok;
    if (ok) ok = rename(part.c_str(), path.c_str()) == 0;
    if (!ok) unlink(part.c_str());
    return ok;
}

enum class Kind { Unknown, Tape, Disk, Snapshot };

static bool plainTape(const u8 *d, size_t size, uint64_t total) {
    if (size < 4) return false;
    u32 first = get16(d);
    if (first < 2 || first + 2 > total) return false;
    if (first == 19 && d[2] == 0 && size >= 21) {
        u8 x = 0;
        for (int n = 2; n < 21; n++) x ^= d[n];
        return x == 0;
    }
    if (first + 2 > size) return true;
    u8 x = 0;
    for (u32 n = 0; n < first; n++) x ^= d[2 + n];
    return x == 0;
}

static Kind identify(const Bytes &d, const std::string &ext) {
    size_t n = d.size();
    if (n >= 10 && !memcmp(d.data(), "ZXTape!\x1A", 8)) return Kind::Tape;
    if (n >= 8 && !memcmp(d.data(), "ZXST", 4)) return Kind::Snapshot;
    if (n >= 8 && (!memcmp(d.data(), "MV - CPC", 8) || !memcmp(d.data(), "EXTENDED", 8) || !memcmp(d.data(), "SINCLAIR", 8))) return Kind::Disk;
    if (ext == "sna" || ext == "z80") return Kind::Snapshot;
    if (n > 0x8E7 && n % 256 == 0 && d[0x8E7] == 0x10 && (ext == "trd" || n % 4096 == 0)) return Kind::Disk;
    if (ext == "tap" || plainTape(d.data(), n, n)) return Kind::Tape;
    return Kind::Unknown;
}

struct Media {
    std::string path;
    u32 crc = 0;
    Kind kind = Kind::Unknown;
};

struct ModelRoms {
    const char *id;
    const char *title;
    Model model;
    int count;
    const char *parts[4];
    const char *whole;
};

static constexpr ModelRoms kModels[] = {
    {"48k", "ZX Spectrum 48K", Model::K48, 1, {"48.rom", nullptr, nullptr, nullptr}, "spectrum.rom"},
    {"128k", "ZX Spectrum 128K", Model::K128, 2, {"128-0.rom", "128-1.rom", nullptr, nullptr}, "128.rom"},
    {"plus2", "ZX Spectrum +2", Model::Plus2, 2, {"plus2-0.rom", "plus2-1.rom", nullptr, nullptr}, "plus2.rom"},
    {"plus2a", "ZX Spectrum +2A", Model::Plus2A, 4, {"plus3-0.rom", "plus3-1.rom", "plus3-2.rom", "plus3-3.rom"}, "plus3.rom"},
    {"plus3", "ZX Spectrum +3", Model::Plus3, 4, {"plus3-0.rom", "plus3-1.rom", "plus3-2.rom", "plus3-3.rom"}, "plus3.rom"},
    {"pentagon", "Pentagon 128", Model::Pentagon, 2, {"128p-0.rom", "128p-1.rom", nullptr, nullptr}, "pentagon.rom"},
};

static std::string findRom(const std::string &folder, const char *name) {
    std::string found;
    DIR *d = opendir(folder.c_str());
    if (!d) return found;
    while (dirent *e = readdir(d)) {
        if (strcasecmp(e->d_name, name) == 0) {
            found = folder + "/" + e->d_name;
            break;
        }
    }
    closedir(d);
    return found;
}

struct Session {
    std::string support, writable;
    std::vector<Media> list;
    std::vector<Media> known;
    std::unique_ptr<Machine> machine;
    bool fast = false;
    Stick stick = Stick::Auto;
    u32 game = 0;

    Media tape, disk[2];
    Bytes original[2];
    u64 dirtyAt[2] = {};
    std::string snapshotPath;
    unsigned taken = 0;

    ~Session() { flush(); }

    int loadRoms(Machine &m) {
        for (auto &r : kModels) {
            if (r.model != m.model) continue;
            Bytes data;
            std::string whole = findRom(support, r.whole);
            if (!whole.empty() && readFile(whole, data) && data.size() == size_t(r.count) * 16384) {
                memcpy(m.rom, data.data(), data.size());
            } else {
                for (int n = 0; n < r.count; n++) {
                    std::string path = findRom(support, r.parts[n]);
                    if (path.empty() && m.model == Model::Pentagon) path = findRom(support, n ? "128-1.rom" : "128-0.rom");
                    if (path.empty() || !readFile(path, data) || data.size() != 16384) return fail(NWC_NEEDS_ROM, r.parts[n]);
                    memcpy(m.rom[n], data.data(), 16384);
                }
            }
        }
        if (m.model == Model::Pentagon) {
            Bytes data;
            std::string path = findRom(support, "trdos.rom");
            if (!path.empty() && readFile(path, data) && data.size() == 16384) {
                memcpy(m.dos, data.data(), 16384);
                m.hasDos = true;
            }
        }
        m.reset(true);
        return NWC_OK;
    }

    int build(Model model, std::unique_ptr<Machine> &out) {
        auto m = std::make_unique<Machine>(model);
        m->fast = fast;
        m->stick = stick;
        int r = loadRoms(*m);
        if (r == NWC_OK) out = std::move(m);
        return r;
    }

    std::string copyPath(const Media &m, Disk::Kind kind) const {
        if (writable.empty()) return "";
        std::string name = fileName(m.path);
        size_t dot = name.find_last_of('.');
        if (dot != std::string::npos) name.resize(dot);
        if (name.size() > 120) name.resize(120);
        char tail[24];
        snprintf(tail, sizeof tail, "-%08x.%s", m.crc, kind == Disk::Beta ? "trd" : "dsk");
        return writable + "/" + name + tail;
    }

    void flush() {
        if (!machine) return;
        for (int n = 0; n < 2; n++) {
            Disk &d = machine->disks[n];
            if (!d.dirty) continue;
            d.dirty = false;
            dirtyAt[n] = 0;
            std::string path = copyPath(disk[n], d.kind);
            if (path.empty() || d.kind == Disk::None) continue;
            if (!writeFile(path, d.serialize())) fail(NWC_DAMAGED, path);
        }
    }

    int putTape(Machine &m, const std::vector<Media> &items) {
        Tape t;
        u32 crc = 0;
        for (auto &x : items) {
            Bytes data;
            if (!readFile(x.path, data)) return fail(NWC_MISSING, fileName(x.path));
            if (!t.add(data.data(), data.size())) return fail(NWC_DAMAGED, fileName(x.path));
            crc = items.size() == 1 ? x.crc : crc * 31 + x.crc;
        }
        m.tape = std::move(t);
        tape = items.empty() ? Media() : items[0];
        tape.crc = crc;
        return NWC_OK;
    }

    static int readDisk(const Media &x, Bytes &raw, Disk &d) {
        if (!readFile(x.path, raw)) return fail(NWC_MISSING, fileName(x.path));
        if (!d.parse(raw.data(), raw.size())) return fail(NWC_DAMAGED, fileName(x.path));
        return NWC_OK;
    }

    int putDisk(Machine &m, int drive, const Media &x) {
        Disk d;
        Bytes raw;
        int r = readDisk(x, raw, d);
        if (r != NWC_OK) return r;
        if (d.kind == Disk::Plus3 ? m.model != Model::Plus3 : m.model != Model::Pentagon) return fail(NWC_UNSUPPORTED, fileName(x.path));
        if (d.kind == Disk::Beta && !m.hasDos) return fail(NWC_NEEDS_ROM, "trdos.rom");
        std::string path = copyPath(x, d.kind);
        Bytes changed;
        if (!path.empty() && readFile(path, changed)) {
            Disk c;
            if (c.parse(changed.data(), changed.size()) && c.kind == d.kind && c.tracks.size() == d.tracks.size() && c.sides == d.sides) {
                c.compare(d);
                d = std::move(c);
            }
        }
        m.disks[drive] = std::move(d);
        original[drive] = std::move(raw);
        disk[drive] = x;
        m.connect();
        return NWC_OK;
    }

    int inspect(const std::string &path, Media &x) {
        Bytes data;
        x.path = path;
        if (!readFile(path, data)) return fail(NWC_MISSING, fileName(path));
        x.kind = identify(data, extensionOf(path));
        if (x.kind == Kind::Unknown) return fail(NWC_UNSUPPORTED, fileName(path));
        x.crc = checksum(data.data(), data.size());
        bool have = false;
        for (auto &k : known) have |= k.crc == x.crc && k.path == x.path;
        if (!have) known.push_back(x);
        return NWC_OK;
    }

    int gather(const std::string &path) {
        std::vector<std::string> paths;
        if (extensionOf(path) == "m3u") {
            Bytes data;
            if (!readFile(path, data, 1u << 20)) return fail(NWC_MISSING, fileName(path));
            size_t slash = path.find_last_of('/');
            std::string folder = slash == std::string::npos ? "" : path.substr(0, slash + 1);
            std::string line;
            data.push_back('\n');
            for (u8 c : data) {
                if (c != '\n' && c != '\r') {
                    line.push_back(char(c));
                    continue;
                }
                if (line.size() >= 3 && !line.compare(0, 3, "\xEF\xBB\xBF")) line.erase(0, 3);
                if (!line.empty() && line[0] != '#' && line.find('\0') == std::string::npos && paths.size() < 64) paths.push_back(line[0] == '/' ? line : folder + line);
                line.clear();
            }
            if (paths.empty()) return fail(NWC_DAMAGED, fileName(path));
        } else {
            paths.push_back(path);
        }
        for (auto &p : paths) {
            Media x;
            int r = inspect(p, x);
            if (r != NWC_OK) return r;
            list.push_back(x);
            game = list.size() == 1 ? x.crc : game * 31 + x.crc;
        }
        return NWC_OK;
    }

    int open(const NWComputerConfig &c) {
        support = c.support ? c.support : "";
        writable = c.writable ? c.writable : "";
        fast = c.fastLoad;
        std::string wanted = lower(c.model ? c.model : "");
        size_t colon = wanted.find(':');
        if (colon != std::string::npos) {
            std::string s = wanted.substr(colon + 1);
            stick = s == "kempston" ? Stick::Kempston : s == "sinclair1" ? Stick::Sinclair1 : s == "sinclair2" ? Stick::Sinclair2 : s == "cursor" ? Stick::Cursor : Stick::Auto;
            wanted.resize(colon);
        }
        bool chosen = false;
        Model model = Model::K48;
        for (auto &m : kModels) {
            if (wanted == m.id) {
                model = m.model;
                chosen = true;
            }
        }
        if (!chosen && !wanted.empty() && wanted != "auto") return fail(NWC_UNSUPPORTED, wanted);
        if (c.media && *c.media) {
            int r = gather(c.media);
            if (r != NWC_OK) return r;
        }
        if (list.empty()) {
            int r = build(model, machine);
            return r;
        }
        const Media &first = list[0];
        if (first.kind == Kind::Snapshot) return openSnapshot(first, false);
        if (first.kind == Kind::Disk) {
            Bytes raw;
            Disk d;
            int r = readDisk(first, raw, d);
            if (r != NWC_OK) return r;
            r = build(d.kind == Disk::Beta ? Model::Pentagon : Model::Plus3, machine);
            if (r == NWC_OK) r = putDisk(*machine, 0, first);
            if (r != NWC_OK) return r;
        } else {
            std::vector<Media> tapes;
            for (auto &x : list)
                if (x.kind == Kind::Tape) tapes.push_back(x);
            if (!chosen) {
                Bytes raw;
                Tape t;
                if (!readFile(first.path, raw)) return fail(NWC_MISSING, fileName(first.path));
                if (!t.add(raw.data(), raw.size())) return fail(NWC_DAMAGED, fileName(first.path));
                if (t.hardware > 0) model = Model::K128;
            }
            int r = build(model, machine);
            if (r == NWC_NEEDS_ROM && !chosen && model != Model::K48) r = build(Model::K48, machine);
            if (r == NWC_OK) r = putTape(*machine, tapes);
            if (r != NWC_OK) return r;
        }
        machine->startLoading(first.kind == Kind::Disk);
        return NWC_OK;
    }

    int openSnapshot(const Media &x, bool keepModel) {
        Bytes data;
        if (!readFile(x.path, data)) return fail(NWC_MISSING, fileName(x.path));
        Snapshot s;
        int r = readSnapshot(data.data(), data.size(), extensionOf(x.path), s);
        if (r != NWC_OK) return fail(r, fileName(x.path));
        if (keepModel) {
            if (machine->model != s.model && !(s.model == Model::K48 && machine->model != Model::Pentagon)) return fail(NWC_UNSUPPORTED, fileName(x.path));
        } else {
            r = build(s.model, machine);
            if (r != NWC_OK) return r;
        }
        machine->apply(s);
        snapshotPath = x.path;
        if (!s.tape.empty()) {
            Tape t;
            if (t.add(s.tape.data(), s.tape.size())) {
                t.seek(s.tapeBlock);
                machine->tape = std::move(t);
                tape = x;
            }
        }
        return NWC_OK;
    }

    int insert(unsigned drive, const char *path) {
        if (!path || !*path) {
            if (drive > 1) return fail(NWC_UNSUPPORTED, "drive");
            flush();
            if (machine->disks[drive].kind != Disk::None) {
                machine->disks[drive] = Disk();
                original[drive].clear();
                disk[drive] = Media();
                machine->connect();
            } else {
                machine->tape.clear();
                tape = Media();
            }
            return NWC_OK;
        }
        Media x;
        if (path[0] == '#') {
            unsigned n = unsigned(strtoul(path + 1, nullptr, 10));
            if (n >= list.size()) return fail(NWC_MISSING, path);
            x = list[n];
        } else {
            int r = inspect(path, x);
            if (r != NWC_OK) return r;
        }
        if (x.kind == Kind::Tape) return putTape(*machine, {x});
        if (x.kind == Kind::Snapshot) return openSnapshot(x, true);
        if (drive > 1) return fail(NWC_UNSUPPORTED, "drive");
        flush();
        return putDisk(*machine, int(drive), x);
    }

    void reset(bool cold) {
        Machine &m = *machine;
        m.reset(cold);
        if (!cold) return;
        if (!snapshotPath.empty()) {
            Media x;
            x.path = snapshotPath;
            if (openSnapshot(x, true) == NWC_OK) return;
        }
        m.tape.rewind();
        if (m.disks[0].kind != Disk::None || m.tape.loaded()) m.startLoading(m.disks[0].kind != Disk::None);
    }

    void frame(bool draw) {
        machine->frame(draw);
        taken = 0;
        for (int n = 0; n < 2; n++) {
            Disk &d = machine->disks[n];
            if (!d.dirty) continue;
            u64 last = std::max(machine->fdc.active, machine->beta.active);
            if (machine->now() - last > machine->timing.clock * u64(2)) flush();
        }
    }

    template <class F> static void section(Bytes &out, const char *tag, F &&body) {
        out.insert(out.end(), tag, tag + 4);
        size_t at = out.size();
        out.resize(at + 6);
        Saver s{out};
        body(s);
        u32 length = u32(out.size() - at - 6);
        out[at] = 1;
        for (int n = 0; n < 4; n++) out[at + 2 + size_t(n)] = u8(length >> (n * 8));
    }

    static constexpr int kBanks48[3] = {0, 2, 5};
    static int bankCount(Model m) { return m == Model::K48 ? 3 : 8; }
    static int bank(Model m, int n) { return m == Model::K48 ? kBanks48[n] : n; }

    void save(Bytes &out) {
        Machine &m = *machine;
        out.clear();
        out.reserve(size_t(bankCount(m.model)) * 16384 + 8192);
        out.insert(out.end(), {'N', 'W', 'Z', 'X', 1, 0, 0, 0});
        section(out, "HEAD", [&](Saver &s) {
            s(m.model);
            s(game);
            s(tape.crc);
            s(disk[0].crc);
            s(disk[1].crc);
        });
        section(out, "MACH", [&](Saver &s) { m.syncState(s); });
        section(out, "CPU ", [&](Saver &s) { m.syncCpu(s); });
        section(out, "RAM ", [&](Saver &s) {
            for (int n = 0; n < bankCount(m.model); n++) s.bytes(m.ram[bank(m.model, n)], 16384);
        });
        section(out, "WAVE", [&](Saver &s) { m.mixer.sync(s); });
        section(out, "TONE", [&](Saver &s) { m.tone.sync(s); });
        section(out, "TAPE", [&](Saver &s) { m.tape.sync(s); });
        if (m.disks[0].kind != Disk::None) section(out, "DSKA", [&](Saver &s) { m.disks[0].save(s); });
        if (m.disks[1].kind != Disk::None) section(out, "DSKB", [&](Saver &s) { m.disks[1].save(s); });
        if (m.model == Model::Plus3) section(out, "FDC ", [&](Saver &s) { m.fdc.sync(s); });
        if (m.model == Model::Pentagon) section(out, "BETA", [&](Saver &s) { m.beta.sync(s); });
        u32 sum = checksum(out.data(), out.size());
        for (int n = 0; n < 4; n++) out.push_back(u8(sum >> (n * 8)));
    }

    const Media *lookup(u32 crc) const {
        for (auto &k : known)
            if (k.crc == crc) return &k;
        return nullptr;
    }

    int load(const u8 *data, size_t size) {
        if (!data || size < 12 || memcmp(data, "NWZX", 4)) return fail(NWC_DAMAGED, "state");
        if (get32(data + 4) != 1) return fail(NWC_OTHER_VERSION, "state");
        if (checksum(data, size - 4) != get32(data + size - 4)) return fail(NWC_DAMAGED, "state");
        std::map<std::string, Loader> parts;
        for (size_t at = 8; at < size - 4;) {
            if (size - 4 - at < 10) return fail(NWC_DAMAGED, "state");
            std::string tag(reinterpret_cast<const char *>(data + at), 4);
            unsigned version = get16(data + at + 4);
            u32 length = get32(data + at + 6);
            at += 10;
            if (length > size - 4 - at) return fail(NWC_DAMAGED, "state");
            static const char *const mine[] = {"HEAD", "MACH", "CPU ", "RAM ", "WAVE", "TONE", "TAPE", "DSKA", "DSKB", "FDC ", "BETA"};
            for (auto t : mine)
                if (tag == t && version != 1) return fail(NWC_OTHER_VERSION, tag);
            parts[tag] = Loader{data + at, length};
            at += length;
        }
        for (auto t : {"HEAD", "MACH", "CPU ", "RAM ", "WAVE", "TONE", "TAPE"})
            if (!parts.count(t)) return fail(NWC_DAMAGED, "state");

        Model model = Model::K48;
        u32 itsGame = 0, tapeCrc = 0, diskCrc[2] = {};
        Loader &head = parts["HEAD"];
        head(model);
        head(itsGame);
        head(tapeCrc);
        head(diskCrc[0]);
        head(diskCrc[1]);
        if (!head.ok || u8(model) > u8(Model::Pentagon)) return fail(NWC_DAMAGED, "state");
        if (itsGame != game) return fail(NWC_OTHER_GAME, "state");

        flush();
        Session next;
        next.support = support;
        next.known = known;
        next.list = list;
        next.fast = fast;
        next.stick = stick;
        int r = next.build(model, next.machine);
        if (r != NWC_OK) return r;
        Machine &m = *next.machine;
        if (tapeCrc == tape.crc) {
            m.tape = machine->tape;
            next.tape = tape;
        } else if (tapeCrc) {
            const Media *x = lookup(tapeCrc);
            if (x) r = next.putTape(m, {*x});
            else {
                std::vector<Media> tapes;
                for (auto &k : list)
                    if (k.kind == Kind::Tape) tapes.push_back(k);
                r = next.putTape(m, tapes);
                if (r == NWC_OK && next.tape.crc != tapeCrc) r = fail(NWC_MISSING, "tape");
            }
            if (r != NWC_OK) return r;
        }
        for (int n = 0; n < 2; n++) {
            if (!diskCrc[n]) continue;
            Media x = diskCrc[n] == disk[n].crc ? disk[n] : Media();
            if (!x.crc)
                if (const Media *k = lookup(diskCrc[n])) x = *k;
            if (!x.crc) return fail(NWC_MISSING, "disk");
            r = next.putDisk(m, n, x);
            if (r != NWC_OK) return r;
            auto it = parts.find(n ? "DSKB" : "DSKA");
            if (it == parts.end() || !m.disks[n].load(it->second)) return fail(NWC_DAMAGED, "state");
            std::string copy = copyPath(x, m.disks[n].kind);
            m.disks[n].dirty = std::count(m.disks[n].touched.begin(), m.disks[n].touched.end(), true) > 0 || (!copy.empty() && access(copy.c_str(), F_OK) == 0);
        }
        Loader &ram = parts["RAM "];
        for (int n = 0; n < bankCount(model); n++) ram.bytes(m.ram[bank(model, n)], 16384);
        Loader &mach = parts["MACH"], &cpu = parts["CPU "], &wave = parts["WAVE"], &tone = parts["TONE"], &reel = parts["TAPE"];
        m.syncState(mach);
        m.syncCpu(cpu);
        m.mixer.sync(wave);
        m.tone.sync(tone);
        m.tape.sync(reel);
        m.connect();
        bool ok = ram.ok && mach.ok && cpu.ok && wave.ok && tone.ok && reel.ok;
        for (auto t : {"FDC ", "BETA"}) {
            bool needed = !strcmp(t, "FDC ") ? model == Model::Plus3 : model == Model::Pentagon;
            if (!needed) continue;
            auto it = parts.find(t);
            if (it == parts.end()) return fail(NWC_DAMAGED, "state");
            if (model == Model::Plus3) m.fdc.sync(it->second);
            else m.beta.sync(it->second);
            ok &= it->second.ok;
        }
        if (!ok) return fail(NWC_DAMAGED, "state");
        m.afterLoad();
        m.refresh();
        machine = std::move(next.machine);
        tape = next.tape;
        for (int n = 0; n < 2; n++) {
            disk[n] = next.disk[n];
            original[n] = std::move(next.original[n]);
        }
        taken = 0;
        return NWC_OK;
    }
};

template <class F> static int guarded(F &&f) {
    try {
        return f();
    } catch (const std::bad_alloc &) {
        return fail(NWC_DAMAGED, "memory");
    } catch (...) {
        return fail(NWC_DAMAGED, "internal");
    }
}

static Session *self(void *p) { return static_cast<Session *>(p); }

static int probe(const uint8_t *d, size_t n, uint64_t total, const char *extension) {
    if (!d || !n) return 0;
    std::string e = lower(extension ? extension : "");
    if (!e.empty() && e[0] == '.') e.erase(0, 1);
    auto starts = [&](const char *s) { return n >= strlen(s) && !memcmp(d, s, strlen(s)); };
    if (starts("ZXTape!\x1A")) return e == "cdt" ? 5 : 98;
    if (starts("ZXST")) return 100;
    if (starts("SINCLAIR")) return e == "scl" ? 98 : 80;
    if (starts("C64") || starts("MV - SNA")) return 0;
    if (starts("MV - CPC") || starts("EXTENDED")) {
        if (n < 0x120) return 40;
        size_t at = 0x100;
        if (memcmp(d + at, "Track-Info", 10)) return 30;
        u8 id = d[at + 0x1A];
        if (n >= at + 0x300) {
            u8 sum = 0;
            for (int k = 0; k < 512; k++) sum = u8(sum + d[at + 0x100 + size_t(k)]);
            if (id <= 9 && sum == 3) return 98;
        }
        if (id >= 0x41) return 5;
        return id >= 1 && id <= 9 ? 70 : 35;
    }
    if (e == "sna") {
        if (total != 49179 && total != 131103 && total != 147487) return 0;
        return n >= 27 && (d[25] & 3) < 3 && d[26] < 8 ? 90 : 20;
    }
    if (e == "z80") {
        if (n < 32) return 20;
        if (get16(d + 6)) return total <= 49183 + 4096 ? 80 : 15;
        unsigned extra = get16(d + 30);
        return extra == 23 || extra == 54 || extra == 55 ? 95 : 10;
    }
    if (e == "trd" || (total % 4096 == 0 && total >= 0x1000 && total <= 860160)) {
        if (n > 0x8E7) return d[0x8E7] == 0x10 && !d[0x8E0] ? (e == "trd" ? 95 : 60) : 0;
        return e == "trd" ? 50 : 0;
    }
    if (e == "m3u") return 10;
    if (plainTape(d, n, total)) return n >= 21 && get16(d) == 19 && !d[2] ? 95 : e == "tap" ? 75 : 10;
    return 0;
}

static void *create(const NWComputerConfig *config, int *error) {
    gError[0] = 0;
    Session *s = nullptr;
    int r = guarded([&] {
        if (!config) return fail(NWC_UNSUPPORTED, "config");
        s = new Session;
        return s->open(*config);
    });
    if (error) *error = r;
    if (r == NWC_OK) return s;
    delete s;
    return nullptr;
}

static void destroy(void *p) {
    guarded([&] {
        delete self(p);
        return 0;
    });
}

static void frame(void *p, bool draw) {
    guarded([&] {
        self(p)->frame(draw);
        return 0;
    });
}

static const uint32_t *pixels(void *p, unsigned *width, unsigned *height, unsigned *stride) {
    if (width) *width = Machine::kWidth;
    if (height) *height = Machine::kHeight;
    if (stride) *stride = Machine::kWidth;
    return self(p)->machine->picture;
}

static double aspect(void *p) {
    double dot = self(p)->machine->timing.clock * 2.0;
    return 320.0 / 240.0 * (7375000.0 / dot);
}

static double rate(void *p) {
    const Timing &t = self(p)->machine->timing;
    return double(t.clock) / (t.line * t.lines);
}

static size_t audio(void *p, int16_t *stereo, size_t maxFrames) {
    Session *s = self(p);
    size_t n = std::min<size_t>(maxFrames, s->machine->mixer.count - s->taken);
    if (!stereo) return s->machine->mixer.count - s->taken;
    for (size_t k = 0; k < n; k++) stereo[2 * k] = stereo[2 * k + 1] = s->machine->mixer.output[s->taken + k];
    s->taken += unsigned(n);
    return n;
}

static void joystick(void *p, unsigned port, uint32_t mask) { self(p)->machine->joystick(port, mask); }
static void key(void *p, const char *id, bool down) { self(p)->machine->key(id, down); }
static void mouse(void *p, int dx, int dy, uint32_t buttons) { self(p)->machine->mouse(dx, dy, buttons); }
static void reset(void *p, bool cold) {
    guarded([&] {
        self(p)->reset(cold);
        return 0;
    });
}
static unsigned mediaCount(void *p) { return unsigned(self(p)->list.size()); }
static int insert(void *p, unsigned drive, const char *path) {
    return guarded([&] { return self(p)->insert(drive, path); });
}
static bool busy(void *p) { return self(p)->machine->busy(); }
static size_t stateSize(void *p) {
    Bytes out;
    int r = guarded([&] {
        self(p)->save(out);
        return int(NWC_OK);
    });
    return r == NWC_OK ? out.size() : 0;
}
static int stateSave(void *p, uint8_t *data, size_t capacity, size_t *written) {
    return guarded([&] {
        Bytes out;
        self(p)->save(out);
        if (written) *written = out.size();
        if (!data || out.size() > capacity) return fail(NWC_UNSUPPORTED, "capacity");
        memcpy(data, out.data(), out.size());
        return int(NWC_OK);
    });
}
static int stateLoad(void *p, const uint8_t *data, size_t size) {
    return guarded([&] { return self(p)->load(data, size); });
}
static const char *lastError() { return gError; }

static constexpr const char *kExtensions[] = {"tap", "tzx", "z80", "sna", "szx", "dsk", "trd", "scl", "m3u", nullptr};

static constexpr NWComputerModel kModelList[] = {
    {kModels[0].id, kModels[0].title}, {kModels[1].id, kModels[1].title}, {kModels[2].id, kModels[2].title},
    {kModels[3].id, kModels[3].title}, {kModels[4].id, kModels[4].title}, {kModels[5].id, kModels[5].title},
};

static constexpr NWComputerKey kKeyList[] = {
    {"1", "1", "!", 0, 4, false}, {"2", "2", "@", 0, 4, false}, {"3", "3", "#", 0, 4, false}, {"4", "4", "$", 0, 4, false}, {"5", "5", "%", 0, 4, false},
    {"6", "6", "&", 0, 4, false}, {"7", "7", "'", 0, 4, false}, {"8", "8", "(", 0, 4, false}, {"9", "9", ")", 0, 4, false}, {"0", "0", "_", 0, 4, false},
    {"q", "Q", "<=", 1, 4, false}, {"w", "W", "<>", 1, 4, false}, {"e", "E", ">=", 1, 4, false}, {"r", "R", "<", 1, 4, false}, {"t", "T", ">", 1, 4, false},
    {"y", "Y", "AND", 1, 4, false}, {"u", "U", "OR", 1, 4, false}, {"i", "I", "AT", 1, 4, false}, {"o", "O", ";", 1, 4, false}, {"p", "P", "\"", 1, 4, false},
    {"a", "A", "STOP", 2, 4, false}, {"s", "S", "NOT", 2, 4, false}, {"d", "D", "STEP", 2, 4, false}, {"f", "F", "TO", 2, 4, false}, {"g", "G", "THEN", 2, 4, false},
    {"h", "H", "\xE2\x86\x91", 2, 4, false}, {"j", "J", "-", 2, 4, false}, {"k", "K", "+", 2, 4, false}, {"l", "L", "=", 2, 4, false}, {"enter", "ENTER", "", 2, 4, false},
    {"caps", "CAPS SHIFT", "", 3, 4, true}, {"z", "Z", ":", 3, 4, false}, {"x", "X", "\xC2\xA3", 3, 4, false}, {"c", "C", "?", 3, 4, false}, {"v", "V", "/", 3, 4, false},
    {"b", "B", "*", 3, 4, false}, {"n", "N", ",", 3, 4, false}, {"m", "M", ".", 3, 4, false}, {"symbol", "SYMBOL SHIFT", "", 3, 4, true}, {"space", "SPACE", "", 3, 4, false},
    {"edit", "EDIT", "", 4, 6, false}, {"left", "\xE2\x86\x90", "", 4, 5, false}, {"down", "\xE2\x86\x93", "", 4, 5, false}, {"up", "\xE2\x86\x91", "", 4, 5, false},
    {"right", "\xE2\x86\x92", "", 4, 5, false}, {"delete", "DELETE", "", 4, 7, false}, {"break", "BREAK", "", 4, 7, false},
};

static constexpr NWComputerCore kCore = {
    "zxspectrum", kExtensions, kModelList, sizeof kModelList / sizeof *kModelList, kKeyList, sizeof kKeyList / sizeof *kKeyList, 1,
    probe, create, destroy, frame, pixels, aspect, rate, audio, joystick, key, mouse, reset, mediaCount, insert, busy, stateSize, stateSave, stateLoad, lastError,
};

}

extern "C" __attribute__((visibility("default"))) const NWComputerCore *NWComputerZX(void) { return &nwzx::kCore; }
