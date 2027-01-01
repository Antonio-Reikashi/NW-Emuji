// Copyright 2026 NW-Emuji contributors
// SPDX-License-Identifier: GPL-2.0-or-later

#include "NWDolphin/NWDolphin.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <filesystem>
#include <functional>
#include <future>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <fmt/format.h>

#include "AudioCommon/AudioCommon.h"
#include "AudioCommon/Mixer.h"
#include "Common/CommonPaths.h"
#include "Common/Config/Config.h"
#include "Common/FileUtil.h"
#include "Common/IniFile.h"
#include "Common/MemoryUtil.h"
#include "Common/NWThreadQoS.h"
#include "Common/WindowSystemInfo.h"
#include "Core/Boot/Boot.h"
#include "Core/BootManager.h"
#include "Common/Crypto/SHA1.h"
#include "DiscIO/Blob.h"
#include "DiscIO/DiscUtils.h"
#include "DiscIO/Volume.h"
#include "DiscIO/VolumeDisc.h"
#include "DiscIO/WIABlob.h"
#include "DiscIO/VolumeWii.h"
#include "Core/PowerPC/NWSprintConfig.h"
#include "Core/Config/GraphicsSettings.h"
#include "Common/MsgHandler.h"
#include "Core/Config/MainSettings.h"
#include "Core/Core.h"
#include "Core/Host.h"
#include "Core/PowerPC/PowerPC.h"
#include "Core/State.h"
#include "Core/System.h"
#include "Core/Config/SYSCONFSettings.h"
#include "Core/Config/WiimoteSettings.h"
#include "Core/HW/NWWiimoteControl.h"
#include "Core/HW/SI/SI_Device.h"
#include "Core/HW/Wiimote.h"
#include "Core/HW/WiimoteEmu/WiimoteEmu.h"
#include "DiscIO/Blob.h"
#include "DiscIO/Enums.h"
#include "InputCommon/ControllerEmu/ControlGroup/Attachments.h"
#include "InputCommon/ControllerEmu/ControllerEmu.h"
#include "InputCommon/ControllerInterface/ControllerInterface.h"
#include "InputCommon/ControllerInterface/NW/NWInput.h"
#include "UICommon/GameFile.h"
#include "UICommon/UICommon.h"
#include "VideoCommon/Fifo.h"
#include "VideoCommon/FrameDumper.h"
#include "VideoCommon/PerformanceMetrics.h"
#include "VideoCommon/Present.h"
#include "VideoCommon/VideoConfig.h"


#if NW_CI_IDLE_EXT
extern std::atomic<unsigned long long> g_nw_idle_ext_fires;
extern bool g_nw_idle_ext_enabled;
#endif
extern std::atomic<int> g_nw_prepare_active;
extern std::atomic<unsigned> g_nw_prepare_done, g_nw_prepare_total;
extern std::atomic<bool> g_nw_prepare_skip;
extern std::atomic<int> g_nw_prepare_cap_s;
extern std::atomic<unsigned long long> g_nw_stall_count, g_nw_stall_us, g_nw_stall_max_us;
namespace
{
class HostThread
{
public:
  HostThread() : m_thread([this] { Loop(); }) {}

  template <typename F>
  auto Run(F&& f) -> decltype(f())
  {
    using R = decltype(f());
    std::packaged_task<R()> task(std::forward<F>(f));
    auto future = task.get_future();
    {
      std::lock_guard lk(m_mutex);
      m_jobs.emplace_back([&task] { task(); });
    }
    m_cv.notify_one();
    return future.get();
  }

private:
  void Loop()
  {
    pthread_setname_np("NW Dolphin host");
    NWThreadQoS::Apply(NWThreadQoS::Role::Support);
    while (true)
    {
      std::deque<std::function<void()>> jobs;
      {
        std::unique_lock lk(m_mutex);
        m_cv.wait_for(lk, std::chrono::milliseconds(10), [this] { return !m_jobs.empty(); });
        jobs.swap(m_jobs);
      }
      for (auto& job : jobs)
        job();
      Core::HostDispatchJobs(Core::System::GetInstance());
    }
  }

  std::mutex m_mutex;
  std::condition_variable m_cv;
  std::deque<std::function<void()>> m_jobs;
  std::thread m_thread;
};

HostThread* s_host = nullptr;
std::mutex s_init_mutex;
bool s_initialized = false;
bool s_dual_core = true;
int s_shader_mode = 2;
bool s_wait_for_shaders = true;
bool s_smooth_presentation = true;
void* s_layer = nullptr;

constexpr const char* kPadIni = R"([GCPad1]
Device = NW/0/Pad
Buttons/A = `A`
Buttons/B = `B`
Buttons/X = `X`
Buttons/Y = `Y`
Buttons/Z = `Z`
Buttons/Start = `Start`
Main Stick/Up = `Main Up`
Main Stick/Down = `Main Down`
Main Stick/Left = `Main Left`
Main Stick/Right = `Main Right`
Main Stick/Calibration = 100.00 141.42 100.00 141.42 100.00 141.42 100.00 141.42
C-Stick/Up = `C Up`
C-Stick/Down = `C Down`
C-Stick/Left = `C Left`
C-Stick/Right = `C Right`
C-Stick/Calibration = 100.00 141.42 100.00 141.42 100.00 141.42 100.00 141.42
Triggers/L = `L`
Triggers/R = `R`
Triggers/L-Analog = `L-Analog`
Triggers/R-Analog = `R-Analog`
D-Pad/Up = `Up`
D-Pad/Down = `Down`
D-Pad/Left = `Left`
D-Pad/Right = `Right`
)";

