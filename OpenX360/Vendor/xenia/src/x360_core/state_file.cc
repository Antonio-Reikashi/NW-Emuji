// SPDX-License-Identifier: BSD-3-Clause

#include "x360_core/state_file.h"

#include <dlfcn.h>
#include <mach-o/loader.h>
#include <mach/mach.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <future>
#include <map>
#include <vector>

#include "third_party/fmt/include/fmt/format.h"
#include "xenia/apu/audio_system.h"
#include "xenia/apu/xma_decoder.h"
#include "xenia/base/clock.h"
#include "xenia/base/logging.h"
#include "xenia/base/state_stream.h"
#include "xenia/base/threading.h"
#include "xenia/cpu/ppc/ppc_context.h"
#include "xenia/emulator.h"
#include "xenia/gpu/command_processor.h"
#include "xenia/gpu/graphics_system.h"
#include "xenia/kernel/kernel_state.h"
#include "xenia/kernel/user_module.h"
#include "xenia/kernel/xiocompletion.h"
#include "xenia/kernel/xobject.h"
#include "xenia/kernel/xthread.h"
#include "xenia/memory.h"
#include "xenia/vfs/entry.h"
#include "xenia/vfs/file.h"
#include "xenia/vfs/virtual_file_system.h"
#include "xenia/kernel/xtimer.h"
#include "xxhash.h"
#include "zstd.h"

namespace x360core {

namespace {

constexpr char kMagic[8] = {'N', 'W', 'X', '3', 'S', 'T', 'A', 'T'};
constexpr size_t kBlockSize = 1 << 20;
constexpr size_t kMaxPendingBlocks = 4;
constexpr uint32_t kPage = 4096;

template <typename... T>
constexpr uint64_t LayoutOf(T... values) {
  uint64_t hash = 14695981039346656037ull;
  ((hash = (hash ^ uint64_t(values)) * 1099511628211ull), ...);
  return hash;
}

using Context = xe::cpu::ppc::PPCContext;
constexpr uint64_t kStateLayout = LayoutOf(
    offsetof(Context, r), sizeof(Context::r), offsetof(Context, ctr),
    offsetof(Context, lr), offsetof(Context, f), sizeof(Context::f),
    offsetof(Context, v), sizeof(Context::v), offsetof(Context, cr0),
    offsetof(Context, xer_ca), offsetof(Context, vscr_sat),
    offsetof(Context, vrsave), offsetof(Context, thread_id),
    sizeof(xe::kernel::XThread::CreationParams),
    sizeof(xe::kernel::TerminateNotification),
    sizeof(xe::kernel::XIOCompletion::IONotification), sizeof(xe::PageEntry),
    sizeof(xe::Clock::GuestClockState));
static_assert(kStateLayout == kStateLayout1,
              "Saved states store these structures: raise kStateFormatVersion "
              "and convert the older format when reading it.");

constexpr uint32_t Tag(const char (&s)[5]) {
  return uint32_t(uint8_t(s[0])) | uint32_t(uint8_t(s[1])) << 8 |
         uint32_t(uint8_t(s[2])) << 16 | uint32_t(uint8_t(s[3])) << 24;
}

class BlockSink {
 public:
  explicit BlockSink(FILE* file) : file_(file) {}

  void BeginSection(uint32_t tag) {
    Put32(tag);
    section_raw_ = 0;
  }
  void EndSection() {
    Flush();
    Drain(0);
    Put32(0);
    Put32(0);
    const uint64_t zero = 0;
    ok_ = ok_ && std::fwrite(&zero, 8, 1, file_) == 1;
  }
  void Write(const void* data, size_t size) {
    auto* p = static_cast<const uint8_t*>(data);
    raw_ += size;
    section_raw_ += size;
    while (size) {
      const size_t take = std::min(size, kBlockSize - block_.size());
      block_.insert(block_.end(), p, p + take);
      p += take;
      size -= take;
      if (block_.size() == kBlockSize) {
        Flush();
      }
    }
  }
  size_t Available() const { return kBlockSize - block_.size(); }
  void FlushNow() { Flush(); }
  uint8_t* Reserve(size_t size) {
    const size_t at = block_.size();
    block_.resize(at + size);
    raw_ += size;
    section_raw_ += size;
    return block_.data() + at;
  }
  void Unreserve(size_t size) {
    block_.resize(block_.size() - size);
    raw_ -= size;
    section_raw_ -= size;
  }
  bool ok() const { return ok_; }
  uint64_t raw() const { return raw_; }

