
#include "interp.h"

#include <cxxabi.h>
#include <dlfcn.h>

#include <algorithm>
#include <cstdio>
#include <map>
#include <mutex>
#include <csignal>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>

#include "interp_ops.h"
#include "interp_vec.h"
#include "xenia/base/clock.h"
#include "xenia/base/cvar.h"
#include "xenia/base/logging.h"
#include "xenia/base/memory.h"
#include "xenia/cpu/backend/machine_info.h"
#include "xenia/cpu/hir/block.h"
#include "xenia/cpu/hir/hir_builder.h"
#include "xenia/cpu/hir/instr.h"
#include "xenia/cpu/hir/label.h"
#include "xenia/cpu/hir/opcodes.h"
#include "xenia/cpu/hir/value.h"
#include "xenia/cpu/ppc/ppc_context.h"
#include "xenia/cpu/mmio_handler.h"
#include "xenia/cpu/processor.h"
#include "xenia/cpu/thread_state.h"
#include "xenia/memory.h"

DEFINE_bool(interp_spin_hint_often, true,
            "Check for a db16cyc spin every 32 hints instead of every 256, so "
            "a spinning thread reaches its wait sooner.",
            "CPU");
DEFINE_bool(interp_inline_saverest, false,
            "Run the guest's register save and restore helpers in place at "
            "the call site instead of calling them.",
            "CPU");
DEFINE_bool(interp_fused_pairs_wide, false,
            "With interp_fused_pairs: also fuse the pairs common in vector "
            "and video decoding code.",
            "CPU");
DEFINE_bool(interp_fused_pairs, false,
            "Run frequent pairs of records as one handler. Same results, "
            "fewer dispatches.",
            "CPU");
DEFINE_bool(interp_call_cache, true,
            "Remember the targets of indirect guest calls on each host thread. "
            "Any code sweep or function removal forgets them all.",
            "CPU");

