/*
 * Disc exchange for a running folder title.
 * Released under the BSD license - see LICENSE in the root for more details.
 */
#include "x360_core/disc_drive.h"

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <string>

#include "xenia/emulator.h"
#include "xenia/vfs/devices/disc_zarchive_device.h"
#include "xenia/vfs/devices/host_path_device.h"
#include "xenia/vfs/virtual_file_system.h"

namespace x360core {
namespace {
namespace fs = std::filesystem;
using Device = std::unique_ptr<xe::vfs::Device>;
constexpr char kVolume[] = "\\Device\\Package_0";
constexpr char kTray[] = "\\Device\\Cdrom0";

struct Drive {
  std::mutex lock;
  std::mutex mounting;
  xe::Emulator* emulator = nullptr;
  xe::vfs::VirtualFileSystem* vfs = nullptr;
  uint32_t title = 0;
  x360c_disc_state state{};
  std::shared_ptr<std::atomic<int>> completion;
  fs::path current;
  std::map<fs::path, Device> parked;

  void Complete(int result) {
    ++state.serial;
    state.requested = 0;
    if (completion) {
      completion->store(result);
      completion.reset();
    }
  }

  int Validate(const x360c_title& disc, uint32_t serial) const {
    if (!vfs || state.serial != serial || state.count < 2)
      return X360C_E_DISC_BUSY;
    if (disc.flags & X360C_TITLE_ENCRYPTED) return X360C_E_DISC_ENCRYPTED;
    if (!title || title != disc.title_id) return X360C_E_DISC_TITLE;
    if (disc.disc_count != state.count) return X360C_E_DISC_COUNT;
    if (!disc.disc_number || disc.disc_number > state.count ||
        (state.requested && disc.disc_number != state.requested))
      return X360C_E_DISC_NUMBER;
    return 0;
  }

  int Exchange(const fs::path& file, const x360c_title& disc, uint32_t serial) {
    bool cached;
    {
      std::lock_guard guard(lock);
      if (int error = Validate(disc, serial)) return error;
      if (state.current == disc.disc_number) return 0;
      cached = parked.contains(file);
    }
    Device candidate;
    if (!cached) {
      const auto archive = file.parent_path() / "content.zar";
      std::error_code ec;
      if (fs::is_regular_file(archive, ec)) {
        candidate = std::make_unique<xe::vfs::DiscZarchiveDevice>(kVolume, archive);
      } else {
        candidate = std::make_unique<xe::vfs::HostPathDevice>(
            kVolume, file.parent_path(), true, false, "GDFX");
      }
      candidate->drive_timing().Configure();
      if (!candidate->Initialize() ||
          !candidate->ResolvePath(file.filename().string()))
        return X360C_E_DISC_FOLDER;
    }

    auto global = xe::global_critical_region::AcquireDirect();
    std::lock_guard guard(lock);
    if (int error = Validate(disc, serial)) return error;
    if (cached) candidate = std::move(parked.at(file));
    if (!vfs->ExchangeDevice(candidate)) {
      if (cached) parked[file] = std::move(candidate);
      return X360C_E_DISC_FOLDER;
    }
    if (cached) parked.erase(file);
    parked[current] = std::move(candidate);
    current = file;
    state.current = disc.disc_number;
    if (emulator) {
      emulator->set_current_disc_number(uint8_t(state.current));
    }
    Complete(1);
    return 0;
  }
};

Drive& drive() {
  static auto* instance = new Drive;
  return *instance;
}
}

void StartDiscs(xe::Emulator* emulator, const x360c_title& title,
                const fs::path& executable) {
  auto& d = drive();
  auto* vfs = emulator->file_system();
  if (title.disc_count > 1 && !vfs->IsSymbolicLinkRegistered(kTray) &&
      !vfs->GetDevice(kTray)) {
    vfs->RegisterSymbolicLink(kTray, kVolume);
  }
  std::lock_guard guard(d.lock);
  d.emulator = emulator;
  d.vfs = vfs;
  d.title = title.title_id;
  std::error_code ec;
  const auto folder = fs::canonical(executable.parent_path(), ec);
  d.current = ec ? executable : folder / executable.filename();
  d.state = {title.disc_number, title.disc_count, 0, d.state.serial + 1};
}

void StopDiscs() {
  auto& d = drive();
  std::lock_guard guard(d.lock);
  d.vfs = nullptr;
  d.Complete(-1);
}

bool RequestDisc(uint32_t title_id, uint32_t count, uint32_t number,
                 const std::function<void()>& wait) {
  auto& d = drive();
  std::shared_ptr<std::atomic<int>> completion;
  {
    std::lock_guard guard(d.lock);
    if (!d.vfs || !number || number > count || d.title != title_id ||
        d.state.count != count) return false;
    if (d.state.current == number) return true;
    if (d.state.requested && d.state.requested != number) return false;
    if (!d.completion) {
      d.state.requested = number;
      ++d.state.serial;
      d.completion = std::make_shared<std::atomic<int>>(0);
    }
    completion = d.completion;
  }
  while (completion->load() == 0) wait();
  return completion->load() > 0;
}

int SwapDisc(const char* folder) {
  auto& d = drive();
  uint32_t serial;
  {
    std::lock_guard guard(d.lock);
    if (!d.vfs) return X360C_E_DISC_BUSY;
    if (!folder) {
      if (d.state.requested) d.Complete(-1);
      return 0;
    }
    serial = d.state.serial;
  }
  std::unique_lock mounting(d.mounting, std::try_to_lock);
  if (!mounting) return X360C_E_DISC_BUSY;
  std::error_code ec;
  const auto dir = fs::canonical(fs::u8path(folder), ec);
  if (ec || !fs::is_directory(dir, ec)) return X360C_E_DISC_FOLDER;
  const auto file = dir / "default.xex";
  x360c_title disc{};
  if (fs::is_symlink(file, ec) || !fs::is_regular_file(file, ec) ||
      x360c_probe(file.c_str(), &disc, nullptr, 0))
    return X360C_E_DISC_FOLDER;
  return d.Exchange(file, disc, serial);
}
}

