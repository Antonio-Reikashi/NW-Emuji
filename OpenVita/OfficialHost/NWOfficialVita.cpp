// SPDX-License-Identifier: GPL-3.0-or-later
#include "NWOfficialVitaInternal.h"
#include "NWOfficialCPUProfile.h"
#include "NWOfficialPaths.h"
#include "NWOfficialInputHooks.h"
#include "NWOfficialInputMapping.h"
#include "NWOfficialRuntime.h"
#include "NWOfficialRuntimeHooks.h"
#include "NWOfficialState.h"
#include "NWOfficialSystemUI.h"
#include "NWPack.h"
#include "../OfficialGPU/NativeCapture.h"
#include "../OfficialGPU/NativeFrameObserver.h"
#include <app/functions.h>
#include <app/session_controller.h>
#include <audio/state.h>
#include <config/functions.h>
#include <config/state.h>
#include <io/state.h>
#include "NWOfficialConfigStore.h"
#include <ctrl/state.h>
#include <dialog/state.h>
#include <display/state.h>
#include <ime/functions.h>
#include <ime/state.h>
#include <lang/state.h>
#include <modules/module_parent.h>
#include <renderer/frame_host.h>
#include <renderer/functions.h>
#include "NWOfficialGraphics.h"
#include <deque>
#include <util/log.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <exception>
#include <thread>
#include <atomic>
#if defined(__APPLE__)
#include <TargetConditionals.h>
#endif

#ifndef NWVITA_OFFICIAL_CPU_READY
#define NWVITA_OFFICIAL_CPU_READY 0
#endif
#ifndef NWVITA_OFFICIAL_CPU_METRICS
#define NWVITA_OFFICIAL_CPU_METRICS 0
#endif
#ifndef NWVITA_OFFICIAL_IR_OPTIMIZER
#define NWVITA_OFFICIAL_IR_OPTIMIZER 1
#endif
#if NWVITA_OFFICIAL_CPU_METRICS
#include <official_cpu/vita3k_cpu.h>
#endif
#include <fstream>
#include <functional>
static constexpr NWOfficialResult nw_encrypted_unsupported = static_cast<NWOfficialResult>(7);
extern "C" __attribute__((visibility("default"))) int NWOfficialVitaDecryptedOnly(void) { return 1; }

struct NWOfficialVita {
    std::thread::id owner = std::this_thread::get_id();
    nwvita::official::StoragePaths paths;
    Root roots;
    std::unique_ptr<EmuEnvState> env;
    std::unique_ptr<app::AppSessionController> session;
    renderer::FrameHost *frame = nullptr;
    nwvita::official::CaptureDispatch capture;
    std::shared_ptr<nwvita::official::InputMailbox> input = std::make_shared<nwvita::official::InputMailbox>();
    bool input_intercepted = false;
    std::shared_ptr<nwvita::official::RuntimeState> runtime = std::make_shared<nwvita::official::RuntimeState>();
    std::optional<AppLaunchRequest> pending_launch;
    std::chrono::steady_clock::time_point graphics_saved=std::chrono::steady_clock::now();
    std::deque<std::pair<std::chrono::steady_clock::time_point,uint64_t>> skip_samples;
    std::string last_error;
};
namespace {
bool verbose_session() noexcept {
    const char *value = std::getenv("NWVITA_OFFICIAL_VERBOSE_LOGGING");
    return value && value[0] == '1' && value[1] == '\0';
}
void limit_diagnostics(Config &config) noexcept {
    const bool verbose = verbose_session();
    if (verbose) {
        config.log_level = static_cast<int>(spdlog::level::trace);
    } else {
        config.log_level = std::max(config.log_level, static_cast<int>(spdlog::level::warn));
        config.log_active_shaders = config.current_config.log_active_shaders = false;
        config.log_uniforms = config.current_config.log_uniforms = false;
        config.export_textures = config.current_config.export_textures = false;
    }
    nwvita::graphics::shader_dumps.store(verbose, std::memory_order_relaxed);
}
NWOfficialVita *active_host = nullptr;
bool platform_thread() {
#if defined(__APPLE__) && TARGET_OS_IPHONE
    return nwvita::official::apple_main_thread();
#else
    return true;
#endif
}
size_t copy_string(const std::string &value, char *out, size_t capacity) {
    if (out && capacity) {
        const auto count = std::min(value.size(), capacity - 1);
        std::memcpy(out, value.data(), count);
        out[count] = '\0';
    }
    return value.size() + 1;
}
bool owner_thread(const NWOfficialVita *host) {
    return platform_thread() && host && host->owner == std::this_thread::get_id();
}
template<class Action> NWOfficialResult guarded(NWOfficialVita *host, Action action) {
    if (!owner_thread(host))
        return NW_OFFICIAL_INVALID_STATE;
    try {
        host->last_error.clear();
        return action();
    } catch (const std::exception &error) {
        host->last_error = error.what();
    } catch (...) {
        host->last_error = "Unknown official Vita3K host error";
    }
    return NW_OFFICIAL_CORE_ERROR;
}
NWOfficialResult failure(NWOfficialVita *host, NWOfficialResult result, const char *message) {
    host->last_error = message;
    return result;
}
void clear_input(NWOfficialVita &host) {
    {
        const std::lock_guard lock(host.env->ctrl.mutex);
        host.env->ctrl.keyboard_state = {};
    }
    const std::lock_guard lock(host.input->mutex);
    host.input->touch = {};
    host.input->motion_fresh = false;
}
void update_input_block(NWOfficialVita &host) {
    const std::lock_guard lock(host.input->mutex);
    host.input->blocked = !host.session->is_running() || host.session->is_paused() || host.input_intercepted;
}
struct LaunchRollback {
    app::AppSessionController &session;
    bool committed = false;
    ~LaunchRollback() {
        if (!committed) {
            try { session.stop(app::AppSessionStopReason::LaunchFailure); }
            catch (...) {}
        }
    }
};
}

