// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWOfficialState.h"
#include "NWOfficialVitaInternal.h"

#include <pthread.h>
#include <audio/state.h>
#include <display/state.h>
#include <emuenv/state.h>
#include <gxm/snapshot.h>
#include <gxm/state.h>
#include <io/functions.h>
#include <io/state.h>
#include <kernel/snapshot.h>
#include <kernel/state.h>
#include <modules/snapshot.h>
#include <modules/sysmem_state.h>
#include <ngs/snapshot.h>
#include <ngs/state.h>
#include <renderer/gxm_types.h>
#include <renderer/state.h>
#include <renderer/texture_cache.h>
#include <util/log.h>

#include <fmt/format.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <ctime>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

#ifndef NWVITA_STATE_SERIES
#define NWVITA_STATE_SERIES "dev"
#endif

using namespace std::chrono_literals;
using snapshot::KeepRange;
using snapshot::make_tag;
using snapshot::Reader;
using snapshot::Writer;

namespace nwvita::state {
namespace {

constexpr char MAGIC[8] = { 'N', 'W', 'V', 'S', 'T', 'A', 'T', 'E' };
constexpr uint32_t FORMAT = 3;
constexpr uint32_t OLDEST_FORMAT = 2;
constexpr size_t FIRST_SECTION = sizeof(MAGIC) + sizeof(uint32_t);
constexpr uint32_t HEAD_TAG = make_tag("HEAD");
constexpr uint32_t KEEP_TAG = make_tag("KEEP");
constexpr uint32_t DISPLAY_TAG = make_tag("DISP");
constexpr uint32_t FILES_TAG = make_tag("FILE");
constexpr uint32_t SYSMEM_TAG = make_tag("SYSM");
constexpr uint32_t AUDIO_TAG = make_tag("AUDO");
constexpr uint32_t GXM_TAG = make_tag("GXMS");
constexpr uint32_t NGS_TAG = make_tag("NGSS");
constexpr uint32_t PARTS_TAG = make_tag("PART");
constexpr uint32_t CHECK_TAG = make_tag("CHEK");
constexpr char ENGINE_BASE[] = "vita3k-b90e7630-";

const snapshot::SavedLayouts &format2_layouts() {
    static const snapshot::SavedLayouts layouts = {
        { "audio.port", 32 },
        { "display.frame", 20 },
        { "sysmem.block", 56 },
        { "avplayer.player", 72 },
        { "cpu.context", 332 },
        { "gxm.object", 12 },
        { "gxm.memory_map", 12 },
        { "gxm.context_state", 1024 },
        { "gxm.record_state", 552 },
        { "gxm.sync", 16 },
        { "gxm.vertex_key", 8 },
        { "gxm.fragment_key", 8 },
        { "netctl.callbacks", 64 },
        { "np.callback", 8 },
        { "ngs.atrac9_decoder", 4096 },
        { "ngs.adpcm_history", 32 },
        { "ngs.filter_coefficients", 80 },
        { "ngs.filter_history", 128 },
        { "kernel.thread", 512 },
        { "kernel.object", 48 },
        { "kernel.timer", 32 },
        { "kernel.notification", 12 },
    };
    return layouts;
}

constexpr std::string_view FORMAT2_VISIBILITY_SERIES[] = { "ff0e0c8ff35d" };
constexpr uint32_t CONTEXT_STATE_WITH_VISIBILITY = 1040;
constexpr size_t MAX_FILE = size_t(1) << 31;

Result fail(Outcome outcome, std::string message) {
    return { outcome, std::move(message) };
}

std::vector<KeepRange> keep_ranges(GxmState &gxm) {
    std::vector<KeepRange> keep;
    const std::lock_guard<std::mutex> lock(gxm.host_objects_mutex);
    for (const auto &[address, info] : gxm.host_objects)
        if (info.kind != GxmHostObject::registered_program)
            keep.push_back({ address, info.size, uint32_t(info.kind) });
    return keep;
}

std::vector<KeepRange> module_ranges(KernelState &kernel) {
    std::vector<KeepRange> ranges;
    const std::lock_guard<std::mutex> lock(kernel.mutex);
    for (const auto &[_, module] : kernel.loaded_modules) {
        for (const SceKernelSegmentInfo &segment : module->info.segments)
            if (segment.vaddr && segment.memsz)
                ranges.push_back({ segment.vaddr.address(), segment.memsz, 0 });
    }
    return ranges;
}

std::vector<SceUID> host_threads(EmuEnvState &env) {
    std::vector<SceUID> threads;
    if (env.gxm.display_queue_thread)
        threads.push_back(env.gxm.display_queue_thread);
    return threads;
}

bool renderer_drained(EmuEnvState &env, std::chrono::milliseconds wait) {
    const auto deadline = std::chrono::steady_clock::now() + wait;
    do {
        bool synced = env.renderer->command_buffer_queue.size() == 0 && env.gxm.display_queue.size() == 0;
        if (synced) {
            const std::lock_guard<std::mutex> lock(env.gxm.sync_objects_mutex);
            for (SceGxmSyncObject *sync : env.gxm.sync_objects) {
                if (sync->timestamp_current.load() < sync->timestamp_ahead.load()) {
                    synced = false;
                    break;
                }
            }
        }
        if (synced)
            return true;
        std::this_thread::sleep_for(2ms);
    } while (std::chrono::steady_clock::now() < deadline);
    return false;
}

struct Job {
    std::function<Result()> work;
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    Result result;
    std::chrono::steady_clock::time_point deadline;
};

bool wait_for_scene_end(EmuEnvState &env, std::chrono::steady_clock::time_point deadline) {
    const auto limit = std::min(deadline, std::chrono::steady_clock::now() + 50ms);
    while (gxm_scene_open(env.gxm)) {
        if (std::chrono::steady_clock::now() >= limit || env.gxm.display_queue.size() != 0)
            return false;
        std::this_thread::sleep_for(20us);
    }
    return true;
}

void arm(EmuEnvState &env, const std::shared_ptr<Job> &job) {
    const std::lock_guard<std::mutex> lock(env.gxm.frame_boundary_mutex);
    env.gxm.frame_boundary = [&env, job] {
        const bool in_time = std::chrono::steady_clock::now() < job->deadline;
        env.kernel.pause_exempt.store(env.gxm.display_queue_thread);
        env.kernel.set_threads_paused(true);
        if (env.gxm.display_queue.size() != 0 && in_time) {
            arm(env, job);
            return;
        }
        env.kernel.pause_exempt.store(0);
        std::string why = KernelSnapshot::check_safe_point(env.kernel, 100ms);
        const auto settled = [&] { return why.empty() && env.gxm.display_queue.size() == 0 && !gxm_scene_open(env.gxm); };
        while (!settled() && std::chrono::steady_clock::now() < job->deadline) {
            env.kernel.set_threads_paused(false);
            if (!why.empty() || !gxm_scene_open(env.gxm) || !wait_for_scene_end(env, job->deadline)) {
                arm(env, job);
                return;
            }
            env.kernel.pause_exempt.store(env.gxm.display_queue_thread);
            env.kernel.set_threads_paused(true);
            if (env.gxm.display_queue.size() != 0) {
                arm(env, job);
                return;
            }
            env.kernel.pause_exempt.store(0);
            why = KernelSnapshot::check_safe_point(env.kernel, 100ms);
        }
        const bool ready = settled();
        Result result = ready ? job->work() : fail(Outcome::busy, why.empty() ? "the game stayed inside a scene" : why);
        const std::lock_guard<std::mutex> done_lock(job->mutex);
        job->result = std::move(result);
        job->done = true;
        job->cv.notify_all();
    };
}

Result at_frame_boundary(EmuEnvState &env, const std::function<bool(bool)> &resume_briefly, std::function<Result()> work) {
    if (!env.kernel.is_threads_paused())
        return fail(Outcome::busy, "the game is not paused");
    if (!env.gxm.display_queue_thread || !env.gxm.display_host_thread.joinable()) {
        if (const std::string why = KernelSnapshot::check_safe_point(env.kernel, 250ms); !why.empty())
            return fail(Outcome::busy, why);
        return work();
    }
    auto job = std::make_shared<Job>();
    job->work = std::move(work);
    job->deadline = std::chrono::steady_clock::now() + 1500ms;
    arm(env, job);
    if (!resume_briefly(true)) {
        const std::lock_guard<std::mutex> lock(env.gxm.frame_boundary_mutex);
        env.gxm.frame_boundary = nullptr;
        return fail(Outcome::busy, "the game is paused for another reason");
    }
    std::unique_lock<std::mutex> lock(job->mutex);
    if (!job->cv.wait_until(lock, job->deadline + 500ms, [&] { return job->done; })) {
        lock.unlock();
        bool removed = false;
        {
            const std::lock_guard<std::mutex> boundary(env.gxm.frame_boundary_mutex);
            removed = static_cast<bool>(env.gxm.frame_boundary);
            env.gxm.frame_boundary = nullptr;
        }
        lock.lock();
        if (removed) {
            lock.unlock();
            env.kernel.pause_exempt.store(0);
            env.kernel.set_threads_paused(true);
            resume_briefly(false);
            return fail(Outcome::busy, "no frame ended in time");
        }
        job->cv.wait(lock, [&] { return job->done; });
    }
    lock.unlock();
    resume_briefly(false);
    return job->result;
}

void write_blob(Writer &out, uint32_t tag, const std::vector<uint8_t> &bytes) {
    const size_t mark = out.begin(tag, 1);
    out.put(static_cast<uint64_t>(bytes.size()));
    out.bytes(bytes.data(), bytes.size());
    out.end(mark);
}

bool read_blob(Reader &in, uint32_t tag, std::vector<uint8_t> &bytes) {
    uint32_t version = 0;
    uint64_t size = 0;
    if (!in.section(tag, version, FIRST_SECTION) || version != 1 || !in.get(size) || size > MAX_FILE)
        return false;
    const uint8_t *data = in.view(size_t(size));
    if (!data)
        return false;
    bytes.assign(data, data + size);
    return true;
}

void write_head(Writer &out, const std::string &title_id, uint64_t vblank, SceUID main_thread) {
    const size_t mark = out.begin(HEAD_TAG, 2);
    out.put_string(revision());
    out.put_string(title_id);
    out.put(vblank);
    out.put(static_cast<int64_t>(std::time(nullptr)));
    out.put(main_thread);
    out.end(mark);
}

void write_keep(Writer &out, const std::vector<KeepRange> &keep) {
    const size_t mark = out.begin(KEEP_TAG, 1);
    out.put(static_cast<uint32_t>(keep.size()));
    for (const KeepRange &range : keep) {
        out.put(range.address);
        out.put(range.size);
    }
    out.end(mark);
}

void write_display(Writer &out, DisplayState &display) {
    const size_t mark = out.begin(DISPLAY_TAG, 1);
    const std::lock_guard<std::mutex> lock(display.display_info_mutex);
    out.put(display.sce_frame);
    out.put(display.next_rendered_frame);
    out.end(mark);
}

struct OpenFiles {
    struct File {
        SceUID fd = 0;
        std::string path;
        int32_t mode = 0;
        int64_t position = 0;
    };
    SceUID next_fd = 0;
    std::vector<File> files;
    std::vector<File> folders;
    SceUID next_overlay_id = 1;
    std::vector<FiosOverlay> overlays;
};

void write_files(Writer &out, IOState &io) {
    const size_t mark = out.begin(FILES_TAG, 2);
    {
        const std::lock_guard<std::mutex> lock(io.fd_mutex);
        out.put(io.next_fd);
        out.put(static_cast<uint32_t>(io.std_files.size()));
        for (const auto &[fd, file] : io.std_files) {
            out.put(fd);
            out.put_string(file->get_vita_loc());
            out.put(static_cast<int32_t>(file->get_open_mode()));
            out.put(static_cast<int64_t>(file->tell()));
        }
        out.put(static_cast<uint32_t>(io.dir_entries.size()));
        for (const auto &[fd, folder] : io.dir_entries) {
            out.put(fd);
            out.put_string(folder->get_vita_loc());
        }
    }
    const std::lock_guard<std::mutex> lock(io.overlay_mutex);
    out.put(io.next_overlay_id);
    out.put(static_cast<uint32_t>(io.overlays.size()));
    for (const FiosOverlay &overlay : io.overlays) {
        out.put(overlay.id);
        out.put(static_cast<uint32_t>(overlay.type));
        out.put(overlay.order);
        out.put(overlay.process_id);
        out.put_string(overlay.dst);
        out.put_string(overlay.src);
    }
    out.end(mark);
}

bool read_files(Reader &in, OpenFiles &open) {
    uint32_t version = 0, count = 0;
    if (!in.section(FILES_TAG, version, FIRST_SECTION) || version != 2 || !in.get(open.next_fd) || !in.get(count) || count > 65536)
        return false;
    open.files.resize(count);
    for (OpenFiles::File &file : open.files)
        if (!in.get(file.fd) || !in.get_string(file.path) || !in.get(file.mode) || !in.get(file.position))
            return false;
    if (!in.get(count) || count > 65536)
        return false;
    open.folders.resize(count);
    for (OpenFiles::File &folder : open.folders)
        if (!in.get(folder.fd) || !in.get_string(folder.path))
            return false;
    if (!in.get(open.next_overlay_id) || !in.get(count) || count > 65536)
        return false;
    open.overlays.resize(count);
    for (FiosOverlay &overlay : open.overlays) {
        uint32_t type = 0;
        if (!in.get(overlay.id) || !in.get(type) || !in.get(overlay.order) || !in.get(overlay.process_id) || !in.get_string(overlay.dst) || !in.get_string(overlay.src))
            return false;
        overlay.type = static_cast<SceFiosOverlayType>(type);
    }
    return in.finished();
}

void close_files(IOState &io, const OpenFiles &open) {
    std::vector<SceUID> files, folders;
    {
        const std::lock_guard<std::mutex> lock(io.fd_mutex);
        for (const auto &[fd, file] : io.std_files) {
            const bool same = std::ranges::any_of(open.files, [&](const OpenFiles::File &f) {
                return f.fd == fd && f.path == file->get_vita_loc() && f.mode == file->get_open_mode();
            });
            if (!same)
                files.push_back(fd);
        }
        for (const auto &[fd, folder] : io.dir_entries) {
            if (std::ranges::none_of(open.folders, [&](const OpenFiles::File &f) { return f.fd == fd && f.path == folder->get_vita_loc(); }))
                folders.push_back(fd);
        }
    }
    for (const SceUID fd : files)
        close_file(io, fd, "state load");
    for (const SceUID fd : folders)
        close_dir(io, fd, "state load");
}

std::string reopen_files(IOState &io, const fs::path &vita_fs, const OpenFiles &open) {
    {
        const std::lock_guard<std::mutex> lock(io.fd_mutex);
        io.next_fd = std::max(io.next_fd, open.next_fd);
    }
    for (const OpenFiles::File &file : open.files) {
        bool open_now = false;
        {
            const std::lock_guard<std::mutex> lock(io.fd_mutex);
            open_now = io.std_files.contains(file.fd);
        }
        if (!open_now) {
            const int flags = file.mode & ~(SCE_O_TRUNC | SCE_O_EXCL | SCE_O_CREAT);
            const SceUID fd = open_file(io, file.path.c_str(), flags, vita_fs, "state load");
            if (fd < 0)
                return fmt::format("{} could not be opened again", file.path);
            const std::lock_guard<std::mutex> lock(io.fd_mutex);
            if (fd != file.fd) {
                auto node = io.std_files.extract(fd);
                node.key() = file.fd;
                io.std_files.insert(std::move(node));
            }
        }
        const std::lock_guard<std::mutex> lock(io.fd_mutex);
        if (const auto it = io.std_files.find(file.fd); it != io.std_files.end())
            it->second->seek(file.position, SCE_SEEK_SET);
    }
    for (const OpenFiles::File &folder : open.folders) {
        bool open_now = false;
        {
            const std::lock_guard<std::mutex> lock(io.fd_mutex);
            open_now = io.dir_entries.contains(folder.fd);
        }
        if (open_now)
            continue;
        const SceUID fd = open_dir(io, folder.path.c_str(), vita_fs, "state load");
        if (fd < 0)
            return fmt::format("folder {} could not be opened again", folder.path);
        const std::lock_guard<std::mutex> lock(io.fd_mutex);
        if (fd != folder.fd) {
            auto node = io.dir_entries.extract(fd);
            node.key() = folder.fd;
            io.dir_entries.insert(std::move(node));
        }
    }
    {
        const std::lock_guard<std::mutex> lock(io.fd_mutex);
        io.next_fd = open.next_fd;
    }
    const std::lock_guard<std::mutex> lock(io.overlay_mutex);
    io.overlays = open.overlays;
    io.next_overlay_id = open.next_overlay_id;
    return {};
}

void write_sysmem(Writer &out, KernelState &kernel) {
    const size_t mark = out.begin(SYSMEM_TAG, 1);
    SysmemState *state = kernel.obj_store.find<SysmemState>();
    out.put(uint8_t(state != nullptr));
    if (state) {
        const std::lock_guard<std::mutex> lock(state->mutex);
        out.put(state->allocated_user);
        out.put(state->allocated_cdram);
        out.put(state->allocated_phycont);
        out.put(state->vm_space_used);
        out.put(uint8_t(state->vm_domain_open));
        out.put(static_cast<uint32_t>(state->blocks.size()));
        for (const auto &[uid, block] : state->blocks) {
            out.put(uid);
            out.put(static_cast<const KernelMemBlock &>(*block));
        }
        out.put(static_cast<uint32_t>(state->vm_blocks.size()));
        for (const auto &[uid, range] : state->vm_blocks) {
            out.put(uid);
            out.put(range);
        }
    }
    out.end(mark);
}

bool restore_sysmem(Reader &in, KernelState &kernel, bool apply) {
    uint32_t version = 0;
    uint8_t present = 0;
    if (!in.section(SYSMEM_TAG, version, FIRST_SECTION) || version != 1 || !in.get(present))
        return false;
    SysmemState *state = kernel.obj_store.find<SysmemState>();
    if (!present || !state)
        return !present && !state;
    uint32_t user = 0, cdram = 0, phycont = 0, count = 0;
    SceSize vm_space = 0;
    uint8_t vm_open = 0;
    Blocks blocks;
    std::map<SceUID, SceKernelVARange> vm_blocks;
    if (!in.get(user) || !in.get(cdram) || !in.get(phycont) || !in.get(vm_space) || !in.get(vm_open) || !in.get(count) || count > 65536)
        return false;
    for (uint32_t i = 0; i < count; ++i) {
        SceUID uid = 0;
        auto block = std::make_shared<KernelMemBlock>();
        if (!in.get(uid) || !in.get(static_cast<KernelMemBlock &>(*block)))
            return false;
        blocks.emplace(uid, std::move(block));
    }
    if (!in.get(count) || count > 65536)
        return false;
    for (uint32_t i = 0; i < count; ++i) {
        SceUID uid = 0;
        SceKernelVARange range{};
        if (!in.get(uid) || !in.get(range))
            return false;
        vm_blocks.emplace(uid, range);
    }
    if (!in.finished())
        return false;
    if (apply) {
        const std::lock_guard<std::mutex> lock(state->mutex);
        state->allocated_user = user;
        state->allocated_cdram = cdram;
        state->allocated_phycont = phycont;
        state->vm_space_used = vm_space;
        state->vm_domain_open = vm_open;
        state->blocks = std::move(blocks);
        state->vm_blocks = std::move(vm_blocks);
    }
    return true;
}

constexpr int32_t AUDIO_MODE_MONO = 0;

struct AudioPort {
    int32_t id;
    int32_t type;
    int32_t len;
    int32_t freq;
    int32_t mode;
    int32_t left_volume;
    int32_t right_volume;
    float volume;
};

const snapshot::LayoutEntry audio_port_layout({ "audio.port", sizeof(AudioPort), {} });
const snapshot::LayoutEntry display_frame_layout({ "display.frame", sizeof(DisplayFrameInfo), {} });
const snapshot::LayoutEntry memory_block_layout({ "sysmem.block", sizeof(KernelMemBlock), {} });

void write_audio(Writer &out, AudioState &audio) {
    const size_t mark = out.begin(AUDIO_TAG, 1);
    const std::lock_guard<std::mutex> lock(audio.mutex);
    out.put(static_cast<int32_t>(audio.next_port_id));
    out.put(static_cast<uint32_t>(audio.out_ports.size()));
    for (const auto &[id, port] : audio.out_ports)
        out.put(AudioPort{ id, port->type, port->len, port->freq, port->mode, port->left_channel_volume, port->right_channel_volume, port->volume });
    out.end(mark);
}

bool read_audio(Reader &in, int32_t &next_port_id, std::vector<AudioPort> &ports) {
    uint32_t version = 0, count = 0;
    if (!in.section(AUDIO_TAG, version, FIRST_SECTION) || version != 1 || !in.get(next_port_id) || !in.get(count) || count > 256)
        return false;
    ports.resize(count);
    for (AudioPort &port : ports)
        if (!in.get(port))
            return false;
    return in.finished();
}

std::string restore_audio(AudioState &audio, int32_t next_port_id, const std::vector<AudioPort> &ports) {
    const auto same = [](const AudioOutPort &port, const AudioPort &saved) {
        return port.type == saved.type && port.len == saved.len && port.freq == saved.freq && port.mode == saved.mode;
    };
    AudioOutPortPtrs closing;
    {
        const std::lock_guard<std::mutex> lock(audio.mutex);
        for (auto it = audio.out_ports.begin(); it != audio.out_ports.end();) {
            const auto saved = std::ranges::find(ports, it->first, &AudioPort::id);
            if (saved != ports.end() && same(*it->second, *saved)) {
                nwvita::official::discard_queued_audio(*it->second);
                ++it;
            } else {
                closing.insert(audio.out_ports.extract(it++));
            }
        }
    }
    closing.clear();
    const std::lock_guard<std::mutex> lock(audio.mutex);
    for (const AudioPort &saved : ports) {
        AudioOutPortPtr &port = audio.out_ports[saved.id];
        if (!port) {
            const int channels = saved.mode == AUDIO_MODE_MONO ? 1 : 2;
            port = audio.open_port(channels, saved.freq, saved.len);
            if (!port) {
                audio.out_ports.erase(saved.id);
                return fmt::format("audio port {} could not be opened again", saved.id);
            }
            port->type = saved.type;
            port->len = saved.len;
            port->freq = saved.freq;
            port->mode = saved.mode;
        }
        port->left_channel_volume = saved.left_volume;
        port->right_channel_volume = saved.right_volume;
        port->volume = saved.volume;
        audio.set_volume(*port, saved.volume);
    }
    audio.next_port_id = next_port_id;
    return {};
}

void write_parts(Writer &out, const std::map<std::string, module_snapshot::Bytes> &parts) {
    const size_t mark = out.begin(PARTS_TAG, 1);
    out.put(static_cast<uint32_t>(parts.size()));
    for (const auto &[name, bytes] : parts) {
        out.put_string(name);
        out.put(static_cast<uint64_t>(bytes.size()));
        out.bytes(bytes.data(), bytes.size());
    }
    out.end(mark);
}

bool read_parts(Reader &in, std::map<std::string, module_snapshot::Bytes> &parts) {
    uint32_t version = 0, count = 0;
    if (!in.section(PARTS_TAG, version, FIRST_SECTION) || version != 1 || !in.get(count) || count > 256)
        return false;
    for (uint32_t i = 0; i < count; ++i) {
        std::string name;
        uint64_t size = 0;
        if (!in.get_string(name) || !in.get(size) || size > MAX_FILE)
            return false;
        const uint8_t *data = in.view(size_t(size));
        if (!data)
            return false;
        parts[name].assign(data, data + size);
    }
    return in.finished();
}

void mark_textures_dirty(EmuEnvState &env) {
    if (!env.renderer)
        return;
    if (renderer::TextureCache *cache = env.renderer->get_texture_cache()) {
        for (auto &[_, info] : cache->texture_lookup)
            if (info)
                info->dirty = true;
    }
}

bool write_file(const std::string &path, const std::vector<uint8_t> &bytes) {
    const std::string pending = path + ".pending";
    const int fd = ::open(pending.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    if (fd < 0)
        return false;
    bool written = true;
    for (size_t done = 0; written && done < bytes.size();) {
        const ssize_t n = ::write(fd, bytes.data() + done, bytes.size() - done);
        if (n > 0)
            done += size_t(n);
        else if (n == 0 || errno != EINTR)
            written = false;
    }
#ifdef F_FULLFSYNC
    if (written && ::fcntl(fd, F_FULLFSYNC) != 0)
#endif
        written = written && ::fsync(fd) == 0;
    written = ::close(fd) == 0 && written;
    if (!written || std::rename(pending.c_str(), path.c_str()) != 0) {
        std::remove(pending.c_str());
        return false;
    }
    return true;
}

using StateBytes = std::shared_ptr<const std::vector<uint8_t>>;

struct PendingWrites {
    std::mutex mutex;
    std::condition_variable done;
    std::map<std::string, StateBytes> files;
    std::set<std::string> writing;
    std::set<std::string> failed;
};

PendingWrites &pending_writes() {
    static PendingWrites pending;
    return pending;
}

StateBytes pending_bytes(const std::string &path) {
    PendingWrites &pending = pending_writes();
    const std::lock_guard<std::mutex> lock(pending.mutex);
    const auto it = pending.files.find(path);
    return it == pending.files.end() ? nullptr : it->second;
}

bool write_later(const std::string &path, std::vector<uint8_t> bytes) {
    PendingWrites &pending = pending_writes();
    StateBytes state = std::make_shared<const std::vector<uint8_t>>(std::move(bytes));
    bool lost_before = false;
    {
        const std::lock_guard<std::mutex> lock(pending.mutex);
        lost_before = pending.failed.contains(path);
        pending.files[path] = state;
        if (!pending.writing.insert(path).second)
            return lost_before;
    }
    std::thread([path, state]() mutable {
        pthread_setname_np("State file writer");
        PendingWrites &pending = pending_writes();
        for (;;) {
            const bool written = write_file(path, *state);
            if (!written)
                LOG_ERROR("The PS Vita state file {} could not be written", path);
            const std::lock_guard<std::mutex> lock(pending.mutex);
            if (written)
                pending.failed.erase(path);
            else
                pending.failed.insert(path);
            const auto it = pending.files.find(path);
            if (it->second == state) {
                if (written)
                    pending.files.erase(it);
                pending.writing.erase(path);
                pending.done.notify_all();
                return;
            }
            state = it->second;
        }
    }).detach();
    return lost_before;
}

std::vector<uint8_t> take_state(EmuEnvState &env, const std::string &title_id) {
    const std::vector<KeepRange> keep = keep_ranges(env.gxm);
    Writer out;
    out.bytes(MAGIC, sizeof(MAGIC));
    out.put(FORMAT);
    write_head(out, title_id, env.display.vblank_count.load(), env.main_thread_id);
    write_keep(out, keep);
    write_display(out, env.display);
    write_files(out, env.io);
    write_sysmem(out, env.kernel);
    write_audio(out, env.audio);
    write_blob(out, GXM_TAG, gxm::snapshot::save(env));
    write_blob(out, NGS_TAG, ngs::snapshot::save(env.ngs, env.mem));
    write_parts(out, module_snapshot::save_all(env));
    KernelSnapshot::save(env.kernel, env.mem, keep, host_threads(env), out);
    snapshot::write_layouts(out);
    const uint64_t hash = snapshot::checksum(out.data.data(), out.data.size());
    const size_t mark = out.begin(CHECK_TAG, 1);
    out.put(hash);
    out.end(mark);
    return std::move(out.data);
}

}

void finish_writes() {
    PendingWrites &pending = pending_writes();
    std::unique_lock<std::mutex> lock(pending.mutex);
    pending.done.wait(lock, [&] { return pending.writing.empty(); });
}

const char *revision() {
    return "vita3k-b90e7630-nwvs3-" NWVITA_STATE_SERIES;
}

Result save(EmuEnvState &env, const std::string &title_id, const std::string &path, const std::function<bool(bool)> &resume_briefly) {
    std::vector<uint8_t> bytes;
    Result result = at_frame_boundary(env, resume_briefly, [&]() -> Result {
        if (!renderer_drained(env, 1000ms))
            return fail(Outcome::busy, "the renderer is still drawing");
        if (!env.gxm.deferred_contexts.empty())
            return fail(Outcome::mismatch, "the game records GXM command lists, which states don't cover yet");
        if (const std::string why = gxm::snapshot::check_save(env); !why.empty())
            return fail(Outcome::busy, why);
        if (const std::string why = ngs::snapshot::check_save(env.ngs, env.mem); !why.empty())
            return fail(Outcome::busy, why);
        if (const std::string why = module_snapshot::check_all(env); !why.empty())
            return fail(Outcome::busy, why);
        const auto started = std::chrono::steady_clock::now();
        try {
            bytes = take_state(env, title_id);
        } catch (const std::exception &error) {
            return fail(Outcome::busy, error.what());
        }
        return { Outcome::ok, fmt::format("{} bytes, {} ms with the threads stopped", bytes.size(),
                                  std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()) };
    });
    if (result.outcome != Outcome::ok)
        return result;
    if (write_later(path, std::move(bytes)))
        return fail(Outcome::storage, "the previous state could not be written to disk; it is kept until the app closes");
    return result;
}

Result load(EmuEnvState &env, const std::string &title_id, const std::string &path, const std::function<bool(bool)> &resume_briefly) {
    StateBytes state = pending_bytes(path);
    if (!state) {
        std::ifstream file(path, std::ios::binary | std::ios::ate);
        if (!file)
            return fail(Outcome::storage, "the state file could not be read");
        const std::streamoff size = file.tellg();
        if (size <= std::streamoff(FIRST_SECTION) || size_t(size) > MAX_FILE)
            return fail(Outcome::mismatch, "not a PS Vita state");
        std::vector<uint8_t> contents(static_cast<size_t>(size));
        file.seekg(0);
        if (!file.read(reinterpret_cast<char *>(contents.data()), size))
            return fail(Outcome::storage, "the state file could not be read");
        state = std::make_shared<const std::vector<uint8_t>>(std::move(contents));
    }
    const std::vector<uint8_t> &bytes = *state;
    uint32_t format = 0;
    std::memcpy(&format, bytes.data() + sizeof(MAGIC), sizeof(format));
    if (std::memcmp(bytes.data(), MAGIC, sizeof(MAGIC)) != 0)
        return fail(Outcome::mismatch, "not a PS Vita state");
    if (format < OLDEST_FORMAT)
        return fail(Outcome::mismatch, "the state was taken by an older version of the PS Vita engine, which this one can't load");
    if (format > FORMAT)
        return fail(Outcome::mismatch, "the state was taken by a newer version of the PS Vita engine");
    if (format >= 3) {
        constexpr size_t CHECK_SIZE = 16 + sizeof(uint64_t);
        uint32_t tag = 0;
        uint64_t length = 0, hash = 0;
        if (bytes.size() >= FIRST_SECTION + CHECK_SIZE) {
            const uint8_t *check = bytes.data() + bytes.size() - CHECK_SIZE;
            std::memcpy(&tag, check, sizeof(tag));
            std::memcpy(&length, check + 8, sizeof(length));
            std::memcpy(&hash, check + 16, sizeof(hash));
        }
        if (tag != CHECK_TAG || length != sizeof(hash) || hash != snapshot::checksum(bytes.data(), bytes.size() - CHECK_SIZE))
            return fail(Outcome::storage, "the state file is damaged");
    }
    Reader in(bytes.data(), bytes.size());
    uint32_t version = 0;
    std::string saved_revision, saved_title;
    uint64_t saved_vblank = 0;
    int64_t saved_time = 0;
    SceUID saved_main_thread = 0;
    if (!in.section(HEAD_TAG, version, FIRST_SECTION) || version != 2 || !in.get_string(saved_revision) || !in.get_string(saved_title) || !in.get(saved_vblank)
        || !in.get(saved_time) || !in.get(saved_main_thread))
        return fail(Outcome::mismatch, "damaged state header");
    if (!saved_revision.starts_with(ENGINE_BASE))
        return fail(Outcome::mismatch, "the state comes from engine " + saved_revision);
    if (saved_title != title_id)
        return fail(Outcome::mismatch, "the state belongs to " + saved_title);
    snapshot::SavedLayouts layouts;
    if (format >= 3) {
        if (!snapshot::read_layouts(in, FIRST_SECTION, layouts))
            return fail(Outcome::mismatch, "damaged state");
    } else {
        layouts = format2_layouts();
        for (const std::string_view series : FORMAT2_VISIBILITY_SERIES)
            if (saved_revision.ends_with(series))
                layouts["gxm.context_state"] = CONTEXT_STATE_WITH_VISIBILITY;
    }
    if (const std::string why = snapshot::check_layouts(layouts); !why.empty())
        return fail(Outcome::mismatch, why);
    const snapshot::ReadingLayouts reading(layouts);
    std::vector<KeepRange> saved_keep;
    {
        uint32_t count = 0;
        if (!in.section(KEEP_TAG, version, FIRST_SECTION) || !in.get(count))
            return fail(Outcome::mismatch, "damaged state");
        for (uint32_t i = 0; i < count; ++i) {
            KeepRange range;
            if (!in.get(range.address) || !in.get(range.size))
                return fail(Outcome::mismatch, "damaged state");
            saved_keep.push_back(range);
        }
    }
    OpenFiles open;
    std::vector<uint8_t> gxm_state, ngs_state;
    int32_t next_port_id = 1;
    std::vector<AudioPort> ports;
    std::map<std::string, module_snapshot::Bytes> parts;
    if (!read_files(in, open) || !read_blob(in, GXM_TAG, gxm_state) || !read_blob(in, NGS_TAG, ngs_state) || !read_audio(in, next_port_id, ports)
        || !read_parts(in, parts))
        return fail(Outcome::mismatch, "damaged state");

    return at_frame_boundary(env, resume_briefly, [&]() -> Result {
        if (!renderer_drained(env, 1000ms))
            return fail(Outcome::busy, "the renderer is still drawing");
        const auto started = std::chrono::steady_clock::now();
        const std::vector<KeepRange> pinned = module_ranges(env.kernel);
        if (const std::string why = KernelSnapshot::check(env.kernel, env.mem, in, FIRST_SECTION, pinned); !why.empty())
            return fail(Outcome::mismatch, why);
        if (const std::string why = gxm::snapshot::check_load(env, gxm_state); !why.empty())
            return fail(Outcome::mismatch, why);
        if (const std::string why = ngs::snapshot::check_load(env.ngs, env.mem, ngs_state); !why.empty())
            return fail(Outcome::mismatch, why);
        if (!restore_sysmem(in, env.kernel, false))
            return fail(Outcome::mismatch, "damaged memory block section");

        if (const std::string why = KernelSnapshot::rewind_waits(env.kernel, 1000ms); !why.empty())
            return fail(Outcome::failed, why);
        const std::vector<SceUID> kept_threads = host_threads(env);
        ngs::snapshot::release_all(env.ngs, env.mem);
        gxm::snapshot::release(env);
        if (const std::string why = KernelSnapshot::retire(env.kernel, kept_threads, 2000ms); !why.empty())
            return fail(Outcome::failed, why);
        close_files(env.io, open);

        const int64_t shift = int64_t(env.display.vblank_count.load()) - int64_t(saved_vblank);
        if (const std::string why = KernelSnapshot::load(env.kernel, env.mem, saved_keep, pinned, in, FIRST_SECTION, shift); !why.empty())
            return fail(Outcome::failed, why);
        restore_sysmem(in, env.kernel, true);
        if (const std::string why = gxm::snapshot::restore(env, gxm_state); !why.empty())
            return fail(Outcome::failed, why);
        if (const std::string why = ngs::snapshot::restore(env.ngs, env.mem, ngs_state); !why.empty())
            return fail(Outcome::failed, why);
        if (const std::string why = module_snapshot::restore_all(env, parts); !why.empty())
            return fail(Outcome::failed, why);
        if (const std::string why = reopen_files(env.io, env.vita_fs_path, open); !why.empty())
            return fail(Outcome::failed, why);
        if (const std::string why = restore_audio(env.audio, next_port_id, ports); !why.empty())
            return fail(Outcome::failed, why);

        if (in.section(DISPLAY_TAG, version, FIRST_SECTION)) {
            DisplayFrameInfo shown{}, next{};
            if (in.get(shown) && in.get(next)) {
                const std::lock_guard<std::mutex> lock(env.display.display_info_mutex);
                env.display.sce_frame = shown;
                env.display.next_rendered_frame = next;
            }
        }
        env.main_thread_id = saved_main_thread;
        mark_textures_dirty(env);
        return { Outcome::ok, fmt::format("{} ms with the threads stopped",
                                  std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count()) };
    });
}

}
