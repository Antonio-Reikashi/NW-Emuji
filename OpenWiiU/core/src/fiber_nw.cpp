// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "util/Fiber/Fiber.h"
#include <sys/mman.h>

extern "C" void nw_fiber_switch(void** saveSp, void* loadSp);
extern "C" void nw_fiber_start();

namespace
{
	constexpr size_t kStackSize = 2 * 1024 * 1024;
	constexpr size_t kGuard = 16 * 1024;
	constexpr size_t kFrame = 0xa0;

	struct Context
	{
		void* sp = nullptr;
	};
}

thread_local Fiber* sCurrentFiber{};

Fiber::Fiber(void (*FiberEntryPoint)(void* userParam), void* userParam, void* privateData) : m_privateData(privateData)
{
	void* mem = mmap(nullptr, kStackSize + kGuard, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
	cemu_assert(mem != MAP_FAILED);
	mprotect(mem, kGuard, PROT_NONE);
	m_stackPtr = mem;
	uint8* top = (uint8*)mem + kStackSize + kGuard;
	uint64* frame = (uint64*)(top - kFrame);
	memset(frame, 0, kFrame);
	frame[0] = (uint64)FiberEntryPoint;
	frame[1] = (uint64)userParam >> 32;
	frame[2] = (uint64)userParam;
	frame[11] = (uint64)&nw_fiber_start;
	Context* ctx = new Context();
	ctx->sp = frame;
	m_implData = ctx;
}

Fiber::Fiber(void* privateData) : m_privateData(privateData)
{
	m_implData = new Context();
	m_stackPtr = nullptr;
}

Fiber::~Fiber()
{
	if (m_stackPtr && !getenv("NWFIBER_KEEP"))
		munmap(m_stackPtr, kStackSize + kGuard);
	delete (Context*)m_implData;
}

Fiber* Fiber::PrepareCurrentThread(void* privateData)
{
	cemu_assert_debug(sCurrentFiber == nullptr);
	sCurrentFiber = new Fiber(privateData);
	return sCurrentFiber;
}

void Fiber::Switch(Fiber& targetFiber)
{
	Fiber* leavingFiber = sCurrentFiber;
	if (leavingFiber == &targetFiber)
		return;
	sCurrentFiber = &targetFiber;
	std::atomic_thread_fence(std::memory_order_seq_cst);
	nw_fiber_switch(&((Context*)leavingFiber->m_implData)->sp, ((Context*)targetFiber.m_implData)->sp);
	std::atomic_thread_fence(std::memory_order_seq_cst);
}

void* Fiber::GetFiberPrivateData()
{
	return sCurrentFiber->m_privateData;
}