extern "C" const char *NWOfficialVitaUpstreamCommit(void) {
    return "b90e76305710304f45fcb02ef4741b64c290e59d";
}

extern "C" NWOfficialResult NWOfficialVitaCreate(const NWOfficialCreateInfo *info,
    NWOfficialVita **out, char *error, size_t error_capacity) {
    if (out) *out = nullptr;
    if (!info || !out || info->struct_size != sizeof(*info) || info->abi_version != NW_OFFICIAL_ABI_VERSION) {
        copy_string("Invalid official host ABI", error, error_capacity);
        return NW_OFFICIAL_INVALID_ARGUMENT;
    }
    if (!platform_thread() || active_host) {
        copy_string("Official Vita3K requires the main thread and one environment per process", error, error_capacity);
        return NW_OFFICIAL_INVALID_STATE;
    }
    try {
        auto host = std::make_unique<NWOfficialVita>();
        host->paths = nwvita::official::StoragePaths::prepare(info->storage_root, info->vita_root, info->assets_root);
        host->roots.set_vita_fs_path(host->paths.vita);
        host->roots.set_static_assets_path(host->paths.assets);
        host->roots.set_config_path(host->paths.config);
        host->roots.set_cache_path(host->paths.cache);
        host->roots.set_log_path(host->paths.logs);
        host->roots.set_shared_path(host->paths.shared);
        host->roots.set_patch_path(host->paths.patches);
        host->roots.set_cheat_path(host->paths.cheats);
        if (logging::init(host->roots, false) != Success)
            throw std::runtime_error("Official Vita3K logging initialization failed");
        const bool had_configuration=std::filesystem::exists(host->paths.config/"config.yml");
        Config config;
        char name[] = "nwvita-official";
        char *args[] = { name, nullptr };
        if (config::init_config(config, 1, args, host->roots, false) != Success)
            throw std::runtime_error("Official Vita3K configuration initialization failed");
        if (!had_configuration) {
            nwvita::official::ConfigStore defaults(host->paths.config);
            defaults.set("",NWConfigLogLevel,3);
            defaults.set("",NWConfigShowShaders,0);
        }
        nwvita::official::ConfigStore(host->paths.config).load(config, "");
        config.http_enable = false;
        limit_diagnostics(config);
        logging::set_level(static_cast<spdlog::level::level_enum>(config.log_level));
        config.set_vita_fs_path(host->paths.vita);
        config.cpu_opt = NWVITA_OFFICIAL_IR_OPTIMIZER != 0;
        config.backend_renderer = "Vulkan";
        config.shader_cache = true;
        host->env = std::make_unique<EmuEnvState>();
        if (!app::init(*host->env, config, host->roots))
            throw std::runtime_error("Official Vita3K filesystem/environment initialization failed");
        init_libraries(*host->env);
        app::load_users(*host->env);
        if (!app::ensure_current_user(*host->env))
            throw std::runtime_error("Official Vita3K user initialization failed");
        app::load_app_times(*host->env);
        host->session = std::make_unique<app::AppSessionController>(*host->env);
        nwvita::official::bind_input_mailbox(*host->env, host->input);
        nwvita::official::bind_runtime(*host->env, *host->runtime, nullptr);
        host->session->set_pause_state_changed_callback([runtime = host->runtime, session = host->session.get()] {
            runtime->set_paused(session->is_paused());
            nwvita::graphics::session_paused=session->is_paused();
        });
#if NWVITA_OFFICIAL_CPU_METRICS
        set_official_cpu_work_sink(&nwvita::official::record_cpu_work);
        if (official_cpu_work_sink_installed()) nwvita::official::native_cpu_metrics_available(&host->env->mem);
#endif
        active_host = host.get();
        *out = host.release();
        copy_string("", error, error_capacity);
        return NW_OFFICIAL_OK;
    } catch (const std::invalid_argument &exception) {
        copy_string(exception.what(), error, error_capacity);
        return NW_OFFICIAL_INVALID_ARGUMENT;
    } catch (const std::filesystem::filesystem_error &exception) {
        copy_string(exception.what(), error, error_capacity);
        return NW_OFFICIAL_STORAGE_ERROR;
    } catch (const std::exception &exception) {
        copy_string(exception.what(), error, error_capacity);
    } catch (...) {
        copy_string("Unknown official Vita3K creation error", error, error_capacity);
    }
    return NW_OFFICIAL_CORE_ERROR;
}

extern "C" void NWOfficialVitaSetSessionResolution(float multiplier) {
    nwvita::graphics::session_resolution = multiplier >= .5f && multiplier <= 3.f ? multiplier : 0.f;
}

extern "C" int NWOfficialVitaFirmwareHLEAvailable(void) {
#if defined(NWVITA_EXPERIMENTAL_FIRMWARE_HLE) && NWVITA_EXPERIMENTAL_FIRMWARE_HLE
    return 1;
#else
    return 0;
#endif
}

extern "C" NWOfficialResult NWOfficialVitaGetStatus(NWOfficialVita *host, NWOfficialStatus *status) {
    return guarded(host, [&] {
        if (!status || status->struct_size != sizeof(*status))
            return NW_OFFICIAL_INVALID_ARGUMENT;
        const auto firmware = app::get_firmware_state(*host->env);
        *status = { sizeof(*status), NW_OFFICIAL_ABI_VERSION, 1,
            static_cast<uint8_t>(host->session->is_running()),
            static_cast<uint8_t>(host->session->is_paused()),
            static_cast<uint8_t>(firmware.main_firmware),
            static_cast<uint8_t>(firmware.font_package),
            static_cast<uint8_t>(firmware.preinstalled_package), 0, NWVITA_OFFICIAL_CPU_READY };
        return NW_OFFICIAL_OK;
    });
}

