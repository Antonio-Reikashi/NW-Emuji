#pragma once

#include "Common/CommonTypes.h"
#include "Core/Core.h"
#include "Core/MemMap.h"

#include <unordered_map>
#include <vector>

class MIPSState;
struct IRInst;

struct IRInterpreterLinks {
	static constexpr u32 LINK_SKIP_DOWNCOUNT = 0x80000000;
	static constexpr u32 LINK_OFFSET_MASK = 0x7FFFFFFF;
	static constexpr u8 MAX_RELINKS = 8;

	u32 *slots = nullptr;
	u32 *tags = nullptr;
	u8 *relinks = nullptr;
	struct IRThreadedInst *threaded = nullptr;

	u32 Resolve(const Memory::AddressSpace &space, const IRInst *arena, u32 slot, u32 exitPC, bool tagged);

	void Resize(size_t arenaSize);
	void UnlinkTarget(u32 targetOffset);
	void Clear();

private:
	std::vector<u32> slotStore_;
	std::vector<u32> tagStore_;
	std::vector<u8> relinkStore_;
	std::unordered_map<u32, std::vector<u32>> incoming_;
};

enum class IROp : uint8_t;
struct IRThreadedInst {
	const void *handler;
	IROp op;
	union {
		u8 dest;
		u8 src3;
	};
	u8 src1;
	u8 src2;
	u32 constant;
	const IRThreadedInst *link;
	u32 tag;
	u32 linkDowncount;

	static constexpr u32 POLYMORPHIC_TAG = 1;
};
static_assert(sizeof(IRThreadedInst) == 32, "a record is the handler, an IRInst and the exit link");

struct IRThreadedContext {
	Memory::AddressSpace space;
	const IRThreadedInst *recs = nullptr;
	const IRInst *arena = nullptr;
	IRInterpreterLinks *links = nullptr;
};

u32 IRInterpretThreaded(MIPSState *mips, const IRThreadedInst *inst, IRThreadedContext *ctx);
const void *IRThreadedHandler(IROp op);
constexpr int IR_THREADED_MAX_FUSED = 4;
constexpr int IR_THREADED_PAD = 32;
const void *IRThreadedFusedHandler(const IROp *ops, int count);

u32 IRRunBreakpoint(u32 pc);
u32 IRRunMemCheck(u32 pc, u32 addr);
// A LoadKernel*/StoreKernel* (op) to an address the native JITs don't access directly: a hardware
// register, or not memory at all.
u32 IRRunKernelLoad(MIPSState *mips, u32 addr, u32 op);
void IRRunKernelStore(MIPSState *mips, u32 addr, u32 value, u32 op);

template <uint32_t alignment>
u32 RunValidateAddress(u32 pc, u32 addr, u32 isWrite) {
	static_assert(alignment <= 16);
	const auto toss = [&](MemoryExceptionType t) {
		Core_MemoryException(addr, alignment, pc, t);
		return coreState != CORE_RUNNING_CPU ? 1 : 0;
	};

	if (!Memory::IsValidNAlignedAddress<alignment>(addr)) {
		MemoryExceptionType t = isWrite == 1 ? MemoryExceptionType::WRITE_WORD : MemoryExceptionType::READ_WORD;
		if constexpr (alignment > 4)
			t = isWrite ? MemoryExceptionType::WRITE_BLOCK : MemoryExceptionType::READ_BLOCK;
		return toss(t);
	}

	if constexpr (alignment > 1)
		if ((addr & (alignment - 1)) != 0)
			return toss(MemoryExceptionType::ALIGNMENT);
	return 0;
}
