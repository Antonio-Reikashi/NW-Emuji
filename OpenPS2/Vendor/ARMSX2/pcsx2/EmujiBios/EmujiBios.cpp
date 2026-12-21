// SPDX-FileCopyrightText: 2026 NW-Emuji
// SPDX-License-Identifier: GPL-3.0+



#include "EmujiBios/EmujiBios.h"

#include "CDVD/CDVD.h"
#include "CDVD/IsoReader.h"
#include "COP0.h"
#include "Common.h"
#include "Counters.h"
#include "Config.h"
#include "Elfheader.h"
#include "GS.h"
#include "IopDma.h"
#include "IopMem.h"
#include "R3000A.h"
#include "Host.h"
#include "Memory.h"
#include "R5900.h"
#include "Vif.h"
#include "VMManager.h"
#include "vtlb.h"
#include "ps2/BiosTools.h"

#include "common/Console.h"
#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/Path.h"

#include "fmt/format.h"

#include "emuji_bios/iop_kernel.hpp"
#include "emuji_bios/state_stream.hpp"
#include "emuji_bios/stub_rom.hpp"
#include "original_hle/ee_kernel.hpp"

#include <cstdlib>
#include <algorithm>
#include <deque>
#include <cstring>
#include <map>
#include <memory>
#include <vector>

bool EmujiBios::g_active = false;

extern void intChargeSkippedHandlerCycles(u32 raw_block_cycles);
extern void intUpdateCPUCycles();

#if defined(NW_EMUJI_BIOS_JIT) && NW_EMUJI_BIOS_JIT
static constexpr bool kEmujiRecompilerHooks = true;
#else
static constexpr bool kEmujiRecompilerHooks = false;
#endif

namespace
{
	using emuji_bios::EeContextSlot;
	using emuji_bios::EeExecMode;
	using emuji_bios::EeKernelOutcome;
	using emuji_bios::EeKernelResult;

	constexpr u32 kIntcStat = 0x1000F000, kIntcMask = 0x1000F010;
	constexpr u32 kDmacCtrl = 0x1000E000, kDmacStat = 0x1000E010;
	constexpr u32 kSif0Chcr = 0x1000C000, kSif0Qwc = 0x1000C020;
	constexpr u32 kSifRegisters[4] = {0x1000F200, 0x1000F210, 0x1000F220, 0x1000F230};
	constexpr u32 kGsImr = 0x12001010;
	constexpr u32 kTimer2 = 0x10001000, kTimer3 = 0x10001800;
	constexpr u32 kIopCommandBuffer = 0x0001E000;

	constexpr u32 kProgramEntryStatus = 0x70020c11;
	constexpr u32 kStatusIe = 1u << 0, kStatusExl = 1u << 1, kStatusErl = 1u << 2, kStatusKsu = 3u << 3;
	constexpr u32 kStatusUser = 2u << 3, kStatusIntLines = 0x0c00, kStatusEie = 1u << 16;

	constexpr u32 kEmujiBiosVersion = 0x0220;
	constexpr u32 kEmujiBiosChecksum = 0x454D554A;
	constexpr u32 kHaltPc = 0xBFC00000u + emuji_bios::StubRomLayout::kEeHalt;

	struct Region
	{
		u32 id;
		const char* zone;
		const char* tag;
	};
	constexpr Region kJapan{0, "Japan", "JP"}, kUsa{1, "USA", "US"}, kEurope{2, "Europe", "EU"}, kAsia{4, "Asia", "AS"};

	struct CpuContext
	{
		GPRregs gpr{};
		GPR_reg hi{}, lo{};
		fpuRegistersWire fpu{};
		u32 sa = 0, pc = 0, status = 0;
	};

	class CoreHost final : public emuji_bios::EeKernelHost
	{
	public:
		bool readMemory(std::uint32_t address, void* out, std::size_t bytes) override
		{
			return vtlb_memSafeReadBytes(address, out, static_cast<u32>(bytes));
		}
		bool writeMemory(std::uint32_t address, const void* in, std::size_t bytes) override
		{
			if (!vtlb_memSafeWriteBytes(address, in, static_cast<u32>(bytes)))
				return false;
			Cpu->Clear(address & ~3u, static_cast<u32>((bytes + 7) / 4));
			return true;
		}
		std::uint64_t gpr(unsigned index) override { return cpuRegs.GPR.r[index & 31].UD[0]; }
		void setGpr(unsigned index, std::uint64_t value) override
		{
			if ((index & 31) != 0)
				cpuRegs.GPR.r[index & 31].UD[0] = value;
		}
		std::uint32_t pc() override { return cpuRegs.pc; }
		void setPc(std::uint32_t pc) override { cpuRegs.pc = pc; }
		void saveContext(EeContextSlot slot) override
		{
			CpuContext& c = contexts[slot];
			c.gpr = cpuRegs.GPR;
			c.hi = cpuRegs.HI;
			c.lo = cpuRegs.LO;
			fpuRegsToWire(c.fpu);
			c.sa = cpuRegs.sa;
			c.pc = cpuRegs.pc;
			c.status = cpuRegs.CP0.n.Status.val & ~(kStatusExl | kStatusErl);
		}
		void restoreContext(EeContextSlot slot) override
		{
			const auto found = contexts.find(slot);
			if (found == contexts.end())
				return;
			const CpuContext& c = found->second;
			cpuRegs.GPR = c.gpr;
			cpuRegs.HI = c.hi;
			cpuRegs.LO = c.lo;
			fpuRegsFromWire(c.fpu);
			cpuRegs.sa = c.sa;
			cpuRegs.pc = c.pc;
			cpuRegs.CP0.n.Status.val = c.status;
		}
		void resetContext() override
		{
			std::memset(&cpuRegs.GPR, 0, sizeof(cpuRegs.GPR));
			std::memset(&cpuRegs.HI, 0, sizeof(cpuRegs.HI));
			std::memset(&cpuRegs.LO, 0, sizeof(cpuRegs.LO));
			cpuRegs.sa = 0;
			for (auto& reg : fpuRegs.fpr)
				reg.SetWord(0);
			fpuRegs.ACC.SetWord(0);
			fpuRegs.ACCflag = 0;
		}
		void setExecutionMode(EeExecMode mode) override
		{
			if (mode == EeExecMode::Exception)
			{
				cpuRegs.CP0.n.Status.val |= kStatusExl;
				return;
			}
			u32 status = cpuRegs.CP0.n.Status.val & ~(kStatusExl | kStatusErl | kStatusKsu);
			switch (mode)
			{
				case EeExecMode::UserHandler:
					status = (status & ~kStatusIe) | kStatusUser;
					break;
				case EeExecMode::Exception:
					break;
				case EeExecMode::Thread:
					status |= kStatusUser | kStatusIe;
					break;
				case EeExecMode::Handler:
					status &= ~kStatusIe;
					break;
				case EeExecMode::Idle:
					status |= kStatusIe | kStatusEie | kStatusIntLines;
					break;
			}
			cpuRegs.CP0.n.Status.val = status;
		}
		std::uint64_t cycles() override { return cpuRegs.cycle; }

		std::uint32_t intcStatus() override { return memRead32(kIntcStat); }
		void acknowledgeIntc(std::uint32_t bits) override { memWrite32(kIntcStat, bits); }
		std::uint32_t intcMask() override { return memRead32(kIntcMask); }
		void setIntcMask(std::uint32_t mask) override { memWrite32(kIntcMask, (intcMask() ^ mask) & 0x7fff); }
		std::uint32_t dmacStatus() override { return memRead32(kDmacStat) & 0xffff; }
		void acknowledgeDmac(std::uint32_t bits) override { memWrite32(kDmacStat, bits & 0xffff); }
		std::uint32_t dmacMask() override { return memRead32(kDmacStat) >> 16; }
		void setDmacMask(std::uint32_t mask) override { memWrite32(kDmacStat, ((dmacMask() ^ mask) & 0xffff) << 16); }

