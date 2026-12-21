// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#include "emuji_bios/iop_kernel.hpp"
#include "emuji_bios/state_stream.hpp"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <memory>
#include <cstring>

namespace emuji_bios {
namespace {

constexpr std::uint32_t kVector = 0x80;
constexpr std::uint32_t kStubReturn = 0x1000, kStubThreadExit = 0x1008, kStubIdle = 0x1010, kStubDelay = 0x1018;
constexpr std::uint32_t kSif0Tags = 0x1400, kPacketRing = 0x1800, kPacketSlots = 64;
constexpr std::uint32_t kIntrStackTop = 0x6000;
constexpr std::uint32_t kLoaderBuff = 0x6000, kLoaderSd = 0x6200, kLoaderQd = 0x6260;
constexpr std::uint32_t kCmdBuffer = 0x1E000;
constexpr std::uint32_t kArenaStart = 0x20000, kArenaEnd = kIopRamBytes;
constexpr std::uint32_t kThreadStatus = 0x401, kHandlerStatus = 0x400;
constexpr std::uint32_t kIStat = 0x1F801070, kIMask = 0x1F801074, kICtrl = 0x1F801078;
constexpr std::uint32_t kDicr = 0x1F8010F4, kDpcr2 = 0x1F801570, kDicr2 = 0x1F801574;
constexpr std::uint32_t kDma9 = 0x1F801520, kDma10 = 0x1F801530;
constexpr std::uint32_t kSifSmcom = 0x1D000010, kSifSmflag = 0x1D000030;
constexpr std::uint32_t kKernelCounter = 0x1F8014A0;
constexpr std::uint32_t kKernelCounterLine = 16;
constexpr std::uint32_t kSifInitFlags = 0x30000, kSifBootEnd = 0x40000;
constexpr std::uint64_t kRebootDelayCycles = 0x2000;

std::uint32_t dmaIrq(std::uint32_t ch) { return ch < 7 ? 32 + ch : 33 + ch; }
std::uint32_t dmaChannel(std::uint32_t irq) { return irq < 39 ? irq - 32 : irq - 33; }

std::uint32_t le32(const std::uint8_t* p) { return std::uint32_t(p[0]) | std::uint32_t(p[1]) << 8 | std::uint32_t(p[2]) << 16 | std::uint32_t(p[3]) << 24; }
std::uint16_t le16(const std::uint8_t* p) { return static_cast<std::uint16_t>(p[0] | p[1] << 8); }

const char* const kResidentModuleNames[] = {
    "System_Memory_Manager", "Module_Manager", "Exception_Manager", "Interrupt_Manager", "ssbus_service",
    "dmacman", "Timer_Manager", "System_C_lib", "Heap_lib", "Multi_Thread_Manager", "Vblank_service",
    "IO/File_Manager", "Moldule_File_loader", "ROM_file_driver", "Stdio", "IOP_SIF_manager",
    "IOP_SIF_rpc_interface", "RebootByEE", "LoadModuleByEE"};

}

const std::vector<IopResidentLibrary>& iopResidentLibraries() {
    static const std::vector<IopResidentLibrary> table = {
        {"sysmem", 1}, {"loadcore", 2}, {"excepman", 3}, {"intrman", 4}, {"ssbusc", 5},
        {"dmacman", 6}, {"timrman", 7}, {"sysclib", 8}, {"heaplib", 9}, {"thbase", 10},
        {"thevent", 11}, {"thsemap", 12}, {"vblank", 13}, {"ioman", 14}, {"modload", 15},
        {"romdrv", 16}, {"stdio", 17}, {"sifman", 18}, {"sifcmd", 19},
        {"thmsgbx", 20}, {"thfpool", 21}, {"thvpool", 22}, {"thrdman", 23},
        {"secrman", 24},
    };
    return table;
}

bool iopIsResidentModuleName(const std::string& name) {
    for (const char* n : kResidentModuleNames)
        if (name == n) return true;
    return false;
}

IopKernel::IopKernel(IopKernelHost& host, IopKernelConfig config) : host_(host), config_(std::move(config)) {
    buildServiceTable();
}
IopKernel::~IopKernel() = default;

void IopKernel::emit(const std::string& kind, std::uint32_t a, std::uint32_t b, std::uint32_t c, std::string text) {
    IopKernelEvent e{kind, a, b, c, std::move(text)};
    if (events_.size() < 4096) events_.push_back(e);
    if (on_event) on_event(e);
}
void IopKernel::note(const std::string& s) { host_.log(s); }
void IopKernel::fail(const std::string& s) {
    if (!halted_) { halted_ = true; halt_message_ = s; host_.log("HALT " + s); }
}
std::uint32_t IopKernel::rd32(std::uint32_t a) const { a &= kIopRamBytes - 1; return a + 4 <= kIopRamBytes ? le32(host_.ram() + a) : 0; }
void IopKernel::wr32(std::uint32_t a, std::uint32_t v) {
    a &= kIopRamBytes - 1;
    if (a + 4 > kIopRamBytes) return;
    std::uint8_t* p = host_.ram() + a;
    p[0] = std::uint8_t(v); p[1] = std::uint8_t(v >> 8); p[2] = std::uint8_t(v >> 16); p[3] = std::uint8_t(v >> 24);
}
std::uint8_t IopKernel::rd8(std::uint32_t a) const { return host_.ram()[a & (kIopRamBytes - 1)]; }
void IopKernel::wr8(std::uint32_t a, std::uint8_t v) { host_.ram()[a & (kIopRamBytes - 1)] = v; }
std::string IopKernel::rdStr(std::uint32_t a, std::size_t max) const {
    std::string s;
    if (!a) return s;
    for (std::size_t i = 0; i < max; ++i) { const char c = static_cast<char>(rd8(a + static_cast<std::uint32_t>(i))); if (!c) break; s.push_back(c); }
    return s;
}
void IopKernel::wrBytes(std::uint32_t a, const void* p, std::size_t n) {
    a &= kIopRamBytes - 1;
    if (a + n > kIopRamBytes) n = kIopRamBytes - a;
    std::memcpy(host_.ram() + a, p, n);
}
std::uint32_t IopKernel::arg(unsigned i) {
    if (i < 4) return host_.gpr(4 + i);
    return rd32(host_.gpr(29) + 16 + (i - 4) * 4);
}
void IopKernel::serviceReturn(std::uint32_t v0) {
    host_.setGpr(2, v0);
    host_.setPc(host_.gpr(31));
}

std::uint32_t IopKernel::alloc(std::uint32_t mode, std::uint32_t size, std::uint32_t addr) {
    size = (size + 255) & ~255u;
    if (!size) size = 256;
    std::vector<Block> gaps;
    std::uint32_t at = kArenaStart;
    for (const Block& b : blocks_) { if (b.addr > at) gaps.push_back({at, b.addr - at}); at = std::max(at, b.addr + b.size); }
    if (at < kArenaEnd) gaps.push_back({at, kArenaEnd - at});
    std::optional<std::uint32_t> place;
    if (mode == 2) {
        const std::uint32_t a = addr & ~255u & (kIopRamBytes - 1);
        for (const Block& g : gaps) if (a >= g.addr && a + size <= g.addr + g.size) place = a;
    } else if (mode == 1) {
        for (auto it = gaps.rbegin(); it != gaps.rend() && !place; ++it) if (it->size >= size) place = it->addr + it->size - size;
    } else {
        for (const Block& g : gaps) if (g.size >= size) { place = g.addr; break; }
    }
    if (!place) return 0;
    blocks_.push_back({*place, size});
    std::sort(blocks_.begin(), blocks_.end(), [](const Block& x, const Block& y) { return x.addr < y.addr; });
    return *place;
}
bool IopKernel::freeBlock(std::uint32_t addr) {
    addr &= kIopRamBytes - 1;
    for (auto it = blocks_.begin(); it != blocks_.end(); ++it)
        if (it->addr == addr) { blocks_.erase(it); return true; }
    return false;
}
std::uint32_t IopKernel::maxFree() const {
    std::uint32_t at = kArenaStart, best = 0;
    for (const Block& b : blocks_) { if (b.addr > at) best = std::max(best, b.addr - at); at = std::max(at, b.addr + b.size); }
    return std::max(best, at < kArenaEnd ? kArenaEnd - at : 0u);
}
std::uint32_t IopKernel::totalFree() const {
    std::uint32_t used = 0;
    for (const Block& b : blocks_) used += b.size;
    return kArenaEnd - kArenaStart - used;
}

void IopKernel::reset() {
    for (auto& [id, t] : threads_) if (t.has_context) host_.dropContext(id);
    threads_.clear();
    for (auto& q : ready_) q.clear();
    ready_bits_ = {};
    current_ = 0; next_thread_id_ = 1; in_interrupt_ = false; intr_guest_active_ = false; intr_guest_then_ = {};
    intr_return_delayed_ = false; intr_extra_cycles_ = 0;
    semas_.clear(); evfs_.clear(); mailboxes_.clear(); next_sync_id_ = 1;
    intr_.clear(); intr_work_.clear(); vblank_handlers_.clear(); vblank_waiters_[0].clear(); vblank_waiters_[1].clear();
    timers_.clear(); hard_timers_ = {}; stub_tables_.clear(); stub_table_next_ = 0x8000;
    libraries_.clear(); modules_.clear(); next_module_id_ = 1; post_boot_.clear(); post_boot_gp_.clear();
    sregs_ = {}; sif_out_.clear(); sif0_busy_ = false; cmd_handlers_.clear(); servers_.clear(); queues_.clear();
    user_cmd_table_ = user_cmd_entries_ = user_cmd_gp_ = 0;
    devices_.clear(); files_ = {}; heaps_.clear(); blocks_.clear(); bootend_signalled_ = false;
}

void IopKernel::writeVectors() {
    std::memset(host_.ram(), 0, kArenaStart);
    wr32(kVector, iopTrapInstruction(static_cast<std::uint32_t>(IopTrap::Interrupt)));
    wr32(kVector + 4, 0);
    wr32(kStubReturn, iopTrapInstruction(static_cast<std::uint32_t>(IopTrap::Return)));
    wr32(kStubThreadExit, iopTrapInstruction(static_cast<std::uint32_t>(IopTrap::ThreadExit)));
    wr32(kStubIdle, 0x1000ffffu);
    wr32(kStubIdle + 4, 0);
    wr32(kStubDelay, 0x2484ffffu);
    wr32(kStubDelay + 4, 0x1c80fffeu);
    wr32(kStubDelay + 8, 0);
    wr32(kStubDelay + 12, 0x03e00008u);
    wr32(kStubDelay + 16, 0);
    host_.codeWritten(0, kIopRamBytes);
}

void IopKernel::hardwareInit() {
    host_.hwWrite32(kIMask, 0);
    host_.hwWrite32(kIStat, 0);
    host_.hwWrite32(kICtrl, 1);
    host_.hwWrite32(kDpcr2, host_.hwRead32(kDpcr2) | (8u << 8) | (8u << 12));
    host_.hwWrite32(kDicr2, (host_.hwRead32(kDicr2) & 0x00FFFFFFu) | (1u << 23) | (1u << 18) | (1u << 19));
    host_.hwRead32(kKernelCounter + 4);
    host_.hwWrite32(kKernelCounter + 4, 0);
    host_.hwWrite32(kIMask, (1u << 0) | (1u << 3) | (1u << kKernelCounterLine));
    host_.setStatus(kThreadStatus);
}

IopKernelResult IopKernel::boot() {
    reset();
    writeVectors();
    hardwareInit();
    next_module_id_ = static_cast<std::uint32_t>(std::size(kResidentModuleNames)) + 1;
    registerLoaderServer(0x80000006u, kLoaderSd, kLoaderBuff, 1);
    host_.hwWrite32(kSifSmcom, kCmdBuffer);
    host_.hwWrite32(kSifSmflag, kSifInitFlags);
    armSif1();
    boot_files_.clear();
    boot_names_.clear();
    const std::string image = config_.first_boot_image;
    current_image_ = image;
    config_.first_boot_image.clear();
    if (!image.empty()) {
        emit("image", 0, 0, 0, image);
        auto img = host_.readDiscFile(image);
        if (!img) note("boot: cannot read image " + image);
        else {
            std::vector<std::pair<std::string, std::pair<std::uint32_t, std::uint32_t>>> dir;
            std::uint32_t offset = 0;
            for (std::size_t e = 0; e * 16 + 16 <= img->size() && e < 512; ++e) {
                const std::uint8_t* p = img->data() + e * 16;
                if (!p[0]) break;
                const std::string name(reinterpret_cast<const char*>(p), strnlen(reinterpret_cast<const char*>(p), 10));
                const std::uint32_t size = le32(p + 12);
                if (offset + size <= img->size()) dir.push_back({name, {offset, size}});
                offset += (size + 15) & ~15u;
            }
            auto fileOf = [&](const std::string& n) -> std::optional<std::vector<std::uint8_t>> {
                for (const auto& [name, loc] : dir)
                    if (name == n) return std::vector<std::uint8_t>(img->begin() + loc.first, img->begin() + loc.first + loc.second);
                return std::nullopt;
            };
            struct Candidate { std::string name; std::vector<std::uint8_t> bytes; std::vector<std::string> imports, exports; int rank = 0; };
            std::vector<Candidate> cands;
            std::vector<std::string> order;
            if (auto conf = fileOf("IOPBTCONF")) {
                std::string text(conf->begin(), conf->end());
                std::size_t pos = 0;
                while (pos < text.size()) {
                    std::size_t end = text.find_first_of("\r\n", pos);
                    if (end == std::string::npos) end = text.size();
                    std::string line = text.substr(pos, end - pos);
                    pos = end + 1;
                    while (!line.empty() && (line.back() == ' ' || line.back() == '\t' || line.back() == '\0')) line.pop_back();
                    if (!line.empty() && line[0] != '#' && line[0] != '@' && line[0] != '!') order.push_back(line);
                }
            } else {
                for (const auto& d : dir) order.push_back(d.first);
            }
            for (const std::string& n : order) {
                auto bytes = fileOf(n);
                if (!bytes || bytes->size() < 52 || le32(bytes->data()) != 0x464C457Fu) continue;
                std::string modname;
                const std::uint32_t phoff = le32(&(*bytes)[28]);
                const std::uint16_t phnum = le16(&(*bytes)[44]);
                for (std::uint16_t i = 0; i < phnum && phoff + i * 32u + 32u <= bytes->size(); ++i) {
                    const std::uint8_t* ph = &(*bytes)[phoff + i * 32u];
                    const std::uint32_t off = le32(ph + 4);
                    if (le32(ph) == 0x70000080u && off + 26 < bytes->size())
                        modname = std::string(reinterpret_cast<const char*>(&(*bytes)[off + 26]), strnlen(reinterpret_cast<const char*>(&(*bytes)[off + 26]), bytes->size() - off - 26));
                }
                if (iopIsResidentModuleName(modname)) { emit("boot-skip", 0, 0, 0, n + " (resident)"); continue; }
                Candidate c; c.name = n; c.bytes = std::move(*bytes);
                for (std::size_t at = 0; at + 28 <= c.bytes.size(); at += 4) {
                    const std::uint32_t w = le32(&c.bytes[at]);
                    if ((w != 0x41E00000u && w != 0x41C00000u) || le32(&c.bytes[at + 4]) != 0) continue;
                    std::string lib(reinterpret_cast<const char*>(&c.bytes[at + 12]), strnlen(reinterpret_cast<const char*>(&c.bytes[at + 12]), 8));
                    if (lib.empty() || !std::all_of(lib.begin(), lib.end(), [](char ch) { return ch > 32 && ch < 127; })) continue;
                    (w == 0x41E00000u ? c.imports : c.exports).push_back(lib);
                }
                cands.push_back(std::move(c));
            }
            if (!fileOf("IOPBTCONF")) {
                auto imported = [&](const std::string& lib, const Candidate* self) {
                    for (const auto& o : cands) if (&o != self && std::find(o.imports.begin(), o.imports.end(), lib) != o.imports.end()) return true;
                    return false;
                };
                for (auto& c : cands) {
                    bool provider = false, client = false;
                    for (const auto& e : c.exports) provider |= imported(e, &c);
                    for (const auto& o : cands) for (const auto& e : o.exports)
                        if (&o != &c && std::find(c.imports.begin(), c.imports.end(), e) != c.imports.end()) client = true;
                    c.rank = provider ? 0 : client ? 1 : c.exports.empty() ? 2 : 3;
                }
                std::stable_sort(cands.begin(), cands.end(), [](const Candidate& x, const Candidate& y) { return x.rank < y.rank; });
            }
            for (auto& c : cands) { boot_names_.push_back(image + "/" + c.name); boot_files_.push_back(std::move(c.bytes)); }
        }
    }
    const bool publish_boot_end = boot_count_++ > 0;
    kernelThread(1, step(StepKind::BootThread, {publish_boot_end ? 1u : 0u}));
    schedule();
    if (halted_) return {IopKernelOutcome::Halted, halt_message_};
    return {};
}

void IopKernel::loaderRequest(const RpcRequest& r, const Step& done) {
    if (r.fno == 255) {
        char v[4] = {'2', '0', '0', '0'};
        if (const auto own = imageLoaderVersion()) {
            std::memcpy(v, own->data(), 4);
        } else {
            const auto at = current_image_.rfind("IOPRP");
            if (at != std::string::npos && at + 8 <= current_image_.size())
                for (std::size_t i = 0; i < 3; ++i) if (std::isdigit(static_cast<unsigned char>(current_image_[at + 5 + i]))) v[i] = current_image_[at + 5 + i];
            if (v[0] == '2' && v[1] == '0' && v[2] == '5') { v[1] = '1'; v[2] = '3'; v[3] = '2'; }
        }
        std::uint32_t word = 0;
        for (int i = 3; i >= 0; --i) word = (word << 8) | static_cast<std::uint8_t>(v[i]);
        wr32(kLoaderBuff, word);
        run(done, kLoaderBuff, 4);
        return;
    }
    if (r.fno == 7 || r.fno == 8) {
        const std::uint32_t id = rd32(kLoaderBuff);
        auto it = std::find_if(modules_.begin(), modules_.end(), [id](const Module& m) { return m.id == id; });
        if (it == modules_.end()) {
            wr32(kLoaderBuff, 0xFFFFFFFFu); wr32(kLoaderBuff + 4, 0);
            run(done, kLoaderBuff, r.fno == 7 ? 8 : 4);
            return;
        }
        if (r.fno == 8) {
            const std::uint32_t base = it->base, end = it->base + it->bytes;
            libraries_.erase(std::remove_if(libraries_.begin(), libraries_.end(), [base, end](const Library& l) { return l.table >= base && l.table < end; }), libraries_.end());
            emit("module-unload", id, 0, base, it->name);
            freeBlock(base);
            modules_.erase(it);
            wr32(kLoaderBuff, id);
            run(done, kLoaderBuff, 4);
            return;
        }
        const Module m = *it;
        callGuest(m.entry, m.gp, {0xFFFFFFFFu, 0}, step(StepKind::ModuleStopped, {id}, m.name, done), static_cast<std::uint32_t>(m.path.size()) + 1 + 8 + 16, [this, path = m.path](std::uint32_t area, std::vector<std::uint32_t>& a) {
            wr32(area, area + 8);
            wr32(area + 4, 0);
            wrBytes(area + 8, path.c_str(), path.size() + 1);
            a[1] = area;
        });
        return;
    }
    if (r.fno == 9) {
        const std::string name = rdStr(kLoaderBuff + 8, 56);
        std::uint32_t found = 0xFFFFFFFFu;
        for (auto it = modules_.rbegin(); it != modules_.rend(); ++it) if (it->name == name) { found = it->id; break; }
        wr32(kLoaderBuff, found);
        run(done, kLoaderBuff, 4);
        return;
    }
    if (r.fno == 6) {
        const std::uint32_t at = rd32(kLoaderBuff) & 0x1FFFFFu;
        const std::uint32_t arg_bytes = rd32(kLoaderBuff + 4);
        std::vector<std::string> args;
        if (arg_bytes <= 252) {
            std::string cur;
            for (std::uint32_t i = 0; i < arg_bytes; ++i) {
                const char c = static_cast<char>(rd8(kLoaderBuff + 260 + i));
                if (c) cur.push_back(c); else { if (!cur.empty()) args.push_back(cur); cur.clear(); }
            }
            if (!cur.empty()) args.push_back(cur);
        }
        std::uint32_t bytes = 0;
        if (at + 52 <= kIopRamBytes && rd32(at) == 0x464C457Fu) {
            const std::uint32_t shoff = rd32(at + 32), phoff = rd32(at + 28);
            const std::uint32_t phnum = rd32(at + 44) & 0xFFFF, shnum = rd32(at + 48) & 0xFFFF;
            bytes = shoff + shnum * 40u;
            for (std::uint32_t i = 0; i < phnum && at + phoff + i * 32u + 32u <= kIopRamBytes; ++i)
                bytes = std::max(bytes, rd32(at + phoff + i * 32u + 4) + rd32(at + phoff + i * 32u + 16));
            for (std::uint32_t i = 0; i < shnum && at + shoff + i * 40u + 40u <= kIopRamBytes; ++i)
                if (rd32(at + shoff + i * 40u + 4) != 8)
                    bytes = std::max(bytes, rd32(at + shoff + i * 40u + 16) + rd32(at + shoff + i * 40u + 20));
        }
        if (!bytes || at + bytes > kIopRamBytes) {
            note("loader: no module image in IOP memory");
            wr32(kLoaderBuff, static_cast<std::uint32_t>(-201)); wr32(kLoaderBuff + 4, 0);
            run(done, kLoaderBuff, 8);
            return;
        }
        std::vector<std::uint8_t> file(host_.ram() + at, host_.ram() + at + bytes);
        loadStart(file, "", args, step(StepKind::LoaderReply, {}, {}, done));
        return;
    }
    if (r.fno == 1) {
        const std::string path = rdStr(kLoaderBuff + 8, 252);
        const std::string section = rdStr(kLoaderBuff + 260, 252);
        std::int32_t result = 0;
        std::uint32_t entry = 0, gp = 0;
        const auto file = readModuleFile(path);
        if (!file) {
            note("loader: cannot read " + path);
            result = -203;
        } else {
            result = loadEeProgram(*file, section, entry, gp);
            if (result < 0) note("loader: cannot place " + path + " (" + section + ")");
        }
        wr32(kLoaderBuff, result < 0 ? static_cast<std::uint32_t>(result) : entry);
        wr32(kLoaderBuff + 4, result < 0 ? 0u : gp);
        wr32(kLoaderBuff + 8, 0);
        wr32(kLoaderBuff + 12, 0);
        run(done, kLoaderBuff, std::min<std::uint32_t>(r.rsize, 16));
        return;
    }
    if (r.fno != 0) {
        note("loader: function " + std::to_string(r.fno) + " not provided");
        wr32(kLoaderBuff, 0xFFFFFFFFu); wr32(kLoaderBuff + 4, 0);
        run(done, kLoaderBuff, std::min<std::uint32_t>(r.rsize, 8));
        return;
    }
    const std::string path = rdStr(kLoaderBuff + 8, 252);
    const std::uint32_t arg_bytes = rd32(kLoaderBuff);
    std::vector<std::string> args;
    if (arg_bytes <= 252) {
        std::string cur;
        for (std::uint32_t i = 0; i < arg_bytes; ++i) {
            const char c = static_cast<char>(rd8(kLoaderBuff + 260 + i));
            if (c) cur.push_back(c); else { if (!cur.empty()) args.push_back(cur); cur.clear(); }
        }
        if (!cur.empty()) args.push_back(cur);
    }
    auto file = readModuleFile(path);
    if (!file) {
        note("loader: cannot read " + path);
        wr32(kLoaderBuff, static_cast<std::uint32_t>(-203)); wr32(kLoaderBuff + 4, 0);
        run(done, kLoaderBuff, 8);
        return;
    }
    loadStart(*file, path, args, step(StepKind::LoaderReply, {}, {}, done));
}

std::optional<std::array<char, 4>> IopKernel::imageLoaderVersion() {
    if (current_image_.empty()) return std::nullopt;
    const auto img = host_.readDiscFile(current_image_);
    if (!img) return std::nullopt;
    std::uint32_t offset = 0;
    for (std::size_t e = 0; e * 16 + 16 <= img->size() && e < 512; ++e) {
        const std::uint8_t* p = img->data() + e * 16;
        if (!p[0]) break;
        const std::string name(reinterpret_cast<const char*>(p), strnlen(reinterpret_cast<const char*>(p), 10));
        const std::uint32_t size = le32(p + 12);
        if (name == "LOADFILE" && offset + size <= img->size()) {
            const std::uint8_t* m = img->data() + offset;
            static constexpr char kTag[] = "loadfile";
            for (auto tag = std::search(m, m + size, kTag, kTag + 8); tag != m + size; tag = std::search(tag + 1, m + size, kTag, kTag + 8))
                if (tag + 13 <= m + size && tag[12] == 0 && std::all_of(tag + 8, tag + 12, [](std::uint8_t c) { return c > 32 && c < 127; }))
                    return std::array<char, 4>{static_cast<char>(tag[8]), static_cast<char>(tag[9]), static_cast<char>(tag[10]), static_cast<char>(tag[11])};
            std::optional<std::array<char, 4>> found;
            auto digit = [](std::uint8_t c) { return c >= '0' && c <= '9'; };
            for (std::uint32_t i = 0; i + 4 <= size; ++i) {
                if (!digit(m[i]) || (i && digit(m[i - 1]))) continue;
                std::uint32_t n = 0;
                while (i + n < size && digit(m[i + n])) ++n;
                if (n != 4) continue;
                const std::array<char, 4> run{static_cast<char>(m[i]), static_cast<char>(m[i + 1]), static_cast<char>(m[i + 2]), static_cast<char>(m[i + 3])};
                if (found && *found != run) return std::nullopt;
                found = run;
            }
            return found;
        }
        offset += (size + 15) & ~15u;
    }
    return std::nullopt;
}

void IopKernel::doReboot(const std::string& image_path) {
    emit("reboot", 0, 0, 0, image_path);
    host_.hwWrite32(kDma9 + 8, 0);
    host_.hwWrite32(kDma10 + 8, 0);
    config_.first_boot_image = image_path;
    boot();
}

IopKernel::Thread* IopKernel::cur() {
    if (!current_) return nullptr;
    auto it = threads_.find(current_);
    return it == threads_.end() ? nullptr : &it->second;
}

std::uint32_t IopKernel::createThread(std::uint32_t attr, std::uint32_t entry, std::uint32_t stack_size, std::uint32_t prio, std::uint32_t gp, std::uint32_t option) {
    stack_size = (stack_size + 255) & ~255u;
    const std::uint32_t stack = alloc(1, stack_size);
    if (!stack) return 0;
    Thread t;
    t.id = next_thread_id_++;
    t.attr = attr; t.option = option; t.entry = entry; t.stack = stack; t.stack_size = stack_size; t.gp = gp;
    t.init_prio = t.prio = std::clamp<std::uint32_t>(prio, 1, 126);
    threads_[t.id] = t;
    return t.id;
}

void IopKernel::startThread(std::uint32_t id, std::uint32_t a) {
    Thread& t = threads_[id];
    if (t.has_context) { host_.dropContext(id); t.has_context = false; }
    t.start_arg = a; t.prio = t.init_prio; t.wakeups = 0; t.pending_v0.reset(); t.host_resume = {}; t.conts.clear();
    makeReady(id);
}

std::uint32_t IopKernel::kernelThread(std::uint32_t prio, Step body) {
    const std::uint32_t id = createThread(0, 0, 0x1000, prio, 0);
    threads_[id].host_entry = std::move(body);
    startThread(id, 0);
    return id;
}

void IopKernel::makeReady(std::uint32_t id) {
    Thread& t = threads_[id];
    t.state = ThState::Ready;
    t.wait = WaitKind::None;
    ready_[t.prio & 127].push_back(id);
#if defined(NW_EMUJI_BIOS_READY_BITS) && NW_EMUJI_BIOS_READY_BITS
    ready_bits_[(t.prio & 127) >> 6] |= std::uint64_t(1) << (t.prio & 63);
#endif
}

void IopKernel::unready(std::uint32_t id) {
#if defined(NW_EMUJI_BIOS_READY_BITS) && NW_EMUJI_BIOS_READY_BITS
    for (unsigned w = 0; w < 2; ++w)
        for (std::uint64_t bits = ready_bits_[w]; bits; bits &= bits - 1) {
            const unsigned p = w * 64 + static_cast<unsigned>(__builtin_ctzll(bits));
            auto& q = ready_[p];
            q.erase(std::remove(q.begin(), q.end(), id), q.end());
            if (q.empty()) ready_bits_[w] &= ~(std::uint64_t(1) << (p & 63));
        }
#else
    for (auto& q : ready_) q.erase(std::remove(q.begin(), q.end(), id), q.end());
#endif
}

std::optional<std::uint32_t> IopKernel::firstReady() const {
#if defined(NW_EMUJI_BIOS_READY_BITS) && NW_EMUJI_BIOS_READY_BITS
    for (unsigned w = 0; w < 2; ++w)
        if (ready_bits_[w]) return ready_[w * 64 + static_cast<unsigned>(__builtin_ctzll(ready_bits_[w]))].front();
    return std::nullopt;
#else
    for (std::uint32_t p = 0; p < 128; ++p) if (!ready_[p].empty()) return ready_[p].front();
    return std::nullopt;
#endif
}

void IopKernel::saveCurrent() {
    Thread* t = cur();
    if (!t) return;
    host_.saveContext(t->id);
    t->has_context = true;
}

void IopKernel::blockCurrent(WaitKind kind, std::uint32_t wait_id, Step host_resume) {
    Thread* t = cur();
    if (!t) { fail("block without a current thread"); return; }
    if (!host_resume) host_.setPc(host_.gpr(31));
    saveCurrent();
    t->state = ThState::Waiting;
    t->wait = kind;
    t->wait_id = wait_id;
    t->host_resume = std::move(host_resume);
    current_ = 0;
}

void IopKernel::wake(std::uint32_t id, std::uint32_t v0) {
    auto it = threads_.find(id);
    if (it == threads_.end() || it->second.state != ThState::Waiting) return;
    it->second.pending_v0 = v0;
    makeReady(id);
}

void IopKernel::goIdle() {
    current_ = 0;
    host_.setPc(kStubIdle);
    host_.setGpr(29, kIntrStackTop - 0x100);
    host_.setStatus(kThreadStatus);
}

void IopKernel::dispatch(std::uint32_t id) {
    Thread& t = threads_[id];
    unready(id);
    t.state = ThState::Running;
    t.wait = WaitKind::None;
    current_ = id;
    if (t.has_context) host_.restoreContext(id);
    else {
        for (unsigned r = 1; r < 32; ++r) host_.setGpr(r, 0);
        host_.setGpr(29, (t.stack + t.stack_size - 0x10) & ~0xFu);
        host_.setGpr(28, t.gp);
        host_.setGpr(4, t.start_arg);
        host_.setGpr(31, kStubThreadExit);
        host_.setPc(t.entry ? t.entry : kStubThreadExit);
        host_.setStatus(kThreadStatus);
        t.has_context = true;
        host_.saveContext(id);
        if (t.host_entry) { const Step body = t.host_entry; run(body); return; }
    }
    if (t.host_resume) {
        const Step fn = std::move(t.host_resume);
        t.host_resume = {};
        const std::uint32_t v = t.pending_v0.value_or(0);
        t.pending_v0.reset();
        run(fn, v);
        return;
    }
    if (t.pending_v0) { host_.setGpr(2, *t.pending_v0); t.pending_v0.reset(); }
}

void IopKernel::schedule() {
    for (int guard = 0; guard < 100000 && !halted_; ++guard) {
        if (in_interrupt_) return;
        const std::optional<std::uint32_t> best = firstReady();
        Thread* c = cur();
        if (c && c->state != ThState::Running) { current_ = 0; c = nullptr; }
        if (c && (!best || threads_[*best].prio >= c->prio)) return;
        if (!c && !best) { goIdle(); return; }
        if (c) {
            saveCurrent();
            c->state = ThState::Ready;
            ready_[c->prio & 127].push_front(c->id);
#if defined(NW_EMUJI_BIOS_READY_BITS) && NW_EMUJI_BIOS_READY_BITS
            ready_bits_[(c->prio & 127) >> 6] |= std::uint64_t(1) << (c->prio & 63);
#endif
            current_ = 0;
        }
        dispatch(*best);
    }
}

std::uint32_t IopKernel::threadStatusWord(const Thread& t) const {
    switch (t.state) {
    case ThState::Running: return 1;
    case ThState::Ready: return 2;
    case ThState::Waiting: return 4;
    default: return 0x10;
    }
}

void IopKernel::callGuest(std::uint32_t func, std::uint32_t gp, std::vector<std::uint32_t> args, Step then,
                          std::uint32_t reserve, std::function<void(std::uint32_t, std::vector<std::uint32_t>&)> prep) {
    Thread* t = cur();
    if (!t || in_interrupt_) { fail("guest call outside a thread"); return; }
    const std::uint32_t slot = next_slot_++;
    host_.saveContext(slot);
    t->conts.push_back({std::move(then), slot});
    std::uint32_t sp = host_.gpr(29) & ~0xFu;
    if (reserve) {
        sp = (sp - ((reserve + 15) & ~15u)) & ~0xFu;
        if (prep) prep(sp, args);
    }
    sp -= 0x20 + 16 * ((args.size() > 4) ? 1u : 0u) + static_cast<std::uint32_t>(args.size() > 4 ? (args.size() - 4) * 4 : 0);
    sp &= ~0xFu;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (i < 4) host_.setGpr(4 + static_cast<unsigned>(i), args[i]);
        else wr32(sp + 16 + static_cast<std::uint32_t>(i - 4) * 4, args[i]);
    }
    host_.setGpr(29, sp);
    host_.setGpr(28, gp);
    host_.setGpr(31, kStubReturn);
    host_.setPc(func);
}