using ReadAt = std::function<bool(uint64_t, void *, size_t)>;
static bool plain_image(const ReadAt &read) {
    unsigned char head[0x60] = {};
    if (read(0, head, 4) && std::memcmp(head, "\x7F" "ELF", 4) == 0) return true;
    if (!read(0, head, sizeof(head)) || std::memcmp(head, "SCE", 4) != 0) return false;
    uint64_t section_info_offset = 0;
    std::memcpy(&section_info_offset, head + 0x58, sizeof(section_info_offset));
    uint64_t encryption = 0;
    return read(section_info_offset + 24, &encryption, sizeof(encryption)) && encryption == 2;
}
static bool plain_executable(const std::filesystem::path &vita, const std::filesystem::path &file) {
    std::error_code ec;
    if (std::filesystem::is_regular_file(file, ec)) {
        std::ifstream in(file, std::ios::binary);
        if (!in) return false;
        return plain_image([&](uint64_t offset, void *dst, size_t size) {
            in.clear();
            in.seekg(static_cast<std::streamoff>(offset));
            in.read(static_cast<char *>(dst), static_cast<std::streamsize>(size));
            return in.gcount() == static_cast<std::streamsize>(size);
        });
    }
    const auto packed = nwpack::resolve(vita, file);
    if (!packed.entry || packed.entry->is_dir()) return false;
    return plain_image([&](uint64_t offset, void *dst, size_t size) {
        return packed.pack->read(*packed.entry, offset, dst, size) == static_cast<int64_t>(size);
    });
}
static std::string first_encrypted_executable(const std::filesystem::path &vita, const char *title_id) {
    namespace fs = std::filesystem;
    const auto lower_ext = [](const fs::path &p) {
        auto e = p.extension().string();
        std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return e;
    };
    const auto app = vita / "ux0" / "app" / title_id;
    std::vector<fs::path> files{ app / "eboot.bin" };
    std::error_code ec;
    for (const auto &[dir, exts] : { std::pair<fs::path, std::vector<std::string>>{ app / "sce_module", { ".suprx", ".self" } },
             std::pair<fs::path, std::vector<std::string>>{ vita / "vs0" / "sys" / "external", { ".suprx" } } }) {
        std::vector<fs::path> names;
        if (fs::is_directory(dir, ec)) {
            for (const auto &entry : fs::directory_iterator(dir, ec))
                if (entry.is_regular_file(ec)) names.push_back(entry.path());
        }
        if (const auto packed = nwpack::resolve(vita, dir); packed.entry && packed.entry->is_dir()) {
            for (const auto &name : packed.pack->children(packed.rel)) {
                const auto path = dir / name;
                const auto entry = packed.pack->find(packed.rel + "/" + name);
                if (entry && !entry->is_dir() && !fs::exists(path, ec)) names.push_back(path);
            }
        }
        for (const auto &path : names)
            if (std::find(exts.begin(), exts.end(), lower_ext(path)) != exts.end())
                files.push_back(path);
    }
    for (const auto &file : files)
        if (!plain_executable(vita, file)) return file.lexically_relative(vita).generic_string();
    return {};
}
static NWOfficialResult start_request(NWOfficialVita *host, const AppLaunchRequest &request);
extern "C" NWOfficialResult NWOfficialVitaStart(NWOfficialVita *host, const char *title_id) {
    return guarded(host, [&] {
        if (!title_id || !nwvita::official::valid_title_id(title_id))
            return failure(host, NW_OFFICIAL_INVALID_ARGUMENT, "An installed nine-character title ID is required");
        return start_request(host, AppLaunchRequest{ .app_path = title_id });
    });
}
#if NWVITA_LOADEXEC_RELAUNCH
extern "C" NWOfficialResult NWOfficialVitaRelaunch(NWOfficialVita *host) {
    return guarded(host, [&] {
        if (!host->pending_launch || host->pending_launch->reason != AppLaunchReason::LoadExec)
            return failure(host, NW_OFFICIAL_INVALID_STATE, "No pending LoadExec relaunch request");
        const AppLaunchRequest request = *host->pending_launch;
        LOG_INFO("LoadExec relaunch of {} with SELF {} ({} argv)", request.app_path, request.self_path, request.argv.size());
        clear_input(*host);
        host->runtime->set_active(false);
        host->session->stop(app::AppSessionStopReason::UserRequest);
        host->pending_launch.reset();
        update_input_block(*host);
        if (host->frame) nwvita::cancel_capture(host->frame);
        return start_request(host, request);
    });
}
#endif
static NWOfficialResult start_request(NWOfficialVita *host, const AppLaunchRequest &request) {
    const char *title_id = request.app_path.c_str();
    if (!nwvita::official::valid_title_id(title_id))
        return failure(host, NW_OFFICIAL_INVALID_ARGUMENT, "An installed nine-character title ID is required");
        if (!nwvita::official::apple_application_active())
            return failure(host, NW_OFFICIAL_INVALID_STATE, "Guest launch requires an active application");
        if (host->session->has_active_session() || !host->frame)
            return failure(host, NW_OFFICIAL_INVALID_STATE, "An idle session and attached native FrameHost are required");
        if (!NWVITA_OFFICIAL_CPU_READY)
            return failure(host, NW_OFFICIAL_UNSUPPORTED, "Official no-JIT CPU execution is not enabled in this build");
        if (!app::has_firmware_installed(*host->env)) {
#if defined(NWVITA_EXPERIMENTAL_FIRMWARE_HLE) && NWVITA_EXPERIMENTAL_FIRMWARE_HLE
            LOG_INFO("Starting {} with experimental firmware HLE; system firmware is absent", title_id);
#else
            return failure(host, NW_OFFICIAL_INVALID_STATE, "Install owned firmware into app-private Vita storage first");
#endif
        }
        const auto app_path = host->paths.vita / "ux0" / "app" / title_id;
        if (!std::filesystem::is_regular_file(app_path / "eboot.bin") && !nwpack::resolve(host->paths.vita, app_path / "eboot.bin").entry)
            return failure(host, NW_OFFICIAL_INVALID_ARGUMENT, "Installed title eboot.bin is missing");
        if (const auto encrypted = first_encrypted_executable(host->paths.vita, title_id); !encrypted.empty())
            return failure(host, nw_encrypted_unsupported, ("encrypted executable: " + encrypted).c_str());
        host->pending_launch.reset();
        host->runtime->reset();
        nwvita::graphics::progress.reset();host->skip_samples.clear();host->skip_samples.emplace_back(std::chrono::steady_clock::now(),0);
        nwvita::graphics::session_paused=false;
        nwvita::graphics::progress.enabled=nwvita::official::ConfigStore(host->paths.config).get(title_id).values[NWConfigPrecompileShaders]!=0;
        host->graphics_saved=std::chrono::steady_clock::now();
        if (!app::scan_apps(*host->env))
            return failure(host, NW_OFFICIAL_CORE_ERROR, "Official installed-title scan failed");
        if (!host->session->begin_launch(request))
            return failure(host, NW_OFFICIAL_CORE_ERROR, "Official title setup failed");
        LaunchRollback rollback{*host->session};
        host->env->cfg.cpu_opt = host->env->cfg.current_config.cpu_opt = NWVITA_OFFICIAL_IR_OPTIMIZER != 0;
        host->env->cfg.current_config.backend_renderer = "Vulkan";
        host->env->cfg.shader_cache = host->env->cfg.current_config.shader_cache = true;
        nwvita::official::ConfigStore(host->paths.config).load(host->env->cfg, title_id);
        if (nwvita::official::apply_region_language(host->env->cfg.current_config, host->env->io.title_id, host->env->io.content_id)) {
            LOG_INFO("{} ({}) runs with its region's language {}", host->env->io.title_id, host->env->io.content_id, host->env->cfg.current_config.sys_lang);
            lang::set_locale(host->env->cfg.current_config.locale_lang());
        }
        if (const float scale=nwvita::graphics::session_resolution.load(); scale>0)
            host->env->cfg.current_config.resolution_multiplier=scale;
        nwvita::graphics::frame_interpolation=host->env->cfg.current_config.frame_interpolation;
        host->env->cfg.cpu_opt = host->env->cfg.current_config.cpu_opt = NWVITA_OFFICIAL_IR_OPTIMIZER != 0;
        host->env->cfg.validation_layer = host->env->cfg.current_config.validation_layer = false;
        host->env->cfg.http_enable = false;
        configure_offline_web(*host->env);
        host->env->vulkan_device_info = std::make_unique<renderer::VulkanDeviceInfo>(renderer::enumerate_vulkan_devices());
        auto audio = nwvita::official::make_native_audio_adapter(host->env->audio);
        if (!audio || !audio->init()) {
            host->session->stop(app::AppSessionStopReason::LaunchFailure);
            return failure(host, NW_OFFICIAL_CORE_ERROR, "Native audio initialization failed");
        }
        host->env->audio.adapter = std::move(audio);
        host->env->audio.audio_backend = "NWNative";
        host->env->cfg.current_config.audio_backend = "NWNative";
        if (!host->session->initialize_renderer(*host->frame)
            || !host->session->initialize_runtime() || !host->session->load_and_run()) {
            host->session->stop(app::AppSessionStopReason::LaunchFailure);
            return failure(host, NW_OFFICIAL_CORE_ERROR, "Official renderer/runtime/title launch failed");
        }
        host->env->renderer->set_stretch_display(true);
        host->env->renderer->stretch_hd_pixel_perfect(false);
        rollback.committed = true;
        host->input_intercepted = false;
        update_input_block(*host);
        nwvita::official::watch_trophies(*host->env);
        host->runtime->set_active(true);
        nwvita::cpu_profile::arm_after_start();
        return NW_OFFICIAL_OK;
}

