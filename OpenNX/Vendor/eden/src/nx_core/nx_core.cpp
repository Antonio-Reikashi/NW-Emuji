// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <map>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#ifdef __APPLE__
#include <TargetConditionals.h>
#include <mach/mach.h>
#if TARGET_OS_IPHONE
#include <os/proc.h>
#endif
#endif

#include "common/cityhash.h"
#include "common/scope_exit.h"
#include "common/fs/path_util.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/settings_input.h"
#include "common/string_util.h"
#include "core/core.h"
#include "core/core_timing.h"
#include "core/cpu_manager.h"
#include "core/file_sys/control_metadata.h"
#include "core/file_sys/nup_archive.h"
#include "core/file_sys/nup_compressed.h"
#include "core/file_sys/registered_cache.h"
#include "core/file_sys/vfs/vfs_real.h"
#include "core/hle/kernel/k_process.h"
#include "core/frontend/applets/software_keyboard.h"
#include "core/hle/service/am/applet_manager.h"
#include "core/hle/service/am/frontend/applets.h"
#include "core/hle/service/filesystem/filesystem.h"
#include "core/loader/exefs_dir.h"
#include "core/loader/loader.h"
#include "core/loader/nro.h"
#include "core/perf_stats.h"
#include "hid_core/hid_core.h"
#include "hid_core/hid_util.h"
#include "input_common/drivers/touch_screen.h"
#include "input_common/drivers/virtual_gamepad.h"
#include "input_common/main.h"
#include "core/savestate/ipc_journal.h"
#include "core/savestate/savestate.h"
#include "nx_core/nx_core.h"
#include "nx_core/nw_shader_iostore.h"
#include "nx_core/nw_thermal.h"
#include "video_core/fence_options.h"
#include "video_core/frame_skip.h"
#include "video_core/capture.h"
#include "video_core/gpu.h"
#include "video_core/shader_notify.h"
#include "video_core/rasterizer_interface.h"
#include "video_core/renderer_base.h"
#include "video_core/textures/decoders.h"

#include "common/frontend/emu_window.h"
#include "common/frontend/graphics_context.h"

namespace {

std::mutex error_lock;
std::string last_error;

int Fail(int code, std::string message) {
    LOG_ERROR(Frontend, "{}", message);
    Common::Log::Stop();
    std::scoped_lock lk{error_lock};
    last_error = std::move(message);
    return code;
}

void CopyText(char* out, std::size_t capacity, std::string_view text) {
    const std::size_t n = std::min(capacity - 1, text.size());
    std::memcpy(out, text.data(), n);
    out[n] = '\0';
}

class NullContext final : public Core::Frontend::GraphicsContext {};

class Window final : public Core::Frontend::EmuWindow {
public:
    Window() {
        window_info.type = Core::Frontend::WindowSystemType::Cocoa;
    }

    void SetSurface(void* layer, u32 width, u32 height, float scale) {
        window_info.render_surface = layer;
        window_info.render_surface_scale = scale;
        if (width != 0 && height != 0) {
            UpdateCurrentFramebufferLayout(width, height);
        }
    }

    std::unique_ptr<Core::Frontend::GraphicsContext> CreateSharedContext() const override {
        return std::make_unique<NullContext>();
    }
    bool IsShown() const override {
        return true;
    }
};

void MapPlayerOneToVirtualPad(bool docked) {
    static constexpr std::array<int, Settings::NativeButton::NumButtons> virtual_button = {
        0,  1,  2,  3,  4,  5,  6,  7,  8,  9,  10, 11,
        12, 13, 14, 15,
        16, 17, 18, 19, 16, 17,
    };
    auto& players = Settings::values.players.GetValue();
    for (auto& player : players) {
        player.connected = false;
    }
    const auto map = [&](std::size_t index, Settings::ControllerType type, bool connected) {
        auto& player = players[index];
        player.connected = connected;
        player.controller_type = type;
        for (int i = 0; i < Settings::NativeButton::NumButtons; ++i) {
            player.buttons[i] = "engine:virtual_gamepad,port:0,button:" +
                                std::to_string(virtual_button[i]);
        }
        player.analogs[Settings::NativeAnalog::LStick] =
            "engine:virtual_gamepad,port:0,axis_x:0,axis_y:1,deadzone:0.0,range:1.0";
        player.analogs[Settings::NativeAnalog::RStick] =
            "engine:virtual_gamepad,port:0,axis_x:2,axis_y:3,deadzone:0.0,range:1.0";
    };
    const std::size_t handheld = Service::HID::NpadIdTypeToIndex(Core::HID::NpadIdType::Handheld);
    map(0, Settings::ControllerType::ProController, docked);
    map(handheld, Settings::ControllerType::Handheld, !docked);
}

std::mutex text_lock;
nxc_text_fn text_handler = nullptr;
void* text_context = nullptr;
class TextInput;
TextInput* text_input = nullptr;

class TextInput final : public Core::Frontend::SoftwareKeyboardApplet {
public:
    TextInput() {
        std::scoped_lock lk{text_lock};
        text_input = this;
    }
    ~TextInput() override {
        std::scoped_lock lk{text_lock};
        if (text_input == this) {
            text_input = nullptr;
        }
    }

    void Close() const override {
        Ask(nullptr);
    }

    void InitializeKeyboard(bool is_inline_, Core::Frontend::KeyboardInitializeParameters parameters_,
                            SubmitNormalCallback normal_, SubmitInlineCallback inline_) override {
        std::scoped_lock lk{text_lock};
        is_inline = is_inline_;
        if (is_inline) {
            submit_inline = std::move(inline_);
        } else {
            submit_normal = std::move(normal_);
        }
        parameters = std::move(parameters_);
        open = false;
    }

    void ShowNormalKeyboard() const override {
        Show(parameters.max_text_length, parameters.min_text_length, {});
    }

    void ShowTextCheckDialog(Service::AM::Frontend::SwkbdTextCheckResult result,
                             std::u16string message) const override {
        using Service::AM::Frontend::SwkbdTextCheckResult;
        if (result == SwkbdTextCheckResult::Confirm) {
            SubmitNormalCallback callback;
            std::u16string text;
            {
                std::scoped_lock lk{text_lock};
                callback = submit_normal;
                text = last_text;
            }
            if (callback) {
                callback(Service::AM::Frontend::SwkbdResult::Ok, text, true);
            }
            return;
        }
        Show(parameters.max_text_length, parameters.min_text_length, Common::UTF16ToUTF8(message));
    }

    void ShowInlineKeyboard(Core::Frontend::InlineAppearParameters appear) const override {
        Show(appear.max_text_length, appear.min_text_length, {});
    }

    void HideInlineKeyboard() const override {
        Ask(nullptr);
    }

    void InlineTextChanged(Core::Frontend::InlineTextParameters text) const override {
        SubmitInlineCallback callback;
        {
            std::scoped_lock lk{text_lock};
            last_text = text.input_text;
            callback = submit_inline;
        }
        if (callback) {
            callback(Service::AM::Frontend::SwkbdReplyType::ChangedString, text.input_text,
                     text.cursor_position);
        }
    }

    void ExitKeyboard() const override {
        Ask(nullptr);
    }

    bool Submit(const char* text) {
        using namespace Service::AM::Frontend;
        SubmitNormalCallback normal;
        SubmitInlineCallback inline_callback;
        bool inline_now = false;
        std::u16string value = text ? Common::UTF8ToUTF16(text) : std::u16string{};
        {
            std::scoped_lock lk{text_lock};
            if (!open) {
                return false;
            }
            open = false;
            inline_now = is_inline;
            normal = submit_normal;
            inline_callback = submit_inline;
            if (text) {
                last_text = value;
            }
        }
        if (inline_now) {
            if (!inline_callback) {
                return false;
            }
            if (!text) {
                inline_callback(SwkbdReplyType::DecidedCancel, {}, 0);
                return true;
            }
            const auto length = static_cast<s32>(value.size());
            inline_callback(SwkbdReplyType::ChangedString, value, length);
            inline_callback(SwkbdReplyType::DecidedEnter, value, length);
            return true;
        }
        if (!normal) {
            return false;
        }
        normal(text ? SwkbdResult::Ok : SwkbdResult::Cancel, value, false);
        return true;
    }

private:
    void Show(u32 max_length, u32 min_length, const std::string& message) const {
        const std::string header = Common::UTF16ToUTF8(parameters.header_text);
        const std::string sub = message.empty() ? Common::UTF16ToUTF8(parameters.sub_text) : message;
        const std::string guide = Common::UTF16ToUTF8(parameters.guide_text);
        const std::string initial = Common::UTF16ToUTF8(last_text.empty() ? parameters.initial_text : last_text);
        const std::string ok = Common::UTF16ToUTF8(parameters.ok_text);
        nxc_text_request request{
            .header = header.c_str(),
            .sub = sub.c_str(),
            .guide = guide.c_str(),
            .initial = initial.c_str(),
            .ok = ok.c_str(),
            .max_length = max_length,
            .min_length = min_length,
            .password = parameters.password_mode != Service::AM::Frontend::SwkbdPasswordMode::Disabled ? 1 : 0,
            .cancel_allowed = parameters.disable_cancel_button ? 0 : 1,
            .is_inline = is_inline ? 1 : 0,
            .refused = message.empty() ? 0 : 1,
        };
        {
            std::scoped_lock lk{text_lock};
            open = true;
        }
        Ask(&request);
    }