void IopKernel::threadExit(bool) {
    Thread* t = cur();
    if (!t) { goIdle(); return; }
    for (auto& c : t->conts) if (c.slot) host_.dropContext(c.slot);
    t->conts.clear();
    t->state = ThState::Dormant;
    t->host_resume = {};
    if (t->has_context) { host_.dropContext(t->id); t->has_context = false; }
    if (t->host_entry) { freeBlock(t->stack); threads_.erase(t->id); }
    current_ = 0;
}

IopKernelResult IopKernel::trap(std::uint32_t id) {
    if (halted_) return {IopKernelOutcome::Halted, halt_message_};
    if (id == static_cast<std::uint32_t>(IopTrap::Interrupt)) return interruptTrap();
    if (id == static_cast<std::uint32_t>(IopTrap::Return)) {
        const std::uint32_t v0 = host_.gpr(2);
        if (in_interrupt_) {
            intr_guest_active_ = false;
            const Step then = std::move(intr_guest_then_);
            intr_guest_then_ = {};
            if (then) run(then, v0);
            runIntrWork();
        } else {
            Thread* t = cur();
            if (!t || t->conts.empty()) { fail("guest return without a caller"); }
            else {
                const Cont c = std::move(t->conts.back());
                t->conts.pop_back();
                host_.restoreContext(c.slot);
                host_.dropContext(c.slot);
                if (c.fn) run(c.fn, v0);
                schedule();
            }
        }
    } else if (id == static_cast<std::uint32_t>(IopTrap::ThreadExit)) {
        threadExit(true);
        schedule();
    } else if (id >= static_cast<std::uint32_t>(IopTrap::ServiceBase)) {
        callService(id - static_cast<std::uint32_t>(IopTrap::ServiceBase));
        if (!in_interrupt_) schedule();
    } else {
        fail("unknown IOP trap " + std::to_string(id));
    }
    if (halted_) return {IopKernelOutcome::Halted, halt_message_};
    return {};
}