 private:
  struct Packed {
    uint32_t raw_size;
    std::vector<uint8_t> data;
  };
  static Packed Pack(std::vector<uint8_t> block) {
    Packed packed;
    packed.raw_size = uint32_t(block.size());
    packed.data.resize(ZSTD_compressBound(block.size()));
    const size_t n = ZSTD_compress(packed.data.data(), packed.data.size(),
                                   block.data(), block.size(), 1);
    if (ZSTD_isError(n) || n >= block.size()) {
      packed.data = std::move(block);
    } else {
      packed.data.resize(n);
    }
    return packed;
  }
  void Flush() {
    if (block_.empty()) {
      return;
    }
    pending_.push_back(
        std::async(std::launch::async, &BlockSink::Pack, std::move(block_)));
    block_ = {};
    block_.reserve(kBlockSize);
    Drain(kMaxPendingBlocks);
  }
  void Drain(size_t keep) {
    while (pending_.size() > keep) {
      Packed packed = pending_.front().get();
      pending_.pop_front();
      Put32(packed.raw_size);
      Put32(uint32_t(packed.data.size()));
      const uint64_t hash = XXH3_64bits(packed.data.data(), packed.data.size());
      ok_ = ok_ && std::fwrite(&hash, 8, 1, file_) == 1;
      ok_ = ok_ && std::fwrite(packed.data.data(), 1, packed.data.size(),
                               file_) == packed.data.size();
    }
  }
  void Put32(uint32_t v) {
    ok_ = ok_ && std::fwrite(&v, 4, 1, file_) == 1;
  }

  FILE* file_;
  std::vector<uint8_t> block_;
  std::deque<std::future<Packed>> pending_;
  uint64_t raw_ = 0;
  uint64_t section_raw_ = 0;
  bool ok_ = true;
};

class SectionSource {
 public:
  explicit SectionSource(FILE* file) : file_(file) {}

  bool Next(uint32_t* tag) { return std::fread(tag, 4, 1, file_) == 1; }

  template <typename Fn>
  bool ForEachBlock(Fn&& fn) {
    std::vector<uint8_t> stored;
    std::vector<uint8_t> raw;
    for (;;) {
      uint32_t raw_size = 0, stored_size = 0;
      uint64_t hash = 0;
      if (std::fread(&raw_size, 4, 1, file_) != 1 ||
          std::fread(&stored_size, 4, 1, file_) != 1 ||
          std::fread(&hash, 8, 1, file_) != 1) {
        return false;
      }
      if (!raw_size) {
        return !stored_size;
      }
      if (raw_size > kBlockSize || stored_size > raw_size) {
        return false;
      }
      stored.resize(stored_size);
      if (std::fread(stored.data(), 1, stored_size, file_) != stored_size ||
          XXH3_64bits(stored.data(), stored_size) != hash) {
        return false;
      }
      raw.resize(raw_size);
      if (stored_size == raw_size) {
        std::memcpy(raw.data(), stored.data(), raw_size);
      } else if (ZSTD_decompress(raw.data(), raw_size, stored.data(),
                                 stored_size) != raw_size) {
        return false;
      }
      if (!fn(raw.data(), raw.size())) {
        return false;
      }
    }
  }

  bool Read(std::vector<uint8_t>* out, size_t limit = size_t(1) << 31) {
    out->clear();
    return ForEachBlock([&](const uint8_t* p, size_t n) {
      if (out->size() + n > limit) {
        return false;
      }
      out->insert(out->end(), p, p + n);
      return true;
    });
  }

  bool Skip() {
    for (;;) {
      uint32_t raw_size = 0, stored_size = 0;
      uint64_t hash = 0;
      if (std::fread(&raw_size, 4, 1, file_) != 1 ||
          std::fread(&stored_size, 4, 1, file_) != 1 ||
          std::fread(&hash, 8, 1, file_) != 1) {
        return false;
      }
      if (!raw_size) {
        return !stored_size;
      }
      if (raw_size > kBlockSize || stored_size > raw_size) {
        return false;
      }
      std::vector<uint8_t> stored(stored_size);
      if (std::fread(stored.data(), 1, stored_size, file_) != stored_size ||
          XXH3_64bits(stored.data(), stored_size) != hash) {
        return false;
      }
    }
  }