namespace xe {
namespace cpu {
namespace backend {
namespace interp {

using namespace xe::cpu::hir;

uint8_t* g_membase = nullptr;
bool g_remap = false;
std::atomic<uint64_t> g_executed{0};
static Processor* g_processor = nullptr;

static std::mutex stats_mutex;
static LowerStats stats;
static int NoFuse() {
  static const int v = std::getenv("INTERP_NOFUSE") ? std::atoi(std::getenv("INTERP_NOFUSE")) : 0;
  return v;
}
static std::map<std::string, uint64_t> move_sources;
void DumpMoveSources(FILE* f) {
  std::vector<std::pair<uint64_t, std::string>> rows;
  for (auto& [k, n] : move_sources) rows.emplace_back(n, k);
  std::sort(rows.rbegin(), rows.rend());
  for (size_t i = 0; i < rows.size() && i < 25; ++i)
    std::fprintf(f, "  %8llu  %s\n", (unsigned long long)rows[i].first, rows[i].second.c_str());
}
static const char* last_unsupported = "";
static std::unordered_map<std::string, uint64_t> unsupported_counts;
static std::unordered_map<std::string, uint64_t> missing_counts;

void DumpUnsupported(FILE* f) {
  std::lock_guard<std::mutex> lock(stats_mutex);
  std::vector<std::pair<uint64_t, std::string>> rows;
  for (auto& [k, v] : unsupported_counts) rows.emplace_back(v, k);
  std::sort(rows.rbegin(), rows.rend());
  for (size_t i = 0; i < rows.size() && i < 25; ++i)
    std::fprintf(f, "  %8llu functions not lowered: %s\n", (unsigned long long)rows[i].first, rows[i].second.c_str());
  rows.clear();
  for (auto& [k, v] : missing_counts) rows.emplace_back(v, k);
  std::sort(rows.rbegin(), rows.rend());
  for (size_t i = 0; i < rows.size() && i < 40; ++i)
    std::fprintf(f, "  %8llu instructions not handled: %s\n", (unsigned long long)rows[i].first, rows[i].second.c_str());
}

LowerStats GetLowerStats() {
  std::lock_guard<std::mutex> lock(stats_mutex);
  return stats;
}
const char* LastUnsupported() { return last_unsupported; }
#ifdef INTERP_COUNT
static std::mutex counts_mutex;
static std::vector<ThreadCounts*> all_counts;
ThreadCounts* RegisterThreadCounts() {
  auto* t = new ThreadCounts();
  if (std::getenv("INTERP_HIST")) t->hist = new std::unordered_map<const void*, uint64_t>();
  if (std::getenv("INTERP_HIST") && std::atoi(std::getenv("INTERP_HIST")) == 2) {
    t->pairs = new std::unordered_map<const void*, std::unordered_map<const void*, uint64_t>>();
  }
  std::lock_guard<std::mutex> lock(counts_mutex);
  all_counts.push_back(t);
  return t;
}
uint64_t ExecutedRecords() {
  std::lock_guard<std::mutex> lock(counts_mutex);
  uint64_t n = 0;
  for (auto* t : all_counts) n += t->records;
  return n;
}
uint64_t ExecutedGuestInstructions() {
  std::lock_guard<std::mutex> lock(counts_mutex);
  uint64_t n = 0;
  for (auto* t : all_counts) n += t->guest;
  return n;
}
void DumpHandlerHistogram(FILE* f, size_t top) {
  std::unordered_map<const void*, uint64_t> sum;
  uint64_t guest = 0;
  {
    std::lock_guard<std::mutex> lock(counts_mutex);
    for (auto* t : all_counts) {
      guest += t->guest;
      if (!t->hist) continue;
      for (auto& [h, n] : *t->hist) sum[h] += n;
    }
  }
  auto name_of = [](const void* h) {
    Dl_info info{};
    dladdr(h, &info);
    int status = 0;
    char* d = info.dli_sname ? abi::__cxa_demangle(info.dli_sname, nullptr, nullptr, &status) : nullptr;
    std::string n = d ? d : (info.dli_sname ? info.dli_sname : "?");
    std::free(d);
    for (const char* cut : {"xe::cpu::backend::interp::", "(xe::cpu::backend::interp::Rec const*, unsigned char*, unsigned char*)", "void "}) {
      for (size_t at; (at = n.find(cut)) != std::string::npos;) n.erase(at, std::strlen(cut));
    }
    return n;
  };
  {
    std::map<std::pair<const void*, const void*>, uint64_t> psum;
    std::lock_guard<std::mutex> lock(counts_mutex);
    for (auto* t : all_counts) {
      if (!t->pairs) continue;
      for (auto& [a, m] : *t->pairs)
        for (auto& [b, n] : m) psum[{a, b}] += n;
    }
    std::vector<std::pair<uint64_t, std::pair<const void*, const void*>>> prow;
    for (auto& [k, n] : psum) prow.emplace_back(n, k);
    std::sort(prow.rbegin(), prow.rend());
    for (size_t i = 0; i < prow.size() && i < top; ++i) {
      std::fprintf(f, "  pair %7.4f/guest  %s -> %s\n", guest ? double(prow[i].first) / double(guest) : 0.0,
                   name_of(prow[i].second.first).c_str(), name_of(prow[i].second.second).c_str());
    }
  }
  std::vector<std::pair<uint64_t, const void*>> rows;
  for (auto& [h, n] : sum) rows.emplace_back(n, h);
  std::sort(rows.rbegin(), rows.rend());
  for (size_t i = 0; i < rows.size() && i < top; ++i) {
    Dl_info info{};
    dladdr(rows[i].second, &info);
    int status = 0;
    char* name = info.dli_sname ? abi::__cxa_demangle(info.dli_sname, nullptr, nullptr, &status) : nullptr;
    std::fprintf(f, "  %7.4f/guest  %s\n", guest ? double(rows[i].first) / double(guest) : 0.0,
                 name ? name : (info.dli_sname ? info.dli_sname : "?"));
    std::free(name);
  }
}
INTERP_CC void HCountGuest(const Rec* r, uint8_t* c, uint8_t* m) {
  ThreadCounts& t = Counts();
  t.guest += r->imm;
  if (g_profile_range && Ld<int32_t>(c, kSlotProfileDepth) > 0) [[unlikely]] {
    t.range_guest += r->imm;
    if (!t.range_blocks) t.range_blocks = new std::unordered_map<uint64_t, uint64_t>();
    (*t.range_blocks)[uint64_t(uint32_t(r->d)) << 32 | uint32_t(r->e)] += r->imm;
  }
  NEXT();
}
void DumpRangeProfile(FILE* f) {
  if (!g_profile_range) return;
  uint64_t recs = 0, guest = 0;
  std::unordered_map<uint64_t, uint64_t> blocks;
  {
    std::lock_guard<std::mutex> lock(counts_mutex);
    for (auto* t : all_counts) {
      recs += t->range_records;
      guest += t->range_guest;
      if (t->range_blocks) for (auto& [k, n] : *t->range_blocks) blocks[k] += n;
    }
  }
  std::fprintf(f, "range profile: %llu guest instructions, %llu records (%.3f per guest)\n",
               (unsigned long long)guest, (unsigned long long)recs, guest ? double(recs) / guest : 0.0);
  std::vector<std::pair<uint64_t, uint64_t>> rows;
  for (auto& [k, n] : blocks) rows.emplace_back(n, k);
  std::sort(rows.rbegin(), rows.rend());
  uint64_t acc = 0;
  for (size_t i = 0; i < rows.size() && i < 40; ++i) {
    acc += rows[i].first;
    std::fprintf(f, "  block %08X in %08X  %6.2f%%  (cum %6.2f%%)\n", uint32_t(rows[i].second),
                 uint32_t(rows[i].second >> 32), 100.0 * rows[i].first / std::max<uint64_t>(guest, 1),
                 100.0 * acc / std::max<uint64_t>(guest, 1));
  }
}
#else
void DumpRangeProfile(FILE* f) {}
void DumpHandlerHistogram(FILE* f, size_t top) {}
uint64_t ExecutedRecords() { return 0; }
uint64_t ExecutedGuestInstructions() { return 0; }
#endif

template <Handler kNext>
INTERP_CC void HUnpackSingle(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureScalarFp(c);
  const uint32_t bits = Ld<uint32_t>(c, r->a);
  float f;
  std::memcpy(&f, &bits, 4);
  double d = double(f);
  if (d != d && !(bits & (1u << 22))) {
    uint64_t u;
    std::memcpy(&u, &d, 8);
    u &= ~(1ull << 51);
    std::memcpy(&d, &u, 8);
  }
  St<double>(c, r->d, d);
  NEXT();
}

template <Handler kNext>
INTERP_CC void HPackSingle(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureScalarFp(c);
  const double d = Ld<double>(c, r->a);
  const float f = float(d);
  uint32_t bits;
  std::memcpy(&bits, &f, 4);
  if (d != d) {
    uint64_t u;
    std::memcpy(&u, &d, 8);
    bits = (bits & ~(1u << 22)) | (uint32_t(u >> (51 - 22)) & (1u << 22));
  }
  St<uint32_t>(c, r->d, bits);
  NEXT();
}

INTERP_CC void HToSingle(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureScalarFp(c);
  St<double>(c, r->d, double(float(Ld<double>(c, r->a))));
  NEXT();
}

template <Handler kNext>
INTERP_CC void HToSingleKeepNan(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureScalarFp(c);
  const double d = Ld<double>(c, r->a);
  if (d != d) {
    uint64_t u;
    std::memcpy(&u, &d, 8);
    u |= 1ull << 51;
    St<uint64_t>(c, r->d, u);
  } else {
    St<double>(c, r->d, double(float(d)));
  }
  NEXT();
}

template <typename T>
INTERP_CC void HSqrt(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureScalarFp(c);
  St<T>(c, r->d, std::sqrt(Ld<T>(c, r->a)));
  NEXT();
}
template <typename T>
INTERP_CC void HAbs(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  St<T>(c, r->d, std::fabs(Ld<T>(c, r->a)));
  NEXT();
}
template <typename T, bool SUB, bool NEG, bool SR = false, Handler kNext = nullptr>
INTERP_CC void HFma(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureScalarFp(c);
  const T a = Ld<T>(c, r->a), b = Ld<T>(c, r->b), e = Ld<T>(c, r->e);
  if constexpr (SR) {
    if (SingleRangeQuirk({double(a), double(b), double(e)})) {
      St<T>(c, r->d, T(DefaultNan()));
      NEXT();
    }
  }
  T v = std::fma(a, b, SUB ? -e : e);
  if (v != v) [[unlikely]] {
    if (a != a) v = Quiet(a);
    else if (e != e) v = Quiet(e);
  } else if (NEG) {
    v = -v;
  }
  St<T>(c, r->d, v);
  NEXT();
}

template <typename I, typename F, bool RTZ>
INTERP_CC void HCvtFI(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureScalarFp(c);
  F v = Ld<F>(c, r->a);
  I out;
  if (v != v) {
    out = I(U<I>(1) << (sizeof(I) * 8 - 1));
  } else {
    if constexpr (!RTZ) v = std::nearbyint(v);
    if constexpr (sizeof(I) == 4) {
      int32_t t;
      if constexpr (sizeof(F) == 8) {
        asm("fcvtzs %w0, %d1" : "=r"(t) : "w"(v));
      } else {
        asm("fcvtzs %w0, %s1" : "=r"(t) : "w"(v));
      }
      out = I(t);
    } else {
      int64_t t;
      if constexpr (sizeof(F) == 8) {
        asm("fcvtzs %x0, %d1" : "=r"(t) : "w"(v));
      } else {
        asm("fcvtzs %x0, %s1" : "=r"(t) : "w"(v));
      }
      out = I(t);
    }
  }
  St<I>(c, r->d, out);
  NEXT();
}
template <typename F, typename I>
INTERP_CC void HCvtIF(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureScalarFp(c);
  St<F>(c, r->d, F(S<I>(Ld<I>(c, r->a))));
  NEXT();
}
template <typename To, typename From>
INTERP_CC void HCvtFF(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureScalarFp(c);
  St<To>(c, r->d, To(Ld<From>(c, r->a)));
  NEXT();
}
template <typename To, typename From, Handler kNext = nullptr>
INTERP_CC void HCast(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  From v = Ld<From>(c, r->a);
  To t;
  std::memcpy(&t, &v, sizeof(To));
  St<To>(c, r->d, t);
  NEXT();
}


INTERP_CC void HMemset(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  std::memset(Host(m, Ld<uint32_t>(c, r->a)), int(r->Immediate32()), size_t(r->imm));
  NEXT();
}
INTERP_CC void HLoadClock(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  St<uint64_t>(c, r->d, Clock::QueryGuestTickCount());
  NEXT();
}
static void Trap(uint8_t* c, uint32_t type) {
  switch (type) {
    case 20:
    case 26:
      TrapDebugPrint(c);
      break;
    case 0:
    case 22:
      XELOGE("tw/td forced trap hit");
      break;
    case 25:
      break;
    default:
      XELOGW("Unknown trap type {}", type);
      break;
  }
}
template <typename T>
INTERP_CC void HTrap(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  if (r->e == INT32_MIN || Ld<T>(c, r->e) != T(0)) Trap(c, uint32_t(r->imm));
  NEXT();
}
INTERP_CC void HLoadMmio(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  auto* range = reinterpret_cast<const MMIORange*>(r->imm);
  St<uint32_t>(c, r->d, __builtin_bswap32(range->read(c, range->callback_context, uint32_t(r->a))));
  NEXT();
}
INTERP_CC void HStoreMmio(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  auto* range = reinterpret_cast<const MMIORange*>(r->imm);
  const uint32_t v = r->e == INT32_MIN ? uint32_t(r->b) : Ld<uint32_t>(c, r->e);
  range->write(c, range->callback_context, uint32_t(r->a), __builtin_bswap32(v));
  NEXT();
}
INTERP_CC void HSetRoundingMode(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  static constexpr uint32_t kRounding[4] = {0u << 22, 3u << 22, 1u << 22, 2u << 22};
  const uint32_t rn = (r->a == INT32_MIN ? uint32_t(r->imm) : Ld<uint32_t>(c, r->a)) & 3;
  St<uint32_t>(c, kSlotFpScalarFpcr, kRounding[rn]);
  WriteFpcr(kRounding[rn]);
  c[kSlotFpMode] = kFpScalar;
  NEXT();
}
INTERP_CC void HSetNjm(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const bool on = (r->a == INT32_MIN ? uint8_t(r->imm) : Ld<uint8_t>(c, r->a)) != 0;
  St<uint32_t>(c, kSlotFpVectorFpcr, on ? 1u << 24 : 0u);
  if (c[kSlotFpMode] == kFpVector) c[kSlotFpMode] = kFpUnknown;
  NEXT();
}
INTERP_CC void HClearFpExceptions(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureScalarFp(c);
  asm volatile("msr fpsr, xzr" ::: "memory");
  NEXT();
}
INTERP_CC void HLoadFpExceptions(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureScalarFp(c);
  uint64_t fpsr;
  asm volatile("mrs %0, fpsr" : "=r"(fpsr) : : "memory");
  St<uint32_t>(c, r->d, uint32_t(fpsr) & 0x1F);
  NEXT();
}
INTERP_CC void HRsqrtF32(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureScalarFp(c);
  float v = Ld<float>(c, r->a), s, d;
  asm("fsqrt %s0, %s1" : "=w"(s) : "w"(v));
  asm("fdiv %s0, %s1, %s2" : "=w"(d) : "w"(1.0f), "w"(s));
  St<float>(c, r->d, d);
  NEXT();
}
INTERP_CC void HRecipF32(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  EnsureScalarFp(c);
  float v = Ld<float>(c, r->a), d;
  asm("fdiv %s0, %s1, %s2" : "=w"(d) : "w"(1.0f), "w"(v));
  St<float>(c, r->d, d);
  NEXT();
}
INTERP_CC void HFres(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  WriteFpcr(0);
  c[kSlotFpMode] = kFpUnknown;
  St<double>(c, r->d, ppc::EstimateReciprocalSingle(Ld<double>(c, r->a)));
  NEXT();
}

INTERP_CC void HBr(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  JUMP(r->BranchTarget());
}
template <typename T, bool WHEN, Handler kNext = nullptr>
INTERP_CC void HBrIf(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  if ((Ld<T>(c, r->a) != T(0)) == WHEN) {
    JUMP(r->BranchTarget());
  }
  NEXT();
}
INTERP_CC void HReturn(const Rec* r, uint8_t* c, uint8_t* m) { COUNT(); }
template <typename T>
INTERP_CC void HReturnIf(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  if (Ld<T>(c, r->a) != T(0)) return;
  NEXT();
}
INTERP_CC void HSetCallReturn(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  St<uint32_t>(c, kSlotCallReturn,
               r->a == INT32_MIN ? uint32_t(r->imm) : Ld<uint32_t>(c, r->a));
  NEXT();
}
INTERP_CC void HNop(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  NEXT();
}
INTERP_CC void HFence(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  __atomic_thread_fence(__ATOMIC_SEQ_CST);
  NEXT();
}
template <Handler kNext = nullptr>
INTERP_CC void HPreempt(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  auto* ctx = reinterpret_cast<ppc::PPCContext*>(c);
  if (ctx->preempt_requested) [[unlikely]] {
    ctx->preempt_requested = 0;
    ctx->last_safepoint_pc = uint32_t(r->imm);
    if (auto handler = preempt_yield_handler) {
      handler(ctx);
      c[kSlotFpMode] = kFpUnknown;
    }
  }
  NEXT();
}
static void PrintLowerStats(FILE* f) {
  LowerStats st = GetLowerStats();
  std::fprintf(f,
               "interp lowering: %llu functions (%llu with unhandled instructions), %llu not lowered; lowered ones: %llu records for "
               "%llu guest instructions (static %.3f per guest instruction)\n",
               (unsigned long long)st.functions, (unsigned long long)st.partial,
               (unsigned long long)st.failed,
               (unsigned long long)st.records, (unsigned long long)st.guest_instructions,
               st.guest_instructions ? double(st.records) / st.guest_instructions : 0.0);
  DumpUnsupported(f);
}
[[noreturn, gnu::cold]] static void Unsupported(const Rec* r) {
  PrintLowerStats(stderr);
  std::fprintf(stderr,
               "interp: function %08X uses %s which the interpreter does not "
               "handle yet\n",
               uint32_t(r->d), reinterpret_cast<const char*>(r->imm));
  std::fflush(stderr);
  std::_Exit(3);
}
INTERP_CC void HUnsupported(const Rec* r, uint8_t* c, uint8_t* m) { Unsupported(r); }

struct CallHooks {
  uint32_t trace_fn = 0;
  uint32_t trace_lr = 0;
  bool trace_calls = false;
  int depth_limit = 0;
  bool any = false;
};
static uint32_t HexEnv(const char* name) {
  const char* v = std::getenv(name);
  return v ? uint32_t(std::strtoul(v, nullptr, 16)) : 0;
}
static const CallHooks g_call_hooks = [] {
  CallHooks h;
  h.trace_fn = HexEnv("INTERP_TRACE_FN");
  h.trace_lr = HexEnv("INTERP_TRACE_LR");
  h.trace_calls = std::getenv("INTERP_TRACE_CALLS") != nullptr;
  h.depth_limit = std::getenv("INTERP_DEPTH_LIMIT") ? std::atoi(std::getenv("INTERP_DEPTH_LIMIT")) : 0;
  h.any = h.trace_fn || h.trace_calls || h.depth_limit ||
          std::getenv("INTERP_PROFILE_RANGE") != nullptr;
  return h;
}();

static int& TraceDepth(ppc::PPCContext* p) {
  static int* depths = [] {
    auto* d = new int[4096];
    for (int i = 0; i < 4096; ++i) d[i] = -1;
    return d;
  }();
  return depths[p->thread_id & 0xFFF];
}
struct TraceScope {
  bool on = false;
  uint8_t* c;
  Function* fn;
  TraceScope(Function* f, uint8_t* ctx) : c(ctx), fn(f) {
    const uint32_t target = g_call_hooks.trace_fn;
    if (!target) return;
    if (TraceDepth(reinterpret_cast<ppc::PPCContext*>(c)) < 0 && f->address() != target) return;
    on = true;
    ++TraceDepth(reinterpret_cast<ppc::PPCContext*>(c));
    auto* p = reinterpret_cast<ppc::PPCContext*>(c);
    std::fprintf(stderr, "%*s> %08X %s r3=%llX r4=%llX r5=%llX r6=%llX t%X\n", TraceDepth(reinterpret_cast<ppc::PPCContext*>(c)) * 2, "",
                 f->address(), f->name().c_str(), (unsigned long long)p->r[3],
                 (unsigned long long)p->r[4], (unsigned long long)p->r[5], (unsigned long long)p->r[6],
                 p->thread_id);
  }
  ~TraceScope() {
    if (!on) return;
    auto* p = reinterpret_cast<ppc::PPCContext*>(c);
    std::fprintf(stderr, "%*s< %08X r3=%llX t%X\n", TraceDepth(reinterpret_cast<ppc::PPCContext*>(c)) * 2, "", fn->address(),
                 (unsigned long long)p->r[3], p->thread_id);
    --TraceDepth(reinterpret_cast<ppc::PPCContext*>(c));
  }
};

static const bool nested_tail = std::getenv("INTERP_NESTED_TAIL") != nullptr;
inline Function* TakeTail(uint8_t* c) {
  auto* t = Ld<Function*>(c, kSlotTailTarget);
  if (t) St<Function*>(c, kSlotTailTarget, nullptr);
  return t;
}
inline void SetTail(uint8_t* c, Function* f) { St<Function*>(c, kSlotTailTarget, f); }

bool g_profile_range = std::getenv("INTERP_PROFILE_RANGE") != nullptr;
bool g_profile_fn = std::getenv("INTERP_PROFILE_FN") != nullptr;
const Rec* volatile g_profile_fn_lo = nullptr;
const Rec* volatile g_profile_fn_hi = nullptr;
static uint32_t profile_lo = 0, profile_hi = 0;
static void ParseProfileRange() {
  static bool done = false;
  if (done) return;
  done = true;
  if (const char* v = std::getenv("INTERP_PROFILE_RANGE")) {
    profile_lo = uint32_t(std::strtoul(v, nullptr, 16));
    if (const char* dash = std::strchr(v, '-')) profile_hi = uint32_t(std::strtoul(dash + 1, nullptr, 16));
  }
}

static void CallTarget(Function* fn, uint8_t* c, uint32_t ret);
[[gnu::noinline]] static Function* ResolveGuest(Function* fn) {
  Function* resolved = g_processor->ResolveFunction(fn->address());
  if (!resolved) [[unlikely]] {
    std::fprintf(stderr, "interp: cannot resolve %08X\n", fn->address());
    std::fflush(stderr);
    std::_Exit(4);
  }
  return resolved;
}

static inline InterpFunction* Enter(Function* fn, uint8_t* c, uint32_t ret) {
  auto* ctx = reinterpret_cast<ppc::PPCContext*>(c);
  if (fn->behavior() == Function::Behavior::kBuiltin) [[unlikely]] {
    auto* b = static_cast<BuiltinFunction*>(fn);
    b->handler()(ctx, b->arg0(), b->arg1());
    c[kSlotFpMode] = kFpUnknown;
    return nullptr;
  }
  auto* f = static_cast<InterpFunction*>(static_cast<GuestFunction*>(fn));
  if (!f->ready()) [[unlikely]] {
    Function* resolved = ResolveGuest(fn);
    if (resolved->behavior() == Function::Behavior::kBuiltin) {
      CallTarget(resolved, c, ret);
      return nullptr;
    }
    f = static_cast<InterpFunction*>(static_cast<GuestFunction*>(resolved));
  }
  if (ctx->preempt_requested) [[unlikely]] {
    ctx->preempt_requested = 0;
    ctx->last_safepoint_pc = f->address();
    if (auto handler = preempt_yield_handler) {
      handler(ctx);
      c[kSlotFpMode] = kFpUnknown;
    }
  }
  return f;
}

[[gnu::noinline]] static void TraceLr(ppc::PPCContext* ctx) {
  static std::atomic<int> lr_lines{0};
  if (lr_lines.fetch_add(1) < 2000000) {
    std::fprintf(stderr, "@ %08X lr=%08X tid=%08X r3=%llX r4=%llX r5=%llX r6=%llX\n", g_call_hooks.trace_lr,
                 uint32_t(ctx->lr), ctx->thread_id, (unsigned long long)ctx->r[3],
                 (unsigned long long)ctx->r[4], (unsigned long long)ctx->r[5],
                 (unsigned long long)ctx->r[6]);
  }
}

[[gnu::noinline]] static void CallOneLab(Function* fn, uint8_t* c, uint32_t ret);
[[gnu::always_inline]] static inline void CallOne(Function* fn, uint8_t* c, uint32_t ret) {
  if (g_call_hooks.any) [[unlikely]] {
    CallOneLab(fn, c, ret);
    return;
  }
  if (fn->address() == g_call_hooks.trace_lr) [[unlikely]] TraceLr(reinterpret_cast<ppc::PPCContext*>(c));
  if (InterpFunction* f = Enter(fn, c, ret)) f->Run(c, ret);
}

#if defined(INTERP_MUTATION_TESTS)
namespace {
int Mutation();
}
#endif

[[gnu::always_inline]] static inline void CallChain(Function* fn, uint8_t* c,
                                                   uint32_t ret) {
  for (;;) {
    CallOne(fn, c, ret);
    fn = TakeTail(c);
    if (!fn) return;
#if defined(INTERP_MUTATION_TESTS)
    if (Mutation() == 162) return;
#endif
  }
}

static void CallTarget(Function* fn, uint8_t* c, uint32_t ret) {
  CallChain(fn, c, ret);
}

static void CallOneLab(Function* fn, uint8_t* c, uint32_t ret) {
  auto* ctx = reinterpret_cast<ppc::PPCContext*>(c);
  TraceScope trace_scope(fn, c);
  if (fn->address() == g_call_hooks.trace_lr) [[unlikely]] TraceLr(ctx);
  if (g_call_hooks.trace_calls) [[unlikely]] {
    std::fprintf(stderr, "call %08X ret %08X lr %08llX r1 %08llX r3 %08llX behavior %d %s\n",
                 fn->address(), ret, (unsigned long long)ctx->lr,
                 (unsigned long long)ctx->r[1], (unsigned long long)ctx->r[3],
                 int(fn->behavior()), fn->name().c_str());
  }
  InterpFunction* f = Enter(fn, c, ret);
  if (!f) return;
  const int depth_limit = g_call_hooks.depth_limit;
  if (depth_limit) [[unlikely]] {
    static int* depths = new int[4096]();
    int& d = depths[ctx->thread_id & 0xFFF];
    if (++d > depth_limit) {
      std::fprintf(stderr, "deep %d: %08X ret %08X lr %08llX r1 %08llX tid %08X\n", d, fn->address(), ret,
                   (unsigned long long)ctx->lr, (unsigned long long)ctx->r[1], ctx->thread_id);
      if (d > depth_limit + 60) std::_Exit(5);
    }
    f->Run(c, ret);
    --d;
    return;
  }
  if (g_profile_range) [[unlikely]] {
    ParseProfileRange();
    const bool in = fn->address() >= profile_lo && fn->address() < profile_hi;
    const int32_t depth = Ld<int32_t>(c, kSlotProfileDepth);
    if (in || depth > 0) {
      St<int32_t>(c, kSlotProfileDepth, depth + 1);
      f->Run(c, ret);
      St<int32_t>(c, kSlotProfileDepth, Ld<int32_t>(c, kSlotProfileDepth) - 1);
      return;
    }
  }
  f->Run(c, ret);
}

template <auto Invoke, typename Target, typename... Args>
[[gnu::noinline]] static void WithSavedSlots(const CallSave& save, uint8_t* c,
                                           Target target, Args... args) {
  const size_t n = save.slots.size();
  uint8_t buf[n * kSlotSize];
  for (size_t k = 0; k < n; ++k) {
    std::memcpy(buf + k * kSlotSize, c + save.slots[k], kSlotSize);
  }
  Invoke(target, c, args...);
  for (size_t k = 0; k < n; ++k) {
    std::memcpy(c + save.slots[k], buf + k * kSlotSize, kSlotSize);
  }
}

template <bool MaySave = true>
static void CallSavingTo(const Rec* r, uint8_t* c, Function* fn, uint32_t ret) {
  const auto* save = MaySave ? reinterpret_cast<const CallSave*>(r->imm) : nullptr;
  const uint32_t my_ret = Ld<uint32_t>(c, kSlotReturnAddress);
  if (save) [[unlikely]] {
    WithSavedSlots<CallTarget>(*save, c, fn, ret);
  } else {
    CallTarget(fn, c, ret);
  }
  St<uint32_t>(c, kSlotReturnAddress, my_ret);
}
static void CallSaving(const Rec* r, uint8_t* c, Function* fn, bool tail) {
  CallSavingTo(r, c, fn,
               Ld<uint32_t>(c, tail ? kSlotReturnAddress : kSlotCallReturn));
}

template <bool TAIL>
INTERP_CC void HCall(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  if constexpr (TAIL) {
    if (nested_tail) { CallSaving(r, c, r->Callee(), true); return; }
    SetTail(c, r->Callee());
    return;
  }
  CallSaving(r, c, r->Callee(), false);
  NEXT();
}
template <bool MaySave>
[[gnu::always_inline]] static inline void DirectCall(const Rec* r, uint8_t* c) {
  Function* fn = r->Callee();
  const uint32_t ret = uint32_t(r->d);
  if (MaySave && r->imm) [[unlikely]] {
    CallSavingTo(r, c, fn, ret);
    return;
  }
  const uint32_t caller = Ld<uint32_t>(c, kSlotReturnAddress);
#if defined(INTERP_MUTATION_TESTS)
  auto* ctx = reinterpret_cast<ppc::PPCContext*>(c);
  if (Mutation() == 160) ctx->lr ^= uint64_t{1} << 32;
#endif
  CallChain(fn, c, ret);
  St<uint32_t>(c, kSlotReturnAddress, caller);
}

template <bool LR>
INTERP_CC void HCallRet(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  if constexpr (LR) St<uint64_t>(c, r->e, uint32_t(r->d));
  DirectCall<true>(r, c);
  NEXT();
}
template <int K1>
inline uint64_t SecondImmediate(const Rec* r) {
#if INTERP_REC32
  if constexpr (K1 == kRR) return r->imm;
  return uint32_t(r->a) | (uint64_t(uint32_t(r->e)) << 32);
#else
  return r->aux;
#endif
}
template <int K1, int K2, Handler kNext = nullptr>
INTERP_CC void HMov2(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  St<uint64_t>(c, r->d, K1 == kIR ? r->imm : Ld<uint64_t>(c, r->a));
  St<uint64_t>(c, r->b, K2 == kIR ? SecondImmediate<K1>(r) : Ld<uint64_t>(c, r->e));
  NEXT();
}
template <int K1, int K2>
INTERP_CC void HMov2Swapped(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  St<uint64_t>(c, r->b, K2 == kIR ? SecondImmediate<K1>(r) : Ld<uint64_t>(c, r->e));
  St<uint64_t>(c, r->d, K1 == kIR ? r->imm : Ld<uint64_t>(c, r->a));
  NEXT();
}
template <typename T, bool TAIL>
INTERP_CC void HCallIf(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  if (Ld<T>(c, r->e) != T(0)) {
    if constexpr (TAIL) {
      if (nested_tail) { CallSaving(r, c, r->Callee(), true); return; }
      SetTail(c, r->Callee());
      return;
    }
    CallSaving(r, c, r->Callee(), false);
  }
  NEXT();
}
static Function* ResolveSlow(uint32_t address, uint8_t* c);
struct CallCacheEntry {
  uint32_t address;
  uint64_t sweeps;
  Function* fn;
};
constexpr uint32_t kCallCacheEntries = 1024;
static Function* Resolve(uint32_t address, uint8_t* c) {
  if (!cvars::interp_call_cache) {
    return ResolveSlow(address, c);
  }
  static thread_local CallCacheEntry cache[kCallCacheEntries];
  const uint64_t sweeps = g_processor->code_sweep_count();
  CallCacheEntry& e = cache[(address >> 2) & (kCallCacheEntries - 1)];
  if (e.fn && e.address == address && e.sweeps == sweeps) {
    return e.fn;
  }
  Function* fn = ResolveSlow(address, c);
  e = {address, sweeps, fn};
  return fn;
}
static Function* ResolveSlow(uint32_t address, uint8_t* c) {
  Function* fn = g_processor->ResolveFunction(address);
  if (!fn) [[unlikely]] {
    auto* ctx = reinterpret_cast<ppc::PPCContext*>(c);
    static const bool as_fault = std::getenv("INTERP_FAULT_ON_BAD_TARGET") != nullptr;
    if (as_fault) raise(SIGSEGV);
    std::fprintf(stderr,
                 "interp: no function at %08X (return slot %08X, lr %08llX)\n",
                 address, Ld<uint32_t>(c, kSlotReturnAddress),
                 (unsigned long long)ctx->lr);
    std::fflush(stderr);
    std::_Exit(4);
  }
  return fn;
}
template <bool TAIL, bool POSSIBLE_RETURN, bool COND>
INTERP_CC void HCallIndirect(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  if (COND && Ld<uint8_t>(c, r->e) == 0) {
    NEXT();
  }
  const uint32_t target =
      r->a == INT32_MIN ? uint32_t(COND ? r->b : r->e) : Ld<uint32_t>(c, r->a);
  if (POSSIBLE_RETURN && target == Ld<uint32_t>(c, kSlotReturnAddress)) {
    return;
  }
  if constexpr (TAIL) {
    if (nested_tail) { CallSaving(r, c, Resolve(target, c), true); return; }
    SetTail(c, Resolve(target, c));
    return;
  }
  CallSaving(r, c, Resolve(target, c), false);
  NEXT();
}
INTERP_CC void HReturnReg(const Rec* r, uint8_t* c, uint8_t* m) {
  if (Ld<uint32_t>(c, r->a) != Ld<uint32_t>(c, kSlotReturnAddress)) [[unlikely]] {
#if defined(INTERP_MUTATION_TESTS)
    if (Mutation() == 161) return;
#endif
    [[clang::musttail]] return HCallIndirect<true, false, false>(r, c, m);
  }
  COUNT();
}

constexpr int32_t kCtxR1 = int32_t(offsetof(ppc::PPCContext, r[1]));
constexpr int32_t kCtxR12 = int32_t(offsetof(ppc::PPCContext, r[12]));
constexpr int32_t kCtxLr = int32_t(offsetof(ppc::PPCContext, lr));
inline int32_t CtxGpr(uint32_t n) { return int32_t(offsetof(ppc::PPCContext, r) + 8 * n); }

template <bool LR, Handler kNext = nullptr>
INTERP_CC void HSaveGprLr(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  if constexpr (LR) St<uint64_t>(c, r->e, uint32_t(r->d));
  const uint32_t first = r->Callee()->SaverestIndex();
  const uint32_t sp = Ld<uint32_t>(c, kCtxR1);
  const uint32_t base = sp - (33 - first) * 8;
  for (uint32_t n = first; n < 32; ++n) {
    const uint64_t v = ByteSwap(Ld<uint64_t>(c, CtxGpr(n)));
    std::memcpy(Host(m, base + 8 * (n - first)), &v, 8);
  }
  const uint32_t link = ByteSwap(Ld<uint32_t>(c, kCtxR12));
  std::memcpy(Host(m, sp - 8), &link, 4);
  NEXT();
}

INTERP_CC void HRestGprLr(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t first = r->Callee()->SaverestIndex();
  const uint32_t sp = Ld<uint32_t>(c, kCtxR1);
  const uint32_t base = sp - (33 - first) * 8;
  for (uint32_t n = first; n < 32; ++n) {
    uint64_t v;
    std::memcpy(&v, Host(m, base + 8 * (n - first)), 8);
    St<uint64_t>(c, CtxGpr(n), ByteSwap(v));
  }
  uint32_t link;
  std::memcpy(&link, Host(m, sp - 8), 4);
  link = ByteSwap(link);
  St<uint64_t>(c, kCtxR12, link);
  St<uint64_t>(c, kCtxLr, link);
  if (link == Ld<uint32_t>(c, kSlotReturnAddress)) return;
  if (nested_tail) {
    CallSaving(r, c, Resolve(link, c), true);
    return;
  }
  SetTail(c, Resolve(link, c));
}
template <bool POSSIBLE_RETURN, bool LR>
INTERP_CC void HCallIndirectRet(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t target =
      r->a == INT32_MIN ? uint32_t(r->e) : Ld<uint32_t>(c, r->a);
  if constexpr (LR) St<uint64_t>(c, r->b, uint32_t(r->d));
  if (POSSIBLE_RETURN && target == Ld<uint32_t>(c, kSlotReturnAddress)) {
    return;
  }
  CallSavingTo(r, c, Resolve(target, c), uint32_t(r->d));
  NEXT();
}
static const bool g_check_nv = std::getenv("INTERP_CHECK_NV") != nullptr;
static void CallExtern(const Rec* r, uint8_t* c) {
  uint8_t fixed[kSavedFixedSlots];
  std::memcpy(fixed, c - kSavedFixedSlots, kSavedFixedSlots);
  EnsureScalarFp(c);
  auto* fn = r->Callee();
  auto* ctx = reinterpret_cast<ppc::PPCContext*>(c);
  const bool check_nv = g_check_nv;
  uint64_t nv[19];
  if (check_nv) {
    for (int k = 0; k < 18; ++k) nv[k] = ctx->r[14 + k];
    nv[18] = ctx->r[1];
  }
  struct NvCheck {
    bool on; uint64_t* nv; ppc::PPCContext* ctx; Function* fn;
    ~NvCheck() {
      if (!on) return;
      for (int k = 0; k < 19; ++k) {
        const int reg = k < 18 ? 14 + k : 1;
        if (ctx->r[reg] != nv[k]) {
          std::fprintf(stderr, "nv: extern %s changed r%d %llX -> %llX tid %08X\n", fn->name().c_str(), reg,
                       (unsigned long long)nv[k], (unsigned long long)ctx->r[reg], ctx->thread_id);
        }
      }
    }
  } nv_check{check_nv, nv, ctx, fn};
  if (fn->behavior() == Function::Behavior::kBuiltin) {
    auto* b = static_cast<BuiltinFunction*>(fn);
    if (b->handler()) b->handler()(ctx, b->arg0(), b->arg1());
  } else {
    auto* g = static_cast<GuestFunction*>(fn);
    if (g->extern_handler()) {
      g->extern_handler()(ctx, ctx->kernel_state);
    } else {
      XELOGE("interp: undefined extern call to {:08X}", fn->address());
    }
  }
  std::memcpy(c - kSavedFixedSlots, fixed, kSavedFixedSlots);
  c[kSlotFpMode] = kFpUnknown;
}
template <Handler kNext = nullptr>
INTERP_CC void HCallExtern(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const auto* save = reinterpret_cast<const CallSave*>(r->imm);
  if (save) [[unlikely]] {
    WithSavedSlots<CallExtern>(*save, c, r);
  } else {
    CallExtern(r, c);
  }
  NEXT();
}

template <typename T>
INTERP_CC void HReservedLoad(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t addr = r->a == INT32_MIN ? r->Immediate32() : Ld<uint32_t>(c, r->a);
  T v;
  __atomic_load(reinterpret_cast<T*>(Host(m, addr)), &v, __ATOMIC_SEQ_CST);
  St<uint32_t>(c, kSlotReserve, addr | 1);
  St<T>(c, kSlotReserve + 8, v);
  static const bool swap_mutation =
      std::getenv("INTERP_MUTATE") && std::atoi(std::getenv("INTERP_MUTATE")) == 17;
  St<T>(c, r->d, swap_mutation ? ByteSwap(v) : v);
  NEXT();
}
template <typename T>
INTERP_CC void HReservedStore(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t addr = r->a == INT32_MIN ? r->Immediate32() : Ld<uint32_t>(c, r->a);
  const T value = r->e == INT32_MIN ? Imm<T>(r) : Ld<T>(c, r->e);
  bool ok = false;
  if (Ld<uint32_t>(c, kSlotReserve) == (addr | 1)) {
    T expected = Ld<T>(c, kSlotReserve + 8);
    ok = __atomic_compare_exchange(reinterpret_cast<T*>(Host(m, addr)), &expected,
                                   const_cast<T*>(&value), false, __ATOMIC_SEQ_CST,
                                   __ATOMIC_SEQ_CST);
  }
  St<uint32_t>(c, kSlotReserve, 0);
  St<uint8_t>(c, r->d, ok);
  NEXT();
}

namespace {

int Mutation() {
  static const int m = std::getenv("INTERP_MUTATE") ? std::atoi(std::getenv("INTERP_MUTATE")) : 0;
  return m;
}

enum LocKind { kNoLoc, kCtx, kSlot, kImm };
struct Loc {
  LocKind k = kNoLoc;
  int32_t off = 0;
  uint64_t imm = 0;
};

bool IsFence(Opcode op) {
  switch (op) {
    case OPCODE_CALL: case OPCODE_CALL_TRUE: case OPCODE_CALL_INDIRECT:
    case OPCODE_CALL_INDIRECT_TRUE: case OPCODE_CALL_EXTERN: case OPCODE_TRAP:
    case OPCODE_TRAP_TRUE: case OPCODE_DEBUG_BREAK: case OPCODE_DEBUG_BREAK_TRUE:
    case OPCODE_CHECK_PREEMPT: case OPCODE_RETURN: case OPCODE_RETURN_TRUE:
      return true;
    default:
      return false;
  }
}
bool IsCompare(Opcode op) { return op >= OPCODE_COMPARE_EQ && op <= OPCODE_COMPARE_UGE; }
bool IsCall(Opcode op) {
  return op == OPCODE_CALL || op == OPCODE_CALL_TRUE || op == OPCODE_CALL_INDIRECT ||
         op == OPCODE_CALL_INDIRECT_TRUE || op == OPCODE_CALL_EXTERN;
}

uint64_t ConstBits(const Value* v) {
  switch (v->type) {
    case INT8_TYPE: return uint8_t(v->constant.i8);
    case INT16_TYPE: return uint16_t(v->constant.i16);
    case INT32_TYPE: return uint32_t(v->constant.i32);
    case INT64_TYPE: return uint64_t(v->constant.i64);
    case FLOAT32_TYPE: { uint32_t u; std::memcpy(&u, &v->constant.f32, 4); return u; }
    case FLOAT64_TYPE: { uint64_t u; std::memcpy(&u, &v->constant.f64, 8); return u; }
    default: return 0;
  }
}

bool SameOperand(const Value* a, const Value* b) {
  if (a == b) return true;
  return a && b && a->IsConstant() && b->IsConstant() && a->type == b->type &&
         a->type != VEC128_TYPE && ConstBits(a) == ConstBits(b);
}

struct Range {
  uint64_t begin, end;
  bool Overlaps(const Range& o) const { return begin < o.end && o.begin < end; }
};
Range CtxRange(const Instr* i) {
  const Value* v = i->opcode->num == OPCODE_LOAD_CONTEXT ? i->dest : i->src2.value;
  return {i->src1.offset, i->src1.offset + GetTypeSize(v->type)};
}

template <typename T, int OP>
Handler PickBinK(int k) {
  return k == kRR ? &HBin<T, OP, kRR> : k == kRI ? &HBin<T, OP, kRI> : &HBin<T, OP, kIR>;
}
template <int OP>
Handler PickBinInt(TypeName t, int k) {
  switch (t) {
    case INT8_TYPE: return PickBinK<uint8_t, OP>(k);
    case INT16_TYPE: return PickBinK<uint16_t, OP>(k);
    case INT32_TYPE: return PickBinK<uint32_t, OP>(k);
    case INT64_TYPE: return PickBinK<uint64_t, OP>(k);
    default: return nullptr;
  }
}
template <int OP>
Handler PickBinFloat(TypeName t, int k) {
  switch (t) {
    case FLOAT32_TYPE: return PickBinK<float, OP>(k);
    case FLOAT64_TYPE: return PickBinK<double, OP>(k);
    default: return nullptr;
  }
}
template <typename T, int OP>
Handler PickShiftK(int k) {
  return k == kRR ? &HShift<T, OP, kRR> : k == kRI ? &HShift<T, OP, kRI> : &HShift<T, OP, kIR>;
}
template <int OP>
Handler PickShift(TypeName t, int k) {
  switch (t) {
    case INT8_TYPE: return PickShiftK<uint8_t, OP>(k);
    case INT16_TYPE: return PickShiftK<uint16_t, OP>(k);
    case INT32_TYPE: return PickShiftK<uint32_t, OP>(k);
    case INT64_TYPE: return PickShiftK<uint64_t, OP>(k);
    default: return nullptr;
  }
}
template <typename T, int CMP, bool SO>
Handler PickCmpK(int k) {
  if constexpr (SO) {
    return k == kRR ? &HCmpSo<T, CMP, kRR> : k == kRI ? &HCmpSo<T, CMP, kRI> : &HCmpSo<T, CMP, kIR>;
  } else {
    return k == kRR ? &HCmp<T, CMP, kRR> : k == kRI ? &HCmp<T, CMP, kRI> : &HCmp<T, CMP, kIR>;
  }
}
template <int CMP, bool SO>
Handler PickCmpT(TypeName t, int k) {
  switch (t) {
    case INT8_TYPE: return PickCmpK<uint8_t, CMP, SO>(k);
    case INT16_TYPE: return PickCmpK<uint16_t, CMP, SO>(k);
    case INT32_TYPE: return PickCmpK<uint32_t, CMP, SO>(k);
    case INT64_TYPE: return PickCmpK<uint64_t, CMP, SO>(k);
    case FLOAT32_TYPE: return PickCmpK<float, CMP, SO>(k);
    case FLOAT64_TYPE: return PickCmpK<double, CMP, SO>(k);
    default: return nullptr;
  }
}
template <int OP, bool MASK_FIRST, bool MUT = false, Handler kNext = nullptr>
INTERP_CC void HShiftMask(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint64_t a = Ld<uint64_t>(c, r->a);
  const uint64_t sh = uint64_t(uint8_t(r->b));
  constexpr uint64_t mut = MUT;
  if constexpr (MASK_FIRST) {
    const uint64_t t = a & r->imm;
    St<uint64_t>(c, r->d, t);
    St<uint64_t>(c, r->e, Bin<uint64_t, OP>(t, sh) ^ mut);
  } else {
    const uint64_t t = Bin<uint64_t, OP>(a, sh);
    St<uint64_t>(c, r->d, t);
    St<uint64_t>(c, r->e, (t & r->imm) ^ mut);
  }
  NEXT();
}
template <bool MUT = false>
INTERP_CC void HAndAdd(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint64_t t = Ld<uint64_t>(c, r->a) & r->imm;
  St<uint64_t>(c, r->d, t);
  St<uint64_t>(c, r->e, t + Ld<uint64_t>(c, r->b) + uint64_t(MUT));
  NEXT();
}
template <bool CA, bool MUT = false>
INTERP_CC void HShaExt(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const int32_t v = Ld<int32_t>(c, r->a);
  St<uint64_t>(c, r->d, uint64_t(int64_t(v >> r->b)));
  if constexpr (CA) {
    St<uint8_t>(c, r->e, uint8_t((v < 0 || MUT) && (uint32_t(v) & uint32_t(r->imm)) != 0));
  }
  NEXT();
}
template <bool MASK_FIRST>
Handler ShiftMaskOf(Handler shift) {
  const bool mut = Mutation() == 25;
#define SM(OP) (mut ? &HShiftMask<OP, MASK_FIRST, true> : &HShiftMask<OP, MASK_FIRST, false>)
  if (shift == reinterpret_cast<Handler>(&HShift<uint64_t, kShl, kRI>)) return SM(kShl);
  if (shift == reinterpret_cast<Handler>(&HShift<uint64_t, kShr, kRI>)) return SM(kShr);
  if (shift == reinterpret_cast<Handler>(&HShift<uint64_t, kSha, kRI>)) return SM(kSha);
#undef SM
  return nullptr;
}
enum { kEaReg, kEaRegReg, kEaRegImm, kEaRegRegMut, kEaRegImmMut };
template <int A>
inline uint32_t Ea(const Rec* r, const uint8_t* c) {
  const uint32_t a = Ld<uint32_t>(c, r->a);
  if constexpr (A == kEaRegReg || A == kEaRegRegMut) {
    return a + Ld<uint32_t>(c, r->b) + (A == kEaRegRegMut ? 4 : 0);
  }
  if constexpr (A == kEaRegImm || A == kEaRegImmMut) return a + uint32_t(r->imm) + (A == kEaRegImmMut ? 16 : 0);
  return a;
}
template <typename T, bool SWAP, bool FOLD>
inline void StoreElement(const uint8_t* c, uint8_t* m, int32_t source,
                         uint32_t ea) {
  if constexpr (FOLD) ea &= ~uint32_t(sizeof(T) - 1);
  const uint32_t idx = (ea & 15) / sizeof(T);
  const uint32_t byte = ((idx * sizeof(T)) & 15) ^ (4 - sizeof(T));
  T v;
  std::memcpy(&v, c + source + byte, sizeof(T));
  if constexpr (SWAP) v = ByteSwap(v);
  std::memcpy(Host(m, ea), &v, sizeof(T));
}

template <typename T, bool SWAP, bool FOLD, int A>
INTERP_CC void HStoreElem(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  StoreElement<T, SWAP, FOLD>(c, m, r->e, Ea<A>(r, c));
  NEXT();
}
}

#include "interp_peephole.h"

namespace {

template <bool SWAP, int A, bool MUT = false, Handler kNext = nullptr>
INTERP_CC void HVLoadA(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  uint8x16_t v = vld1q_u8(Host(m, Ea<A>(r, c) & (MUT ? ~7u : ~15u)));
  if constexpr (SWAP) v = vrev32q_u8(v);
  StV(c, r->d, v);
  NEXT();
}
template <bool SWAP, int A, Handler kNext = nullptr>
INTERP_CC void HVStoreA(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  uint8x16_t v = LdV(c, r->e);
  if constexpr (SWAP) v = vrev32q_u8(v);
  vst1q_u8(Host(m, Ea<A>(r, c) & ~15u), v);
  NEXT();
}
template <int OP, int K, bool SO, Handler kNext = nullptr>
INTERP_CC void HBinCr(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint64_t v = Bin<uint64_t, OP>(SrcA<uint64_t, K>(r, c), SrcB<uint64_t, K>(r, c));
  St<uint64_t>(c, r->d, v);
  const int32_t t = int32_t(uint32_t(v));
  uint8_t f[4] = {uint8_t(t < 0), uint8_t(t > 0), uint8_t(t == 0), 0};
  if constexpr (SO) {
    f[3] = Ld<uint8_t>(c, int32_t(offsetof(ppc::PPCContext, xer_so)));
    std::memcpy(c + r->e, f, 4);
  } else {
    std::memcpy(c + r->e, f, 3);
  }
  NEXT();
}
template <int OP, int K>
Handler BinCrFor(bool so) { return so ? &HBinCr<OP, K, true> : &HBinCr<OP, K, false>; }
Handler BinCrOf(Handler h, bool so) {
#define BC(OP)                                                                       \
  if (h == reinterpret_cast<Handler>(&HBin<uint64_t, OP, kRR>)) return BinCrFor<OP, kRR>(so); \
  if (h == reinterpret_cast<Handler>(&HBin<uint64_t, OP, kRI>)) return BinCrFor<OP, kRI>(so);
  BC(kAdd) BC(kSub) BC(kAnd) BC(kOr) BC(kXor)
#undef BC
  return nullptr;
}
template <bool SUB>
INTERP_CC void HAddCa(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint64_t a = Ld<uint64_t>(c, r->a);
  St<uint64_t>(c, r->d, SUB ? a - r->imm : a + r->imm);
  St<uint8_t>(c, r->e, uint32_t(r->b) > ~uint32_t(a));
  NEXT();
}
[[gnu::noinline]] static void SpinHintSlow(uint8_t* c) {
  const uint32_t now = uint32_t(Clock::QueryHostUptimeMillis());
  const uint32_t last = Ld<uint32_t>(c, kSlotSpinMs);
  St<uint32_t>(c, kSlotSpinMs, now);
  if (now - last <= 2) {
    if (auto hook = spin_hint_handler) {
      hook(c);
      c[kSlotFpMode] = kFpUnknown;
    }
  }
}
INTERP_CC void HSpinHint(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint32_t n = Ld<uint32_t>(c, kSlotSpinHints) + 1;
  St<uint32_t>(c, kSlotSpinHints, n);
  if ((n & (cvars::interp_spin_hint_often ? 31 : 255)) == 0) [[unlikely]] SpinHintSlow(c);
  NEXT();
}
template <bool MUT = false>
INTERP_CC void HAddCaDec(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  const uint64_t a = Ld<uint64_t>(c, r->a);
  St<uint64_t>(c, r->d, a - 1);
  St<uint8_t>(c, r->e, uint8_t(uint32_t(a) != 0) ^ uint8_t(MUT));
  NEXT();
}
template <typename T, int CMP, int K, int WHICH>
INTERP_CC void HCmpNot(const Rec* r, uint8_t* c, uint8_t* m) {
  COUNT();
  T a = SrcA<T, K>(r, c), b = SrcB<T, K>(r, c);
  if constexpr (WHICH == 1) a = T(~a);
  if constexpr (WHICH == 2) b = T(~b);
  St<uint8_t>(c, r->d, Cmp<T, CMP>(a, b));
  NEXT();
}
template <typename T, int CMP>
Handler PickCmpNotK(int k, int which) {
#define CN(K) (which == 1 ? &HCmpNot<T, CMP, K, 1> : which == 2 ? &HCmpNot<T, CMP, K, 2> : &HCmpNot<T, CMP, K, 0>)
  return k == kRR ? CN(kRR) : k == kRI ? CN(kRI) : CN(kIR);
#undef CN
}
template <int CMP>
Handler PickCmpNotT(TypeName t, int k, int which) {
  switch (t) {
    case INT8_TYPE: return PickCmpNotK<uint8_t, CMP>(k, which);
    case INT16_TYPE: return PickCmpNotK<uint16_t, CMP>(k, which);
    case INT32_TYPE: return PickCmpNotK<uint32_t, CMP>(k, which);
    case INT64_TYPE: return PickCmpNotK<uint64_t, CMP>(k, which);
    default: return nullptr;
  }
}
Handler PickCmpNot(Opcode op, TypeName t, int k, int which) {
  switch (op) {
    case OPCODE_COMPARE_EQ: return PickCmpNotT<kEq>(t, k, which);
    case OPCODE_COMPARE_NE: return PickCmpNotT<kNe>(t, k, which);
    case OPCODE_COMPARE_SLT: return PickCmpNotT<kSlt>(t, k, which);
    case OPCODE_COMPARE_SLE: return PickCmpNotT<kSle>(t, k, which);
    case OPCODE_COMPARE_SGT: return PickCmpNotT<kSgt>(t, k, which);
    case OPCODE_COMPARE_SGE: return PickCmpNotT<kSge>(t, k, which);
    case OPCODE_COMPARE_ULT: return PickCmpNotT<kUlt>(t, k, which);
    case OPCODE_COMPARE_ULE: return PickCmpNotT<kUle>(t, k, which);
    case OPCODE_COMPARE_UGT: return PickCmpNotT<kUgt>(t, k, which);
    case OPCODE_COMPARE_UGE: return PickCmpNotT<kUge>(t, k, which);
    default: return nullptr;
  }
}
template <bool SO = false>
Handler PickCmp(Opcode op, TypeName t, int k) {
  switch (op) {
    case OPCODE_COMPARE_EQ: return PickCmpT<kEq, SO>(t, k);
    case OPCODE_COMPARE_NE: return PickCmpT<kNe, SO>(t, k);
    case OPCODE_COMPARE_SLT: return PickCmpT<kSlt, SO>(t, k);
    case OPCODE_COMPARE_SLE: return PickCmpT<kSle, SO>(t, k);
    case OPCODE_COMPARE_SGT: return PickCmpT<kSgt, SO>(t, k);
    case OPCODE_COMPARE_SGE: return PickCmpT<kSge, SO>(t, k);
    case OPCODE_COMPARE_ULT: return PickCmpT<kUlt, SO>(t, k);
    case OPCODE_COMPARE_ULE: return PickCmpT<kUle, SO>(t, k);
    case OPCODE_COMPARE_UGT: return PickCmpT<kUgt, SO>(t, k);
    case OPCODE_COMPARE_UGE: return PickCmpT<kUge, SO>(t, k);
    default: return nullptr;
  }
}
template <typename T, int CMP, bool WHEN>
Handler PickCmpBrK(int k) {
  return k == kRR ? &HCmpBr<T, CMP, kRR, WHEN>
         : k == kRI ? &HCmpBr<T, CMP, kRI, WHEN> : &HCmpBr<T, CMP, kIR, WHEN>;
}
template <int CMP, bool WHEN>
Handler PickCmpBrT(TypeName t, int k) {
  switch (t) {
    case INT8_TYPE: return PickCmpBrK<uint8_t, CMP, WHEN>(k);
    case INT16_TYPE: return PickCmpBrK<uint16_t, CMP, WHEN>(k);
    case INT32_TYPE: return PickCmpBrK<uint32_t, CMP, WHEN>(k);
    case INT64_TYPE: return PickCmpBrK<uint64_t, CMP, WHEN>(k);
    case FLOAT32_TYPE: return PickCmpBrK<float, CMP, WHEN>(k);
    case FLOAT64_TYPE: return PickCmpBrK<double, CMP, WHEN>(k);
    default: return nullptr;
  }
}
template <bool WHEN>
Handler PickCmpBr(Opcode op, TypeName t, int k) {
  switch (op) {
    case OPCODE_COMPARE_EQ: return PickCmpBrT<kEq, WHEN>(t, k);
    case OPCODE_COMPARE_NE: return PickCmpBrT<kNe, WHEN>(t, k);
    case OPCODE_COMPARE_SLT: return PickCmpBrT<kSlt, WHEN>(t, k);
    case OPCODE_COMPARE_SLE: return PickCmpBrT<kSle, WHEN>(t, k);
    case OPCODE_COMPARE_SGT: return PickCmpBrT<kSgt, WHEN>(t, k);
    case OPCODE_COMPARE_SGE: return PickCmpBrT<kSge, WHEN>(t, k);
    case OPCODE_COMPARE_ULT: return PickCmpBrT<kUlt, WHEN>(t, k);
    case OPCODE_COMPARE_ULE: return PickCmpBrT<kUle, WHEN>(t, k);
    case OPCODE_COMPARE_UGT: return PickCmpBrT<kUgt, WHEN>(t, k);
    case OPCODE_COMPARE_UGE: return PickCmpBrT<kUge, WHEN>(t, k);
    default: return nullptr;
  }
}
template <typename T, bool U_>
Handler PickCrK(int k) {
  return k == kRR ? &HCrField<T, kRR, U_> : k == kRI ? &HCrField<T, kRI, U_> : &HCrField<T, kIR, U_>;
}
template <bool U_>
Handler PickCr(TypeName t, int k) {
  switch (t) {
    case INT8_TYPE: return PickCrK<uint8_t, U_>(k);
    case INT16_TYPE: return PickCrK<uint16_t, U_>(k);
    case INT32_TYPE: return PickCrK<uint32_t, U_>(k);
    case INT64_TYPE: return PickCrK<uint64_t, U_>(k);
    default: return nullptr;
  }
}
#define PICK_T(TMPL, t, ...)                                         \
  [&]() -> Handler {                                                 \
    switch (t) {                                                     \
      case INT8_TYPE: return &TMPL<uint8_t __VA_OPT__(, ) __VA_ARGS__>;   \
      case INT16_TYPE: return &TMPL<uint16_t __VA_OPT__(, ) __VA_ARGS__>; \
      case INT32_TYPE: return &TMPL<uint32_t __VA_OPT__(, ) __VA_ARGS__>; \
      case INT64_TYPE: return &TMPL<uint64_t __VA_OPT__(, ) __VA_ARGS__>; \
      case FLOAT32_TYPE: return &TMPL<float __VA_OPT__(, ) __VA_ARGS__>;  \
      case FLOAT64_TYPE: return &TMPL<double __VA_OPT__(, ) __VA_ARGS__>; \
      default: return nullptr;                                       \
    }                                                                \
  }()
#define PICK_I(TMPL, t, ...)                                         \
  [&]() -> Handler {                                                 \
    switch (t) {                                                     \
      case INT8_TYPE: return &TMPL<uint8_t __VA_OPT__(, ) __VA_ARGS__>;   \
      case INT16_TYPE: return &TMPL<uint16_t __VA_OPT__(, ) __VA_ARGS__>; \
      case INT32_TYPE: return &TMPL<uint32_t __VA_OPT__(, ) __VA_ARGS__>; \
      case INT64_TYPE: return &TMPL<uint64_t __VA_OPT__(, ) __VA_ARGS__>; \
      default: return nullptr;                                       \
    }                                                                \
  }()
#define PICK_F(TMPL, t, ...)                                         \
  [&]() -> Handler {                                                 \
    switch (t) {                                                     \
      case FLOAT32_TYPE: return &TMPL<float __VA_OPT__(, ) __VA_ARGS__>;  \
      case FLOAT64_TYPE: return &TMPL<double __VA_OPT__(, ) __VA_ARGS__>; \
      default: return nullptr;                                       \
    }                                                                \
  }()

template <typename To>
Handler PickZextTo(TypeName from) {
  switch (from) {
    case INT8_TYPE: return &HZext<uint8_t, To>;
    case INT16_TYPE: return &HZext<uint16_t, To>;
    case INT32_TYPE: return &HZext<uint32_t, To>;
    case INT64_TYPE: return &HZext<uint64_t, To>;
    default: return nullptr;
  }
}
template <typename To>
Handler PickSextTo(TypeName from) {
  switch (from) {
    case INT8_TYPE: return &HSext<uint8_t, To>;
    case INT16_TYPE: return &HSext<uint16_t, To>;
    case INT32_TYPE: return &HSext<uint32_t, To>;
    case INT64_TYPE: return &HSext<uint64_t, To>;
    default: return nullptr;
  }
}
Handler PickExt(bool sign, TypeName to, TypeName from) {
  switch (to) {
    case INT16_TYPE: return sign ? PickSextTo<uint16_t>(from) : PickZextTo<uint16_t>(from);
    case INT32_TYPE: return sign ? PickSextTo<uint32_t>(from) : PickZextTo<uint32_t>(from);
    case INT64_TYPE: return sign ? PickSextTo<uint64_t>(from) : PickZextTo<uint64_t>(from);
    default: return nullptr;
  }
}

template <typename T, bool SWAP>
Handler PickLoadOff(int off) {
  return off == kNoOff ? &HLoad<T, SWAP, kNoOff> : off == kImmOff ? &HLoad<T, SWAP, kImmOff> : &HLoad<T, SWAP, kRegOff>;
}
template <typename T>
Handler PickLoadSwap(bool swap, int off) {
  return swap ? PickLoadOff<T, true>(off) : PickLoadOff<T, false>(off);
}
Handler PickLoad(TypeName t, bool swap, int off) {
  switch (t) {
    case INT8_TYPE: return PickLoadSwap<uint8_t>(swap, off);
    case INT16_TYPE: return PickLoadSwap<uint16_t>(swap, off);
    case INT32_TYPE: return PickLoadSwap<uint32_t>(swap, off);
    case INT64_TYPE: return PickLoadSwap<uint64_t>(swap, off);
    case FLOAT32_TYPE: return PickLoadSwap<float>(swap, off);
    case FLOAT64_TYPE: return PickLoadSwap<double>(swap, off);
    default: return nullptr;
  }
}
template <typename T, bool SWAP, typename To, bool SIGN>
Handler PickLoadXOff(int off) {
  return off == kNoOff ? &HLoadX<T, SWAP, kNoOff, To, SIGN>
         : off == kImmOff ? &HLoadX<T, SWAP, kImmOff, To, SIGN> : &HLoadX<T, SWAP, kRegOff, To, SIGN>;
}
template <typename T, typename To>
Handler PickLoadXTo(bool swap, int off, bool sign) {
  if (swap) return sign ? PickLoadXOff<T, true, To, true>(off) : PickLoadXOff<T, true, To, false>(off);
  return sign ? PickLoadXOff<T, false, To, true>(off) : PickLoadXOff<T, false, To, false>(off);
}
template <typename T>
Handler PickLoadXFrom(TypeName to, bool swap, int off, bool sign) {
  switch (to) {
    case INT16_TYPE: return PickLoadXTo<T, uint16_t>(swap, off, sign);
    case INT32_TYPE: return PickLoadXTo<T, uint32_t>(swap, off, sign);
    case INT64_TYPE: return PickLoadXTo<T, uint64_t>(swap, off, sign);
    default: return nullptr;
  }
}
Handler PickLoadX(TypeName t, TypeName to, bool swap, int off, bool sign) {
  switch (t) {
    case INT8_TYPE: return PickLoadXFrom<uint8_t>(to, swap, off, sign);
    case INT16_TYPE: return PickLoadXFrom<uint16_t>(to, swap, off, sign);
    case INT32_TYPE: return PickLoadXFrom<uint32_t>(to, swap, off, sign);
    default: return nullptr;
  }
}
template <typename T, bool SWAP, bool VIMM>
Handler PickStoreOff(int off) {
  return off == kNoOff ? &HStore<T, SWAP, kNoOff, VIMM>
         : off == kImmOff ? &HStore<T, SWAP, kImmOff, VIMM> : &HStore<T, SWAP, kRegOff, VIMM>;
}
template <typename T>
Handler PickStoreT(bool swap, int off, bool vimm) {
  if (swap) return vimm ? PickStoreOff<T, true, true>(off) : PickStoreOff<T, true, false>(off);
  return vimm ? PickStoreOff<T, false, true>(off) : PickStoreOff<T, false, false>(off);
}
Handler PickStore(TypeName t, bool swap, int off, bool vimm) {
  switch (t) {
    case INT8_TYPE: return PickStoreT<uint8_t>(swap, off, vimm);
    case INT16_TYPE: return PickStoreT<uint16_t>(swap, off, vimm);
    case INT32_TYPE: return PickStoreT<uint32_t>(swap, off, vimm);
    case INT64_TYPE: return PickStoreT<uint64_t>(swap, off, vimm);
    case FLOAT32_TYPE: return PickStoreT<float>(swap, off, vimm);
    case FLOAT64_TYPE: return PickStoreT<double>(swap, off, vimm);
    default: return nullptr;
  }
}

template <int W, int... OPS>
void AddVecConst(std::unordered_map<Handler, Handler>& t, std::integer_sequence<int, OPS...>) {
  ((t[reinterpret_cast<Handler>(&HVInt<W, OPS, kRR>)] = reinterpret_cast<Handler>(&HVInt<W, OPS, kRI>)), ...);
}
static Handler VecConstOperand(Handler h) {
  static const std::unordered_map<Handler, Handler> table = [] {
    std::unordered_map<Handler, Handler> t;
    using Ops = std::make_integer_sequence<int, kViRotl + 1>;
    AddVecConst<8>(t, Ops{});
    AddVecConst<16>(t, Ops{});
    AddVecConst<32>(t, Ops{});
    return t;
  }();
  auto it = table.find(h);
  return it == table.end() ? nullptr : it->second;
}

struct EaAdd {
  Value* base = nullptr;
  Value* other = nullptr;
  uint64_t imm = 0;
  bool add = false;
};

static Handler InlineSaveRestore(Handler call, const Function* callee) {
  if (!cvars::interp_inline_saverest || callee->SaverestType() != SaveRestoreType::GPR) return nullptr;
  const unsigned first = callee->SaverestIndex();
  if (first < 14 || first > 31) return nullptr;
  if (callee->IsSave()) {
    if (call == &HCallRet<true>) return &HSaveGprLr<true>;
    if (call == &HCallRet<false> || call == &HCall<false>) return &HSaveGprLr<false>;
    return nullptr;
  }
  return call == &HCall<true> ? &HRestGprLr : nullptr;
}

struct FusedPair {
  Handler first, next, fused;
};
#define FUSED(name, next, ...) \
  FusedPair { &name<__VA_ARGS__>, &next, &name<__VA_ARGS__ __VA_OPT__(,) &next> }

using FusedTable = std::unordered_map<Handler, std::vector<std::pair<Handler, Handler>>>;
static const FusedTable& FusedPairs() {
  static const FusedTable* table = [] {
    auto* t = new FusedTable();
    for (const FusedPair& p : {
        FUSED(HBin, (HCmpBr<uint32_t, 1, 1, true>), uint64_t, 1, 1),
        FUSED(HBin, (HBin<uint64_t, 1, 1>), uint64_t, 0, 1),
        FUSED(HPackSingle, (HStore<uint32_t, true, 1, false>)),
        FUSED(HBin, (HToSingleKeepNan<>), double, 17, 0),
        FUSED(HStore, (HBin<uint64_t, 0, 1>), uint64_t, true, 1, false),
        FUSED(HBin, (HStore<uint64_t, true, 1, false>), uint64_t, 0, 1),
        FUSED(HPreempt, (HLoad<uint64_t, true, 1>)),
        FUSED(HLoad, (HBin<uint64_t, 0, 1>), uint64_t, true, 1),
        FUSED(HStore, (HLoad<uint64_t, true, 1>), uint64_t, true, 1, false),
        FUSED(HLoad, (HCast<double, uint64_t>), uint64_t, true, 0),
        FUSED(peephole::HLoadSingle, (peephole::HLoadSingle<false>), false),
        FUSED(HLoad, (HStore<uint64_t, true, 1, false>), uint64_t, true, 1),
        FUSED(HPermuteTable, (HPermuteTable<>)),
        FUSED(HToSingleKeepNan, (HPackSingle<>)),
        FUSED(HStore, (HReturnReg), uint32_t, true, 1, false),
        FUSED(peephole::HLoadMoves, (HReturnReg), false),
        FUSED(HBin, (HCast<uint64_t, double>), uint64_t, 1, 1),
        FUSED(HCast, (HStore<uint64_t, true, 0, false>), uint64_t, double),
        FUSED(HBin, (HLoad<uint64_t, true, 0>), uint64_t, 1, 1),
        FUSED(HStoreRun, (HStore<uint32_t, true, 1, false>)),
        FUSED(HLoadRun, (peephole::HLoadMoves<false>)),
        FUSED(HStore, (HBin<uint64_t, 1, 1>), uint64_t, true, 0, false),
        FUSED(HToSingleKeepNan, (HBin<double, 17, 0>)),
        FUSED(HVDot, (HVDot<true>), true),
        FUSED(peephole::HSubStore, (HMov2<0, 0>), false),
        FUSED(HMov, (HUnpackSingle<>), uint32_t, 2),
        FUSED(HMov, (HStore<uint32_t, true, 1, false>), uint64_t, 0),
        FUSED(HBin, (HCall<true>), uint64_t, 0, 1),
        FUSED(HCast, (HBin<uint64_t, 1, 1>), double, uint64_t),
        FUSED(HStore, (peephole::HLoadExtend<false>), uint32_t, true, 1, false),
        FUSED(HBin, (HToSingleKeepNan<>), double, 16, 0),
        FUSED(peephole::HLoadSingle, (HBin<double, 17, 0>), false),
        FUSED(peephole::HAddPair, (peephole::HFieldBranch<int, false, 0, true, 1u>), false),
        FUSED(HFma, (HToSingleKeepNan<>), double, false, false, false),
        FUSED(HLoad, (HZext<uint8_t, uint64_t>), uint8_t, false, 1),
        FUSED(HStore, (peephole::HLoadSingle<false>), uint32_t, true, 1, false),
        FUSED(HSext, (HBin<uint64_t, 2, 0>), uint32_t, uint64_t),
        FUSED(HToSingleKeepNan, (peephole::HLoadSingle<false>)),
        FUSED(peephole::HLoadExtend, (peephole::HFlagsBranch<true, 0u>), false),
        FUSED(HIsNan, (HIsNan<double>), double),
        FUSED(HBin, (HBin<uint8_t, 5, 1>), uint8_t, 4, 0),
        FUSED(HIsNan, (HBin<uint8_t, 4, 0>), double),
        FUSED(HBin, (HCmp<double, 2, 0>), uint8_t, 5, 1),
        FUSED(HCmp, (HBin<uint8_t, 3, 0>), double, 2, 0),
        FUSED(HBin, (peephole::HLoadMoves<false>), uint64_t, 0, 1),
        FUSED(HCmp, (HBin<uint8_t, 3, 0>), double, 4, 0),
        FUSED(HCmp, (HBin<uint8_t, 3, 0>), double, 0, 0),
        FUSED(HBin, (HCmp<double, 0, 0>), uint8_t, 3, 0),
        FUSED(HBin, (HCmp<double, 4, 0>), uint8_t, 3, 0),
        FUSED(HSext, (HSext<uint32_t, uint64_t>), uint32_t, uint64_t),
        FUSED(peephole::HLoadExtend, (peephole::HFlagsBranch<false, 1u>), false),
        FUSED(peephole::HLoadExtend, (HStore<uint32_t, true, 1, false>), false),
        FUSED(HShiftMask, (HBin<uint64_t, 0, 0>), 7, false, false),
        FUSED(HLoadX, (HMov<uint64_t, 0>), uint32_t, true, 1, uint64_t, false),
        FUSED(HBin, (HStore<uint32_t, true, 1, false>), uint64_t, 0, 1),
        FUSED(HStore, (HBin<uint64_t, 0, 1>), uint32_t, true, 1, false),
        FUSED(HLoadX, (HBin<uint64_t, 0, 1>), uint32_t, true, 1, uint64_t, false),
        FUSED(HMov, (HMov<uint32_t, 2>), uint64_t, 2),
        FUSED(peephole::HLoadMoves, (HCallIndirectRet<false, true>), false),
        FUSED(HLoad, (HReturnReg), uint64_t, true, 1),
        FUSED(HMov2, (HMov<uint64_t, 0>), 0, 0),
        FUSED(HMov, (HBin<uint64_t, 0, 1>), uint64_t, 0),
        FUSED(peephole::HSubStore, (HMov<uint64_t, 0>), false),
        FUSED(HMov, (HLoadX<uint32_t, true, 1, uint64_t, false>), uint64_t, 0),
        FUSED(HMov, (HPreempt<>), uint64_t, 2),
        FUSED(HBin, (HToSingleKeepNan<>), double, 15, 0),
        FUSED(peephole::HLoadExtend, (HBin<uint64_t, 0, 1>), false),
        FUSED(HVLoadA, (HBin<uint64_t, 0, 1>), true, 0, false),
        FUSED(HToSingleKeepNan, (HFma<double, false, false, false>)),
        FUSED(HBin, (HPermuteTable<>), uint64_t, 0, 1),
        FUSED(HCmp, (HSelect<double, uint8_t>), double, 5, 1),
        FUSED(HPackSingle, (HStore<uint32_t, true, 0, false>)),
        FUSED(HPreempt, (peephole::HLoadExtend<false>)),
        FUSED(peephole::HFlagsBranch, (peephole::HLoadExtend<false>), true, 0u),
        FUSED(HShift, (HBin<uint64_t, 3, 1>), uint64_t, 10, 1),
        FUSED(HBin, (HShift<uint64_t, 10, 1>), uint64_t, 4, 0),
        FUSED(HBin, (HCallRet<true>), uint64_t, 0, 1),
        FUSED(HCast, (HCast<uint64_t, double>), double, uint64_t),
        FUSED(peephole::HLoadExtend, (peephole::HFlagsBranch<false, 0u>), false),
        FUSED(HBinCr, (HBrIf<uint8_t, false>), 3, 1, true),
        FUSED(peephole::HLoadSingle, (HPackSingle<>), false),
        FUSED(HLoad, (HZext<uint32_t, uint64_t>), uint32_t, true, 2),
        FUSED(HMov, (HBin<uint64_t, 0, 1>), uint64_t, 2),
        FUSED(peephole::HSubStore, (HMov2<0, 2>), false),
        FUSED(HFBinSR, (HToSingleKeepNan<>), 17, 0),
        FUSED(HBin, (HStore<uint64_t, true, 0, false>), uint64_t, 0, 1),
        FUSED(HBin, (HLoad<uint64_t, true, 0>), uint64_t, 0, 1),
        FUSED(peephole::HFieldBranch, (peephole::HLoadExtend<false>), uint32_t, false, 2, true, 0u),
        FUSED(HBin, (HBin<uint64_t, 4, 0>), uint64_t, 3, 1),
        FUSED(HZext, (HBin<uint64_t, 4, 0>), uint32_t, uint64_t),
        FUSED(HShift, (HZext<uint32_t, uint64_t>), uint64_t, 7, 1),
        FUSED(HStore, (HPackSingle<>), uint32_t, true, 1, false),
        FUSED(HMov, (peephole::HLoadSingle<false>), uint64_t, 2),
        FUSED(HPreempt, (HBin<uint64_t, 0, 1>)),
        FUSED(HBin, (HBin<uint64_t, 0, 0>), uint64_t, 2, 0),
        FUSED(HBin, (HBrIf<uint8_t, false>), uint8_t, 3, 0),
        FUSED(HLoadX, (HBin<uint64_t, 5, 0>), uint32_t, true, 2, uint64_t, false),
        FUSED(HFma, (HToSingleKeepNan<>), double, true, true, false),
        FUSED(peephole::HLoadExtend, (peephole::HLoadExtend<false>), false),
        FUSED(HMov, (peephole::HLoadExtend<false>), uint64_t, 2),
         }) {
      (*t)[p.first].emplace_back(p.next, p.fused);
    }
    return t;
  }();
  return *table;
}
static const FusedTable& WidePairs() {
  static const FusedTable* table = [] {
    auto* t = new FusedTable();
    for (const FusedPair& p : {
        FUSED(HMov, (HBin<uint64_t, 1, 1>), uint64_t, 2),
        FUSED(HShift, (HBin<uint64_t, 4, 0>), uint64_t, 7, 1),
        FUSED(HVMov, (HVMov<0>), 0),
        FUSED(HBin, (HBin<uint64_t, 0, 0>), uint64_t, 0, 0),
        FUSED(HBin, (HLoadVectorShift<false>), uint64_t, 3, 1),
        FUSED(HVLoadA, (HPermuteBytes<>), true, 0, false),
        FUSED(peephole::HElementPair, (peephole::HElementPair<uint32_t, true, true, 1, true>), uint32_t, true, true, 1, true),
        FUSED(HShift, (HSext<uint32_t, uint64_t>), uint32_t, 9, 1),
        FUSED(HLoadX, (HBin<uint64_t, 3, 1>), uint32_t, true, 1, uint64_t, false),
        FUSED(HLoadX, (HShiftMask<7, false, false>), uint32_t, true, 1, uint64_t, false),
        FUSED(HBin, (HShift<uint32_t, 9, 1>), uint8_t, 3, 0),
        FUSED(HBin, (HLvr<>), uint64_t, 0, 0),
        FUSED(HBin, (HVLoadA<true, 0, false>), uint64_t, 1, 1),
        FUSED(HCast, (HCvtIF<double, uint64_t>), uint64_t, double),
        FUSED(HLoad, (HCast<double, uint64_t>), uint64_t, true, 1),
        FUSED(HVInt, (HVInt<16, 1, 0>), 16, 2, 0),
        FUSED(HLoadX, (peephole::HLoadExtend<false>), uint32_t, true, 1, uint64_t, false),
        FUSED(HPack, (HVLoadA<true, 2, false>), 7),
        FUSED(HBin, (HShift<uint8_t, 8, 1>), uint8_t, 3, 1),
        FUSED(HCmp, (HBin<uint8_t, 3, 0>), uint32_t, 1, 1),
        FUSED(peephole::HIntPair, (HVInt<16, 0, 0>), 16, 0, 0u),
        FUSED(HVInt, (HVInt<16, 17, 1>), 16, 2, 0),
        FUSED(HVFloat, (HVConvertF2I<false>), 2, 0),
        FUSED(HVMov, (HVFloat<2, 0>), 2),
        FUSED(HBin, (HVLoadA<true, 0, false>), uint64_t, 0, 2),
        FUSED(HMov, (HSaveGprLr<true>), uint64_t, 0),
        FUSED(HBin, (HCmp<uint32_t, 1, 1>), uint32_t, 3, 1),
        FUSED(HCmp, (HBin<uint32_t, 3, 1>), uint32_t, 2, 1),
        FUSED(HBin, (HRestGprLr), uint64_t, 0, 1),
        FUSED(HVInt, (HVInt<16, 2, 0>), 16, 1, 0),
        FUSED(HVFloat, (HVFloat<2, 0>), 2, 0),
        FUSED(HVConvertF2I, (HVMov<2>), false),
        FUSED(HVLoadA, (HPack<7>), true, 2, false),
        FUSED(HLoad, (HZext<uint16_t, uint64_t>), uint16_t, true, 1),
        FUSED(HLoadX, (HLoadX<uint8_t, false, 1, uint64_t, false>), uint8_t, false, 1, uint64_t, false),
        FUSED(HVMov, (HVMov<0>), 2),
        FUSED(HBin, (HBin<uint64_t, 3, 1>), uint64_t, 3, 1),
        FUSED(HBin, (HLvl<>), uint64_t, 0, 0),
        FUSED(HBin, (HVStoreA<true, 0>), uint64_t, 1, 1),
        FUSED(HVLoadA, (HMov<uint64_t, 2>), true, 0, false),
        FUSED(HLvl, (HBin<uint64_t, 0, 0>)),
        FUSED(HMov, (HVLoadA<true, 2, false>), uint64_t, 2),
        FUSED(HBin, (HLoadX<uint8_t, false, 1, uint64_t, false>), uint64_t, 4, 0),
        FUSED(HPermuteBytes, (HVLoadA<true, 0, false>)),
        FUSED(HVInt, (HVInt<16, 2, 0>), 16, 17, 1),
        FUSED(HVInt, (HVStoreA<true, 0>), 16, 19, 0),
        FUSED(HVMov, (HMov<uint64_t, 2>), 0),
        FUSED(HVLoadA, (HVByteSwap), false, 1, false),
        FUSED(HStore, (HBin<uint64_t, 1, 1>), uint32_t, true, 0, false),
        FUSED(HVMov, (HVLoadA<true, 0, false>), 0),
        FUSED(HBin, (HStore<uint32_t, true, 1, false>), uint64_t, 1, 1),
        FUSED(HPermuteBytes, (HMov<uint64_t, 2>)),
        FUSED(HVInt, (HVInt<16, 4, 0>), 16, 0, 0),
        FUSED(HVInt, (HMov<uint64_t, 2>), 16, 0, 0),
        FUSED(HVStoreA, (HVStoreA<true, 1>), true, 1),
        FUSED(HBin, (HVStoreA<true, 0>), uint64_t, 0, 2),
        FUSED(HVFma, (HVFma<false, false>), false, false),
        FUSED(HPermuteBytes, (HVInt<16, 0, 0>)),
        FUSED(HMov2, (HMov2<0, 0>), 0, 0),
        FUSED(peephole::HLoadSingle, (HMov<uint32_t, 2>), false),
        FUSED(HMov, (HLoad<uint64_t, true, 0>), uint32_t, 2),
        FUSED(HStore, (HBin<uint64_t, 0, 1>), uint8_t, false, 1, false),
        FUSED(HShift, (HSelect<uint64_t, uint8_t>), uint64_t, 7, 0),
        FUSED(HStore, (HStore<uint64_t, true, 1, false>), uint32_t, true, 1, false),
        FUSED(HPermuteTable, (HVLoadA<true, 0, false>)),
        FUSED(HToSingleKeepNan, (HBin<double, 16, 0>)),
        FUSED(HBin, (HBrIf<uint8_t, true>), uint8_t, 3, 0),
        FUSED(HBin, (HBin<uint64_t, 0, 0>), uint64_t, 2, 1),
        FUSED(HVBit, (HBin<uint64_t, 0, 0>), 1, 0),
        FUSED(HVLoadA, (HMov<uint64_t, 2>), true, 2, false),
        FUSED(HVSelect, (HVMov<2>)),
         }) {
      (*t)[p.first].emplace_back(p.next, p.fused);
    }
    return t;
  }();
  return *table;
}
#undef FUSED

struct FusedChain {
  std::vector<Handler> seq;
  Handler fused;
};
using ChainTable = std::unordered_map<Handler, std::vector<FusedChain>>;
static const ChainTable& FusedChains() {
  static const ChainTable* table = [] {
    auto* t = new ChainTable();
    for (FusedChain& c : std::vector<FusedChain>{
        FusedChain{{&HIsNan<double>, &HIsNan<double>, &HBin<uint8_t, 4, 0>, &HBin<uint8_t, 5, 1>, &HCmp<double, 2, 0>, &HBin<uint8_t, 3, 0>, &HCmp<double, 4, 0>, &HBin<uint8_t, 3, 0>, &HCmp<double, 0, 0>, &HBin<uint8_t, 3, 0>},
                   &HIsNan<double, &HIsNan<double, &HBin<uint8_t, 4, 0, &HBin<uint8_t, 5, 1, &HCmp<double, 2, 0, &HBin<uint8_t, 3, 0, &HCmp<double, 4, 0, &HBin<uint8_t, 3, 0, &HCmp<double, 0, 0, &HBin<uint8_t, 3, 0>>>>>>>>>>},
        FusedChain{{&HPreempt<>, &HLoad<uint64_t, true, 1>, &HBin<uint64_t, 0, 1>, &HStore<uint64_t, true, 1, false>, &HBin<uint64_t, 0, 1>, &HBin<uint64_t, 1, 1>, &HCmpBr<uint32_t, 1, 1, true>},
                   &HPreempt<&HLoad<uint64_t, true, 1, &HBin<uint64_t, 0, 1, &HStore<uint64_t, true, 1, false, &HBin<uint64_t, 0, 1, &HBin<uint64_t, 1, 1, &HCmpBr<uint32_t, 1, 1, true>>>>>>>},
         }) {
      (*t)[c.seq.front()].push_back(std::move(c));
    }
    return t;
  }();
  return *table;
}


static Handler FindChainIn(const ChainTable& chains, const std::vector<Rec>& recs, size_t i) {
  const auto it = chains.find(recs[i].h);
  if (it == chains.end()) return nullptr;
  for (const FusedChain& c : it->second) {
    if (i + c.seq.size() > recs.size()) continue;
    bool same = true;
    for (size_t k = 1; k < c.seq.size() && same; ++k) same = recs[i + k].h == c.seq[k];
    if (same) return c.fused;
  }
  return nullptr;
}

static Handler FindChain(const std::vector<Rec>& recs, size_t i) {
  return FindChainIn(FusedChains(), recs, i);
}

static Handler PickFused(const std::vector<Rec>& recs, size_t i, bool wide) {
  if (Handler h = FindChain(recs, i)) return h;
  for (const FusedTable* table : {&FusedPairs(), wide ? &WidePairs() : nullptr}) {
    if (!table) continue;
    if (const auto it = table->find(recs[i].h); it != table->end()) {
      for (const auto& [next, fused] : it->second) {
        if (recs[i + 1].h == next) return fused;
      }
    }
  }
  return nullptr;
}

static void FuseRecordPairs(std::vector<Rec>& recs) {
  std::vector<std::pair<size_t, Handler>> chosen;
  const bool wide = cvars::interp_fused_pairs_wide;
  for (size_t i = 0; i + 1 < recs.size(); ++i) {
    if (Handler pick = PickFused(recs, i, wide)) chosen.emplace_back(i, pick);
  }
  for (const auto& [i, fused] : chosen) recs[i].h = fused;
}

class Lowerer {
 public:
  Lowerer(GuestFunction* fn, HIRBuilder* b) : fn_(fn), builder_(b) {}

