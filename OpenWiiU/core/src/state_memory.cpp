// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "Cafe/HW/MMU/MMU.h"
#include "state_file.h"
#include "state_parts.h"
#include <mach/mach.h>
#include <TargetConditionals.h>
#include <mach/vm_map.h>
#include <sys/mman.h>

namespace nwstates
{
	namespace
	{
		constexpr uint64 kSpace = 0x100000000ull;

		struct Region
		{
			uint32 base;
			uint32 size;
			uint32 prot;
		};

		std::vector<Region> GuestRegions()
		{
			std::vector<Region> out;
			vm_address_t addr = (vm_address_t)memory_base;
			vm_address_t end = addr + kSpace;
			while (addr < end)
			{
				vm_size_t size = 0;
				vm_region_basic_info_data_64_t info{};
				mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
				mach_port_t obj = MACH_PORT_NULL;
				vm_address_t a = addr;
				if (vm_region_64(mach_task_self(), &a, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count, &obj) != KERN_SUCCESS)
					break;
				if (a >= end)
					break;
				vm_address_t e = std::min<vm_address_t>(a + size, end);
				if (a < addr)
					a = addr;
				if ((info.protection & VM_PROT_READ) && e > a)
				{
					uint32 base = (uint32)(a - (vm_address_t)memory_base);
					uint32 sz = (uint32)(e - a);
					uint32 prot = info.protection & (VM_PROT_READ | VM_PROT_WRITE);
					if (!out.empty() && out.back().base + out.back().size == base && out.back().prot == prot)
						out.back().size += sz;
					else
						out.push_back({base, sz, prot});
				}
				addr = e;
			}
			return out;
		}

		bool PageIsZero(const uint8* p, size_t n)
		{
			const uint64* q = (const uint64*)p;
			for (size_t i = 0; i < n / 8; i += 4)
				if (q[i] | q[i + 1] | q[i + 2] | q[i + 3])
					return false;
			return true;
		}
	}

	void SaveMemory(StateWriter& w, MemoryStats& stats)
	{
		stats = {};
		const size_t page = vm_page_size;
		std::vector<Region> regions = GuestRegions();
		uint32 n = (uint32)regions.size();
		w.Put(n);
		for (auto& r : regions)
		{
			w.Put(r);
			stats.mapped += r.size;
		}
		std::vector<char> disp;
		for (auto& r : regions)
		{
			size_t pages = r.size / page;
			disp.assign(pages, 0);
			size_t dispCount = mincore(memory_base + r.base, r.size, disp.data()) == 0 ? pages : 0;
			for (size_t i = 0; i < dispCount; i++)
				if ((disp[i] & (MINCORE_INCORE | MINCORE_PAGED_OUT | MINCORE_MODIFIED | MINCORE_REFERENCED)) == 0)
				{
					disp[i] = 0;
					stats.untouched += page;
				}
				else
					disp[i] = 1;
			size_t i = 0;
			while (i < pages)
			{
				auto keep = [&](size_t k) {
					if (k < dispCount && disp[k] == 0)
						return false;
					return !PageIsZero(memory_base + r.base + k * page, page);
				};
				if (!keep(i))
				{
					i++;
					continue;
				}
				size_t j = i + 1;
				while (j < pages && keep(j))
					j++;
				uint32 addr = r.base + (uint32)(i * page);
				uint32 count = (uint32)(j - i);
				w.Put(addr);
				w.Put(count);
				w.Write(memory_base + addr, count * page);
				stats.saved += count * page;
				i = j;
			}
		}
		uint32 zero = 0;
		w.Put(zero);
		w.Put(zero);
	}

	bool LoadMemory(StateReader& r, std::string& why)
	{
		const size_t page = vm_page_size;
		uint32 n;
		if (!r.Get(n) || n > 100000)
			return why = "memory map", false;
		std::vector<Region> saved(n);
		for (auto& x : saved)
			if (!r.Get(x))
				return why = "memory map", false;
		std::vector<Region> current = GuestRegions();
		for (auto& c : current)
		{
			void* p = mmap(memory_base + c.base, c.size, PROT_READ | PROT_WRITE, MAP_FIXED | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
			if (p == MAP_FAILED)
				return why = "memory reset", false;
			mprotect(memory_base + c.base, c.size, PROT_NONE);
		}
		for (auto& s : saved)
			mprotect(memory_base + s.base, s.size, PROT_READ | PROT_WRITE);
		while (true)
		{
			uint32 addr, count;
			if (!r.Get(addr) || !r.Get(count))
				return why = "memory pages", false;
			if (count == 0)
				break;
			if ((uint64)addr + (uint64)count * page > kSpace)
				return why = "memory pages", false;
			if (!r.Read(memory_base + addr, (size_t)count * page))
				return why = "memory pages", false;
		}
		for (auto& s : saved)
			if (!(s.prot & VM_PROT_WRITE))
				mprotect(memory_base + s.base, s.size, PROT_READ);
		return true;
	}
}
