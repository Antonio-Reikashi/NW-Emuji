#pragma once
#include <CoreFoundation/CFData.h>
#include <mach/mach_time.h>
#ifdef XE_LAB_PASS_LOG
#include <dlfcn.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "xenia/base/logging.h"
#include "xenia/ui/metal/metal_api.h"

namespace xe::gpu_time {

enum Kind {
  Draw,
  Expand,
  Mixed,
  Empty,
  TransferDraw,
  Clear,
  TransferClear,
  Transfer,
  Dump,
  Resolve,
  Direct,
  Depth,
  Blit,
  Texture,
  Output,
  Present,
  Backend,
  Count
};
struct Segment {
  Kind kind{};
  unsigned first{};
  bool render{};
  unsigned draws{}, expanded{}, loads{}, stores{}, clears{};
  bool transfers{};
  uint32_t width{}, height{}, reach_x{}, reach_y{};
  uint32_t load_bpp{}, store_bpp{};
  uintptr_t end0{}, end1{};
  char attachments[120]{};
};
struct Total {
  uint64_t count{}, passes{}, ticks{}, vertex{}, fragment{}, invalid{}, draws{},
      expanded{}, loads{}, stores{}, clears{};
  uint64_t load_bytes{}, store_bytes{}, reach_load_bytes{}, reach_store_bytes{};
  double seconds{};
};
struct Page {
  static constexpr unsigned capacity = 128;
  std::array<Segment, capacity / 2> entries{};
  unsigned used{}, count{};
  NS::SharedPtr<MTL::CounterSampleBuffer> buffer;
  unsigned base{};
  uint64_t serial{};
};
inline FILE* pass_log = nullptr;
inline const char* KindName(Kind k) {
  static const char* names[] = {"draw", "expand", "mixed", "empty",
                                "transfer_draw", "clear", "transfer_clear",
                                "transfer", "dump", "resolve", "direct",
                                "depth", "blit", "texture", "output",
                                "present", "backend"};
  return k < Count ? names[k] : "?";
}
inline void Calibrate(MTL::Device* device, MTL::Timestamp& host,
                      MTL::Timestamp& gpu) {
  MTL::Timestamp cpu{};
  const auto before = mach_absolute_time();
  device->sampleTimestamps(&cpu, &gpu);
  host = before + (mach_absolute_time() - before) / 2;
}

enum Category {
  Main,
  MainTransfers,
  Transfers,
  Resolves,
  Textures,
  Blits,
  Presents,
  Categories
};
inline Category CategoryOf(Kind k) {
  switch (k) {
    case TransferDraw:
      return MainTransfers;
    case TransferClear:
    case Transfer:
      return Transfers;
    case Dump:
    case Resolve:
    case Direct:
    case Depth:
      return Resolves;
    case Texture:
      return Textures;
    case Blit:
      return Blits;
    case Output:
    case Present:
    case Backend:
      return Presents;
    default:
      return Main;
  }
}

struct Session {
  std::mutex guard;
  NS::SharedPtr<MTL::Device> device;
  NS::SharedPtr<MTL::CounterSet> timestamps;
  std::unordered_map<MTL::CommandBuffer*, std::weak_ptr<Page>> active;
  std::vector<std::shared_ptr<Page>> free;
  std::array<Total, Count> totals{};
  uint64_t frames{}, drops{}, serials{};
  double span_start{}, span_end{};
  std::vector<std::pair<double, double>> intervals;
  struct Span {
    uint64_t start, end;
    Category category;
  };
  std::vector<Span> spans;
  std::vector<std::pair<double, double>> outputs;
  uint64_t window_start = mach_absolute_time();
  MTL::Timestamp cpu0{}, gpu0{};
  double ns_per_tick{};