  bool Run(std::vector<Rec>* out, std::vector<std::unique_ptr<CallSave>>* saves) {
    entry_targeted_ = false;
    for (Block* block = builder_->first_block(); block; block = block->next) {
      for (Instr* i = block->instr_head; i; i = i->next) {
        const Opcode op = i->opcode->num;
        Label* l = op == OPCODE_BRANCH ? i->src1.label
                   : (op == OPCODE_BRANCH_TRUE || op == OPCODE_BRANCH_FALSE) ? i->src2.label
                                                                             : nullptr;
        if (l && l->block == builder_->first_block()) entry_targeted_ = true;
      }
    }
    for (Block* block = builder_->first_block(); block; block = block->next) {
      cur_block_ = block;
      block_start_[block] = recs_.size();
      if (!LowerBlock(block)) return false;
    }
    Emit({.h = &HReturn});
    if (!(NoFuse() & 32)) MergeRuns();
    {
      std::vector<size_t> starts;
      starts.reserve(block_start_.size());
      for (const auto& entry : block_start_) starts.push_back(entry.second);
      const auto index_map = PeepholeRecords(recs_, starts, fixups_);
      for (auto& entry : block_start_) entry.second = index_map[entry.second];
#if INTERP_REC32
      for (auto& entry : pairs_) entry.first = index_map[entry.first];
#endif
    }
    for (auto& [index, label] : fixups_) {
      auto it = block_start_.find(label->block);
      if (it == block_start_.end()) {
        unsupported_ = "branch to an unknown block";
        return false;
      }
      recs_[index].SetBranchTarget(&recs_[it->second]);
      PeepholeBranch(recs_[index]);
    }
    if (cvars::interp_fused_pairs) FuseRecordPairs(recs_);
    out->swap(recs_);
    saves->swap(saves_);
    return true;
  }
  const char* unsupported() const { return unsupported_; }
  const std::vector<const char*>& missing() const { return missing_; }
  uint32_t max_slots() const { return max_slots_; }
#if INTERP_REC32
  void BindPairs(std::vector<Rec>& records) {
    if (std::getenv("INTERP_DUMP")) {
      std::fprintf(stderr, "interp: %zu records, %zu literal pairs\n", records.size(), pairs_.size());
    }
    if (pairs_.empty()) return;
    auto data = std::make_unique<RecordPair[]>(pairs_.size());
    for (size_t n = 0; n < pairs_.size(); ++n) {
      const auto& [index, pair] = pairs_[n];
      data[n] = pair;
      records[index].imm = reinterpret_cast<uint64_t>(&data[n]);
    }
    static_cast<InterpFunction*>(fn_)->BindPairs(std::move(data));
  }
#endif