		void flushCache(std::uint32_t) override {}
		void setVideoMode(std::uint32_t interlace, std::uint32_t mode, std::uint32_t ffmd) override
		{
			SetVideoMode(interlace, mode);
			if (const auto r = emuji_bios::videoModeRegisters(interlace, mode, ffmd))
			{
				const std::pair<u32, u64> writes[] = {{0x12000030, r->srfsh}, {0x12000040, r->synch1}, {0x12000050, r->synch2},
					{0x12000060, r->syncv}, {0x12000010, r->smode1}, {0x12000020, r->smode2}};
				for (const auto& [address, value] : writes)
					memWrite64(address, value);
				UpdateVSyncRate(false);
			}
			else
				Note(2, "video mode without a measured display-timing row; GS timing registers left as they were");
		}
		void writeGsImr(std::uint64_t effective) override { memWrite64(kGsImr, effective); }
		std::uint64_t gsCsr() override { return memRead32(0x12001000); }
		std::optional<std::uint32_t> cop0Register(unsigned index) override
		{
			if (index == 9)
			{
				s64 incr = cpuRegs.cycle - cpuRegs.lastCOP0Cycle;
				if (incr == 0)
					incr++;
				cpuRegs.CP0.n.Count += incr;
				cpuRegs.lastCOP0Cycle = cpuRegs.cycle;
			}
			return cpuRegs.CP0.r[index & 31];
		}
		bool setCop0Register(unsigned index, std::uint32_t value) override
		{
			if (index != 16)
				return false;
			WriteCP0Config(value);
			return true;
		}
		std::optional<std::vector<std::uint8_t>> readProgramFile(const std::string& path) override
		{
			Error error;
			ElfObject elf;
			if (!cdvdLoadElf(&elf, path, false, &error))
				return std::nullopt;
			const auto data = elf.GetData();
			return std::vector<std::uint8_t>(data.begin(), data.end());
		}
		void programReplaced(const std::string& path) override
		{
			VMManager::Internal::ELFLoadingOnCPUThread(path);
			Console.WriteLn("@@NW_EMUJI_BIOS@@ program path=%s (replaced)", path.c_str());
		}
		std::uint32_t timer3Count() override { return memRead32(kTimer3) & 0xffff; }
		void setTimer3Compare(std::uint32_t compare, bool interrupt) override
		{
			memWrite32(kTimer3 + 0x20, compare & 0xffff);
			memWrite32(kTimer3 + 0x10, (memRead32(kTimer3 + 0x10) & 0xff) | (interrupt ? 0x100u : 0u) | 0x400u);
		}

		std::optional<std::uint32_t> sifRegister(std::uint32_t index) override
		{
			if (index < 1 || index > 4)
				return std::nullopt;
			return memRead32(kSifRegisters[index - 1]);
		}
		bool setSifRegister(std::uint32_t index, std::uint32_t value) override
		{
			if (index < 1 || index > 4)
				return false;
			memWrite32(kSifRegisters[index - 1], value);
			return true;
		}
		struct SifRequest { std::uint64_t ticket; std::vector<emuji_bios::SifDmaDescriptor> list; };
		std::deque<SifRequest> sif1_pending;
		std::uint64_t sif1_ticket = 0, sif1_active = 0;
		static constexpr std::size_t kSif1QueueMax = 32;
		std::optional<std::uint64_t> sifQueueDma(const std::vector<emuji_bios::SifDmaDescriptor>& list) override
		{
			if (list.empty() || list.size() > 64 || sif1_pending.size() >= kSif1QueueMax)
				return std::nullopt;
			sif1_pending.push_back({++sif1_ticket, list});
			pumpSif1();
			return sif1_ticket;
		}
		void pumpSif1()
		{
			constexpr u32 kChcr = 0x1000C400, kQwc = 0x1000C420, kTadr = 0x1000C430;
			constexpr u32 kHeaders = 0x00016000, kTags = 0x00017000;
			if (sif1_pending.empty() || (memRead32(kChcr) & 0x100))
				return;
			const SifRequest r = std::move(sif1_pending.front());
			sif1_pending.pop_front();
			for (std::size_t i = 0; i < r.list.size(); ++i)
			{
				const auto& d = r.list[i];
				const u32 header[4] = {(d.dest & 0x00ffffffu) | ((d.attr & 4) ? 0x40000000u : 0u), ((d.size + 15) / 16) * 4, 0, 0};
				const u32 hdr = kHeaders + static_cast<u32>(i) * 16;
				writeMemory(hdr, header, sizeof(header));
				const bool last = i + 1 == r.list.size();
				const u32 id_payload = last ? 0u : 3u;
				const u32 irq = (last && (d.attr & 2)) ? 0x80000000u : 0u;
				const u32 tags[8] = {1u | (3u << 28), hdr, 0, 0,
					((d.size + 15) / 16) | (id_payload << 28) | irq, DmaAddress(d.src), 0, 0};
				writeMemory(kTags + static_cast<u32>(i) * 32, tags, sizeof(tags));
			}
			memWrite32(kTadr, kTags);
			memWrite32(kQwc, 0);
			memWrite32(kChcr, 0x185);
			sif1_active = r.ticket;
		}
		emuji_bios::SifDmaState sifDmaState(std::uint64_t ticket) override
		{
			pumpSif1();
			for (const auto& r : sif1_pending)
				if (r.ticket == ticket)
					return emuji_bios::SifDmaState::Queued;
			if (ticket == sif1_active && (memRead32(0x1000C400) & 0x100))
				return emuji_bios::SifDmaState::Active;
			return emuji_bios::SifDmaState::Complete;
		}
		static u32 DmaAddress(u32 v) { return (v & 0xf0000000u) == 0x70000000u ? (0x80000000u | (v & 0x3fffu)) : (v & 0x1fffffffu); }
		void sifArmReceive() override
		{
			memWrite32(kSif0Chcr, 0);
			memWrite32(kSif0Qwc, 0);
			memWrite32(kSif0Chcr, 0x184);
		}
		void sifHaltDma() override
		{
#if defined(NW_EMUJI_BIOS_SIF_HALT) && NW_EMUJI_BIOS_SIF_HALT
			if (const u32 chcr = memRead32(kSif0Chcr); chcr & 0x100)
				memWrite32(kSif0Chcr, chcr & ~0x100u);
#else
			Note(0x6b, "SIF DMA halt is not implemented");
#endif
		}
		void kernelDiagnostic(const emuji_bios::EeKernelDiagnostic& d) override { Note(d.syscall, d.message.c_str()); }

		void Note(std::int32_t call, const char* message)
		{
			if (notes++ < 256)
				Console.Warning("@@NW_EMUJI_BIOS@@ note call=%d %s", call, message);
		}

		std::map<EeContextSlot, CpuContext> contexts;
		u32 notes = 0;

	private:
		static void SetVideoMode(u32 interlace, u32 mode)
		{
			gsIsInterlaced = interlace & 1;
			GS_VideoMode m = GS_VideoMode::Unknown;
			if (mode == 0x02)
				m = GS_VideoMode::NTSC;
			else if (mode == 0x03)
				m = GS_VideoMode::PAL;
			else if (mode >= 0x1A && mode <= 0x4B)
				m = GS_VideoMode::VESA;
			else if (mode == 0x50)
				m = GS_VideoMode::SDTV_480P;
			else if (mode == 0x51)
				m = GS_VideoMode::HDTV_1080I;
			else if (mode == 0x52)
				m = GS_VideoMode::HDTV_720P;
			else if (mode == 0x53)
				m = GS_VideoMode::SDTV_576P;
			else if (mode == 0x54)
				m = GS_VideoMode::HDTV_1080P;
			gsSetVideoMode(m);
		}
	};

	struct Counters
	{
		u64 calls = 0, interrupts = 0;
		bool seen[1024] = {};
		u32 per_number[1024] = {};
		void Call(std::int32_t number, u32 pc)
		{
			const u32 slot = static_cast<u32>(number + 512) & 1023;
			++per_number[slot];
			if (!seen[slot])
			{
				seen[slot] = true;
				Console.WriteLn("@@NW_EMUJI_BIOS@@ first call=%d pc=%08x frame_cycles=%llu", number, pc, cpuRegs.cycle);
			}
			if ((++calls & 0xffff) == 0)
				Console.WriteLn("@@NW_EMUJI_BIOS@@ totals calls=%llu interrupts=%llu", calls, interrupts);
		}
	} s_counters;

	struct CallWatch
	{
		int number = 0x7fffffff;
		int left = 6;
		bool threads = false;
		u32 thread_dumps = 0, sema_logs = 0;
		u64 threads_from = 0;
		bool armed = false;
		std::vector<u32> ram;
		u32 hw[13] = {};
		static void ReadHw(u32* out)
		{
			for (int t = 0; t < 4; ++t)
				for (int r = 0; r < 3; ++r)
					out[t * 3 + r] = memRead32(0x10000000u + t * 0x800u + r * 0x10u);
			out[12] = memRead32(kIntcMask);
		}
		void Before(std::int32_t call)
		{
			if (call != number || left <= 0)
				return;
			--left;
			ram.assign(reinterpret_cast<const u32*>(eeMem->Main), reinterpret_cast<const u32*>(eeMem->Main) + Ps2MemSize::MainRam / 4);
			ReadHw(hw);
			armed = true;
		}
		void After(u32 pc)
		{
			if (!armed)
				return;
			armed = false;
			const u32* now = reinterpret_cast<const u32*>(eeMem->Main);
			u32 changed = 0, printed = 0;
			for (u32 i = 0; i < ram.size();)
			{
				if (now[i] == ram[i])
				{
					++i;
					continue;
				}
				u32 end = i, words = 0;
				for (u32 j = i; j < ram.size() && j <= end + 4; ++j)
					if (now[j] != ram[j])
						end = j, ++words;
				changed += words;
				if (printed++ < 64)
				{
					if (end - i < 8)
						for (u32 k = i; k <= end; ++k)
							Console.WriteLn("@@NW_EMUJI_BIOS@@ watch ram %08x %08x -> %08x", k * 4, ram[k], now[k]);
					else
						Console.WriteLn("@@NW_EMUJI_BIOS@@ watch range %08x-%08x words=%u", i * 4, end * 4 + 3, words);
				}
				i = end + 1;
			}
			u32 hw_now[13];
			ReadHw(hw_now);
			Console.WriteLn("@@NW_EMUJI_BIOS@@ watch call=%d next_pc=%08x ram_words_changed=%u", number, pc, changed);
			for (int k = 0; k < 13; ++k)
				Console.WriteLn("@@NW_EMUJI_BIOS@@ watch hw%02d %08x -> %08x", k, hw[k], hw_now[k]);
		}
	} s_watch;

