// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>

#if defined(__APPLE__)
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <string>
#include <mach-o/fixup-chains.h>
#include <mach-o/loader.h>
#include <sys/mman.h>
#include <unistd.h>
#include <vector>
#endif

namespace NWStaticRelease
{
#if defined(__APPLE__)
	namespace Detail
	{
		inline uintptr_t PageSize() { return static_cast<uintptr_t>(getpagesize()); }

		inline bool WithoutFixups(uintptr_t from, uintptr_t to)
		{
			if (from >= to)
				return true;
			Dl_info info{};
			if (!dladdr(reinterpret_cast<const void*>(from), &info) || !info.dli_fbase)
				return true;
			const auto* header = static_cast<const mach_header_64*>(info.dli_fbase);
			if (header->magic != MH_MAGIC_64)
				return false;
			const segment_command_64* segments[32];
			unsigned segmentCount = 0;
			const segment_command_64* linkedit = nullptr;
			const linkedit_data_command* chained = nullptr;
			bool legacyFixups = false, haveText = false;
			intptr_t slide = 0;
			const auto* command = reinterpret_cast<const load_command*>(header + 1);
			for (uint32_t i = 0; i < header->ncmds; i++)
			{
				if (command->cmd == LC_SEGMENT_64)
				{
					const auto* segment = reinterpret_cast<const segment_command_64*>(command);
					if (segmentCount == 32)
						return false;
					segments[segmentCount++] = segment;
					if (!std::strcmp(segment->segname, SEG_TEXT))
					{
						slide = reinterpret_cast<intptr_t>(header) - static_cast<intptr_t>(segment->vmaddr);
						haveText = true;
					}
					else if (!std::strcmp(segment->segname, SEG_LINKEDIT))
						linkedit = segment;
				}
				else if (command->cmd == LC_DYLD_CHAINED_FIXUPS)
					chained = reinterpret_cast<const linkedit_data_command*>(command);
				else if (command->cmd == LC_DYLD_INFO || command->cmd == LC_DYLD_INFO_ONLY)
					legacyFixups = true;
				command = reinterpret_cast<const load_command*>(reinterpret_cast<const char*>(command) + command->cmdsize);
			}
			if (!haveText)
				return false;
			for (unsigned index = 0; index < segmentCount; index++)
			{
				const segment_command_64* segment = segments[index];
				const uintptr_t start = static_cast<uintptr_t>(segment->vmaddr + slide);
				if (from < start || to > start + segment->vmsize)
					continue;
				if (!(segment->initprot & VM_PROT_WRITE))
					return false;
				const uintptr_t fileEnd = start + segment->filesize;
				if (from >= fileEnd)
					return true;
				if (legacyFixups || !chained || !linkedit)
					return false;
				const char* data = reinterpret_cast<const char*>(linkedit->vmaddr + slide) + (chained->dataoff - linkedit->fileoff);
				const auto* starts = reinterpret_cast<const dyld_chained_starts_in_image*>(
					data + reinterpret_cast<const dyld_chained_fixups_header*>(data)->starts_offset);
				if (index >= starts->seg_count)
					return false;
				if (!starts->seg_info_offset[index])
					return true;
				const auto* pages = reinterpret_cast<const dyld_chained_starts_in_segment*>(
					reinterpret_cast<const char*>(starts) + starts->seg_info_offset[index]);
				const uint64_t first = (from - start) / pages->page_size;
				const uint64_t last = ((to < fileEnd ? to : fileEnd) - start - 1) / pages->page_size;
				for (uint64_t page = first; page <= last && page < pages->page_count; page++)
				{
					if (pages->page_start[page] != DYLD_CHAINED_PTR_START_NONE)
						return false;
				}
				return true;
			}
			return false;
		}

		inline bool MapZeroPages(uintptr_t first, uintptr_t last)
		{
			if (first >= last)
				return true;
			return mmap(reinterpret_cast<void*>(first), last - first, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED | MAP_ANON, -1, 0) != MAP_FAILED;
		}