 private:
  FILE* file_;
};

bool PageIsZero(const uint8_t* p) {
  const uint64_t* q = reinterpret_cast<const uint64_t*>(p);
  uint64_t acc = 0;
  for (uint32_t i = 0; i < kPage / 8; i += 8) {
    acc |= q[i] | q[i + 1] | q[i + 2] | q[i + 3] | q[i + 4] | q[i + 5] |
           q[i + 6] | q[i + 7];
    if (acc) {
      return false;
    }
  }
  return true;
}

bool CopyGuest(uint8_t* dst, const uint8_t* src, size_t size) {
  vm_size_t got = 0;
  return vm_read_overwrite(mach_task_self(), vm_address_t(src), size,
                           vm_address_t(dst), &got) == KERN_SUCCESS &&
         got == size;
}

void WriteMemory(xe::Memory* memory, BlockSink& sink, SaveStats* stats) {
  struct RunHeader {
    uint32_t heap;
    uint32_t guest;
    uint32_t size;
  };
  std::vector<uint8_t> page(kPage);
  memory->ForEachSavedRange([&](uint32_t heap, uint32_t guest, uint8_t* host,
                                size_t size) {
    stats->memory_raw += size;
    size_t offset = 0;
    while (offset < size) {
      if (sink.Available() < sizeof(RunHeader) + kPage) {
        sink.FlushNow();
      }
      uint8_t* header_at = sink.Reserve(sizeof(RunHeader));
      size_t room = sink.Available() / kPage;
      RunHeader header{heap, guest + uint32_t(offset), 0};
      while (offset < size && room--) {
        uint8_t* dst = sink.Reserve(kPage);
        if (!CopyGuest(dst, host + offset, kPage)) {
          std::memset(dst, 0, kPage);
        }
        if (PageIsZero(dst)) {
          sink.Unreserve(kPage);
          stats->memory_zero += kPage;
          offset += kPage;
          break;
        }
        header.size += kPage;
        offset += kPage;
      }
      if (!header.size) {
        sink.Unreserve(sizeof(RunHeader));
        continue;
      }
      std::memcpy(header_at, &header, sizeof(header));
    }
  });
  RunHeader end{0xFFFFFFFFu, 0, 0};
  sink.Write(&end, sizeof(end));
}

bool CaptureGpu(xe::Emulator* emulator, std::vector<uint8_t>* edram,
                xe::StateWriter* gpu, std::string* failure) {
  auto* graphics = emulator->graphics_system();
  auto* cp = graphics ? graphics->command_processor() : nullptr;
  if (!cp) {
    return true;
  }
  xe::threading::Fence fence;
  bool ok = false;
  cp->CallInThread([&]() {
    ok = cp->CaptureGpuState(edram);
    if (!ok) {
      *failure = "gpu capture failed";
    } else {
      ok = cp->SaveState(*gpu, failure);
    }
    fence.Signal();
  });
  fence.Wait();
  return ok;
}

constexpr uint64_t kTitleCacheLimit = uint64_t(512) << 20;
constexpr uint32_t kTitleCacheEnd = 0xFFFFFFFFu;

struct CacheRecord {
  uint32_t path_size;
  uint32_t directory;
  uint64_t size;
};

void ListTitleCache(xe::vfs::Entry* folder, const std::string& prefix,
                    std::vector<std::pair<std::string, xe::vfs::Entry*>>* out) {
  for (const auto& child : folder->children()) {
    const std::string path = prefix + child->name();
    out->emplace_back(path, child.get());
    if (child->attributes() & xe::vfs::kFileAttributeDirectory) {
      ListTitleCache(child.get(), path + "\\", out);
    }
  }
}

bool WriteTitleCache(xe::Emulator* emulator, BlockSink& sink,
                     std::string* failure) {
  std::vector<std::pair<std::string, xe::vfs::Entry*>> entries;
  if (auto* root = emulator->file_system()->ResolvePath("\\CACHE")) {
    ListTitleCache(root, "", &entries);
  }
  uint64_t total = 0;
  for (const auto& [path, entry] : entries) {
    total += entry->size();
  }
  const uint32_t complete = total <= kTitleCacheLimit;
  sink.Write(&complete, sizeof(complete));
  std::vector<uint8_t> buffer(kBlockSize);
  for (const auto& [path, entry] : entries) {
    const bool directory =
        entry->attributes() & xe::vfs::kFileAttributeDirectory;
    if (!complete && !directory && !entry->has_open_files()) {
      continue;
    }
    const CacheRecord record = {uint32_t(path.size()), directory,
                                directory ? 0 : uint64_t(entry->size())};
    sink.Write(&record, sizeof(record));
    sink.Write(path.data(), path.size());
    if (!record.size) {
      continue;
    }
    xe::vfs::File* file = nullptr;
    if (XFAILED(entry->Open(xe::vfs::FileAccess::kFileReadData, &file)) ||
        !file) {
      *failure = "cannot read the title's cache";
      return false;
    }
    for (uint64_t at = 0; at < record.size;) {
      const size_t want =
          size_t(std::min<uint64_t>(buffer.size(), record.size - at));
      size_t got = 0;
      if (XFAILED(file->ReadSync({buffer.data(), want}, size_t(at), &got))) {
        got = 0;
      }
      std::memset(buffer.data() + got, 0, want - got);
      sink.Write(buffer.data(), want);
      at += want;
    }
    file->Destroy();
  }
  const CacheRecord end = {kTitleCacheEnd, 0, 0};
  sink.Write(&end, sizeof(end));
  return true;
}

class TitleCacheReader {
 public:
  explicit TitleCacheReader(xe::Emulator* emulator)
      : root_(emulator->file_system()->ResolvePath("\\CACHE")) {}
  ~TitleCacheReader() { Close(); }