	bool& s_active = EmujiBios::g_active;
	bool s_charge_call_cycles = true;
	std::vector<s32> s_charge_list;
	bool s_charge_only = false;
	bool s_entry_armed = false;
	bool s_stopped = false;
	u32 s_entry = 0;
	Region s_region = kJapan;
	std::unique_ptr<CoreHost> s_host;
	std::unique_ptr<emuji_bios::EeKernel> s_kernel;
	struct StepTrace
	{
		bool parsed = false;
		u32 thread = 0, first = 0, last = 0;
		long left = 0;
		u32 store_watch = [] {
			const char* w = std::getenv("NWF_EMUJI_BIOS_STORE_WATCH");
			return w ? static_cast<u32>(std::strtoul(w, nullptr, 16)) & 0x01fffffcu : 0u;
		}();
		bool pc_watch = std::getenv("NWF_EMUJI_BIOS_PC_WATCH") != nullptr;
		void Update()
		{
			if (!parsed)
			{
				parsed = true;
				if (const char* s = std::getenv("NWF_EMUJI_BIOS_STEP"))
					std::sscanf(s, "%u,%u,%u,%ld", &thread, &first, &last, &left);
			}
			const bool who = s_kernel && (thread == 0xffff ? s_kernel->guestCallActive() :
				(s_kernel->currentThreadId() == thread && !s_kernel->guestCallActive()));
			EmujiBios::g_step_trace = store_watch || pc_watch || (left > 0 && thread && who && g_FrameCount >= first && g_FrameCount <= last);
		}
	} s_step;


	struct Peek
	{
		bool parsed = false;
		std::vector<u32> addrs, last;
		u32 logs = 0;
		void Check(const char* where)
		{
			if (!parsed)
			{
				parsed = true;
				if (const char* s = std::getenv("NWF_EMUJI_BIOS_PEEK"))
					for (const char* p = s; *p && addrs.size() < 8;)
					{
						char* end = nullptr;
						addrs.push_back(static_cast<u32>(std::strtoul(p, &end, 16)) & 0x01fffffcu);
						p = (end && *end == ',') ? end + 1 : (end && *end ? end : p + std::strlen(p));
					}
				last.assign(addrs.size(), 0xdeadbeefu);
			}
			for (size_t i = 0; i < addrs.size(); ++i)
			{
				u32 v;
				std::memcpy(&v, eeMem->Main + addrs[i], 4);
				if (v != last[i] && logs++ < 20000)
					Console.WriteLn("@@NW_EMUJI_BIOS@@ peek f=%u %s %08x %08x -> %08x th=%u guest=%d pc=%08x", g_FrameCount, where, addrs[i], last[i], v,
						s_kernel ? s_kernel->currentThreadId() : 0u, s_kernel ? static_cast<int>(s_kernel->guestCallActive()) : 0, cpuRegs.pc);
				last[i] = v;
			}
		}
	} s_peek;

	void ApplyCpuMode()
	{
		cpuUpdateOperationMode();
		cpuTestIntsAfterStatusChange();
	}

	void Stop(const std::string& why)
	{
		if (!s_stopped)
		{
			Console.Error("@@NW_EMUJI_BIOS@@ stop pc=%08x %s", cpuRegs.pc, why.c_str());
			Host::ReportErrorAsync("Emuji BIOS", fmt::format("The Emuji BIOS stopped this game: {}", why));
		}
		s_stopped = true;
		cpuRegs.CP0.n.Status.val &= ~(kStatusIe | kStatusExl | kStatusErl | kStatusKsu);
		cpuRegs.pc = kHaltPc;
		ApplyCpuMode();
	}

	void Apply(const EeKernelResult& r)
	{
		switch (r.outcome)
		{
			case EeKernelOutcome::Halted:
				Stop(fmt::format("call {}: {}", r.syscall, r.message));
				return;
			case EeKernelOutcome::Exited:
				Stop(fmt::format("the program exited with code {}", s_kernel->exitCode().value_or(0)));
				return;
			default:
				ApplyCpuMode();
				return;
		}
	}

	void SetIdentity(const Region& region)
	{
		s_region = region;
		BiosVersion = kEmujiBiosVersion;
		BiosRegion = region.id;
		BiosZone = region.zone;
		BiosDescription = fmt::format("Emuji BIOS ({})", region.zone);
		BiosSerial = "EMUJI-BIOS-M0";
		BiosChecksum = kEmujiBiosChecksum;
		BiosPath = Path::Combine(EmuFolders::Bios, fmt::format("NW-Emuji-BIOS-{}.bin", region.tag));
		NoOSD = true;
		CurrentBiosInformation = {};
	}

	Region RegionFromDisc(const std::string& serial, const std::string& video_mode)
	{
		if (serial.size() >= 4)
		{
			const std::string market = serial.substr(2, 2);
			if (market == "PS" || market == "PM" || market == "PN")
				return kJapan;
			if (market == "US")
				return kUsa;
			if (market == "ES" || market == "ED")
				return kEurope;
			if (market == "KA" || market == "AJ" || market == "AE")
				return kAsia;
		}
		return video_mode == "PAL" ? kEurope : kUsa;
	}

	void InstallTlb()
	{
		const auto& entries = emuji_bios::bootTlbEntries();
		const int count = static_cast<int>(entries.size());
		for (int slot = 0; slot < count; ++slot)
		{
			tlbs t{};
			t.PageMask.UL = entries[slot].page_mask;
			t.EntryHi.UL = entries[slot].entry_hi;
			t.EntryLo0.UL = entries[slot].entry_lo0;
			t.EntryLo1.UL = entries[slot].entry_lo1;
			if (tlb[slot].PageMask.UL == t.PageMask.UL && tlb[slot].EntryHi.UL == t.EntryHi.UL &&
				tlb[slot].EntryLo0.UL == t.EntryLo0.UL && tlb[slot].EntryLo1.UL == t.EntryLo1.UL)
				continue;
			UnmapTLB(tlb[slot], slot);
			tlb[slot] = t;
			MapTLB(tlb[slot], slot);
		}
		cpuRegs.CP0.n.Wired = count;
	}