    static void Ask(const nxc_text_request* request) {
        nxc_text_fn handler;
        void* context;
        {
            std::scoped_lock lk{text_lock};
            handler = text_handler;
            context = text_context;
        }
        if (handler) {
            handler(context, request);
        } else if (request) {
            LOG_WARNING(Frontend, "the game asks for text and the app has no text field");
        }
    }

    Core::Frontend::KeyboardInitializeParameters parameters;
    SubmitNormalCallback submit_normal;
    SubmitInlineCallback submit_inline;
    bool is_inline = false;
    mutable bool open = false;
    mutable std::u16string last_text;
};

struct Session {
    std::shared_ptr<FileSys::RealVfsFilesystem> vfs = std::make_shared<FileSys::RealVfsFilesystem>();
    std::unique_ptr<Window> window = std::make_unique<Window>();
    InputCommon::InputSubsystem input;
    std::optional<Core::System> system_holder{std::in_place};
    Core::System& system = *system_holder;

    std::mutex lock;
    std::condition_variable wake;
    bool running = false;
    bool stop_requested = false;
    std::optional<int> next_program;
    std::string graphics_failure;
    std::string program_failure;
    bool in_run = false;
    bool paused = false;
    std::atomic<bool> on_hold{false};
    std::atomic<u32> holds{0};
    std::optional<Settings::ResolutionSetup> resolution_request;
    std::atomic<u32> buttons{0};
    std::stop_source preload_stop;
    std::stop_source preload_cut;
    std::atomic<double> fps{0.0};
    std::atomic<double> speed{0.0};
    std::atomic<double> frame_ms{0.0};
    std::jthread sampler;
    std::mutex use_lock;
    std::condition_variable use_done;
    int uses = 0;
    bool uses_open = false;
    std::atomic<bool> ending{false};
    Core::SaveState::PendingLoadPtr pending_state;
    bool restart_for_state = false;
    bool applying_state = false;
    bool saving_state = false;
    bool pause_wanted = false;
    std::chrono::steady_clock::time_point load_asked{};
    std::atomic<bool> state_load_failed{false};
};

std::mutex session_lock;
std::unique_ptr<Session> session;

class GameUse {
public:
    GameUse() {
        std::scoped_lock lk{session_lock};
        if (session) {
            std::scoped_lock use{session->use_lock};
            if (session->uses_open) {
                ++session->uses;
                game = session.get();
            }
        }
    }
    ~GameUse() {
        End();
    }
    GameUse(const GameUse&) = delete;
    GameUse& operator=(const GameUse&) = delete;

    void End() {
        if (Session* s = std::exchange(game, nullptr)) {
            std::scoped_lock lk{s->use_lock};
            --s->uses;
            s->use_done.notify_all();
        }
    }
    Session* Game() const {
        return game;
    }

private:
    Session* game{};
};

void OpenUses(Session& s) {
    std::scoped_lock lk{s.use_lock};
    s.ending = false;
    s.uses_open = true;
}

void CloseUses(Session& s) {
    std::unique_lock lk{s.use_lock};
    s.ending = true;
    s.uses_open = false;
    s.use_done.wait(lk, [&s] { return s.uses == 0; });
}

Settings::ResolutionSetup ResolutionSetupFor(float scale) {
    return scale <= 0.5f    ? Settings::ResolutionSetup::Res1_2X
           : scale <= 0.75f ? Settings::ResolutionSetup::Res3_4X
           : scale <= 1.0f  ? Settings::ResolutionSetup::Res1X
           : scale <= 1.5f  ? Settings::ResolutionSetup::Res3_2X
                            : Settings::ResolutionSetup::Res2X;
}

#ifdef __APPLE__
class ThreadClock {
public:
    std::string Report(double interval_s) {
        std::map<u64, std::pair<std::string, u64>> now;
        std::map<std::string, int> priority;
        thread_act_array_t threads{};
        mach_msg_type_number_t count = 0;
        if (task_threads(mach_task_self(), &threads, &count) != KERN_SUCCESS) {
            return "threads unavailable";
        }
        for (mach_msg_type_number_t i = 0; i < count; ++i) {
            thread_identifier_info_data_t id{};
            mach_msg_type_number_t id_count = THREAD_IDENTIFIER_INFO_COUNT;
            thread_extended_info_data_t info{};
            mach_msg_type_number_t info_count = THREAD_EXTENDED_INFO_COUNT;
            if (thread_info(threads[i], THREAD_IDENTIFIER_INFO, reinterpret_cast<thread_info_t>(&id),
                            &id_count) == KERN_SUCCESS &&
                thread_info(threads[i], THREAD_EXTENDED_INFO, reinterpret_cast<thread_info_t>(&info),
                            &info_count) == KERN_SUCCESS) {
                const std::string name = info.pth_name[0] != '\0' ? info.pth_name : i == 0 ? "main" : "unnamed";
                now[id.thread_id] = {name, info.pth_user_time + info.pth_system_time};
                int& top = priority[name];
                top = std::max(top, int(info.pth_priority));
            }
            mach_port_deallocate(mach_task_self(), threads[i]);
        }
        vm_deallocate(mach_task_self(), reinterpret_cast<vm_address_t>(threads), count * sizeof(thread_t));

        std::map<std::string, double> busy;
        double total = 0.0;
        for (const auto& [id, entry] : now) {
            const auto previous = last.find(id);
            const u64 before = previous != last.end() ? previous->second.second : 0;
            const double share = double(entry.second - std::min(before, entry.second)) / 1e9 / interval_s * 100.0;
            total += share;
            busy[entry.first] += share;
        }
        last = std::move(now);
        std::string text;
        for (const auto& [name, share] : busy) {
            if (share >= 1.0) {
                text += std::format("{} {:.0f}%/p{} ", name, share, priority[name]);
            }
        }
        return text + std::format("(all {:.0f}%)", total);
    }

private:
    std::map<u64, std::pair<std::string, u64>> last;
};

u64 FootprintBytes() {
    task_vm_info_data_t info{};
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) !=
        KERN_SUCCESS) {
        return 0;
    }
    return info.phys_footprint;
}
#endif

Session* Current() {
    std::scoped_lock lk{session_lock};
    return session.get();
}

bool CpuBackendAvailable(const Kernel::KProcess* process) {
#if defined(__APPLE__) && defined(NX_APP_FRAMEWORK)
    return process && Settings::values.cpu_backend.GetValue() == Settings::CpuBackend::Interpreter;
#else
    (void)process;
    return true;
#endif
}

int FailQuietly(int code, const char* message) noexcept {
    try {
        return Fail(code, message);
    } catch (...) {
        return code;
    }
}

template <typename F>
int WithoutThrowing(F&& call) noexcept {
    try {
        return call();
    } catch (const std::bad_alloc&) {
        return FailQuietly(NXC_E_STATE_MEMORY, "out of memory");
    } catch (const std::filesystem::filesystem_error& e) {
        return FailQuietly(NXC_E_STATE_STORAGE, e.what());
    } catch (const std::exception& e) {
        return FailQuietly(NXC_E_STATE, e.what());
    } catch (...) {
        return FailQuietly(NXC_E_STATE, "unknown error");
    }
}

}

namespace {

bool IsFolder(const std::string& path) {
    std::error_code ec;
    return std::filesystem::is_directory(path, ec);
}

FileSys::VirtualFile OpenProgramFile(FileSys::RealVfsFilesystem& fs, const std::string& path) {
    if (IsFolder(path)) {
        return nullptr;
    }
    return fs.OpenFile(path, FileSys::OpenMode::Read);
}

std::string RefusedContainer(const FileSys::VirtualFile& file) {
    if (!file) {
        return "cannot open the file";
    }
    std::array<u8, 4> head{};
    std::array<u8, 4> card{};
    file->Read(head.data(), head.size(), 0);
    file->Read(card.data(), card.size(), 0x100);
    if (std::memcmp(head.data(), "PFS0", 4) == 0 || std::memcmp(card.data(), "HEAD", 4) == 0) {
        return "encrypted container: only unencrypted programs (NUP, ZNUP, NRO, NSO) can be opened";
    }
    return "not a Switch program this app can start (NUP, ZNUP, NRO or NSO)";
}

std::unique_ptr<Loader::AppLoader> HomebrewLoader(const FileSys::VirtualFile& file) {
    if (!file) {
        return nullptr;
    }
    if (Loader::AppLoader_NRO::IdentifyType(file) == Loader::FileType::NRO) {
        return std::make_unique<Loader::AppLoader_NRO>(file);
    }
    if (Loader::AppLoader_ExeFs::IdentifyType(file) == Loader::FileType::ExeFs) {
        return std::make_unique<Loader::AppLoader_ExeFs>(file);
    }
    return nullptr;
}

int ProbeHomebrew(const std::string& path, nxc_title* out, uint8_t* icon, uint32_t icon_capacity) {
    FileSys::RealVfsFilesystem fs;
    const auto file = OpenProgramFile(fs, path);
    const auto loader = HomebrewLoader(file);
    if (!loader) {
        CopyText(out->error, sizeof(out->error), RefusedContainer(file));
        return NXC_E_CONTAINER;
    }
    u64 program_id = 0;
    if (loader->ReadProgramId(program_id) == Loader::ResultStatus::Success) {
        out->program_id = program_id;
    }
    std::string title;
    loader->ReadTitle(title);
    FileSys::NACP nacp;
    if (loader->ReadControlData(nacp) == Loader::ResultStatus::Success) {
        CopyText(out->display_version, sizeof(out->display_version), nacp.GetVersionString());
    }
    if (title.empty()) {
        title = std::filesystem::path{path}.stem().string();
    }
    CopyText(out->title, sizeof(out->title), title);
    out->package_count = 1;
    out->file_count = 1;
    out->content_bytes = file->GetSize();
    std::vector<u8> icon_bytes;
    loader->ReadIcon(icon_bytes);
    if (icon && !icon_bytes.empty() && icon_capacity >= icon_bytes.size()) {
        std::memcpy(icon, icon_bytes.data(), icon_bytes.size());
        out->icon_size = u32(icon_bytes.size());
    }
    return NXC_OK;
}

std::string& SdDirectory() {
    static std::string directory;
    return directory;
}

bool IsPackagePath(const char* path) {
    if (IsFolder(path)) {
        return false;
    }
    FileSys::RealVfsFilesystem fs;
    const auto file = fs.OpenFile(path, FileSys::OpenMode::Read);
    return !file || FileSys::Nup::Archive::HasSignature(file);
}

}