constexpr std::uint32_t kIopIrqDispatchCycles = 137, kIopIrqReturnCycles = 86, kIopIrqSwitchCycles = 401;
constexpr std::uint32_t kIopDelayCyclesPerLoop = 3;

void IopKernel::queueDelay(std::uint32_t cycles, bool front) {
    const std::uint32_t loops = std::max<std::uint32_t>(1, cycles / kIopDelayCyclesPerLoop);
    queueGuestHandler(kStubDelay, 0, {loops});
    if (front) {
        auto w = std::move(intr_work_.back());
        intr_work_.pop_back();
        intr_work_.push_front(std::move(w));
    }
}

void IopKernel::queueGuestHandler(std::uint32_t func, std::uint32_t gp, std::vector<std::uint32_t> args, Step then) {
    args.resize(std::min<std::size_t>(args.size(), 4));
    args.insert(args.begin(), {func, gp});
    intr_work_.push_back(step(StepKind::GuestHandler, std::move(args), {}, std::move(then)));
}

IopKernelResult IopKernel::interruptTrap() {
    const std::uint32_t cause = host_.cause();
    const std::uint32_t code = (cause >> 2) & 31;
    const std::uint32_t epc = host_.epc();
    std::uint32_t s = host_.status();
    s = (s & ~0xFu) | ((s >> 2) & 0xFu);
    host_.setStatus(s);
    host_.setPc(epc);
    if (code != 0) {
        fail("IOP exception code " + std::to_string(code) + " at " + std::to_string(epc) + " ra " + std::to_string(host_.gpr(31)));
        return {IopKernelOutcome::Halted, halt_message_};
    }
    if (in_interrupt_) { note("nested interrupt ignored"); return {}; }
    saveCurrent();
    in_interrupt_ = true;
    intr_return_delayed_ = false;
    intr_extra_cycles_ = 0;
    if (collectInterrupts()) queueDelay(kIopIrqDispatchCycles, true);
    runIntrWork();
    if (halted_) return {IopKernelOutcome::Halted, halt_message_};
    return {};
}