 private:
  void Emit(Rec r) { recs_.push_back(r); }

  static bool Merge(Rec& p, const Rec& r) {
    const auto and_ri = reinterpret_cast<Handler>(&HBin<uint64_t, kAnd, kRI>);
    if (!(NoFuse() & 4096)) {
      if (r.h == and_ri && r.a == p.d) {
        if (Handler h = ShiftMaskOf<false>(p.h)) {
          p.h = h;
          p.b = int32_t(uint8_t(p.imm));
          p.e = r.d;
          p.imm = r.imm;
          return true;
        }
      }
      if (p.h == and_ri && r.h == reinterpret_cast<Handler>(&HBin<uint64_t, kAdd, kRR>) &&
          (r.a == p.d || r.b == p.d) && r.a != r.b) {
        p.h = Mutation() == 26 ? &HAndAdd<true> : &HAndAdd<false>;
        p.b = r.a == p.d ? r.b : r.a;
        p.e = r.d;
        return true;
      }
      if (p.h == and_ri) {
        if (Handler h = ShiftMaskOf<true>(r.h); h && r.a == p.d) {
          p.h = h;
          p.b = int32_t(uint8_t(r.imm));
          p.e = r.d;
          return true;
        }
      }
    }
    if (r.h == reinterpret_cast<Handler>(&HCrField<uint32_t, kRI, false>) && !(NoFuse() & 512) &&
        uint32_t(r.imm) == 0 && r.a == p.d && p.d >= 0 &&
        (r.e == INT32_MIN || r.e == int32_t(offsetof(ppc::PPCContext, xer_so)))) {
      if (Handler h = BinCrOf(p.h, r.e != INT32_MIN)) {
        p.h = h;
        p.e = r.d + (Mutation() == 22 ? 1 : 0);
        return true;
      }
    }
    const auto load = reinterpret_cast<Handler>(&HLoad<uint64_t, true, kImmOff>);
    const auto store = reinterpret_cast<Handler>(&HStore<uint64_t, true, kImmOff, false>);
    const int mut = Mutation() == 19 ? 1 : 0;
    if (r.h == load && (p.h == load || p.h == &HLoadRun<>)) {
      const int32_t n = p.h == load ? 1 : p.e;
      if (r.a != p.a || p.d < 0 || r.d != p.d + 8 * n) return false;
      if (r.Immediate32() != p.Immediate32() + 8u * uint32_t(n)) return false;
      if (p.a >= p.d && p.a < r.d + 8) return false;
      p.h = &HLoadRun<>;
#if defined(INTERP_MUTATION_TESTS)
      if (n == 1 && Mutation() == 126) p.SetImmediate32(p.Immediate32() ^ 8u);
#endif
      p.e = n + 1 - mut;
      return true;
    }
    if (r.h == store && (p.h == store || p.h == &HStoreRun<>)) {
      const int32_t n = p.h == store ? 1 : p.d;
      if (r.a != p.a || p.e < 0 || r.e != p.e + 8 * n) return false;
      if (r.Immediate32() != p.Immediate32() + 8u * uint32_t(n)) return false;
      p.h = &HStoreRun<>;
#if defined(INTERP_MUTATION_TESTS)
      if (n == 1 && Mutation() == 127) p.SetImmediate32(p.Immediate32() ^ 8u);
#endif
      p.d = n + 1 - mut;
      return true;
    }
    return false;
  }
  void MergeRuns() {
    std::vector<char> start(recs_.size() + 1, 0);
    for (auto& [b, i] : block_start_) start[i] = 1;
    std::vector<size_t> map(recs_.size() + 1);
    std::vector<Rec> out;
    out.reserve(recs_.size());
    for (size_t i = 0; i < recs_.size(); ++i) {
      if (!out.empty() && !start[i] && Merge(out.back(), recs_[i])) {
        map[i] = out.size() - 1;
        continue;
      }
      map[i] = out.size();
      out.push_back(recs_[i]);
    }
    map[recs_.size()] = out.size();
    if (out.size() == recs_.size()) return;
    for (auto& [b, i] : block_start_) i = map[i];
    for (auto& f : fixups_) f.first = map[f.first];
#if INTERP_REC32
    for (auto& pr : pairs_) pr.first = map[pr.first];
#endif
    recs_.swap(out);
  }

  void EmitPair(Rec r, uint64_t high) {
#if INTERP_REC32
    pairs_.push_back({recs_.size(), {r.imm, high}});
#else
    r.aux = high;
#endif
    Emit(r);
  }

  bool Fail(const char* what) {
    unsupported_ = what;
    return false;
  }

  bool LowerBlock(Block* block) {
    last_cmp_ = {};
#ifdef INTERP_COUNT
    {
      uint64_t guest = 0;
      uint32_t first = 0;
      for (Instr* i = block->instr_head; i; i = i->next) {
        if (i->opcode->num == OPCODE_SOURCE_OFFSET) {
          if (!guest) first = uint32_t(i->src1.offset);
          ++guest;
        }
      }
      if (guest) {
        Rec cg{};
        cg.h = &HCountGuest;
        cg.d = int32_t(fn_->address());
        cg.e = int32_t(first);
        cg.imm = guest;
        Emit(cg);
      }
    }
#endif
    list_.clear();
    pos_.clear();
    for (Instr* i = block->instr_head; i; i = i->next) {
      if (i->opcode->flags & (OPCODE_FLAG_IGNORE | OPCODE_FLAG_HIDE)) continue;
      pos_[i] = list_.size();
      list_.push_back(i);
    }
    no_inline_.clear();
    no_cr_.clear();
    no_fold_.clear();
    no_trunc_.clear();
    no_fuse_.clear();
    no_not_.clear();
    no_carry_.clear();
    carry_assumed_.clear();
    carry_off_ = false;
    for (int round = 0;; ++round) {
      for (int settle = 0;; ++settle) {
        not_cmp_.clear();
        elem_store_.clear();
        aligned_vec_.clear();
        addr_add_.clear();
        carry_.clear();
        carry_users_.clear();
        skip_.assign(list_.size(), false);
        owner_.clear();
        cr_group_.clear();
        fused_cmp_.clear();
        load_ext_.clear();
        sha_ext_.clear();
        folds_.clear();
        for (Instr* i : list_) {
          if (i->dest) loc_.erase(i->dest);
        }
        Analyze();
        if (carry_users_ == carry_assumed_) break;
        if (settle >= 3) {
          carry_off_ = true;
          carry_assumed_.clear();
          continue;
        }
        carry_assumed_ = carry_users_;
      }
      if (Validate() || round > 64) break;
    }
    last_use_.clear();
    for (size_t k = 0; k < list_.size(); ++k) {
      list_[k]->VisitValueOperands([&](Value* v, uint32_t) {
        Value* o = Owner(v);
        last_use_[o] = std::max(last_use_[o], k);
      });
    }
    for (size_t k = 0; k < list_.size(); ++k) {
      Value* d = list_[k]->dest;
      if (!d) continue;
      for (auto* u = d->use_head; u; u = u->next) {
        if (!pos_.count(u->instr)) crosses_.insert(Owner(d));
      }
    }
    auto late = [&](Value* v, size_t k) {
      if (v && !v->IsConstant()) last_use_[Owner(v)] = std::max(last_use_[Owner(v)], k);
    };
    for (auto& [k, es] : elem_store_) {
      late(es.vec, k);
      late(es.addr.base, k);
      late(es.addr.other, k);
    }
    for (auto& [k, x] : aligned_vec_) {
      late(x.base, k);
      late(x.other, k);
    }
    for (auto& [k, x] : addr_add_) {
      late(x.base, k);
      late(x.other, k);
    }
    for (auto& [cp, w] : not_cmp_) {
      last_use_[Owner(w.second)] = std::max(last_use_[Owner(w.second)], cp);
    }
    for (auto& [bk, cmp] : fused_cmp_) {
      for (Value* s : {cmp->src1.value, cmp->src2.value}) {
        if (!s->IsConstant()) last_use_[Owner(s)] = std::max(last_use_[Owner(s)], bk);
      }
    }
    for (size_t k = 0; k < list_.size(); ++k) {
      const size_t before = recs_.size();
      if (!LowerInstr(k)) {
        recs_.resize(before);
#if INTERP_REC32
        while (!pairs_.empty() && pairs_.back().first >= before) pairs_.pop_back();
#endif
        Instr* i = list_[k];
        if (i->dest && !loc_.count(i->dest)) Dest(i->dest);
        Rec r{};
        r.h = &HUnsupported;
        r.e = INT32_MIN;
        r.d = int32_t(fn_->address());
        r.imm = reinterpret_cast<uint64_t>(unsupported_);
        Emit(r);
        missing_.push_back(unsupported_);
      }
      for (auto it = live_slots_.begin(); it != live_slots_.end();) {
        Value* o = it->first;
        if (!crosses_.count(o) && last_use_.count(o) && last_use_[o] <= k && loc_[o].k == kSlot) {
          free_slots_.push_back(loc_[o].off);
          it = live_slots_.erase(it);
        } else {
          ++it;
        }
      }
    }
    return true;
  }

  Value* Owner(Value* v) {
    auto it = owner_.find(v);
    return it == owner_.end() ? v : Owner(it->second);
  }

  size_t LastUse(const Value* v, bool* outside) {
    size_t last = 0;
    *outside = false;
    for (auto* u = v->use_head; u; u = u->next) {
      if (carry_assumed_.count(u->instr)) continue;
      auto it = pos_.find(u->instr);
      if (it == pos_.end()) {
        *outside = true;
      } else {
        last = std::max(last, it->second);
      }
    }
    return last;
  }
  bool MovedWriteQuiet(Value* v, size_t from, size_t to) {
    if (Mutation() == 13) return true;
#if defined(INTERP_MUTATION_TESTS)
    if (Mutation() == 129) return true;
#endif
    auto it = loc_.find(v);
    if (it == loc_.end() || it->second.k != kCtx) return true;
    return Quiet({uint64_t(it->second.off), uint64_t(it->second.off) + GetTypeSize(v->type)}, from, to, true);
  }
  bool Quiet(Range r, size_t a, size_t b, bool reads_matter) {
    for (size_t k = a + 1; k < b && k < list_.size(); ++k) {
      const Instr* x = list_[k];
      const Opcode op = x->opcode->num;
      if (IsFence(op)) return false;
      if (op == OPCODE_STORE_CONTEXT && CtxRange(x).Overlaps(r)) return false;
      if (reads_matter && op == OPCODE_LOAD_CONTEXT && CtxRange(x).Overlaps(r)) return false;
    }
    return true;
  }