extern "C" NWOfficialResult NWOfficialVitaSetPause(NWOfficialVita *host, NWOfficialPauseReason reason, int enabled) {
    return guarded(host, [&] {
        if (reason != NW_OFFICIAL_PAUSE_USER && reason != NW_OFFICIAL_PAUSE_MENU && reason != NW_OFFICIAL_PAUSE_BACKGROUND && reason != NW_OFFICIAL_PAUSE_THERMAL)
            return NW_OFFICIAL_INVALID_ARGUMENT;
        if (reason==NW_OFFICIAL_PAUSE_BACKGROUND) nwvita::graphics::progress.suspended=enabled!=0;
        if (reason == NW_OFFICIAL_PAUSE_BACKGROUND && enabled) nwvita::state::finish_writes();
        const bool wasPaused=host->session->is_paused();
        if(enabled)clear_input(*host);
        const bool changed = host->session->set_pause_reason(static_cast<app::AppSessionPauseReason>(reason), enabled != 0);
        if(changed && enabled && !wasPaused && host->env->renderer)
            nwvita::graphics::save_cache(*host->env->renderer);
        update_input_block(*host);
        return changed ? NW_OFFICIAL_OK : NW_OFFICIAL_INVALID_STATE;
    });
}
extern "C" NWOfficialResult NWOfficialVitaSetSpeed(NWOfficialVita *host, uint32_t times) {
    return guarded(host, [&] {
        if (times < 1 || times > 10) return NW_OFFICIAL_INVALID_ARGUMENT;
        if (!host->session->is_running()) return NW_OFFICIAL_INVALID_STATE;
        nwvita::official::set_guest_speed(*host->env, times);
        return NW_OFFICIAL_OK;
    });
}
extern "C" NWOfficialResult NWOfficialVitaSetInputIntercepted(NWOfficialVita *host, int intercepted) {
    return guarded(host, [&] {
        if (intercepted) clear_input(*host);
        const bool changed = host->session->set_input_intercepted(intercepted != 0);
        if (changed) host->input_intercepted = intercepted != 0;
        update_input_block(*host);
        return changed ? NW_OFFICIAL_OK : NW_OFFICIAL_INVALID_STATE;
    });
}
extern "C" NWOfficialResult NWOfficialVitaSubmitInput(NWOfficialVita *host, const NWOfficialInput *input) {
    return guarded(host, [&] {
        if (!input || input->struct_size != sizeof(*input)) return NW_OFFICIAL_INVALID_ARGUMENT;
        if (!host->session->is_running() || host->session->is_paused() || host->input_intercepted) return NW_OFFICIAL_INVALID_STATE;
        const float axes[] = { input->left_x, input->left_y, input->right_x, input->right_y };
        for (float axis : axes) if (!std::isfinite(axis)) return NW_OFFICIAL_INVALID_ARGUMENT;
        const std::lock_guard lock(host->env->ctrl.mutex);
        auto &keyboard = host->env->ctrl.keyboard_state;
        constexpr uint32_t guest_buttons = 0x0000ffff;
        keyboard.buttons = input->buttons & guest_buttons;
        keyboard.buttons_ext = input->buttons_extended & guest_buttons;
        nwvita::official::note_pad_buttons(keyboard.buttons);
        for (size_t index = 0; index < 4; ++index) keyboard.axes[index] = std::clamp(axes[index], -1.f, 1.f);
        return NW_OFFICIAL_OK;
    });
}
extern "C" NWOfficialResult NWOfficialVitaSubmitTouch(NWOfficialVita *host, const NWOfficialTouchInput *input) {
    return guarded(host, [&] {
        if (!input) return NW_OFFICIAL_INVALID_ARGUMENT;
        nwvita::official::MappedTouch mapped;
        if (!nwvita::official::map_touch(*input, mapped)) return NW_OFFICIAL_INVALID_ARGUMENT;
        const std::lock_guard lock(host->input->mutex);
        if (host->input->blocked) return NW_OFFICIAL_INVALID_STATE;
        host->input->touch = mapped;
        return NW_OFFICIAL_OK;
    });
}
extern "C" NWOfficialResult NWOfficialVitaSubmitMotion(NWOfficialVita *host, const NWOfficialMotionInput *input) {
    return guarded(host, [&] {
        if (!input) return NW_OFFICIAL_INVALID_ARGUMENT;
        nwvita::official::MappedMotion mapped;
        if (!nwvita::official::map_motion(*input, mapped)) return NW_OFFICIAL_INVALID_ARGUMENT;
        const std::lock_guard lock(host->input->mutex);
        if (host->input->blocked) return NW_OFFICIAL_INVALID_STATE;
        if (mapped.available && host->input->motion.available && mapped.timestamp_us <= host->input->motion.timestamp_us)
            return NW_OFFICIAL_INVALID_ARGUMENT;
        host->input->motion = mapped;
        host->input->motion_fresh = true;
        return NW_OFFICIAL_OK;
    });
}
extern "C" int NWOfficialVitaIsImporting(NWOfficialVita *host) {
    (void)host;
    return 0;
}
extern "C" NWOfficialResult NWOfficialVitaGetRuntimeMetrics(NWOfficialVita *host, NWOfficialRuntimeMetrics *metrics) {
    return guarded(host, [&] {
        if (!metrics || metrics->struct_size != sizeof(*metrics)) return NW_OFFICIAL_INVALID_ARGUMENT;
        *metrics = host->runtime->snapshot();
        const auto now=std::chrono::steady_clock::now();
        if(host->session->is_running() && !nwvita::graphics::progress.active && now-host->graphics_saved>=std::chrono::minutes(2)) {
            nwvita::graphics::save_cache(*host->env->renderer);host->graphics_saved=now;
        }
        return NW_OFFICIAL_OK;
    });
}
extern "C" NWOfficialResult NWOfficialVitaGetPacing(NWOfficialVita *host, NWOfficialPacing *pacing) {
    return guarded(host, [&] {
        if (!pacing || pacing->struct_size != sizeof(*pacing)) return NW_OFFICIAL_INVALID_ARGUMENT;
        const auto &p = host->runtime->pacing;
        const auto read = [](const std::atomic<uint64_t> &value) { return value.load(std::memory_order_relaxed); };
        pacing->display_locked = host->runtime->vblank_locked.load(std::memory_order_relaxed) ? 1 : 0;
        pacing->shown = read(p.shown);
        pacing->even = read(p.even);
        pacing->uneven = read(p.uneven);
        pacing->late = read(p.late);
        for (size_t i = 0; i < 8; ++i) pacing->holds[i] = read(p.holds[i]);
        pacing->guest_frames = host->env ? read(host->env->display.frame_pacing.frames) : 0;
        pacing->guest_on_time = host->env ? read(host->env->display.frame_pacing.on_time) : 0;
        pacing->guest_vblanks = host->env ? read(host->env->display.vblank_count) : 0;
        return NW_OFFICIAL_OK;
    });
}
extern "C" NWOfficialResult NWOfficialVitaGetFrameTimes(NWOfficialVita *host, NWOfficialFrameTimes *times) {
    return guarded(host, [&] {
        if (!times || times->struct_size != sizeof(*times)) return NW_OFFICIAL_INVALID_ARGUMENT;
        const auto &t = nwvita::graphics::frame_times;
        const auto read = [](const std::atomic<uint64_t> &value) { return value.load(std::memory_order_relaxed); };
        times->frames = read(t.frames);
        times->scenes = read(t.scenes);
        times->render_passes = read(t.render_passes);
        times->pass_splits = read(t.pass_splits);
        times->command_buffers = read(t.command_buffers);
        times->command_buffer_us = read(t.command_buffer_us);
        times->frame_slot_wait_us = read(t.frame_slot_wait_us);
        times->frame_slot_wait_max_us = nwvita::graphics::frame_times.frame_slot_wait_max_us.exchange(0, std::memory_order_relaxed);
        times->gpu_sync_waits = read(t.gpu_sync_waits);
        times->gpu_sync_wait_us = read(t.gpu_sync_wait_us);
        times->guest_gpu_wait_us = read(t.guest_gpu_wait_us);
        times->drawable_wait_us = read(t.drawable_wait_us);
        return NW_OFFICIAL_OK;
    });
}
extern "C" NWOfficialResult NWOfficialVitaPollSession(NWOfficialVita *host, NWOfficialSessionEvent *event) {
    return guarded(host, [&] {
        if (!event || event->struct_size != sizeof(*event)) return NW_OFFICIAL_INVALID_ARGUMENT;
        *event = {}; event->struct_size = sizeof(*event);
        if (!host->session->is_running()) return NW_OFFICIAL_OK;
        if (!host->pending_launch) host->pending_launch = host->env->take_app_launch_request();
        if (host->pending_launch) {
            const auto &request = *host->pending_launch;
            event->type = request.reason == AppLaunchReason::ProcessExit
                ? NW_OFFICIAL_SESSION_PROCESS_EXIT : NW_OFFICIAL_SESSION_RELAUNCH_REQUIRED;
            event->exit_code = request.exit_code;
            copy_string(request.app_path, event->title_id, sizeof(event->title_id));
        } else if (host->session->stop_requested()) event->type = NW_OFFICIAL_SESSION_STOP_REQUESTED;
        else if (host->runtime->renderer_started.load(std::memory_order_acquire)
            && !host->runtime->renderer_alive.load(std::memory_order_acquire)) event->type = NW_OFFICIAL_SESSION_RENDERER_STOPPED;
        return NW_OFFICIAL_OK;
    });
}
extern "C" NWOfficialResult NWOfficialVitaStop(NWOfficialVita *host) {
    return guarded(host, [&] {
        clear_input(*host);
        host->runtime->set_active(false);
        nwvita::state::finish_writes();
        host->session->stop(app::AppSessionStopReason::UserRequest);
        host->pending_launch.reset();
        update_input_block(*host);
        if (host->frame) nwvita::cancel_capture(host->frame);
        if (!host->session->has_active_session()) nwvita::cpu_profile::dump_after_stop();
        return NW_OFFICIAL_OK;
    });
}
extern "C" NWOfficialResult NWOfficialVitaDestroy(NWOfficialVita *host) {
    if (!owner_thread(host)) return NW_OFFICIAL_INVALID_STATE;
    const auto result = NWOfficialVitaStop(host);
    if (result != NW_OFFICIAL_OK) return result;
    if (host->frame) nwvita::clear_frame_observer(host->frame);
    nwvita::official::unbind_input_mailbox(*host->env);
    nwvita::official::unbind_runtime(*host->env);
    active_host = nullptr;
    delete host;
    return NW_OFFICIAL_OK;
}
extern "C" NWOfficialResult NWOfficialVitaRequestCapture(NWOfficialVita *host, NWOfficialCaptureCallback callback, void *context) {
    return guarded(host, [&] {
        if (!callback) return NW_OFFICIAL_INVALID_ARGUMENT;
        if (!host->session->is_running()) return NW_OFFICIAL_INVALID_STATE;
        if (!host->capture) return failure(host, NW_OFFICIAL_UNSUPPORTED, "Renderer capture dispatch is not attached");
        if (!host->capture(callback, context)) return NW_OFFICIAL_CORE_ERROR;
        host->runtime->ui_frames.fetch_add(1,std::memory_order_release);
        host->env->renderer->async_flip_requested.store(true, std::memory_order_relaxed);
        nwvita::official::native_queue_wake(*host->env->renderer);
        host->runtime->gate.request_capture();
        return NW_OFFICIAL_OK;
    });
}
namespace {
NWOfficialResult run_state(NWOfficialVita *host, const char *path, bool saving) {
    return guarded(host, [&] {
        if (!path || !*path) return NW_OFFICIAL_INVALID_ARGUMENT;
        if (!host->env || !host->session->is_running() || !host->session->is_paused()) return NW_OFFICIAL_INVALID_STATE;
        auto *session = host->session.get();
        const auto resume_briefly = [session](bool run) {
            if (!run) {
                session->set_pause_reason(app::AppSessionPauseReason::Menu, true);
                return true;
            }
            if (session->set_pause_reason(app::AppSessionPauseReason::Menu, false) && !session->is_paused())
                return true;
            session->set_pause_reason(app::AppSessionPauseReason::Menu, true);
            return false;
        };
        const std::string title = host->env->io.title_id;
        const auto result = saving ? nwvita::state::save(*host->env, title, path, resume_briefly)
                                   : nwvita::state::load(*host->env, title, path, resume_briefly);
        host->last_error = result.message;
        if (result.outcome != nwvita::state::Outcome::ok)
            LOG_WARN("State {} refused: {}", saving ? "save" : "load", result.message);
        switch (result.outcome) {
        case nwvita::state::Outcome::ok: return NW_OFFICIAL_OK;
        case nwvita::state::Outcome::busy: return NW_OFFICIAL_INVALID_STATE;
        case nwvita::state::Outcome::mismatch: return NW_OFFICIAL_UNSUPPORTED;
        case nwvita::state::Outcome::storage: return NW_OFFICIAL_STORAGE_ERROR;
        case nwvita::state::Outcome::failed: break;
        }
        return NW_OFFICIAL_CORE_ERROR;
    });
}
}
extern "C" NWOfficialResult NWOfficialVitaSaveState(NWOfficialVita *host, const char *path) {
    return run_state(host, path, true);
}
extern "C" NWOfficialResult NWOfficialVitaLoadState(NWOfficialVita *host, const char *path) {
    return run_state(host, path, false);
}
extern "C" const char *NWOfficialVitaStateRevision(void) {
    return nwvita::state::revision();
}
extern "C" size_t NWOfficialVitaCopyLastError(NWOfficialVita *host, char *error, size_t capacity) {
    if (!owner_thread(host)) return 0;
    return copy_string(host->last_error, error, capacity);
}
namespace nwvita::official {
static bool text_entry_ready(NWOfficialVita *host) {
    return owner_thread(host) && host->env && host->session->is_running() && !host->session->is_paused();
}
bool text_entry_state(NWOfficialVita *host, TextEntryState &state) {
    state = {};
    if (!text_entry_ready(host)) return false;
    auto &env = *host->env;
    const std::lock_guard dialog_lock(env.common_dialog.mutex);
    state.dialog = is_ime_dialog_active(env);
    state.active = state.dialog || env.ime.state;
    if (!state.active) return true;
    state.multiline = state.dialog ? env.common_dialog.ime.multiline : (env.ime.param.option & SCE_IME_OPTION_MULTILINE) != 0;
    const std::lock_guard lock(env.ime.mutex);
    state.max_length = state.dialog ? env.common_dialog.ime.max_length : env.ime.param.maxTextLength;
    state.text = env.ime.str;
    if (env.ime.edit_text.preeditLength > 0 && env.ime.edit_text.preeditIndex + env.ime.edit_text.preeditLength <= state.text.size())
        state.text.erase(env.ime.edit_text.preeditIndex, env.ime.edit_text.preeditLength);
    return true;
}
bool text_entry_replace(NWOfficialVita *host, const std::u16string &text) {
    if (!text_entry_ready(host) || !is_any_ime_active(*host->env)) return false;
    auto &ime = host->env->ime;
    const std::lock_guard lock(ime.mutex);
    if (ime.edit_text.preeditLength > 0) ime_set_preedit(ime, u"");
    size_t prefix = 0;
    while (prefix < ime.str.size() && prefix < text.size() && ime.str[prefix] == text[prefix]) ++prefix;
    if (prefix == ime.str.size() && prefix == text.size()) return true;
    ime.str.erase(prefix);
    ime.edit_text.caretIndex = ime.caretIndex = static_cast<uint32_t>(prefix);
    ime.edit_text.preeditIndex = ime.edit_text.caretIndex;
    ime.edit_text.preeditLength = 0;
    ime.edit_text.editIndex = ime.edit_text.caretIndex;
    ime.edit_text.editLengthChange = 0;
    ime.event_id = SCE_IME_EVENT_UPDATE_TEXT;
    ime_commit_text(ime, text.substr(prefix));
    return true;
}
bool text_entry_submit(NWOfficialVita *host) {
    return text_entry_ready(host) && submit_current_ime(*host->env);
}
EmuEnvState *system_ui_env(NWOfficialVita *host) {
    return text_entry_ready(host) ? host->env.get() : nullptr;
}
bool system_ui_input_blocked(NWOfficialVita *host) {
    return host->session->is_paused() || host->input_intercepted;
}
uint64_t system_ui_guest_frames(NWOfficialVita *host) {
    return host->runtime->guest_frames.load(std::memory_order_relaxed);
}
bool native_motion_poll_allowed(NWOfficialVita *host) {
    return owner_thread(host) && host->session->is_running() && !host->session->is_paused() && !host->input_intercepted;
}
bool attach_frame_host(NWOfficialVita *host, renderer::FrameHost *frame) {
    if (!owner_thread(host) || host->session->has_active_session()) return false;
    if (host->frame) nwvita::clear_frame_observer(host->frame);
    host->frame = frame;
    if (frame) nwvita::set_frame_observer(frame, host->runtime.get(),
        [](void *context, int width, int height) {
            static_cast<RuntimeState *>(context)->gate.set_drawable(width > 0 && height > 0);
        }, [](void *context) {
            auto *runtime=static_cast<RuntimeState *>(context);
            if (runtime->presentation.auxiliaryOnly) runtime->ui_presents.fetch_add(1,std::memory_order_relaxed);
            runtime->presentation.presented();
            runtime->presents.fetch_add(1, std::memory_order_relaxed);
            runtime->present_stamp.note(static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()));
        });
    bind_runtime(*host->env, *host->runtime, frame);
    host->runtime->gate.set_drawable(frame && frame->drawable_width() > 0 && frame->drawable_height() > 0);
    host->capture = frame ? CaptureDispatch([frame](NWOfficialCaptureCallback callback, void *context) {
        return nwvita::request_capture(frame, callback, context);
    }) : CaptureDispatch{};
    return true;
}
bool set_capture_dispatch(NWOfficialVita *host, CaptureDispatch capture) {
    if (!owner_thread(host) || host->session->has_active_session()) return false;
    host->capture = std::move(capture);
    return true;
}
}