extern "C" {

int nxc_unencrypted_only(void) {
    return 1;
}

int nxc_set_sd_directory(const char* path) {
    std::scoped_lock lk{session_lock};
    if (session) {
        return Fail(NXC_E_STATE, "set the SD card folder before the session is created");
    }
    SdDirectory() = path ? path : "";
    return NXC_OK;
}

int nxc_probe(const char* path, nxc_title* out, uint8_t* icon, uint32_t icon_capacity) {
    if (!path || !out) {
        return NXC_E_ARGUMENT;
    }
    *out = {};
    if (!IsPackagePath(path)) {
        return WithoutThrowing([&] { return ProbeHomebrew(path, out, icon, icon_capacity); });
    }
    FileSys::RealVfsFilesystem fs;
    const auto file = fs.OpenFile(path, FileSys::OpenMode::Read);
    std::string error = "cannot open the file";
    const auto archive = file ? FileSys::Nup::Archive::Open(file, &error) : nullptr;
    if (!archive) {
        CopyText(out->error, sizeof(out->error), error);
        return NXC_E_CONTAINER;
    }
    const auto* program = archive->ProgramPackage();
    out->program_id = program ? program->title_id : 0;
    for (const auto& p : archive->Packages()) {
        out->version = std::max(out->version, p.version);
    }
    out->package_count = u32(archive->Packages().size());
    out->file_count = archive->FileCount();
    out->content_bytes = archive->TotalContentSize();

    std::string title;
    std::vector<u8> icon_bytes;
    if (const auto control = archive->ProgramSideDirectory("control")) {
        if (const auto nacp_file = control->GetFile("control.nacp")) {
            FileSys::NACP nacp{nacp_file};
            title = nacp.GetApplicationName();
            if (out->display_version[0] == '\0') {
                CopyText(out->display_version, sizeof(out->display_version),
                         nacp.GetVersionString());
            }
        }
        for (const auto& language : FileSys::LANGUAGE_NAMES) {
            if (const auto f = control->GetFile("icon_" + std::string(language) + ".dat")) {
                icon_bytes = f->ReadAllBytes();
                break;
            }
        }
    }
    if (title.empty()) {
        if (const auto* name = archive->ApplicationMeta(FileSys::Nup::MetaType::TitleName)) {
            title.assign(name->begin(), name->end());
        }
    }
    if (const auto* version = archive->ApplicationMeta(FileSys::Nup::MetaType::DisplayVersion)) {
        CopyText(out->display_version, sizeof(out->display_version),
                 std::string_view{reinterpret_cast<const char*>(version->data()), version->size()});
    }
    if (icon_bytes.empty()) {
        if (const auto* record = archive->ApplicationMeta(FileSys::Nup::MetaType::Icon)) {
            icon_bytes = *record;
        }
    }
    CopyText(out->title, sizeof(out->title), title);
    if (icon && icon_capacity >= icon_bytes.size()) {
        std::memcpy(icon, icon_bytes.data(), icon_bytes.size());
        out->icon_size = u32(icon_bytes.size());
    }
    return NXC_OK;
}

int nxc_verify(const char* path, nxc_progress_fn progress, void* ctx, const volatile int* cancel) {
    if (!path) {
        return NXC_E_ARGUMENT;
    }
    if (!IsPackagePath(path)) {
        FileSys::RealVfsFilesystem fs;
        const auto file = OpenProgramFile(fs, path);
        return HomebrewLoader(file) ? NXC_OK : Fail(NXC_E_CONTAINER, RefusedContainer(file));
    }
    FileSys::RealVfsFilesystem fs;
    const auto file = fs.OpenFile(path, FileSys::OpenMode::Read);
    std::string error = "cannot open the file";
    const auto archive = file ? FileSys::Nup::Archive::Open(file, &error) : nullptr;
    if (!archive) {
        return Fail(NXC_E_CONTAINER, error);
    }
    const bool ok = archive->VerifyAll(
        [&](u64 done, u64 total) {
            if (progress) {
                progress(ctx, NXC_STAGE_OPEN, u32(done >> 20), u32(total >> 20));
            }
            return !(cancel && *cancel);
        },
        &error);
    if (!ok) {
        return Fail(cancel && *cancel ? NXC_E_STOPPED : NXC_E_CONTAINER, error);
    }
    return NXC_OK;
}

int nxc_compress(const char* source, const char* destination, int level, int threads,
                 nxc_pack_progress_fn progress, void* ctx, nxc_pack_result* result) {
    if (!source || !destination) {
        return NXC_PACK_UNSUPPORTED;
    }
    FileSys::Nup::PackOptions options;
    if (level > 0) {
        options.level = level;
    }
    if (threads > 0) {
        options.threads = threads;
    }
    FileSys::Nup::PackResult packed;
    const auto status = FileSys::Nup::Compress(
        source, destination, options,
        [&](u64 done, u64 total) { return !progress || progress(ctx, done, total) != 0; }, &packed);
    if (status == FileSys::Nup::PackStatus::Ok && result) {
        result->input_bytes = packed.input_bytes;
        result->output_bytes = packed.output_bytes;
        std::memcpy(result->digest, packed.digest.data(), sizeof(result->digest));
        result->blocks = packed.blocks;
    }
    return int(status);
}

int nxc_compress_verify(const char* path, const nxc_pack_result* expected,
                        nxc_pack_progress_fn progress, void* ctx) {
    if (!path) {
        return NXC_PACK_VERIFY_FAILED;
    }
    FileSys::Nup::PackResult wanted;
    if (expected) {
        wanted.input_bytes = expected->input_bytes;
        wanted.output_bytes = expected->output_bytes;
        std::memcpy(wanted.digest.data(), expected->digest, wanted.digest.size());
        wanted.blocks = expected->blocks;
    }
    return int(FileSys::Nup::VerifyCompressed(
        path, expected ? &wanted : nullptr,
        [&](u64 done, u64 total) { return !progress || progress(ctx, done, total) != 0; }));
}

int nxc_compress_estimate(const char* source, uint64_t* estimated_bytes) {
    if (!source || !estimated_bytes) {
        return NXC_PACK_UNSUPPORTED;
    }
    u64 estimate = 0;
    const auto status =
        FileSys::Nup::EstimateCompressed(source, FileSys::Nup::PackOptions{}, 64, &estimate);
    *estimated_bytes = estimate;
    return int(status);
}

int nxc_create(const nxc_options* options) {
    if (!options || !options->user_dir) {
        return NXC_E_ARGUMENT;
    }
    std::scoped_lock lk{session_lock};
    if (session) {
        return Fail(NXC_E_STATE, "a session already exists");
    }
    Common::FS::SetAppDirectory(options->user_dir);
    if (!SdDirectory().empty()) {
        std::error_code ec;
        std::filesystem::create_directories(SdDirectory(), ec);
        Common::FS::SetEdenPath(Common::FS::EdenPath::SDMCDir, SdDirectory());
    }
    static std::once_flag logging;
    std::call_once(logging, [] {
        Common::Log::Initialize();
        Common::Log::Start();
    });
    if (options->vulkan_path) {
        setenv("LIBVULKAN_PATH", options->vulkan_path, 1);
    }

    FileSys::Nup::Options nup = FileSys::Nup::GetOptions();
    if (options->cache_dir) {
        nup.cache_directory = options->cache_dir;
    }
    FileSys::Nup::SetOptions(nup);

    Settings::values.renderer_backend.SetValue(Settings::RendererBackend::Vulkan);
    Settings::values.use_disk_shader_cache.SetValue(true);
    Settings::values.use_vulkan_driver_pipeline_cache.SetValue(true);
    Settings::values.use_asynchronous_shaders.SetValue(options->async_shaders != 0);
    Settings::values.split_depth_stencil_passes.SetValue(false);
    Settings::values.gpu_accuracy.SetValue(options->gpu_accuracy != 0 ? Settings::GpuAccuracy::High
                                                                      : Settings::GpuAccuracy::Low);
    Settings::values.audio_stretch.SetValue(options->audio_stretch != 0);
    Settings::values.use_docked_mode.SetValue(options->docked ? Settings::ConsoleMode::Docked
                                                              : Settings::ConsoleMode::Handheld);
    Settings::values.resolution_setup.SetValue(ResolutionSetupFor(options->resolution_scale));
    Settings::values.scaling_filter.SetValue(Settings::ScalingFilter::Bilinear);
    if (options->language >= 0) {
        Settings::values.language_index.SetValue(static_cast<Settings::Language>(options->language));
    }
    MapPlayerOneToVirtualPad(options->docked != 0);
#if defined(__APPLE__) && defined(NX_APP_FRAMEWORK)
    Settings::values.cpu_backend.SetValue(Settings::CpuBackend::Interpreter);
    Settings::values.sink_id.SetValue(Settings::AudioEngine::AudioUnit);
#endif

    VideoCommon::PresentOptions::SetFrameGenMode(VideoCommon::PresentOptions::FrameGenOff);
    session = std::make_unique<Session>();
    session->input.Initialize();
    session->system.Initialize();
    session->system.SetContentProvider(std::make_unique<FileSys::ContentProviderUnion>());
    session->system.SetFilesystem(session->vfs);
    session->system.GetFileSystemController().CreateFactories(*session->vfs);
    session->system.GetUserChannel().clear();
    return NXC_OK;
}

int nxc_set_surface(void* metal_layer, uint32_t width, uint32_t height, float scale) {
    Session* s = Current();
    if (!s) {
        return NXC_E_STATE;
    }
    s->window->SetSurface(metal_layer, width, height, scale);
    return NXC_OK;
}

namespace {
constexpr u64 LeastMemoryToSave = 256ull << 20;

std::optional<u64> AvailableMemory() {
#if defined(__APPLE__) && TARGET_OS_IPHONE && !TARGET_OS_SIMULATOR
    if (const size_t left = os_proc_available_memory(); left != 0) {
        return left;
    }
#endif
    return std::nullopt;
}

std::mutex state_report_lock;
nxc_state_report state_report{};

class StateFigures {
public:
    explicit StateFigures(bool saving_)
        : saving{saving_}, before{Footprint()}, available{AvailableMemory()}, peak{before} {
        try {
            watcher = std::jthread([this](std::stop_token stop) {
                while (!stop.stop_requested()) {
                    const u64 now = Footprint();
                    u64 seen = peak.load();
                    while (seen < now && !peak.compare_exchange_weak(seen, now)) {
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(4));
                }
            });
        } catch (const std::exception&) {
        }
    }
    void Finish(int result, u64 stopped_ms, u64 total_ms, u64 bytes) noexcept {
        try {
            Write(result, stopped_ms, total_ms, bytes);
        } catch (...) {
        }
    }

private:
    void Write(int result, u64 stopped_ms, u64 total_ms, u64 bytes) {
        std::error_code ec;
        const auto disk = std::filesystem::space(
            Common::FS::GetEdenPath(Common::FS::EdenPath::EdenDir), ec);
        watcher.request_stop();
        if (watcher.joinable()) {
            watcher.join();
        }
        const u64 after = Footprint();
        const nxc_state_report report{saving ? 1 : 0, result, static_cast<uint32_t>(stopped_ms),
                                      static_cast<uint32_t>(total_ms), bytes, before,
                                      std::max(peak.load(), after), after};
        {
            std::scoped_lock lk{state_report_lock};
            state_report = report;
        }
        std::string outcome = saving ? "saved" : "loaded";
        if (result != NXC_OK) {
            std::scoped_lock lk{error_lock};
            outcome = std::format("not {} ({})", outcome, last_error);
        }
        LOG_WARNING(Frontend, "state {}: result {}, game stopped {} ms, total {} ms, file {} MiB, "
                              "footprint {} MB before, {} peak, {} after, {} MB left to use before, "
                              "free storage {} MB",
                    outcome, result, stopped_ms, total_ms, bytes >> 20,
                    before >> 20, report.footprint_peak >> 20, after >> 20,
                    available ? std::to_string(*available >> 20) : "?",
                    ec ? std::string{"?"} : std::to_string(disk.available >> 20));
        Common::Log::Stop();
    }
    static u64 Footprint() {
#ifdef __APPLE__
        return FootprintBytes();
#else
        return 0;
#endif
    }
    const bool saving;
    const u64 before;
    const std::optional<u64> available;
    std::atomic<u64> peak;
    std::jthread watcher;
};

int StateFail(const Core::SaveState::StateError& error) {
    using K = Core::SaveState::StateErrorKind;
    switch (error.kind) {
    case K::Busy:
        return Fail(NXC_E_STATE_BUSY, error.message);
    case K::VideoPlaying:
        return Fail(NXC_E_STATE_VIDEO, error.message);
    case K::AppletOpen:
        return Fail(NXC_E_STATE_APPLET, error.message);
    case K::NetworkInUse:
        return Fail(NXC_E_STATE_NETWORK, error.message);
    case K::WrongGame:
        return Fail(NXC_E_STATE_WRONG_GAME, error.message);
    case K::OtherGameVersion:
        return Fail(NXC_E_STATE_GAME_VERSION, error.message);
    case K::OtherVersion:
        return Fail(NXC_E_STATE_VERSION, error.message);
    case K::Damaged:
        return Fail(NXC_E_STATE_DAMAGED, error.message);
    case K::Storage:
        return Fail(NXC_E_STATE_STORAGE, error.message);
    case K::NoSpace:
        return Fail(NXC_E_STATE_NO_SPACE, error.message);
    case K::GameSaving:
        return Fail(NXC_E_STATE_GAME_SAVING, error.message);
    case K::SaveDataMissing:
        return Fail(NXC_E_STATE_SAVE_DATA, error.message);
    case K::Unsupported:
        return Fail(NXC_E_UNSUPPORTED, error.message);
    default:
        return Fail(NXC_E_STATE, error.message);
    }
}
}

namespace {
int RunOnce(Session* s, const char* path, nxc_progress_fn progress, void* ctx);
}

int nxc_run(const char* path, nxc_progress_fn progress, void* ctx) {
    Session* s = Current();
    if (!s || !path) {
        return NXC_E_STATE;
    }
    {
        std::scoped_lock lk{s->lock};
        if (s->in_run) {
            return Fail(NXC_E_STATE, "the session is already running");
        }
        s->in_run = true;
    }
    struct RunScope {
        Session* s;
        ~RunScope() {
            std::scoped_lock lk{s->lock};
            s->in_run = false;
            s->wake.notify_all();
        }
    } run_scope{s};
    while (true) {
        const int rc = RunOnce(s, path, progress, ctx);
        std::scoped_lock lk{s->lock};
        if (rc != NXC_OK || !s->restart_for_state) {
            return rc;
        }
        s->restart_for_state = false;
        s->stop_requested = false;
        s->system.RenewDeviceMemory();
    }
}

namespace {
void PauseLocked(Session& s, bool paused) {
    if (paused) {
        s.holds.fetch_add(1);
        s.on_hold = true;
        s.system.Pause();
    } else {
        s.system.Run();
        s.on_hold = false;
    }
    s.paused = paused;
}

int RunOnce(Session* s, const char* path, nxc_progress_fn progress, void* ctx) {
    if (!s->window->GetWindowInfo().render_surface) {
        return Fail(NXC_E_GPU, "no drawing surface");
    }
    auto report = [&](int stage, std::size_t done, std::size_t total) {
        if (progress) {
            progress(ctx, stage, u32(done), u32(total));
        }
    };
    const auto step = [](std::string_view what) {
        LOG_INFO(Frontend, "start: {}", what);
        Common::Log::Stop();
    };

    report(NXC_STAGE_OPEN, 0, 0);
    if (!IsPackagePath(path)) {
        FileSys::RealVfsFilesystem fs;
        const auto file = OpenProgramFile(fs, path);
        if (!HomebrewLoader(file)) {
            return Fail(NXC_E_CONTAINER, RefusedContainer(file));
        }
    } else {
        FileSys::RealVfsFilesystem fs;
        std::string error = "cannot open the file";
        const auto file = fs.OpenFile(path, FileSys::OpenMode::Read);
        const auto archive = file ? FileSys::Nup::Archive::Open(file, &error) : nullptr;
        if (!archive) {
            return Fail(NXC_E_CONTAINER, error);
        }
        if (const u64 pending = archive->PendingCacheBytes(); pending != 0) {
            constexpr u64 reserve = 512ULL << 20;
            std::error_code ec;
            const auto space = std::filesystem::space(FileSys::Nup::GetOptions().cache_directory, ec);
            if (!ec && space.available < pending + reserve) {
                return Fail(NXC_E_SPACE, std::format("{} MiB needed to prepare the game files, {} MiB free",
                                                     (pending + reserve) >> 20, space.available >> 20));
            }
            step(std::format("preparing {} MiB of game files", pending >> 20));
            report(NXC_STAGE_FILES, 0, std::size_t(pending >> 20));
            const bool prepared = archive->PrepareCache(
                [&](u64 done, u64 total) {
                    report(NXC_STAGE_FILES, std::size_t(done >> 20), std::size_t(total >> 20));
                    return !s->preload_stop.stop_requested();
                },
                &error);
            if (s->preload_stop.stop_requested()) {
                return NXC_E_STOPPED;
            }
            if (!prepared) {
                return Fail(NXC_E_CONTAINER, error);
            }
            step("game files prepared");
        }
        NX::ShaderInventory::reserve_compute.store(false);
        const auto inventory = [&] {
            auto root = archive->ProgramRomFS();
            if (!root) return;
            constexpr size_t budget = 20u << 20;
            size_t remaining = budget;
            unsigned packages = 0;
            unsigned files = 0;
            const auto stopped = [&] {
                return !remaining || packages >= 4 || files >= 4096 ||
                       s->preload_stop.stop_requested() ||
                       NX::ShaderInventory::reserve_compute.load();
            };
            const auto read = [&](const auto& file, size_t offset, std::vector<uint8_t>& bytes) {
                if (s->preload_stop.stop_requested() || bytes.size() > remaining) return false;
                remaining -= bytes.size();
                return file->Read(bytes.data(), bytes.size(), offset) == bytes.size();
            };
            const auto inspect = [&](const auto& folder) {
                if (!folder || stopped()) return;
                for (const auto& file : folder->GetFiles()) {
                    if (stopped()) break;
                    ++files;
                    const auto name = file->GetName();
                    constexpr std::string_view suffix{".stable.upipelinecache"};
                    const bool loose = name.ends_with(suffix);
                    if (!loose && !name.ends_with(".pak")) continue;
                    ++packages;
                    std::optional<NX::ShaderInventory::Summary> stats;
                    const auto length = file->GetSize();
                    if (loose) {
                        if (length < 90 || length > (8u << 20) || length > remaining) continue;
                        std::vector<uint8_t> bytes(length);
                        if (read(file, 0, bytes)) stats = NX::ShaderInventory::Inspect(bytes);
                    } else {
                        stats = NX::ShaderInventory::Scan(length,
                            [&](size_t offset, std::vector<uint8_t>& bytes) {
                                return read(file, offset, bytes);
                            });
                    }
                    if (!stats) continue;
                    LOG_INFO(Frontend, "NWGPU bundled UE PSOs compute={} graphics={} ray={} bytes_read={}",
                             stats->compute, stats->graphics, stats->ray_tracing, budget - remaining);
                    if (stats->ids.empty()) continue;
                    const auto stem = name.substr(0, name.size() - (loose ? suffix.size() : 4));
                    const auto toc = folder->GetFile(stem + ".utoc");
                    const auto data = folder->GetFile(stem + ".ucas");
                    if (!toc || !data) continue;
                    const auto libraries = NX::ShaderInventory::MatchLibraries(
                        *stats, toc->GetSize(), data->GetSize(),
                        [&](bool payload, size_t offset, std::vector<uint8_t>& bytes) {
                            return read(payload ? data : toc, offset, bytes);
                        });
                    if (!libraries) continue;
                    NX::ShaderInventory::reserve_compute.store(libraries->matched > 0);
                    LOG_INFO(Frontend, "NWGPU IoStore libraries={} shaders={} compute_matches={} "
                             "groups={} compressed={} stored_bytes={} read_bytes={}",
                             libraries->libraries, libraries->shaders, libraries->matched,
                             libraries->groups, libraries->compressed, libraries->stored_bytes,
                             budget - remaining);
                }
            };
            const auto visit = [&](const auto& folder) {
                const auto content = folder->GetSubdirectory("Content");
                if (content) inspect(content->GetSubdirectory("Paks"));
                inspect(folder->GetSubdirectory("Paks"));
            };
            visit(root);
            unsigned directories = 0;
            for (const auto& folder : root->GetSubdirectories()) {
                if (stopped() || ++directories > 32) break;
                const auto name = folder->GetName();
                if (name != "Content" && name != "Paks") visit(folder);
            }
            inspect(root);
        };
        try {
            inventory();
        } catch (const std::exception&) {
            LOG_WARNING(Frontend, "NWGPU optional shader inventory unavailable");
        }
    }

    int program_index = 0;
    int previous_program = -1;
    while (true) {
        if (previous_program >= 0) {
            std::scoped_lock lk{s->lock};
            s->stop_requested = false;
            s->next_program.reset();
            if (s->preload_cut.stop_requested() && !s->preload_stop.stop_requested()) {
                s->preload_cut = std::stop_source{};
            }
        }
        report(NXC_STAGE_LOAD, 0, 0);
        s->system.SetShuttingDown(false);
        s->system.ApplySettings();
        Settings::LogSettings();
        s->system.HIDCore().ReloadInputDevices();
        {
            Service::AM::Frontend::FrontendAppletSet applets;
            applets.software_keyboard = std::make_unique<TextInput>();
            s->system.GetFrontendAppletHolder().SetFrontendAppletSet(std::move(applets));
        }
        Service::AM::FrontendAppletParameters params{
            .applet_id = Service::AM::AppletId::Application,
            .launch_type = previous_program < 0 ? Service::AM::LaunchType::FrontendInitiated
                                                : Service::AM::LaunchType::ApplicationInitiated,
            .program_index = program_index,
            .previous_program_index = previous_program,
        };
        Core::SystemResultStatus result{};
        step("loading the program");
        Core::SaveState::PendingLoadPtr state;
        {
            std::scoped_lock lk{s->lock};
            state = std::move(s->pending_state);
        }
        if (state) {
            Core::SaveState::BeginLoad(s->system, *state);
        }
        try {
            result = s->system.Load(*s->window, path, params);
        } catch (const std::exception& e) {
            LOG_CRITICAL(Frontend, "loading stopped by an exception: {}", e.what());
            return Fail(NXC_E_LOAD, e.what());
        }
        if (result != Core::SystemResultStatus::Success) {
            return Fail(result == Core::SystemResultStatus::ErrorVideoCore ? NXC_E_GPU : NXC_E_LOAD,
                        "load failed with status " + std::to_string(int(result)));
        }

        step("program loaded, starting the GPU");
        s->system.GPU().Start();
        s->system.GetCpuManager().OnGpuReady();
        s->system.RegisterExitCallback([s] {
            std::scoped_lock lk{s->lock};
            s->stop_requested = true;
            s->wake.notify_all();
        });
        s->system.RegisterExecuteProgramCallback([s](std::size_t index) {
            std::scoped_lock lk{s->lock};
            s->next_program = static_cast<int>(index);
            s->stop_requested = true;
            s->wake.notify_all();
        });
        s->system.RegisterGraphicsFailedCallback([s](std::string_view reason) {
            std::scoped_lock lk{s->lock};
            if (!s->stop_requested) {
                s->graphics_failure = reason.empty() ? "unknown" : reason;
            }
            s->stop_requested = true;
            s->wake.notify_all();
        });
        s->system.RegisterProgramFailedCallback([s](std::string_view reason) {
            std::scoped_lock lk{s->lock};
            if (!s->stop_requested) {
                s->program_failure = reason.empty() ? "unknown" : reason;
            }
            s->stop_requested = true;
            s->wake.notify_all();
        });

        {
            const auto program_id = s->system.GetApplicationProcessProgramID();
            const auto cache_dir = Common::FS::GetEdenPath(Common::FS::EdenPath::ShaderDir) /
                                   std::format("{:016x}", program_id);
            const auto seed = std::filesystem::path{std::string{path} + ".shaders"}.lexically_normal();
            const auto cache = cache_dir / "vulkan.bin";
            const auto stamp_file = cache_dir / "vulkan.bin.seed";
            const auto read_all = [](const std::filesystem::path& file) {
                std::ifstream in{file, std::ios::binary};
                return std::string{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
            };
            std::error_code ec;
            if (std::filesystem::is_regular_file(seed, ec)) {
                constexpr std::size_t header_size = 12;
                const auto seed_size = std::filesystem::file_size(seed, ec);
                const auto seed_time = std::filesystem::last_write_time(seed, ec).time_since_epoch().count();
                const auto stamp = std::format("{} {}", seed_size, seed_time);
                const std::string previous = read_all(stamp_file);
                const auto newline = previous.find('\n');
                if (previous.substr(0, newline) != stamp) {
                    const std::string seed_bytes = read_all(seed);
                    const std::string local = read_all(cache);
                    std::size_t previous_prefix = header_size;
                    if (newline != std::string::npos) {
                        char* rest = nullptr;
                        const auto prefix = std::strtoull(previous.c_str() + newline + 1, &rest, 10);
                        const auto hash = std::strtoull(rest, nullptr, 16);
                        if (prefix > header_size && prefix <= local.size() &&
                            Common::CityHash64(local.data(), prefix) == hash) {
                            previous_prefix = prefix;
                        }
                    }
                    std::string merged = seed_bytes;
                    std::size_t kept = 0;
                    if (seed_bytes.size() >= header_size && local.size() > previous_prefix &&
                        local.compare(0, header_size, seed_bytes, 0, header_size) == 0) {
                        merged.append(local, previous_prefix);
                        kept = local.size() - previous_prefix;
                    }
                    std::filesystem::create_directories(cache_dir, ec);
                    const auto temp = cache_dir / "vulkan.bin.merge";
                    bool written = false;
                    {
                        std::ofstream out{temp, std::ios::binary | std::ios::trunc};
                        out.write(merged.data(), static_cast<std::streamsize>(merged.size()));
                        written = static_cast<bool>(out);
                    }
                    if (written) {
                        std::filesystem::rename(temp, cache, ec);
                    }
                    if (written && !ec) {
                        std::ofstream{stamp_file, std::ios::trunc}
                            << stamp << '\n'
                            << std::format("{} {:x}", seed_bytes.size(),
                                           Common::CityHash64(seed_bytes.data(), seed_bytes.size()));
                    }
                    if (written && !ec) {
                        LOG_INFO(Frontend, "pipeline list merged: seed {} bytes, {} bytes recorded here kept",
                                 seed_bytes.size(), kept);
                    } else {
                        LOG_WARNING(Frontend, "pipeline list not merged: {}",
                                    ec ? ec.message() : std::string{"write failed"});
                    }
                }
            }
        }

        step("reading the recorded pipelines");
        report(NXC_STAGE_SHADERS_PREPARE, 0, 0);
        s->system.Renderer().ReadRasterizer()->LoadDiskResources(
            s->system.GetApplicationProcessProgramID(), s->preload_cut.get_token(),
            [&](VideoCore::LoadCallbackStage stage, std::size_t done, std::size_t total) {
                if (stage == VideoCore::LoadCallbackStage::Build) {
                    report(NXC_STAGE_SHADERS_BUILD, done, total);
                }
            });

        if (s->preload_stop.stop_requested()) {
            s->system.ShutdownMainProcess();
            return NXC_E_STOPPED;
        }
        step(s->preload_cut.stop_requested() ? "pipelines prepared (cut short)" : "pipelines prepared");
        if (!CpuBackendAvailable(s->system.ApplicationProcess())) {
            s->system.ShutdownMainProcess();
            return Fail(NXC_E_NO_CPU, "the CPU interpreter is unavailable for this process");
        }

        if (const auto* process = s->system.ApplicationProcess()) {
            LOG_INFO(Frontend, "NWCPU isa={}", process->Is64Bit() ? "A64" : "A32");
        }
        if (!state) {
            step("running");
            report(NXC_STAGE_RUNNING, 0, 0);
        }
        {
            std::scoped_lock lk{s->lock};
            s->running = true;
            s->applying_state = state != nullptr;
            s->pause_wanted = s->pause_wanted && state != nullptr;
            s->system.Renderer().RequestResolution(
                s->resolution_request.value_or(Settings::values.resolution_setup.GetValue()));
            s->resolution_request.reset();
        }
        OpenUses(*s);
        {
            auto& journal = Core::SaveState::IpcJournal::Instance();
            journal.Clear();
            journal.SetApplicationProcess(s->system.ApplicationProcess());
            journal.SetEnabled(state == nullptr);
        }
        s->system.Run();
        if (state) {
            step("applying the saved state");
            bool ended = false;
            {
                const auto since = std::chrono::steady_clock::now();
                std::unique_lock lk{s->lock};
                s->wake.wait(lk, [s] { return !s->pause_wanted || s->stop_requested; });
                s->load_asked += std::chrono::steady_clock::now() - since;
                ended = s->stop_requested;
            }
            Core::SaveState::StateError error{.message = "the game is ending"};
            Core::SaveState::LoadReport load_report;
            bool loaded = false;
            if (!ended) {
                StateFigures figures{false};
                const int result = WithoutThrowing([&] {
                    loaded = Core::SaveState::FinishLoad(s->system, *state, load_report, error);
                    return loaded ? NXC_OK : StateFail(error);
                });
                const auto total = std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - s->load_asked);
                figures.Finish(result, load_report.milliseconds, u64(total.count()), 0);
                s->state_load_failed = !loaded;
            }
            if (!loaded) {
                CloseUses(*s);
                s->system.ShutdownMainProcess();
                std::scoped_lock lk{s->lock};
                s->restart_for_state = !s->stop_requested;
                s->running = false;
                s->applying_state = false;
                return s->graphics_failure.empty()
                           ? NXC_OK
                           : Fail(NXC_E_GPU_LOST, "the graphics failed: " + s->graphics_failure);
            }
            state.reset();
            step("running");
            {
                std::scoped_lock lk{s->lock};
                s->applying_state = false;
                if (s->pause_wanted) {
                    PauseLocked(*s, true);
                } else {
                    s->system.Run();
                }
            }
            report(NXC_STAGE_RUNNING, 0, 0);
        }
        s->sampler = std::jthread([s](std::stop_token stop) {
            std::mutex wait_lock;
            std::condition_variable_any wait;
    #ifdef __APPLE__
            ThreadClock clock;
            auto report_time = std::chrono::steady_clock::now();
            clock.Report(1.0);
            std::array<u64, 4> retired_seen{};
            for (std::size_t core = 0; core < retired_seen.size(); ++core) {
                retired_seen[core] = s->system.CoreTiming().RetiredInstructions(core);
            }
            std::array<Core::Timing::CoreTiming::Naps, 4> naps_seen{};
            u64 late_seen = 0;
    #endif
            u32 holds = 0;
            bool was_on_hold = false, first = true;
            while (!stop.stop_requested()) {
                const auto stats = s->system.GetAndResetPerfStats();
                const bool on_hold = s->on_hold.load();
                const u32 holds_now = s->holds.load();
                if (on_hold || was_on_hold || holds_now != holds) {
                    first = true;
                } else {
                    s->fps.store(first ? stats.game_fps : stats.average_game_fps, std::memory_order_relaxed);
                    s->speed.store(stats.emulation_speed, std::memory_order_relaxed);
                    s->frame_ms.store(stats.frametime * 1000.0, std::memory_order_relaxed);
                    first = false;
                }
                was_on_hold = on_hold;
                holds = holds_now;
    #ifdef __APPLE__
                if (const auto now = std::chrono::steady_clock::now(); now - report_time >= std::chrono::seconds(5)) {
                    const double interval = std::chrono::duration<double>(now - report_time).count();
                    report_time = now;
                    static constexpr std::array<const char*, 4> thermal_names{"nominal", "fair", "serious",
                                                                             "critical"};
                    const int thermal = NX::Thermal::Level();
                    std::string retired_rates;
                    for (std::size_t core = 0; core < retired_seen.size(); ++core) {
                        const u64 total = s->system.CoreTiming().RetiredInstructions(core);
                        retired_rates += std::format("{}{:.1f}", core == 0 ? "" : " ",
                                                     double(total - retired_seen[core]) / interval / 1e6);
                        retired_seen[core] = total;
                    }
                    double nap_share = 0;
                    std::size_t nap_core = 0;
                    u64 late_naps = 0, longest_nap = 0;
                    for (std::size_t core = 0; core < naps_seen.size(); ++core) {
                        const auto naps = s->system.CoreTiming().TakeNaps(core);
                        if (const double share = double(naps.ns - naps_seen[core].ns) / interval / 1e7; share > nap_share) {
                            nap_share = share;
                            nap_core = core;
                        }
                        late_naps += naps.over_1ms - naps_seen[core].over_1ms;
                        longest_nap = std::max(longest_nap, naps.longest_ns);
                        naps_seen[core] = naps;
                    }
                    const u64 late_total = s->system.GetPerfStats().LateGameFrames();
                    const u64 late_frames = late_total - std::exchange(late_seen, late_total);
                    LOG_WARNING(Frontend, "perf: {:.1f} FPS, speed {:.0f}%, frame {:.1f} ms | guest M instr/s per core {} | {} | thermal {} | footprint {} MB, {} MB left | late frames {} | naps core {} {:.0f}%, over 1 ms {}, longest {:.2f} ms, awake {:.2f} ms before the end",
                                stats.average_game_fps, stats.emulation_speed * 100.0,
                                std::isfinite(stats.frametime) ? stats.frametime * 1000.0 : 0.0,
                                retired_rates, clock.Report(interval), thermal_names[thermal],
                                FootprintBytes() >> 20, AvailableMemory() ? std::to_string(*AvailableMemory() >> 20) : std::string{"?"}, late_frames, nap_core, nap_share, late_naps, double(longest_nap) / 1e6, double(naps_seen[nap_core].awake_before_ns) / 1e6);
                }
    #endif
                Common::Log::Stop();
                std::unique_lock lk{wait_lock};
                for (int part = 0; part < 5 && !stop.stop_requested(); ++part) {
                    wait.wait_for(lk, stop, std::chrono::milliseconds(100), [] { return false; });
    #ifdef __APPLE__
                    if (const auto left = AvailableMemory(); left && *left < (1536ull << 20)) {
                        LOG_WARNING(Frontend, "memory low: footprint {} MB, {} MB left", FootprintBytes() >> 20, *left >> 20);
                        Common::Log::Stop();
                    }
    #endif
                }
            }
        });
        {
            std::unique_lock lk{s->lock};
            s->wake.wait(lk, [s] { return s->stop_requested; });
            s->running = false;
            s->paused = false;
            s->on_hold = false;
        }
        const auto stopping = std::chrono::steady_clock::now();
        s->sampler.request_stop();
        if (s->sampler.joinable()) {
            s->sampler.join();
        }
        CloseUses(*s);
        s->system.HIDCore().UnloadInputDevices();
        s->system.DetachDebugger();
        const auto shutting_down = std::chrono::steady_clock::now();
        s->system.ShutdownMainProcess();
        const auto ms = [](auto from, auto to) {
            return std::chrono::duration_cast<std::chrono::milliseconds>(to - from).count();
        };
        const auto stopped = std::chrono::steady_clock::now();
        LOG_INFO(Frontend, "game stopped in {} ms, {} of them in the system shutdown", ms(stopping, stopped),
                 ms(shutting_down, stopped));
        Common::Log::Stop();
        if (!s->graphics_failure.empty()) {
            return Fail(NXC_E_GPU_LOST, "the graphics failed: " + s->graphics_failure);
        }
        if (!s->program_failure.empty()) {
            return Fail(NXC_E_PROGRAM, s->program_failure);
        }
        std::optional<int> next;
        {
            std::scoped_lock lk{s->lock};
            next = s->next_program;
        }
        if (!next || s->preload_stop.stop_requested()) {
            return NXC_OK;
        }
        LOG_INFO(Frontend, "the program asks for program {} of the title", *next);
        previous_program = program_index;
        program_index = *next;
    }
}

}

int nxc_pause(int paused) {
    Session* s = Current();
    if (!s) {
        return NXC_E_STATE;
    }
    std::scoped_lock lk{s->lock};
    if (!s->running || s->stop_requested || s->applying_state || s->saving_state) {
        s->pause_wanted = paused != 0;
        s->wake.notify_all();
        return s->running ? NXC_OK : NXC_E_STATE;
    }
    if (s->paused != (paused != 0)) {
        PauseLocked(*s, paused != 0);
    }
    return NXC_OK;
}

int nxc_stop(void) {
    Session* s = Current();
    if (!s) {
        return NXC_E_STATE;
    }
    s->preload_stop.request_stop();
    s->preload_cut.request_stop();
    std::scoped_lock lk{s->lock};
    s->stop_requested = true;
    s->restart_for_state = false;
    s->pending_state.reset();
    s->wake.notify_all();
    return NXC_OK;
}

int nxc_skip_preparation(void) {
    Session* s = Current();
    if (!s) {
        return NXC_E_STATE;
    }
    s->preload_cut.request_stop();
    return NXC_OK;
}

void nxc_destroy(void) {
    static std::mutex destroy_lock;
    std::scoped_lock destroying{destroy_lock};
    if (Session* s = Current()) {
        s->preload_stop.request_stop();
        s->preload_cut.request_stop();
        std::unique_lock lk{s->lock};
        s->stop_requested = true;
        s->restart_for_state = false;
        s->pending_state.reset();
        s->wake.notify_all();
        s->wake.wait(lk, [s] { return !s->in_run; });
    }
    std::unique_ptr<Session> old;
    {
        std::scoped_lock lk{session_lock};
        old = std::move(session);
    }
    if (old) {
        const auto step = [](const char* name, auto&& run) {
            LOG_INFO(Frontend, "teardown: {}", name);
            Common::Log::Stop();
            const auto start = std::chrono::steady_clock::now();
            run();
            LOG_INFO(Frontend, "teardown: {} done in {} ms", name,
                     std::chrono::duration_cast<std::chrono::milliseconds>(
                         std::chrono::steady_clock::now() - start)
                         .count());
        };
        step("system", [&] { old->system_holder.reset(); });
        step("input", [&] { old->input.Shutdown(); });
        step("session", [&] { old.reset(); });
    }
    Common::Log::Stop();
}

void nxc_set_buttons(uint32_t mask) {
    Session* s = Current();
    if (!s) {
        return;
    }
    const u32 previous = s->buttons.exchange(mask);
    const u32 changed = previous ^ mask;
    auto* pad = s->input.GetVirtualGamepad();
    for (int bit = 0; bit < 20; ++bit) {
        if (changed & (1u << bit)) {
            pad->SetButtonState(0, bit, (mask & (1u << bit)) != 0);
        }
    }
}

void nxc_set_sticks(float lx, float ly, float rx, float ry) {
    Session* s = Current();
    if (!s) {
        return;
    }
    auto* pad = s->input.GetVirtualGamepad();
    pad->SetStickPosition(0, InputCommon::VirtualGamepad::VirtualStick::Left, lx, ly);
    pad->SetStickPosition(0, InputCommon::VirtualGamepad::VirtualStick::Right, rx, ry);
}

void nxc_touch(int id, int down, float x, float y) {
    Session* s = Current();
    if (!s || id < 0) {
        return;
    }
    auto* touch = s->input.GetTouchScreen();
    if (!down) {
        touch->TouchReleased(std::size_t(id));
        return;
    }
    x = std::clamp(x, 0.0f, 1.0f);
    y = std::clamp(y, 0.0f, 1.0f);
    touch->TouchPressed(x, y, std::size_t(id));
}

int nxc_get_shaders_pending(void) {
    const GameUse use;
    Session* const s = use.Game();
    if (!s) {
        return 0;
    }
    return std::max(0, s->system.GPU().ShaderNotify().ShadersInFlight());
}

int nxc_get_stats(nxc_stats* out) {
    Session* s = Current();
    if (!s || !out) {
        return NXC_E_STATE;
    }
    const bool on_hold = s->on_hold.load();
    out->fps = on_hold ? 0.0 : s->fps.load(std::memory_order_relaxed);
    out->speed = on_hold ? 0.0 : s->speed.load(std::memory_order_relaxed);
    out->frame_ms = s->frame_ms.load(std::memory_order_relaxed);
    out->resident_bytes = FileSys::Nup::ResidentBytes();
    return NXC_OK;
}

void nxc_set_thermal_state(int state) {
    NX::Thermal::SetLevel(state);
}

int nxc_set_frame_gen(int mode) {
    if (mode < 0 || mode > 3) {
        return NXC_E_ARGUMENT;
    }
    VideoCommon::PresentOptions::SetFrameGenMode(mode);
    return NXC_OK;
}

int nxc_set_direct_presentation(int enabled) {
    VideoCommon::PresentOptions::SetDirect(enabled != 0);
    return NXC_OK;
}

int nxc_set_docked(int docked) {
    Session* s = Current();
    if (!s) {
        return NXC_E_STATE;
    }
    static std::mutex mode_lock;
    std::scoped_lock lk{mode_lock};
    const bool want = docked != 0;
    if (Settings::IsDockedMode() == want) {
        return NXC_OK;
    }
    Settings::values.use_docked_mode.SetValue(want ? Settings::ConsoleMode::Docked
                                                   : Settings::ConsoleMode::Handheld);
    MapPlayerOneToVirtualPad(want);
    if (!s->system.IsPoweredOn()) {
        return NXC_OK;
    }
    s->system.HIDCore().ReloadInputDevices();
    s->system.GetAppletManager().OperationModeChanged();
    LOG_INFO(Frontend, "operation mode changed to {}", want ? "docked" : "handheld");
    return NXC_OK;
}

int nxc_set_async_shaders(int enabled) {
    Settings::values.use_asynchronous_shaders.SetValue(enabled != 0);
    return NXC_OK;
}

int nxc_set_gpu_accuracy(int level) {
    if (level < 0 || level > 1) {
        return NXC_E_ARGUMENT;
    }
    Settings::values.gpu_accuracy.SetValue(level != 0 ? Settings::GpuAccuracy::High
                                                      : Settings::GpuAccuracy::Low);
    return NXC_OK;
}

int nxc_set_audio_stretch(int enabled) {
    Settings::values.audio_stretch.SetValue(enabled != 0);
    return NXC_OK;
}

int nxc_set_rest_in_waits(int enabled) {
    Settings::values.sleep_in_guest_waits.SetValue(enabled != 0);
    return NXC_OK;
}

int nxc_set_block_samples(int enabled) {
    Settings::values.sample_guest_blocks.SetValue(enabled != 0);
    return NXC_OK;
}

int nxc_set_fused_pairs(int enabled) {
    Settings::values.interp_fused_pairs.SetValue(enabled != 0);
    return NXC_OK;
}

int nxc_set_versioned_uploads(int enabled) {
    Settings::values.versioned_uploads.SetValue(enabled != 0);
    return NXC_OK;
}

int nxc_set_deferred_download_flushes(int enabled) {
    VideoCommon::FenceOptions::SetDeferredDownloadFlushes(enabled != 0);
    return NXC_OK;
}

int nxc_set_paced_waits(int enabled) {
    Settings::values.paced_counter_sleeps.SetValue(enabled != 0);
    return NXC_OK;
}

int nxc_set_timed_wait_stores(int enabled) {
    Settings::values.timed_wait_stores.SetValue(enabled != 0);
    return NXC_OK;
}

int nxc_set_wait_turns_chained(int enabled) {
    Settings::values.wait_turns_chained.SetValue(enabled != 0);
    return NXC_OK;
}

int nxc_set_wait_snapshots_exact(int enabled) {
    Settings::values.wait_snapshots_exact.SetValue(enabled != 0);
    return NXC_OK;
}

int nxc_set_watched_reads_direct(int enabled) {
    Settings::values.watched_reads_direct.SetValue(enabled != 0);
    return NXC_OK;
}

int nxc_set_short_sleeps(int enabled) {
    Settings::values.short_sleeps_on_host.SetValue(enabled != 0);
    return NXC_OK;
}

int nxc_set_native_float_loops(int enabled) {
    Settings::values.native_float_loops.SetValue(enabled != 0);
    return NXC_OK;
}

int nxc_set_native_copy_loops(int enabled) {
    Settings::values.native_copy_loops.SetValue(enabled != 0);
    return NXC_OK;
}

int nxc_set_split_depth_passes(int enabled) {
    Settings::values.split_depth_stencil_passes.SetValue(enabled != 0);
    return NXC_OK;
}

int nxc_set_gpu_shortcut(int which, int enabled) {
    const bool on = enabled != 0;
    switch (which) {
    case NXC_GPU_FRESH_MEMORY:
        Settings::values.skip_outdated_aliases.SetValue(on);
        return NXC_OK;
    case NXC_GPU_DEPTH_PARTS:
        Settings::values.separate_depth_stencil_copies.SetValue(on);
        return NXC_OK;
    case NXC_GPU_COMPUTE_CONSTANTS:
        Settings::values.stream_compute_constants.SetValue(on);
        return NXC_OK;
    case NXC_GPU_EARLY_UPLOADS:
        Settings::values.disable_buffer_reorder.SetValue(!on);
        return NXC_OK;
    case NXC_GPU_FILLS_WAIT:
        Settings::values.wait_for_filling_draws.SetValue(on);
        return NXC_OK;
    default:
        return NXC_E_ARGUMENT;
    }
}

int nxc_set_driver_report(int enabled) {
    if (enabled != 0) {
        setenv("NWVK_REPORT_FIRST_USE", "1", 1);
    } else {
        unsetenv("NWVK_REPORT_FIRST_USE");
    }
    return NXC_OK;
}

int nxc_set_present_filter(int filter) {
    static constexpr std::array<Settings::ScalingFilter, 3> filters{
        Settings::ScalingFilter::Bilinear,
        Settings::ScalingFilter::Bicubic,
        Settings::ScalingFilter::Fsr,
    };
    if (filter < 0 || filter >= int(filters.size())) {
        return NXC_E_ARGUMENT;
    }
    Settings::values.scaling_filter.SetValue(filters[filter]);
    return NXC_OK;
}

int nxc_set_resolution_scale(float scale) {
    if (!(scale > 0.0f)) {
        return NXC_E_ARGUMENT;
    }
    Session* s = Current();
    if (!s) {
        return NXC_E_STATE;
    }
    const auto setup = ResolutionSetupFor(scale);
    std::scoped_lock lk{s->lock};
    if (s->running) {
        s->system.Renderer().RequestResolution(setup);
    } else if (s->system.IsPoweredOn()) {
        s->resolution_request = setup;
    } else {
        Settings::values.resolution_setup.SetValue(setup);
    }
    return NXC_OK;
}

void nxc_trim_memory(void) {
    FileSys::Nup::TrimMemory();
    LOG_INFO(Frontend, "memory warning: inflated container files dropped");
}

void nxc_set_text_input(nxc_text_fn handler, void* ctx) {
    std::scoped_lock lk{text_lock};
    text_handler = handler;
    text_context = ctx;
}

int nxc_submit_text(const char* text) {
    TextInput* input;
    {
        std::scoped_lock lk{text_lock};
        input = text_input;
    }
    if (!input) {
        return NXC_E_STATE;
    }
    return input->Submit(text) ? NXC_OK : NXC_E_STATE;
}

int nxc_capture_frame(uint8_t* pixels, uint32_t capacity, uint32_t* width, uint32_t* height) {
    using namespace VideoCore::Capture;
    constexpr std::size_t size = std::size_t{LinearWidth} * LinearHeight * BytesPerPixel;
    if (width) {
        *width = LinearWidth;
    }
    if (height) {
        *height = LinearHeight;
    }
    if (!pixels) {
        return NXC_OK;
    }
    if (capacity < size) {
        return NXC_E_ARGUMENT;
    }
    const GameUse use;
    Session* const s = use.Game();
    if (!s) {
        return NXC_E_STATE;
    }
    const std::vector<u8> tiled = s->system.GPU().GetAppletCaptureBuffer();
    bool drawn = false;
    if (tiled.size() >= TiledSize) {
        Tegra::Texture::UnswizzleTexture(std::span<u8>(pixels, size), tiled, BytesPerPixel, LinearWidth,
                                         LinearHeight, LinearDepth, BlockHeight, BlockDepth);
        for (std::size_t at = 0; at < size; at += BytesPerPixel) {
            std::swap(pixels[at], pixels[at + 2]);
        }
        drawn = std::any_of(pixels, pixels + size, [](u8 value) { return value != 0; });
    }
    return drawn ? NXC_OK : NXC_E_STATE;
}

namespace {
void EndSaving(Session& s) {
    std::scoped_lock lk{s.lock};
    if (!std::exchange(s.saving_state, false) || !s.running) {
        return;
    }
    if (s.pause_wanted && s.system.IsPaused()) {
        if (!s.paused) {
            s.holds.fetch_add(1);
        }
        s.on_hold = true;
        s.paused = true;
    } else if (s.pause_wanted != s.paused || s.system.IsPaused()) {
        PauseLocked(s, s.pause_wanted);
    }
}

int SaveNow(const char* path, Core::SaveState::SaveReport& saved) {
    GameUse use;
    Session* const s = use.Game();
    if (!s) {
        return Fail(NXC_E_STATE, "no running game");
    }
    if (const auto left = AvailableMemory(); left && *left < LeastMemoryToSave) {
        return Fail(NXC_E_STATE_MEMORY, std::format("only {} MB left to use", *left >> 20));
    }
    {
        std::scoped_lock lk{s->lock};
        if (!s->running || s->applying_state) {
            return Fail(NXC_E_STATE, "no running game");
        }
        if (s->saving_state) {
            return Fail(NXC_E_STATE_BUSY, "another state is being saved");
        }
        s->saving_state = true;
        s->pause_wanted = s->paused;
    }
    const auto let_go = [&] {
        if (Session* game = use.Game()) {
            EndSaving(*game);
            use.End();
        }
    };
    SCOPE_EXIT {
        let_go();
    };
    Core::SaveState::StateError error;
    return Core::SaveState::SaveState(s->system, path, saved, error, {&s->ending, let_go})
               ? NXC_OK
               : StateFail(error);
}
}

int nxc_save_state(const char* path) {
    if (!path) {
        return NXC_E_ARGUMENT;
    }
    StateFigures figures{true};
    Core::SaveState::SaveReport saved;
    const int result = WithoutThrowing([&] { return SaveNow(path, saved); });
    figures.Finish(result, saved.paused_ms, saved.total_ms, saved.bytes);
    return result;
}

int nxc_get_state_report(nxc_state_report* out) {
    if (!out) {
        return NXC_E_ARGUMENT;
    }
    std::scoped_lock lk{state_report_lock};
    *out = state_report;
    return NXC_OK;
}

namespace {
int ReadState(const char* path, Core::SaveState::PendingLoadPtr& pending,
              Core::SaveState::LoadReport& report) {
    Core::SaveState::StateError error;
    pending = Core::SaveState::OpenState(path, error);
    if (!pending) {
        return StateFail(error);
    }
    const GameUse use;
    Session* const s = use.Game();
    if (!s) {
        return Fail(NXC_E_STATE, "the game is ending");
    }
    if (!Core::SaveState::FitsRunningGame(s->system, *pending, error) ||
        !Core::SaveState::CheckSaveData(s->system, *pending, report, error)) {
        return StateFail(error);
    }
    return NXC_OK;
}

int ReadyForState() {
    const GameUse use;
    Session* const s = use.Game();
    if (!s) {
        return Fail(NXC_E_STATE, "no running game");
    }
    std::scoped_lock lk{s->lock};
    if (!s->running || s->applying_state) {
        return Fail(NXC_E_STATE, "no running game");
    }
    return NXC_OK;
}

int LoadNow(const char* path) {
    if (const int ready = ReadyForState(); ready != NXC_OK) {
        return ready;
    }
    Core::SaveState::PendingLoadPtr pending;
    Core::SaveState::LoadReport report;
    if (const int read = ReadState(path, pending, report); read != NXC_OK) {
        return read;
    }
    const GameUse use;
    Session* const s = use.Game();
    if (!s) {
        return Fail(NXC_E_STATE, "the game is ending");
    }
    std::scoped_lock lk{s->lock};
    if (!s->running || s->applying_state || s->stop_requested) {
        return Fail(NXC_E_STATE, "the game is ending");
    }
    if (s->saving_state) {
        return Fail(NXC_E_STATE_BUSY, "a state is being saved");
    }
    s->pending_state = std::move(pending);
    s->load_asked = std::chrono::steady_clock::now();
    s->state_load_failed = false;
    s->restart_for_state = true;
    s->stop_requested = true;
    s->pause_wanted = false;
    s->wake.notify_all();
    return NXC_OK;
}
}

int nxc_check_state_version(const char* path) {
    if (!path) {
        return NXC_E_ARGUMENT;
    }
    return WithoutThrowing([&] {
        Core::SaveState::StateError error;
        return Core::SaveState::IsCurrentState(path, error) ? NXC_OK : StateFail(error);
    });
}

int nxc_check_state(const char* path, nxc_state_info* info) {
    if (!path) {
        return NXC_E_ARGUMENT;
    }
    return WithoutThrowing([&] {
        if (const int ready = ReadyForState(); ready != NXC_OK) {
            return ready;
        }
        Core::SaveState::PendingLoadPtr pending;
        Core::SaveState::LoadReport report;
        const int result = ReadState(path, pending, report);
        if (info) {
            *info = {report.created_at, static_cast<uint32_t>(report.changed_saves.size()),
                     report.other_language ? 1 : 0, report.other_dock_mode ? 1 : 0};
        }
        return result;
    });
}

void nxc_set_muted(int muted) {
    Settings::values.audio_muted.SetValue(muted != 0);
}

void nxc_note(const char* text) {
    if (text) {
        (void)WithoutThrowing([&] {
            LOG_WARNING(Frontend, "app: {}", text);
            Common::Log::Stop();
            return NXC_OK;
        });
    }
}

int nxc_load_state(const char* path) {
    if (!path) {
        return NXC_E_ARGUMENT;
    }
    return WithoutThrowing([&] { return LoadNow(path); });
}

int nxc_state_load_failed(void) {
    Session* s = Current();
    return s && s->state_load_failed ? 1 : 0;
}

const char* nxc_last_error(void) {
    static thread_local std::string copy;
    std::scoped_lock lk{error_lock};
    copy = last_error;
    return copy.c_str();
}

}

#define VMA_IMPLEMENTATION
#include "video_core/vulkan_common/vma.h"