	void Boot()
	{
		s_stopped = false;
		s_entry_armed = false;
		s_counters = {};
		s_kernel.reset();
		s_host = std::make_unique<CoreHost>();
		if (Cpu != &intCpu && !(kEmujiRecompilerHooks && Cpu == &recCpu))
		{
			Stop("the Emuji BIOS needs the EE interpreter");
			return;
		}
		Console.WriteLn("@@NW_EMUJI_BIOS@@ boot region=%s version=%04x", s_region.zone, kEmujiBiosVersion);
		s_watch = {};
		if (const char* w = std::getenv("NWF_EMUJI_BIOS_WATCH_CALL"))
			s_watch.number = std::atoi(w);
		s_watch.threads = std::getenv("NWF_EMUJI_BIOS_WATCH_THREADS") != nullptr;
		{
			const char* c = std::getenv("NWF_EMUJI_BIOS_CALL_CYCLES");
			s_charge_call_cycles = !(c && c[0] == '0');
			s_charge_list.clear();
			if (c && (!std::strncmp(c, "only:", 5) || !std::strncmp(c, "skip:", 5)))
			{
				s_charge_only = c[0] == 'o';
				for (const char* q = c + 5; *q;)
				{
					char* end = nullptr;
					const long v = std::strtol(q, &end, 0);
					if (end == q)
						break;
					s_charge_list.push_back(static_cast<s32>(v));
					q = *end == ',' ? end + 1 : end;
				}
				Console.WriteLn("@@NW_EMUJI_BIOS@@ call cycles %s %zu numbers (bisection)", s_charge_only ? "only" : "skip", s_charge_list.size());
			}
			if (!s_charge_call_cycles)
				Console.WriteLn("@@NW_EMUJI_BIOS@@ call cycles off (comparison run)");
		}
		if (s_watch.threads)
			s_watch.threads_from = std::strtoull(std::getenv("NWF_EMUJI_BIOS_WATCH_THREADS"), nullptr, 0);

		InstallTlb();
		cpuRegs.CP0.n.Config = 0x00073443;
		memWrite32(kDmacCtrl, memRead32(kDmacCtrl) | 1u);
		memWrite32(kTimer3 + 0x00, 0);
		memWrite32(kTimer3 + 0x20, 0xffff);
		memWrite32(kTimer3 + 0x10, 0x83);
		memWrite32(kTimer2 + 0x10, 0x80);
		for (const auto& v : emuji_bios::ramVectorTraps())
			s_host->writeMemory(v.address, &v.word, sizeof(v.word));
		memWrite32(0x12001000, 0x200);
		vif0Regs.cycle.cl = vif0Regs.cycle.wl = 4;
		vif1Regs.cycle.cl = vif1Regs.cycle.wl = 4;

		emuji_bios::EeKernelConfig config;
		config.syscall_table_mirror = 0x80014800u;
		{
			const bool region_jp = s_region.id == kJapan.id;
			const s32 tz = region_jp ? 540 : s_region.id == kUsa.id ? -300 : s_region.id == kAsia.id ? 480 : 0;
			const int chosen = Host::GetIntSettingValue("EmuCore", "NWEmujiLanguage", -1);
			const u32 language = (chosen >= 0 && chosen <= 7) ? static_cast<u32>(chosen) : (region_jp ? 0u : 1u);
			const int screen = Host::GetIntSettingValue("EmuCore", "NWEmujiScreen", 0);
			const u32 shape = (screen >= 0 && screen <= 2) ? static_cast<u32>(screen) : 0u;
			config.system_config = (shape << 1) | (language == 0 ? 0u : 1u << 4) | (language << 16) | ((static_cast<u32>(tz) & 0x7ffu) << 21);
			Console.WriteLn("@@NW_EMUJI_BIOS@@ system config=%08x language=%u screen=%u", config.system_config, language, shape);
		}
		s_kernel = std::make_unique<emuji_bios::EeKernel>(*s_host, config);
		if (!s_kernel->initialize())
		{
			Stop("kernel memory is not writable");
			return;
		}
		s_host->setVideoMode(1, s_region.id == kEurope.id ? 3 : 2, 1);
		s_host->setIntcMask(s_host->intcMask() | (1u << 1) | (1u << emuji_bios::ee_call::kTimerIntcCause));

		s_kernel->seedSifSystemKey(0, kIopCommandBuffer);

		std::string elf_path;
		cdvdGetDiscInfo(nullptr, &elf_path, nullptr, nullptr, nullptr, nullptr);
		if (elf_path.empty())
		{
			Stop("no PS2 boot program on this disc (the Emuji BIOS has no system menu)");
			return;
		}
		Error error;
		ElfObject elf;
		if (!cdvdLoadElf(&elf, elf_path, false, &error))
		{
			Stop(fmt::format("cannot read {}: {}", elf_path, error.GetDescription()));
			return;
		}
		VMManager::Internal::ELFLoadingOnCPUThread(elf_path);

		cpuRegs.CP0.n.Status.val = kProgramEntryStatus;
		const EeKernelResult r = s_kernel->bootElf(elf.GetData(), elf_path);
		if (r.outcome != EeKernelOutcome::ProgramStarted)
		{
			Apply(r);
			return;
		}
		s_entry = cpuRegs.pc;
		s_entry_armed = true;
		Console.WriteLn("@@NW_EMUJI_BIOS@@ program path=%s entry=%08x gp=%08x sp=%08x status=%08x", elf_path.c_str(),
			cpuRegs.pc, cpuRegs.GPR.n.gp.UL[0], cpuRegs.GPR.n.sp.UL[0], cpuRegs.CP0.n.Status.val);
		ApplyCpuMode();
	}

	void DumpIopThreads();

	void Interrupt()
	{
		cpuRegs.pc = cpuRegs.CP0.n.EPC;
		cpuRegs.CP0.n.Status.val &= ~kStatusExl;
		++s_counters.interrupts;
		if (s_watch.threads && s_counters.interrupts >= s_watch.threads_from && (s_counters.interrupts & 0x3f) == 0 && s_watch.thread_dumps++ < 40)
		{
			for (u32 id = 1; id < emuji_bios::kEeThreadMax; ++id)
				if (const auto* t = s_kernel->thread(id))
				{
					const auto c = s_host->contexts.find(id);
					Console.WriteLn("@@NW_EMUJI_BIOS@@ thread %u state=%d prio=%u wait=%u/%u wakeups=%u pc=%08x ra=%08x", id,
						static_cast<int>(t->state), t->current_priority, t->wait_type, t->wait_id, t->wakeup_count,
						c != s_host->contexts.end() ? c->second.pc : 0u, c != s_host->contexts.end() ? c->second.gpr.n.ra.UL[0] : 0u);
				}
			DumpIopThreads();
			Console.WriteLn("@@NW_EMUJI_BIOS@@ sif ee5=%08x/%08x ee6=%08x/%08x pending=%zu active=%llu ticket=%llu iop9=%08x iop10=%08x smflag=%08x",
				memRead32(0x1000C000), memRead32(0x1000C020), memRead32(0x1000C400), memRead32(0x1000C420), s_host->sif1_pending.size(),
				static_cast<unsigned long long>(s_host->sif1_active), static_cast<unsigned long long>(s_host->sif1_ticket), iopMemRead32(0x1f801528),
				iopMemRead32(0x1f801538), memRead32(0x1000F230));
			if ((s_watch.thread_dumps & 3) == 0)
				for (u32 slot = 0; slot < 1024; ++slot)
					if (s_counters.per_number[slot])
						Console.WriteLn("@@NW_EMUJI_BIOS@@ count call=%d n=%u", static_cast<int>(slot) - 512, s_counters.per_number[slot]);
			Console.WriteLn("@@NW_EMUJI_BIOS@@ threads current=%u interrupts=%llu cycle=%llu intc=%08x/%08x t3=%08x/%08x/%08x epc=%08x",
				s_kernel->currentThreadId(), s_counters.interrupts, cpuRegs.cycle, memRead32(kIntcStat), memRead32(kIntcMask),
				memRead32(kTimer3), memRead32(kTimer3 + 0x10), memRead32(kTimer3 + 0x20), cpuRegs.pc);
		}
		{
			static long timer_left = std::getenv("NWF_EMUJI_BIOS_TIMER_LOG") ? std::strtol(std::getenv("NWF_EMUJI_BIOS_TIMER_LOG"), nullptr, 10) : 0;
			const u32 pending = memRead32(kIntcStat) & memRead32(kIntcMask);
			if (timer_left > 0 && (pending & 0x1c00))
			{
				--timer_left;
				Console.WriteLn("@@NW_EMUJI_BIOS@@ timer f=%u causes=%x th=%u epc=%08x t1=%04x/%x/%04x t2=%04x/%x/%04x t3=%04x/%x/%04x", g_FrameCount,
					pending, s_kernel->currentThreadId(), cpuRegs.pc, memRead32(0x10000800), memRead32(0x10000810), memRead32(0x10000820),
					memRead32(kTimer2), memRead32(kTimer2 + 0x10), memRead32(kTimer2 + 0x20),
					memRead32(kTimer3), memRead32(kTimer3 + 0x10), memRead32(kTimer3 + 0x20));
			}
		}
		s_peek.Check("int");
		s_host->pumpSif1();
		Apply(s_kernel->interrupt());
		s_step.Update();
	}

	struct IopContext
	{
		GPRRegs gpr{};
		u32 pc = 0, status = 0;
	};

	class IopHost final : public emuji_bios::IopKernelHost
	{
	public:
		std::uint8_t* ram() override { return iopMem->Main; }
		void codeWritten(std::uint32_t address, std::uint32_t bytes) override { psxCpu->Clear(address, (bytes + 3) / 4); }
		std::uint32_t gpr(unsigned index) override { return psxRegs.GPR.r[index & 31]; }
		void setGpr(unsigned index, std::uint32_t value) override
		{
			if (index & 31)
				psxRegs.GPR.r[index & 31] = value;
		}
		std::uint32_t pc() override { return psxRegs.pc; }
		void setPc(std::uint32_t pc) override { psxRegs.pc = pc; }
		std::uint32_t status() override { return psxRegs.CP0.n.Status; }
		void setStatus(std::uint32_t status) override
		{
			psxRegs.CP0.n.Status = status;
			if (status & 1)
				iopTestIntc();
		}
		std::uint32_t epc() override { return psxRegs.CP0.n.EPC; }
		std::uint32_t cause() override { return psxRegs.CP0.n.Cause; }
		void saveContext(std::uint32_t slot) override { contexts[slot] = {psxRegs.GPR, psxRegs.pc, psxRegs.CP0.n.Status}; }
		void restoreContext(std::uint32_t slot) override
		{
			const auto it = contexts.find(slot);
			if (it == contexts.end())
				return;
			psxRegs.GPR = it->second.gpr;
			psxRegs.pc = it->second.pc;
			setStatus(it->second.status);
		}
		void dropContext(std::uint32_t slot) override { contexts.erase(slot); }
		std::uint32_t hwRead32(std::uint32_t address) override { return iopMemRead32(address); }
		void hwWrite32(std::uint32_t address, std::uint32_t value) override { iopMemWrite32(address, value); }
		std::uint64_t cycles() override { return psxRegs.cycle; }
		std::optional<std::vector<std::uint8_t>> readDiscFile(const std::string& path) override
		{
			std::string name = path.substr(path.find(':') + 1);
			while (!name.empty() && (name.front() == '\\' || name.front() == '/'))
				name.erase(0, 1);
			if (const auto semi = name.find(';'); semi != std::string::npos)
				name.resize(semi);
			for (char& c : name)
				if (c == '\\')
					c = '/';
			IsoReader iso;
			std::vector<u8> data;
			if (name.empty() || !iso.Open(nullptr) || !iso.ReadFile(name, &data, nullptr))
				return std::nullopt;
			return data;
		}
		bool writeEeMemory(std::uint32_t address, const void* in, std::size_t bytes) override
		{
			if (address >= Ps2MemSize::MainRam || bytes > Ps2MemSize::MainRam - address)
				return false;
			std::memcpy(eeMem->Main + address, in, bytes);
			Cpu->Clear(address & ~3u, static_cast<u32>((bytes + 7) / 4));
			return true;
		}
		std::uint32_t lineCycles() override { return gsVideoMode == GS_VideoMode::PAL ? 2359u : 2343u; }
		void log(const std::string& text) override
		{
			if (logs++ < 2000)
				Console.WriteLn("@@NW_EMUJI_BIOS@@ iop %s", text.c_str());
		}
		std::map<std::uint32_t, IopContext> contexts;
		u32 logs = 0;
	};