  bool Feed(const uint8_t* data, size_t size) {
    carry_.insert(carry_.end(), data, data + size);
    size_t at = 0;
    bool ok = root_ != nullptr;
    while (ok && !ended_) {
      const uint8_t* p = carry_.data() + at;
      const size_t have = carry_.size() - at;
      if (!started_) {
        uint32_t complete;
        if (have < sizeof(complete)) break;
        std::memcpy(&complete, p, sizeof(complete));
        at += sizeof(complete);
        started_ = true;
        if (complete) Empty();
      } else if (left_) {
        const size_t take = size_t(std::min<uint64_t>(have, left_));
        if (!take) break;
        size_t written = 0;
        ok = XSUCCEEDED(file_->WriteSync({p, take}, size_t(offset_), &written)) &&
             written == take;
        at += take;
        offset_ += take;
        left_ -= take;
        if (!left_) Close();
      } else {
        CacheRecord record;
        if (have < sizeof(record)) break;
        std::memcpy(&record, p, sizeof(record));
        if (record.path_size == kTitleCacheEnd) {
          ended_ = true;
          break;
        }
        if (record.path_size > 4096) return false;
        if (have < sizeof(record) + record.path_size) break;
        const std::string path(reinterpret_cast<const char*>(p + sizeof(record)),
                               record.path_size);
        at += sizeof(record) + record.path_size;
        ok = Begin(path, record);
      }
    }
    carry_.erase(carry_.begin(), carry_.begin() + at);
    return ok;
  }
  bool ended() const { return ended_; }

 private:
  void Empty() {
    std::vector<xe::vfs::Entry*> children;
    for (const auto& child : root_->children()) {
      children.push_back(child.get());
    }
    for (auto* child : children) {
      if (!root_->Delete(child)) {
        XELOGW("State restore: cache:\\{} stays", child->name());
      }
    }
  }
  bool Begin(const std::string& path, const CacheRecord& record) {
    const size_t cut = path.rfind('\\');
    auto* parent = cut == std::string::npos
                       ? root_
                       : root_->ResolvePath(path.substr(0, cut));
    if (!parent) return false;
    const std::string name =
        cut == std::string::npos ? path : path.substr(cut + 1);
    auto* entry = parent->GetChild(name);
    if (record.directory) {
      return entry ||
             parent->CreateEntry(name, xe::vfs::kFileAttributeDirectory);
    }
    if (entry && !entry->Overwrite()) {
      if (!entry->Delete()) return false;
      entry = nullptr;
    }
    if (!entry) {
      entry = parent->CreateEntry(name, xe::vfs::kFileAttributeNormal);
    }
    if (!entry) return false;
    if (!record.size) return true;
    if (XFAILED(entry->Open(xe::vfs::FileAccess::kGenericWrite, &file_)) ||
        !file_) {
      file_ = nullptr;
      return false;
    }
    left_ = record.size;
    offset_ = 0;
    return true;
  }
  void Close() {
    if (file_) {
      file_->Destroy();
      file_ = nullptr;
    }
  }