namespace nwvita::official {
EnergyCounters energy_counters(NWOfficialVita *host) {
    EnergyCounters result;
    if (!owner_thread(host)) return result;
    result.cpu.mainValid=host->runtime->main_clock.read(result.cpu.mainNS);
    result.cpu.renderValid=host->runtime->render_clock.read(result.cpu.renderNS);
    result.uiFrames=host->runtime->ui_frames.load(std::memory_order_relaxed);
    result.uiPresents=host->runtime->ui_presents.load(std::memory_order_relaxed);
    return result;
}
}

namespace {
void refresh_ios_configuration(NWOfficialVita *host) {
    auto &cfg=host->env->cfg;
    const auto previous=cfg.current_config;
    const bool running=host->session->has_active_session();
    nwvita::official::ConfigStore(host->paths.config).load(cfg,running?host->env->io.app_path:"");
    if (running) {
#define KEEP(n,k,m,d,l,h,r) if (r) cfg.current_config.m=previous.m;
        NW_CONFIG_SHARED(KEEP)
        NW_CONFIG_SHARED_V25(KEEP)
        NW_CONFIG_SHARED_V26(KEEP)
        NW_CONFIG_SHARED_V27(KEEP)
#undef KEEP
        nwvita::official::apply_region_language(cfg.current_config,host->env->io.title_id,host->env->io.content_id);
    }
    cfg.cpu_opt=cfg.current_config.cpu_opt=NWVITA_OFFICIAL_IR_OPTIMIZER!=0;
    if (running) nwvita::graphics::frame_interpolation=cfg.current_config.frame_interpolation;
    cfg.current_config.audio_backend="NWNative";
    app::apply_runtime_settings(*host->env);
    limit_diagnostics(cfg);
    if (host->env->renderer) {
        host->env->renderer->set_stretch_display(true);
        host->env->renderer->stretch_hd_pixel_perfect(false);
    }
    logging::set_level(static_cast<spdlog::level::level_enum>(cfg.log_level));
}
}
extern "C" int NWOfficialConfigGet(NWOfficialVita *host,const char *title,NWOfficialConfigValues *out,char *error,size_t capacity) {
    auto result=guarded(host,[&] {
        if (!title || !out || out->struct_size!=sizeof(*out)) return NW_OFFICIAL_INVALID_ARGUMENT;
        *out=nwvita::official::ConfigStore(host->paths.config).get(title);
        return NW_OFFICIAL_OK;
    });
    copy_string(host?host->last_error:"Invalid host",error,capacity);return result;
}
extern "C" int NWOfficialConfigSet(NWOfficialVita *host,const char *title,NWOfficialConfigKey key,double value,char *error,size_t capacity) {
    auto result=guarded(host,[&] {
        if (!title) return NW_OFFICIAL_INVALID_ARGUMENT;
        nwvita::official::ConfigStore(host->paths.config).set(title,key,value);
        refresh_ios_configuration(host);return NW_OFFICIAL_OK;
    });
    copy_string(host?host->last_error:"Invalid host",error,capacity);return result;
}
extern "C" int NWOfficialConfigResetGame(NWOfficialVita *host,const char *title,char *error,size_t capacity) {
    auto result=guarded(host,[&] {
        if (!title) return NW_OFFICIAL_INVALID_ARGUMENT;
        nwvita::official::ConfigStore(host->paths.config).reset_game(title);
        refresh_ios_configuration(host);return NW_OFFICIAL_OK;
    });
    copy_string(host?host->last_error:"Invalid host",error,capacity);return result;
}