	std::unique_ptr<IopHost> s_iop_host;
	std::unique_ptr<emuji_bios::IopKernel> s_iop;
	bool s_iop_stopped = false;

	void DumpIopThreads()
	{
		if (!s_iop)
			return;
		for (const auto& [id, t] : s_iop->threads_)
		{
			const auto c = s_iop_host->contexts.find(id);
			Console.WriteLn("@@NW_EMUJI_BIOS@@ iopthread %u state=%d wait=%d/%08x prio=%u pc=%08x ra=%08x", id, static_cast<int>(t.state),
				static_cast<int>(t.wait), t.wait_id, t.prio, c != s_iop_host->contexts.end() ? c->second.pc : 0u,
				c != s_iop_host->contexts.end() ? c->second.gpr.n.ra : 0u);
		}
		Console.WriteLn("@@NW_EMUJI_BIOS@@ iophw istat=%08x imask=%08x cdvd n=%02x s=%02x istat=%02x dma3 chcr=%08x madr=%08x bcr=%08x dicr=%08x iop_pc=%08x",
			iopMemRead32(0x1f801070), iopMemRead32(0x1f801074), iopMemRead8(0x1f402005),
			iopMemRead8(0x1f40200a), iopMemRead8(0x1f402008), iopMemRead32(0x1f8010b8), iopMemRead32(0x1f8010b0),
			iopMemRead32(0x1f8010b4), iopMemRead32(0x1f8010f4), psxRegs.pc);
		static u32 dumps = 0;
		if ((dumps++ & 3) == 0)
			for (std::size_t i = 0; i < s_iop->service_calls_.size() && i < s_iop->services_.size(); ++i)
				if (s_iop->service_calls_[i])
					Console.WriteLn("@@NW_EMUJI_BIOS@@ iopcount %s #%u n=%llu", s_iop->services_[i].lib.c_str(), s_iop->services_[i].ordinal,
						static_cast<unsigned long long>(s_iop->service_calls_[i]));
	}

	void IopStop(const std::string& why)
	{
		if (!s_iop_stopped)
		{
			Console.Error("@@NW_EMUJI_BIOS@@ iop stop pc=%08x %s", psxRegs.pc, why.c_str());
			Host::ReportErrorAsync("Emuji BIOS", fmt::format("The Emuji BIOS IOP kernel stopped: {}", why));
		}
		s_iop_stopped = true;
		psxRegs.CP0.n.Status &= ~1u;
		psxRegs.pc = 0xBFC00000u + emuji_bios::StubRomLayout::kIopParkVector;
	}

	std::string FirstBootImage(IopHost& host)
	{
		std::string elf_path;
		cdvdGetDiscInfo(nullptr, &elf_path, nullptr, nullptr, nullptr, nullptr);
		if (elf_path.empty())
			return {};
		const auto elf = host.readDiscFile(elf_path);
		if (!elf)
			return {};
		std::string upper(reinterpret_cast<const char*>(elf->data()), elf->size());
		for (char& c : upper)
			c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
		const std::string_view text(upper);
		auto ok = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == ';' || c == ':' || c == '\\'; };
		std::vector<std::string> folders{"cdrom0:\\"};
		for (std::size_t at = text.find("CDROM0:\\"); at != std::string_view::npos; at = text.find("CDROM0:\\", at + 8))
		{
			std::size_t end = at;
			while (end < text.size() && ok(text[end]))
				++end;
			const std::string_view path = text.substr(at, end - at);
			const std::size_t slash = path.rfind('\\');
			const std::string folder = "cdrom0:" + std::string(path.substr(7, slash + 1 - 7));
			if (std::find(folders.begin(), folders.end(), folder) == folders.end())
				folders.push_back(folder);
		}
		if (IsoReader iso; iso.Open(nullptr))
			for (const std::string& entry : iso.GetFilesInDirectory(""))
			{
				const std::string name = entry.substr(std::min(entry.find_first_not_of('/'), entry.size()));
				if (name.empty() || !iso.DirectoryExists(name))
					continue;
				std::string folder = "cdrom0:\\" + name + "\\";
				for (std::size_t i = 7; i < folder.size(); ++i)
					folder[i] = static_cast<char>(std::toupper(static_cast<unsigned char>(folder[i])));
				if (std::find(folders.begin(), folders.end(), folder) == folders.end())
					folders.push_back(folder);
			}
		auto scan = [&](std::string_view key, bool check_header) -> std::string {
			for (std::size_t at = text.find(key); at != std::string_view::npos; at = text.find(key, at + key.size()))
			{
				std::size_t begin = at, end = at;
				while (begin > 0 && ok(text[begin - 1]))
					--begin;
				while (end < text.size() && ok(text[end]))
					++end;
				std::string name(text.substr(begin, end - begin));
				if (name.find(".IMG") == std::string::npos)
					continue;
				if (name.find(';') == std::string::npos)
					name += ";1";
				std::vector<std::string> tries;
				if (name.find(':') != std::string::npos)
					tries.push_back(name);
				else
					for (const std::string& folder : folders)
						tries.push_back(folder + name);
				for (const std::string& path : tries)
				{
					const auto file = host.readDiscFile(path);
					if (file && (!check_header || (file->size() >= 16 && std::memcmp(file->data(), "RESET\0", 6) == 0)))
						return path;
				}
			}
			return {};
		};
		if (std::string name = scan("IOPRP", false); !name.empty())
			return name;
		if (std::string name = scan(".IMG", true); !name.empty())
			return name;
		std::string best;
		int best_number = -1;
		if (IsoReader iso; iso.Open(nullptr))
			for (const std::string& folder : folders)
			{
				std::string dir = folder.substr(std::min<std::size_t>(8, folder.size()));
				while (!dir.empty() && (dir.back() == '\\' || dir.back() == '/'))
					dir.pop_back();
				for (std::string entry : iso.GetFilesInDirectory(dir))
				{
					entry = entry.substr(entry.find_last_of('/') == std::string::npos ? 0 : entry.find_last_of('/') + 1);
					std::string upper = entry;
					for (char& c : upper)
						c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
					if (upper.rfind("IOPRP", 0) != 0 || upper.find(".IMG") == std::string::npos)
						continue;
					int number = 0;
					for (std::size_t i = 5; i < upper.size() && std::isdigit(static_cast<unsigned char>(upper[i])); ++i)
						number = number * 10 + (upper[i] - '0');
					if (number <= best_number)
						continue;
					std::string path = folder + upper;
					if (path.find(';') == std::string::npos)
						path += ";1";
					const auto file = host.readDiscFile(path);
					if (file && file->size() >= 16 && std::memcmp(file->data(), "RESET\0", 6) == 0)
					{
						best = path;
						best_number = number;
					}
				}
			}
		return best;
	}

	void AttachIopDiagnostics(emuji_bios::IopKernel& iop)
	{
		iop.on_event = [](const emuji_bios::IopKernelEvent& e) {
			Console.WriteLn("@@NW_EMUJI_BIOS@@ iop event %s %08x %08x %08x %s cycle=%llu", e.kind.c_str(), e.a, e.b, e.c, e.text.c_str(),
				static_cast<unsigned long long>(psxRegs.cycle));
		};
		if (const char* t = std::getenv("NWF_EMUJI_BIOS_TRACE_IOP"))
		{
			char* end = nullptr;
			iop.trace_services_left = std::strtoull(t, &end, 0);
			if (end && *end == ',')
				iop.trace_services_from = std::strtoull(end + 1, nullptr, 0);
		}
	}

	void IopBoot()
	{
		s_iop_stopped = false;
		s_iop.reset();
		s_iop_host = std::make_unique<IopHost>();
		emuji_bios::IopKernelConfig config;
		config.first_boot_image = FirstBootImage(*s_iop_host);
		s_iop = std::make_unique<emuji_bios::IopKernel>(*s_iop_host, config);
		Console.WriteLn("@@NW_EMUJI_BIOS@@ iop boot image=%s", config.first_boot_image.c_str());
		AttachIopDiagnostics(*s_iop);
		const auto r = s_iop->boot();
		if (r.outcome == emuji_bios::IopKernelOutcome::Halted)
			IopStop(r.message);
	}

	void Exception()
	{
		const u32 cause = cpuRegs.CP0.n.Cause;
		const u32 epc = cpuRegs.CP0.n.EPC;
		Stop(fmt::format("unhandled CPU exception code {} at {:08x} (bad address {:08x})", (cause >> 2) & 31, epc,
			cpuRegs.CP0.n.BadVAddr));
	}
}