  xe::vfs::Entry* root_;
  xe::vfs::File* file_ = nullptr;
  std::vector<uint8_t> carry_;
  uint64_t left_ = 0;
  uint64_t offset_ = 0;
  bool started_ = false;
  bool ended_ = false;
};

uint32_t ElapsedUs(std::chrono::steady_clock::time_point since) {
  return uint32_t(std::chrono::duration_cast<std::chrono::microseconds>(
                      std::chrono::steady_clock::now() - since)
                      .count());
}

}

bool EngineBuildId(uint8_t out[16]) {
  std::memset(out, 0, 16);
  Dl_info info;
  if (!dladdr(reinterpret_cast<const void*>(&EngineBuildId), &info) ||
      !info.dli_fbase) {
    return false;
  }
  auto* header = static_cast<const mach_header_64*>(info.dli_fbase);
  auto* cmd = reinterpret_cast<const load_command*>(header + 1);
  for (uint32_t i = 0; i < header->ncmds; ++i) {
    if (cmd->cmd == LC_UUID) {
      std::memcpy(out, reinterpret_cast<const uuid_command*>(cmd)->uuid, 16);
      return true;
    }
    cmd = reinterpret_cast<const load_command*>(
        reinterpret_cast<const uint8_t*>(cmd) + cmd->cmdsize);
  }
  return false;
}

bool SaveStateFile(xe::Emulator* emulator, const std::string& path,
                   SaveStats* stats, std::string* failure) {
  const auto begin = std::chrono::steady_clock::now();
  auto* kernel = emulator->kernel_state();
  xe::StateWriter kern;
  if (!kernel->SaveState(kern, failure)) {
    return false;
  }
  xe::StateWriter heaps;
  emulator->memory()->SaveHeapTables(heaps);
  xe::StateWriter gpu;
  std::vector<uint8_t> edram;
  if (!CaptureGpu(emulator, &edram, &gpu, failure)) {
    return false;
  }
  if (auto* graphics = emulator->graphics_system()) {
    graphics->SaveState(gpu);
  }
  xe::StateWriter apu;
  if (auto* audio = emulator->audio_system()) {
    audio->xma_decoder()->SaveState(apu);
    audio->SaveState(apu);
  }
  xe::StateWriter meta;
  const auto clock = xe::Clock::SaveGuestClock();
  meta.Pod(clock);
  meta.U32(emulator->title_id());
  meta.U32(emulator->current_disc_number());
  meta.U32(xe::logging::GetFrameNumber());
  meta.Str(emulator->title_name());
  stats->collect_us = ElapsedUs(begin);
  stats->edram = !edram.empty();

  const std::string temp_path = path + ".part";
  FILE* file = std::fopen(temp_path.c_str(), "wb");
  if (!file) {
    *failure = "cannot create the state file";
    return false;
  }
  StateHeader header = {};
  std::memcpy(header.magic, kMagic, sizeof(kMagic));
  header.format_version = kStateFormatVersion;
  header.header_size = sizeof(StateHeader);
  header.layout = kStateLayout;
  EngineBuildId(header.build_id);
  header.title_id = emulator->title_id();
  header.disc_number = emulator->current_disc_number();
  if (auto module = kernel->GetExecutableModule()) {
    header.module_hash = module->hash().value_or(0);
  }
  header.created_unix = uint64_t(std::time(nullptr));
  header.guest_frame = xe::logging::GetFrameNumber();
  std::fwrite(&header, sizeof(header), 1, file);

  const auto write_begin = std::chrono::steady_clock::now();
  BlockSink sink(file);
  auto section = [&](const char (&tag)[5], const std::vector<uint8_t>& data) {
    sink.BeginSection(Tag(tag));
    sink.Write(data.data(), data.size());
    sink.EndSection();
    ++header.section_count;
  };
  section("META", meta.data());
  section("KERN", kern.data());
  section("HEAP", heaps.data());
  section("GPU0", gpu.data());
  section("EDRM", edram);
  section("APU0", apu.data());
  sink.BeginSection(Tag("MEMD"));
  WriteMemory(emulator->memory(), sink, stats);
  sink.EndSection();
  ++header.section_count;
  sink.BeginSection(Tag("TCAC"));
  const bool cached = WriteTitleCache(emulator, sink, failure);
  sink.EndSection();
  ++header.section_count;
  header.raw_size = sink.raw();
  header.file_size = uint64_t(std::ftell(file));
  bool ok = cached && sink.ok();
  ok = ok && std::fseek(file, 0, SEEK_SET) == 0 &&
       std::fwrite(&header, sizeof(header), 1, file) == 1;
  ok = std::fclose(file) == 0 && ok;
  if (!ok || std::rename(temp_path.c_str(), path.c_str()) != 0) {
    std::remove(temp_path.c_str());
    if (cached) {
      *failure = "cannot write the state file";
    }
    return false;
  }
  stats->raw_size = header.raw_size;
  stats->file_size = header.file_size;
  stats->write_us = ElapsedUs(write_begin);
  return true;
}

bool ValidateStateFile(const std::string& path, uint32_t title_id,
                       StateHeader* header, std::string* failure) {
  if (!ReadStateHeader(path, header)) {
    *failure = "not a state file";
    return false;
  }
  if (!StateReadable(*header)) {
    *failure = "made by another engine build";
    return false;
  }
  if (title_id && header->title_id != title_id) {
    *failure = "made by another title";
    return false;
  }
  FILE* file = std::fopen(path.c_str(), "rb");
  if (!file) {
    *failure = "cannot open";
    return false;
  }
  std::fseek(file, 0, SEEK_END);
  const uint64_t size = uint64_t(std::ftell(file));
  std::fseek(file, sizeof(StateHeader), SEEK_SET);
  SectionSource source(file);
  uint32_t sections = 0;
  uint32_t tag = 0;
  bool ok = size == header->file_size;
  while (ok && source.Next(&tag)) {
    ok = source.Skip();
    ++sections;
  }
  std::fclose(file);
  if (!ok || sections != header->section_count) {
    *failure = "damaged or incomplete";
    return false;
  }
  return true;
}

bool LoadStateFile(xe::Emulator* emulator, const std::string& path,
                   LoadStats* stats, std::string* failure) {
  auto mark = std::chrono::steady_clock::now();
  auto lap = [&mark]() {
    const uint32_t us = ElapsedUs(mark);
    mark = std::chrono::steady_clock::now();
    return us;
  };
  FILE* file = std::fopen(path.c_str(), "rb");
  if (!file) {
    *failure = "cannot open";
    return false;
  }
  std::fseek(file, sizeof(StateHeader), SEEK_SET);
  SectionSource source(file);
  std::map<uint32_t, std::vector<uint8_t>> sections;
  uint32_t tag = 0;
  bool memory_next = false;
  while (source.Next(&tag)) {
    if (tag == Tag("MEMD")) {
      memory_next = true;
      break;
    }
    if (!source.Read(&sections[tag])) {
      std::fclose(file);
      *failure = "damaged section";
      return false;
    }
  }
  if (!memory_next || !sections.count(Tag("META")) ||
      !sections.count(Tag("KERN")) || !sections.count(Tag("HEAP"))) {
    std::fclose(file);
    *failure = "incomplete file";
    return false;
  }
  stats->validate_us = lap();
  if (auto* graphics = emulator->graphics_system()) {
    if (auto* cp = graphics->command_processor()) {
      xe::threading::Fence fence;
      bool finished = false;
      cp->CallInThread([&]() {
        finished = cp->FinishGpuWork();
        fence.Signal();
      });
      fence.Wait();
      if (!finished) {
        XELOGW("x360c: pending render target transfers not flushed before load");
      }
    }
  }
  auto* kernel = emulator->kernel_state();
  emulator->set_main_thread(nullptr);
  if (!kernel->RestoreBegin(sections[Tag("KERN")], failure)) {
    std::fclose(file);
    return false;
  }
  stats->kernel_us = lap();
  xe::StateReader heaps(sections[Tag("HEAP")]);
  auto* memory = emulator->memory();
  if (!memory->RestoreHeapTables(heaps, failure)) {
    kernel->RestoreAbort();
    std::fclose(file);
    return false;
  }
  struct RunHeader {
    uint32_t heap;
    uint32_t guest;
    uint32_t size;
  };
  std::vector<uint8_t> carry;
  bool ended = false;
  bool memory_ok = source.ForEachBlock([&](const uint8_t* p, size_t n) {
    carry.insert(carry.end(), p, p + n);
    size_t at = 0;
    while (!ended && carry.size() - at >= sizeof(RunHeader)) {
      RunHeader header;
      std::memcpy(&header, carry.data() + at, sizeof(header));
      if (header.heap == 0xFFFFFFFFu) {
        ended = true;
        at += sizeof(header);
        break;
      }
      if (carry.size() - at - sizeof(header) < header.size) {
        break;
      }
      uint8_t* target = memory->RestoreTarget(header.heap, header.guest,
                                              header.size);
      if (!target) {
        return false;
      }
      std::memcpy(target, carry.data() + at + sizeof(header), header.size);
      at += sizeof(header) + header.size;
    }
    carry.erase(carry.begin(), carry.begin() + at);
    return true;
  });
  memory->FinishRestore();
  if (!memory_ok || !ended) {
    std::fclose(file);
    kernel->RestoreAbort();
    *failure = "memory section damaged";
    return false;
  }
  if (source.Next(&tag) && tag == Tag("TCAC")) {
    TitleCacheReader cache(emulator);
    const bool cache_ok = source.ForEachBlock(
        [&](const uint8_t* p, size_t n) { return cache.Feed(p, n); });
    if (!cache_ok || !cache.ended()) {
      std::fclose(file);
      kernel->RestoreAbort();
      *failure = "cannot write the title's cache back";
      return false;
    }
  }
  std::fclose(file);
  stats->memory_us = lap();
  if (!kernel->RestoreObjects(failure)) {
    kernel->RestoreAbort();
    return false;
  }
  emulator->set_main_thread(kernel->RestoredMainThread());
  stats->objects_us = lap();
  if (auto* graphics = emulator->graphics_system()) {
    if (auto* cp = graphics->command_processor()) {
      xe::StateReader gpu(sections[Tag("GPU0")]);
      const std::vector<uint8_t>& edram = sections[Tag("EDRM")];
      xe::threading::Fence fence;
      bool ok = false;
      cp->CallInThread([&]() {
        ok = cp->RestoreState(gpu);
        if (ok) {
          cp->RestoreGpuCaches(edram);
        }
        fence.Signal();
      });
      fence.Wait();
      if (!ok || !graphics->RestoreState(gpu)) {
        kernel->RestoreAbort();
        *failure = "gpu state damaged";
        return false;
      }
    }
  }
  if (auto* audio = emulator->audio_system()) {
    xe::StateReader apu(sections[Tag("APU0")]);
    if (!audio->xma_decoder()->RestoreState(apu) ||
        !audio->RestoreState(apu)) {
      kernel->RestoreAbort();
      *failure = "audio state damaged";
      return false;
    }
  }
  xe::StateReader meta(sections[Tag("META")]);
  xe::Clock::RestoreGuestClock(meta.Pod<xe::Clock::GuestClockState>());
  stats->devices_us = lap();
  return true;
}

bool StateReadable(const StateHeader& header) {
  return header.format_version >= kOldestStateFormat &&
         header.format_version <= kStateFormatVersion &&
         (!header.layout || header.layout == kStateLayout);
}

bool ReadStateHeader(const std::string& path, StateHeader* header) {
  FILE* file = std::fopen(path.c_str(), "rb");
  if (!file) {
    return false;
  }
  const bool ok = std::fread(header, sizeof(*header), 1, file) == 1 &&
                  !std::memcmp(header->magic, kMagic, sizeof(kMagic)) &&
                  header->header_size == sizeof(StateHeader);
  std::fclose(file);
  return ok;
}


}
