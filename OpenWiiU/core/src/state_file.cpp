// SPDX-License-Identifier: MPL-2.0
#include "state_file.h"
#include <cstring>
#include <dlfcn.h>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <unistd.h>
#include <zstd.h>
#include "common/xxhash.h"

namespace nwstates
{
	namespace
	{
		constexpr size_t kInFlight = 6;

		struct BlockHeader
		{
			uint32_t compSize;
			uint32_t rawSize;
			uint64_t hash;
		};

		struct SectionHeader
		{
			uint32_t tag;
			uint32_t blocks;
			uint64_t rawSize;
		};

		std::vector<uint8_t> Compress(std::vector<uint8_t> raw)
		{
			std::vector<uint8_t> out(ZSTD_compressBound(raw.size()));
			size_t n = ZSTD_compress(out.data(), out.size(), raw.data(), raw.size(), 1);
			if (ZSTD_isError(n) || n >= raw.size())
				return raw;
			out.resize(n);
			return out;
		}
	}

	void EngineBuildId(uint8_t out[16])
	{
		memset(out, 0, 16);
		Dl_info info{};
		if (!dladdr((const void*)&EngineBuildId, &info) || !info.dli_fbase)
			return;
		auto* mh = (const mach_header_64*)info.dli_fbase;
		const uint8_t* p = (const uint8_t*)(mh + 1);
		for (uint32_t i = 0; i < mh->ncmds; i++)
		{
			auto* lc = (const load_command*)p;
			if (lc->cmd == LC_UUID)
			{
				memcpy(out, ((const uuid_command*)lc)->uuid, 16);
				return;
			}
			p += lc->cmdsize;
		}
	}

	uint64_t HeaderHash(const StateHeader& h)
	{
		StateHeader c = h;
		c.headerHash = 0;
		return XXH64(&c, sizeof(c), 0x4E57);
	}

	namespace
	{
		struct EarlierCallback
		{
			uint32_t offset;
			uint64_t id;
		};

		struct EarlierEngine
		{
			uint8_t buildId[16];
			const EarlierCallback* callbacks;
			size_t count;
		};

#include "state_earlier_engines.inc"

		const EarlierEngine* FindEngine(const StateHeader& h)
		{
			for (auto& e : kEarlierEngines)
				if (memcmp(e.buildId, h.buildId, 16) == 0)
					return &e;
			return nullptr;
		}
	}

	bool SameEngine(const StateHeader& h)
	{
		uint8_t id[16];
		EngineBuildId(id);
		return memcmp(id, h.buildId, 16) == 0;
	}

	bool KnownEngine(const StateHeader& h)
	{
		return FindEngine(h) != nullptr;
	}

	uint64_t KnownCallback(const StateHeader& h, uint64_t offset)
	{
		const EarlierEngine* e = FindEngine(h);
		for (size_t i = 0; e && i < e->count; i++)
			if (e->callbacks[i].offset == offset)
				return e->callbacks[i].id;
		return 0;
	}

	uint64_t EarlierGuestLayout()
	{
		return kEarlierGuestLayout;
	}

#ifdef NW_WIIU_MEASURE
	std::vector<uint64_t> KnownCallbacks()
	{
		std::vector<uint64_t> out;
		for (auto& e : kEarlierEngines)
			for (size_t i = 0; i < e.count; i++)
				out.push_back(e.callbacks[i].id);
		return out;
	}
#endif

	StateWriter::~StateWriter()
	{
		Abort();
	}

	bool StateWriter::Open(const std::string& path)
	{
		m_path = path;
		m_part = path + ".part";
		m_file = fopen(m_part.c_str(), "wb");
		if (!m_file)
			return false;
		setvbuf(m_file, nullptr, _IOFBF, 1 << 20);
		StateHeader blank{};
		return WriteFile(&blank, sizeof(blank));
	}

	bool StateWriter::WriteFile(const void* data, size_t size)
	{
		if (m_failed || !m_file)
			return false;
		if (fwrite(data, 1, size, m_file) != size)
			m_failed = true;
		return !m_failed;
	}

	void StateWriter::BeginSection(uint32_t tag)
	{
		m_inSection = true;
		m_sectionHeaderPos = m_file ? ftell(m_file) : 0;
		m_sectionRaw = 0;
		m_sectionBlocks = 0;
		SectionHeader sh{tag, 0, 0};
		WriteFile(&sh, sizeof(sh));
		m_buffer.clear();
		m_buffer.reserve(kBlockSize);
	}

	void StateWriter::Write(const void* data, size_t size)
	{
		const uint8_t* p = (const uint8_t*)data;
		m_sectionRaw += size;
		m_rawTotal += size;
		while (size)
		{
			size_t n = std::min(size, (size_t)kBlockSize - m_buffer.size());
			m_buffer.insert(m_buffer.end(), p, p + n);
			p += n;
			size -= n;
			if (m_buffer.size() == kBlockSize)
				Flush();
		}
	}

