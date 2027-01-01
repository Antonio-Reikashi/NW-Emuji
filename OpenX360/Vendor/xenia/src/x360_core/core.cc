/*
 * Xbox 360 engine, C interface for the host app.
 * Released under the BSD license - see LICENSE in the root for more details.
 */

#include "x360_core/x360_core.h"

#include <mach/mach.h>
#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <cstddef>
#include <condition_variable>
#include <unordered_map>
#include <vector>

#include "x360_core/audio_output.h"
#include "x360_core/disc_drive.h"
#include "x360_core/pad_input.h"
#include "x360_core/state_file.h"
#include "x360_core/video_output.h"
#include "xenia/apu/audio_system.h"
#include "xenia/apu/xma_decoder.h"
#include "xenia/base/clock.h"
#if XE_NW_FRAME_PIPELINE
#include "xenia/ui/metal/frame_pipeline.h"
#endif
#if X360C_WITH_METAL
namespace xe::gpu::metal {
uint32_t PendingCompileCount();
bool PreparationProgress(uint32_t& done, uint32_t& total);
void SkipPreparation();
}
#endif
#include "xenia/base/cvar.h"
#include "xenia/base/exception_handler.h"
#include "xenia/base/logging.h"
#include "xenia/base/threading.h"
#include "xenia/cpu/backend/backend.h"
#include "xenia/emulator.h"
#include "xenia/gpu/gpu_flags.h"
#include "xenia/gpu/command_processor.h"
#include "xenia/gpu/graphics_system.h"
#include "xenia/kernel/guest_scheduler.h"
#include "xenia/kernel/kernel_state.h"
#include "xenia/kernel/xam/profile_manager.h"
#include "xenia/kernel/xthread.h"
#include "xenia/kernel/xtimer.h"
#include "xenia/kernel/xam/xam_state.h"
#include "xenia/kernel/util/xex2_info.h"
#include "xenia/kernel/util/xex2_util.h"

#if X360C_WITH_JIT
#include "NWJITPoolTable.h"
DECLARE_string(cpu);
#endif

DECLARE_int32(draw_resolution_scale_x);
DECLARE_int32(draw_resolution_scale_y);
DECLARE_bool(guest_poll_wait_quick_arm);
DEFINE_bool(speed_follows_load, true,
            "With a speed above 1, lower the guest time scalar while a guest "
            "CPU or the GPU command thread is saturated and raise it again "
            "when there is headroom, so guest time never runs ahead of the "
            "work the host can do.",
            "x360c");
DEFINE_bool(save_states, false,
            "Allow saving and loading the whole title state.", "x360c");
#if X360C_WITH_METAL
DECLARE_bool(metal_presenter_use_metalfx);
DECLARE_bool(present_hold_incomplete);
DECLARE_int32(user_language);
DECLARE_int32(user_country);
#endif

#ifndef X360C_VERSION_STRING
#define X360C_VERSION_STRING "0.1.0"
#endif

namespace {

struct Session {
  std::mutex lock;
  std::unique_ptr<xe::Emulator> emulator;
  bool running = false;
  bool paused = false;
  bool stopped = false;
  std::string title_path;
  int32_t language = 0;
  int32_t country = 0;
  int32_t preferred_language = 0;
  std::string profile_name;
  bool muted = false;
  std::atomic<bool> title_ended{false};
  std::atomic<bool> launching{false};
  std::atomic<int> pause_asked{-1};
  std::atomic<int> speed_asked{0};
  x360c_frame_fn frame_fn = nullptr;
  void* frame_ctx = nullptr;
  std::chrono::steady_clock::time_point rate_start;
  uint32_t rate_frames_start = 0;
  uint32_t frames_base = 0;
  int speed_requested = 1;
  float fps = 0.0f;
  uint64_t cpu_ns_start = 0;
  float cpu_cores = 0.0f;
};

Session& session() {
  static Session* s = new Session();
  return *s;
}

void ApplyAsked(Session& s);

class Launching {
 public:
  explicit Launching(Session& s) : s_(s) { s_.launching.store(true); }
  ~Launching() {
    s_.launching.store(false);
    std::lock_guard<std::mutex> guard(s_.lock);
    ApplyAsked(s_);
  }
  Launching(const Launching&) = delete;
  Launching& operator=(const Launching&) = delete;

