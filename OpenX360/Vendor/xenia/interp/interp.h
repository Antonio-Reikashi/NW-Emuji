
#ifndef XENIA_CPU_BACKEND_INTERP_INTERP_H_
#define XENIA_CPU_BACKEND_INTERP_INTERP_H_

#include <atomic>
#include <cstdio>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "xenia/cpu/backend/assembler.h"
#include "xenia/cpu/backend/backend.h"
#include "xenia/cpu/function.h"

namespace xe {
namespace cpu {
namespace backend {
namespace interp {

#define INTERP_CC __attribute__((preserve_none))

#ifndef INTERP_REC32
#define INTERP_REC32 1
#endif

struct RecordPair {
  uint64_t lo, hi;
};

struct Rec;
using Handler = void(INTERP_CC*)(const Rec* r, uint8_t* c, uint8_t* m);

struct Rec {
  Handler h;
#if INTERP_REC32
  int32_t e, d, a, b;
  uint64_t imm;
#else
  int32_t d, a, b, e;
  uint64_t imm, aux;
#endif

  RecordPair Pair() const {
#if INTERP_REC32
    return *reinterpret_cast<const RecordPair*>(imm);
#else
    return {imm, aux};
#endif
  }

  void SetBranchTarget(const Rec* target) {
    const auto bits = reinterpret_cast<uint64_t>(target);
#if INTERP_REC32
    e = int32_t(bits);
    d = int32_t(bits >> 32);
#else
    aux = bits;
#endif
  }

  const Rec* BranchTarget() const {
#if INTERP_REC32
    return reinterpret_cast<const Rec*>(uint32_t(e) | (uint64_t(uint32_t(d)) << 32));
#else
    return reinterpret_cast<const Rec*>(aux);
#endif
  }

  void SetCallee(uint64_t bits) {
#if INTERP_REC32
    a = int32_t(bits);
    b = int32_t(bits >> 32);
#else
    aux = bits;
#endif
  }

  Function* Callee() const {
#if INTERP_REC32
    return reinterpret_cast<Function*>(uint32_t(a) | (uint64_t(uint32_t(b)) << 32));
#else
    return reinterpret_cast<Function*>(aux);
#endif
  }

  uint32_t Immediate32() const {
#if INTERP_REC32
    return uint32_t(b);
#else
    return uint32_t(aux);
#endif
  }

  void SetImmediate32(uint32_t value) {
#if INTERP_REC32
    b = int32_t(value);
#else
    aux = value;
#endif
  }
};
static_assert(sizeof(Rec) == (INTERP_REC32 ? 32 : 40));

constexpr int32_t kSlotReturnAddress = -16;
constexpr int32_t kSlotTailTarget = -24;
constexpr int32_t kSlotProfileDepth = -28;
constexpr int32_t kSlotCallReturn = -32;
constexpr int32_t kSlotReserve = -48;
constexpr int32_t kSlotSpinHints = -8;
constexpr int32_t kSlotSpinMs = -4;
constexpr int32_t kSlotFpMode = -64;
constexpr int32_t kSlotFpScalarFpcr = -60;
constexpr int32_t kSlotFpVectorFpcr = -56;
constexpr int32_t kSavedFixedSlots = 48;
constexpr int32_t kFirstValueSlot = -80;
constexpr int32_t kSlotSize = 16;

struct CallSave {
  std::vector<int32_t> slots;
};

class InterpFunction : public GuestFunction {
 public:
  InterpFunction(Module* module, uint32_t address);
  ~InterpFunction() override;

  uint8_t* machine_code() const override { return nullptr; }
  size_t machine_code_length() const override { return 0; }

  bool ready() const { return ready_.load(std::memory_order_acquire); }
  void Setup(std::vector<Rec> records, std::vector<std::unique_ptr<CallSave>> saves,
             uint32_t guest_instructions);
#if INTERP_REC32
  void BindPairs(std::unique_ptr<RecordPair[]> pairs) { pairs_ = std::move(pairs); }
#endif
  const Rec* entry() const { return records_.data(); }

  void Run(uint8_t* c, uint32_t ret) const;

 protected:
  bool CallImpl(ThreadState* thread_state, uint32_t return_address) override;

 private:
#if INTERP_REC32
  std::unique_ptr<RecordPair[]> pairs_;
#endif
  std::vector<Rec> records_;
  std::vector<std::unique_ptr<CallSave>> saves_;
  std::atomic<bool> ready_{false};
};

class InterpBackend : public Backend {
 public:
  InterpBackend();
  ~InterpBackend() override;
  std::string name() const override { return "interp"; }
  bool Initialize(Processor* processor) override;
  void CommitExecutableRange(uint32_t guest_low, uint32_t guest_high) override {}
  std::unique_ptr<Assembler> CreateAssembler() override;
  std::unique_ptr<GuestFunction> CreateGuestFunction(Module* module,
                                                     uint32_t address) override;
  void InitializeBackendContext(void* ctx) override;
  void InvalidateDynamicCalls(uint32_t start, uint32_t end) override;
  void SetGuestRoundingMode(void* ctx, unsigned int mode) override;
};

struct LowerStats {
  uint64_t functions, failed, partial, guest_instructions, records;
};
LowerStats GetLowerStats();
const char* LastUnsupported();
void DumpUnsupported(FILE* f);
uint64_t ExecutedRecords();
void DumpHandlerHistogram(FILE* f, size_t top);
void DumpRangeProfile(FILE* f);
void DumpMoveSources(FILE* f);
uint64_t ExecutedGuestInstructions();

}
}
}
}

#endif