  void Analyze() {
    for (size_t k = 0; k < list_.size(); ++k) {
      Instr* i = list_[k];
      if (i->opcode->num != OPCODE_LOAD_CONTEXT || no_inline_.count(k)) continue;
      bool outside;
      size_t last = LastUse(i->dest, &outside);
      if (!outside && Quiet(CtxRange(i), k, last, false)) {
        loc_[i->dest] = {kCtx, int32_t(i->src1.offset)};
        skip_[k] = true;
      }
    }
    for (size_t k = 0; k + 2 < list_.size(); ++k) {
      Instr* a = list_[k];
      if (no_cr_.count(k)) continue;
      if (!IsCompare(a->opcode->num) || a->src1.value->type == FLOAT32_TYPE ||
          a->src1.value->type == FLOAT64_TYPE) continue;
      std::vector<size_t> cmps, stores;
      for (size_t j = k; j < list_.size() && j < k + 12; ++j) {
        Instr* x = list_[j];
        if (IsFence(x->opcode->num)) break;
        if (IsCompare(x->opcode->num) && SameOperand(x->src1.value, a->src1.value) &&
            SameOperand(x->src2.value, a->src2.value)) {
          cmps.push_back(j);
        } else if (x->opcode->num == OPCODE_STORE_CONTEXT) {
          stores.push_back(j);
        }
      }
      if (std::getenv("INTERP_DEBUG")) std::fprintf(stderr, "cr at %zu: %zu compares, %zu stores\n", k, cmps.size(), stores.size());
      if (cmps.size() == 2 && !(NoFuse() & 128)) {
        TryCrGroupNoLt(k, cmps, stores);
        continue;
      }
      if (cmps.size() != 3) continue;
      int lt = -1, gt = -1, eq = -1;
      bool is_unsigned = false;
      for (int c = 0; c < 3; ++c) {
        switch (list_[cmps[c]]->opcode->num) {
          case OPCODE_COMPARE_SLT: lt = c; break;
          case OPCODE_COMPARE_ULT: lt = c; is_unsigned = true; break;
          case OPCODE_COMPARE_SGT: gt = c; break;
          case OPCODE_COMPARE_UGT: gt = c; is_unsigned = true; break;
          case OPCODE_COMPARE_EQ: eq = c; break;
          default: break;
        }
      }
      if (lt < 0 || gt < 0 || eq < 0) continue;
      if ((list_[cmps[lt]]->opcode->num == OPCODE_COMPARE_ULT) !=
          (list_[cmps[gt]]->opcode->num == OPCODE_COMPARE_UGT)) continue;
      int64_t off[3] = {-1, -1, -1};
      size_t st_of[3] = {0, 0, 0};
      for (int c = 0; c < 3; ++c) {
        int found = 0;
        for (size_t st : stores) {
          if (list_[st]->src2.value == list_[cmps[c]]->dest) {
            off[c] = int64_t(list_[st]->src1.offset);
            st_of[c] = st;
            ++found;
          }
        }
        if (found != 1) off[0] = -1;
      }
      if (std::getenv("INTERP_DEBUG")) std::fprintf(stderr, "  lt %d gt %d eq %d off %lld %lld %lld\n", lt, gt, eq, (long long)off[0], (long long)off[1], (long long)off[2]);
      if (off[0] < 0 || off[1] < 0 || off[2] < 0) continue;
      if (off[gt] != off[lt] + 1 || off[eq] != off[lt] + 2) continue;
      const size_t last_store = std::max({st_of[0], st_of[1], st_of[2]});
      const Range field{uint64_t(off[lt]), uint64_t(off[lt]) + 4};
      bool field_ok = true;
      for (size_t j = k + 1; j < last_store && field_ok; ++j) {
        const Instr* x = list_[j];
        if (IsFence(x->opcode->num)) field_ok = false;
        if (x->opcode->num == OPCODE_LOAD_CONTEXT && CtxRange(x).Overlaps(field)) field_ok = false;
        if (x->opcode->num == OPCODE_STORE_CONTEXT && CtxRange(x).Overlaps(field) &&
            j != st_of[0] && j != st_of[1] && j != st_of[2] &&
            x->src1.offset != uint64_t(off[lt]) + 3) field_ok = false;
      }
      if (std::getenv("INTERP_DEBUG")) std::fprintf(stderr, "  field_ok %d\n", int(field_ok));
      if (!field_ok) continue;
      bool ok = true;
      for (int c = 0; c < 3 && ok; ++c) {
        bool outside;
        size_t last = LastUse(list_[cmps[c]]->dest, &outside);
        const Range bits{uint64_t(off[lt]), uint64_t(off[lt]) + 3};
        if (outside || !Quiet(bits, last_store, last + 1, false)) ok = false;
      }
      if (std::getenv("INTERP_DEBUG")) std::fprintf(stderr, "  uses_ok %d\n", int(ok));
      if (!ok) continue;
      CrGroup g;
      g.first = k;
      g.base = int32_t(off[lt]);
      g.is_unsigned = is_unsigned;
      g.so_offset = INT32_MIN;
      for (size_t st : stores) {
        Instr* s = list_[st];
        if (s->src1.offset == uint64_t(off[lt]) + 3 && st > k && st <= last_store + 2 &&
            s->src2.value->def && pos_.count(s->src2.value->def) &&
            s->src2.value->def->opcode->num == OPCODE_LOAD_CONTEXT &&
            loc_.count(s->src2.value) && loc_[s->src2.value].k == kCtx &&
            (pos_[s->src2.value->def] < k || !(NoFuse() & 8))) {
          const size_t from = std::min(pos_[s->src2.value->def], k);
          if (Quiet({uint64_t(loc_[s->src2.value].off), uint64_t(loc_[s->src2.value].off) + 1}, from, st, false)) {
            g.so_offset = loc_[s->src2.value].off;
            skip_[st] = true;
          }
        }
      }
      for (int c = 0; c < 3; ++c) {
        loc_[list_[cmps[c]]->dest] = {kCtx, g.base + (c == lt ? 0 : c == gt ? 1 : 2)};
        skip_[st_of[c]] = true;
        if (cmps[c] != k) skip_[cmps[c]] = true;
      }
      cr_group_[k] = g;
      k = cmps.back();
    }
    for (size_t k = 0; k < list_.size(); ++k) {
      Instr* i = list_[k];
      if (i->opcode->num != OPCODE_STORE_CONTEXT || skip_[k] || no_fold_.count(k)) continue;
      Value* v = i->src2.value;
      if (v->IsConstant() || !v->def || loc_.count(v)) continue;
      auto dp = pos_.find(v->def);
      if (dp == pos_.end()) continue;
      const Opcode dop = v->def->opcode->num;
      if (dop == OPCODE_LOAD_CONTEXT || dop == OPCODE_TRUNCATE || IsCompare(dop) ||
          dop == OPCODE_RESERVED_STORE) {
        if (!(IsCompare(dop) && !cr_group_.count(dp->second))) continue;
      }
      const bool vec = v->type == VEC128_TYPE;
      if (GetTypeSize(v->type) > 8 && (!vec || (NoFuse() & 32768))) continue;
      bool outside;
      size_t last = LastUse(v, &outside);
      if (outside) continue;
      if (!Quiet(CtxRange(i), dp->second, k, true)) continue;
      if (last > k && !Quiet(CtxRange(i), k, last + 1, false) && !(vec && Mutation() == 133)) continue;
      loc_[v] = {kCtx, int32_t(i->src1.offset)};
      skip_[k] = true;
      folds_.push_back({k, dp->second});
    }
    for (size_t k = 0; k < list_.size(); ++k) {
      Instr* i = list_[k];
      if (i->opcode->num != OPCODE_TRUNCATE) continue;
      Value* src = i->src1.value;
      if (src->IsConstant()) continue;
      auto it = loc_.find(src);
      if (it != loc_.end() && it->second.k == kCtx) {
        if (no_trunc_.count(k)) continue;
        bool outside;
        size_t last = LastUse(i->dest, &outside);
        const Range r{uint64_t(it->second.off), uint64_t(it->second.off) + GetTypeSize(src->type)};
        if (outside || !Quiet(r, k, last + 1, false)) continue;
        loc_[i->dest] = it->second;
      } else {
        owner_[i->dest] = src;
      }
      skip_[k] = true;
    }
    for (size_t k = 0; k < list_.size(); ++k) {
      Instr* i = list_[k];
      const Opcode op = i->opcode->num;
      if (op != OPCODE_ZERO_EXTEND && op != OPCODE_SIGN_EXTEND) continue;
      Value* src = i->src1.value;
      if (src->IsConstant() || !src->def || !pos_.count(src->def) || loc_.count(src)) continue;
      const Opcode dop = src->def->opcode->num;
      if (dop != OPCODE_LOAD && dop != OPCODE_LOAD_OFFSET) continue;
      size_t uses = 0;
      for (auto* u = src->use_head; u; u = u->next) ++uses;
      if (uses != 1 || src->type > INT32_TYPE) continue;
      if (!MovedWriteQuiet(i->dest, pos_[src->def], k)) continue;
      load_ext_[pos_[src->def]] = i;
      skip_[k] = true;
    }
    for (size_t k = 0; k < list_.size(); ++k) {
      Instr* i = list_[k];
      const Opcode op = i->opcode->num;
      if (op != OPCODE_BRANCH_TRUE && op != OPCODE_BRANCH_FALSE || no_fuse_.count(k)) continue;
      Value* cv = i->src1.value;
      if (!cv->def || !pos_.count(cv->def) || !IsCompare(cv->def->opcode->num)) continue;
      const size_t cp = pos_[cv->def];
      if (skip_[cp] || loc_.count(cv)) continue;
      size_t uses = 0;
      for (auto* u = cv->use_head; u; u = u->next) ++uses;
      if (uses != 1) continue;
      bool ok = true;
      for (Value* s : {cv->def->src1.value, cv->def->src2.value}) {
        auto it = loc_.find(s);
        if (it != loc_.end() && it->second.k == kCtx &&
            !Quiet({uint64_t(it->second.off), uint64_t(it->second.off) + GetTypeSize(s->type)}, cp, k, false)) {
          ok = false;
        }
      }
      if (!ok) continue;
      skip_[cp] = true;
      fused_cmp_[k] = cv->def;
    }
    for (size_t k = 0; k < list_.size() && !(NoFuse() & 256) && !carry_off_; ++k) {
      Instr* add = list_[k];
      const Opcode aop = add->opcode->num;
      if ((aop != OPCODE_ADD && aop != OPCODE_SUB) || add->dest->type != INT64_TYPE || no_carry_.count(k) ||
          !add->src2.value->IsConstant() || add->src1.value->IsConstant() || skip_[k]) continue;
      Value* a = add->src1.value;
      for (auto* u = a->use_head; u; u = u->next) {
        Instr* tr = u->instr;
        if (tr->opcode->num != OPCODE_TRUNCATE || tr->dest->type != INT32_TYPE || !pos_.count(tr)) continue;
        auto* tu = tr->dest->use_head;
        if (!tu || tu->next || tu->instr->opcode->num != OPCODE_NOT || !pos_.count(tu->instr)) continue;
        Instr* nt = tu->instr;
        auto* nu = nt->dest->use_head;
        if (!nu || nu->next || !pos_.count(nu->instr)) continue;
        Instr* cmp = nu->instr;
        if (cmp->opcode->num != OPCODE_COMPARE_UGT || cmp->src2.value != nt->dest ||
            !cmp->src1.value->IsConstant()) continue;
        const size_t cp = pos_[cmp];
        auto cl = loc_.find(cmp->dest);
        if (cp <= k || cl == loc_.end() || cl->second.k != kCtx || cr_group_.count(cp)) continue;
        auto* cu = cmp->dest->use_head;
        if (!cu || cu->next) continue;
        const Range ca{uint64_t(cl->second.off), uint64_t(cl->second.off) + 1};
        if (!Quiet(ca, k, cp + 1, true)) continue;
        skip_[pos_[tr]] = true;
        skip_[pos_[nt]] = true;
        skip_[cp] = true;
        carry_[k] = {cl->second.off, uint32_t(ConstBits(cmp->src1.value))};
        carry_users_.insert(tr);
        carry_users_.insert(nt);
        carry_users_.insert(cmp);
        break;
      }
    }
    for (size_t k = 0; k < list_.size() && !(NoFuse() & 16384); ++k) {
      Instr* sh = list_[k];
      if (sh->opcode->num != OPCODE_SHA || sh->dest->type != INT32_TYPE || skip_[k]) continue;
      Value* v = sh->src1.value;
      Value* n = sh->src2.value;
      if (v->IsConstant() || !n->IsConstant() || ConstBits(n) == 0 || ConstBits(n) > 31) continue;
      auto* su = sh->dest->use_head;
      if (!su || su->next || !pos_.count(su->instr)) continue;
      Instr* sx = su->instr;
      if (sx->opcode->num != OPCODE_SIGN_EXTEND || sx->dest->type != INT64_TYPE || pos_[sx] <= k) continue;
      if (!MovedWriteQuiet(sx->dest, k, pos_[sx])) continue;
      ShaExt se{sx, INT32_MIN, 0, 0};
      auto one_use = [&](Value* x) {
        return x && !x->IsConstant() && x->def && pos_.count(x->def) && pos_[x->def] < k &&
               x->use_head && !x->use_head->next;
      };
      auto is_zero = [](Value* x) { return x->IsConstant() && ConstBits(x) == 0; };
      std::vector<Instr*> tree;
      for (size_t j = k; j-- > 0;) {
        Instr* an = list_[j];
        if (IsFence(an->opcode->num)) break;
        if (an->opcode->num != OPCODE_AND || an->dest->type != INT8_TYPE || skip_[j]) continue;
        auto cl = loc_.find(an->dest);
        if (cl == loc_.end() || cl->second.k != kCtx ||
            cl->second.off != int32_t(offsetof(ppc::PPCContext, xer_ca))) continue;
        if (!an->dest->use_head || an->dest->use_head->next) continue;
        Value* x1 = an->src1.value;
        Value* x2 = an->src2.value;
        tree.clear();
        uint32_t mask = 0;
        auto sign = [&](Value* x) {
          return one_use(x) && x->def->opcode->num == OPCODE_COMPARE_SLT && x->def->src1.value == v &&
                 is_zero(x->def->src2.value);
        };
        auto bits = [&](Value* x) {
          if (!one_use(x)) return false;
          Instr* d = x->def;
          if (d->opcode->num == OPCODE_TRUNCATE && d->src1.value == v) {
            mask = 1;
            tree.push_back(d);
            return true;
          }
          if (d->opcode->num != OPCODE_COMPARE_NE || !is_zero(d->src2.value)) return false;
          Value* m = d->src1.value;
          if (!one_use(m) || m->def->opcode->num != OPCODE_AND || m->def->src1.value != v ||
              !m->def->src2.value->IsConstant()) return false;
          mask = uint32_t(ConstBits(m->def->src2.value));
          tree.push_back(d);
          tree.push_back(m->def);
          return true;
        };
        Value* sv = sign(x1) ? x1 : sign(x2) ? x2 : nullptr;
        if (!sv || !bits(sv == x1 ? x2 : x1)) break;
        if (mask != uint32_t((1ull << ConstBits(n)) - 1)) break;
        tree.push_back(sv->def);
        const Range ca{uint64_t(cl->second.off), uint64_t(cl->second.off) + 1};
        if (!Quiet(ca, j, k + 1, true)) break;
        bool free = true;
        for (Instr* t : tree) free = free && (t->opcode->num == OPCODE_TRUNCATE || !skip_[pos_[t]]);
        if (!free) break;
        for (Instr* t : tree) skip_[pos_[t]] = true;
        skip_[j] = true;
        se.ca = cl->second.off;
        se.mask = mask;
        se.ca_at = j;
        break;
      }
      skip_[pos_[sx]] = true;
      sha_ext_[k] = se;
    }
    auto single_use = [&](Value* v) { return v->use_head && !v->use_head->next; };
    auto def_is = [&](Value* v, Opcode o) { return v && !v->IsConstant() && v->def && v->def->opcode->num == o && pos_.count(v->def); };
    for (size_t k = 0; k < list_.size() && !(NoFuse() & 1024); ++k) {
      Instr* st = list_[k];
      if (st->opcode->num != OPCODE_STORE || skip_[k]) continue;
      Value* ea = st->src1.value;
      Value* ev = st->src2.value;
      const TypeName t = ev->type;
      const int w = t == INT8_TYPE ? 1 : t == INT16_TYPE ? 2 : t == INT32_TYPE ? 4 : 0;
      if (!w || !def_is(ev, OPCODE_EXTRACT) || !single_use(ev)) continue;
      Instr* ex = ev->def;
      Value* idx = ex->src2.value;
      Value* masked = idx;
      std::vector<Instr*> chain{ex};
      if (w > 1) {
        if (!def_is(idx, OPCODE_SHR) || !single_use(idx) || !idx->def->src2.value->IsConstant() ||
            ConstBits(idx->def->src2.value) != uint64_t(w == 2 ? 1 : 2)) continue;
        chain.push_back(idx->def);
        masked = idx->def->src1.value;
      }
      if (!def_is(masked, OPCODE_AND) || !single_use(masked) || !masked->def->src2.value->IsConstant() ||
          (ConstBits(masked->def->src2.value) & 0xFF) != 0xF) continue;
      chain.push_back(masked->def);
      Value* tr = masked->def->src1.value;
      if (!def_is(tr, OPCODE_TRUNCATE) || !single_use(tr) || tr->def->src1.value != ea) continue;
      chain.push_back(tr->def);
      Value* addr = ea;
      bool fold = false;
      if (w > 1 && def_is(ea, OPCODE_AND) && ea->def->src2.value->IsConstant() &&
          ConstBits(ea->def->src2.value) == uint64_t(-int64_t(w))) {
        size_t uses = 0;
        for (auto* u = ea->use_head; u; u = u->next) ++uses;
        if (uses == 2 && !ea->def->src1.value->IsConstant()) {
          fold = true;
          chain.push_back(ea->def);
          addr = ea->def->src1.value;
        }
      }
      EaAdd ad{addr};
      if (def_is(addr, OPCODE_ADD) && !(NoFuse() & 131072) && !addr->def->src1.value->IsConstant()) {
        bool inside = true;
        for (auto* u = addr->use_head; u && inside; u = u->next) {
          inside = u->instr == st || std::find(chain.begin(), chain.end(), u->instr) != chain.end();
        }
        Value* o = addr->def->src2.value;
        if (inside && (!o->IsConstant() || uint64_t(int64_t(int32_t(ConstBits(o)))) == ConstBits(o))) {
          chain.push_back(addr->def);
          ad = {addr->def->src1.value, o->IsConstant() ? nullptr : o, o->IsConstant() ? ConstBits(o) : 0, true};
        }
      }
      size_t first = k;
      for (Instr* x : chain) first = std::min(first, pos_[x]);
      bool ok = true;
      for (size_t j = first; j < k && ok; ++j) {
        Instr* x = list_[j];
        if (std::find(chain.begin(), chain.end(), x) != chain.end()) continue;
        if (x->opcode->num == OPCODE_LOAD_CONTEXT && x->dest == ex->src1.value) continue;
        ok = false;
      }
      if (!ok) continue;
      for (Instr* x : chain) skip_[pos_[x]] = true;
      elem_store_[k] = {ex->src1.value, ad, fold};
    }
    for (size_t k = 1; k < list_.size() && !(NoFuse() & 2048); ++k) {
      Instr* i = list_[k];
      const Opcode o = i->opcode->num;
      if ((o != OPCODE_LOAD && o != OPCODE_STORE) || skip_[k]) continue;
      Value* vv = o == OPCODE_LOAD ? i->dest : i->src2.value;
      if (!vv || vv->type != VEC128_TYPE) continue;
      Value* ea = i->src1.value;
      if (!def_is(ea, OPCODE_AND) || !single_use(ea) || pos_[ea->def] != k - 1 ||
          !ea->def->src2.value->IsConstant() || ConstBits(ea->def->src2.value) != ~uint64_t(15) ||
          ea->def->src1.value->IsConstant()) continue;
      skip_[k - 1] = true;
      Value* x = ea->def->src1.value;
      EaAdd ad{x};
      if (k >= 2 && def_is(x, OPCODE_ADD) && single_use(x) && pos_[x->def] == k - 2 && !skip_[k - 2] &&
          !x->def->src1.value->IsConstant() && !(NoFuse() & 131072)) {
        Value* o = x->def->src2.value;
        if (!o->IsConstant() || uint64_t(int64_t(int32_t(ConstBits(o)))) == ConstBits(o)) {
          skip_[k - 2] = true;
          ad = {x->def->src1.value, o->IsConstant() ? nullptr : o, o->IsConstant() ? ConstBits(o) : 0, true};
        }
      }
      aligned_vec_[k] = ad;
    }
    for (size_t k = 0; k < list_.size() && !(NoFuse() & 1048576); ++k) {
      Instr* i = list_[k];
      const Opcode o = i->opcode->num;
      if ((o != OPCODE_LOAD && o != OPCODE_STORE) || skip_[k] || elem_store_.count(k) || aligned_vec_.count(k)) continue;
      Value* vv = o == OPCODE_LOAD ? i->dest : i->src2.value;
      if (!vv || vv->type == VEC128_TYPE) continue;
      Value* ea = i->src1.value;
      if (!def_is(ea, OPCODE_ADD) || !single_use(ea) || skip_[pos_[ea->def]] || pos_[ea->def] >= k) continue;
      Instr* ad = ea->def;
      Value* base = ad->src1.value;
      Value* other = ad->src2.value;
      if (base->IsConstant()) std::swap(base, other);
      if (base->IsConstant()) continue;
      if (other->IsConstant() && uint64_t(int64_t(int32_t(ConstBits(other)))) != ConstBits(other)) continue;
      bool ok = true;
      for (Value* x : {base, other}) {
        if (x->IsConstant()) continue;
        auto it = loc_.find(x);
        if (it == loc_.end() || it->second.k != kCtx) continue;
        const Range r{uint64_t(it->second.off), uint64_t(it->second.off) + GetTypeSize(x->type)};
        if (!Quiet(r, pos_[ad], k, false)) ok = false;
      }
      if (!ok) continue;
      skip_[pos_[ad]] = true;
      addr_add_[k] = {base, other->IsConstant() ? nullptr : other, other->IsConstant() ? ConstBits(other) : 0, true};
    }
    std::unordered_set<const Instr*> fused_cmps;
    for (auto& [bk, cmp] : fused_cmp_) fused_cmps.insert(cmp);
    for (size_t k = 0; k < list_.size(); ++k) {
      Instr* i = list_[k];
      if (i->opcode->num != OPCODE_NOT || no_not_.count(k) || skip_[k] || NoFuse() & 64) continue;
      Value* src = i->src1.value;
      if (src->IsConstant() || i->dest->type > INT64_TYPE || loc_.count(i->dest)) continue;
      auto* u = i->dest->use_head;
      if (!u || u->next || !pos_.count(u->instr)) continue;
      Instr* cmp = u->instr;
      const size_t cp = pos_[cmp];
      if (!IsCompare(cmp->opcode->num) || cp <= k || skip_[cp] || cr_group_.count(cp) ||
          fused_cmps.count(cmp) || not_cmp_.count(cp)) continue;
      const int which = cmp->src1.value == i->dest ? 1 : 2;
      if (cmp->src1.value == cmp->src2.value) continue;
      skip_[k] = true;
      not_cmp_[cp] = {which, src};
    }
  }

  bool NonNegative(Value* v, TypeName t) {
    Value* x = v;
    if (x->def && x->def->opcode->num == OPCODE_TRUNCATE) x = x->def->src1.value;
    if (!x->def || x->def->opcode->num != OPCODE_AND) return false;
    const Instr* a = x->def;
    Value* c = a->src2.value->IsConstant() ? a->src2.value : a->src1.value->IsConstant() ? a->src1.value : nullptr;
    if (!c) return false;
    const uint64_t mask = ConstBits(c);
    const int bits = int(GetTypeSize(t)) * 8;
    return ((mask >> (bits - 1)) & 1) == 0;
  }
  void TryCrGroupNoLt(size_t k, const std::vector<size_t>& cmps, const std::vector<size_t>& stores) {
    int gt = -1, eq = -1;
    for (int c = 0; c < 2; ++c) {
      const Opcode o = list_[cmps[c]]->opcode->num;
      if (o == OPCODE_COMPARE_SGT || o == OPCODE_COMPARE_NE) gt = c;
      if (o == OPCODE_COMPARE_EQ) eq = c;
    }
    if (gt < 0 || eq < 0) return;
    Instr* g_i = list_[cmps[gt]];
    if (!g_i->src2.value->IsConstant() || ConstBits(g_i->src2.value) != 0) return;
    if (!NonNegative(g_i->src1.value, g_i->src1.value->type)) return;
    int64_t off[2] = {-1, -1};
    size_t st_of[2] = {0, 0};
    for (int c = 0; c < 2; ++c) {
      int found = 0;
      for (size_t st : stores) {
        if (list_[st]->src2.value == list_[cmps[c]]->dest) {
          off[c] = int64_t(list_[st]->src1.offset);
          st_of[c] = st;
          ++found;
        }
      }
      if (found != 1) return;
    }
    if (off[eq] != off[gt] + 1 || off[gt] < 1) return;
    const int64_t base = off[gt] - 1;
    size_t lt_st = SIZE_MAX;
    const size_t from = k >= 4 ? k - 4 : 0;
    const size_t last_store = std::max(st_of[0], st_of[1]);
    for (size_t j = from; j < last_store; ++j) {
      Instr* x = list_[j];
      if (x->opcode->num == OPCODE_STORE_CONTEXT && int64_t(x->src1.offset) == base &&
          x->src2.value->IsConstant() && ConstBits(x->src2.value) == 0 && !skip_[j]) {
        lt_st = j;
      }
    }
    if (lt_st == SIZE_MAX) return;
    const Range field{uint64_t(base), uint64_t(base) + 4};
    for (size_t j = std::min(lt_st, k) + 1; j < last_store; ++j) {
      const Instr* x = list_[j];
      if (IsFence(x->opcode->num)) return;
      if (x->opcode->num == OPCODE_LOAD_CONTEXT && CtxRange(x).Overlaps(field)) return;
      if (x->opcode->num == OPCODE_STORE_CONTEXT && CtxRange(x).Overlaps(field) && j != st_of[0] &&
          j != st_of[1] && j != lt_st && x->src1.offset != uint64_t(base) + 3) return;
    }
    for (size_t j = std::min(lt_st, k); j < std::max(lt_st, k); ++j) {
      const Instr* x = list_[j];
      if (j == lt_st) continue;
      if ((x->opcode->num == OPCODE_LOAD_CONTEXT || x->opcode->num == OPCODE_STORE_CONTEXT) &&
          CtxRange(x).Overlaps({uint64_t(base), uint64_t(base) + 1})) return;
    }
    for (int c = 0; c < 2; ++c) {
      bool outside;
      const size_t last = LastUse(list_[cmps[c]]->dest, &outside);
      if (outside || !Quiet({uint64_t(base), uint64_t(base) + 3}, last_store, last + 1, false)) return;
    }
    CrGroup g;
    g.first = k;
    g.base = int32_t(base);
    g.is_unsigned = false;
    g.so_offset = INT32_MIN;
    for (size_t st : stores) {
      Instr* x = list_[st];
      if (x->src1.offset == uint64_t(base) + 3 && st > k && st <= last_store + 2 && x->src2.value->def &&
          pos_.count(x->src2.value->def) && x->src2.value->def->opcode->num == OPCODE_LOAD_CONTEXT &&
          loc_.count(x->src2.value) && loc_[x->src2.value].k == kCtx) {
        const size_t f = std::min(pos_[x->src2.value->def], k);
        if (Quiet({uint64_t(loc_[x->src2.value].off), uint64_t(loc_[x->src2.value].off) + 1}, f, st, false)) {
          g.so_offset = loc_[x->src2.value].off;
          skip_[st] = true;
        }
      }
    }
    for (int c = 0; c < 2; ++c) {
      loc_[list_[cmps[c]]->dest] = {kCtx, int32_t(base) + (c == gt ? 1 : 2)};
      skip_[st_of[c]] = true;
      if (cmps[c] != k) skip_[cmps[c]] = true;
    }
    skip_[lt_st] = true;
    cr_group_[k] = g;
  }