bool IopKernel::collectInterrupts() {
    const std::size_t before = intr_work_.size();
    const std::uint32_t pending = host_.hwRead32(kIStat) & host_.hwRead32(kIMask);
    for (std::uint32_t line = 0; line < 32; ++line) {
        if (!(pending & (1u << line))) continue;
        host_.hwWrite32(kIStat, ~(1u << line));
        if (line == 3) {
            const std::uint32_t dicr = host_.hwRead32(kDicr), dicr2 = host_.hwRead32(kDicr2);
            const std::uint32_t f1 = (dicr >> 24) & 0x7F, f2 = (dicr2 >> 24) & 0x7F;
            if (f1) host_.hwWrite32(kDicr, (dicr & 0x00FFFFFFu) | (f1 << 24));
            if (f2) host_.hwWrite32(kDicr2, (dicr2 & 0x00FFFFFFu) | (f2 << 24));
            for (std::uint32_t ch = 0; ch < 14; ++ch) {
                const bool hit = ch < 7 ? (f1 >> ch) & 1 : (f2 >> (ch - 7)) & 1;
                if (!hit) continue;
                if (ch == 9) intr_work_.push_back(step(StepKind::Sif0Done));
                else if (ch == 10) intr_work_.push_back(step(StepKind::Sif1Received));
                else if (intr_.count(dmaIrq(ch))) queueIntrHandler(dmaIrq(ch));
            }
        } else if (line == kKernelCounterLine) {
            intr_work_.push_back(step(StepKind::ProcessTimers));
        } else if (line == 0 || line == 11) {
            const unsigned edge = line == 0 ? 0 : 1;
            auto waiters = std::move(vblank_waiters_[edge]);
            vblank_waiters_[edge].clear();
            for (std::uint32_t w : waiters) wake(w, 0);
            queueVblankHandlers(edge);
            if (intr_.count(line)) queueIntrHandler(line);
            if (line == 0) intr_work_.push_back(step(StepKind::ProcessTimers));
        } else if (intr_.count(line)) {
            queueIntrHandler(line);
        } else {
            note("interrupt line " + std::to_string(line) + " without handler");
        }
    }
    return intr_work_.size() > before;
}

void IopKernel::queueIntrHandler(std::uint32_t irq) {
    const IntrHandler h = intr_[irq];
    queueGuestHandler(h.func, h.gp, {h.arg}, step(StepKind::IntrDone, {irq}));
}
void IopKernel::queueVblankHandlers(unsigned edge) {
    for (const auto& vh : vblank_handlers_) {
        if (vh.edge != edge) continue;
        queueGuestHandler(vh.func, vh.gp, {vh.arg}, step(StepKind::VblankDone, {edge, vh.func}));
    }
}

void IopKernel::runIntrWork() {
    for (;;) {
        while (!intr_work_.empty() && !halted_) {
            const Step work = std::move(intr_work_.front());
            intr_work_.pop_front();
            run(work);
            if (intr_guest_active_) return;
            if (!in_interrupt_) return;
        }
        if (halted_) return;
        if (!intr_return_delayed_) {
            intr_return_delayed_ = true;
            armKernelTimer();
            const std::optional<std::uint32_t> best = firstReady();
            Thread* c = current_ ? cur() : nullptr;
            const bool resume = c && c->state == ThState::Running && (!best || threads_[*best].prio >= c->prio);
            const std::uint32_t cycles = (resume ? kIopIrqReturnCycles : best ? kIopIrqSwitchCycles : 0) + intr_extra_cycles_;
            intr_extra_cycles_ = 0;
            if (cycles) { queueDelay(cycles, false); continue; }
        }
        if (collectInterrupts()) {
            intr_return_delayed_ = false;
            queueDelay(kIopIrqDispatchCycles, true);
            continue;
        }
        break;
    }
    in_interrupt_ = false;
    armKernelTimer();
    if (current_) {
        Thread* t = cur();
        if (t && t->state == ThState::Running) host_.restoreContext(current_);
        else current_ = 0;
    }
    schedule();
    if (!current_) {
    }
}

void IopKernel::enableIrq(std::uint32_t irq, bool on) {
    if (irq < 32) {
        const std::uint32_t m = host_.hwRead32(kIMask);
        host_.hwWrite32(kIMask, on ? (m | (1u << irq)) : (m & ~(1u << irq)));
        return;
    }
    if (irq == 39) return;
    const std::uint32_t ch = dmaChannel(irq);
    if (ch < 7) {
        const std::uint32_t d = host_.hwRead32(kDicr) & 0x00FFFFFFu;
        host_.hwWrite32(kDicr, on ? (d | (1u << (16 + ch)) | (1u << 23)) : (d & ~(1u << (16 + ch))));
    } else if (ch < 14) {
        const std::uint32_t d = host_.hwRead32(kDicr2) & 0x00FFFFFFu;
        host_.hwWrite32(kDicr2, on ? (d | (1u << (16 + ch - 7)) | (1u << 23)) : (d & ~(1u << (16 + ch - 7))));
    }
    if (on) host_.hwWrite32(kIMask, host_.hwRead32(kIMask) | (1u << 3));
}

bool IopKernel::irqEnabled(std::uint32_t irq) {
    if (irq < 32) return (host_.hwRead32(kIMask) >> irq) & 1;
    if (irq == 39) return false;
    const std::uint32_t ch = dmaChannel(irq);
    if (ch < 7) return (host_.hwRead32(kDicr) >> (16 + ch)) & 1;
    return (host_.hwRead32(kDicr2) >> (16 + ch - 7)) & 1;
}

std::uint32_t IopKernel::addTimer(Timer t) {
    t.id = next_timer_id_++;
    timers_.push_back(t);
    if (!in_interrupt_) armKernelTimer();
    return t.id;
}
void IopKernel::removeTimer(std::uint32_t id) {
    timers_.erase(std::remove_if(timers_.begin(), timers_.end(), [id](const Timer& t) { return t.id == id; }), timers_.end());
}

void IopKernel::processTimers(bool interrupt_context) {
    const std::uint64_t now = host_.cycles();
    std::vector<Timer> due;
    for (auto& t : timers_) if (t.due <= now) due.push_back(t);
    for (const Timer& t : due) {
        if (t.kind == 3) {
            if (!interrupt_context) continue;
            removeTimer(t.id);
            const std::string image = pending_reboot_image_;
            in_interrupt_ = false;
            intr_work_.clear();
            doReboot(image);
            return;
        }
        if (t.kind == 0) { removeTimer(t.id); wake(t.thread, 0); continue; }
        if (!interrupt_context) continue;
        for (auto& x : timers_) if (x.id == t.id) x.due = ~0ull;
        queueGuestHandler(t.func, t.gp, {t.arg}, step(StepKind::TimerDone, {t.id, static_cast<std::uint32_t>(t.kind)}));
    }
}

void IopKernel::armKernelTimer() {
    std::uint64_t next = ~0ull;
    for (const auto& t : timers_) next = std::min(next, t.due);
    host_.hwRead32(kKernelCounter + 4);
    if (next == ~0ull) { host_.hwWrite32(kKernelCounter + 4, 0); return; }
    const std::uint64_t now = host_.cycles();
    const std::uint64_t delta = next > now ? std::min<std::uint64_t>(next - now, 0xFFFFFF00ull) : 32;
    host_.hwWrite32(kKernelCounter + 8, static_cast<std::uint32_t>(std::max<std::uint64_t>(delta, 32)));
    host_.hwWrite32(kKernelCounter + 4, (1u << 3) | (1u << 4) | (1u << 6));
}

void IopKernel::armSif1() {
    host_.hwWrite32(kDma10 + 0, 0);
    host_.hwWrite32(kDma10 + 4, 0);
    host_.hwWrite32(kDma10 + 8, 0x41000300u);
}

std::uint32_t IopKernel::sifSendCmd(std::uint32_t cid, const std::uint32_t* words, std::uint32_t psize, std::uint32_t src, std::uint32_t dest, std::uint32_t size) {
    psize = std::clamp<std::uint32_t>((psize + 3) & ~3u, 16, 112);
    const std::uint32_t pkt = kPacketRing + (packet_ring_++ % kPacketSlots) * 128;
    for (std::uint32_t i = 0; i < psize / 4; ++i) wr32(pkt + i * 4, words[i]);
    wr32(pkt + 0, psize | ((src && size) ? (size << 8) : 0));
    wr32(pkt + 4, (src && size) ? dest : 0);
    wr32(pkt + 8, cid);
    SifOut o;
    if (src && size) o.tags.push_back({src & 0x00FFFFFFu, (size + 3) / 4, ((size + 15) / 16) | 0x10000000u, dest});
    o.tags.push_back({pkt | 0x80000000u, psize / 4, ((psize + 15) / 16) | 0x10000000u | 0x80000000u, 0xFFFFFFFFu});
    o.id = sif_next_id_++;
    sif_out_.push_back(o);
    sifKick();
    return o.id;
}

std::uint32_t IopKernel::sifSetDma(std::uint32_t list, std::uint32_t count) {
    SifOut o;
    for (std::uint32_t i = 0; i < count && i < 32; ++i) {
        const std::uint32_t src = rd32(list + i * 16), dest = rd32(list + i * 16 + 4), size = rd32(list + i * 16 + 8), attr = rd32(list + i * 16 + 12);
        const bool last = i + 1 == count;
        o.tags.push_back({(src & 0x00FFFFFFu) | (last ? 0x80000000u : 0u) | ((attr & 0x40) ? 0x40000000u : 0u), (size + 3) / 4,
                          ((size + 15) / 16) | 0x10000000u | ((attr & 4) ? 0x80000000u : 0u), dest});
    }
    if (o.tags.empty()) return 0;
    o.id = sif_next_id_++;
    sif_out_.push_back(o);
    sifKick();
    return o.id;
}

void IopKernel::sifKick() {
    if (sif0_busy_ || sif_out_.empty()) return;
    SifOut& o = sif_out_.front();
    for (auto& t : o.tags) {
        if (t[3] != 0xFFFFFFFFu) continue;
        if (!ee_buffer_) return;
        t[3] = ee_buffer_;
    }
    for (std::size_t i = 0; i < o.tags.size(); ++i)
        for (std::size_t w = 0; w < 4; ++w) wr32(kSif0Tags + static_cast<std::uint32_t>(i * 16 + w * 4), o.tags[i][w]);
    sif0_busy_ = true;
    host_.hwWrite32(kDma9 + 0xC, kSif0Tags);
    host_.hwWrite32(kDma9 + 4, 0);
    host_.hwWrite32(kDma9 + 8, 0x01000701u);
}

void IopKernel::sif0Done() {
    if (!sif_out_.empty() && sif_out_.front().cb) {
        const SifOut& o = sif_out_.front();
        queueGuestHandler(o.cb, o.cb_gp, {o.cb_arg});
    }
    if (!sif_out_.empty()) { sif_done_id_ = sif_out_.front().id; sif_out_.pop_front(); }
    sif0_busy_ = false;
    sifKick();
}