namespace
{
	constexpr u32 kStateMagic = 0x534A4D45;
	constexpr u32 kStateVersion = 1;
	constexpr u32 kHostSection = 0x54534F48, kEeSection = 0x4E4B4545, kIopSection = 0x4B504F49;
	constexpr size_t kMaxContexts = 4096, kMaxSifRequests = 256;

	u32 Fnv(const void* data, size_t bytes, u32 h = 2166136261u)
	{
		const u8* p = static_cast<const u8*>(data);
		for (size_t i = 0; i < bytes; ++i)
			h = (h ^ p[i]) * 16777619u;
		return h;
	}

	class LayoutEeHost final : public emuji_bios::EeKernelHost
	{
	public:
		std::vector<u8> ram = std::vector<u8>(0x40000, 0);
		bool readMemory(std::uint32_t address, void* out, std::size_t bytes) override
		{
			const u32 p = address & 0x1fffffffu;
			if (p + bytes > ram.size())
				std::memset(out, 0, bytes);
			else
				std::memcpy(out, ram.data() + p, bytes);
			return true;
		}
		bool writeMemory(std::uint32_t address, const void* in, std::size_t bytes) override
		{
			const u32 p = address & 0x1fffffffu;
			if (p + bytes <= ram.size())
				std::memcpy(ram.data() + p, in, bytes);
			return true;
		}
		std::uint64_t gpr(unsigned) override { return 0; }
		void setGpr(unsigned, std::uint64_t) override {}
		std::uint32_t pc() override { return 0; }
		void setPc(std::uint32_t) override {}
		void saveContext(EeContextSlot) override {}
		void restoreContext(EeContextSlot) override {}
		void resetContext() override {}
		void setExecutionMode(EeExecMode) override {}
		std::uint64_t cycles() override { return 0; }
		std::uint32_t intcStatus() override { return 0; }
		void acknowledgeIntc(std::uint32_t) override {}
		std::uint32_t intcMask() override { return 0; }
		void setIntcMask(std::uint32_t) override {}
		std::uint32_t dmacStatus() override { return 0; }
		void acknowledgeDmac(std::uint32_t) override {}
		std::uint32_t dmacMask() override { return 0; }
		void setDmacMask(std::uint32_t) override {}
		void flushCache(std::uint32_t) override {}
		void setVideoMode(std::uint32_t, std::uint32_t, std::uint32_t) override {}
		void writeGsImr(std::uint64_t) override {}
		std::optional<std::uint32_t> sifRegister(std::uint32_t) override { return 0u; }
		bool setSifRegister(std::uint32_t, std::uint32_t) override { return true; }
		std::optional<std::uint64_t> sifQueueDma(const std::vector<emuji_bios::SifDmaDescriptor>&) override { return std::nullopt; }
		emuji_bios::SifDmaState sifDmaState(std::uint64_t) override { return emuji_bios::SifDmaState::Complete; }
		void sifArmReceive() override {}
		void sifHaltDma() override {}
	};

	class LayoutIopHost final : public emuji_bios::IopKernelHost
	{
	public:
		std::vector<u8> mem = std::vector<u8>(emuji_bios::kIopRamBytes, 0);
		std::uint8_t* ram() override { return mem.data(); }
		void codeWritten(std::uint32_t, std::uint32_t) override {}
		std::uint32_t gpr(unsigned) override { return 0; }
		void setGpr(unsigned, std::uint32_t) override {}
		std::uint32_t pc() override { return 0; }
		void setPc(std::uint32_t) override {}
		std::uint32_t status() override { return 0; }
		void setStatus(std::uint32_t) override {}
		std::uint32_t epc() override { return 0; }
		std::uint32_t cause() override { return 0; }
		void saveContext(std::uint32_t) override {}
		void restoreContext(std::uint32_t) override {}
		void dropContext(std::uint32_t) override {}
		std::uint32_t hwRead32(std::uint32_t) override { return 0; }
		void hwWrite32(std::uint32_t, std::uint32_t) override {}
		std::uint64_t cycles() override { return 0; }
		std::optional<std::vector<std::uint8_t>> readDiscFile(const std::string&) override { return std::nullopt; }
	};

	u32 LayoutFingerprint()
	{
		static const u32 value = [] {
			const std::vector<u8> rom = emuji_bios::buildStubRom(Ps2MemSize::Rom + Ps2MemSize::Rom1 + Ps2MemSize::Rom2);
			u32 h = Fnv(rom.data(), rom.size());
			{
				LayoutEeHost host;
				emuji_bios::EeKernelConfig config;
				config.syscall_table_mirror = 0x80014800u;
				emuji_bios::EeKernel kernel(host, config);
				kernel.initialize();
				h = Fnv(host.ram.data(), host.ram.size(), h);
			}
			{
				auto host = std::make_unique<LayoutIopHost>();
				emuji_bios::IopKernel kernel(*host);
				kernel.writeVectors();
				h = Fnv(host->mem.data(), 0x2000, h);
			}
			return h;
		}();
		return value;
	}

	const Region* RegionById(u32 id)
	{
		for (const Region* r : {&kJapan, &kUsa, &kEurope, &kAsia})
			if (r->id == id)
				return r;
		return nullptr;
	}

	void WriteEeContext(emuji_bios::StateWriter& w, const CpuContext& c)
	{
		for (const GPR_reg& r : c.gpr.r)
		{
			w.u64(r.UD[0]);
			w.u64(r.UD[1]);
		}
		for (const GPR_reg* r : {&c.hi, &c.lo})
		{
			w.u64(r->UD[0]);
			w.u64(r->UD[1]);
		}
		for (int i = 0; i < 32; ++i)
			w.u32(c.fpu.fpr[i]);
		for (int i = 0; i < 32; ++i)
			w.u32(c.fpu.fprc[i]);
		w.u32(c.fpu.ACC);
		w.u32(c.fpu.ACCflag);
		w.u32(c.sa);
		w.u32(c.pc);
		w.u32(c.status);
	}

	CpuContext ReadEeContext(emuji_bios::StateReader& r)
	{
		CpuContext c;
		for (GPR_reg& g : c.gpr.r)
		{
			g.UD[0] = r.u64();
			g.UD[1] = r.u64();
		}
		for (GPR_reg* g : {&c.hi, &c.lo})
		{
			g->UD[0] = r.u64();
			g->UD[1] = r.u64();
		}
		for (int i = 0; i < 32; ++i)
			c.fpu.fpr[i] = r.u32();
		for (int i = 0; i < 32; ++i)
			c.fpu.fprc[i] = r.u32();
		c.fpu.ACC = r.u32();
		c.fpu.ACCflag = r.u32();
		c.sa = r.u32();
		c.pc = r.u32();
		c.status = r.u32();
		return c;
	}

	struct StagedState
	{
		bool stopped = false, entry_armed = false, iop_stopped = false;
		u32 entry = 0;
		Region region = kJapan;
		std::unique_ptr<CoreHost> host;
		std::unique_ptr<emuji_bios::EeKernel> kernel;
		std::unique_ptr<IopHost> iop_host;
		std::unique_ptr<emuji_bios::IopKernel> iop;
	};
	std::unique_ptr<StagedState> s_staged;
}

bool EmujiBios::g_step_trace = std::getenv("NWF_EMUJI_BIOS_STORE_WATCH") != nullptr || std::getenv("NWF_EMUJI_BIOS_PC_WATCH") != nullptr;