  bool Validate() {
    struct Write { size_t pos; Range r; int kind; size_t key; };
    struct Read { size_t def, use; Range r; int kind; size_t key; };
    std::vector<Write> writes;
    std::vector<Read> reads;
    for (size_t k = 0; k < list_.size(); ++k) {
      if (list_[k]->opcode->num == OPCODE_STORE_CONTEXT && !skip_[k]) {
        writes.push_back({k, CtxRange(list_[k]), 0, k});
      }
    }
    std::unordered_map<size_t, size_t> ext_at;
    for (auto& [lk, ext] : load_ext_) ext_at[pos_[ext]] = lk;
    for (auto& [sk, se] : sha_ext_) {
      ext_at[pos_[se.ext]] = sk;
      if (se.ca != INT32_MIN) ext_at[se.ca_at] = sk;
    }
    auto produced_at = [&](size_t p) {
      auto it = ext_at.find(p);
      return it == ext_at.end() || Mutation() == 13 ? p : it->second;
    };
    for (auto& [sk, pp] : folds_) writes.push_back({produced_at(pp), CtxRange(list_[sk]), 1, sk});
    for (auto& [gk, g] : cr_group_) {
      writes.push_back({gk, {uint64_t(g.base), uint64_t(g.base) + (g.so_offset != INT32_MIN ? 4u : 3u)}, 2, gk});
    }
    auto last_of = [&](Value* v) {
      bool outside;
      return LastUse(v, &outside);
    };
    for (size_t k = 0; k < list_.size(); ++k) {
      Instr* i = list_[k];
      const Opcode op = i->opcode->num;
      if (op == OPCODE_LOAD_CONTEXT && skip_[k]) {
        reads.push_back({k, last_of(i->dest), CtxRange(i), 0, k});
      } else if (op == OPCODE_TRUNCATE && skip_[k]) {
        auto it = loc_.find(i->dest);
        if (it != loc_.end() && it->second.k == kCtx) {
          reads.push_back({k, last_of(i->dest),
                           {uint64_t(it->second.off), uint64_t(it->second.off) + GetTypeSize(i->dest->type)}, 1, k});
        }
      }
    }
    for (auto& [gk, g] : cr_group_) {
      for (Instr* i : list_) {
        if (!i->dest || !IsCompare(i->opcode->num)) continue;
        auto it = loc_.find(i->dest);
        if (it == loc_.end() || it->second.k != kCtx || it->second.off < g.base || it->second.off > g.base + 2) continue;
        if (pos_[i] < gk || pos_[i] > gk + 12) continue;
        reads.push_back({gk, last_of(i->dest), {uint64_t(it->second.off), uint64_t(it->second.off) + 1}, 2, gk});
      }
    }
    for (auto& [sk, pp] : folds_) {
      Value* v = list_[sk]->src2.value;
      reads.push_back({produced_at(pp), last_of(v), CtxRange(list_[sk]), 3, sk});
    }
    for (auto& [bk, cmp] : fused_cmp_) {
      for (Value* s : {cmp->src1.value, cmp->src2.value}) {
        auto it = loc_.find(s);
        if (it == loc_.end() || it->second.k != kCtx) continue;
        const size_t d = s->def && pos_.count(s->def) ? pos_[s->def] : 0;
        reads.push_back({d, bk, {uint64_t(it->second.off), uint64_t(it->second.off) + GetTypeSize(s->type)}, 4, bk});
      }
    }
    for (auto& [cp, w] : not_cmp_) {
      Value* src = w.second;
      auto it = loc_.find(src);
      if (it == loc_.end() || it->second.k != kCtx) continue;
      const size_t d = src->def && pos_.count(src->def) ? pos_[src->def] : 0;
      Instr* cmp = list_[cp];
      Value* nd = w.first == 1 ? cmp->src1.value : cmp->src2.value;
      reads.push_back({d, cp, {uint64_t(it->second.off), uint64_t(it->second.off) + GetTypeSize(src->type)}, 5,
                       pos_[nd->def]});
    }
    for (const Read& rd : reads) {
      for (const Write& w : writes) {
        if (w.pos <= rd.def || w.pos >= rd.use || !w.r.Overlaps(rd.r)) continue;
        if (rd.kind == 3 && w.kind == 1 && w.key == rd.key) continue;
        if (w.kind == 1) no_fold_.insert(w.key);
        else if (w.kind == 2) no_cr_.insert(w.key);
        else if (rd.kind == 0) no_inline_.insert(rd.key);
        else if (rd.kind == 1) no_trunc_.insert(rd.key);
        else if (rd.kind == 2) no_cr_.insert(rd.key);
        else if (rd.kind == 3) no_fold_.insert(rd.key);
        else if (rd.kind == 5) no_not_.insert(rd.key);
        else no_fuse_.insert(rd.key);
        return false;
      }
    }
    return true;
  }

  Loc Src(Value* v) {
    if (v->IsConstant()) return {kImm, 0, ConstBits(v)};
    Value* o = Owner(v);
    auto it = loc_.find(v);
    if (it != loc_.end()) return it->second;
    it = loc_.find(o);
    if (it != loc_.end()) return it->second;
    return {kNoLoc};
  }
  Loc Dest(Value* v) {
    auto it = loc_.find(v);
    if (it != loc_.end()) return it->second;
    int32_t off;
    if (!free_slots_.empty()) {
      off = free_slots_.back();
      free_slots_.pop_back();
    } else {
      off = kFirstValueSlot - int32_t(next_slot_++) * kSlotSize;
      max_slots_ = std::max(max_slots_, next_slot_);
    }
    loc_[v] = {kSlot, off};
    live_slots_[v] = off;
    return loc_[v];
  }
  bool Bin2(Value* a, Value* b, Rec* r, int* kind) {
    Loc la = Src(a), lb = Src(b);
    if (la.k == kNoLoc || lb.k == kNoLoc) return Fail("operand without location");
    if (la.k == kImm && lb.k == kImm) {
      const int32_t tmp = kFirstValueSlot - int32_t(max_slots_ + 8) * kSlotSize;
      Handler mov = PICK_T(HMov, a->type, kIR);
      Emit({.h = mov, .d = tmp, .imm = la.imm});
      la = {kSlot, tmp};
    }
    *kind = la.k == kImm ? kIR : lb.k == kImm ? kRI : kRR;
    r->a = la.k == kImm ? 0 : la.off;
    r->b = lb.k == kImm ? 0 : lb.off;
    r->imm = la.k == kImm ? la.imm : lb.imm;
    return true;
  }
  int32_t Off1(Value* v, uint64_t* imm) {
    Loc l = Src(v);
    if (l.k == kImm) {
      *imm = l.imm;
      return INT32_MIN;
    }
    return l.off;
  }

  int32_t AddrOperand(Value* v) {
    Loc l = Src(v);
    if (l.k != kImm) return l.off;
    const int32_t tmp = kFirstValueSlot - int32_t(max_slots_ + 9) * kSlotSize;
    Emit({.h = &HMov<uint32_t, kIR>, .d = tmp, .imm = l.imm});
    return tmp;
  }

  int AddrOperands(const EaAdd& ad, Rec& r) {
    r.a = AddrOperand(ad.base);
    if (!ad.add) return kEaReg;
    if (!ad.other) {
      r.imm = ad.imm;
      return kEaRegImm;
    }
    Loc o = Src(ad.other);
    if (o.k != kCtx && o.k != kSlot) return -1;
    r.b = o.off;
    return kEaRegReg;
  }
  int AddAddress(const EaAdd& ad, Rec& r) {
    r.a = AddrOperand(ad.base);
    if (!ad.other) {
      r.SetImmediate32(uint32_t(ad.imm) + (Mutation() == 138 ? 4u : 0u));
      return kImmOff;
    }
    Loc o = Src(ad.other);
    if (o.k != kCtx && o.k != kSlot) return -1;
    r.b = Mutation() == 138 ? r.a : o.off;
    return kRegOff;
  }
  static int EaKind(int mode) {
    if (mode == kEaRegReg && Mutation() == 134) return kEaRegRegMut;
    if (mode == kEaRegImm && Mutation() == 135) return kEaRegImmMut;
    return mode;
  }

  int32_t LocalSlot(Value* local) {
    auto it = locals_.find(local);
    if (it != locals_.end()) return it->second;
    const int32_t off = kFirstValueSlot - int32_t(next_slot_++) * kSlotSize;
    max_slots_ = std::max(max_slots_, next_slot_);
    locals_[local] = off;
    return off;
  }

  CallSave* SavesAt(size_t k) {
    auto s = std::make_unique<CallSave>();
    for (auto& [local, off] : locals_) s->slots.push_back(off);
    for (auto& [v, off] : live_slots_) {
      if (crosses_.count(v) || !last_use_.count(v) || last_use_[v] > k) s->slots.push_back(off);
    }
    if (s->slots.empty()) return nullptr;
    saves_.push_back(std::move(s));
    return saves_.back().get();
  }

  int32_t VecOperand(Value* v, int scratch) {
    if (!v->IsConstant()) {
      Loc l = Src(v);
      return l.k == kNoLoc ? INT32_MIN : l.off;
    }
    const int32_t tmp = kFirstValueSlot - int32_t(max_slots_ + 12 + scratch) * kSlotSize;
    EmitPair({.h = &HVMov<kIR>, .d = tmp, .imm = v->constant.v128.low},
             v->constant.v128.high);
    return tmp;
  }
  int32_t ScalarOperand(Value* v, int scratch) {
    Loc l = Src(v);
    if (l.k != kImm) return l.k == kNoLoc ? INT32_MIN : l.off;
    const int32_t tmp = kFirstValueSlot - int32_t(max_slots_ + 12 + scratch) * kSlotSize;
    Emit({.h = &HMov<uint64_t, kIR>, .d = tmp, .imm = l.imm});
    return tmp;
  }

  static bool IsVectorInstr(const Instr* i) {
    if (i->dest && i->dest->type == VEC128_TYPE) return true;
    const uint32_t sig = i->opcode->signature;
    for (int n = 0; n < 3; ++n) {
      const uint32_t kind = (sig >> (3 * (n + 1))) & 7;
      if (kind == OPCODE_SIG_TYPE_V && i->srcs[n].value &&
          i->srcs[n].value->type == VEC128_TYPE) {
        return true;
      }
    }
    return false;
  }

  bool LowerVector(size_t k, Instr* i, Rec r) {
    const Opcode op = i->opcode->num;
    auto dest = [&]() { return Dest(i->dest).off; };
    auto un = [&](Handler h) {
      if (!h) return Fail(GetOpcodeName(i->opcode));
      r.a = VecOperand(i->src1.value, 0);
      if (r.a == INT32_MIN) return Fail("vector operand");
      r.h = h;
      r.d = dest();
      Emit(r);
      return true;
    };
    auto bin = [&](Handler h) {
      if (!h) return Fail(GetOpcodeName(i->opcode));
      if (Handler hc = VecConstOperand(h);
          hc && i->src2.value->IsConstant() && !i->src1.value->IsConstant() && !(NoFuse() & 65536)) {
        r.a = VecOperand(i->src1.value, 0);
        if (r.a == INT32_MIN) return Fail("vector operand");
        r.h = hc;
        r.d = dest();
        const vec128_t& kv = i->src2.value->constant.v128;
        r.imm = kv.low ^ (Mutation() == 132 ? 1 : 0);
        EmitPair(r, kv.high);
        return true;
      }
      r.a = VecOperand(i->src1.value, 0);
      r.b = VecOperand(i->src2.value, 1);
      if (r.a == INT32_MIN || r.b == INT32_MIN) return Fail("vector operand");
      r.h = h;
      r.d = dest();
      Emit(r);
      return true;
    };
#define VI(OPV)                                                            \
  [&](uint32_t part) -> Handler {                                          \
    return part == INT8_TYPE ? &HVInt<8, OPV, kRR>                         \
           : part == INT16_TYPE ? &HVInt<16, OPV, kRR>                     \
           : part == INT32_TYPE ? &HVInt<32, OPV, kRR> : nullptr;          \
  }
    switch (op) {
      case OPCODE_LOAD_CONTEXT:
        r.h = &HVMov<kRR>;
        r.a = int32_t(i->src1.offset);
        r.d = dest();
        Emit(r);
        return true;
      case OPCODE_STORE_CONTEXT:
        r.a = VecOperand(i->src2.value, 0);
        if (r.a == INT32_MIN) return Fail("vector operand");
        r.h = &HVMov<kRR>;
        r.d = int32_t(i->src1.offset);
        Emit(r);
        return true;
      case OPCODE_LOAD_LOCAL:
        r.h = &HVMov<kRR>;
        r.a = LocalSlot(i->src1.value);
        r.d = dest();
        Emit(r);
        return true;
      case OPCODE_STORE_LOCAL:
        r.a = VecOperand(i->src2.value, 0);
        if (r.a == INT32_MIN) return Fail("vector operand");
        r.h = &HVMov<kRR>;
        r.d = LocalSlot(i->src1.value);
        Emit(r);
        return true;
      case OPCODE_ASSIGN:
      case OPCODE_CAST:
        return un(&HVMov<kRR>);
      case OPCODE_LOAD:
      case OPCODE_LOAD_OFFSET:
      case OPCODE_STORE:
      case OPCODE_STORE_OFFSET: {
        const bool swap = i->flags & LOAD_STORE_BYTE_SWAP;
        const bool offs = op == OPCODE_LOAD_OFFSET || op == OPCODE_STORE_OFFSET;
        const bool store = op == OPCODE_STORE || op == OPCODE_STORE_OFFSET;
        int off_kind = kNoOff;
        r.a = AddrOperand(i->src1.value);
        if (offs) {
          Loc o = Src(i->src2.value);
          if (o.k == kImm) {
            off_kind = kImmOff;
            r.SetImmediate32(uint32_t(o.imm));
          } else {
            off_kind = kRegOff;
            r.b = o.off;
          }
        }
        if (auto av = aligned_vec_.find(k); av != aligned_vec_.end()) {
          int mode = AddrOperands(av->second, r);
          if (mode < 0) return Fail("address operand");
          mode = EaKind(mode);
          if (!store && Mutation() == 24) {
#define VM_(S) (mode == kEaReg ? &HVLoadA<S, kEaReg, true> : mode == kEaRegReg ? &HVLoadA<S, kEaRegReg, true> \
                                                           : &HVLoadA<S, kEaRegImm, true>)
            r.h = swap ? VM_(true) : VM_(false);
#undef VM_
            r.d = dest();
            Emit(r);
            return true;
          }
#define VA_(H, S) (mode == kEaReg ? &H<S, kEaReg> : mode == kEaRegReg ? &H<S, kEaRegReg>   \
                   : mode == kEaRegImm ? &H<S, kEaRegImm> : mode == kEaRegRegMut ? &H<S, kEaRegRegMut> \
                                                          : &H<S, kEaRegImmMut>)
          if (store) {
            r.e = VecOperand(i->src2.value, 2);
            if (r.e == INT32_MIN) return Fail("vector operand");
            r.h = swap ? VA_(HVStoreA, true) : VA_(HVStoreA, false);
          } else {
            r.h = swap ? VA_(HVLoadA, true) : VA_(HVLoadA, false);
            r.d = dest();
          }
#undef VA_
          Emit(r);
          return true;
        }
#define VLS(H) (off_kind == kNoOff ? (swap ? &H<true, kNoOff> : &H<false, kNoOff>)         \
                : off_kind == kImmOff ? (swap ? &H<true, kImmOff> : &H<false, kImmOff>)     \
                                      : (swap ? &H<true, kRegOff> : &H<false, kRegOff>))
        if (store) {
          r.e = VecOperand(offs ? i->src3.value : i->src2.value, 2);
          if (r.e == INT32_MIN) return Fail("vector operand");
          r.h = VLS(HVStore);
        } else {
          r.h = VLS(HVLoad);
          r.d = dest();
        }
#undef VLS
        Emit(r);
        return true;
      }
      case OPCODE_LVL:
      case OPCODE_LVR:
        r.a = AddrOperand(i->src1.value);
        r.h = op == OPCODE_LVL ? &HLvl<> : &HLvr<>;
        r.d = dest();
        Emit(r);
        return true;
      case OPCODE_STVL:
      case OPCODE_STVR:
        r.a = AddrOperand(i->src1.value);
        r.e = VecOperand(i->src2.value, 2);
        if (r.e == INT32_MIN) return Fail("vector operand");
        r.h = op == OPCODE_STVL ? &HStvl : &HStvr;
        Emit(r);
        return true;
      case OPCODE_LOAD_VECTOR_SHL:
      case OPCODE_LOAD_VECTOR_SHR:
        r.a = Off1(i->src1.value, &r.imm);
        r.h = (op == OPCODE_LOAD_VECTOR_SHL) != (Mutation() == 11) ? &HLoadVectorShift<false>
                                                                  : &HLoadVectorShift<true>;
        r.d = dest();
        Emit(r);
        return true;
      case OPCODE_EXTRACT: {
        r.a = VecOperand(i->src1.value, 0);
        r.b = Off1(i->src2.value, &r.imm);
        const TypeName t = i->dest->type;
        r.h = t == INT8_TYPE ? &HExtract<uint8_t> : t == INT16_TYPE ? &HExtract<uint16_t>
            : t == INT32_TYPE ? &HExtract<uint32_t> : t == FLOAT32_TYPE ? &HExtract<float> : nullptr;
        if (!r.h || r.a == INT32_MIN) return Fail("extract type");
        r.d = dest();
        Emit(r);
        return true;
      }
      case OPCODE_INSERT: {
        if (!i->src2.value->IsConstant()) return Fail("insert at a variable lane");
        r.a = VecOperand(i->src1.value, 0);
        r.imm = ConstBits(i->src2.value);
        uint64_t part = 0;
        r.e = Off1(i->src3.value, &part);
        r.SetImmediate32(uint32_t(part));
        const TypeName t = i->src3.value->type;
        r.h = t == INT8_TYPE ? &HInsert<uint8_t> : t == INT16_TYPE ? &HInsert<uint16_t>
            : t == INT32_TYPE ? &HInsert<uint32_t> : nullptr;
        if (!r.h || r.a == INT32_MIN) return Fail("insert type");
        r.d = dest();
        Emit(r);
        return true;
      }
      case OPCODE_SPLAT: {
        r.a = Off1(i->src1.value, &r.imm);
        const TypeName t = i->src1.value->type;
        r.h = t == INT8_TYPE ? &HSplat<uint8_t> : t == INT16_TYPE ? &HSplat<uint16_t>
            : t == INT32_TYPE ? &HSplat<uint32_t> : t == FLOAT32_TYPE ? &HSplat<float> : nullptr;
        if (!r.h) return Fail("splat type");
        r.d = dest();
        Emit(r);
        return true;
      }
      case OPCODE_PERMUTE: {
        uint64_t high = 0;
        const uint32_t part = i->flags;
        r.b = VecOperand(i->src2.value, 1);
        r.e = VecOperand(i->src3.value, 2);
        if (r.b == INT32_MIN || r.e == INT32_MIN) return Fail("vector operand");
        if (part == INT8_TYPE) {
          if (i->src1.value->IsConstant()) {
            r.a = INT32_MIN;
            r.imm = i->src1.value->constant.v128.low;
            high = i->src1.value->constant.v128.high;
          } else {
            r.a = VecOperand(i->src1.value, 0);
          }
          r.h = Mutation() == 9 ? &HPermuteTable<> : &HPermuteBytes<>;
        } else if (part == INT16_TYPE && i->src1.value->IsConstant()) {
          const vec128_t ctrl = i->src1.value->constant.v128;
          uint8_t t[16];
          for (int n = 0; n < 8; ++n) {
            const uint32_t h = ctrl.u16[n] & 0xF;
            const uint32_t base = h >= 8 ? 16 : 0;
            const uint32_t hw = (h & 7) ^ 1;
            t[2 * n] = uint8_t(base + 2 * hw);
            t[2 * n + 1] = uint8_t(base + 2 * hw + 1);
          }
          std::memcpy(&r.imm, t, 8);
          std::memcpy(&high, t + 8, 8);
          r.h = &HPermuteTable<>;
        } else if (part == INT32_TYPE && i->src1.value->IsConstant()) {
          const uint32_t control = uint32_t(ConstBits(i->src1.value));
          uint8_t t[16];
          for (int n = 0; n < 4; ++n) {
            const uint8_t sel = uint8_t(control >> (n * 8));
            const uint8_t word = (sel & 3) | (((sel >> 2) & 1) << 2);
            for (int b = 0; b < 4; ++b) t[n * 4 + b] = uint8_t(word * 4 + b);
          }
          std::memcpy(&r.imm, t, 8);
          std::memcpy(&high, t + 8, 8);
          r.h = &HPermuteTable<>;
        } else {
          return Fail("permute with a variable control");
        }
        r.d = dest();
        if (r.h == &HPermuteBytes<> && r.a != INT32_MIN) {
          Emit(r);
        } else {
          EmitPair(r, high);
        }
        return true;
      }
      case OPCODE_SWIZZLE: {
        uint64_t high = 0;
        const uint32_t mask = uint32_t(i->src2.offset);
        uint8_t t[16];
        for (int n = 0; n < 4; ++n) {
          const uint8_t w = (mask >> (n * 2)) & 3;
          for (int b = 0; b < 4; ++b) t[n * 4 + b] = uint8_t(w * 4 + b);
        }
        std::memcpy(&r.imm, t, 8);
        std::memcpy(&high, t + 8, 8);
        r.a = VecOperand(i->src1.value, 0);
        if (r.a == INT32_MIN) return Fail("vector operand");
        if ((mask & 0xFF) == (mask & 3) * 0x55) {
          r.a += int32_t((mask & 3) * 4);
          r.h = &HBroadcastWord;
          r.d = dest();
          Emit(r);
          return true;
        }
        r.h = &HSwizzle;
        r.d = dest();
        EmitPair(r, high);
        return true;
      }
      case OPCODE_SELECT: {
        if (i->src1.value->type == VEC128_TYPE) {
          r.a = VecOperand(i->src1.value, 0);
          r.h = &HVSelect<>;
        } else {
          Loc cnd = Src(i->src1.value);
          if (cnd.k != kCtx && cnd.k != kSlot) return Fail("select constant condition");
          if (i->src1.value->type != INT8_TYPE) return Fail("select condition type");
          r.a = cnd.off;
          r.h = &HVSelectScalar;
        }
        r.b = VecOperand(i->src2.value, 1);
        r.e = VecOperand(i->src3.value, 2);
        if (r.a == INT32_MIN || r.b == INT32_MIN || r.e == INT32_MIN) return Fail("vector operand");
        r.d = dest();
        Emit(r);
        return true;
      }
      case OPCODE_AND: return bin(&HVBit<kVAnd, kRR>);
      case OPCODE_OR: return bin(&HVBit<kVOr, kRR>);
      case OPCODE_XOR: return bin(&HVBit<kVXor, kRR>);
      case OPCODE_AND_NOT: return bin(&HVBit<kVAndNot, kRR>);
      case OPCODE_NOT: return un(&HVNot);
      case OPCODE_BYTE_SWAP: return un(&HVByteSwap);
      case OPCODE_VECTOR_ALL_SET: return un(&HVAllSet);
      case OPCODE_VECTOR_NONE_SET: return un(&HVNoneSet<false>);
      case OPCODE_DID_SATURATE: return un(&HDidSaturate);
      case OPCODE_VECTOR_DENORMFLUSH: return un(&HVDenormFlush);
      case OPCODE_VECTOR_ADD:
      case OPCODE_VECTOR_SUB: {
        const uint32_t part = i->flags & 0xFF, arith = i->flags >> 8;
        const bool add = op == OPCODE_VECTOR_ADD;
        if (part == FLOAT32_TYPE) return bin(add ? &HVFloat<kVfAdd, kRR> : &HVFloat<kVfSub, kRR>);
        const bool sat = arith & ARITHMETIC_SATURATE, uns = arith & ARITHMETIC_UNSIGNED;
        Handler h = nullptr;
        if (!sat) h = (add != (Mutation() == 7)) ? VI(kViAdd)(part) : VI(kViSub)(part);
        else if (add) h = (uns != (Mutation() == 12)) ? VI(kViAddSatU)(part) : VI(kViAddSatS)(part);
        else h = uns ? VI(kViSubSatU)(part) : VI(kViSubSatS)(part);
        return bin(h);
      }
      case OPCODE_VECTOR_MAX:
      case OPCODE_VECTOR_MIN: {
        const uint32_t part = i->flags >> 8;
        const bool uns = i->flags & ARITHMETIC_UNSIGNED, mx = op == OPCODE_VECTOR_MAX;
        if (part == FLOAT32_TYPE) {
          if (Mutation() == 10) return bin(mx ? &HVFloat<kVfMin, kRR> : &HVFloat<kVfMax, kRR>);
          return bin(mx ? &HVFloat<kVfMax, kRR> : &HVFloat<kVfMin, kRR>);
        }
        return bin(mx ? (uns ? VI(kViMaxU)(part) : VI(kViMaxS)(part))
                      : (uns ? VI(kViMinU)(part) : VI(kViMinS)(part)));
      }
      case OPCODE_VECTOR_AVERAGE: {
        const uint32_t part = i->flags & 0xFF;
        const bool uns = (i->flags >> 8) & ARITHMETIC_UNSIGNED;
        return bin(uns ? VI(kViAvgU)(part) : VI(kViAvgS)(part));
      }
      case OPCODE_VECTOR_COMPARE_EQ:
        return bin(i->flags == FLOAT32_TYPE ? &HVFloat<kVfEq, kRR> : VI(kViEq)(i->flags));
      case OPCODE_VECTOR_COMPARE_SGT:
        return bin(i->flags == FLOAT32_TYPE ? &HVFloat<kVfGt, kRR> : VI(kViGtS)(i->flags));
      case OPCODE_VECTOR_COMPARE_SGE:
        return bin(i->flags == FLOAT32_TYPE ? &HVFloat<kVfGe, kRR> : VI(kViGeS)(i->flags));
      case OPCODE_VECTOR_COMPARE_UGT:
        return bin(i->flags == FLOAT32_TYPE ? &HVFloat<kVfGt, kRR> : VI(kViGtU)(i->flags));
      case OPCODE_VECTOR_COMPARE_UGE:
        return bin(i->flags == FLOAT32_TYPE ? &HVFloat<kVfGe, kRR> : VI(kViGeU)(i->flags));
      case OPCODE_VECTOR_SHL: return bin(VI(kViShl)(i->flags));
      case OPCODE_VECTOR_SHR: return bin(VI(kViShr)(i->flags));
      case OPCODE_VECTOR_SHA: return bin(VI(kViSha)(i->flags));
      case OPCODE_VECTOR_ROTATE_LEFT: return bin(VI(kViRotl)(i->flags));
      case OPCODE_VECTOR_SHL_BITS: return bin(&HVShiftBits<true>);
      case OPCODE_VECTOR_SHR_BITS: return bin(&HVShiftBits<false>);
      case OPCODE_VECTOR_CONVERT_I2F:
        return un((i->flags & ARITHMETIC_UNSIGNED) ? &HVConvertI2F<true> : &HVConvertI2F<false>);
      case OPCODE_VECTOR_CONVERT_F2I:
        return un((i->flags & ARITHMETIC_UNSIGNED) ? &HVConvertF2I<true> : &HVConvertF2I<false>);
      case OPCODE_ADD: return bin(&HVFloat<kVfAdd, kRR>);
      case OPCODE_SUB: return bin(&HVFloat<kVfSub, kRR>);
      case OPCODE_MUL: return bin(&HVFloat<kVfMul, kRR>);
      case OPCODE_DIV: return bin(&HVFloat<kVfDiv, kRR>);
      case OPCODE_MAX: return bin(Mutation() == 10 ? &HVFloat<kVfMin, kRR> : &HVFloat<kVfMax, kRR>);
      case OPCODE_MIN: return bin(Mutation() == 10 ? &HVFloat<kVfMax, kRR> : &HVFloat<kVfMin, kRR>);
      case OPCODE_ABS: return un(&HVFloatUnary<kVfAbs>);
      case OPCODE_NEG: return un(&HVFloatUnary<kVfNeg>);
      case OPCODE_SQRT: return un(&HVFloatUnary<kVfSqrt>);
      case OPCODE_ROUND:
        switch (i->flags) {
          case ROUND_TO_ZERO: return un(&HVFloatUnary<kVfRoundZ>);
          case ROUND_TO_NEAREST: return un(&HVFloatUnary<kVfRoundN>);
          case ROUND_TO_MINUS_INFINITY: return un(&HVFloatUnary<kVfRoundM>);
          case ROUND_TO_POSITIVE_INFINITY: return un(&HVFloatUnary<kVfRoundP>);
          default: return un(&HVFloatUnary<kVfRoundI>);
        }
      case OPCODE_RECIP: return un(&HVEstimate<kVeRecip>);
      case OPCODE_RSQRT:
        return un(i->src1.value->AllFloatVectorLanesSameValue() ? &HVRsqrte<true>
                                                                : &HVRsqrte<false>);
      case OPCODE_LOG2: return un(&HVEstimate<kVeLog2>);
      case OPCODE_POW2: return un(&HVEstimate<kVePow2>);
      case OPCODE_DOT_PRODUCT_3: return bin(&HVDot<false>);
      case OPCODE_DOT_PRODUCT_4: return bin(&HVDot<true>);
      case OPCODE_MUL_ADD:
      case OPCODE_MUL_SUB: {
        const bool sub = op == OPCODE_MUL_SUB, neg = i->flags & ARITHMETIC_NEGATE_RESULT;
        r.a = VecOperand(i->src1.value, 0);
        r.b = VecOperand(i->src2.value, 1);
        r.e = VecOperand(i->src3.value, 2);
        if (r.a == INT32_MIN || r.b == INT32_MIN || r.e == INT32_MIN) return Fail("vector operand");
        const bool mneg = neg != (Mutation() == 8);
        r.h = sub ? (mneg ? &HVFma<true, true> : &HVFma<true, false>)
                  : (mneg ? &HVFma<false, true> : &HVFma<false, false>);
        r.d = dest();
        Emit(r);
        return true;
      }
      case OPCODE_PACK:
      case OPCODE_UNPACK: {
        const uint32_t flags = i->flags;
        const bool pack = op == OPCODE_PACK;
        r.a = VecOperand(i->src1.value, 0);
        if (pack) r.b = VecOperand(i->src2.value, 1);
        if (r.a == INT32_MIN || (pack && r.b == INT32_MIN)) return Fail("vector operand");
        r.imm = flags;
#define PU(T) (pack ? &HPack<hir::T> : &HUnpack<hir::T>)
        switch (flags & PACK_TYPE_MODE) {
          case PACK_TYPE_D3DCOLOR: r.h = PU(PACK_TYPE_D3DCOLOR); break;
          case PACK_TYPE_FLOAT16_2: r.h = PU(PACK_TYPE_FLOAT16_2); break;
          case PACK_TYPE_FLOAT16_4: r.h = PU(PACK_TYPE_FLOAT16_4); break;
          case PACK_TYPE_SHORT_2: r.h = PU(PACK_TYPE_SHORT_2); break;
          case PACK_TYPE_SHORT_4: r.h = PU(PACK_TYPE_SHORT_4); break;
          case PACK_TYPE_UINT_2101010: r.h = PU(PACK_TYPE_UINT_2101010); break;
          case PACK_TYPE_ULONG_4202020: r.h = PU(PACK_TYPE_ULONG_4202020); break;
          case PACK_TYPE_8_IN_16: r.h = PU(PACK_TYPE_8_IN_16); break;
          case PACK_TYPE_16_IN_32: r.h = PU(PACK_TYPE_16_IN_32); break;
          default: return Fail("pack type");
        }
#undef PU
        r.d = dest();
        Emit(r);
        return true;
      }
      default:
        return Fail(GetOpcodeName(i->opcode));
    }
#undef VI
  }