 private:
  Session& s_;
};

thread_local std::string last_error;

int Fail(const std::string& message) {
  last_error = message;
  XELOGE("x360c: {}", message);
  return -1;
}

uint64_t ProcessCpuNs() {
  rusage usage = {};
  getrusage(RUSAGE_SELF, &usage);
  auto ns = [](const timeval& t) {
    return uint64_t(t.tv_sec) * 1000000000ull + uint64_t(t.tv_usec) * 1000ull;
  };
  return ns(usage.ru_utime) + ns(usage.ru_stime);
}

std::filesystem::path ExecutableIn(const std::filesystem::path& path) {
  std::error_code ec;
  if (std::filesystem::is_directory(path, ec)) {
    return path / "default.xex";
  }
  return path;
}

bool ReadXexHeader(const std::filesystem::path& file,
                   std::vector<uint8_t>& out) {
  std::ifstream in(file, std::ios::binary);
  if (!in) {
    return false;
  }
  uint8_t fixed[0x18];
  if (!in.read(reinterpret_cast<char*>(fixed), sizeof(fixed))) {
    return false;
  }
  if (std::memcmp(fixed, "XEX2", 4) != 0) {
    return false;
  }
  uint32_t header_size = (uint32_t(fixed[8]) << 24) |
                         (uint32_t(fixed[9]) << 16) |
                         (uint32_t(fixed[10]) << 8) | fixed[11];
  if (header_size < sizeof(fixed) || header_size > (4u << 20)) {
    return false;
  }
  out.resize(header_size);
  in.seekg(0);
  return bool(in.read(reinterpret_cast<char*>(out.data()), header_size));
}

uint32_t TitleRegions(const std::filesystem::path& file) {
  std::vector<uint8_t> header;
  if (!ReadXexHeader(file, header)) {
    return xe::XEX_REGION_ALL;
  }
  auto* xex = reinterpret_cast<const xe::xex2_header*>(header.data());
  const uint64_t at = uint64_t(xex->security_offset) +
                      offsetof(xe::xex2_security_info, region);
  if (at + 4 > header.size()) {
    return xe::XEX_REGION_ALL;
  }
  const uint32_t regions = xe::load_and_swap<uint32_t>(header.data() + at);
  return regions ? regions : uint32_t(xe::XEX_REGION_ALL);
}

uint32_t RegionOf(int32_t country) {
  switch (country) {
    case 13: case 16: case 71: case 103:
      return xe::XEX_REGION_NTSCU;
    case 53:
      return xe::XEX_REGION_NTSCJ_JAPAN;
    case 20:
      return xe::XEX_REGION_NTSCJ_CHINA;
    case 39: case 56: case 91: case 101:
      return xe::XEX_REGION_NTSCJ & ~uint32_t(xe::XEX_REGION_NTSCJ_JAPAN |
                                              xe::XEX_REGION_NTSCJ_CHINA);
    case 6: case 76:
      return xe::XEX_REGION_PAL_AU_NZ;
    default:
      return xe::XEX_REGION_PAL & ~uint32_t(xe::XEX_REGION_PAL_AU_NZ);
  }
}

std::vector<int32_t> CountriesFor(int32_t language) {
  switch (language) {
    case 1: return {103, 35, 6, 16};
    case 2: return {53};
    case 3: return {24, 5, 18};
    case 4: return {34, 16, 8};
    case 5: return {31, 71};
    case 6: return {50, 18};
    case 7: return {56};
    case 8: return {101, 39};
    case 9: return {84, 13};
    case 10: return {20, 91};
    case 11: return {82};
    case 12: return {88};
    default: return {};
  }
}

void ChooseLocale(uint32_t regions, int32_t language, int32_t country,
                  int32_t preferred, int32_t& out_language,
                  int32_t& out_country) {
  auto allowed = [&](int32_t candidate) {
    return (RegionOf(candidate) & regions) != 0;
  };
  auto country_for = [&](int32_t lang) {
    for (int32_t candidate : CountriesFor(lang)) {
      if (allowed(candidate)) return candidate;
    }
    return 0;
  };
  out_language = language;
  if (!out_language) {
    const int32_t wanted = preferred > 0 ? preferred : 1;
    if (country ? allowed(country) : country_for(wanted) != 0) {
      out_language = wanted;
    }
  }
  if (!out_language) {
    static constexpr struct {
      uint32_t region;
      int32_t language;
    } kHome[] = {{xe::XEX_REGION_NTSCU, 1},
                 {xe::XEX_REGION_NTSCJ_JAPAN, 2},
                 {xe::XEX_REGION_NTSCJ_CHINA, 10},
                 {xe::XEX_REGION_NTSCJ, 7},
                 {xe::XEX_REGION_PAL, 1}};
    out_language = 1;
    for (const auto& home : kHome) {
      if (regions & home.region) {
        out_language = home.language;
        break;
      }
    }
  }
  out_country = country ? country : country_for(out_language);
  if (!out_country) {
    for (int32_t candidate : {103, 53, 56, 20, 35, 6}) {
      if (allowed(candidate)) {
        out_country = candidate;
        break;
      }
    }
  }
  if (!out_country) {
    out_country = 103;
  }
}

#if X360C_WITH_JIT
constexpr size_t kLeastCodeMemory = size_t(64) << 20;
std::atomic<const NWJITPoolTable*> g_pool{nullptr};

bool AcquireCode(size_t size, xe::cpu::backend::CodeMemory* out) {
  const NWJITPoolTable* pool = g_pool.load(std::memory_order_acquire);
  NWJITLease lease{};
  if (!pool || !pool->lease(size, &lease)) return false;
  *out = {lease.rx, lease.rw, lease.size};
  return true;
}

void ReleaseCode(const xe::cpu::backend::CodeMemory& memory) {
  const NWJITPoolTable* pool = g_pool.load(std::memory_order_acquire);
  const NWJITLease lease{memory.execute, memory.write, memory.size};
  if (pool) pool->release(&lease);
}

constexpr xe::cpu::backend::CodeMemorySource kPoolSource{&AcquireCode,
                                                         &ReleaseCode};

const char* ProcessorArgument() {
  const NWJITPoolTable* pool = g_pool.load(std::memory_order_acquire);
  const bool usable = pool && pool->state() == NWJITStateActive &&
                      pool->freeBytes() >= kLeastCodeMemory;
  xe::cpu::backend::code_memory_source = usable ? &kPoolSource : nullptr;
  return usable ? "--cpu=a64" : "--cpu=interp";
}
#else
const char* ProcessorArgument() { return "--cpu=interp"; }
#endif

void BuildArguments(const x360c_options& options,
                    std::vector<std::string>& args) {
  args.push_back("x360c");
  args.push_back(ProcessorArgument());
#if !XE_NET_OFFLINE
  args.push_back("--network_transport=off");
  args.push_back("--network_upnp=false");
#endif

  args.push_back("--discord=false");
  args.push_back("--guest_spin_sleep_us=200");
  args.push_back("--guest_poll_wait=true");
  args.push_back("--guest_poll_wait_quick_arm=true");
  args.push_back("--interp_fused_pairs=true");
  args.push_back("--interp_inline_saverest=true");
  args.push_back("--interp_native_copy=true");
  if (options.log_path && *options.log_path) {
    args.push_back(std::string("--log_file=") + options.log_path);
  }
  args.push_back("--log_to_stdout=false");
  args.push_back("--log_level=" + std::to_string(options.log_level));
  if (const char* extra = std::getenv("X360C_ARGS")) {
    std::string all(extra);
    size_t start = 0;
    while (start < all.size()) {
      size_t end = all.find(' ', start);
      if (end == std::string::npos) end = all.size();
      if (end > start) args.push_back(all.substr(start, end - start));
      start = end + 1;
    }
  }
}

void SignIn(xe::Emulator* emulator, const std::string& profile_name) {
  auto* kernel = emulator->kernel_state();
  auto* xam = kernel ? kernel->xam_state() : nullptr;
  if (!xam) {
    return;
  }
  auto* profiles = xam->profile_manager();
  const auto* accounts = profiles->GetAccounts();
  if (accounts->empty() &&
      !profiles->CreateProfile(profile_name.empty() ? "Player" : profile_name,
                               false)) {
    XELOGW("x360c: could not create the profile");
  }
  if (!accounts->empty()) {
    profiles->Login(accounts->begin()->first, 0, false);
  }
}

void ApplyPause(bool paused) {
  Session& s = session();
  if (!s.emulator) {
    return;
  }
  x360core::SetAudioPaused(paused);
  if (auto* audio = s.emulator->audio_system()) {
    audio->SetPaused(paused);
  }
  xe::threading::SetMultiWaitRest(paused && cvars::pause_rest);
  if (auto* graphics = s.emulator->graphics_system()) {
    graphics->SetVblankPaused(paused);
  }
  if (auto* kernel = s.emulator->kernel_state()) {
    if (auto* scheduler = kernel->guest_scheduler()) {
      if (!paused) {
        kernel->SetTimestampPaused(false);
      }
      scheduler->SetPaused(paused);
      if (paused) {
        kernel->SetTimestampPaused(true);
      }
    }
  }
}

void ApplySpeed(double times) {
  if (xe::Clock::guest_time_scalar() == times) {
    return;
  }
  x360core::audio_controls().fast.store(times != 1.0);
  xe::Clock::set_guest_time_scalar(times);
  XELOGI("x360c: guest time scalar {:.1f}", times);
  Session& s = session();
  if (!s.emulator) {
    return;
  }
  if (auto* kernel = s.emulator->kernel_state()) {
    xe::kernel::XTimer::TimeScalarChangedAll();
    if (auto* scheduler = kernel->guest_scheduler()) {
      scheduler->TimeScalarChanged();
    }
  }
  if (auto* audio = s.emulator->audio_system()) {
    audio->TimeScalarChanged();
  }
}

class SpeedGovernor {
 public:
  void Start() {
    Stop();
    quit_ = false;
    worker_ = std::thread([this]() { Run(); });
  }
  void Stop() {
    {
      std::lock_guard<std::mutex> guard(lock_);
      quit_ = true;
    }
    wake_.notify_all();
    if (worker_.joinable()) {
      worker_.join();
    }
    last_.clear();
    resting_.clear();
  }
  void Kick() { wake_.notify_all(); }

