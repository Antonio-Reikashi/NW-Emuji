// SPDX-License-Identifier: MPL-2.0
#pragma once
#include <cstdint>
#include <cstdio>
#include <deque>
#include <future>
#include <string>
#include <vector>

namespace nwstates
{
	constexpr uint32_t kStateFormat = 1;
	constexpr uint32_t kStateLayout = 1;
	constexpr uint32_t kBlockSize = 1u << 20;

	struct StateHeader
	{
		char magic[8];
		uint32_t format;
		uint32_t headerSize;
		uint8_t buildId[16];
		uint64_t titleId;
		uint32_t titleVersion;
		uint32_t sectionCount;
		uint64_t mediaHash;
		uint64_t createdUnix;
		uint64_t guestTime;
		uint64_t frames;
		uint64_t rawSize;
		uint64_t fileSize;
		uint64_t headerHash;
		uint32_t layout;
		uint32_t flags;
		uint64_t guestLayout;
		uint8_t reserved[136];
	};
	static_assert(sizeof(StateHeader) == 256);

	constexpr uint32_t FourCC(const char (&s)[5])
	{
		return (uint32_t)(uint8_t)s[0] | ((uint32_t)(uint8_t)s[1] << 8) | ((uint32_t)(uint8_t)s[2] << 16) | ((uint32_t)(uint8_t)s[3] << 24);
	}

	void EngineBuildId(uint8_t out[16]);
	uint64_t HeaderHash(const StateHeader& h);
	bool SameEngine(const StateHeader& h);
	bool KnownEngine(const StateHeader& h);
	uint64_t KnownCallback(const StateHeader& h, uint64_t offset);
	uint64_t EarlierGuestLayout();
#ifdef NW_WIIU_MEASURE
	std::vector<uint64_t> KnownCallbacks();
#endif

	class StateWriter
	{
	public:
		~StateWriter();
		bool Open(const std::string& path);
		void BeginSection(uint32_t tag);
		void EndSection();
		void Write(const void* data, size_t size);
		template<typename T> void Put(const T& v) { Write(&v, sizeof(T)); }
		void PutString(const std::string& s);
		bool Finish(StateHeader& header);
		void Abort();
		bool Failed() const { return m_failed; }
		uint64_t RawSize() const { return m_rawTotal; }

	private:
		struct Pending
		{
			std::future<std::vector<uint8_t>> data;
			uint32_t rawSize;
		};
		void Flush();
		void WritePending(Pending& p);
		bool WriteFile(const void* data, size_t size);

		std::string m_path, m_part;
		FILE* m_file = nullptr;
		bool m_failed = false;
		bool m_inSection = false;
		long m_sectionHeaderPos = 0;
		uint64_t m_sectionRaw = 0;
		uint32_t m_sectionBlocks = 0;
		uint32_t m_sections = 0;
		uint64_t m_rawTotal = 0;
		std::vector<uint8_t> m_buffer;
		std::deque<Pending> m_pending;
	};

	enum class OpenResult
	{
		Ok,
		NotFound,
		Damaged,
		OtherBuild,
		OtherFormat
	};

	OpenResult ReadHeader(const std::string& path, StateHeader& header);
	OpenResult VerifyFile(const std::string& path, StateHeader& header);

	class StateReader
	{
	public:
		~StateReader();
		OpenResult Open(const std::string& path, StateHeader& header);
		bool BeginSection(uint32_t tag);
		bool NextSection(uint32_t& tag);
		bool EndSection();
		uint64_t SectionSize() const { return m_sectionRaw; }
		bool Read(void* data, size_t size);
		template<typename T> bool Get(T& v) { return Read(&v, sizeof(T)); }
		bool GetString(std::string& s);
		uint64_t SectionRemaining() const { return m_sectionRaw - m_sectionPos; }
		bool Failed() const { return m_failed; }

	private:
		bool NextBlock();
		FILE* m_file = nullptr;
		bool m_failed = false;
		uint64_t m_sectionRaw = 0, m_sectionPos = 0;
		uint32_t m_blocksLeft = 0;
		std::vector<uint8_t> m_block;
		size_t m_blockPos = 0;
		std::deque<std::future<std::vector<uint8_t>>> m_ahead;
		std::vector<std::pair<std::vector<uint8_t>, uint32_t>> m_compressed;
	};
}