void IopKernel::rpcSendEnd(const RpcRequest& r, std::uint32_t data, std::uint32_t bytes) {
    if (auto sv = servers_.find(r.sd); sv != servers_.end() && first_call_done_.insert(sv->second.sid).second)
        emit("call-end", sv->second.sid, r.fno, data ? bytes : 0);
    std::uint32_t w[16] = {};
    w[7] = r.client;
    w[8] = 0x8000000Au;
    if (!data) bytes = 0;
    sifSendCmd(0x80000008u, w, 64, data, r.receive, bytes);
}

void IopKernel::sif1Received() {
    std::uint32_t w[28];
    for (std::uint32_t i = 0; i < 28; ++i) w[i] = rd32(kCmdBuffer + i * 4);
    const std::uint32_t cid = w[2], opt = w[3];
    bool rearm = true;
    switch (cid) {
    case 0x80000000u: ee_buffer_ = w[4]; sifKick(); break;
    case 0x80000001u: sregs_[w[4] & 31] = w[5]; break;
    case 0x80000002u:
        if (opt == 1) { std::uint32_t r[6] = {0, 0, 0, 0, 0, 1}; sifSendCmd(0x80000001u, r, 24, 0, 0, 0); }
        else if ((w[0] & 0xFF) >= 20) { ee_buffer_ = w[4]; sifKick(); }
        break;
    case 0x80000003u: {
        std::string arg = rdStr(kCmdBuffer + 24, std::min<std::uint32_t>(w[4] ? w[4] : 80, 80));
        std::string image;
        if (auto sp = arg.find(' '); sp != std::string::npos) image = arg.substr(sp + 1);
        pending_reboot_image_ = image;
        Timer t;
        t.kind = 3;
        t.due = host_.cycles() + kRebootDelayCycles;
        addTimer(t);
        break;
    }
    case 0x80000008u:
        if (w[8] == 0x8000000Cu) {
            for (auto& [id, t] : threads_)
                if (t.state == ThState::Waiting && t.wait == WaitKind::Host && t.wait_id == w[7]) { wake(id, 0); break; }
        } else if (auto c = rpc_clients_.find(w[7]); (w[8] == 0x80000009u || w[8] == 0x8000000Au) && c != rpc_clients_.end()) {
            const std::uint32_t client = w[7], gp = c->second.gp;
            rpc_clients_.erase(c);
            if (w[8] == 0x80000009u) { wr32(client + 36, w[9]); wr32(client + 20, w[10]); wr32(client + 24, w[11]); }
            wr32(client + 16, 0);
            for (auto& [id, t] : threads_)
                if (t.state == ThState::Waiting && t.wait == WaitKind::Host && t.wait_id == client) { wake(id, 0); break; }
            if (w[8] == 0x8000000Au && rd32(client + 28)) queueGuestHandler(rd32(client + 28), gp, {rd32(client + 32)});
        } else if (auto h = cmd_handlers_.find(cid); h != cmd_handlers_.end()) {
            queueGuestHandler(h->second.func, h->second.gp, {kCmdBuffer, h->second.data});
            intr_work_.push_back(step(StepKind::ArmSif1));
            rearm = false;
        }
        break;
    case 0x80000009u: {
        const std::uint32_t sid = w[8];
        std::uint32_t r[16] = {};
        r[5] = w[5]; r[7] = w[7]; r[8] = 0x80000009u;
        for (const auto& [sd, s] : servers_) if (s.sid == sid) { r[9] = sd; r[10] = s.buff; r[11] = s.cbuff; break; }
        emit(r[9] ? "bind" : "bind-miss", sid, r[9], r[10]);
        sifSendCmd(0x80000008u, r, 64, 0, 0, 0);
        break;
    }
    case 0x8000000Au: {
        RpcRequest q{w[13], w[8], w[9], w[10], w[11], w[12], w[7], w[5], w[6], w[4]};
        auto s = servers_.find(q.sd);
        if (s == servers_.end()) { note("SIF: call for an unknown server"); rpcSendEnd(q, 0, 0); break; }
        auto qi = queues_.find(s->second.qd);
        if (qi == queues_.end()) { note("SIF: server without queue"); break; }
        qi->second.pending.push_back(q);
        const std::uint32_t th = qi->second.thread;
        auto t = threads_.find(th);
        if (t != threads_.end()) {
            if (t->second.state == ThState::Waiting && t->second.wait == WaitKind::Sleep) wake(th, 0);
            else ++t->second.wakeups;
        }
        break;
    }
    case 0x8000000Cu: {
        std::uint32_t r[16] = {};
        r[5] = w[5]; r[7] = w[7]; r[8] = 0x8000000Cu;
        sifSendCmd(0x80000008u, r, 64, w[8], w[9], w[10]);
        break;
    }
    default:
        if (auto h = cmd_handlers_.find(cid); h != cmd_handlers_.end()) {
            queueGuestHandler(h->second.func, h->second.gp, {kCmdBuffer, h->second.data});
            intr_work_.push_back(step(StepKind::ArmSif1));
            rearm = false;
        } else if (!(cid & 0x80000000u) && user_cmd_table_ && cid < user_cmd_entries_ && rd32(user_cmd_table_ + cid * 8)) {
            queueGuestHandler(rd32(user_cmd_table_ + cid * 8), user_cmd_gp_, {kCmdBuffer, rd32(user_cmd_table_ + cid * 8 + 4)});
            intr_work_.push_back(step(StepKind::ArmSif1));
            rearm = false;
        } else {
            note("SIF: command " + std::to_string(cid) + " without handler");
        }
    }
    if (rearm) armSif1();
}

void IopKernel::registerLoaderServer(std::uint32_t sid, std::uint32_t sd, std::uint32_t buff, std::uint32_t prio) {
    const std::uint32_t qd = sd == kLoaderSd ? kLoaderQd : sd + 0x48;
    for (std::uint32_t i = 0; i < 17; ++i) wr32(sd + i * 4, 0);
    wr32(sd + 0, sid); wr32(sd + 8, buff); wr32(sd + 64, qd);
    RpcServer s; s.sd = sd; s.sid = sid; s.buff = buff; s.qd = qd; s.loader = true;
    servers_[sd] = s;
    const std::uint32_t th = kernelThread(prio, step(StepKind::RpcLoop, {qd}));
    queues_[qd] = RpcQueue{qd, th, {}};
}

void IopKernel::rpcLoopStep(std::uint32_t qd) {
    auto q = queues_.find(qd);
    if (q == queues_.end()) { threadExit(false); return; }
    Thread* t = cur();
    if (q->second.pending.empty()) {
        if (t && t->wakeups) { --t->wakeups; }
        blockCurrent(WaitKind::Sleep, 0, step(StepKind::RpcLoop, {qd}));
        return;
    }
    RpcRequest r = q->second.pending.front();
    q->second.pending.pop_front();
    rpcExec(r, step(StepKind::RpcLoop, {qd}));
}

void IopKernel::rpcExec(const RpcRequest& r, Step then) {
    auto s = servers_.find(r.sd);
    if (s == servers_.end()) { rpcSendEnd(r, 0, 0); run(then); return; }
    wr32(r.sd + 12, r.size); wr32(r.sd + 28, r.client); wr32(r.sd + 32, r.pkt); wr32(r.sd + 36, r.fno);
    wr32(r.sd + 40, r.receive); wr32(r.sd + 44, r.rsize); wr32(r.sd + 48, r.rmode); wr32(r.sd + 52, r.rid);
    const std::vector<std::uint32_t> fields{r.sd, r.fno, r.size, r.receive, r.rsize, r.rmode, r.client, r.pkt, r.rid, r.recid};
    if (s->second.loader) {
        loaderRequest(r, step(StepKind::RpcReply, fields, {}, std::move(then)));
        return;
    }
    const RpcServer srv = s->second;
    callGuest(srv.func, srv.gp, {r.fno, srv.buff, r.size}, step(StepKind::RpcGuestDone, fields, {}, std::move(then)));
}

std::int32_t IopKernel::loadEeProgram(const std::vector<std::uint8_t>& f, const std::string& section, std::uint32_t& entry, std::uint32_t& gp) {
    if (f.size() < 52 || le32(f.data()) != 0x464C457Fu || le16(&f[18]) != 8) return -201;
    const std::uint32_t phoff = le32(&f[28]), shoff = le32(&f[32]);
    const std::uint16_t phnum = le16(&f[44]), shnum = le16(&f[48]), shstrndx = le16(&f[50]);
    entry = le32(&f[24]);
    gp = 0;
    const auto put = [&](std::uint32_t addr, std::uint32_t off, std::uint32_t bytes) {
        if (!bytes) return true;
        if (off > f.size() || bytes > f.size() - off) return false;
        return host_.writeEeMemory(addr & 0x1FFFFFFFu, f.data() + off, bytes);
    };
    const auto sh = [&](std::uint32_t i) -> const std::uint8_t* {
        const std::uint64_t at = shoff + std::uint64_t(i) * 40u;
        return shoff && at + 40 <= f.size() ? &f[at] : nullptr;
    };
    const auto name = [&](std::uint32_t table, std::uint32_t off) -> std::string {
        const std::uint8_t* t = sh(table);
        if (!t) return {};
        const std::uint64_t at = std::uint64_t(le32(t + 16)) + off;
        if (at >= f.size()) return {};
        const char* s = reinterpret_cast<const char*>(&f[at]);
        return std::string(s, strnlen(s, f.size() - at));
    };
    bool placed = false;
    if (section == "all" || section.empty()) {
        for (std::uint32_t i = 0; i < phnum; ++i) {
            const std::uint64_t at = phoff + std::uint64_t(i) * 32u;
            if (at + 32 > f.size()) break;
            const std::uint8_t* ph = &f[at];
            if (le32(ph) != 1) continue;
            if (!put(le32(ph + 8), le32(ph + 4), le32(ph + 16))) return -201;
            placed = true;
        }
    } else {
        for (std::uint32_t i = 0; i < shnum; ++i) {
            const std::uint8_t* s = sh(i);
            if (!s || name(shstrndx, le32(s)) != section) continue;
            if (le32(s + 4) != 8 && !put(le32(s + 12), le32(s + 16), le32(s + 20))) return -201;
            placed = true;
        }
    }
    if (!placed) return -201;
    for (std::uint32_t i = 0; i < shnum && !gp; ++i) {
        const std::uint8_t* s = sh(i);
        if (!s || le32(s + 4) != 2) continue;
        const std::uint32_t off = le32(s + 16), size = le32(s + 20), strtab = le32(s + 24);
        for (std::uint64_t at = off; at + 16 <= std::uint64_t(off) + size && at + 16 <= f.size(); at += 16)
            if (name(strtab, le32(&f[at])) == "_gp") { gp = le32(&f[at + 4]); break; }
    }
    return 0;
}

std::optional<std::vector<std::uint8_t>> IopKernel::readModuleFile(const std::string& path) {
    std::string lower;
    for (char c : path) lower.push_back(static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c));
    if (lower.rfind("cdrom0:", 0) == 0 || lower.rfind("cdrom:", 0) == 0) return host_.readDiscFile(path);
    return std::nullopt;
}