  void Finish(MTL::CommandBuffer* cb, const std::shared_ptr<Page>& page) {
    auto* data =
        cb->status() == MTL::CommandBufferStatusCompleted
            ? page->buffer->resolveCounterRange(
                  NS::Range::Make(page->base, page->used))
            : nullptr;
    auto* stamps =
        data && data->length() >=
                    page->used * sizeof(MTL::CounterResultTimestamp)
            ? reinterpret_cast<const MTL::CounterResultTimestamp*>(
                  CFDataGetBytePtr(reinterpret_cast<CFDataRef>(data)))
            : nullptr;
    auto span = [&](unsigned i) -> uint64_t {
      if (!stamps) return 0;
      auto a = stamps[i].timestamp, b = stamps[i + 1].timestamp;
      return a && b > a && a != MTL::CounterErrorValue &&
                     b != MTL::CounterErrorValue
                 ? b - a
                 : 0;
    };
    std::lock_guard lock(guard);
    for (unsigned i = 0; i < page->count; i++) {
      const auto& s = page->entries[i];
      Kind k = s.kind;
      if (k == Draw) {
        if (s.transfers)
          k = TransferDraw;
        else if (!s.draws)
          k = Empty;
        else if (s.expanded)
          k = s.expanded == s.draws ? Expand : Mixed;
      }
      auto& total = totals[k];
      ++total.count;
      total.draws += s.draws;
      total.expanded += s.expanded;
      total.loads += s.loads;
      total.stores += s.stores;
      total.clears += s.clears;
      if (s.render) {
        const uint64_t area = uint64_t(s.width) * s.height;
        const uint64_t reach = uint64_t(std::min(s.reach_x, s.width)) *
                               std::min(s.reach_y, s.height);
        total.load_bytes += area * s.load_bpp;
        total.store_bytes += area * s.store_bpp;
        total.reach_load_bytes += reach * s.load_bpp;
        total.reach_store_bytes += reach * s.store_bpp;
      }
      const unsigned first = s.first - page->base;
      const uint64_t a = span(first), b = s.render ? span(first + 2) : 0;
      if (!a && !b) ++total.invalid;
      uint64_t overlap = 0;
      if (s.render) {
        ++total.passes;
        if (a && b) {
          const auto* t = stamps + first;
          const uint64_t start = std::max(t[0].timestamp, t[2].timestamp);
          const uint64_t end = std::min(t[1].timestamp, t[3].timestamp);
          if (end > start) overlap = end - start;
        }
        total.vertex += a;
        total.fragment += b;
      }
      total.ticks += a + b - overlap;
      uint64_t t0 = 0, t1 = 0;
      if (stamps) {
        const auto* t = stamps + first;
        for (unsigned j = 0; j < (s.render ? 4u : 2u); j += 2) {
          const uint64_t a0 = t[j].timestamp, a1 = t[j + 1].timestamp;
          if (!a0 || a1 <= a0 || a0 == MTL::CounterErrorValue ||
              a1 == MTL::CounterErrorValue)
            continue;
          if (!t0 || a0 < t0) t0 = a0;
          t1 = std::max(t1, a1);
          if (spans.size() < 65536) spans.push_back({a0, a1, CategoryOf(k)});
        }
      }
      if (pass_log) {
        const char* label =
            cb->label() ? cb->label()->utf8String() : "";
        std::fprintf(
            pass_log,
            "seg cb=%llu label=%s kind=%s render=%d draws=%u expanded=%u "
            "transfers=%d size=%ux%u reach=%ux%u load_bpp=%u store_bpp=%u "
            "loads=%u stores=%u clears=%u gpu_ticks=%llu end=%lx,%lx att=%s\n",
            (unsigned long long)page->serial, label, KindName(k), int(s.render),
            s.draws, s.expanded, int(s.transfers), s.width, s.height,
            s.reach_x, s.reach_y, s.load_bpp, s.store_bpp, s.loads, s.stores,
            s.clears, (unsigned long long)(a + b - overlap),
            (unsigned long)s.end0, (unsigned long)s.end1, s.attachments);
      }
    }
    auto it = active.find(cb);
    if (it != active.end() && it->second.lock() == page) active.erase(it);
    free.push_back(page);
  }
};

inline std::mutex session_lock;
inline std::shared_ptr<Session> current;
inline std::atomic<bool> enabled{false};
inline thread_local Segment* draw_pass = nullptr;

inline uint32_t AttachmentBytes(MTL::PixelFormat format, bool stencil) {
  switch (format) {
    case MTL::PixelFormatDepth32Float_Stencil8:
    case MTL::PixelFormatX32_Stencil8:
      return stencil ? 1 : 4;
    case MTL::PixelFormatDepth24Unorm_Stencil8:
      return stencil ? 1 : 3;
    case MTL::PixelFormatStencil8:
    case MTL::PixelFormatR8Unorm:
    case MTL::PixelFormatR8Uint:
      return 1;
    case MTL::PixelFormatDepth16Unorm:
    case MTL::PixelFormatR16Float:
    case MTL::PixelFormatR16Unorm:
    case MTL::PixelFormatR16Snorm:
    case MTL::PixelFormatR16Uint:
    case MTL::PixelFormatRG8Unorm:
    case MTL::PixelFormatB5G6R5Unorm:
      return 2;
    case MTL::PixelFormatRG32Float:
    case MTL::PixelFormatRG32Uint:
    case MTL::PixelFormatRGBA16Float:
    case MTL::PixelFormatRGBA16Unorm:
    case MTL::PixelFormatRGBA16Snorm:
    case MTL::PixelFormatRGBA16Uint:
      return 8;
    case MTL::PixelFormatRGBA32Float:
    case MTL::PixelFormatRGBA32Uint:
      return 16;
    default:
      return 4;
  }
}
inline std::shared_ptr<Session> Get() {
  if (!enabled.load(std::memory_order_relaxed)) return {};
  std::lock_guard lock(session_lock);
  return current;
}
inline void Start(MTL::Device* device, bool on) {
  auto next = on ? std::make_shared<Session>() : nullptr;
  if (next) {
    next->device = NS::RetainPtr(device);
    if (device->supportsCounterSampling(
            MTL::CounterSamplingPointAtStageBoundary)) {
      auto* sets = device->counterSets();
      for (NS::UInteger i = 0; sets && i < sets->count(); i++) {
        auto* set = sets->object<MTL::CounterSet>(i);
        if (set->name()->isEqualToString(MTL::CommonCounterSetTimestamp)) {
          next->timestamps = NS::RetainPtr(set);
          Calibrate(device, next->cpu0, next->gpu0);
          break;
        }
      }
    }
  }
#ifdef XE_LAB_PASS_LOG
  if (on && !pass_log) {
    if (const char* path = std::getenv("X360C_PASS_LOG")) {
      pass_log = std::fopen(path, "w");
      Dl_info info{};
      if (pass_log && dladdr(reinterpret_cast<void*>(&Calibrate), &info)) {
        std::fprintf(pass_log, "image %s base=%p\n", info.dli_fname, info.dli_fbase);
      }
    }
  }
#endif
  std::lock_guard lock(session_lock);
  current = std::move(next);
  enabled.store(on, std::memory_order_relaxed);
}

struct Slot {
  MTL::CounterSampleBuffer* buffer{};
  Segment* segment{};
};
inline Slot Reserve(MTL::CommandBuffer* cb, Kind kind, bool render) {
  auto session = Get();
  if (!session || !session->timestamps || !cb ||
      cb->device() != session->device.get())
    return {};
  std::lock_guard lock(session->guard);
  auto& previous = session->active[cb];
  auto page = previous.lock();
  const unsigned slots = render ? 4 : 2;
  if (!page || page->used + slots > Page::capacity) {
    if (session->free.empty()) {
      for (unsigned pages : {64u, 16u, 1u}) {
        auto desc = NS::TransferPtr(
            MTL::CounterSampleBufferDescriptor::alloc()->init());
        desc->setCounterSet(session->timestamps.get());
        desc->setStorageMode(MTL::StorageModeShared);
        desc->setSampleCount(Page::capacity * pages);
        NS::Error* error = nullptr;
        auto* buffer =
            cb->device()->newCounterSampleBuffer(desc.get(), &error);
        if (!buffer) continue;
        auto shared = NS::TransferPtr(buffer);
        for (unsigned i = 0; i < pages; i++) {
          auto split = std::make_shared<Page>();
          split->buffer = shared;
          split->base = i * Page::capacity;
          session->free.push_back(std::move(split));
        }
        break;
      }
      if (session->free.empty()) {
        ++session->drops;
        session->active.erase(cb);
        return {};
      }
    }
    page = std::move(session->free.back());
    session->free.pop_back();
    page->used = page->count = 0;
    page->serial = ++session->serials;
    previous = page;
    cb->addCompletedHandler(
        MTL::HandlerFunction{[session, page](MTL::CommandBuffer* completed) {
          auto* pool = NS::AutoreleasePool::alloc()->init();
          session->Finish(completed, page);
          pool->release();
        }});
  }
  auto* s = &page->entries[page->count++];
  *s = {kind, page->base + page->used, render};
  page->used += slots;
  return {page->buffer.get(), s};
}

inline MTL::RenderCommandEncoder* Render(MTL::CommandBuffer* cb,
                                         MTL::RenderPassDescriptor* pass,
                                         Kind kind) {
  auto slot = Reserve(cb, kind, true);
  if (kind == Draw) draw_pass = slot.segment;
  if (!slot.buffer) return cb->renderCommandEncoder(pass);
  auto copy = NS::TransferPtr(pass->copy());
  auto* a = copy->sampleBufferAttachments()->object(0);
  auto& s = *slot.segment;
  a->setSampleBuffer(slot.buffer);
  a->setStartOfVertexSampleIndex(s.first);
  a->setEndOfVertexSampleIndex(s.first + 1);
  a->setStartOfFragmentSampleIndex(s.first + 2);
  a->setEndOfFragmentSampleIndex(s.first + 3);
  s.width = s.height = UINT32_MAX;
  auto record = [&](auto* attachment, bool stencil) {
    auto* texture = attachment->texture();
    if (!texture) return;
    const auto level = std::min<NS::UInteger>(attachment->level(), 31);
    s.width = std::min(s.width, std::max(1u, uint32_t(texture->width() >> level)));
    s.height =
        std::min(s.height, std::max(1u, uint32_t(texture->height() >> level)));
    const uint32_t bytes =
        AttachmentBytes(texture->pixelFormat(), stencil) *
        uint32_t(std::max<NS::UInteger>(texture->sampleCount(), 1));
    const auto load = attachment->loadAction();
    const auto store = attachment->storeAction();
    if (pass_log) {
      const size_t used = std::strlen(s.attachments);
      std::snprintf(s.attachments + used, sizeof(s.attachments) - used,
                    "%s%u:%ux%ux%u:L%uS%u", used ? "," : "",
                    unsigned(texture->pixelFormat()), unsigned(texture->width()),
                    unsigned(texture->height()), unsigned(texture->sampleCount()),
                    unsigned(load), unsigned(store));
    }
    s.loads += load == MTL::LoadActionLoad;
    s.clears += load == MTL::LoadActionClear;
    s.stores += store != MTL::StoreActionDontCare;
    if (load == MTL::LoadActionLoad) s.load_bpp += bytes;
    if (store == MTL::StoreActionStore ||
        store == MTL::StoreActionStoreAndMultisampleResolve)
      s.store_bpp += bytes;
  };
  for (int i = 0; i < 8; i++) record(copy->colorAttachments()->object(i), false);
  record(copy->depthAttachment(), false);
  record(copy->stencilAttachment(), true);
  if (s.width == UINT32_MAX) s.width = s.height = 0;
  if (copy->renderTargetWidth()) s.width = std::min<uint32_t>(s.width, copy->renderTargetWidth());
  if (copy->renderTargetHeight()) s.height = std::min<uint32_t>(s.height, copy->renderTargetHeight());
  if (kind != Draw || s.clears) s.reach_x = s.reach_y = UINT32_MAX;
  return cb->renderCommandEncoder(copy.get());
}
inline void NoteDraw(bool expansion) {
  if (draw_pass) {
    ++draw_pass->draws;
    draw_pass->expanded += expansion;
  }
}
inline void NoteEnd(void* caller, void* outer) {
  if (draw_pass) {
    draw_pass->end0 = uintptr_t(caller);
    draw_pass->end1 = uintptr_t(outer);
  }
}
inline void NoteTransfer() {
  if (draw_pass) draw_pass->transfers = true;
}
inline void NoteReach(uint64_t x, uint64_t y) {
  if (draw_pass) {
    draw_pass->reach_x = std::max(draw_pass->reach_x, uint32_t(std::min<uint64_t>(x, UINT32_MAX)));
    draw_pass->reach_y = std::max(draw_pass->reach_y, uint32_t(std::min<uint64_t>(y, UINT32_MAX)));
  }
}

template <typename Pass>
void Attach(Pass* pass, Slot slot) {
  auto* a = pass->sampleBufferAttachments()->object(0);
  a->setSampleBuffer(slot.buffer);
  a->setStartOfEncoderSampleIndex(slot.segment->first);
  a->setEndOfEncoderSampleIndex(slot.segment->first + 1);
}
inline MTL::ComputeCommandEncoder* Compute(MTL::CommandBuffer* cb, Kind kind) {
  auto slot = Reserve(cb, kind, false);
  if (!slot.buffer) return cb->computeCommandEncoder();
  auto* pass = MTL::ComputePassDescriptor::computePassDescriptor();
  Attach(pass, slot);
  return cb->computeCommandEncoder(pass);
}
inline MTL::BlitCommandEncoder* Copy(MTL::CommandBuffer* cb, Kind kind) {
  auto slot = Reserve(cb, kind, false);
  if (!slot.buffer) return cb->blitCommandEncoder();
  auto* pass = MTL::BlitPassDescriptor::blitPassDescriptor();
  Attach(pass, slot);
  return cb->blitCommandEncoder(pass);
}

inline void OutputBuffer(MTL::CommandBuffer* cb, Kind k) {
  auto session = Get();
  if (!session || !cb || cb->device() != session->device.get()) return;
  cb->addCompletedHandler(
      MTL::HandlerFunction{[session, k](MTL::CommandBuffer* done) {
        double span = done->GPUEndTime() - done->GPUStartTime();
        std::lock_guard lock(session->guard);
        if (done->status() == MTL::CommandBufferStatusCompleted && span > 0) {
          if (!session->span_start || done->GPUStartTime() < session->span_start)
            session->span_start = done->GPUStartTime();
          session->span_end = std::max(session->span_end, done->GPUEndTime());
          if (session->intervals.size() < 65536)
            session->intervals.emplace_back(done->GPUStartTime(), done->GPUEndTime());
          if (k != Backend && session->outputs.size() < 65536)
            session->outputs.emplace_back(done->GPUStartTime(), done->GPUEndTime());
        }
        auto& t = session->totals[k];
        ++t.count;
        if (done->status() == MTL::CommandBufferStatusCompleted && span > 0)
          t.seconds += span;
        else
          ++t.invalid;
      }});
}
inline void Frame(unsigned window = 60, bool count = true) {
  auto s = Get();
  if (!s) return;
  std::array<Total, Count> totals;
  double factor{};
  uint64_t frames{}, drops{};
  double span_ms = 0, busy_ms = 0;
  std::array<double, Categories> part{};
  double other = 0, outside = 0, wall_ms = 0, window_busy = 0;
  size_t span_count = 0;
  {
    std::lock_guard lock(s->guard);
    if (count && ++s->frames % window) return;
    frames = s->frames;
    if (s->timestamps) {
      MTL::Timestamp cpu{}, gpu{};
      Calibrate(s->device.get(), cpu, gpu);
      mach_timebase_info_data_t clock{};
      mach_timebase_info(&clock);
      if (cpu > s->cpu0 && gpu > s->gpu0 && clock.denom) {
        s->ns_per_tick = double(cpu - s->cpu0) * clock.numer / clock.denom /
                         double(gpu - s->gpu0);
      }
    }
    factor = s->ns_per_tick;
    totals = s->totals;
    s->totals = {};
    drops = s->drops;
    s->drops = 0;
    if (s->span_end > s->span_start) span_ms = (s->span_end - s->span_start) * 1e3;
    s->span_start = s->span_end = 0;
    auto& iv = s->intervals;
    std::sort(iv.begin(), iv.end());
    double start = 0, end = 0, busy = 0;
    for (const auto& [a, b] : iv) {
      if (a > end) {
        busy += end - start;
        start = a;
        end = b;
      } else {
        end = std::max(end, b);
      }
    }
    busy += end - start;
    busy_ms = busy * 1e3 / window;
    window_busy = busy * 1e3;
    mach_timebase_info_data_t clock{};
    mach_timebase_info(&clock);
    const uint64_t now = mach_absolute_time();
    if (clock.denom)
      wall_ms = double(now - s->window_start) * clock.numer / clock.denom / 1e6;
    s->window_start = now;
    struct Edge {
      double t;
      int delta;
      int what;
    };
    std::vector<Edge> edges;
    edges.reserve(2 * (iv.size() + s->spans.size() + s->outputs.size()));
    for (const auto& [a, b] : iv) {
      edges.push_back({a, 1, Categories});
      edges.push_back({b, -1, Categories});
    }
    for (const auto& [a, b] : s->outputs) {
      edges.push_back({a, 1, Presents});
      edges.push_back({b, -1, Presents});
    }
    if (factor > 0 && clock.denom) {
      const double host0 = double(s->cpu0) * clock.numer / clock.denom;
      for (const auto& span : s->spans) {
        const double a = (host0 + double(int64_t(span.start - s->gpu0)) * factor) / 1e9;
        const double b = (host0 + double(int64_t(span.end - s->gpu0)) * factor) / 1e9;
        edges.push_back({a, 1, span.category});
        edges.push_back({b, -1, span.category});
      }
    }
    span_count = s->spans.size();
    s->spans.clear();
    s->outputs.clear();
    std::sort(edges.begin(), edges.end(),
              [](const Edge& x, const Edge& y) { return x.t < y.t; });
    std::array<int, Categories + 1> active{};
    for (size_t i = 0; i < edges.size(); i++) {
      if (i) {
        const double dt = (edges[i].t - edges[i - 1].t) * 1e3;
        int running = 0;
        for (int c = 0; c < Categories; c++) running += active[c];
        if (dt > 0 && active[Categories] > 0) {
          if (running)
            for (int c = 0; c < Categories; c++)
              part[c] += dt * active[c] / running;
          else
            other += dt;
        } else if (dt > 0 && running) {
          outside += dt;
        }
      }
      active[edges[i].what] += edges[i].delta;
    }
    iv.clear();
  }
  const double tick_ms = factor / (1e6 * window);
  auto ms = [&](Kind kind) {
    return totals[kind].ticks * tick_ms +
           totals[kind].seconds * (1000.0 / window);
  };
  uint64_t passes = 0, draws = 0, expanded = 0, invalid = 0;
  uint64_t loads = 0, stores = 0, clears = 0;
  uint64_t load_bytes = 0, store_bytes = 0, reach_load = 0, reach_store = 0;
  for (const auto& t : totals) {
    load_bytes += t.load_bytes;
    store_bytes += t.store_bytes;
    reach_load += t.reach_load_bytes;
    reach_store += t.reach_store_bytes;
    passes += t.passes;
    draws += t.draws;
    expanded += t.expanded;
    invalid += t.invalid;
    loads += t.loads;
    stores += t.stores;
    clears += t.clears;
  }
  const auto edram =
      ms(Dump) + ms(Resolve) + ms(Direct) + ms(Depth) + ms(Transfer);
  XELOGW(
      "Metal profile: swaps={} window={} ns/tick={:.6f} "
      "backend_ms={:.4f} edram_ms={:.4f} dump_ms={:.4f} resolve_ms={:.4f} "
      "direct_ms={:.4f} depth_ms={:.4f} transfer_ms={:.4f} "
      "draw_ms={:.4f} draw_vs_ms={:.4f} draw_fs_ms={:.4f} "
      "expand_ms={:.4f} expand_vs_ms={:.4f} mixed_ms={:.4f} empty_ms={:.4f} "
      "clear_ms={:.4f} transfer_clear_ms={:.4f} transfer_draw_ms={:.4f} "
      "blit_ms={:.4f} texture_ms={:.4f} output_ms={:.4f} present_ms={:.4f} "
      "render_passes={} command_buffers={} output_cb={} present_cb={} "
      "draws={} expanded={} load={} store={} clear={} invalid={} dropped={}",
      frames, window, factor, ms(Backend), edram, ms(Dump), ms(Resolve),
      ms(Direct), ms(Depth), ms(Transfer), ms(Draw),
      totals[Draw].vertex * tick_ms, totals[Draw].fragment * tick_ms,
      ms(Expand), totals[Expand].vertex * tick_ms, ms(Mixed), ms(Empty),
      ms(Clear), ms(TransferClear), ms(TransferDraw), ms(Blit), ms(Texture),
      ms(Output), ms(Present), passes, totals[Backend].count,
      totals[Output].count, totals[Present].count, draws, expanded, loads,
      stores, clears, invalid, drops);
  const double mb = 1e-6 / window;
  XELOGW(
      "Metal attachments: swaps={} load_MB={:.2f} store_MB={:.2f} "
      "reach_load_MB={:.2f} reach_store_MB={:.2f} gpu_span_ms={:.4f} "
      "gpu_busy_ms={:.4f}",
      frames, load_bytes * mb, store_bytes * mb, reach_load * mb,
      reach_store * mb, span_ms, busy_ms);
  XELOGW(
      "GPU window: swaps={} wall_ms={:.1f} busy_ms={:.1f} main={:.1f} "
      "main_xfer={:.1f} transfers={:.1f} resolves={:.1f} textures={:.1f} blits={:.1f} "
      "present={:.1f} gaps={:.1f} outside={:.1f} stages={} dropped={}",
      window, wall_ms, window_busy, part[Main], part[MainTransfers],
      part[Transfers],
      part[Resolves], part[Textures], part[Blits], part[Presents], other,
      outside, span_count, drops);
}
}