extern "C" int NWOfficialGetGraphicsMetrics(NWOfficialVita *host,NWOfficialGraphicsMetrics *out) {
    if(!owner_thread(host)||!out)return NW_OFFICIAL_INVALID_ARGUMENT;
    auto &p=nwvita::graphics::progress;
    const auto now=std::chrono::steady_clock::now();const auto skips=p.skips.load(std::memory_order_relaxed);
    host->skip_samples.emplace_back(now,skips);
    while(host->skip_samples.size()>1 && now-host->skip_samples[1].first>=std::chrono::seconds(60)) host->skip_samples.pop_front();
    const uint64_t baseline=host->skip_samples.empty()?0:host->skip_samples.front().second;
    *out={skips,skips>=baseline?skips-baseline:0,p.shaders.load(),p.pipelines.load(),p.done.load(),p.total.load(),p.nanoseconds.load()/1e9,uint32_t(p.active.load())};return NW_OFFICIAL_OK;
}
extern "C" int NWOfficialGetAudioMetrics(NWOfficialVita *host,NWOfficialAudioMetrics *out) {
    if(!owner_thread(host)||!out)return NW_OFFICIAL_INVALID_ARGUMENT;
    const auto &a=nwvita::official::audio_diagnostics;constexpr auto relaxed=std::memory_order_relaxed;
    *out={a.underrun_frames.load(relaxed),a.failures.load(relaxed),a.last_status.load(relaxed),a.queue_frames.load(relaxed),
          a.session_active.load(relaxed),a.session_playback.load(relaxed)};return NW_OFFICIAL_OK;
}
extern "C" int NWOfficialSkipGraphicsPreparation(NWOfficialVita *host) {
    if(!owner_thread(host))return NW_OFFICIAL_INVALID_ARGUMENT;
    nwvita::graphics::progress.skip=true;return NW_OFFICIAL_OK;
}
extern "C" int NWOfficialClearGraphicsCache(NWOfficialVita *host,const char *title,char *error,size_t capacity) {
    const auto result=guarded(host,[&] {
        if(!title||!nwvita::official::valid_title_id(title)) return NW_OFFICIAL_INVALID_ARGUMENT;
        if(host->session->has_active_session() && host->env->io.app_path==title) {
            nwvita::graphics::disable_disk_cache(*host->env->renderer);
        }
        const std::lock_guard disk_lock(nwvita::graphics::disk_mutex);
        std::filesystem::remove_all(host->paths.cache/"shaders"/title);
        return NW_OFFICIAL_OK;
    });copy_string(host->last_error,error,capacity);return result;
}