std::int32_t IopKernel::loadModule(const std::vector<std::uint8_t>& f, const std::string& path, Module& out, std::uint32_t at, bool high) {
    if (f.size() < 52 || le32(f.data()) != 0x464C457Fu) return -201;
    const std::uint16_t type = le16(&f[16]);
    if (type != 0xFF80 && type != 0xFF81) { note("loader: not a relocatable IOP module: " + path); return -201; }
    const std::uint32_t phoff = le32(&f[28]), shoff = le32(&f[32]);
    const std::uint16_t phnum = le16(&f[44]), shnum = le16(&f[48]);
    std::uint32_t iopmod = 0, load_off = 0, load_vaddr = 0, filesz = 0, memsz = 0;
    for (std::uint16_t i = 0; i < phnum; ++i) {
        if (phoff + i * 32u + 32u > f.size()) return -201;
        const std::uint8_t* ph = &f[phoff + i * 32u];
        if (le32(ph) == 0x70000080u) iopmod = le32(ph + 4);
        else if (le32(ph) == 1 && !memsz) { load_off = le32(ph + 4); load_vaddr = le32(ph + 8); filesz = le32(ph + 16); memsz = le32(ph + 20); }
    }
    if (!iopmod || iopmod + 26 > f.size() || !memsz || load_off + filesz > f.size()) return -201;
    const std::uint32_t entry = le32(&f[iopmod + 4]), gp = le32(&f[iopmod + 8]);
    const std::uint32_t text_size = le32(&f[iopmod + 12]), data_size = le32(&f[iopmod + 16]), bss_size = le32(&f[iopmod + 20]);
    const std::uint16_t version = le16(&f[iopmod + 24]);
    const std::string name(reinterpret_cast<const char*>(&f[iopmod + 26]), strnlen(reinterpret_cast<const char*>(&f[iopmod + 26]), f.size() - iopmod - 26));
    const std::uint32_t total = std::max(load_vaddr + memsz, text_size + data_size + bss_size);
    const std::uint32_t base = at ? alloc(2, total, at) : alloc(high ? 1 : 0, total);
    if (!base) return -400;
    std::memset(host_.ram() + base, 0, total);
    std::memcpy(host_.ram() + base + load_vaddr, &f[load_off], filesz);
    for (std::uint16_t s = 0; s < shnum; ++s) {
        if (shoff + s * 40u + 40u > f.size()) break;
        const std::uint8_t* sh = &f[shoff + s * 40u];
        if (le32(sh + 4) != 9) continue;
        const std::uint32_t off = le32(sh + 16), size = le32(sh + 20);
        if (off + size > f.size()) continue;
        std::vector<std::uint32_t> pending_hi;
        for (std::uint32_t r = 0; r + 8 <= size; r += 8) {
            const std::uint32_t at = base + le32(&f[off + r]);
            const std::uint32_t rtype = le32(&f[off + r + 4]) & 0xFF;
            if (at + 4 > base + total) continue;
            std::uint32_t word = rd32(at);
            switch (rtype) {
            case 0: break;
            case 2: wr32(at, word + base); break;
            case 4: wr32(at, (word & 0xFC000000u) | ((((word & 0x03FFFFFFu) << 2) + base) >> 2 & 0x03FFFFFFu)); break;
            case 5: pending_hi.push_back(at); break;
            case 6: {
                const std::int32_t lo = static_cast<std::int16_t>(word & 0xFFFF);
                for (std::uint32_t h : pending_hi) {
                    const std::uint32_t hw = rd32(h);
                    const std::uint32_t v = ((hw & 0xFFFF) << 16) + static_cast<std::uint32_t>(lo) + base;
                    wr32(h, (hw & 0xFFFF0000u) | (((v + 0x8000u) >> 16) & 0xFFFF));
                }
                pending_hi.clear();
                wr32(at, (word & 0xFFFF0000u) | ((static_cast<std::uint32_t>(lo) + base) & 0xFFFF));
                break;
            }
            case 250: {
                const std::uint32_t addend = r + 16 <= size ? le32(&f[off + r + 8]) : 0;
                const std::uint32_t v = ((base + addend + 0x8000u) >> 16) & 0xFFFF;
                std::uint32_t p = at;
                for (int guard = 0; guard < 4096; ++guard) {
                    const std::uint32_t pw = rd32(p);
                    const std::int32_t next = static_cast<std::int16_t>(pw & 0xFFFF) * 4;
                    wr32(p, (pw & 0xFFFF0000u) | v);
                    if (!next) break;
                    p = static_cast<std::uint32_t>(static_cast<std::int32_t>(p) + next);
                }
                r += 8;
                break;
            }
            default: note("loader: relocation type " + std::to_string(rtype) + " in " + path);
            }
        }
        for (std::uint32_t h : pending_hi) {
            const std::uint32_t hw = rd32(h);
            const std::uint32_t v = ((hw & 0xFFFF) << 16) + base;
            wr32(h, (hw & 0xFFFF0000u) | (((v + 0x8000u) >> 16) & 0xFFFF));
        }
    }
    std::string missing;
    if (!linkImports(base, std::max(text_size, filesz), missing)) {
        note("loader: " + path + " imports an unknown library " + missing);
        freeBlock(base);
        return -200;
    }
    host_.codeWritten(base, total);
    out.base = base; out.bytes = total; out.entry = base + entry; out.gp = base + gp; out.text_size = text_size;
    out.version = version; out.name = name; out.path = path;
    out.id = next_module_id_++;
    modules_.push_back(out);
    return static_cast<std::int32_t>(out.id);
}

bool IopKernel::linkImports(std::uint32_t text, std::uint32_t bytes, std::string& missing) {
    struct Patch { std::uint32_t at, w0; };
    std::vector<Patch> patches;
    for (std::uint32_t a = text; a + 28 <= text + bytes; a += 4) {
        if (rd32(a) != 0x41E00000u || rd32(a + 4) != 0) continue;
        std::string lib;
        for (std::uint32_t i = 0; i < 8; ++i) { const char c = static_cast<char>(rd8(a + 12 + i)); if (!c) break; lib.push_back(c); }
        std::uint32_t s = a + 20;
        bool is_table = true;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> stubs;
        for (; s + 8 <= text + bytes; s += 8) {
            const std::uint32_t w0 = rd32(s), w1 = rd32(s + 4);
            if (!w0 && !w1) break;
            if (w0 != 0x03E00008u || (w1 >> 16) != 0x2400u) { is_table = false; break; }
            stubs.push_back({s, w1 & 0xFFFF});
        }
        if (!is_table || stubs.empty()) continue;
        const bool resident = std::any_of(iopResidentLibraries().begin(), iopResidentLibraries().end(), [&](const IopResidentLibrary& r) { return lib == r.guest_import_key; });
        const Library* guest = nullptr;
        for (const auto& l : libraries_) if (l.name == lib) guest = &l;
        for (const auto& [stub, ord] : stubs) {
            if (resident) patches.push_back({stub, iopTrapInstruction(static_cast<std::uint32_t>(IopTrap::ServiceBase) + serviceFor(lib, ord))});
            else if (guest && ord < guest->funcs.size()) patches.push_back({stub, 0x08000000u | ((guest->funcs[ord] >> 2) & 0x03FFFFFFu)});
            else { missing = lib + "#" + std::to_string(ord); return false; }
        }
        a = s;
    }
    for (const auto& p : patches) { wr32(p.at, p.w0); wr32(p.at + 4, 0); }
    return true;
}

std::int32_t IopKernel::registerLibrary(std::uint32_t table) {
    if (rd32(table) != 0x41C00000u) return -202;
    Library l;
    l.table = table;
    l.version = static_cast<std::uint16_t>(rd32(table + 8) & 0xFFFF);
    for (std::uint32_t i = 0; i < 8; ++i) { const char c = static_cast<char>(rd8(table + 12 + i)); if (!c) break; l.name.push_back(c); }
    for (std::uint32_t p = table + 20, n = 0; n < 512; p += 4, ++n) { const std::uint32_t f = rd32(p); if (!f) break; l.funcs.push_back(f); }
    for (const auto& x : libraries_) if (x.name == l.name) return -200;
    emit("library", static_cast<std::uint32_t>(l.funcs.size()), l.version, 0, l.name);
    libraries_.push_back(l);
    return 0;
}

void IopKernel::loadStart(const std::vector<std::uint8_t>& file, const std::string& path, const std::vector<std::string>& args, Step then) {
    Module m;
    const std::int32_t r = loadModule(file, path, m);
    if (r < 0) { emit("module-error", static_cast<std::uint32_t>(r), 0, 0, path); run(then, static_cast<std::uint32_t>(r), 0); return; }
    std::vector<std::string> argv{path};
    argv.insert(argv.end(), args.begin(), args.end());
    std::uint32_t need = static_cast<std::uint32_t>(argv.size() + 1) * 4;
    for (const auto& a : argv) need += static_cast<std::uint32_t>(a.size()) + 1;
    const std::uint32_t id = m.id;
    callGuest(m.entry, m.gp, {static_cast<std::uint32_t>(argv.size()), 0}, step(StepKind::LoadStarted, {id}, path, std::move(then)), need + 16, [this, argv](std::uint32_t area, std::vector<std::uint32_t>& a) {
        const std::uint32_t vec = area;
        std::uint32_t str = area + static_cast<std::uint32_t>(argv.size() + 1) * 4;
        for (std::size_t i = 0; i < argv.size(); ++i) {
            wr32(vec + static_cast<std::uint32_t>(i) * 4, str);
            wrBytes(str, argv[i].c_str(), argv[i].size() + 1);
            str += static_cast<std::uint32_t>(argv[i].size()) + 1;
        }
        wr32(vec + static_cast<std::uint32_t>(argv.size()) * 4, 0);
        a[1] = vec;
    });
}

void IopKernel::bootStep(std::size_t index, bool publish_boot_end) {
    if (index < boot_files_.size()) {
        loadStart(boot_files_[index], boot_names_[index], {},
                  step(StepKind::BootNext, {static_cast<std::uint32_t>(index), publish_boot_end ? 1u : 0u}));
        return;
    }
    std::vector<std::size_t> order(post_boot_.size());
    for (std::size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [this](std::size_t a, std::size_t b) { return post_boot_[a].first < post_boot_[b].first; });
    std::vector<std::uint32_t> words;
    for (std::size_t i : order) words.push_back(static_cast<std::uint32_t>(i));
    postBootStep(std::move(words), 0, publish_boot_end);
}

void IopKernel::postBootStep(std::vector<std::uint32_t> order, std::size_t index, bool publish_boot_end) {
    if (index >= order.size()) {
        if (publish_boot_end && !(host_.hwRead32(kSifSmflag) & kSifBootEnd)) host_.hwWrite32(kSifSmflag, kSifBootEnd);
        emit("boot-end", static_cast<std::uint32_t>(modules_.size()));
        boot_files_.clear();
        boot_names_.clear();
        threadExit(false);
        return;
    }
    const std::uint32_t at = order[index];
    const std::uint32_t func = post_boot_[at].second, gp = post_boot_gp_[at].second;
    order.insert(order.begin(), {static_cast<std::uint32_t>(index), publish_boot_end ? 1u : 0u});
    callGuest(func, gp, {0}, step(StepKind::PostBoot, std::move(order)));
}

IopKernel::Step IopKernel::step(StepKind kind, std::vector<std::uint32_t> v, std::string text, Step next) {
    Step s;
    s.kind = kind;
    s.v = std::move(v);
    s.text = std::move(text);
    if (next) s.next.push_back(std::move(next));
    return s;
}