int s_wii_language = -1;
int s_wii_app_language = 1;
bool s_wii_widescreen = true;
int s_wii_sensor_bar = 0;
int s_wii_ir_sensitivity = 3;
bool s_wii_pal60 = true;
bool s_wii_screensaver = false;
bool s_wii_speaker = false;
bool s_wii_gc_pads = true;
std::array<bool, 4> s_wiimote_connected{true, false, false, false};

struct NWDiscFacts
{
  int type = NWD_DISC_UNKNOWN;
  int container = NWD_CONTAINER_OTHER;
  bool needs_title_key = false;
  int region = -1;
  std::string game_id;
  u64 raw_size = 0;
};

NWDiscFacts ProbeDisc(const std::string& path)
{
  NWDiscFacts f;
  std::unique_ptr<DiscIO::Volume> volume = DiscIO::CreateVolume(path);
  if (!volume)
    return f;
  switch (volume->GetVolumeType())
  {
  case DiscIO::Platform::GameCubeDisc:
    f.type = NWD_DISC_GAMECUBE;
    break;
  case DiscIO::Platform::WiiDisc:
    f.type = NWD_DISC_WII;
    f.needs_title_key = static_cast<const DiscIO::VolumeWii*>(volume.get())->NWNeedsTitleKey();
    break;
  case DiscIO::Platform::WiiWAD:
    f.type = NWD_DISC_WII_WAD;
    f.needs_title_key = true;
    break;
  default:
    break;
  }
  switch (volume->GetBlobType())
  {
  case DiscIO::BlobType::PLAIN:
  case DiscIO::BlobType::SPLIT_PLAIN:
    f.container = NWD_CONTAINER_ISO;
    break;
  case DiscIO::BlobType::WBFS: f.container = NWD_CONTAINER_WBFS; break;
  case DiscIO::BlobType::RVZ: f.container = NWD_CONTAINER_RVZ; break;
  case DiscIO::BlobType::WIA: f.container = NWD_CONTAINER_WIA; break;
  case DiscIO::BlobType::CISO: f.container = NWD_CONTAINER_CISO; break;
  case DiscIO::BlobType::GCZ: f.container = NWD_CONTAINER_GCZ; break;
  default: break;
  }
  const DiscIO::Region r = volume->GetRegion();
  f.region = r == DiscIO::Region::NTSC_J ? 0 :
             r == DiscIO::Region::NTSC_U ? 1 :
             r == DiscIO::Region::PAL    ? 2 :
             r == DiscIO::Region::NTSC_K ? 4 :
                                           -1;
  f.game_id = volume->GetGameID();
  f.raw_size = volume->GetRawSize();
  return f;
}

int WiiLanguageFor(const NWDiscFacts& f)
{
  if (s_wii_language >= 0)
    return s_wii_language;
  if (f.region == 0 || (f.game_id.size() >= 4 && f.game_id[3] == 'J'))
    return 0;
  if (f.region == 4)
    return 9;
  return s_wii_app_language;
}

void ApplyWiiConfig(const NWDiscFacts& f)
{
  const bool wii = f.type == NWD_DISC_WII;
  if (wii)
  {
    Config::SetCurrent(Config::SYSCONF_LANGUAGE, u32(WiiLanguageFor(f)));
    Config::SetCurrent(Config::SYSCONF_WIDESCREEN, s_wii_widescreen);
    Config::SetCurrent(Config::SYSCONF_SENSOR_BAR_POSITION, u32(1));
    NWWiimote::ApplyPointerCalibration(s_wii_widescreen);
    Config::SetCurrent(Config::SYSCONF_SENSOR_BAR_SENSITIVITY,
                       u32(std::clamp(s_wii_ir_sensitivity, 1, 5)));
    Config::SetCurrent(Config::SYSCONF_PAL60, s_wii_pal60);
    Config::SetCurrent(Config::SYSCONF_SCREENSAVER, s_wii_screensaver);
    Config::SetCurrent(Config::MAIN_WIIMOTE_ENABLE_SPEAKER, s_wii_speaker);
    for (int p = 0; p < 4; p++)
    {
      Config::SetCurrent(Config::GetInfoForWiimoteSource(p),
                         s_wiimote_connected[p] ? WiimoteSource::Emulated : WiimoteSource::None);
    }
  }
  Config::SetCurrent(Config::GetInfoForSIDevice(0),
                     (!wii || s_wii_gc_pads) ? SerialInterface::SIDEVICE_GC_CONTROLLER :
                                               SerialInterface::SIDEVICE_NONE);
}

