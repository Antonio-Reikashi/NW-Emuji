// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "jit_arena.h"
#include "NWJITPoolTable.h"
#include "wiiu_core.h"
#include <libkern/OSCacheControl.h>

bool PPCRecompiler_isActive();

namespace
{
	constexpr size_t kChunk = size_t(16) << 20;
	constexpr size_t kNeeded = size_t(64) << 20;

	std::atomic<const NWJITPoolTable*> s_table{nullptr};
	std::mutex s_lock;
	std::vector<NWJITLease> s_leases;
	size_t s_offset = 0;
	size_t s_used = 0;
}

namespace nwjit
{
	bool Usable()
	{
		const NWJITPoolTable* t = s_table.load(std::memory_order_acquire);
		return t && t->state() == NWJITStateActive && t->freeBytes() >= kNeeded;
	}

	void* Place(const void* code, size_t size)
	{
		const NWJITPoolTable* t = s_table.load(std::memory_order_acquire);
		if (!t || !code || size == 0 || size > kChunk)
			return nullptr;
		std::lock_guard l(s_lock);
		if (s_leases.empty() || s_leases.back().size - s_offset < size)
		{
			NWJITLease lease{};
			if (!t->lease(kChunk, &lease))
				return nullptr;
			s_leases.push_back(lease);
			s_offset = 0;
		}
		const NWJITLease& lease = s_leases.back();
		memcpy(lease.rw + s_offset, code, size);
		void* rx = lease.rx + s_offset;
		sys_dcache_flush(lease.rw + s_offset, size);
		sys_icache_invalidate(rx, size);
		s_offset = std::min(lease.size, (s_offset + size + 63) & ~size_t(63));
		s_used += size;
		return rx;
	}

	void ReleaseAll()
	{
		const NWJITPoolTable* t = s_table.load(std::memory_order_acquire);
		std::lock_guard l(s_lock);
		for (const NWJITLease& lease : s_leases)
			t->release(&lease);
		s_leases.clear();
		s_offset = 0;
		s_used = 0;
	}

	size_t UsedBytes()
	{
		std::lock_guard l(s_lock);
		return s_used;
	}
}

#pragma GCC visibility push(default)
int wiiuc_use_jit_pool(const void* table)
{
	auto* t = static_cast<const NWJITPoolTable*>(table);
	if (!t || t->size < sizeof(NWJITPoolTable))
		return WIIUC_E_UNSUPPORTED;
	s_table.store(t, std::memory_order_release);
	return 0;
}

int wiiuc_uses_jit(void)
{
	return PPCRecompiler_isActive();
}
#pragma GCC visibility pop