		inline bool MapZeroFilePages(uintptr_t first, uintptr_t last)
		{
			if (first >= last)
				return true;
			char directory[1024];
			const size_t length = confstr(_CS_DARWIN_USER_TEMP_DIR, directory, sizeof(directory));
			if (!length || length > sizeof(directory))
				return false;
			std::string path = std::string(directory) + "/nw-zero-XXXXXX";
			const int fd = mkstemp(path.data());
			if (fd < 0)
				return false;
			unlink(path.c_str());
			const bool ok = ftruncate(fd, static_cast<off_t>(last - first)) == 0 &&
				mmap(reinterpret_cast<void*>(first), last - first, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED, fd, 0) != MAP_FAILED;
			close(fd);
			return ok;
		}
	}

	inline bool Zero(void* object, size_t bytes, bool checkOnly = false)
	{
		if (!object || !bytes)
			return true;
		const uintptr_t page = Detail::PageSize();
		const uintptr_t begin = reinterpret_cast<uintptr_t>(object), end = begin + bytes;
		if (!Detail::WithoutFixups(begin, end))
			return false;
		if (checkOnly)
			return true;
		const uintptr_t first = (begin + page - 1) & ~(page - 1), last = end & ~(page - 1);
		if (first >= last)
		{
			std::memset(object, 0, bytes);
			return true;
		}
		std::memset(object, 0, first - begin);
		std::memset(reinterpret_cast<void*>(last), 0, end - last);
		return Detail::MapZeroPages(first, last);
	}

	inline bool ZeroOnFile(void* object, size_t bytes)
	{
		if (!object || !bytes)
			return true;
		const uintptr_t page = Detail::PageSize();
		const uintptr_t begin = reinterpret_cast<uintptr_t>(object), end = begin + bytes;
		if (!Detail::WithoutFixups(begin, end))
			return false;
		const uintptr_t first = (begin + page - 1) & ~(page - 1), last = end & ~(page - 1);
		if (first >= last)
		{
			std::memset(object, 0, bytes);
			return true;
		}
		std::memset(object, 0, first - begin);
		std::memset(reinterpret_cast<void*>(last), 0, end - last);
		return Detail::MapZeroFilePages(first, last);
	}

	inline bool DiscardPages(void* object, size_t bytes)
	{
		const uintptr_t page = Detail::PageSize();
		const uintptr_t begin = reinterpret_cast<uintptr_t>(object);
		const uintptr_t first = (begin + page - 1) & ~(page - 1), last = (begin + bytes) & ~(page - 1);
		if (!object || first >= last || !Detail::WithoutFixups(first, last))
			return false;
		return Detail::MapZeroPages(first, last);
	}

	inline bool Discard(void* buffer, size_t bytes) { return DiscardPages(buffer, bytes); }

	class Residency
	{
	public:
		Residency(const void* object, size_t bytes)
		{
			m_page = Detail::PageSize();
			m_base = reinterpret_cast<uintptr_t>(object) & ~(m_page - 1);
			const uintptr_t end = (reinterpret_cast<uintptr_t>(object) + bytes + m_page - 1) & ~(m_page - 1);
			m_pages.resize((end - m_base) / m_page);
			m_valid = mincore(reinterpret_cast<void*>(m_base), end - m_base, reinterpret_cast<char*>(m_pages.data())) == 0;
		}
		bool Touched(const void* part, size_t bytes) const
		{
			if (!m_valid)
				return true;
			const uintptr_t from = (reinterpret_cast<uintptr_t>(part) - m_base) / m_page;
			const uintptr_t to = (reinterpret_cast<uintptr_t>(part) + bytes - 1 - m_base) / m_page;
			for (uintptr_t page = from; page <= to && page < m_pages.size(); page++)
			{
				if (m_pages[page] & MINCORE_INCORE)
					return true;
			}
			return false;
		}

	private:
		uintptr_t m_page = 0, m_base = 0;
		std::vector<unsigned char> m_pages;
		bool m_valid = false;
	};
#else
	inline bool Zero(void*, size_t, bool = false) { return false; }
	inline bool ZeroOnFile(void*, size_t) { return false; }
	inline bool DiscardPages(void*, size_t) { return false; }
	inline bool Discard(void*, size_t) { return false; }
#endif
}