extern "C" int x360c_get_disc_state(x360c_disc_state* out) {
  if (!out) return X360C_E_FAILED;
  auto& d = x360core::drive();
  std::lock_guard guard(d.lock);
  *out = d.vfs ? d.state : x360c_disc_state{};
  return d.vfs ? 0 : X360C_E_DISC_BUSY;
}

#if XE_TEST_DISC_EXCHANGE
#include <cstdio>
#include "xenia/base/filesystem.h"
#include <thread>

extern "C" int x360c_test_disc_exchange(const char* root) {
  using namespace x360core;
  auto& d = drive();
  xe::vfs::VirtualFileSystem vfs;
  const auto a = fs::canonical(fs::path(root) / "1");
  const auto b = fs::canonical(fs::path(root) / "2");
  auto original = std::make_unique<xe::vfs::HostPathDevice>(kVolume, a, true);
  if (!original->Initialize()) return 1;
  vfs.RegisterDevice(std::move(original));
  vfs.RegisterSymbolicLink("game:", kVolume);
  vfs.RegisterSymbolicLink("D:", kVolume);
  vfs.RegisterSymbolicLink(kTray, kVolume);
  d.vfs = &vfs;
  d.title = 1;
  d.current = a / "default.xex";
  d.state = {1, 2, 0, 1};
  auto* held = vfs.ResolvePath("game:\\part.bin");
  auto read = [](xe::vfs::Entry* entry) {
    xe::vfs::File* file = nullptr;
    if (!entry || entry->Open(xe::filesystem::FileAccess::kFileReadData, &file))
      return -1;
    uint8_t bytes[1]{};
    size_t size = 0;
    const auto status = file->ReadSync(bytes, 0, &size);
    file->Destroy();
    return !status && size == 1 ? int(bytes[0]) : -1;
  };
  int checked = 0;
  auto check = [&](bool ok, const char* message) {
    ++checked;
    if (!ok) {
      std::fprintf(stderr, "disc check %d failed: %s\n", checked, message);
      std::abort();
    }
  };
  auto state = [] {
    x360c_disc_state out{};
    x360c_get_disc_state(&out);
    return out;
  };
  x360c_title first{}, second{};
  check(!x360c_probe(a.c_str(), &first, nullptr, 0) &&
        !x360c_probe(b.c_str(), &second, nullptr, 0) &&
        first.title_id == second.title_id && first.media_id != second.media_id &&
        first.disc_number == 1 && second.disc_number == 2, "metadata");
  check(read(held) == 1 && state().current == 1, "initial volume");
  check(RequestDisc(1, 2, 1, [] { std::abort(); }), "already inserted");
  check(!RequestDisc(1, 2, 3, [] { std::abort(); }), "bad request");
  const auto before = state();
  bool accepted = false;
  std::thread guest([&] {
    accepted = RequestDisc(1, 2, 2, [] { std::this_thread::yield(); });
  });
  for (int i = 0; i < 2000 && !state().requested; ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  const auto request = state();
  check(request.requested == 2 && request.count == 2, "request");
  check(x360c_swap_disc(root) == X360C_E_DISC_FOLDER, "missing executable");
  auto file = b / "default.xex";
  auto change = [&](x360c_title metadata) {
    return d.Exchange(file, metadata, request.serial);
  };
  auto bad = second;
  bad.title_id = 2;
  check(change(bad) == X360C_E_DISC_TITLE, "different title");
  bad = second;
  bad.disc_count = 3;
  check(change(bad) == X360C_E_DISC_COUNT, "different count");
  bad = second;
  bad.disc_number = 1;
  check(change(bad) == X360C_E_DISC_NUMBER, "wrong disc");
  bad = second;
  bad.flags = X360C_TITLE_ENCRYPTED;
  check(change(bad) == X360C_E_DISC_ENCRYPTED, "encrypted");
  check(d.Exchange(file, second, before.serial) == X360C_E_DISC_BUSY, "stale");
  check(d.Exchange(b / "absent", second, request.serial) == X360C_E_DISC_FOLDER,
        "mount failure");
  check(vfs.ResolvePath("game:\\part.bin") == held && state().requested == 2,
        "previous device and request preserved");
  check(x360c_swap_disc(b.c_str()) == 0, "exchange");
  guest.join();
  check(accepted && !state().requested && state().current == 2, "completion");
  check(read(vfs.ResolvePath("game:\\part.bin")) == 2 &&
        read(vfs.ResolvePath("d:\\part.bin")) == 2 &&
        read(vfs.ResolvePath("\\Device\\Cdrom0\\part.bin")) == 2, "new data");
  check(read(held) == 1 && held->device() != vfs.GetDevice(kVolume),
        "old entry lifetime");
  check(x360c_swap_disc(a.c_str()) == 0 &&
        read(vfs.ResolvePath("game:\\part.bin")) == 1, "manual return");
  check(!RequestDisc(1, 2, 2, [] { x360c_swap_disc(nullptr); }) &&
        state().current == 1 && !state().requested, "cancel");
  check(!RequestDisc(1, 2, 2, [] { StopDiscs(); }) && !state().count, "shutdown");
  std::printf("disc exchange: %d checks PASS\n", checked);
  return 0;
}
#endif