void ApplyFixedConfig()
{
  Config::SetBase(Config::MAIN_USE_PANIC_HANDLERS, false);
  Common::SetEnableAlert(false);
  Config::SetCurrent(Config::MAIN_CPU_CORE, PowerPC::DefaultCPUCore());
  Config::SetCurrent(Config::MAIN_FASTMEM, false);
  Config::SetCurrent(Config::MAIN_FASTMEM_ARENA, false);
  Config::SetCurrent(Config::MAIN_LARGE_ENTRY_POINTS_MAP, false);
  Config::SetCurrent(Config::MAIN_DSP_HLE, true);
  Config::SetCurrent(Config::MAIN_SKIP_IPL, true);
  Config::SetCurrent(Config::MAIN_GFX_BACKEND, std::string("Metal"));
  Config::SetCurrent(Config::MAIN_AUDIO_BACKEND, std::string(BACKEND_COREAUDIO));
  Config::SetCurrent(Config::MAIN_OSD_MESSAGES, false);
  Config::SetCurrent(Config::MAIN_ANALYTICS_PERMISSION_ASKED, true);
  Config::SetCurrent(Config::MAIN_ANALYTICS_ENABLED, false);
  Config::SetCurrent(Config::GFX_SHOW_FPS, false);
  Config::SetCurrent(Config::GFX_WAIT_FOR_SHADERS_BEFORE_STARTING, s_wait_for_shaders);
  Config::SetCurrent(Config::GFX_SHADER_COMPILATION_MODE,
                     static_cast<ShaderCompilationMode>(std::clamp(s_shader_mode, 0, 3)));
  Config::SetCurrent(Config::GFX_SHADER_CACHE, true);
  Config::SetCurrent(Config::GFX_SAVE_TEXTURE_CACHE_TO_STATE, false);
  Config::SetCurrent(Config::MAIN_SMOOTH_EARLY_PRESENTATION, s_smooth_presentation);
}