 private:
  double BusiestShare(double seconds, bool learn, double& fresh) {
    fresh = 0.0;
    thread_act_array_t threads = nullptr;
    mach_msg_type_number_t count = 0;
    if (task_threads(mach_task_self(), &threads, &count) != KERN_SUCCESS) {
      return 0.0;
    }
    std::unordered_map<uint64_t, uint64_t> now;
    double busiest = 0.0;
    for (mach_msg_type_number_t i = 0; i < count; ++i) {
      thread_extended_info_data_t info;
      mach_msg_type_number_t n = THREAD_EXTENDED_INFO_COUNT;
      thread_identifier_info_data_t id;
      mach_msg_type_number_t m = THREAD_IDENTIFIER_INFO_COUNT;
      if (thread_info(threads[i], THREAD_EXTENDED_INFO,
                      thread_info_t(&info), &n) == KERN_SUCCESS &&
          thread_info(threads[i], THREAD_IDENTIFIER_INFO,
                      thread_info_t(&id), &m) == KERN_SUCCESS &&
          (!std::strncmp(info.pth_name, "Guest CPU ", 10) ||
           !std::strncmp(info.pth_name, "GPU Commands", 12))) {
        const uint64_t ns = info.pth_user_time + info.pth_system_time;
        now[id.thread_id] = ns;
        auto it = last_.find(id.thread_id);
        if (it != last_.end() && ns >= it->second && seconds > 0.0) {
          const double share = double(ns - it->second) / 1e9 / seconds;
          auto known = resting_.find(id.thread_id);
          if (learn) {
            double& resting = resting_[id.thread_id];
            resting += (share - resting) * 0.5;
          } else if (known == resting_.end()) {
            fresh = std::max(fresh, share);
          } else if (known->second < 0.85) {
            busiest = std::max(busiest, share);
          }
        }
      }
      mach_port_deallocate(mach_task_self(), threads[i]);
    }
    vm_deallocate(mach_task_self(), vm_address_t(threads),
                  count * sizeof(thread_act_t));
    last_.swap(now);
    return busiest;
  }

  void Run() {
    auto previous = std::chrono::steady_clock::now();
    uint32_t frames_before = xe::logging::GetFrameNumber();
    uint32_t guest_before = xe::Clock::QueryGuestUptimeMillis();
    double native = 0.0, pace = 0.0, ceiling = 10.0;
    int saturated = 0, roomy = 0, hold = 0;
    std::unique_lock<std::mutex> guard(lock_);
    while (!quit_) {
      const bool fast = session().speed_requested > 1;
      wake_.wait_for(guard, std::chrono::milliseconds(fast ? 250 : 1000));
      if (quit_) {
        break;
      }
      const auto at = std::chrono::steady_clock::now();
      double fresh = 0.0;
      const double share = BusiestShare(
          std::chrono::duration<double>(at - previous).count(),
          session().speed_requested <= 1, fresh);
      previous = at;
      const uint32_t frames = xe::logging::GetFrameNumber();
      const uint32_t guest = xe::Clock::QueryGuestUptimeMillis();
      const double rate = guest > guest_before
                              ? double(frames - frames_before) * 1000.0 /
                                    double(guest - guest_before)
                              : 0.0;
      frames_before = frames;
      guest_before = guest;
      Session& s = session();
      std::unique_lock<std::mutex> state(s.lock, std::try_to_lock);
      if (!state.owns_lock() || !s.running || s.paused) {
        saturated = roomy = 0;
        pace = 0.0;
        continue;
      }
      const int requested = s.speed_requested;
      const double current = xe::Clock::guest_time_scalar();
      if (requested <= 1) {
        native = native > 0.0 ? native + (rate - native) * 0.3 : rate;
        saturated = roomy = hold = 0;
        pace = 0.0;
        ceiling = 10.0;
        continue;
      }
      if (!cvars::speed_follows_load) {
        if (current != double(requested)) {
          ApplySpeed(requested);
        }
        continue;
      }
      pace = pace > 0.0 ? pace + (rate - pace) * 0.5 : rate;
      if (pace > native * 1.15) {
        native = pace;
      }
      const bool late = pace < native * 0.9;
      const bool full = fresh >= 0.95 || (late && share >= 0.95);
      saturated = full ? saturated + 1 : 0;
      roomy = std::max(fresh, late ? share : 0.0) < 0.8 ? roomy + 1 : 0;
      if (hold) {
        --hold;
      }
      double target = current;
      if (saturated >= 2) {
        ceiling = std::max(1.0, current - 0.1);
        target = std::max(1.0, std::floor(current * 8.0) / 10.0);
        saturated = roomy = 0;
        hold = 12;
      } else if (roomy >= 8 && !hold) {
        if (current >= ceiling) {
          ceiling += 0.1;
        }
        target = std::max(current, std::min({double(requested), ceiling,
                                             std::ceil(current * 11.0) / 10.0}));
        roomy = 0;
      }
      if (target != current) {
        ApplySpeed(target);
      }
    }
  }