	void StateWriter::PutString(const std::string& s)
	{
		uint32_t n = (uint32_t)s.size();
		Put(n);
		Write(s.data(), n);
	}

	void StateWriter::Flush()
	{
		if (m_buffer.empty())
			return;
		uint32_t raw = (uint32_t)m_buffer.size();
		std::vector<uint8_t> chunk;
		chunk.swap(m_buffer);
		m_buffer.reserve(kBlockSize);
		m_pending.push_back({std::async(std::launch::async, Compress, std::move(chunk)), raw});
		m_sectionBlocks++;
		while (m_pending.size() > kInFlight)
		{
			WritePending(m_pending.front());
			m_pending.pop_front();
		}
	}

	void StateWriter::WritePending(Pending& p)
	{
		std::vector<uint8_t> data = p.data.get();
		BlockHeader bh{(uint32_t)data.size(), p.rawSize, XXH64(data.data(), data.size(), 0)};
		WriteFile(&bh, sizeof(bh));
		WriteFile(data.data(), data.size());
	}

	void StateWriter::EndSection()
	{
		Flush();
		while (!m_pending.empty())
		{
			WritePending(m_pending.front());
			m_pending.pop_front();
		}
		if (!m_file || m_failed)
			return;
		long end = ftell(m_file);
		SectionHeader sh{};
		sh.blocks = m_sectionBlocks;
		sh.rawSize = m_sectionRaw;
		fseek(m_file, m_sectionHeaderPos + (long)offsetof(SectionHeader, blocks), SEEK_SET);
		WriteFile(&sh.blocks, sizeof(sh.blocks));
		WriteFile(&sh.rawSize, sizeof(sh.rawSize));
		fseek(m_file, end, SEEK_SET);
		m_sections++;
		m_inSection = false;
	}

	bool StateWriter::Finish(StateHeader& header)
	{
		if (m_inSection)
			EndSection();
		if (!m_file || m_failed)
		{
			Abort();
			return false;
		}
		memcpy(header.magic, "NWWUSTAT", 8);
		header.format = kStateFormat;
		header.headerSize = sizeof(StateHeader);
		header.layout = kStateLayout;
		EngineBuildId(header.buildId);
		header.sectionCount = m_sections;
		header.rawSize = m_rawTotal;
		header.fileSize = (uint64_t)ftell(m_file);
		header.headerHash = HeaderHash(header);
		fseek(m_file, 0, SEEK_SET);
		WriteFile(&header, sizeof(header));
		if (fflush(m_file) != 0 || fsync(fileno(m_file)) != 0)
			m_failed = true;
		fclose(m_file);
		m_file = nullptr;
		if (m_failed || rename(m_part.c_str(), m_path.c_str()) != 0)
		{
			unlink(m_part.c_str());
			return false;
		}
		return true;
	}

	void StateWriter::Abort()
	{
		while (!m_pending.empty())
		{
			m_pending.front().data.wait();
			m_pending.pop_front();
		}
		if (m_file)
		{
			fclose(m_file);
			m_file = nullptr;
			unlink(m_part.c_str());
		}
	}

	OpenResult ReadHeader(const std::string& path, StateHeader& h)
	{
		FILE* f = fopen(path.c_str(), "rb");
		if (!f)
			return OpenResult::NotFound;
		size_t n = fread(&h, 1, sizeof(h), f);
		fseek(f, 0, SEEK_END);
		long size = ftell(f);
		fclose(f);
		if (n != sizeof(h) || memcmp(h.magic, "NWWUSTAT", 8) != 0)
			return OpenResult::Damaged;
		if (h.format != kStateFormat || h.headerSize != sizeof(StateHeader))
			return OpenResult::OtherFormat;
		if (HeaderHash(h) != h.headerHash || (uint64_t)size != h.fileSize)
			return OpenResult::Damaged;
		if (h.layout ? h.layout != kStateLayout : !SameEngine(h) && !KnownEngine(h))
			return OpenResult::OtherBuild;
		return OpenResult::Ok;
	}

	OpenResult VerifyFile(const std::string& path, StateHeader& h)
	{
		OpenResult r = ReadHeader(path, h);
		if (r != OpenResult::Ok)
			return r;
		FILE* f = fopen(path.c_str(), "rb");
		if (!f)
			return OpenResult::NotFound;
		fseek(f, sizeof(StateHeader), SEEK_SET);
		std::vector<uint8_t> buf;
		bool ok = true;
		uint64_t raw = 0;
		for (uint32_t s = 0; s < h.sectionCount && ok; s++)
		{
			SectionHeader sh;
			if (fread(&sh, 1, sizeof(sh), f) != sizeof(sh))
			{
				ok = false;
				break;
			}
			uint64_t secRaw = 0;
			for (uint32_t b = 0; b < sh.blocks; b++)
			{
				BlockHeader bh;
				if (fread(&bh, 1, sizeof(bh), f) != sizeof(bh) || bh.compSize > ZSTD_compressBound(kBlockSize) || bh.rawSize > kBlockSize)
				{
					ok = false;
					break;
				}
				buf.resize(bh.compSize);
				if (fread(buf.data(), 1, bh.compSize, f) != bh.compSize || XXH64(buf.data(), buf.size(), 0) != bh.hash)
				{
					ok = false;
					break;
				}
				secRaw += bh.rawSize;
			}
			if (secRaw != sh.rawSize)
				ok = false;
			raw += secRaw;
		}
		long pos = ftell(f);
		fclose(f);
		if (!ok || raw != h.rawSize || (uint64_t)pos != h.fileSize)
			return OpenResult::Damaged;
		return OpenResult::Ok;
	}