void EmujiBios::TraceStep(unsigned pc, unsigned code)
{
	static const std::vector<u32> pc_watch = [] {
		std::vector<u32> v;
		if (const char* w = std::getenv("NWF_EMUJI_BIOS_PC_WATCH"))
			for (const char* p = w; *p;)
			{
				char* end = nullptr;
				v.push_back(static_cast<u32>(std::strtoul(p, &end, 16)));
				p = (end && *end == ',') ? end + 1 : (end && *end ? end : p + std::strlen(p));
			}
		return v;
	}();
	static u32 follow = 0;
	if (!pc_watch.empty())
	{
		if (follow && pc >= 0x00100000u && pc < 0x80000000u)
		{
			--follow;
			const u32 op = code >> 26;
			const bool load = (op >= 0x20 && op <= 0x27) || op == 0x37 || op == 0x1e;
			const u32 addr = cpuRegs.GPR.r[(code >> 21) & 31].UL[0] + static_cast<u32>(static_cast<s32>(static_cast<s16>(code & 0xffff)));
			u32 value = 0;
			if (load && (addr >> 28) != 7 && (addr & 0x1fffffffu) < Ps2MemSize::MainRam)
				std::memcpy(&value, eeMem->Main + ((addr & 0x1fffffffu) & ~3u), 4);
			Console.WriteLn("@@NW_PCF@@ pc=%08x c=%08x%s a=%08x v=%08x", pc, code, load ? " L" : "", load ? addr : 0u, value);
		}
		if (pc >= 0x00100000u && pc < 0x80000000u && std::find(pc_watch.begin(), pc_watch.end(), pc) != pc_watch.end())
		{
			static u32 logs = 0;
			static const u32 follow_n = std::getenv("NWF_EMUJI_BIOS_PC_FOLLOW") ? std::strtoul(std::getenv("NWF_EMUJI_BIOS_PC_FOLLOW"), nullptr, 0) : 0;
			if (logs < 40) follow = follow_n;
			if (logs++ < 3000)
				Console.WriteLn("@@NW_PCW@@ f=%u pc=%08x a0=%08x a1=%08x a2=%08x ra=%08x th=%u", g_FrameCount, pc, cpuRegs.GPR.n.a0.UL[0],
					cpuRegs.GPR.n.a1.UL[0], cpuRegs.GPR.n.a2.UL[0], cpuRegs.GPR.n.ra.UL[0], (s_active && s_kernel) ? s_kernel->currentThreadId() : 0u);
		}
		if (!s_step.store_watch)
			return;
	}
	if (s_step.store_watch)
	{
		const u32 op = code >> 26;
		if (!((op >= 0x28 && op <= 0x2b) || op == 0x2e || op == 0x3f || op == 0x1f))
			return;
		const u32 addr = cpuRegs.GPR.r[(code >> 21) & 31].UL[0] + static_cast<u32>(static_cast<s32>(static_cast<s16>(code & 0xffff)));
		if (((addr & 0x1fffffffu) & ~15u) != (s_step.store_watch & ~15u))
			return;
		if (pc >= 0x80000000u || pc < 0x00100000u)
			return;
		static u32 logs = 0;
		if (logs++ < 2000)
			Console.WriteLn("@@NW_STORE@@ f=%u pc=%08x c=%08x a=%08x v=%08x th=%u", g_FrameCount, pc, code, addr,
				cpuRegs.GPR.r[(code >> 16) & 31].UL[0], (s_active && s_kernel) ? s_kernel->currentThreadId() : 0u);
		return;
	}
	if (--s_step.left <= 0)
		g_step_trace = false;
	if (pc >= 0x80000000u || (!s_active && pc < 0x00100000u))
		return;
	const u32 op = code >> 26;
	const bool load = (op >= 0x20 && op <= 0x27) || op == 0x37 || op == 0x1e || op == 0x31 || op == 0x1a || op == 0x1b;
	const bool store = (op >= 0x28 && op <= 0x2b) || op == 0x2e || op == 0x3f || op == 0x1f || op == 0x39;
	if (!load && !store)
	{
		Console.WriteLn("@@NW_STEP@@ f=%u pc=%08x c=%08x", g_FrameCount, pc, code);
		return;
	}
	const u32 addr = cpuRegs.GPR.r[(code >> 21) & 31].UL[0] + static_cast<u32>(static_cast<s32>(static_cast<s16>(code & 0xffff)));
	u32 value = 0;
	const u32 phys = addr & 0x1fffffffu;
	const bool ram = (addr >> 28) != 7 && phys < Ps2MemSize::MainRam;
	if (load && ram)
		std::memcpy(&value, eeMem->Main + (phys & ~3u), 4);
	if (store)
		value = cpuRegs.GPR.r[(code >> 16) & 31].UL[0];
	Console.WriteLn("@@NW_STEP@@ f=%u pc=%08x c=%08x %s a=%08x v=%08x", g_FrameCount, pc, code, load ? "L" : "S", addr, value);
}

bool EmujiBios::IsSelected()
{
	const char* env = std::getenv("NWF_EMUJI_BIOS");
	if (!((env && env[0] == '1') || Host::GetBoolSettingValue("EmuCore", "NWEmujiBios", true)))
		return false;
	if (!kEmujiRecompilerHooks && (EmuConfig.Cpu.Recompiler.EnableEE || EmuConfig.Cpu.Recompiler.EnableIOP))
	{
		Console.Warning("@@NW_EMUJI_BIOS@@ not used for this boot: it needs the EE and IOP interpreters");
		return false;
	}
	return true;
}

BIOSLoadResult EmujiBios::LoadBiosOrStub(std::string* path_out)
{
	s_active = false;
	s_staged.reset();
	s_kernel.reset();
	s_host.reset();
	s_iop.reset();
	s_iop_host.reset();
	if (!IsSelected())
		return LoadBIOS(path_out);

	pxAssertMsg(eeMem->ROM, "PS2 system memory has not been initialized yet.");
	BiosRom = emuji_bios::buildStubRom(Ps2MemSize::Rom + Ps2MemSize::Rom1 + Ps2MemSize::Rom2);
	SetIdentity(kJapan);
	if (!FileSystem::DirectoryExists(EmuFolders::Bios.c_str()))
		FileSystem::EnsureDirectoryExists(EmuFolders::Bios.c_str(), true);
	s_active = true;
	if (path_out)
		*path_out = BiosPath;
	Console.WriteLn("@@NW_EMUJI_BIOS@@ stub_rom bytes=%zu (no console firmware)", BiosRom.size());
	return BIOSLoadResult::Loaded;
}

void EmujiBios::OnDiscIdentified(const std::string& serial, const std::string& video_mode)
{
	if (!s_active)
		return;
	SetIdentity(RegionFromDisc(serial, video_mode));
	cdvdLoadNVRAM();
	Console.WriteLn("@@NW_EMUJI_BIOS@@ disc serial=%s mode=%s region=%s", serial.c_str(), video_mode.c_str(), s_region.zone);
}

void EmujiBios::Syscall()
{
	if (const auto trap = emuji_bios::decodeTrapCode(cpuRegs.code >> 6))
	{
		switch (*trap)
		{
			case emuji_bios::Trap::Boot: Boot(); break;
			case emuji_bios::Trap::Interrupt:
				if (s_kernel)
					Interrupt();
				else
					Stop("interrupt before the kernel started");
				break;
			case emuji_bios::Trap::Exception: Exception(); break;
		}
		return;
	}
	if (!s_kernel || s_stopped)
	{
		Stop("system call before the kernel started");
		return;
	}
	if (cpuRegs.branch)
	{
		Stop("system call in a branch delay slot");
		return;
	}
	s_peek.Check("call");
	s_host->pumpSif1();
	s_counters.Call(static_cast<std::int32_t>(cpuRegs.GPR.n.v1.UL[0]), cpuRegs.pc - 4);
	if (s_watch.threads)
	{
		const s32 n = static_cast<s32>(cpuRegs.GPR.n.v1.UL[0]);
		const s32 m = n < 0 ? -n : n;
		if (((m >= 0x40 && m <= 0x48) || (m >= 0x20 && m <= 0x36) || m == 0xfc || m == 0xfd) && s_watch.sema_logs++ < 3000)
			Console.WriteLn("@@NW_EMUJI_BIOS@@ sc %d a0=%x a1=%x pc=%08x th=%u cyc=%llu", n, cpuRegs.GPR.n.a0.UL[0], cpuRegs.GPR.n.a1.UL[0],
				cpuRegs.pc - 4, s_kernel->currentThreadId(), cpuRegs.cycle);
	}
	{
		static long seq_left = std::getenv("NWF_EMUJI_BIOS_SEQ") ? std::strtol(std::getenv("NWF_EMUJI_BIOS_SEQ"), nullptr, 10) : 0;
		static const u32 seq_from = std::getenv("NWF_EMUJI_BIOS_SEQ_FROM") ? std::strtoul(std::getenv("NWF_EMUJI_BIOS_SEQ_FROM"), nullptr, 10) : 0;
		const s32 n = static_cast<s32>(cpuRegs.GPR.n.v1.UL[0]);
		const u32 m = static_cast<u32>(n < 0 ? -n : n);
		if (seq_left > 0 && g_FrameCount >= seq_from && ((m >= 0x20 && m <= 0x48) || m >= 0xFC))
		{
			--seq_left;
			Console.WriteLn("@@NW_EE_SEQ@@ f=%u n=%s0x%02x a0=%x a1=%x pc=%08x th=%u", g_FrameCount, n < 0 ? "-" : "", m,
				cpuRegs.GPR.n.a0.UL[0], cpuRegs.GPR.n.a1.UL[0], cpuRegs.pc - 4, s_kernel->currentThreadId());
		}
	}
	s_watch.After(cpuRegs.pc - 4);
	s_watch.Before(static_cast<std::int32_t>(cpuRegs.GPR.n.v1.UL[0]));
	static const std::vector<s32> traced = [] {
		std::vector<s32> v;
		if (const char* t = std::getenv("NWF_EMUJI_BIOS_TRACE_CALLS"))
			for (const char* p = t; *p;)
			{
				char* end = nullptr;
				v.push_back(static_cast<s32>(std::strtol(p, &end, 0)));
				p = (end && *end == ',') ? end + 1 : (end && *end ? end : p + std::strlen(p));
			}
		return v;
	}();
	static u32 traced_left = 4000;
	static const u64 traced_from = std::getenv("NWF_EMUJI_BIOS_TRACE_FROM") ? std::strtoull(std::getenv("NWF_EMUJI_BIOS_TRACE_FROM"), nullptr, 0) : 0;
	const s32 number = static_cast<s32>(cpuRegs.GPR.n.v1.UL[0]);
	const bool trace = !traced.empty() && traced_left && cpuRegs.cycle >= traced_from &&
		(traced[0] == -1 || std::find(traced.begin(), traced.end(), number < 0 ? -number : number) != traced.end());
	const u32 call_pc = cpuRegs.pc - 4, a0 = cpuRegs.GPR.n.a0.UL[0], a1 = cpuRegs.GPR.n.a1.UL[0], a2 = cpuRegs.GPR.n.a2.UL[0],
			  a3 = cpuRegs.GPR.n.a3.UL[0];
	const EeKernelResult result = s_kernel->syscall(call_pc);
	Apply(result);
	if (result.cycles && s_charge_call_cycles &&
		(s_charge_list.empty() || s_charge_only == (std::find(s_charge_list.begin(), s_charge_list.end(), number) != s_charge_list.end())))
	{
		intChargeSkippedHandlerCycles(result.cycles * 8);
		static const bool no_flush = std::getenv("NWF_EMUJI_BIOS_CALL_CYCLES_NOFLUSH") != nullptr;
		if (!no_flush)
			intUpdateCPUCycles();
	}
	s_step.Update();
	if (trace)
	{
		--traced_left;
		Console.WriteLn("@@NW_EMUJI_BIOS@@ trace call=%d a=%x,%x,%x,%x pc=%08x v0=%x next_pc=%08x th=%u cyc=%llu", number, a0, a1, a2, a3,
			call_pc, cpuRegs.GPR.n.v0.UL[0], cpuRegs.pc, s_kernel->currentThreadId(), cpuRegs.cycle);
	}
	return;
}