  std::mutex lock_;
  std::condition_variable wake_;
  std::thread worker_;
  bool quit_ = false;
  std::unordered_map<uint64_t, uint64_t> last_;
  std::unordered_map<uint64_t, double> resting_;
};

SpeedGovernor& governor() {
  static SpeedGovernor* g = new SpeedGovernor();
  return *g;
}

void ApplyAsked(Session& s) {
  if (!s.running) {
    return;
  }
  const int pause = s.pause_asked.exchange(-1);
  if (pause >= 0 && s.paused != bool(pause)) {
    s.paused = pause != 0;
    ApplyPause(s.paused);
#if XE_NW_FRAME_PIPELINE
    xe::ui::metal::InvalidateFrameHistory();
#endif
  }
  const int times = s.speed_asked.exchange(0);
  if (times) {
    s.speed_requested = times;
    ApplySpeed(times);
    governor().Kick();
  }
}

}

struct QuiesceResult {
  bool ok = false;
  uint32_t wait_us = 0;
  uint32_t freeze_us = 0;
  xe::kernel::GuestScheduler::CaptureReport report;
  std::string reason;
};

bool SubsystemsDrained(xe::Emulator* emulator, std::string* reason) {
  auto* kernel = emulator->kernel_state();
  auto* scheduler = kernel->guest_scheduler();
  if (!scheduler->HostCallsIdle()) {
    *reason = "host calls in flight";
    return false;
  }
  if (!kernel->DeferredWorkIdle()) {
    *reason = "deferred kernel work queued";
    return false;
  }
  if (auto* graphics = emulator->graphics_system()) {
    if (auto* cp = graphics->command_processor()) {
      if (!cp->IsDrained()) {
        *reason = "gpu commands pending";
        return false;
      }
    }
  }
  if (auto* audio = emulator->audio_system()) {
    if (auto* xma = audio->xma_decoder()) {
      if (!xma->IsIdle()) {
        *reason = "xma decoding";
        return false;
      }
    }
  }
  return true;
}

bool HostThreadsOutOfGuest(xe::Emulator* emulator, std::string* who) {
  auto threads = emulator->kernel_state()
                     ->object_table()
                     ->GetObjectsByType<xe::kernel::XThread>();
  for (auto& thread : threads) {
    if (thread->is_host_thread() &&
        thread->thread_state()->context()->guest_depth != 0) {
      *who = "host thread " + thread->name_snapshot() + " in guest code";
      return false;
    }
  }
  return true;
}

bool QuiescedNow(xe::Emulator* emulator, QuiesceResult& result) {
  auto* scheduler = emulator->kernel_state()->guest_scheduler();
  if (!scheduler->AllCaptured(&result.report)) {
    result.reason = "thread " + result.report.blocker;
    return false;
  }
  return SubsystemsDrained(emulator, &result.reason);
}