  bool LowerInstr(size_t k) {
    if (skip_[k]) return true;
    Instr* i = list_[k];
    const Opcode op = i->opcode->num;
    Rec r{};
    r.e = INT32_MIN;
    if (IsVectorInstr(i)) return LowerVector(k, i, r);
    auto dest_off = [&]() { return Dest(i->dest).off; };
    auto un = [&](Handler h) {
      if (!h) return Fail(GetOpcodeName(i->opcode));
      Loc s = Src(i->src1.value);
      if (s.k == kImm) {
        const int32_t tmp = kFirstValueSlot - int32_t(max_slots_ + 8) * kSlotSize;
        Handler mov = PICK_T(HMov, i->src1.value->type, kIR);
        Emit({.h = mov, .d = tmp, .imm = s.imm});
        s = {kSlot, tmp};
      }
      r.h = h;
      r.a = s.off;
      r.d = dest_off();
      Emit(r);
      return true;
    };
    auto bin = [&](auto picker) {
      int kind;
      if (!Bin2(i->src1.value, i->src2.value, &r, &kind)) return false;
      Handler h = picker(i->dest->type, kind);
      if (i->flags & ARITHMETIC_SINGLE_RANGE) {
        if (i->dest->type != FLOAT64_TYPE) return Fail("single range type");
        const int fop = op == OPCODE_ADD ? kFAdd : op == OPCODE_SUB ? kFSub
                      : op == OPCODE_MUL ? kFMul : op == OPCODE_DIV ? kFDiv : -1;
        if (fop < 0) return Fail("single range op");
#define SRK(OPV) (kind == kRR ? &HFBinSR<OPV, kRR> : kind == kRI ? &HFBinSR<OPV, kRI> : &HFBinSR<OPV, kIR>)
        h = fop == kFAdd ? SRK(kFAdd) : fop == kFSub ? SRK(kFSub) : fop == kFMul ? SRK(kFMul) : SRK(kFDiv);
#undef SRK
      }
      if (!h) return Fail(GetOpcodeName(i->opcode));
      r.h = h;
      r.d = dest_off();
      Emit(r);
      return true;
    };
    const TypeName t = i->dest ? i->dest->type : INT8_TYPE;
    const bool fp = t == FLOAT32_TYPE || t == FLOAT64_TYPE;

    switch (op) {
      case OPCODE_CONTEXT_BARRIER:
      case OPCODE_SOURCE_OFFSET:
      case OPCODE_COMMENT:
      case OPCODE_NOP:
        return true;
      case OPCODE_LOAD_CONTEXT: {
        r.h = PICK_T(HMov, t, kRR);
        if (!r.h) return Fail("load_context vector");
        r.a = int32_t(i->src1.offset);
        r.d = dest_off();
        Emit(r);
        return true;
      }
      case OPCODE_STORE_CONTEXT: {
        Value* v = i->src2.value;
        Loc s = Src(v);
        r.h = s.k == kImm ? PICK_T(HMov, v->type, kIR) : PICK_T(HMov, v->type, kRR);
        if (!r.h) return Fail("store_context vector");
        r.d = int32_t(i->src1.offset);
        r.a = s.k == kImm ? 0 : s.off;
        r.imm = s.imm;
        if (s.k == kNoLoc) return Fail("store of value without location");
        if (s.k == kCtx && s.off == int32_t(offsetof(ppc::PPCContext, xer_so)) &&
            GetTypeSize(v->type) == 1 && !recs_.empty() && last_cmp_.rec == recs_.size() - 1 &&
            (r.d & 3) == 3 && recs_.back().d >= 0 && (recs_.back().d >> 2) == (r.d >> 2) &&
            !(NoFuse() & 2)) {
          bool quiet = true;
          for (size_t j = last_cmp_.pos + 1; j < k; ++j) {
            const Instr* x = list_[j];
            if (x == v->def) continue;
            const Opcode xo = x->opcode->num;
            if (IsFence(xo) ||
                ((xo == OPCODE_LOAD_CONTEXT || xo == OPCODE_STORE_CONTEXT) &&
                 (CtxRange(x).Overlaps({uint64_t(r.d), uint64_t(r.d) + 1}) ||
                  CtxRange(x).Overlaps({uint64_t(s.off), uint64_t(s.off) + 1})))) {
              quiet = false;
            }
          }
          if (quiet) {
            recs_.back().h = PickCmp<true>(last_cmp_.op, last_cmp_.type, last_cmp_.kind);
            recs_.back().e = r.d - (Mutation() == 15 ? 3 : 0);
            return true;
          }
        }
        if (GetTypeSize(v->type) == 8 && v->type == INT64_TYPE && !recs_.empty() &&
            recs_.size() > block_start_[cur_block_] && !(NoFuse() & 16)) {
          Rec& p = recs_.back();
          const bool prr = p.h == reinterpret_cast<Handler>(&HMov<uint64_t, kRR>);
          const bool pir = p.h == reinterpret_cast<Handler>(&HMov<uint64_t, kIR>);
          if (prr || pir) {
            const bool cir = s.k == kImm;
            const bool sw = Mutation() == 18;
            p.h = prr ? (cir ? (sw ? &HMov2Swapped<kRR, kIR> : &HMov2<kRR, kIR>)
                             : (sw ? &HMov2Swapped<kRR, kRR> : &HMov2<kRR, kRR>))
                      : (cir ? (sw ? &HMov2Swapped<kIR, kIR> : &HMov2<kIR, kIR>)
                             : (sw ? &HMov2Swapped<kIR, kRR> : &HMov2<kIR, kRR>));
            p.b = r.d;
            p.e = cir ? INT32_MIN : r.a;
#if INTERP_REC32
            if (cir && pir) {
              p.a = int32_t(r.imm);
              p.e = int32_t(r.imm >> 32);
            } else if (cir) {
              p.imm = r.imm;
            }
#else
            p.aux = cir ? r.imm : 0;
#endif
            return true;
          }
        }
        if (std::getenv("INTERP_MOVES") && s.k == kCtx && s.off == int32_t(offsetof(ppc::PPCContext, xer_so)) && !recs_.empty()) {
          Dl_info info{};
          dladdr(reinterpret_cast<void*>(recs_.back().h), &info);
          std::lock_guard<std::mutex> lock(stats_mutex);
          ++move_sources[std::string("so after ") + (info.dli_sname ? info.dli_sname : "?") +
                         " d=" + std::to_string(recs_.back().d) + " cmp=" +
                         std::to_string(last_cmp_.rec == recs_.size() - 1)];
        }
        if (std::getenv("INTERP_MOVES") && GetTypeSize(v->type) == 1 && s.k != kImm) {
          const char* what = v->def ? GetOpcodeName(v->def->opcode) : "arg";
          std::lock_guard<std::mutex> lock(stats_mutex);
          ++move_sources[std::string(what) + (s.k == kCtx ? " ctx " : " slot ") +
                         std::to_string(s.k == kCtx ? s.off : 0) + " -> " + std::to_string(r.d)];
        }
        Emit(r);
        return true;
      }
      case OPCODE_ASSIGN:
        return un(PICK_T(HMov, t, kRR));
      case OPCODE_TRUNCATE:
        return un(PICK_T(HMov, t, kRR));
      case OPCODE_ZERO_EXTEND:
        return un(PickExt(false, t, i->src1.value->type));
      case OPCODE_SIGN_EXTEND:
        return un(PickExt(true, t, i->src1.value->type));
      case OPCODE_CAST: {
        const TypeName s = i->src1.value->type;
        Handler h = nullptr;
        if (t == FLOAT64_TYPE && s == INT64_TYPE) h = &HCast<double, uint64_t>;
        if (t == INT64_TYPE && s == FLOAT64_TYPE) h = &HCast<uint64_t, double>;
        if (t == FLOAT32_TYPE && s == INT32_TYPE) h = &HCast<float, uint32_t>;
        if (t == INT32_TYPE && s == FLOAT32_TYPE) h = &HCast<uint32_t, float>;
        return un(h);
      }
      case OPCODE_CONVERT: {
        const TypeName s = i->src1.value->type;
        const bool rtz = i->flags == ROUND_TO_ZERO;
        Handler h = nullptr;
        if (t == INT32_TYPE && s == FLOAT64_TYPE) h = rtz ? &HCvtFI<uint32_t, double, true> : &HCvtFI<uint32_t, double, false>;
        if (t == INT64_TYPE && s == FLOAT64_TYPE) h = rtz ? &HCvtFI<uint64_t, double, true> : &HCvtFI<uint64_t, double, false>;
        if (t == INT32_TYPE && s == FLOAT32_TYPE) h = rtz ? &HCvtFI<uint32_t, float, true> : &HCvtFI<uint32_t, float, false>;
        if (t == FLOAT64_TYPE && s == INT64_TYPE) h = &HCvtIF<double, uint64_t>;
        if (t == FLOAT32_TYPE && s == INT32_TYPE) h = &HCvtIF<float, uint32_t>;
        if (t == FLOAT32_TYPE && s == FLOAT64_TYPE) h = &HCvtFF<float, double>;
        if (t == FLOAT64_TYPE && s == FLOAT32_TYPE) h = &HCvtFF<double, float>;
        return un(h);
      }
      case OPCODE_TO_SINGLE:
        return un((i->flags & TO_SINGLE_KEEP_NAN) ? &HToSingleKeepNan<> : &HToSingle);
      case OPCODE_UNPACK_SINGLE:
        return un(&HUnpackSingle<>);
      case OPCODE_PACK_SINGLE:
        return un(&HPackSingle<>);
      case OPCODE_IS_NAN:
        return un(PICK_F(HIsNan, i->src1.value->type));
      case OPCODE_SQRT:
        return un(PICK_F(HSqrt, t));
      case OPCODE_ABS:
        return un(fp ? PICK_F(HAbs, t) : nullptr);
      case OPCODE_NEG:
        return un(PICK_T(HNeg, t));
      case OPCODE_NOT:
        return un(PICK_I(HNot, t));
      case OPCODE_BYTE_SWAP:
        return un(PICK_I(HByteSwap, t));
      case OPCODE_CNTLZ:
        return un(PICK_I(HCntlz, i->src1.value->type));
      case OPCODE_ADD:
      case OPCODE_SUB:
        if (auto cy = carry_.find(k); cy != carry_.end()) {
          Loc a = Src(i->src1.value);
          if (a.k != kCtx && a.k != kSlot) return Fail("carry operand");
          r.a = a.off;
          r.imm = ConstBits(i->src2.value);
          r.e = cy->second.first;
          r.b = int32_t(Mutation() == 21 ? 0u : cy->second.second);
          r.d = dest_off();
          r.h = op == OPCODE_ADD ? &HAddCa<false> : &HAddCa<true>;
          if (op == OPCODE_SUB && r.imm == 1 && uint32_t(r.b) == 0xFFFFFFFFu && !(NoFuse() & 262144)) {
            r.h = Mutation() == 137 ? &HAddCaDec<true> : &HAddCaDec<false>;
          }
          Emit(r);
          return true;
        }
        if (op == OPCODE_ADD) return fp ? bin(PickBinFloat<kFAdd>) : bin(PickBinInt<kAdd>);
        if (Mutation() == 1 && t == INT64_TYPE) return bin(PickBinInt<kAdd>);
        return fp ? bin(PickBinFloat<kFSub>) : bin(PickBinInt<kSub>);
      case OPCODE_MUL:
        if (i->flags & ARITHMETIC_NEGATE_RESULT) return Fail("mul negate");
        return fp ? bin(PickBinFloat<kFMul>) : bin(PickBinInt<kMul>);
      case OPCODE_DIV:
        if (fp) return bin(PickBinFloat<kFDiv>);
        return (i->flags & ARITHMETIC_UNSIGNED) ? bin(PickBinInt<kDivU>) : bin(PickBinInt<kDivS>);
      case OPCODE_MUL_HI:
        return (i->flags & ARITHMETIC_UNSIGNED) ? bin(PickBinInt<kMulHiU>) : bin(PickBinInt<kMulHiS>);
      case OPCODE_MAX:
        return fp ? bin(PickBinFloat<kFMax>) : bin(PickBinInt<kMaxS>);
      case OPCODE_MIN:
        return fp ? bin(PickBinFloat<kFMin>) : bin(PickBinInt<kMinS>);
      case OPCODE_SINGLE_RANGE_QUIRK: {
        Value* ops[3] = {i->src1.value, i->src2.value, i->src3.value};
        int32_t offs[3];
        for (int n = 0; n < 3; ++n) {
          Loc l = Src(ops[n]);
          if (l.k == kImm) {
            const int32_t tmp = kFirstValueSlot - int32_t(max_slots_ + 10 + n) * kSlotSize;
            Emit({.h = &HMov<uint64_t, kIR>, .d = tmp, .imm = l.imm});
            l = {kSlot, tmp};
          }
          offs[n] = l.off;
        }
        r.h = &HSingleRangeQuirk;
        r.a = offs[0], r.b = offs[1], r.e = offs[2];
        r.d = dest_off();
        Emit(r);
        return true;
      }
      case OPCODE_STORE_LOCAL: {
        Value* v = i->src2.value;
        Loc s = Src(v);
        if (s.k == kNoLoc) return Fail("store_local operand");
        r.h = s.k == kImm ? PICK_T(HMov, v->type, kIR) : PICK_T(HMov, v->type, kRR);
        if (!r.h) return Fail("store_local vector");
        r.d = LocalSlot(i->src1.value);
        r.a = s.k == kImm ? 0 : s.off;
        r.imm = s.imm;
        Emit(r);
        return true;
      }
      case OPCODE_LOAD_LOCAL: {
        r.h = PICK_T(HMov, t, kRR);
        if (!r.h) return Fail("load_local vector");
        r.a = LocalSlot(i->src1.value);
        r.d = dest_off();
        Emit(r);
        return true;
      }
      case OPCODE_AND:
        return bin(PickBinInt<kAnd>);
      case OPCODE_AND_NOT:
        return bin(PickBinInt<kAndNot>);
      case OPCODE_OR:
        return bin(PickBinInt<kOr>);
      case OPCODE_XOR:
        return bin(PickBinInt<kXor>);
      case OPCODE_SHL:
        return bin(PickShift<kShl>);
      case OPCODE_SHR:
        return bin(PickShift<kShr>);
      case OPCODE_SHA:
        if (auto se = sha_ext_.find(k); se != sha_ext_.end()) {
          Loc a = Src(i->src1.value);
          if (a.k != kCtx && a.k != kSlot) return Fail("sha operand");
          r.a = a.off;
          r.b = int32_t(ConstBits(i->src2.value));
          r.e = se->second.ca;
          r.imm = se->second.mask;
          r.d = Dest(se->second.ext->dest).off;
          r.h = se->second.ca == INT32_MIN ? &HShaExt<false>
                : Mutation() == 131                ? &HShaExt<true, true>
                                                   : &HShaExt<true>;
          Emit(r);
          return true;
        }
        if (Mutation() == 3) return bin(PickShift<kShr>);
        return bin(PickShift<kSha>);
      case OPCODE_ROTATE_LEFT:
        return bin(PickShift<kRotl>);
      case OPCODE_MUL_ADD:
      case OPCODE_MUL_SUB: {
        if (!fp || ((i->flags & ARITHMETIC_SINGLE_RANGE) && t != FLOAT64_TYPE))
          return Fail("fused multiply single range");
        const bool neg = i->flags & ARITHMETIC_NEGATE_RESULT;
        const bool sr = i->flags & ARITHMETIC_SINGLE_RANGE;
        Loc a = {kSlot, ScalarOperand(i->src1.value, 0)};
        Loc b = {kSlot, ScalarOperand(i->src2.value, 1)};
        Loc e = {kSlot, ScalarOperand(i->src3.value, 2)};
        if (a.off == INT32_MIN || b.off == INT32_MIN || e.off == INT32_MIN) return Fail("fma operand");
        const bool sub = op == OPCODE_MUL_SUB;
#define FMA(T, SR) (sub ? (neg ? &HFma<T, true, true, SR> : &HFma<T, true, false, SR>) \
                        : (neg ? &HFma<T, false, true, SR> : &HFma<T, false, false, SR>))
        r.h = t == FLOAT64_TYPE ? (sr ? FMA(double, true) : FMA(double, false)) : FMA(float, false);
#undef FMA
        r.a = a.off, r.b = b.off, r.e = e.off;
        r.d = dest_off();
        Emit(r);
        return true;
      }
      case OPCODE_COMPARE_EQ: case OPCODE_COMPARE_NE: case OPCODE_COMPARE_SLT:
      case OPCODE_COMPARE_SLE: case OPCODE_COMPARE_SGT: case OPCODE_COMPARE_SGE:
      case OPCODE_COMPARE_ULT: case OPCODE_COMPARE_ULE: case OPCODE_COMPARE_UGT:
      case OPCODE_COMPARE_UGE: {
        auto g = cr_group_.find(k);
        int kind;
        auto nc = not_cmp_.find(k);
        Value* o1 = i->src1.value;
        Value* o2 = i->src2.value;
        if (nc != not_cmp_.end()) (nc->second.first == 1 ? o1 : o2) = nc->second.second;
        if (!Bin2(o1, o2, &r, &kind)) return false;
        if (nc != not_cmp_.end()) {
          const int which = Mutation() == 20 ? 0 : nc->second.first;
          r.h = PickCmpNot(op, i->src1.value->type, kind, which);
          if (!r.h) return Fail("compare of a NOT");
          r.d = dest_off();
          Emit(r);
          return true;
        }
        if (g != cr_group_.end()) {
          const bool uns = g->second.is_unsigned != (Mutation() == 2);
          r.h = uns ? PickCr<true>(i->src1.value->type, kind)
                    : PickCr<false>(i->src1.value->type, kind);
          if (!r.h) return Fail("cr field type");
          r.d = g->second.base;
          r.e = g->second.so_offset;
#if defined(INTERP_MUTATION_TESTS)
          if (Mutation() == 128) r.e = INT32_MIN;
#endif
          Emit(r);
          return true;
        }
        r.h = PickCmp(op, i->src1.value->type, kind);
        if (!r.h) return Fail("compare type");
        r.d = dest_off();
        Emit(r);
        last_cmp_ = {recs_.size() - 1, k, op, i->src1.value->type, kind};
        return true;
      }
      case OPCODE_SELECT: {
        Loc cnd = Src(i->src1.value), a = Src(i->src2.value), b = Src(i->src3.value);
        if (cnd.k == kImm || cnd.k == kNoLoc) return Fail("select constant condition");
        r.a = cnd.off;
        r.b = a.k == kImm ? INT32_MIN : a.off;
        r.imm = a.imm;
        r.e = b.k == kImm ? INT32_MIN : b.off;
        const TypeName ct = i->src1.value->type;
#define SEL(T)                                                          \
  (ct == INT8_TYPE ? &HSelect<T, uint8_t> : ct == INT32_TYPE ? &HSelect<T, uint32_t> \
                                                              : &HSelect<T, uint64_t>)
        switch (t) {
          case INT8_TYPE: r.h = SEL(uint8_t); break;
          case INT16_TYPE: r.h = SEL(uint16_t); break;
          case INT32_TYPE: r.h = SEL(uint32_t); break;
          case INT64_TYPE: r.h = SEL(uint64_t); break;
          case FLOAT32_TYPE: r.h = SEL(float); break;
          case FLOAT64_TYPE: r.h = SEL(double); break;
          default: return Fail("select vector");
        }
#undef SEL
        r.d = dest_off();
        if (r.b == INT32_MIN || r.e == INT32_MIN) {
          EmitPair(r, b.imm);
        } else {
          Emit(r);
        }
        return true;
      }
      case OPCODE_ADD_CARRY: {
        int kind;
        if (!Bin2(i->src1.value, i->src2.value, &r, &kind)) return false;
        Loc cl = Src(i->src3.value);
        const bool force_zero = Mutation() == 5;
        r.e = force_zero || cl.k == kImm ? INT32_MIN : cl.off;
        const uint64_t carry = force_zero ? 0 : (cl.imm & 1);
#if INTERP_REC32
        if (r.e == INT32_MIN) r.e += int32_t(carry);
#else
        r.aux = carry;
#endif
#define AC(T) (kind == kRR ? &HAddCarry<T, kRR> : kind == kRI ? &HAddCarry<T, kRI> : &HAddCarry<T, kIR>)
        switch (t) {
          case INT8_TYPE: r.h = AC(uint8_t); break;
          case INT16_TYPE: r.h = AC(uint16_t); break;
          case INT32_TYPE: r.h = AC(uint32_t); break;
          case INT64_TYPE: r.h = AC(uint64_t); break;
          default: return Fail("add_carry type");
        }
#undef AC
        r.d = dest_off();
        Emit(r);
        return true;
      }
      case OPCODE_LOAD:
      case OPCODE_LOAD_OFFSET: {
        const bool swap = i->flags & LOAD_STORE_BYTE_SWAP;
        int off_kind = kNoOff;
        r.a = AddrOperand(i->src1.value);
        if (auto aa = addr_add_.find(k); aa != addr_add_.end()) {
          off_kind = AddAddress(aa->second, r);
          if (off_kind < 0) return Fail("address operand");
        } else if (op == OPCODE_LOAD_OFFSET) {
          Loc o = Src(i->src2.value);
          if (o.k == kImm) {
            off_kind = kImmOff;
            r.SetImmediate32(uint32_t(o.imm));
          } else {
            off_kind = kRegOff;
            r.b = o.off;
          }
        }
        auto ext = load_ext_.find(k);
        if (ext != load_ext_.end()) {
          Instr* x = ext->second;
          const bool sign = x->opcode->num == OPCODE_SIGN_EXTEND && Mutation() != 4;
          const TypeName to = x->dest->type;
          r.h = PickLoadX(t, to, swap, off_kind, sign);
          if (!r.h) return Fail("extended load type");
          r.d = Dest(x->dest).off;
          Emit(r);
          return true;
        }
        r.h = PickLoad(t, swap, off_kind);
        if (!r.h) return Fail("vector load");
        r.d = dest_off();
        Emit(r);
        return true;
      }
      case OPCODE_STORE:
      case OPCODE_STORE_OFFSET: {
        const bool swap = i->flags & LOAD_STORE_BYTE_SWAP;
        const bool offs = op == OPCODE_STORE_OFFSET;
        Value* v = offs ? i->src3.value : i->src2.value;
        if (auto es = elem_store_.find(k); es != elem_store_.end()) {
          int mode = AddrOperands(es->second.addr, r);
          if (mode < 0) return Fail("address operand");
          mode = EaKind(mode);
          r.e = VecOperand(es->second.vec, 2);
          if (r.e == INT32_MIN) return Fail("vector operand");
          if (Mutation() == 23) r.e += int32_t(GetTypeSize(v->type));
          const bool fold = es->second.fold;
#define SA(T, S, F) (mode == kEaReg ? &HStoreElem<T, S, F, kEaReg>             \
                     : mode == kEaRegReg ? &HStoreElem<T, S, F, kEaRegReg>       \
                     : mode == kEaRegImm ? &HStoreElem<T, S, F, kEaRegImm>       \
                     : mode == kEaRegRegMut ? &HStoreElem<T, S, F, kEaRegRegMut> \
                                            : &HStoreElem<T, S, F, kEaRegImmMut>)
#define SE(T) (swap ? (fold ? SA(T, true, true) : SA(T, true, false)) \
                    : (fold ? SA(T, false, true) : SA(T, false, false)))
          r.h = v->type == INT8_TYPE ? SE(uint8_t) : v->type == INT16_TYPE ? SE(uint16_t) : SE(uint32_t);
#undef SE
#undef SA
          Emit(r);
          return true;
        }
        int off_kind = kNoOff;
        r.a = AddrOperand(i->src1.value);
        if (auto aa = addr_add_.find(k); aa != addr_add_.end()) {
          off_kind = AddAddress(aa->second, r);
          if (off_kind < 0) return Fail("address operand");
        } else if (offs) {
          Loc o = Src(i->src2.value);
          if (o.k == kImm) {
            off_kind = kImmOff;
            r.SetImmediate32(uint32_t(o.imm));
          } else {
            off_kind = kRegOff;
            r.b = o.off;
          }
        }
        Loc vl = Src(v);
        const bool vimm = vl.k == kImm;
        if (vimm) {
          r.imm = vl.imm;
        } else {
          r.e = vl.off;
        }
        r.h = PickStore(v->type, swap, off_kind, vimm);
        if (!r.h) return Fail("vector store");
        Emit(r);
        return true;
      }
      case OPCODE_RESERVED_LOAD: {
        uint64_t addr = 0;
        r.a = Off1(i->src1.value, &addr);
        r.SetImmediate32(uint32_t(addr));
        r.h = t == INT64_TYPE ? &HReservedLoad<uint64_t> : &HReservedLoad<uint32_t>;
        r.d = dest_off();
        Emit(r);
        return true;
      }
      case OPCODE_RESERVED_STORE: {
        uint64_t addr = 0;
        r.a = Off1(i->src1.value, &addr);
        r.SetImmediate32(uint32_t(addr));
        r.e = Off1(i->src2.value, &r.imm);
        r.h = i->src2.value->type == INT64_TYPE ? &HReservedStore<uint64_t>
                                                : &HReservedStore<uint32_t>;
        r.d = dest_off();
        Emit(r);
        return true;
      }
      case OPCODE_MEMORY_BARRIER:
      case OPCODE_LOAD_BARRIER:
        r.h = &HFence;
        Emit(r);
        return true;
      case OPCODE_CACHE_CONTROL:
        return true;
      case OPCODE_DELAY_EXECUTION:
        if (!recs_.empty() && recs_.back().h == &HSpinHint) return true;
        r.h = &HSpinHint;
        Emit(r);
        return true;
      case OPCODE_MEMSET:
        if (!i->src2.value->IsConstant() || !i->src3.value->IsConstant()) return Fail("memset form");
        r.a = AddrOperand(i->src1.value);
        r.SetImmediate32(ConstBits(i->src2.value) & 0xFF);
        r.imm = ConstBits(i->src3.value);
        r.h = &HMemset;
        Emit(r);
        return true;
      case OPCODE_LOAD_CLOCK:
        r.h = &HLoadClock;
        r.d = dest_off();
        Emit(r);
        return true;
      case OPCODE_TRAP:
      case OPCODE_DEBUG_BREAK:
        r.imm = op == OPCODE_TRAP ? i->flags : 0;
        r.h = &HTrap<uint8_t>;
        Emit(r);
        return true;
      case OPCODE_TRAP_TRUE:
      case OPCODE_DEBUG_BREAK_TRUE: {
        Loc s = Src(i->src1.value);
        if (s.k != kCtx && s.k != kSlot) return Fail("trap condition");
        r.e = s.off;
        r.imm = op == OPCODE_TRAP_TRUE ? i->flags : 0;
        const TypeName ct = i->src1.value->type;
        r.h = ct == INT8_TYPE ? &HTrap<uint8_t> : ct == INT16_TYPE ? &HTrap<uint16_t>
            : ct == INT32_TYPE ? &HTrap<uint32_t> : &HTrap<uint64_t>;
        Emit(r);
        return true;
      }
      case OPCODE_LOAD_MMIO:
        r.imm = i->src1.offset;
        r.a = int32_t(i->src2.offset);
        r.h = &HLoadMmio;
        r.d = dest_off();
        Emit(r);
        return true;
      case OPCODE_STORE_MMIO: {
        r.imm = i->src1.offset;
        r.a = int32_t(i->src2.offset);
        Loc v = Src(i->src3.value);
        if (v.k == kImm) {
          r.e = INT32_MIN;
          r.b = int32_t(uint32_t(v.imm));
        } else {
          r.e = v.off;
        }
        r.h = &HStoreMmio;
        Emit(r);
        return true;
      }
      case OPCODE_SET_ROUNDING_MODE:
        r.a = Off1(i->src1.value, &r.imm);
        r.h = &HSetRoundingMode;
        Emit(r);
        return true;
      case OPCODE_SET_NJM:
        r.a = Off1(i->src1.value, &r.imm);
        r.h = &HSetNjm;
        Emit(r);
        return true;
      case OPCODE_CLEAR_FP_EXCEPTIONS:
        r.h = &HClearFpExceptions;
        Emit(r);
        return true;
      case OPCODE_LOAD_FP_EXCEPTIONS:
        r.h = &HLoadFpExceptions;
        r.d = dest_off();
        Emit(r);
        return true;
      case OPCODE_RSQRT:
        if (t == FLOAT32_TYPE) return un(&HRsqrtF32);
        if (t == FLOAT64_TYPE) return un(&HFrsqrte);
        return Fail("rsqrt");
      case OPCODE_RECIP:
        if (t == FLOAT32_TYPE) return un(&HRecipF32);
        if (t == FLOAT64_TYPE) return un(&HFres);
        return Fail("recip");
      case OPCODE_CHECK_PREEMPT:
        if (cur_block_ == builder_->first_block() && !entry_targeted_ && !(NoFuse() & 4)) return true;
        r.h = &HPreempt<>;
        for (size_t j = k; j-- > 0;) {
          if (list_[j]->opcode->num == OPCODE_SOURCE_OFFSET) {
            r.imm = uint32_t(list_[j]->src1.offset);
            break;
          }
        }
        Emit(r);
        return true;
      case OPCODE_BRANCH:
        r.h = &HBr;
        fixups_.push_back({recs_.size(), i->src1.label});
        Emit(r);
        return true;
      case OPCODE_BRANCH_TRUE:
      case OPCODE_BRANCH_FALSE: {
        const bool when = op == OPCODE_BRANCH_TRUE;
        auto f = fused_cmp_.find(k);
        const bool fused_when = Mutation() == 6 ? !when : when;
        if (f != fused_cmp_.end()) {
          Instr* cmp = f->second;
          int kind;
          if (!Bin2(cmp->src1.value, cmp->src2.value, &r, &kind)) return false;
          r.h = fused_when ? PickCmpBr<true>(cmp->opcode->num, cmp->src1.value->type, kind)
                           : PickCmpBr<false>(cmp->opcode->num, cmp->src1.value->type, kind);
          if (!r.h) return Fail("compare branch type");
        } else {
          Loc s = Src(i->src1.value);
          if (s.k == kImm || s.k == kNoLoc) return Fail("branch on constant");
          r.a = s.off;
          switch (i->src1.value->type) {
            case INT8_TYPE: r.h = when ? &HBrIf<uint8_t, true> : &HBrIf<uint8_t, false>; break;
            case INT16_TYPE: r.h = when ? &HBrIf<uint16_t, true> : &HBrIf<uint16_t, false>; break;
            case INT32_TYPE: r.h = when ? &HBrIf<uint32_t, true> : &HBrIf<uint32_t, false>; break;
            case INT64_TYPE: r.h = when ? &HBrIf<uint64_t, true> : &HBrIf<uint64_t, false>; break;
            default: return Fail("branch on float");
          }
        }
        fixups_.push_back({recs_.size(), i->src2.label});
        Emit(r);
        return true;
      }
      case OPCODE_RETURN:
        r.h = &HReturn;
        Emit(r);
        return true;
      case OPCODE_RETURN_TRUE: {
        Loc s = Src(i->src1.value);
        if (s.k != kCtx && s.k != kSlot) return Fail("return_true operand");
        r.a = s.off;
        r.h = i->src1.value->type == INT8_TYPE ? &HReturnIf<uint8_t>
              : i->src1.value->type == INT32_TYPE ? &HReturnIf<uint32_t>
                                                  : &HReturnIf<uint64_t>;
        Emit(r);
        return true;
      }
      case OPCODE_SET_RETURN_ADDRESS:
        if (i->src1.value->IsConstant() && k + 1 < list_.size() && !(NoFuse() & 1)) {
          const uint32_t ret = uint32_t(ConstBits(i->src1.value));
          size_t n = k + 1;
          const Instr* st = list_[n];
          const bool lr = st->opcode->num == OPCODE_STORE_CONTEXT && !skip_[n] &&
                          st->src1.offset == offsetof(ppc::PPCContext, lr) &&
                          st->src2.value->IsConstant() && ConstBits(st->src2.value) == ret &&
                          n + 1 < list_.size();
          if (lr) ++n;
          const Instr* call = list_[n];
          const Opcode cop = call->opcode->num;
          if ((cop == OPCODE_CALL || cop == OPCODE_CALL_INDIRECT) && !(call->flags & CALL_TAIL)) {
            pending_ret_ = ret + (Mutation() == 14 ? 4 : 0);
            pending_lr_ = lr ? int32_t(offsetof(ppc::PPCContext, lr)) : INT32_MIN;
            has_pending_ret_ = true;
            if (lr) skip_[k + 1] = true;
            return true;
          }
        }
        r.a = Off1(i->src1.value, &r.imm);
        r.h = &HSetCallReturn;
        Emit(r);
        return true;
      case OPCODE_CALL: {
        const bool tail = i->flags & CALL_TAIL;
        r.h = tail ? &HCall<true> : &HCall<false>;
        if (!tail && has_pending_ret_) {
          r.h = pending_lr_ != INT32_MIN ? &HCallRet<true> : &HCallRet<false>;
          r.d = int32_t(pending_ret_);
          r.e = pending_lr_;
          has_pending_ret_ = false;
        }
        r.imm = reinterpret_cast<uint64_t>(SavesAt(k));
        r.SetCallee(reinterpret_cast<uint64_t>(i->src1.symbol));
        if (Handler h = InlineSaveRestore(r.h, static_cast<const Function*>(i->src1.symbol))) {
          r.h = h;
        }
        Emit(r);
        return true;
      }
      case OPCODE_CALL_TRUE: {
        const bool tail = i->flags & CALL_TAIL;
        Loc s = Src(i->src1.value);
        if (s.k != kCtx && s.k != kSlot) return Fail("call_true operand");
        r.e = s.off;
        r.h = tail ? &HCallIf<uint8_t, true> : &HCallIf<uint8_t, false>;
        if (i->src1.value->type != INT8_TYPE) return Fail("call_true type");
        r.imm = reinterpret_cast<uint64_t>(SavesAt(k));
        r.SetCallee(reinterpret_cast<uint64_t>(i->src2.symbol));
        Emit(r);
        return true;
      }
      case OPCODE_CALL_INDIRECT:
      case OPCODE_CALL_INDIRECT_TRUE: {
        const bool tail = i->flags & CALL_TAIL;
        const bool pret = i->flags & CALL_POSSIBLE_RETURN;
        const bool cond = op == OPCODE_CALL_INDIRECT_TRUE;
        Value* target = cond ? i->src2.value : i->src1.value;
        if (cond) {
          Loc s = Src(i->src1.value);
          if ((s.k != kCtx && s.k != kSlot) || i->src1.value->type != INT8_TYPE)
            return Fail("call_indirect_true operand");
          r.e = s.off;
        }
        uint64_t address = 0;
        r.a = Off1(target, &address);
#define CI(T, P, C) &HCallIndirect<T, P, C>
        r.h = tail ? (pret ? (cond ? CI(true, true, true) : CI(true, true, false))
                           : (cond ? CI(true, false, true) : CI(true, false, false)))
                   : (pret ? (cond ? CI(false, true, true) : CI(false, true, false))
                           : (cond ? CI(false, false, true) : CI(false, false, false)));
#undef CI
        if (tail && pret && !cond && r.a != INT32_MIN) r.h = &HReturnReg;
        if (!tail && !cond && has_pending_ret_) {
          const bool lr = pending_lr_ != INT32_MIN;
          r.h = pret ? (lr ? &HCallIndirectRet<true, true> : &HCallIndirectRet<true, false>)
                     : (lr ? &HCallIndirectRet<false, true> : &HCallIndirectRet<false, false>);
          r.d = int32_t(pending_ret_);
          r.b = pending_lr_;
          has_pending_ret_ = false;
        }
        r.imm = reinterpret_cast<uint64_t>(SavesAt(k));
        if (r.a == INT32_MIN) {
          (cond ? r.b : r.e) = int32_t(address);
        }
        Emit(r);
        return true;
      }
      case OPCODE_CALL_EXTERN:
        r.h = &HCallExtern<>;
        r.imm = reinterpret_cast<uint64_t>(SavesAt(k));
        r.SetCallee(reinterpret_cast<uint64_t>(i->src1.symbol));
        Emit(r);
        return true;
      default:
        return Fail(GetOpcodeName(i->opcode));
    }
  }

  struct CrGroup {
    size_t first;
    int32_t base;
    bool is_unsigned;
    int32_t so_offset;
  };

  GuestFunction* fn_;
  HIRBuilder* builder_;
  std::vector<Rec> recs_;