bool EmujiBios::HandleIopSyscallActive()
{
	const u32 code = (psxRegs.code >> 6) & 0xFFFFF;
	if (code == (emuji_bios::kTrapCodeBase | static_cast<u32>(emuji_bios::Trap::Boot)))
	{
		IopBoot();
		return true;
	}
	if ((code & 0xFF000u) != emuji_bios::kIopTrapCodeBase)
		return false;
	if (!s_iop || s_iop_stopped)
	{
		IopStop("IOP trap before the IOP kernel started");
		return true;
	}
	const auto r = s_iop->trap(code & 0xFFF);
	if (r.outcome == emuji_bios::IopKernelOutcome::Halted)
		IopStop(r.message);
	return true;
}

#if defined(NW_EMUJI_BIOS_SIF1_DRAIN) && NW_EMUJI_BIOS_SIF1_DRAIN
void EmujiBios::Sif1Completed()
{
	if (s_host && !s_stopped)
		s_host->pumpSif1();
}
#endif

bool EmujiBios::BootEntryReached()
{
	if (!s_entry_armed || cpuRegs.pc != s_entry)
		return false;
	s_entry_armed = false;
	return true;
}

bool EmujiBios::SaveState(std::vector<std::uint8_t>* out, std::string* error)
{
	if (!s_active)
	{
		*error = "the Emuji BIOS is not running";
		return false;
	}
	emuji_bios::StateWriter w;
	w.u32(kStateMagic);
	w.u32(kStateVersion);
	w.u32(LayoutFingerprint());

	const size_t host = w.begin(kHostSection);
	w.flag(s_stopped);
	w.flag(s_entry_armed);
	w.flag(s_iop_stopped);
	w.u32(s_entry);
	w.u32(s_region.id);
	w.flag(s_host != nullptr);
	if (s_host)
	{
		w.count(s_host->contexts.size());
		for (const auto& [slot, c] : s_host->contexts)
		{
			w.u32(slot);
			WriteEeContext(w, c);
		}
		w.count(s_host->sif1_pending.size());
		for (const auto& request : s_host->sif1_pending)
		{
			w.u64(request.ticket);
			w.count(request.list.size());
			for (const auto& d : request.list)
				for (const u32 v : {d.src, d.dest, d.size, d.attr})
					w.u32(v);
		}
		w.u64(s_host->sif1_ticket);
		w.u64(s_host->sif1_active);
	}
	w.flag(s_iop_host != nullptr);
	if (s_iop_host)
	{
		w.count(s_iop_host->contexts.size());
		for (const auto& [slot, c] : s_iop_host->contexts)
		{
			w.u32(slot);
			for (const u32 v : c.gpr.r)
				w.u32(v);
			w.u32(c.pc);
			w.u32(c.status);
		}
	}
	w.end(host);

	const size_t ee = w.begin(kEeSection);
	w.flag(s_kernel != nullptr);
	if (s_kernel)
		s_kernel->saveState(w);
	w.end(ee);

	const size_t iop = w.begin(kIopSection);
	w.flag(s_iop != nullptr);
	if (s_iop)
		s_iop->saveState(w);
	w.end(iop);

	*out = std::move(w.data());
	return true;
}

bool EmujiBios::StageState(const std::uint8_t* data, std::size_t size, std::string* error)
{
	s_staged.reset();
	if (!s_active)
	{
		*error = "the Emuji BIOS is not running";
		return false;
	}
	emuji_bios::StateReader r(data, size);
	const u32 magic = r.u32(), version = r.u32(), layout = r.u32();
	if (!r.ok() || magic != kStateMagic)
	{
		*error = "the Emuji BIOS part of this state is damaged";
		return false;
	}
	if (version != kStateVersion || layout != LayoutFingerprint())
	{
		*error = "this state was saved by another version of the Emuji BIOS";
		return false;
	}

	auto st = std::make_unique<StagedState>();
	{
		emuji_bios::StateReader h = r.section(kHostSection);
		st->stopped = h.flag();
		st->entry_armed = h.flag();
		st->iop_stopped = h.flag();
		st->entry = h.u32();
		if (const Region* region = RegionById(h.u32()))
			st->region = *region;
		else
			h.fail("unknown region");
		if (h.flag())
		{
			st->host = std::make_unique<CoreHost>();
			for (size_t i = 0, n = h.count(kMaxContexts); i < n && h.ok(); ++i)
			{
				const u32 slot = h.u32();
				st->host->contexts[slot] = ReadEeContext(h);
			}
			for (size_t i = 0, n = h.count(kMaxSifRequests); i < n && h.ok(); ++i)
			{
				CoreHost::SifRequest request;
				request.ticket = h.u64();
				for (size_t j = 0, m = h.count(64); j < m && h.ok(); ++j)
				{
					emuji_bios::SifDmaDescriptor d;
					for (u32* v : {&d.src, &d.dest, &d.size, &d.attr})
						*v = h.u32();
					request.list.push_back(d);
				}
				st->host->sif1_pending.push_back(std::move(request));
			}
			st->host->sif1_ticket = h.u64();
			st->host->sif1_active = h.u64();
		}
		if (h.flag())
		{
			st->iop_host = std::make_unique<IopHost>();
			for (size_t i = 0, n = h.count(kMaxContexts); i < n && h.ok(); ++i)
			{
				const u32 slot = h.u32();
				IopContext c;
				for (u32& v : c.gpr.r)
					v = h.u32();
				c.pc = h.u32();
				c.status = h.u32();
				st->iop_host->contexts[slot] = c;
			}
		}
		if (!h.finish())
			r.fail(h.error());
	}
	{
		emuji_bios::StateReader e = r.section(kEeSection);
		if (e.flag())
		{
			if (!st->host)
				e.fail("EE kernel without its host state");
			else
			{
				st->kernel = std::make_unique<emuji_bios::EeKernel>(*st->host);
				st->kernel->loadState(e);
			}
		}
		if (!e.finish())
			r.fail(e.error());
	}
	{
		emuji_bios::StateReader i = r.section(kIopSection);
		if (i.flag())
		{
			if (!st->iop_host)
				i.fail("IOP kernel without its host state");
			else
			{
				st->iop = std::make_unique<emuji_bios::IopKernel>(*st->iop_host);
				st->iop->loadState(i);
			}
		}
		if (!i.finish())
			r.fail(i.error());
	}
	if (!r.finish())
	{
		*error = "the Emuji BIOS part of this state is damaged (" + r.error() + ")";
		return false;
	}
	s_staged = std::move(st);
	return true;
}

void EmujiBios::CommitState()
{
	if (!s_staged)
		return;
	const std::unique_ptr<StagedState> st = std::move(s_staged);
	s_stopped = st->stopped;
	s_entry_armed = st->entry_armed;
	s_iop_stopped = st->iop_stopped;
	s_entry = st->entry;
	if (st->region.id != s_region.id)
		SetIdentity(st->region);
	s_kernel.reset();
	s_iop.reset();
	s_host = std::move(st->host);
	s_iop_host = std::move(st->iop_host);
	s_kernel = std::move(st->kernel);
	s_iop = std::move(st->iop);
	if (s_iop)
		AttachIopDiagnostics(*s_iop);
	s_counters = {};
	Console.WriteLn("@@NW_EMUJI_BIOS@@ state loaded thread=%u iop_thread=%u", s_kernel ? s_kernel->currentThreadId() : 0u,
		s_iop ? s_iop->current_ : 0u);
}

void EmujiBios::DiscardStagedState()
{
	s_staged.reset();
}