	StateReader::~StateReader()
	{
		for (auto& f : m_ahead)
			f.wait();
		if (m_file)
			fclose(m_file);
	}

	OpenResult StateReader::Open(const std::string& path, StateHeader& h)
	{
		OpenResult r = ReadHeader(path, h);
		if (r != OpenResult::Ok)
			return r;
		m_file = fopen(path.c_str(), "rb");
		if (!m_file)
			return OpenResult::NotFound;
		setvbuf(m_file, nullptr, _IOFBF, 1 << 20);
		fseek(m_file, sizeof(StateHeader), SEEK_SET);
		return OpenResult::Ok;
	}

	bool StateReader::BeginSection(uint32_t tag)
	{
		if (m_failed)
			return false;
		SectionHeader sh;
		if (fread(&sh, 1, sizeof(sh), m_file) != sizeof(sh) || sh.tag != tag)
		{
			m_failed = true;
			return false;
		}
		m_sectionRaw = sh.rawSize;
		m_sectionPos = 0;
		m_blocksLeft = sh.blocks;
		m_block.clear();
		m_blockPos = 0;
		return true;
	}

	bool StateReader::NextSection(uint32_t& tag)
	{
		if (m_failed)
			return false;
		SectionHeader sh;
		if (fread(&sh, 1, sizeof(sh), m_file) != sizeof(sh))
			return false;
		tag = sh.tag;
		m_sectionRaw = sh.rawSize;
		m_sectionPos = 0;
		m_blocksLeft = sh.blocks;
		m_block.clear();
		m_blockPos = 0;
		return true;
	}

	bool StateReader::NextBlock()
	{
		while (m_ahead.size() < kInFlight && m_blocksLeft > 0)
		{
			BlockHeader bh;
			if (fread(&bh, 1, sizeof(bh), m_file) != sizeof(bh) || bh.rawSize > kBlockSize || bh.compSize > ZSTD_compressBound(kBlockSize))
				return m_failed = true, false;
			std::vector<uint8_t> comp(bh.compSize);
			if (fread(comp.data(), 1, bh.compSize, m_file) != bh.compSize)
				return m_failed = true, false;
			m_blocksLeft--;
			m_ahead.push_back(std::async(std::launch::async, [comp = std::move(comp), bh]() {
				std::vector<uint8_t> out;
				if (XXH64(comp.data(), comp.size(), 0) != bh.hash)
					return out;
				if (bh.compSize == bh.rawSize)
					return comp;
				out.resize(bh.rawSize);
				size_t n = ZSTD_decompress(out.data(), out.size(), comp.data(), comp.size());
				if (ZSTD_isError(n) || n != bh.rawSize)
					out.clear();
				return out;
			}));
		}
		if (m_ahead.empty())
			return m_failed = true, false;
		m_block = m_ahead.front().get();
		m_ahead.pop_front();
		m_blockPos = 0;
		if (m_block.empty())
			return m_failed = true, false;
		return true;
	}

	bool StateReader::Read(void* data, size_t size)
	{
		if (m_failed || m_sectionPos + size > m_sectionRaw)
			return m_failed = true, false;
		uint8_t* p = (uint8_t*)data;
		while (size)
		{
			if (m_blockPos == m_block.size() && !NextBlock())
				return false;
			size_t n = std::min(size, m_block.size() - m_blockPos);
			memcpy(p, m_block.data() + m_blockPos, n);
			m_blockPos += n;
			m_sectionPos += n;
			p += n;
			size -= n;
		}
		return true;
	}

	bool StateReader::GetString(std::string& s)
	{
		uint32_t n;
		if (!Get(n) || n > (1u << 24))
			return m_failed = true, false;
		s.resize(n);
		return Read(s.data(), n);
	}

	bool StateReader::EndSection()
	{
		if (m_sectionPos != m_sectionRaw)
		{
			std::vector<uint8_t> skip(4096);
			while (m_sectionPos < m_sectionRaw)
				if (!Read(skip.data(), std::min<uint64_t>(skip.size(), m_sectionRaw - m_sectionPos)))
					return false;
		}
		while (!m_ahead.empty() || m_blocksLeft)
		{
			if (!NextBlock())
				return false;
		}
		return !m_failed;
	}
}