bool WaitFile(const std::string& path, std::filesystem::file_time_type after, int timeout_ms)
{
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  std::error_code ec;
  std::uintmax_t last_size = 0;
  int stable = 0;
  while (std::chrono::steady_clock::now() < deadline)
  {
    if (std::filesystem::exists(path, ec) && std::filesystem::last_write_time(path, ec) >= after)
    {
      const auto size = std::filesystem::file_size(path, ec);
      stable = (size > 0 && size == last_size) ? stable + 1 : 0;
      last_size = size;
      if (stable >= 2)
        return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  return false;
}
}

static bool NWIsEncryptedWii(const char* path, nwd_disc_info* info)
{
  std::unique_ptr<DiscIO::Volume> volume = DiscIO::CreateVolume(path);
  if (!volume)
    return false;
  bool encrypted = false;
  if (volume->GetVolumeType() == DiscIO::Platform::WiiWAD)
    encrypted = true;
  else if (volume->GetVolumeType() == DiscIO::Platform::WiiDisc)
    encrypted = static_cast<const DiscIO::VolumeWii*>(volume.get())->NWNeedsTitleKey();
  if (encrypted && info)
  {
    const std::string id = volume->GetGameID();
    std::memcpy(info->game_id, id.data(), std::min(sizeof(info->game_id) - 1, id.size()));
    info->is_wii = 1;
    info->file_size = volume->GetRawSize();
  }
  return encrypted;
}

extern "C" {

int nwd_init(const char* user_dir)
{
  std::lock_guard lk(s_init_mutex);
  if (s_initialized)
    return 1;
  if (!user_dir)
    return 0;
  s_host = new HostThread();
  const std::string user(user_dir);
  s_initialized = s_host->Run([&user] {
    UICommon::SetUserDirectory(user);
    UICommon::CreateDirectories();
    UICommon::Init();
    ApplyFixedConfig();
    File::WriteStringToFile(File::GetUserPath(D_CONFIG_IDX) + "GCPadNew.ini", kPadIni);
    File::WriteStringToFile(File::GetUserPath(D_CONFIG_IDX) + "WiimoteNew.ini", ciface::NW::MakeWiimoteIni());
    WindowSystemInfo wsi(WindowSystemType::iOS, nullptr, nullptr, nullptr);
    UICommon::InitControllers(wsi);
    return true;
  });
  return s_initialized ? 1 : 0;
}

#ifdef NW_JIT_POOL
extern "C" __attribute__((visibility("default"))) int nwd_use_jit_pool(const void* table)
{
  return Common::UseJITPool(table) ? 1 : 0;
}

extern "C" __attribute__((visibility("default"))) int nwd_uses_jit(void)
{
  auto& system = Core::System::GetInstance();
  return Core::IsRunning(system) &&
         Config::Get(Config::MAIN_CPU_CORE) == PowerPC::CPUCore::JITARM64;
}
#endif

const char* nwd_version(void)
{
#ifdef NW_JIT_POOL
  return "Dolphin 32a2b828 + NW sprint (JitArm64, sideload)";
#endif
  return "Dolphin 32a2b828 + NW sprint (CachedInterpreter, no JIT)";
}

int nwd_decrypted_only(void)
{
  return 1;
}

int nwd_probe(const char* path, nwd_disc_info* info, uint32_t* banner_rgba,
              uint32_t banner_capacity_pixels)
{
  if (!path || !info)
    return 0;
  std::memset(info, 0, sizeof(*info));
  if (NWIsEncryptedWii(path, info))
    return NWD_ERR_ENCRYPTED_UNSUPPORTED;
  UICommon::GameFile game(path);
  if (!game.IsValid())
    return 0;
  const auto copy = [](char* dst, size_t cap, const std::string& src) {
    const size_t n = std::min(cap - 1, src.size());
    std::memcpy(dst, src.data(), n);
    dst[n] = 0;
  };
  copy(info->game_id, sizeof(info->game_id), game.GetGameID());
  copy(info->title, sizeof(info->title),
       game.GetName(UICommon::GameFile::Variant::LongAndNotCustom));
  copy(info->maker, sizeof(info->maker),
       game.GetMaker(UICommon::GameFile::Variant::LongAndNotCustom));
  info->file_size = game.GetFileSize();
  info->is_wii = game.GetPlatform() == DiscIO::Platform::WiiDisc ||
                 game.GetPlatform() == DiscIO::Platform::WiiWAD;
  const auto& banner = game.GetBannerImage();
  info->banner_width = banner.width;
  info->banner_height = banner.height;
  if (banner_rgba && !banner.buffer.empty() &&
      banner.buffer.size() <= static_cast<size_t>(banner_capacity_pixels))
  {
    std::memcpy(banner_rgba, banner.buffer.data(), banner.buffer.size() * sizeof(u32));
  }
  return 1;
}

int nwd_probe_ex(const char* path, nwd_disc_info_ex* info, uint32_t* banner_rgba,
                 uint32_t banner_capacity_pixels)
{
  if (!path || !info || info->struct_size < sizeof(nwd_disc_info_ex))
    return 0;
  const uint32_t size = info->struct_size;
  std::memset(info, 0, sizeof(nwd_disc_info_ex));
  info->struct_size = size;
  const NWDiscFacts f = ProbeDisc(path);
  if (f.type == NWD_DISC_UNKNOWN)
    return 0;
  info->disc_type = f.type;
  info->container = f.container;
  info->needs_title_key = f.needs_title_key ? 1 : 0;
  info->region = f.region;
  info->default_language = f.type == NWD_DISC_WII ? WiiLanguageFor(f) : -1;
  info->file_size = f.raw_size;
  const size_t n = std::min(sizeof(info->game_id) - 1, f.game_id.size());
  std::memcpy(info->game_id, f.game_id.data(), n);
  if (f.needs_title_key)
    return NWD_ERR_ENCRYPTED_UNSUPPORTED;
  nwd_disc_info basic{};
  const int r = nwd_probe(path, &basic, banner_rgba, banner_capacity_pixels);
  if (r == 1)
  {
    std::memcpy(info->title, basic.title, sizeof(info->title));
    std::memcpy(info->maker, basic.maker, sizeof(info->maker));
    info->banner_width = basic.banner_width;
    info->banner_height = basic.banner_height;
  }
  return r == 1 ? 1 : (r < 0 ? r : 1);
}

}

namespace
{
class NWDiscSizedBlob final : public DiscIO::BlobReader
{
public:
  NWDiscSizedBlob(std::unique_ptr<DiscIO::BlobReader> inner, u64 size)
      : m_inner(std::move(inner)), m_size(size)
  {
  }
  DiscIO::BlobType GetBlobType() const override { return m_inner->GetBlobType(); }
  std::unique_ptr<DiscIO::BlobReader> CopyReader() const override
  {
    return std::make_unique<NWDiscSizedBlob>(m_inner->CopyReader(), m_size);
  }
  u64 GetRawSize() const override { return m_inner->GetRawSize(); }
  u64 GetDataSize() const override { return m_size; }
  DiscIO::DataSizeType GetDataSizeType() const override { return DiscIO::DataSizeType::Accurate; }
  u64 GetBlockSize() const override { return m_inner->GetBlockSize(); }
  bool HasFastRandomAccessInBlock() const override { return m_inner->HasFastRandomAccessInBlock(); }
  std::string GetCompressionMethod() const override { return m_inner->GetCompressionMethod(); }
  std::optional<int> GetCompressionLevel() const override { return m_inner->GetCompressionLevel(); }
  bool Read(u64 offset, u64 size, u8* out) override
  {
    if (offset + size > m_size)
      return false;
    const u64 inner_size = m_inner->GetDataSize();
    const u64 readable = offset < inner_size ? std::min(size, inner_size - offset) : 0;
    if (readable && !m_inner->Read(offset, readable, out))
      return false;
    std::fill_n(out + readable, size - readable, u8(0));
    return true;
  }

private:
  std::unique_ptr<DiscIO::BlobReader> m_inner;
  u64 m_size;
};

std::unique_ptr<DiscIO::BlobReader> NWConvertibleBlob(const char* path)
{
  std::unique_ptr<DiscIO::BlobReader> blob = DiscIO::CreateBlobReader(path);
  if (!blob || blob->GetBlobType() == DiscIO::BlobType::RVZ)
    return nullptr;
  if (blob->GetDataSizeType() == DiscIO::DataSizeType::Accurate)
    return blob;
  std::unique_ptr<DiscIO::VolumeDisc> volume = DiscIO::CreateDisc(path);
  if (!volume || volume->GetVolumeType() != DiscIO::Platform::GameCubeDisc ||
      blob->GetDataSize() < DiscIO::MINI_DVD_SIZE / 2)
    return nullptr;
  return std::make_unique<NWDiscSizedBlob>(std::move(blob), DiscIO::MINI_DVD_SIZE);
}
}

extern "C" {

int nwd_can_convert_rvz(const char* path)
{
  if (!path)
    return 0;
  if (!NWConvertibleBlob(path))
    return 0;
  std::unique_ptr<DiscIO::VolumeDisc> volume = DiscIO::CreateDisc(path);
  if (!volume)
    return 0;
  if (volume->GetVolumeType() == DiscIO::Platform::WiiDisc)
    return 0;
  return 1;
}

int nwd_convert_rvz(const char* src, const char* dst, int level, uint32_t chunk_size,
                    nwd_progress_fn progress, void* user)
{
  if (!src || !dst || !nwd_can_convert_rvz(src))
    return NWD_CONVERT_UNSUPPORTED;
  if (level <= 0)
    level = 5;
  if (chunk_size == 0)
    chunk_size = 128 * 1024;
  if (chunk_size < 32 * 1024 || chunk_size > 2 * 1024 * 1024 || (chunk_size & (chunk_size - 1)))
    return NWD_CONVERT_UNSUPPORTED;
  std::unique_ptr<DiscIO::BlobReader> blob = NWConvertibleBlob(src);
  if (!blob)
    return NWD_CONVERT_READ_FAILED;
  bool canceled = false;
  const auto callback = [&](const std::string&, float fraction) {
    if (progress && !progress(user, fraction))
      canceled = true;
    return !canceled;
  };
  const bool ok = DiscIO::ConvertToWIAOrRVZ(blob.get(), src, dst, true,
                                            DiscIO::WIARVZCompressionType::Zstd, level,
                                            static_cast<int>(chunk_size), callback);
  if (ok)
    return NWD_CONVERT_OK;
  std::error_code ec;
  std::filesystem::remove(dst, ec);
  if (canceled)
    return NWD_CONVERT_CANCELED;
  return NWD_CONVERT_WRITE_FAILED;
}

int64_t nwd_plain_size(const char* path)
{
  if (!path)
    return 0;
  const std::unique_ptr<DiscIO::BlobReader> blob = DiscIO::CreateBlobReader(path);
  if (!blob || blob->GetBlobType() == DiscIO::BlobType::PLAIN ||
      blob->GetDataSizeType() != DiscIO::DataSizeType::Accurate)
    return 0;
  const std::unique_ptr<DiscIO::VolumeDisc> volume = DiscIO::CreateDisc(path);
  if (!volume || volume->GetVolumeType() != DiscIO::Platform::GameCubeDisc)
    return 0;
  return static_cast<int64_t>(blob->GetDataSize());
}

int nwd_convert_plain(const char* src, const char* dst, nwd_progress_fn progress, void* user)
{
  if (!dst || nwd_plain_size(src) <= 0)
    return NWD_CONVERT_UNSUPPORTED;
  const std::unique_ptr<DiscIO::BlobReader> blob = DiscIO::CreateBlobReader(src);
  if (!blob)
    return NWD_CONVERT_READ_FAILED;
  bool canceled = false;
  const auto callback = [&](const std::string&, float fraction) {
    if (progress && !progress(user, fraction))
      canceled = true;
    return !canceled;
  };
  if (DiscIO::ConvertToPlain(blob.get(), src, dst, callback))
    return NWD_CONVERT_OK;
  return canceled ? NWD_CONVERT_CANCELED : NWD_CONVERT_WRITE_FAILED;
}

int nwd_hash_disc(const char* path, uint64_t length, uint8_t sha1[20], uint64_t* hashed,
                  nwd_progress_fn progress, void* user)
{
  if (!path || !sha1)
    return NWD_CONVERT_UNSUPPORTED;
  std::unique_ptr<DiscIO::BlobReader> blob = DiscIO::CreateBlobReader(path);
  if (!blob)
    return NWD_CONVERT_UNSUPPORTED;
  if (length == 0 && blob->GetDataSizeType() != DiscIO::DataSizeType::Accurate)
    return NWD_CONVERT_UNSUPPORTED;
  const u64 size = length ? length : blob->GetDataSize();
  if (hashed)
    *hashed = size;
  auto context = Common::SHA1::CreateContext();
  std::vector<u8> buffer(2 * 1024 * 1024);
  for (u64 offset = 0; offset < size;)
  {
    const u64 n = std::min<u64>(buffer.size(), size - offset);
    if (!blob->Read(offset, n, buffer.data()))
      return NWD_CONVERT_READ_FAILED;
    context->Update(buffer.data(), static_cast<size_t>(n));
    offset += n;
    if (progress && !progress(user, static_cast<float>(offset) / static_cast<float>(size)))
      return NWD_CONVERT_CANCELED;
  }
  const auto digest = context->Finish();
  std::memcpy(sha1, digest.data(), 20);
  return NWD_CONVERT_OK;
}

void nwd_set_wiimote(int player, const nwd_wiimote_state* state)
{
  if (player < 0 || player > 3 || !s_initialized)
    return;
  if (!state || state->struct_size < sizeof(nwd_wiimote_state))
  {
    s_wiimote_connected[player] = false;
    NWWiimote::SetConnected(player, false);
    return;
  }
  if (!s_wiimote_connected[player])
  {
    s_wiimote_connected[player] = true;
    NWWiimote::SetConnected(player, true);
    NWWiimote::Wake(player, true);
  }
  NWWiimote::ApplyExtension(player, std::clamp(int(state->extension), 0, 2));
  const float axes[ciface::NW::WM_AXIS_COUNT] = {
      state->ir_x,  state->ir_y,  state->tilt_pitch, state->tilt_roll, state->shake,
      state->swing_x, state->swing_y, state->nc_x, state->nc_y, state->nc_shake,
      state->cc_lx, state->cc_ly, state->cc_rx, state->cc_ry, state->cc_l, state->cc_r};
  ciface::NW::SetWiimoteState(player, state->buttons, state->ir_offscreen != 0, state->nc_buttons,
                              state->cc_buttons, axes);
  const bool input = state->buttons || state->nc_buttons || state->cc_buttons ||
                     std::abs(state->nc_x) > 0.5f || std::abs(state->nc_y) > 0.5f ||
                     std::abs(state->cc_lx) > 0.5f || std::abs(state->cc_ly) > 0.5f ||
                     std::abs(state->cc_rx) > 0.5f || std::abs(state->cc_ry) > 0.5f ||
                     state->shake > 0.5f || state->nc_shake > 0.5f;
  if (input)
    NWWiimote::Wake(player);
}

int nwd_boot(const char* path, void* metal_layer, const char* savestate)
{
  if (!s_initialized || !path || !metal_layer)
    return 0;
  if (NWIsEncryptedWii(path, nullptr))
    return NWD_ERR_ENCRYPTED_UNSUPPORTED;
  const std::string disc(path);
  const NWDiscFacts facts = ProbeDisc(disc);
  if (facts.type == NWD_DISC_WII_WAD)
    return 0;
  std::optional<std::string> state;
  if (savestate)
    state = std::string(savestate);
  return s_host->Run([&]() -> int {
    auto& system = Core::System::GetInstance();
    if (!Core::IsUninitialized(system))
      return 0;
    Core::Shutdown(system);
#if NW_CI_IDLE_EXT
    g_nw_idle_ext_fires.store(0, std::memory_order_relaxed);
#endif
    g_nw_prepare_skip.store(false, std::memory_order_relaxed);
    g_nw_prepare_done.store(0, std::memory_order_relaxed);
    g_nw_prepare_total.store(0, std::memory_order_relaxed);
    g_nw_stall_count.store(0, std::memory_order_relaxed);
    g_nw_stall_us.store(0, std::memory_order_relaxed);
    g_nw_stall_max_us.store(0, std::memory_order_relaxed);
    ApplyFixedConfig();
    ApplyWiiConfig(facts);
    Config::SetCurrent(Config::MAIN_CPU_THREAD, s_dual_core);
    ciface::NW::ReleaseAll();
    s_layer = metal_layer;
    auto boot = BootParameters::GenerateFromFile(
        disc, BootSessionData(std::move(state), DeleteSavestateAfterBoot::No));
    if (!boot)
      return 0;
    WindowSystemInfo wsi(WindowSystemType::iOS, nullptr, metal_layer, metal_layer);
    return BootManager::BootCore(system, std::move(boot), wsi) ? 1 : 0;
  });
}

void nwd_surface_changed(void* metal_layer)
{
  if (!s_initialized)
    return;
  s_host->Run([metal_layer] {
    if (!g_presenter)
      return;
    if (metal_layer && metal_layer != s_layer)
    {
      s_layer = metal_layer;
      g_presenter->ChangeSurface(metal_layer);
    }
    else
    {
      g_presenter->ResizeSurface();
    }
  });
}

void nwd_stop(void)
{
  if (!s_initialized)
    return;
  s_host->Run([] {
    auto& system = Core::System::GetInstance();
    ciface::NW::ReleaseAll();
    if (!Core::IsUninitialized(system))
    {
      Core::Stop(system);
      while (!Core::IsUninitialized(system))
      {
        Core::HostDispatchJobs(system);
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    }
    Core::Shutdown(system);
    s_layer = nullptr;
  });
}

int nwd_is_running(void)
{
  if (!s_initialized)
    return 0;
  return Core::IsUninitialized(Core::System::GetInstance()) ? 0 : 1;
}

void nwd_pause(int paused)
{
  if (!s_initialized)
    return;
  s_host->Run([paused] {
    auto& system = Core::System::GetInstance();
    if (Core::IsRunningOrStarting(system) || Core::GetState(system) == Core::State::Paused)
      Core::SetState(system, paused ? Core::State::Paused : Core::State::Running);
  });
}

void nwd_set_pad(int port, uint32_t buttons, float main_x, float main_y, float c_x, float c_y,
                 float l, float r)
{
  const float axes[ciface::NW::AXIS_COUNT] = {main_x, main_y, c_x, c_y, l, r};
  ciface::NW::SetPadState(port, buttons, axes);
}

void nwd_release_input(void)
{
  ciface::NW::ReleaseAll();
}

int nwd_save_state(const char* path)
{
  if (!s_initialized || !path)
    return 0;
  const std::string file(path);
  const auto start = std::filesystem::file_time_type::clock::now() - std::chrono::seconds(1);
  const bool requested = s_host->Run([&file] {
    auto& system = Core::System::GetInstance();
    if (Core::IsUninitialized(system))
      return false;
    State::SaveAs(system, file);
    return true;
  });
  if (!requested)
    return 0;
  const bool ok = WaitFile(file, start, 8000);
  UICommon::FlushUnsavedData();
  return ok ? 1 : 0;
}

int nwd_load_state(const char* path)
{
  if (!s_initialized || !path)
    return 0;
  const std::string file(path);
  if (!File::Exists(file))
    return 0;
  return s_host->Run([&file] {
    auto& system = Core::System::GetInstance();
    if (Core::IsUninitialized(system))
      return 0;
    State::LoadAs(system, file);
    if (system.IsWii())
    {
      for (int p = 0; p < 4; p++)
      {
        if (s_wiimote_connected[p])
          NWWiimote::Wake(p, true);
      }
    }
    return 1;
  });
}

int nwd_screenshot(const char* png_path, int timeout_ms)
{
  if (!s_initialized || !png_path || !g_frame_dumper)
    return 0;
  const std::string file(png_path);
  std::error_code ec;
  std::filesystem::remove(file, ec);
  const auto start = std::filesystem::file_time_type::clock::now() - std::chrono::seconds(1);
  g_frame_dumper->SaveScreenshot(file);
  return WaitFile(file, start, std::max(timeout_ms, 100)) ? 1 : 0;
}

void nwd_set_option(int option, int value)
{
  switch (option)
  {
  case NWD_OPT_INTERNAL_RESOLUTION:
    Config::SetCurrent(Config::GFX_EFB_SCALE, std::clamp(value, 1, 4));
    break;
  case NWD_OPT_ASPECT:
  {
    static constexpr AspectMode modes[] = {AspectMode::Auto, AspectMode::ForceWide,
                                           AspectMode::ForceStandard, AspectMode::Stretch};
    Config::SetCurrent(Config::GFX_ASPECT_RATIO, modes[std::clamp(value, 0, 3)]);
    break;
  }
  case NWD_OPT_VOLUME:
    Config::SetCurrent(Config::MAIN_AUDIO_VOLUME, std::clamp(value, 0, 100));
    if (s_initialized)
      AudioCommon::UpdateSoundStream(Core::System::GetInstance());
    break;
  case NWD_OPT_SPEED_LIMIT:
    Config::SetCurrent(Config::MAIN_EMULATION_SPEED, std::max(value, 0) / 100.0f);
    break;
  case NWD_OPT_DUAL_CORE:
    s_dual_core = value != 0;
    break;
  case NWD_OPT_SHADER_MODE:
    s_shader_mode = std::clamp(value, 0, 3);
    Config::SetCurrent(Config::GFX_SHADER_COMPILATION_MODE,
                       static_cast<ShaderCompilationMode>(s_shader_mode));
    break;
  case NWD_OPT_WAIT_FOR_SHADERS:
    s_wait_for_shaders = value != 0;
    Config::SetCurrent(Config::GFX_WAIT_FOR_SHADERS_BEFORE_STARTING, s_wait_for_shaders);
    break;
  case NWD_OPT_PREPARE_CAP_SECONDS:
    g_nw_prepare_cap_s.store(std::max(value, 0), std::memory_order_relaxed);
    break;
  case NWD_OPT_SMOOTH_PRESENTATION:
    s_smooth_presentation = value != 0;
    Config::SetCurrent(Config::MAIN_SMOOTH_EARLY_PRESENTATION, s_smooth_presentation);
    break;
  case NWD_OPT_FRAME_INTERPOLATION:
    g_nw_frame_interpolation.store(value < 0 || value > 2 ? 0 : value, std::memory_order_relaxed);
    break;
  case NWD_OPT_WII_LANGUAGE:
    s_wii_language = (value < 0 || value > 9) ? -1 : value;
    break;
  case NWD_OPT_WII_APP_LANGUAGE:
    s_wii_app_language = std::clamp(value, 0, 9);
    break;
  case NWD_OPT_WII_WIDESCREEN:
    s_wii_widescreen = value != 0;
    break;
  case NWD_OPT_WII_SENSOR_BAR:
    s_wii_sensor_bar = value != 0;
    break;
  case NWD_OPT_WII_IR_SENSITIVITY:
    s_wii_ir_sensitivity = std::clamp(value, 1, 5);
    break;
  case NWD_OPT_WII_PAL60:
    s_wii_pal60 = value != 0;
    break;
  case NWD_OPT_WII_SCREENSAVER:
    s_wii_screensaver = value != 0;
    break;
  case NWD_OPT_WII_SPEAKER:
    s_wii_speaker = value != 0;
    Config::SetCurrent(Config::MAIN_WIIMOTE_ENABLE_SPEAKER, s_wii_speaker);
    break;
  case NWD_OPT_WII_GC_PADS:
    s_wii_gc_pads = value != 0;
    break;
  case NWD_OPT_THREAD_QOS:
    NWThreadQoS::g_enabled.store(value != 0, std::memory_order_relaxed);
    break;
  case NWD_OPT_GPU_IDLE_SPIN_US:
    Fifo::g_nw_gpu_idle_spin_us.store(
        std::clamp(value, Fifo::GPU_IDLE_SPIN_MIN_US, Fifo::GPU_IDLE_SPIN_MAX_US),
        std::memory_order_relaxed);
    break;
  case NWD_OPT_MIXER_SKIP_SILENT:
    g_nw_mixer_skip_silent.store(value != 0, std::memory_order_relaxed);
    break;
  case NWD_OPT_IDLE_SKIP_EXT:
#if NW_CI_IDLE_EXT
    g_nw_idle_ext_enabled = value != 0;
#endif
    break;
  default:
    break;
  }
}

void nwd_get_prepare_progress(nwd_prepare_progress* progress)
{
  if (!progress)
    return;
  progress->preparing = 0;
  progress->prepared = 0;
  progress->total = 0;
  if (!s_initialized)
    return;
  auto& system = Core::System::GetInstance();
  const bool booting = Core::GetState(system) == Core::State::Starting && s_wait_for_shaders;
  progress->preparing = (g_nw_prepare_active.load(std::memory_order_acquire) || booting) ? 1 : 0;
  progress->prepared = g_nw_prepare_done.load(std::memory_order_relaxed);
  progress->total = g_nw_prepare_total.load(std::memory_order_relaxed);
}

void nwd_skip_prepare(void)
{
  if (g_nw_prepare_active.load(std::memory_order_acquire))
    g_nw_prepare_skip.store(true, std::memory_order_relaxed);
}

void nwd_get_shader_stats(nwd_shader_stats* stats)
{
  if (!stats)
    return;
  stats->stalls = g_nw_stall_count.load(std::memory_order_relaxed);
  stats->stall_ms_total = g_nw_stall_us.load(std::memory_order_relaxed) / 1000.0;
  stats->stall_ms_max = g_nw_stall_max_us.load(std::memory_order_relaxed) / 1000.0;
}

void nwd_get_stats(nwd_stats* stats)
{
  if (!stats)
    return;
  std::memset(stats, 0, sizeof(*stats));
  if (!s_initialized)
    return;
  auto& system = Core::System::GetInstance();
  const auto state = Core::GetState(system);
  stats->running = state == Core::State::Running || state == Core::State::Paused;
  stats->paused = state == Core::State::Paused;
  auto& perf = system.GetPerfMetrics();
  stats->fps = perf.GetFPS();
  stats->vps = perf.GetVPS();
  stats->speed = perf.GetSpeed() * 100.0;
#if NW_CI_IDLE_EXT
  stats->idle_skips = g_nw_idle_ext_fires.load(std::memory_order_relaxed);
#endif
}

}

std::vector<std::string> Host_GetPreferredLocales()
{
  return {};
}
void Host_PPCSymbolsChanged()
{
}
void Host_PPCBreakpointsChanged()
{
}
bool Host_UIBlocksControllerState()
{
  return false;
}
void Host_Message(HostMessageID)
{
}
void Host_UpdateTitle(const std::string&)
{
}
void Host_UpdateDisasmDialog()
{
}
void Host_JitCacheInvalidation()
{
}
void Host_JitProfileDataWiped()
{
}
void Host_RequestRenderWindowSize(int, int)
{
}
bool Host_RendererHasFocus()
{
  return true;
}
bool Host_RendererHasFullFocus()
{
  return true;
}
bool Host_RendererIsFullscreen()
{
  return true;
}
bool Host_TASInputHasFocus()
{
  return false;
}
void Host_YieldToUI()
{
}
void Host_TitleChanged()
{
}
void Host_UpdateDiscordClientID(const std::string&)
{
}
bool Host_UpdateDiscordPresenceRaw(const std::string&, const std::string&, const std::string&,
                                   const std::string&, const std::string&, const std::string&,
                                   const int64_t, const int64_t, const int, const int)
{
  return false;
}
std::unique_ptr<GBAHostInterface> Host_CreateGBAHost(std::weak_ptr<HW::GBA::Core>)
{
  return nullptr;
}