#if INTERP_REC32
  std::vector<std::pair<size_t, RecordPair>> pairs_;
#endif
  std::vector<std::unique_ptr<CallSave>> saves_;
  std::vector<std::pair<size_t, Label*>> fixups_;
  std::unordered_map<Block*, size_t> block_start_;
  const char* unsupported_ = "";
  std::vector<const char*> missing_;
  uint32_t pending_ret_ = 0;
  int32_t pending_lr_ = INT32_MIN;
  bool has_pending_ret_ = false;
  Block* cur_block_ = nullptr;
  struct LastCmp {
    size_t rec = SIZE_MAX, pos = 0;
    Opcode op{};
    TypeName type{};
    int kind = 0;
  } last_cmp_;
  bool entry_targeted_ = false;

  std::vector<Instr*> list_;
  std::unordered_map<const Instr*, size_t> pos_;
  std::vector<bool> skip_;
  std::unordered_map<Value*, Loc> loc_;
  std::unordered_map<Value*, Value*> owner_;
  std::unordered_map<Value*, Loc> loc_hint_;
  std::unordered_map<size_t, CrGroup> cr_group_;
  std::unordered_map<size_t, Instr*> fused_cmp_;
  std::unordered_map<size_t, Instr*> load_ext_;
  struct ShaExt { Instr* ext; int32_t ca; uint32_t mask; size_t ca_at; };
  std::unordered_map<size_t, ShaExt> sha_ext_;
  std::vector<std::pair<size_t, size_t>> folds_;
  std::unordered_set<size_t> no_inline_, no_cr_, no_fold_, no_trunc_, no_fuse_, no_not_;
  std::unordered_map<size_t, std::pair<int32_t, uint32_t>> carry_;
  std::unordered_set<const Instr*> carry_users_, carry_assumed_;
  bool carry_off_ = false;
  std::unordered_set<size_t> no_carry_;
  std::unordered_map<size_t, std::pair<int, Value*>> not_cmp_;
  struct ElemStore {
    Value* vec;
    EaAdd addr;
    bool fold;
  };
  std::unordered_map<size_t, ElemStore> elem_store_;
  std::unordered_map<size_t, EaAdd> aligned_vec_;
  std::unordered_map<size_t, EaAdd> addr_add_;
  std::unordered_map<Value*, size_t> last_use_;
  std::unordered_set<Value*> crosses_;
  std::unordered_map<Value*, int32_t> live_slots_;
  std::unordered_map<Value*, int32_t> locals_;
  std::vector<int32_t> free_slots_;
  uint32_t next_slot_ = 0;
  uint32_t max_slots_ = 0;
};

}

InterpFunction::InterpFunction(Module* module, uint32_t address)
    : GuestFunction(module, address) {}
InterpFunction::~InterpFunction() = default;

static std::mutex where_mutex;
static std::vector<std::pair<const InterpFunction*, std::pair<const Rec*, size_t>>> where_list;

void InterpFunction::Setup(std::vector<Rec> records,
                           std::vector<std::unique_ptr<CallSave>> saves,
                           uint32_t guest_instructions) {
  records_ = std::move(records);
  saves_ = std::move(saves);
  {
    std::lock_guard<std::mutex> lock(where_mutex);
    where_list.push_back({this, {records_.data(), records_.size()}});
  }
  static const uint32_t profile_fn =
      std::getenv("INTERP_PROFILE_FN") ? uint32_t(std::strtoul(std::getenv("INTERP_PROFILE_FN"), nullptr, 16)) : 0;
  if (profile_fn && address() == profile_fn) {
    g_profile_fn_hi = records_.data() + records_.size();
    g_profile_fn_lo = records_.data();
  }
  ready_.store(true, std::memory_order_release);
}

void InterpFunction::Run(uint8_t* c, uint32_t ret) const {
  St<uint32_t>(c, kSlotReturnAddress, ret);
  const Rec* r = records_.data();
  r->h(r, c, g_membase);
}

bool InterpFunction::CallImpl(ThreadState* thread_state, uint32_t return_address) {
  if (!ready()) {
    XELOGE("interp: function {:08X} was not lowered", address());
    return false;
  }
  auto* c = reinterpret_cast<uint8_t*>(thread_state->context());
  uint8_t saved[kSavedFixedSlots];
  std::memcpy(saved, c - kSavedFixedSlots, kSavedFixedSlots);
  const uint64_t host_fpcr = ReadFpcr();
  c[kSlotFpMode] = kFpUnknown;
  St<Function*>(c, kSlotTailTarget, nullptr);
  St<int32_t>(c, kSlotProfileDepth, 0);
  Run(c, return_address);
  if (Function* t = TakeTail(c)) CallTarget(t, c, return_address);
  WriteFpcr(host_fpcr);
  c[kSlotFpMode] = kFpUnknown;
  std::memcpy(c - kSavedFixedSlots, saved, kSavedFixedSlots);
  return true;
}

static void ListFunction(const char* path, GuestFunction* function, HIRBuilder* builder) {
  bool calls = false, clock = false, trap = false;
  for (auto* b = builder->first_block(); b; b = b->next) {
    for (auto* i = b->instr_head; i; i = i->next) {
      const Opcode op = i->opcode->num;
      if ((IsCall(op) || op == OPCODE_CALL_EXTERN) &&
          !((op == OPCODE_CALL_INDIRECT || op == OPCODE_CALL_INDIRECT_TRUE) &&
            (i->flags & CALL_POSSIBLE_RETURN))) {
        calls = true;
      }
      if (op == OPCODE_LOAD_CLOCK) clock = true;
      if (op == OPCODE_TRAP || op == OPCODE_TRAP_TRUE || op == OPCODE_DEBUG_BREAK ||
          op == OPCODE_DEBUG_BREAK_TRUE) trap = true;
    }
  }
  static std::mutex list_mutex;
  std::lock_guard<std::mutex> lock(list_mutex);
  static FILE* f = std::fopen(path, "w");
  if (!f) return;
  std::fprintf(f, "%08X %u %d %d %d\n", function->address(),
               (function->end_address() - function->address()) / 4 + 1, int(calls), int(clock),
               int(trap));
  std::fflush(f);
}

static void SwapThroughStores(HIRBuilder* builder) {
  if (NoFuse() & 8192) return;
  builder->MakeCurrent();
  for (auto* b = builder->first_block(); b; b = b->next) {
    for (Instr* i = b->instr_head; i; i = i->next) {
      const Opcode op = i->opcode->num;
      if ((op != OPCODE_LOAD && op != OPCODE_LOAD_OFFSET) || (i->flags & LOAD_STORE_BYTE_SWAP)) continue;
      Value* v = i->dest;
      if (v->type != INT16_TYPE && v->type != INT32_TYPE && v->type != INT64_TYPE) continue;
      size_t swaps = 0, stores = 0;
      bool ok = true;
      for (auto* u = v->use_head; u && ok; u = u->next) {
        Instr* x = u->instr;
        const Opcode xo = x->opcode->num;
        if (xo == OPCODE_BYTE_SWAP) {
          ++swaps;
        } else if (xo == OPCODE_STORE) {
          ok = x->src2.value == v && x->src1.value != v;
          ++stores;
        } else if (xo == OPCODE_STORE_OFFSET) {
          ok = x->src3.value == v && x->src1.value != v && x->src2.value != v;
          ++stores;
        } else {
          ok = false;
        }
      }
      if (!ok || !swaps || !stores) continue;
      i->flags ^= LOAD_STORE_BYTE_SWAP;
      std::vector<Instr*> dead;
      for (auto* u = v->use_head; u; u = u->next) {
        Instr* x = u->instr;
        if (x->opcode->num == OPCODE_BYTE_SWAP) {
          dead.push_back(x);
        } else if (Mutation() != 130) {
          x->flags ^= LOAD_STORE_BYTE_SWAP;
        }
      }
      for (Instr* x : dead) {
        Value* old = x->dest;
        while (auto* u = old->use_head) {
          Instr* y = u->instr;
          uint32_t n = 0;
          while (n < 3 && y->srcs_use[n] != u) ++n;
          if (n == 3) break;
          y->set_srcN(v, n);
        }
        x->UnlinkAndNOP();
      }
    }
  }
}

class InterpAssembler : public Assembler {
 public:
  explicit InterpAssembler(Backend* backend) : Assembler(backend) {}
  bool Assemble(GuestFunction* function, HIRBuilder* builder,
                uint32_t debug_info_flags,
                std::unique_ptr<FunctionDebugInfo> debug_info) override {
    if (const char* list = std::getenv("INTERP_LIST_FNS")) ListFunction(list, function, builder);
    SwapThroughStores(builder);
    Lowerer lower(function, builder);
    std::vector<Rec> recs;
    std::vector<std::unique_ptr<CallSave>> saves;
    const uint64_t guest =
        (uint64_t(function->end_address()) - function->address()) / 4 + 1;
    const bool ok = lower.Run(&recs, &saves);
    {
      std::lock_guard<std::mutex> lock(stats_mutex);
      ++stats.functions;
      for (const char* m : lower.missing()) ++missing_counts[m];
      if (!lower.missing().empty()) ++stats.partial;
      if (ok) {
        stats.guest_instructions += guest;
        stats.records += recs.size();
      } else {
        ++stats.failed;
        last_unsupported = lower.unsupported();
        ++unsupported_counts[lower.unsupported()];
      }
    }
    if (!ok || lower.max_slots() + 16 > uint32_t((-kFirstValueSlot + 16384 - 4096) / kSlotSize)) {
      recs.clear();
      Rec r{};
      r.h = &HUnsupported;
      r.d = int32_t(function->address());
      r.imm = reinterpret_cast<uint64_t>(ok ? "too many live values" : lower.unsupported());
      recs.push_back(r);
      saves.clear();
#if INTERP_REC32
    } else {
      lower.BindPairs(recs);
#endif
    }
    if (std::getenv("INTERP_DUMP")) {
      for (size_t n = 0; n < recs.size() && n < size_t(std::atoi(std::getenv("INTERP_DUMP"))); ++n) {
        Dl_info info{};
        dladdr(reinterpret_cast<void*>(recs[n].h), &info);
        std::fprintf(stderr, "%4zu %s d=%d a=%d b=%d e=%d imm=%llx\n", n,
                     info.dli_sname ? info.dli_sname : "?", recs[n].d, recs[n].a, recs[n].b,
                     recs[n].e, (unsigned long long)recs[n].imm);
      }
    }
    static_cast<InterpFunction*>(function)->Setup(std::move(recs), std::move(saves),
                                                  uint32_t(guest));
    return true;
  }
};

InterpBackend::InterpBackend() = default;
InterpBackend::~InterpBackend() = default;

bool InterpBackend::Initialize(Processor* processor) {
  if (!Backend::Initialize(processor)) return false;
  g_processor = processor;
  g_membase = processor->memory()->virtual_membase();
  g_remap = xe::memory::allocation_granularity() > 0x1000;
  machine_info_.supports_extended_load_store = true;
  auto& gpr = machine_info_.register_sets[0];
  gpr.id = 0;
  std::strcpy(gpr.name, "x");
  gpr.types = MachineInfo::RegisterSet::INT_TYPES;
  gpr.count = 64;
  auto& vec = machine_info_.register_sets[1];
  vec.id = 1;
  std::strcpy(vec.name, "v");
  vec.types = MachineInfo::RegisterSet::FLOAT_TYPES | MachineInfo::RegisterSet::VEC_TYPES;
  vec.count = 64;
  return true;
}

void InterpBackend::InitializeBackendContext(void* ctx) {
  auto* c = reinterpret_cast<uint8_t*>(ctx);
  std::memset(c + kFirstValueSlot + kSlotSize, 0, size_t(-(kFirstValueSlot + kSlotSize)));
  St<uint32_t>(c, kSlotFpScalarFpcr, 0);
  St<uint32_t>(c, kSlotFpVectorFpcr, 1u << 24);
}

void InterpBackend::SetGuestRoundingMode(void* ctx, unsigned int mode) {
  static constexpr uint32_t kRounding[4] = {0u << 22, 3u << 22, 1u << 22, 2u << 22};
  auto* c = reinterpret_cast<uint8_t*>(ctx);
  St<uint32_t>(c, kSlotFpScalarFpcr, kRounding[mode & 3]);
  c[kSlotFpMode] = kFpUnknown;
  reinterpret_cast<ppc::PPCContext*>(ctx)->fpscr.bits.rn = mode & 3;
}

std::unique_ptr<Assembler> InterpBackend::CreateAssembler() {
  return std::make_unique<InterpAssembler>(this);
}

std::unique_ptr<GuestFunction> InterpBackend::CreateGuestFunction(Module* module,
                                                                  uint32_t address) {
  return std::make_unique<InterpFunction>(module, address);
}

extern "C" void InterpWhere(const void* rec) {
  std::lock_guard<std::mutex> lock(where_mutex);
  for (auto& [fn, range] : where_list) {
    const Rec* r = static_cast<const Rec*>(rec);
    if (r >= range.first && r < range.first + range.second) {
      std::fprintf(stderr, "record %zu of %zu in function %08X\n", size_t(r - range.first),
                   range.second, fn->address());
      return;
    }
  }
  std::fprintf(stderr, "record not found\n");
}

}
}
}
}