void IopKernel::run(const Step& s, std::uint32_t a, std::uint32_t b) {
    const auto then = [this, &s](std::uint32_t x, std::uint32_t y) { if (!s.next.empty()) run(s.next.front(), x, y); };
    const auto request = [&s]() {
        RpcRequest r;
        r.sd = s.v[0]; r.fno = s.v[1]; r.size = s.v[2]; r.receive = s.v[3]; r.rsize = s.v[4];
        r.rmode = s.v[5]; r.client = s.v[6]; r.pkt = s.v[7]; r.rid = s.v[8]; r.recid = s.v[9];
        return r;
    };
    switch (s.kind) {
    case StepKind::None:
    case StepKind::Count:
        return;
    case StepKind::RpcLoop:
        rpcLoopStep(s.v[0]);
        return;
    case StepKind::ServiceReturn:
        serviceReturn(!s.v.empty() && s.v[0] == kStatusOnly && static_cast<std::int32_t>(a) > 0 ? 0 : a);
        return;
    case StepKind::ServiceReturnZero:
        serviceReturn(0);
        return;
    case StepKind::IoOpenDone: {
        const std::uint32_t fd = s.v[0];
        if (static_cast<std::int32_t>(a) < 0) { files_[fd].used = false; serviceReturn(a); }
        else serviceReturn(fd);
        return;
    }
    case StepKind::IoOpDone: {
        const std::uint32_t op = s.v[0], fd = s.v[1];
        if (op == 4 || op == 13) files_[fd].used = false;
        serviceReturn(a);
        return;
    }
    case StepKind::ModuleStarted: {
        const std::uint32_t id = s.v[0], res_ptr = s.v[1], base = s.v[2];
        if (res_ptr) wr32(res_ptr, a & 3);
        emit("module", id, a & 3, base, s.text);
        serviceReturn(id);
        return;
    }
    case StepKind::LoadStarted: {
        const std::uint32_t id = s.v[0], res = a & 3;
        std::string name;
        std::uint32_t base = 0;
        for (auto it = modules_.begin(); it != modules_.end(); ++it) {
            if (it->id != id) continue;
            name = it->name;
            base = it->base;
            if (res == 1) { freeBlock(it->base); modules_.erase(it); }
            break;
        }
        emit("module", id, res, base, name + " " + s.text);
        then(id, res);
        return;
    }
    case StepKind::ModuleStopped: {
        const std::uint32_t id = s.v[0];
        emit("module-stop", id, a & 3, 0, s.text);
        wr32(kLoaderBuff, id);
        wr32(kLoaderBuff + 4, a & 3);
        then(kLoaderBuff, 8);
        return;
    }
    case StepKind::PostBoot:
        postBootStep(std::vector<std::uint32_t>(s.v.begin() + 2, s.v.end()), s.v[0] + 1u, s.v[1] != 0);
        return;
    case StepKind::RpcGuestDone: {
        const RpcRequest r = request();
        rpcSendEnd(r, a, r.rsize);
        then(0, 0);
        return;
    }
    case StepKind::RpcReply: {
        const RpcRequest r = request();
        rpcSendEnd(r, a, std::min(b, r.rsize));
        then(0, 0);
        return;
    }
    case StepKind::IntrDone: {
        const std::uint32_t irq = s.v[0];
        if (!a && intr_.count(irq) && irq != 0 && irq != 3 && irq != 11 && irq != kKernelCounterLine) enableIrq(irq, false);
        return;
    }
    case StepKind::VblankDone: {
        if (a) return;
        const std::uint32_t edge = s.v[0], func = s.v[1];
        auto& v = vblank_handlers_;
        v.erase(std::remove_if(v.begin(), v.end(), [edge, func](const VblankHandler& x) { return x.edge == edge && x.func == func; }), v.end());
        return;
    }
    case StepKind::TimerDone: {
        const std::uint32_t id = s.v[0], kind = s.v[1];
        if (timer_log_ < 6) { ++timer_log_; emit("timer", kind, a, id); }
        for (auto& x : timers_) {
            if (x.id != id) continue;
            std::uint32_t next = kind == 1 ? a : (a ? a : 0);
            if (!next) { removeTimer(id); return; }
            if (kind == 2)
                for (const auto& h : hard_timers_)
                    if (h.allocated && h.func == x.func && h.arg == x.arg) { next *= std::max(h.soft, 1u); break; }
            x.interval = next;
            x.due = host_.cycles() + next;
            return;
        }
        return;
    }
    case StepKind::LoaderReply:
        wr32(kLoaderBuff, a);
        wr32(kLoaderBuff + 4, b);
        then(kLoaderBuff, 8);
        return;
    case StepKind::BootNext:
        bootStep(s.v[0] + 1u, s.v[1] != 0);
        return;
    case StepKind::ModLoadReply:
        if (s.v[0] && static_cast<std::int32_t>(a) > 0) wr32(s.v[0], b);
        serviceReturn(a);
        return;
    case StepKind::BootThread:
        bootStep(0, s.v[0] != 0);
        return;
    case StepKind::Sif0Done:
        sif0Done();
        return;
    case StepKind::Sif1Received:
        sif1Received();
        return;
    case StepKind::ProcessTimers:
        processTimers(true);
        return;
    case StepKind::ArmSif1:
        armSif1();
        return;
    case StepKind::GuestHandler:
        host_.setGpr(29, kIntrStackTop - 0x40);
        host_.setGpr(28, s.v[1]);
        for (std::size_t i = 0; i < 4; ++i) host_.setGpr(4 + static_cast<unsigned>(i), i + 2 < s.v.size() ? s.v[i + 2] : 0);
        host_.setGpr(31, kStubReturn);
        host_.setPc(s.v[0]);
        host_.setStatus(kHandlerStatus);
        intr_guest_then_ = s.next.empty() ? Step{} : s.next.front();
        intr_guest_active_ = true;
        return;
    }
}

namespace {

constexpr std::uint32_t kIopStateVersion = 1;
constexpr std::size_t kMaxItems = 1u << 16;
constexpr std::size_t kMaxStepDepth = 16;

void writeStep(StateWriter& w, const IopStep& s) {
    w.u8(static_cast<std::uint8_t>(s.kind));
    w.count(s.v.size());
    for (std::uint32_t x : s.v) w.u32(x);
    w.text(s.text);
    w.count(s.next.size());
    for (const IopStep& n : s.next) writeStep(w, n);
}

std::size_t stepWords(IopStepKind kind) {
    switch (kind) {
    case IopStepKind::RpcLoop: case IopStepKind::IoOpenDone: case IopStepKind::IntrDone: case IopStepKind::LoadStarted:
    case IopStepKind::ModuleStopped: case IopStepKind::ModLoadReply: case IopStepKind::BootThread:
        return 1;
    case IopStepKind::IoOpDone: case IopStepKind::VblankDone: case IopStepKind::TimerDone: case IopStepKind::BootNext:
    case IopStepKind::PostBoot: case IopStepKind::GuestHandler:
        return 2;
    case IopStepKind::ModuleStarted:
        return 3;
    case IopStepKind::RpcGuestDone: case IopStepKind::RpcReply:
        return 10;
    default:
        return 0;
    }
}

IopStep readStep(StateReader& r, std::size_t depth = 0) {
    IopStep s;
    const std::uint8_t kind = r.u8();
    if (kind >= static_cast<std::uint8_t>(IopStepKind::Count) || depth > kMaxStepDepth) { r.fail("unknown IOP kernel step"); return s; }
    s.kind = static_cast<IopStepKind>(kind);
    s.v.resize(r.count(kMaxItems));
    for (auto& x : s.v) x = r.u32();
    s.text = r.text();
    const std::size_t next = r.count(1);
    if (next) s.next.push_back(readStep(r, depth + 1));
    if (r.ok() && s.v.size() < stepWords(s.kind)) r.fail("IOP kernel step without its values");
    return s;
}

void writeRequest(StateWriter& w, const IopKernel::RpcRequest& q) {
    for (std::uint32_t x : {q.sd, q.fno, q.size, q.receive, q.rsize, q.rmode, q.client, q.pkt, q.rid, q.recid}) w.u32(x);
}
IopKernel::RpcRequest readRequest(StateReader& r) {
    IopKernel::RpcRequest q;
    for (std::uint32_t* x : {&q.sd, &q.fno, &q.size, &q.receive, &q.rsize, &q.rmode, &q.client, &q.pkt, &q.rid, &q.recid}) *x = r.u32();
    return q;
}

template <typename C> void writeWords(StateWriter& w, const C& c) {
    w.count(c.size());
    for (std::uint32_t x : c) w.u32(x);
}
template <typename C> void readWords(StateReader& r, C& c) {
    c.clear();
    const std::size_t n = r.count(kMaxItems);
    for (std::size_t i = 0; i < n; ++i) c.push_back(r.u32());
}

}

void IopKernel::saveState(StateWriter& w) const {
    w.u32(kIopStateVersion);
    w.text(config_.first_boot_image);
    w.flag(halted_);
    w.text(halt_message_);
    w.u64(diag_calls_);
    w.u32(timer_log_);
    w.u32(evf_irq_thread_logged_);
    w.u32(boot_count_);
    w.text(current_image_);
    w.count(stub_tables_.size());
    for (const auto& [name, table] : stub_tables_) { w.text(name); w.u32(table); }
    w.u32(stub_table_next_);
    writeWords(w, first_call_done_);

    w.count(blocks_.size());
    for (const Block& b : blocks_) { w.u32(b.addr); w.u32(b.size); }

    w.count(threads_.size());
    for (const auto& [id, t] : threads_) {
        for (std::uint32_t x : {t.id, t.attr, t.option, t.entry, t.stack, t.stack_size, t.gp, t.init_prio, t.prio, t.wakeups, t.start_arg})
            w.u32(x);
        w.u8(static_cast<std::uint8_t>(t.state));
        w.u8(static_cast<std::uint8_t>(t.wait));
        for (std::uint32_t x : {t.wait_id, t.evf_bits, t.evf_mode, t.evf_res}) w.u32(x);
        w.flag(t.has_context);
        w.flag(t.pending_v0.has_value());
        w.u32(t.pending_v0.value_or(0));
        writeStep(w, t.host_resume);
        writeStep(w, t.host_entry);
        w.count(t.conts.size());
        for (const Cont& c : t.conts) { writeStep(w, c.fn); w.u32(c.slot); }
    }
    for (const auto& q : ready_) writeWords(w, q);
    w.u32(current_);
    w.u32(next_thread_id_);
    w.flag(in_interrupt_);
    w.u32(next_slot_);
    w.count(semas_.size());
    for (const auto& [id, x] : semas_) {
        for (std::uint32_t v : {id, x.attr, x.option, x.count, x.max, x.init}) w.u32(v);
        writeWords(w, x.waiters);
    }
    w.count(evfs_.size());
    for (const auto& [id, x] : evfs_) {
        for (std::uint32_t v : {id, x.attr, x.option, x.bits, x.init}) w.u32(v);
        writeWords(w, x.waiters);
    }
    w.count(mailboxes_.size());
    for (const auto& [id, x] : mailboxes_) {
        for (std::uint32_t v : {id, x.attr, x.option}) w.u32(v);
        writeWords(w, x.messages);
        writeWords(w, x.waiters);
    }
    w.u32(next_sync_id_);

    w.count(intr_.size());
    for (const auto& [irq, h] : intr_) for (std::uint32_t v : {irq, h.func, h.arg, h.gp, h.mode}) w.u32(v);
    w.count(intr_work_.size());
    for (const Step& s : intr_work_) writeStep(w, s);
    w.count(vblank_handlers_.size());
    for (const auto& h : vblank_handlers_) for (std::uint32_t v : {h.edge, h.prio, h.func, h.arg, h.gp}) w.u32(v);
    writeWords(w, vblank_waiters_[0]);
    writeWords(w, vblank_waiters_[1]);
    w.count(timers_.size());
    for (const Timer& t : timers_) {
        w.u32(t.id);
        w.u64(t.due);
        for (std::uint32_t v : {t.interval, t.func, t.arg, t.gp, t.thread, static_cast<std::uint32_t>(t.kind)}) w.u32(v);
    }
    w.text(pending_reboot_image_);
    w.u32(next_timer_id_);
    for (const HardTimer& h : hard_timers_) {
        for (std::uint32_t v : {h.id, h.counter, h.compare, h.func, h.arg, h.gp, h.soft}) w.u32(v);
        w.flag(h.allocated);
    }

    w.count(libraries_.size());
    for (const Library& l : libraries_) { w.text(l.name); w.u16(l.version); w.u32(l.table); writeWords(w, l.funcs); }
    w.count(modules_.size());
    for (const Module& m : modules_) {
        for (std::uint32_t v : {m.id, m.base, m.bytes, m.entry, m.gp, m.text_size}) w.u32(v);
        w.u16(m.version);
        w.text(m.name);
        w.text(m.path);
    }
    w.u32(next_module_id_);
    w.count(post_boot_.size());
    for (std::size_t i = 0; i < post_boot_.size(); ++i) {
        w.u32(post_boot_[i].first); w.u32(post_boot_[i].second);
        w.u32(post_boot_gp_[i].first); w.u32(post_boot_gp_[i].second);
    }
    w.count(boot_files_.size());
    for (std::size_t i = 0; i < boot_files_.size(); ++i) { w.text(boot_names_[i]); w.bytes(boot_files_[i]); }
    w.count(services_.size());
    for (const Service& s : services_) { w.text(s.lib); w.u32(s.ordinal); }
    w.count(unknown_logged_.size());
    for (const auto& [index, n] : unknown_logged_) { w.u32(index); w.u32(n); }

    w.u32(ee_buffer_);
    for (std::uint32_t v : sregs_) w.u32(v);
    w.count(sif_out_.size());
    for (const SifOut& o : sif_out_) {
        w.count(o.tags.size());
        for (const auto& t : o.tags) for (std::uint32_t v : t) w.u32(v);
        for (std::uint32_t v : {o.id, o.cb, o.cb_arg, o.cb_gp}) w.u32(v);
    }
    w.flag(sif0_busy_);
    for (std::uint32_t v : {sif_next_id_, sif_done_id_, packet_ring_, other_data_calls_}) w.u32(v);
    w.count(cmd_handlers_.size());
    for (const auto& [cid, h] : cmd_handlers_) for (std::uint32_t v : {cid, h.func, h.data, h.gp}) w.u32(v);
    for (std::uint32_t v : {user_cmd_table_, user_cmd_entries_, user_cmd_gp_}) w.u32(v);
    w.count(rpc_clients_.size());
    for (const auto& [client, c] : rpc_clients_) for (std::uint32_t v : {client, c.command, c.gp}) w.u32(v);
    w.u32(client_rpc_id_);
    w.count(servers_.size());
    for (const auto& [sd, x] : servers_) {
        for (std::uint32_t v : {sd, x.sid, x.func, x.buff, x.cfunc, x.cbuff, x.qd, x.gp}) w.u32(v);
        w.flag(x.loader);
    }
    w.count(queues_.size());
    for (const auto& [qd, q] : queues_) {
        w.u32(qd); w.u32(q.thread);
        w.count(q.pending.size());
        for (const RpcRequest& r : q.pending) writeRequest(w, r);
    }
    w.count(taken_requests_.size());
    for (const auto& [sd, r] : taken_requests_) { w.u32(sd); writeRequest(w, r); }
    for (std::uint32_t v : dma_dir_) w.u32(v);

    w.count(devices_.size());
    for (const Device& d : devices_) { w.text(d.name); w.u32(d.dev); w.u32(d.ops); w.u32(d.gp); }
    for (const File& f : files_) { w.u32(f.dev_index); w.u32(f.file_struct); w.flag(f.used); }
    w.count(heaps_.size());
    for (const auto& [base, h] : heaps_) {
        w.u32(base); w.u32(h.base); w.u32(h.size);
        w.count(h.used.size());
        for (const auto& [at, n] : h.used) { w.u32(at); w.u32(n); }
    }
    w.u32(loader_requests_);

    w.flag(intr_guest_active_);
    writeStep(w, intr_guest_then_);
    w.flag(intr_return_delayed_);
    w.u32(intr_extra_cycles_);
    w.flag(bootend_signalled_);
    w.u32(kernel_timer_due_irq_);
}