QuiesceResult QuiesceLocked(Session& s, int timeout_ms) {
  QuiesceResult result;
  auto* kernel = s.emulator ? s.emulator->kernel_state() : nullptr;
  auto* scheduler = kernel ? kernel->guest_scheduler() : nullptr;
  if (!scheduler) {
    result.reason = "no title";
    return result;
  }
  const auto begin = std::chrono::steady_clock::now();
  auto elapsed_us = [&begin]() {
    return uint32_t(std::chrono::duration_cast<std::chrono::microseconds>(
                        std::chrono::steady_clock::now() - begin)
                        .count());
  };
  const bool muted = x360core::audio_controls().muted.load();
  if (s.paused) {
    x360core::audio_controls().muted.store(true);
    ApplyPause(false);
  }
  auto* audio = s.emulator->audio_system();
  x360core::SetAudioPaused(true);
  if (audio) {
    audio->SetPaused(true);
  }
  const uint32_t timeout_us = uint32_t(std::max(timeout_ms, 1)) * 1000;
  bool reached = false;
  auto audio_resting = [&]() {
    if (audio && !audio->IsResting()) {
      result.reason = "audio worker running";
      return false;
    }
    return true;
  };
  while (!(reached = audio_resting() &&
                     HostThreadsOutOfGuest(s.emulator.get(), &result.reason)) &&
         elapsed_us() < timeout_us) {
    std::this_thread::sleep_for(std::chrono::microseconds(500));
  }
  if (reached) {
    scheduler->BeginCapture();
    while (!(reached = QuiescedNow(s.emulator.get(), result)) &&
           elapsed_us() < timeout_us) {
      std::this_thread::sleep_for(std::chrono::microseconds(500));
    }
  }
  result.wait_us = elapsed_us();
  if (reached) {
    ApplyPause(true);
    const uint32_t settle_until = elapsed_us() + 50000;
    while (!(reached = QuiescedNow(s.emulator.get(), result)) &&
           elapsed_us() < settle_until) {
      std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
    if (!reached) {
      ApplyPause(false);
    }
  }
  result.freeze_us = elapsed_us();
  if (!reached) {
    scheduler->EndCapture();
    if (s.paused) {
      ApplyPause(true);
      x360core::audio_controls().muted.store(muted);
    } else {
      x360core::SetAudioPaused(false);
      if (audio) {
        audio->SetPaused(false);
      }
    }
    return result;
  }
  x360core::audio_controls().muted.store(muted);
  result.ok = true;
  result.reason.clear();
  return result;
}

void ResumeLocked(Session& s) {
  auto* kernel = s.emulator ? s.emulator->kernel_state() : nullptr;
  auto* scheduler = kernel ? kernel->guest_scheduler() : nullptr;
  if (!scheduler) {
    return;
  }
  if (!s.paused) {
    ApplyPause(false);
  }
  scheduler->EndCapture();
}

extern "C" {

const char* x360c_version(void) { return X360C_VERSION_STRING; }

int x360c_unencrypted_only(void) { return 1; }

int x360c_probe(const char* path, x360c_title* out, uint8_t* icon,
                uint32_t icon_capacity) {
  if (!path || !out) {
    return Fail("probe: no path");
  }
  std::memset(out, 0, sizeof(*out));
  std::filesystem::path file = ExecutableIn(std::filesystem::u8path(path));
  std::vector<uint8_t> header;
  if (!ReadXexHeader(file, header)) {
    return Fail("probe: no readable executable");
  }
  out->flags |= X360C_TITLE_EXECUTABLE_FOUND;
  auto* xex = reinterpret_cast<const xe::xex2_header*>(header.data());
  uint32_t count = xex->header_count;
  if (0x18 + uint64_t(count) * 8 > header.size()) {
    return Fail("probe: damaged executable header");
  }
  for (uint32_t i = 0; i < count; ++i) {
    const auto& opt = xex->headers[i];
    const uint32_t needed = opt.key == XEX_HEADER_EXECUTION_INFO
                                ? sizeof(xe::xex2_opt_execution_info)
                                : opt.key == XEX_HEADER_FILE_FORMAT_INFO ? 8 : 0;
    if (needed && (uint64_t(opt.offset) + needed > header.size() ||
                   uint32_t(opt.offset) < 0x18 + count * 8 ||
                   (uint32_t(opt.offset) & 3))) {
      return Fail("probe: invalid optional header");
    }
  }
  xe::xex2_opt_execution_info* exec = nullptr;
  if (xe::GetXexOptHeader(xex, XEX_HEADER_EXECUTION_INFO, &exec) &&
      reinterpret_cast<uint8_t*>(exec) + sizeof(*exec) <=
          header.data() + header.size()) {
    out->media_id = exec->media_id;
    out->title_id = exec->title_id;
    out->disc_number = exec->disc_number;
    out->disc_count = exec->disc_count;
  }
  xe::xex2_opt_file_format_info* format = nullptr;
  if (xe::GetXexOptHeader(xex, XEX_HEADER_FILE_FORMAT_INFO, &format) &&
      reinterpret_cast<uint8_t*>(format) + 8 <= header.data() + header.size()) {
    if (format->encryption_type != xe::XEX_ENCRYPTION_NONE) {
      out->flags |= X360C_TITLE_ENCRYPTED;
    }
    if (format->compression_type != xe::XEX_COMPRESSION_NONE) {
      out->flags |= X360C_TITLE_COMPRESSED;
    }
  }
  std::string name = std::filesystem::u8path(path).filename().string();
  if (name == "default.xex") {
    name = std::filesystem::u8path(path).parent_path().filename().string();
  }
  std::snprintf(out->name, sizeof(out->name), "%s", name.c_str());
  return 0;
}

#if X360C_WITH_JIT
__attribute__((visibility("default"))) int x360c_use_jit_pool(const void* table) {
  auto* pool = static_cast<const NWJITPoolTable*>(table);
  if (!pool || pool->size < sizeof(NWJITPoolTable)) {
    return X360C_E_UNSUPPORTED;
  }
  g_pool.store(pool, std::memory_order_release);
  return 0;
}

__attribute__((visibility("default"))) int x360c_uses_jit(void) {
  return session().emulator && cvars::cpu == "a64";
}
#endif

int x360c_create(const x360c_options* options) {
  Session& s = session();
  Launching launching(s);
  std::lock_guard<std::mutex> guard(s.lock);
  if (!options || !options->data_dir || !options->cache_dir) {
    return Fail("create: data and cache folders are needed");
  }
  if (s.emulator) {
    if (s.running) {
      return Fail("create: a title is running");
    }
    s.language = options->language;
    s.country = options->country;
    s.preferred_language = options->preferred_language;
    s.profile_name = options->profile_name ? options->profile_name : "";
    return 0;
  }
  std::vector<std::string> args;
  BuildArguments(*options, args);
  s.language = options->language;
  s.country = options->country;
  s.preferred_language = options->preferred_language;
  s.profile_name = options->profile_name ? options->profile_name : "";
  std::vector<char*> argv;
  for (auto& a : args) {
    if (&a != &args.front()) {
      size_t eq = a.find('=');
      std::string name = a.substr(2, eq == std::string::npos ? std::string::npos
                                                             : eq - 2);
      bool known = (cvar::CmdVars && cvar::CmdVars->count(name)) ||
                   (cvar::ConfigVars && cvar::ConfigVars->count(name));
      if (!known) {
        continue;
      }
    }
    argv.push_back(a.data());
  }
  argv.push_back(nullptr);
  int argc = int(argv.size()) - 1;
  char** argvp = argv.data();
  cvar::ParseLaunchArguments(argc, argvp, "", {});
  static bool logging_started = false;
  if (!logging_started) {
    xe::InitializeLogging("x360c");
    logging_started = true;
  }

  std::filesystem::path data = std::filesystem::u8path(options->data_dir);
  std::filesystem::path cache = std::filesystem::u8path(options->cache_dir);
  std::error_code ec;
  std::filesystem::create_directories(data / "content", ec);
  std::filesystem::create_directories(cache, ec);

  auto emulator = std::make_unique<xe::Emulator>("", data, data / "content",
                                                 cache);
  xe::X_STATUS result = emulator->Setup(
      nullptr, nullptr, true,
      [](xe::cpu::Processor* processor) {
        return x360core::UnitAudioSystem::Create(processor);
      },
      []() { return x360core::CreateGraphicsSystem(); },
      [](xe::ui::Window* window) {
        std::vector<std::unique_ptr<xe::hid::InputDriver>> drivers;
        drivers.emplace_back(x360core::CreatePadDriver(window));
        return drivers;
      });
  if (XFAILED(result)) {
    char text[64];
    std::snprintf(text, sizeof(text), "create: setup failed %08X", result);
    return Fail(text);
  }
  auto on_title_end = []() {
    x360core::StopDiscs();
    session().title_ended.store(true);
    x360core::audio_controls().muted.store(true);
    return true;
  };
  emulator->set_on_exit_to_dashboard(on_title_end);
  emulator->set_on_power_off(on_title_end);
  s.emulator = std::move(emulator);
  return 0;
}

int x360c_set_surface(void* metal_layer, uint32_t width, uint32_t height,
                      float scale) {
  x360core::SetSurface(metal_layer, width, height, scale);
  return 0;
}

int RunLocked(Session& s, const char* path, x360c_progress_fn progress,
              void* ctx, bool restore);
int StopLocked(Session& s);

int x360c_run(const char* path, x360c_progress_fn progress, void* ctx) {
  Session& s = session();
  Launching launching(s);
  std::lock_guard<std::mutex> guard(s.lock);
  return RunLocked(s, path, progress, ctx, false);
}

int RunLocked(Session& s, const char* path, x360c_progress_fn progress,
              void* ctx, bool restore) {
  if (!s.emulator) {
    return Fail("run: not created");
  }
  if (s.running) {
    return Fail("run: a title is running");
  }
  x360c_title title;
  if (x360c_probe(path, &title, nullptr, 0) != 0) {
    return -1;
  }
  if (title.flags & X360C_TITLE_ENCRYPTED) {
    return Fail("run: the executable is encrypted");
  }
  if (progress) progress(ctx, X360C_STAGE_LOADING, 0, 1);
  xe::X_STATUS result = s.emulator->SetupSubsystems();
  if (XFAILED(result)) {
    char text[64];
    std::snprintf(text, sizeof(text), "run: subsystems failed %08X", result);
    return Fail(text);
  }
#if XE_NW_FRAME_PIPELINE
  xe::ui::metal::BeginFrameSession();
#endif
  x360core::SetFrameCallback(s.frame_fn, s.frame_ctx);
  x360core::AttachPresentation(s.emulator->graphics_system());
  auto executable = ExecutableIn(std::filesystem::u8path(path));
  const uint32_t regions = TitleRegions(executable);
  int32_t language = 0, country = 0;
  ChooseLocale(regions, s.language, s.country, s.preferred_language, language,
               country);
  cvars::user_language = language;
  cvars::user_country = country;
  XELOGI("x360c: regions {:08X}, console language {}, country {}", regions,
         language, country);
  xe::ExceptionHandler::MoveToFront();
  SignIn(s.emulator.get(), s.profile_name);
  s.title_ended.store(false);
  s.stopped = false;
  x360core::audio_controls().paused.store(false);
  x360core::audio_controls().muted.store(s.muted);
  x360core::StartDiscs(s.emulator.get(), title, executable);
  s.frames_base = xe::logging::GetFrameNumber();
  xe::cpu::backend::record_extern_frames = cvars::save_states;
  if (restore) {
    s.emulator->RequestRestoreLaunch();
  }
  result = s.emulator->LaunchPath(executable);
  if (XFAILED(result)) {
    x360core::StopDiscs();
    char text[64];
    std::snprintf(text, sizeof(text), "run: launch failed %08X", result);
    return Fail(text);
  }
  s.running = true;
  s.title_path = path;
  s.speed_requested = 1;
  governor().Start();
  s.rate_start = std::chrono::steady_clock::now();
  s.rate_frames_start = xe::logging::GetFrameNumber();
  s.cpu_ns_start = ProcessCpuNs();
  if (progress) progress(ctx, X360C_STAGE_RUNNING, 1, 1);
  return 0;
}

int x360c_swap_disc(const char* folder) {
  int result = x360core::SwapDisc(folder);
  switch (result) {
    case X360C_E_DISC_TITLE: last_error = "disc belongs to another title"; break;
    case X360C_E_DISC_COUNT: last_error = "disc count mismatch"; break;
    case X360C_E_DISC_NUMBER: last_error = "wrong disc number"; break;
    case X360C_E_DISC_ENCRYPTED: last_error = "encrypted disc"; break;
    case X360C_E_DISC_FOLDER: last_error = "unreadable disc folder"; break;
    case X360C_E_DISC_BUSY: last_error = "drive unavailable or request changed"; break;
  }
  return result;
}


int x360c_set_save_states(int on) {
  cvars::save_states = on != 0;
  xe::cpu::backend::record_extern_frames = cvars::save_states;
  return 0;
}

int x360c_save_state(const char* path) {
  Session& s = session();
  std::lock_guard<std::mutex> guard(s.lock);
  if (!s.running || !path) {
    return Fail("save state: not running");
  }
  if (!cvars::save_states) {
    last_error = "save states are off";
    return X360C_E_UNSUPPORTED;
  }
  const auto begin = std::chrono::steady_clock::now();
  QuiesceResult q = QuiesceLocked(s, 2000);
  if (!q.ok) {
    last_error = "not now: " + q.reason;
    XELOGW("x360c: save state not now: {}", q.reason);
    return X360C_E_NOT_NOW;
  }
  xe::kernel::XTimer::HoldAll(true);
  x360core::SaveStats stats;
  std::string failure;
  const bool ok =
      x360core::SaveStateFile(s.emulator.get(), path, &stats, &failure);
  xe::kernel::XTimer::HoldAll(false);
  ResumeLocked(s);
  const auto total_us = std::chrono::duration_cast<std::chrono::microseconds>(
                            std::chrono::steady_clock::now() - begin)
                            .count();
  if (!ok) {
    last_error = "save state: " + failure;
    XELOGW("x360c: save state failed: {}", failure);
    return failure.rfind("object", 0) == 0 || failure == "gpu reports pending"
               ? X360C_E_NOT_NOW
               : X360C_E_STATE_FILE;
  }
  XELOGI(
      "x360c: state saved, quiesce {} us, collect {} us, write {} us, total {} "
      "us, raw {} MB, file {} MB, memory {} MB of which zero {} MB, edram {}",
      q.freeze_us, stats.collect_us, stats.write_us, total_us,
      stats.raw_size >> 20, stats.file_size >> 20, stats.memory_raw >> 20,
      stats.memory_zero >> 20, stats.edram);
  return 0;
}

int x360c_load_state(const char* path) {
  Session& s = session();
  Launching launching(s);
  std::lock_guard<std::mutex> guard(s.lock);
  if (!s.running || !path) {
    return Fail("load state: not running");
  }
  if (!cvars::save_states) {
    last_error = "save states are off";
    return X360C_E_UNSUPPORTED;
  }
  const auto begin = std::chrono::steady_clock::now();
  x360core::StateHeader header;
  std::string failure;
  if (!x360core::ValidateStateFile(path, s.emulator->title_id(), &header,
                                   &failure)) {
    last_error = "load state: " + failure;
    XELOGW("x360c: state refused: {}", failure);
    return failure == "made by another engine build" ? X360C_E_STATE_BUILD
           : failure == "made by another title"      ? X360C_E_STATE_TITLE
                                                     : X360C_E_STATE_FILE;
  }
  const auto validated = std::chrono::steady_clock::now();
  const bool paused = s.paused;
  bool in_place = false;
  QuiesceResult q = QuiesceLocked(s, 2000);
  if (q.ok) {
    xe::kernel::XTimer::HoldAll(true);
    auto* kernel = s.emulator->kernel_state();
    if (kernel->DropGuestThreads(2000)) {
      kernel->guest_scheduler()->EndCapture();
      in_place = true;
    } else {
      XELOGW("x360c: guest threads did not stop, relaunching for the load");
    }
  } else {
    XELOGW("x360c: load not in place: {}", q.reason);
  }
  const auto stopped = std::chrono::steady_clock::now();
  if (!in_place) {
    xe::kernel::XTimer::HoldAll(false);
    const std::string title_path = s.title_path;
    governor().Stop();
    StopLocked(s);
    if (RunLocked(s, title_path.c_str(), nullptr, nullptr, true) != 0) {
      return X360C_E_STATE_FILE;
    }
    ApplyPause(true);
  }
  const auto launched = std::chrono::steady_clock::now();
  x360core::LoadStats stats;
  if (!x360core::LoadStateFile(s.emulator.get(), path, &stats, &failure)) {
    last_error = "load state: " + failure;
    XELOGE("x360c: state load failed: {}", failure);
    const std::string title_path = s.title_path;
    governor().Stop();
    xe::kernel::XTimer::HoldAll(false);
    StopLocked(s);
    if (RunLocked(s, title_path.c_str(), nullptr, nullptr, false) == 0 &&
        paused) {
      ApplyPause(true);
    }
    last_error = "load state: " + failure;
    return X360C_E_STATE_FILE;
  }
  x360core::ForgetPresses();
  s.emulator->kernel_state()->RestoreStart();
  xe::kernel::XTimer::HoldAll(false);
  s.paused = paused;
  if (!paused) {
    ApplyPause(false);
  }
  auto us = [](auto a, auto b) {
    return (long long)std::chrono::duration_cast<std::chrono::microseconds>(b -
                                                                           a)
        .count();
  };
  const auto end = std::chrono::steady_clock::now();
  XELOGI(
      "x360c: state loaded{}, validate {} us, stop {} us, launch {} us, read {} "
      "us, kernel {} us, memory {} us, objects {} us, devices {} us, total {} "
      "us",
      in_place ? " in place" : "", us(begin, validated), us(validated, stopped),
      us(stopped, launched),
      stats.validate_us, stats.kernel_us, stats.memory_us, stats.objects_us,
      stats.devices_us, us(begin, end));
  return 0;
}

int x360c_state_info(const char* path, x360c_state_summary* out) {
  if (!path || !out) {
    return Fail("state info: bad arguments");
  }
  x360core::StateHeader header;
  if (!x360core::ReadStateHeader(path, &header)) {
    last_error = "state info: not a state file";
    return X360C_E_STATE_FILE;
  }
  std::memset(out, 0, sizeof(*out));
  out->title_id = header.title_id;
  out->disc_number = header.disc_number;
  out->format_version = header.format_version;
  out->created_unix = header.created_unix;
  out->file_size = header.file_size;
  out->loadable = x360core::StateReadable(header);
  return 0;
}


int x360c_pause(int paused) {
  Session& s = session();
  s.pause_asked.store(paused != 0);
  if (s.launching.load()) {
    return 0;
  }
  std::lock_guard<std::mutex> guard(s.lock);
  if (!s.running) {
    return Fail("pause: not running");
  }
  ApplyAsked(s);
  return 0;
}

int x360c_set_speed(int times) {
  Session& s = session();
  if (times < 1 || times > 10) {
    return Fail("speed: 1 to 10");
  }
  s.speed_asked.store(times);
  if (s.launching.load()) {
    return 0;
  }
  std::lock_guard<std::mutex> guard(s.lock);
  if (!s.running) {
    return Fail("speed: not running");
  }
  ApplyAsked(s);
  return 0;
}

int x360c_stop(void) {
  governor().Stop();
  Session& s = session();
  std::lock_guard<std::mutex> guard(s.lock);
  s.pause_asked.store(-1);
  s.speed_asked.store(0);
  return StopLocked(s);
}

int StopLocked(Session& s) {
  if (!s.running) {
    return 0;
  }
  s.speed_requested = 1;
  ApplySpeed(1);
  x360core::StopDiscs();
  x360core::audio_controls().muted.store(true);
  if (s.paused) {
    ApplyPause(false);
  }
  xe::threading::SetMultiWaitRest(false);
  x360core::DetachPresentation();
#if XE_NW_FRAME_PIPELINE
  xe::ui::metal::InvalidateFrameHistory();
#endif
  s.emulator->ResetTitle();
  s.running = false;
  s.paused = false;
  s.stopped = true;
  return 0;
}

void x360c_destroy(void) {
  if (session().running) {
    x360c_stop();
  }
  {
    Session& s = session();
    std::lock_guard<std::mutex> guard(s.lock);
    s.emulator.reset();
    s.stopped = false;
  }
  x360core::SetSurface(nullptr, 0, 0, 1.0f);
}

int x360c_can_restart(void) { return 1; }

void x360c_set_buttons(uint32_t mask) {
  auto& pad = x360core::pad_state();
  mask &= 0xFFFFu;
  const uint32_t before = pad.buttons.exchange(mask, std::memory_order_acq_rel);
  if (before != mask) {
    const uint32_t pressed = mask & ~before;
    if (pressed) {
      pad.pressed_since_state.fetch_or(pressed, std::memory_order_acq_rel);
      pad.pressed_since_keystroke.fetch_or(pressed, std::memory_order_acq_rel);
    }
    pad.generation.fetch_add(1, std::memory_order_relaxed);
  }
}

static int32_t AxisValue(float v) {
  if (!(v == v)) return 0;
  v = std::fmax(-1.0f, std::fmin(1.0f, v));
  return v >= 0.0f ? int32_t(std::lround(v * 32767.0f))
                   : int32_t(std::lround(v * 32768.0f));
}

void x360c_set_sticks(float lx, float ly, float rx, float ry) {
  auto& pad = x360core::pad_state();
  pad.lx.store(AxisValue(lx), std::memory_order_relaxed);
  pad.ly.store(AxisValue(ly), std::memory_order_relaxed);
  pad.rx.store(AxisValue(rx), std::memory_order_relaxed);
  pad.ry.store(AxisValue(ry), std::memory_order_relaxed);
  pad.generation.fetch_add(1, std::memory_order_relaxed);
}

void x360c_set_triggers(float left, float right) {
  auto to_byte = [](float v) -> uint32_t {
    if (!(v == v)) return 0;
    return uint32_t(std::lround(std::fmax(0.0f, std::fmin(1.0f, v)) * 255.0f));
  };
  auto& pad = x360core::pad_state();
  pad.triggers.store(to_byte(left) | (to_byte(right) << 8),
                     std::memory_order_relaxed);
  pad.generation.fetch_add(1, std::memory_order_relaxed);
}

void x360c_get_vibration(float* left, float* right) {
  uint32_t v = x360core::pad_state().vibration.load(std::memory_order_relaxed);
  if (left) *left = float(v & 0xFFFF) / 65535.0f;
  if (right) *right = float(v >> 16) / 65535.0f;
}

int x360c_get_stats(x360c_stats* out) {
  if (!out) {
    return -1;
  }
  Session& s = session();
  std::memset(out, 0, sizeof(*out));
  if (s.launching.load()) {
    out->state = X360C_STATE_IDLE;
#if X360C_WITH_METAL
    out->shaders_pending = xe::gpu::metal::PendingCompileCount();
#endif
    return 0;
  }
  static std::mutex last_lock;
  static x360c_stats last{};
  std::unique_lock<std::mutex> guard(s.lock, std::try_to_lock);
  if (!guard.owns_lock()) {
    std::lock_guard<std::mutex> kept(last_lock);
    *out = last;
    return 0;
  }
  struct Keep {
    x360c_stats* out;
    ~Keep() {
      std::lock_guard<std::mutex> kept(last_lock);
      last = *out;
    }
  } keep{out};
#if XE_NW_FRAME_PIPELINE
  const auto display = xe::ui::metal::ReadFrameStats();
  out->presented_frames = display.presented;
  out->generated_frames = display.generated;
#endif
  out->state = s.stopped ? X360C_STATE_STOPPED : X360C_STATE_IDLE;
  if (!s.running) {
    return 0;
  }
  out->state = s.title_ended.load()
                   ? X360C_STATE_TITLE_ENDED
                   : (s.paused ? X360C_STATE_PAUSED : X360C_STATE_RUNNING);
  auto now = std::chrono::steady_clock::now();
  double seconds = std::chrono::duration<double>(now - s.rate_start).count();
  uint32_t frames = xe::logging::GetFrameNumber();
  if (seconds >= 1.0) {
    uint64_t cpu_ns = ProcessCpuNs();
    s.fps = float((frames - s.rate_frames_start) / seconds);
    s.cpu_cores = float((cpu_ns - s.cpu_ns_start) / 1e9 / seconds);
    s.rate_start = now;
    s.rate_frames_start = frames;
    s.cpu_ns_start = cpu_ns;
  }
  out->fps = s.paused ? 0.0f : s.fps;
  out->cpu_cores = s.cpu_cores;
  out->frames = frames - s.frames_base;
  out->vblank_hz = float(GetGuestVblankRateHz());
#if X360C_WITH_METAL
  out->shaders_pending = xe::gpu::metal::PendingCompileCount();
#endif
  return 0;
}

int x360c_get_preparation(uint32_t* done, uint32_t* total) {
#if X360C_WITH_METAL
  uint32_t prepared = 0, all = 0;
  if (!xe::gpu::metal::PreparationProgress(prepared, all)) {
    return 0;
  }
  if (done) *done = prepared;
  if (total) *total = all;
  return 1;
#else
  return 0;
#endif
}

int x360c_skip_preparation(void) {
#if X360C_WITH_METAL
  xe::gpu::metal::SkipPreparation();
#endif
  return 0;
}

void x360c_set_frame_callback(x360c_frame_fn fn, void* ctx) {
  Session& s = session();
  std::lock_guard<std::mutex> guard(s.lock);
  s.frame_fn = fn;
  s.frame_ctx = ctx;
  x360core::SetFrameCallback(fn, ctx);
}

int x360c_set_resolution_scale(int scale) {
  if (scale < 1 || scale > 3) {
    return Fail("resolution scale out of range");
  }
  Session& s = session();
  std::lock_guard<std::mutex> guard(s.lock);
  cvars::draw_resolution_scale_x = scale;
  cvars::draw_resolution_scale_y = scale;
  return s.running ? 1 : 0;
}

int x360c_set_upscale(int mode) {
#if X360C_WITH_METAL
  if (mode < 0 || mode > 4) {
    last_error = "upscale mode out of range";
    return X360C_E_UNSUPPORTED;
  }
#if XE_NW_FRAME_PIPELINE
  xe::ui::metal::SetFrameUpscale(mode);
#else
  cvars::metal_presenter_use_metalfx = mode != 0;
#endif
  return 0;
#else
  (void)mode;
  return X360C_E_UNSUPPORTED;
#endif
}

int x360c_set_quick_poll_waits(int on) {
  cvars::guest_poll_wait_quick_arm = on != 0;
  return 0;
}

int x360c_set_frame_hold(int on) {
#if X360C_WITH_METAL
  cvars::present_hold_incomplete = on != 0;
  return 0;
#else
  (void)on;
  return X360C_E_UNSUPPORTED;
#endif
}

int x360c_set_frame_gen(int mode) {
#if XE_NW_FRAME_PIPELINE
  if (mode < 0 || mode > 3) return Fail("frame generation mode out of range");
  xe::ui::metal::SetFrameGeneration(mode);
  return 0;
#else
  if (mode == 0) {
    return 0;
  }
  last_error = "frame generation is not in this build";
  return X360C_E_UNSUPPORTED;
#endif
}

int x360c_capture_frame(uint8_t* pixels, uint32_t capacity, uint32_t* width,
                        uint32_t* height) {
  Session& s = session();
  std::lock_guard<std::mutex> guard(s.lock);
  if (!s.emulator) {
    return -1;
  }
  return x360core::CaptureFrame(s.emulator->graphics_system(), pixels,
                                capacity, width, height);
}

void x360c_set_muted(int muted) {
  session().muted = muted != 0;
  x360core::audio_controls().muted.store(muted != 0);
}

void x360c_set_thermal_state(int state) { (void)state; }

const char* x360c_last_error(void) {
  return last_error.c_str();
}

}