bool IopKernel::loadState(StateReader& r) {
    if (r.u32() != kIopStateVersion) { r.fail("IOP kernel state from another version"); return false; }
    config_.first_boot_image = r.text();
    halted_ = r.flag();
    halt_message_ = r.text();
    diag_calls_ = r.u64();
    timer_log_ = r.u32();
    evf_irq_thread_logged_ = r.u32();
    boot_count_ = r.u32();
    current_image_ = r.text();
    stub_tables_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n; ++i) { std::string name = r.text(); stub_tables_[name] = r.u32(); }
    stub_table_next_ = r.u32();
    first_call_done_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n; ++i) first_call_done_.insert(r.u32());

    blocks_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n; ++i) { Block b; b.addr = r.u32(); b.size = r.u32(); blocks_.push_back(b); }

    threads_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        Thread t;
        for (std::uint32_t* x : {&t.id, &t.attr, &t.option, &t.entry, &t.stack, &t.stack_size, &t.gp, &t.init_prio, &t.prio, &t.wakeups, &t.start_arg})
            *x = r.u32();
        const std::uint8_t state = r.u8(), wait = r.u8();
        if (state > static_cast<std::uint8_t>(ThState::Waiting) || wait > static_cast<std::uint8_t>(WaitKind::Host)) r.fail("bad IOP thread state");
        t.state = static_cast<ThState>(state);
        t.wait = static_cast<WaitKind>(wait);
        for (std::uint32_t* x : {&t.wait_id, &t.evf_bits, &t.evf_mode, &t.evf_res}) *x = r.u32();
        t.has_context = r.flag();
        const bool pending = r.flag();
        const std::uint32_t v0 = r.u32();
        if (pending) t.pending_v0 = v0;
        t.host_resume = readStep(r);
        t.host_entry = readStep(r);
        for (std::size_t c = 0, cn = r.count(kMaxItems); c < cn && r.ok(); ++c) {
            Cont k;
            k.fn = readStep(r);
            k.slot = r.u32();
            t.conts.push_back(std::move(k));
        }
        threads_[t.id] = std::move(t);
    }
    for (auto& q : ready_) readWords(r, q);
    ready_bits_ = {};
    for (std::uint32_t p = 0; p < 128; ++p)
        if (!ready_[p].empty()) ready_bits_[p >> 6] |= std::uint64_t(1) << (p & 63);
    current_ = r.u32();
    next_thread_id_ = r.u32();
    in_interrupt_ = r.flag();
    next_slot_ = r.u32();
    semas_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        const std::uint32_t id = r.u32();
        Sema& x = semas_[id];
        for (std::uint32_t* v : {&x.attr, &x.option, &x.count, &x.max, &x.init}) *v = r.u32();
        readWords(r, x.waiters);
    }
    evfs_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        const std::uint32_t id = r.u32();
        EventFlag& x = evfs_[id];
        for (std::uint32_t* v : {&x.attr, &x.option, &x.bits, &x.init}) *v = r.u32();
        readWords(r, x.waiters);
    }
    mailboxes_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        const std::uint32_t id = r.u32();
        Mailbox& x = mailboxes_[id];
        x.attr = r.u32();
        x.option = r.u32();
        readWords(r, x.messages);
        readWords(r, x.waiters);
    }
    next_sync_id_ = r.u32();

    intr_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        const std::uint32_t irq = r.u32();
        IntrHandler& h = intr_[irq];
        for (std::uint32_t* v : {&h.func, &h.arg, &h.gp, &h.mode}) *v = r.u32();
    }
    intr_work_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) intr_work_.push_back(readStep(r));
    vblank_handlers_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        VblankHandler h;
        for (std::uint32_t* v : {&h.edge, &h.prio, &h.func, &h.arg, &h.gp}) *v = r.u32();
        vblank_handlers_.push_back(h);
    }
    readWords(r, vblank_waiters_[0]);
    readWords(r, vblank_waiters_[1]);
    timers_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        Timer t;
        t.id = r.u32();
        t.due = r.u64();
        std::uint32_t kind = 0;
        for (std::uint32_t* v : {&t.interval, &t.func, &t.arg, &t.gp, &t.thread, &kind}) *v = r.u32();
        if (kind > 3) r.fail("bad IOP timer kind");
        t.kind = static_cast<int>(kind);
        timers_.push_back(t);
    }
    pending_reboot_image_ = r.text();
    next_timer_id_ = r.u32();
    for (HardTimer& h : hard_timers_) {
        for (std::uint32_t* v : {&h.id, &h.counter, &h.compare, &h.func, &h.arg, &h.gp, &h.soft}) *v = r.u32();
        h.allocated = r.flag();
    }

    libraries_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        Library l;
        l.name = r.text();
        l.version = r.u16();
        l.table = r.u32();
        readWords(r, l.funcs);
        libraries_.push_back(std::move(l));
    }
    modules_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        Module m;
        for (std::uint32_t* v : {&m.id, &m.base, &m.bytes, &m.entry, &m.gp, &m.text_size}) *v = r.u32();
        m.version = r.u16();
        m.name = r.text();
        m.path = r.text();
        modules_.push_back(std::move(m));
    }
    next_module_id_ = r.u32();
    post_boot_.clear();
    post_boot_gp_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        const std::uint32_t a = r.u32(), b = r.u32(), c = r.u32(), d = r.u32();
        post_boot_.push_back({a, b});
        post_boot_gp_.push_back({c, d});
    }
    boot_files_.clear();
    boot_names_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        boot_names_.push_back(r.text());
        boot_files_.push_back(r.bytes(kIopRamBytes));
    }
    std::map<std::pair<std::string, std::uint32_t>, void (*)(IopKernel&)> known;
    for (const Service& s : services_) known[{s.lib, s.ordinal}] = s.fn;
    services_.clear();
    service_index_.clear();
    for (std::size_t i = 0, n = r.count(0xF00); i < n && r.ok(); ++i) {
        Service s;
        s.lib = r.text(64);
        s.ordinal = r.u32();
        const auto found = known.find({s.lib, s.ordinal});
        s.fn = found == known.end() ? nullptr : found->second;
        service_index_[{s.lib, s.ordinal}] = static_cast<std::uint32_t>(services_.size());
        services_.push_back(std::move(s));
    }
    service_calls_.clear();
    unknown_logged_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) { const std::uint32_t index = r.u32(); unknown_logged_[index] = r.u32(); }

    ee_buffer_ = r.u32();
    for (std::uint32_t& v : sregs_) v = r.u32();
    sif_out_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        SifOut o;
        for (std::size_t t = 0, tn = r.count(64); t < tn && r.ok(); ++t) {
            std::array<std::uint32_t, 4> tag{};
            for (std::uint32_t& v : tag) v = r.u32();
            o.tags.push_back(tag);
        }
        for (std::uint32_t* v : {&o.id, &o.cb, &o.cb_arg, &o.cb_gp}) *v = r.u32();
        sif_out_.push_back(std::move(o));
    }
    sif0_busy_ = r.flag();
    for (std::uint32_t* v : {&sif_next_id_, &sif_done_id_, &packet_ring_, &other_data_calls_}) *v = r.u32();
    cmd_handlers_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        const std::uint32_t cid = r.u32();
        CmdHandler& h = cmd_handlers_[cid];
        for (std::uint32_t* v : {&h.func, &h.data, &h.gp}) *v = r.u32();
    }
    for (std::uint32_t* v : {&user_cmd_table_, &user_cmd_entries_, &user_cmd_gp_}) *v = r.u32();
    rpc_clients_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        const std::uint32_t client = r.u32();
        ClientRequest& c = rpc_clients_[client];
        c.command = r.u32();
        c.gp = r.u32();
    }
    client_rpc_id_ = r.u32();
    servers_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        RpcServer x;
        for (std::uint32_t* v : {&x.sd, &x.sid, &x.func, &x.buff, &x.cfunc, &x.cbuff, &x.qd, &x.gp}) *v = r.u32();
        x.loader = r.flag();
        servers_[x.sd] = x;
    }
    queues_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        RpcQueue q;
        q.qd = r.u32();
        q.thread = r.u32();
        for (std::size_t p = 0, pn = r.count(kMaxItems); p < pn && r.ok(); ++p) q.pending.push_back(readRequest(r));
        queues_[q.qd] = std::move(q);
    }
    taken_requests_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) { const std::uint32_t sd = r.u32(); taken_requests_[sd] = readRequest(r); }
    for (std::uint32_t& v : dma_dir_) v = r.u32();

    devices_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        Device d;
        d.name = r.text();
        for (std::uint32_t* v : {&d.dev, &d.ops, &d.gp}) *v = r.u32();
        devices_.push_back(std::move(d));
    }
    for (File& f : files_) {
        f.dev_index = r.u32();
        f.file_struct = r.u32();
        f.used = r.flag();
        if (f.used && f.dev_index >= devices_.size()) r.fail("IOP file on an unknown device");
    }
    heaps_.clear();
    for (std::size_t i = 0, n = r.count(kMaxItems); i < n && r.ok(); ++i) {
        const std::uint32_t key = r.u32();
        Heap& h = heaps_[key];
        h.base = r.u32();
        h.size = r.u32();
        for (std::size_t u = 0, un = r.count(kMaxItems); u < un && r.ok(); ++u) { const std::uint32_t at = r.u32(); h.used[at] = r.u32(); }
    }
    loader_requests_ = r.u32();

    intr_guest_active_ = r.flag();
    intr_guest_then_ = readStep(r);
    intr_return_delayed_ = r.flag();
    intr_extra_cycles_ = r.u32();
    bootend_signalled_ = r.flag();
    kernel_timer_due_irq_ = r.u32();

    if (r.ok()) {
        const auto valid = [this](const Step& s) {
            for (const Step* p = &s; p; p = p->next.empty() ? nullptr : &p->next.front()) {
                if ((p->kind == StepKind::IoOpenDone || p->kind == StepKind::IoOpDone) && p->v.back() >= files_.size()) return false;
                if (p->kind == StepKind::PostBoot)
                    for (std::size_t i = 2; i < p->v.size(); ++i) if (p->v[i] >= post_boot_.size()) return false;
            }
            return true;
        };
        bool steps_ok = valid(intr_guest_then_);
        for (const Step& s : intr_work_) steps_ok = steps_ok && valid(s);
        for (const auto& [id, t] : threads_) {
            steps_ok = steps_ok && valid(t.host_resume) && valid(t.host_entry);
            for (const Cont& c : t.conts) steps_ok = steps_ok && valid(c.fn);
        }
        if (!steps_ok) r.fail("IOP kernel step out of range");
    }
    return r.ok();
}

}
