// SPDX-FileCopyrightText: 2026 NW-Emuji
// SPDX-License-Identifier: GPL-3.0+

#include "WidescreenSearch.h"
#include "WidescreenScan.h"

#include "GS/Renderers/Common/GSDevice.h"
#include "GS/Renderers/Common/GSTexture.h"
#include "Config.h"
#include "Host.h"
#include "Memory.h"
#include "vtlb.h"
#include "MTGS.h"
#include "Patch.h"
#include "R5900.h"
#include "VMManager.h"

#include "common/Console.h"
#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/StringUtil.h"

#include "fmt/format.h"
#include "IconsFontAwesome.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <vector>

namespace WidescreenSearch
{
	namespace
	{
		constexpr int CAP_W = 128;
		constexpr int CAP_H = 96;

		constexpr u32 SETTLE_VSYNCS = 90;
		constexpr u32 REPLAY_VSYNCS = 40;
		constexpr u32 CAPTURE_TIMEOUT_VSYNCS = 60;
		constexpr u32 MAX_CAPTURE_FAILURES = 8;
		constexpr u32 MAX_CANDIDATES = 64;
		constexpr u32 MAX_NEARBY = 12;
		constexpr u32 MAX_EXTRA = 24;
		constexpr float REPLAY_NOISE_LIMIT = 2.0f;
		constexpr auto STALL_LIMIT = std::chrono::milliseconds(1500);

		enum class Step : u8
		{
			Settle,
			Saving,
			Loading,
			Running,
			Capturing,
			Returning,
		};

		constexpr int REPLAY_BASELINE = -2;
		constexpr int REPLAY_NOISE = -1;
		constexpr int FOUND_FALLBACK = -5;

		struct Capture
		{
			std::mutex lock;
			std::vector<u8> luma;
			u32 done = 0;
			bool ok = false;
		};

		std::atomic<State> s_state{State::Idle};
		std::atomic<u32> s_tested{0};
		std::atomic<u32> s_total{0};
		std::atomic<bool> s_start_requested{false};
		std::atomic<bool> s_cancel_requested{false};

		Step s_step = Step::Settle;
		u32 s_wait = 0;
		u32 s_capture_seq = 0;
		u32 s_capture_wait = 0;
		bool s_capture_pending = false;
		u32 s_capture_failures = 0;
		std::vector<WidescreenScan::Candidate> s_candidates;
		int s_replay = REPLAY_BASELINE;
		int s_found = -1;
		bool s_flipped = false;
		u32 s_gp = 0;
		u32 s_extra = 0;
		std::set<u32> s_skipped;
		std::set<u32> s_expanded;
		std::optional<WidescreenScan::Candidate> s_fallback;
		u32 s_replay_vsyncs = 0;
		std::vector<u8> s_baseline;
		std::vector<u8> s_noise;
		std::string s_start_state;
		std::atomic<bool> s_job_done{false};
		std::atomic<bool> s_job_failed{false};
		std::atomic<bool> s_job_skipped{false};
		std::string s_serial;
		u32 s_crc = 0;

		std::atomic<u64> s_vsyncs{0};
		std::atomic<bool> s_applied{false};
		std::atomic<bool> s_interrupted{false};
		std::atomic<bool> s_job_running{false};
		std::atomic<u32> s_watch_generation{0};

		Capture s_capture;

		bool CaptureLuma(std::vector<u8>* out)
		{
			if (!g_gs_device)
				return false;
			GSTexture* const current = g_gs_device->GetCurrent();
			if (!current)
				return false;

			GSTexture* const target = g_gs_device->CreateRenderTarget(CAP_W, CAP_H, GSTexture::Format::Color, false);
			if (!target)
				return false;

			bool ok = false;
			if (std::unique_ptr<GSDownloadTexture> download =
					g_gs_device->CreateDownloadTexture(CAP_W, CAP_H, GSTexture::Format::Color))
			{
				const GSVector4i rc(0, 0, CAP_W, CAP_H);
				g_gs_device->StretchRect(current, GSVector4(0.0f, 0.0f, 1.0f, 1.0f), target,
					GSVector4(0.0f, 0.0f, static_cast<float>(CAP_W), static_cast<float>(CAP_H)), ShaderConvert::COPY, Biln);
				download->CopyFromTexture(rc, target, rc, 0, true);
				download->Flush();
				if (download->Map(rc))
				{
					const u8* bits = download->GetMapPointer();
					const u32 pitch = download->GetMapPitch();
					out->resize(static_cast<size_t>(CAP_W) * CAP_H);
					for (int y = 0; y < CAP_H; y++)
					{
						const u8* src = bits + static_cast<size_t>(y) * pitch;
						for (int x = 0; x < CAP_W; x++)
						{
							const u32 sum = src[x * 4 + 0] + src[x * 4 + 1] * 2u + src[x * 4 + 2];
							(*out)[static_cast<size_t>(y) * CAP_W + x] = static_cast<u8>(sum >> 2);
						}
					}
					download->Unmap();
					u64 total = 0;
					for (const u8 v : *out)
						total += v;
					ok = total >= static_cast<u64>(out->size()) * 2;
				}
			}
			g_gs_device->Recycle(target);
			return ok;
		}

		void RequestCapture()
		{
			const u32 seq = ++s_capture_seq;
			s_capture_pending = true;
			s_capture_wait = 0;
			MTGS::RunOnGSThread([seq]() {
				std::vector<u8> luma;
				const bool ok = CaptureLuma(&luma);
				std::lock_guard lock(s_capture.lock);
				s_capture.luma = std::move(luma);
				s_capture.ok = ok;
				s_capture.done = seq;
			});
		}

		bool TakeCapture(std::vector<u8>* out, bool* failed)
		{
			*failed = false;
			bool arrived = false;
			{
				std::lock_guard lock(s_capture.lock);
				if (s_capture.done == s_capture_seq)
				{
					arrived = true;
					s_capture_pending = false;
					if (s_capture.ok)
					{
						s_capture_failures = 0;
						*out = s_capture.luma;
						return true;
					}
				}
			}

			if (arrived)
			{
				if (++s_capture_failures > MAX_CAPTURE_FAILURES)
					*failed = true;
				else
					RequestCapture();
				return false;
			}

			if (++s_capture_wait > CAPTURE_TIMEOUT_VSYNCS)
			{
				s_capture_pending = false;
				*failed = true;
			}
			return false;
		}

		void Osd(const std::string& text)
		{
			Host::AddIconOSDMessage("WidescreenSearch", ICON_FA_EXPAND, text, Host::OSD_INFO_DURATION);
		}

		void WriteWords(const std::vector<std::pair<u32, u32>>& words)
		{
			for (const auto& [addr, value] : words)
				memWrite32(addr, value);
		}

		std::string TryingPath() { return GetPatchPath(s_serial, s_crc) + ".trying"; }
		std::string SkipPath() { return GetPatchPath(s_serial, s_crc) + ".skip"; }

		void MarkTrying(u32 addr)
		{
			const std::string trying = TryingPath();
			FileSystem::EnsureDirectoryExists(std::string(Path::GetDirectory(trying)).c_str(), true);
			FileSystem::WriteStringToFile(trying.c_str(), fmt::format("{:08X}\n", addr));
			s_applied.store(true, std::memory_order_release);
		}

		void ClearTrying()
		{
			if (s_applied.exchange(false, std::memory_order_acq_rel))
				FileSystem::DeleteFilePath(TryingPath().c_str());
		}

		void ReplayJob(int replay)
		{
			Error error;
			ClearTrying();
			if (!VMManager::HasValidVM() || !VMManager::LoadState(s_start_state.c_str(), &error))
			{
				Console.Error(fmt::format("Widescreen search: could not return to the saved point: {}", error.GetDescription()));
				s_job_failed.store(true, std::memory_order_release);
				s_job_done.store(true, std::memory_order_release);
				return;
			}
			if (replay >= 0)
			{
				const WidescreenScan::Candidate& c = s_candidates[static_cast<size_t>(replay)];
				u32 now;
				std::memcpy(&now, eeMem->Main + c.addr, 4);
				const u32 expected = c.literal ? c.old_bits : ((now & 0xFFFF0000u) | (c.old_bits >> 16));
				if (now != expected)
				{
					s_job_skipped.store(true, std::memory_order_release);
				}
				else
				{
					std::vector<std::pair<u32, u32>> words;
					WidescreenScan::Writes(c, eeMem->Main, true, &words);
					MarkTrying(c.addr);
					WriteWords(words);
				}
			}
			s_job_done.store(true, std::memory_order_release);
		}

		void RunJob(std::function<void()> job)
		{
			s_job_done.store(false, std::memory_order_release);
			s_job_failed.store(false, std::memory_order_release);
			s_job_skipped.store(false, std::memory_order_release);
			s_job_running.store(true, std::memory_order_release);
			Host::RunOnCPUThread([job = std::move(job)]() {
				job();
				s_job_running.store(false, std::memory_order_release);
			});
		}

		void StopWatchdog()
		{
			s_watch_generation.fetch_add(1, std::memory_order_acq_rel);
		}

		void StartWatchdog()
		{
			const u32 generation = s_watch_generation.fetch_add(1, std::memory_order_acq_rel) + 1;
			std::thread([generation]() {
				u64 last = s_vsyncs.load(std::memory_order_acquire);
				auto since = std::chrono::steady_clock::now();
				bool asked = false;
				while (s_watch_generation.load(std::memory_order_acquire) == generation)
				{
					std::this_thread::sleep_for(std::chrono::milliseconds(200));
					const State state = s_state.load(std::memory_order_acquire);
					if (state != State::Waiting && state != State::Testing)
						break;
					if (!VMManager::HasValidVM())
						break;
					const u64 now_vsyncs = s_vsyncs.load(std::memory_order_acquire);
					const auto now = std::chrono::steady_clock::now();
					if (now_vsyncs != last)
					{
						last = now_vsyncs;
						since = now;
						asked = false;
						continue;
					}
					if (!asked && s_applied.load(std::memory_order_acquire) && !s_job_running.load(std::memory_order_acquire) &&
						now - since >= STALL_LIMIT)
					{
						asked = true;
						Host::RunOnCPUThread([]() {
							if (!s_applied.load(std::memory_order_acquire))
								return;
							Error error;
							ClearTrying();
							VMManager::LoadState(s_start_state.c_str(), &error);
							s_interrupted.store(true, std::memory_order_release);
							Console.WriteLn("Widescreen search: vsyncs stopped with a candidate in; back to the saved point");
						});
					}
				}
			}).detach();
		}

		void Finish(State state)
		{
			ClearTrying();
			StopWatchdog();
			if (!s_start_state.empty())
				FileSystem::DeleteFilePath(s_start_state.c_str());
			s_candidates.clear();
			s_baseline.clear();
			s_noise.clear();
			s_skipped.clear();
			s_expanded.clear();
			s_fallback.reset();
			s_state.store(state, std::memory_order_release);

			const u32 total = s_total.load(std::memory_order_relaxed);
			if (state == State::Found || state == State::FoundCropped)
				Osd("16:9 \xE2\x9C\x93");
			else
				Osd(fmt::format("16:9 \xE2\x9C\x97 {}/{}", s_tested.load(std::memory_order_relaxed), total));
		}

		bool WritePatch(const WidescreenScan::Candidate& c, bool cropped)
		{
			std::vector<std::pair<u32, u32>> words, originals;
			WidescreenScan::Writes(c, eeMem->Main, true, &words);
			WidescreenScan::Writes(c, eeMem->Main, false, &originals);

			std::string text;
			text += "// Written by the widescreen search on this device, for this game's executable only.\n";
			text += "// It changes where the game shapes its 3D view for a 4:3 screen, so that it shows a 16:9 one.\n";
			text += "// Delete this file to forget it, or switch widescreen patches off to stop using it.\n\n";
			text += "[Widescreen 16:9]\n";
			text += "gsaspectratio=16:9\n";
			text += fmt::format("description=Found automatically from the game's own code ({:.4f} to {:.4f}).{}\n",
				WidescreenScan::BitsToFloat(c.old_bits), WidescreenScan::BitsToFloat(c.new_bits),
				cropped ? " The picture fills 16:9 by showing less at the top and bottom." : "");
			for (const auto& [addr, value] : words)
				text += fmt::format("patch=1,EE,{:08X},word,{:08X}\n", addr, value);
			for (const auto& [addr, value] : originals)
				text += fmt::format("// original={:08X},{:08X}\n", addr, value);

			const std::string path = GetPatchPath(s_serial, s_crc);
			FileSystem::EnsureDirectoryExists(std::string(Path::GetDirectory(path)).c_str(), true);
			if (!FileSystem::WriteStringToFile(path.c_str(), text))
			{
				Console.Error(fmt::format("Widescreen search: could not write {}", path));
				return false;
			}
			Console.WriteLn(fmt::format("Widescreen search: wrote {}", path));
			return true;
		}

		void Begin()
		{
			s_cancel_requested.store(false, std::memory_order_relaxed);
			s_interrupted.store(false, std::memory_order_relaxed);
			s_tested.store(0, std::memory_order_relaxed);
			s_total.store(0, std::memory_order_relaxed);
			s_baseline.clear();
			s_noise.clear();
			s_replay = REPLAY_BASELINE;
			s_found = -1;
			s_flipped = false;
			s_extra = 0;
			s_skipped.clear();
			s_expanded.clear();
			s_fallback.reset();

			s_serial = VMManager::GetDiscSerial();
			s_crc = VMManager::GetCurrentCRC();
			if (!VMManager::HasValidVM() || s_serial.empty() || s_crc == 0 || !eeMem)
			{
				s_state.store(State::Failed, std::memory_order_release);
				return;
			}
			s_start_state = Path::Combine(EmuFolders::Cache, "widescreen-search.p2s");

			if (std::optional<std::string> trying = FileSystem::ReadFileToString(TryingPath().c_str()))
			{
				std::string skip = FileSystem::ReadFileToString(SkipPath().c_str()).value_or(std::string());
				FileSystem::WriteStringToFile(SkipPath().c_str(), skip + *trying);
				FileSystem::DeleteFilePath(TryingPath().c_str());
			}
			if (std::optional<std::string> skip = FileSystem::ReadFileToString(SkipPath().c_str()))
			{
				for (const std::string_view line : StringUtil::SplitString(*skip, '\n'))
				{
					if (const std::optional<u32> addr = StringUtil::FromChars<u32>(line, 16))
						s_skipped.insert(*addr);
				}
			}

			s_gp = cpuRegs.GPR.n.gp.UL[0];
			s_candidates = WidescreenScan::Scan(eeMem->Main, Ps2MemSize::MainRam, 0x00100000u, Ps2MemSize::MainRam, s_gp);
			std::erase_if(s_candidates, [](const WidescreenScan::Candidate& c) { return s_skipped.count(c.addr) != 0; });
			if (s_candidates.size() > MAX_CANDIDATES)
				s_candidates.resize(MAX_CANDIDATES);
			s_total.store(static_cast<u32>(s_candidates.size()), std::memory_order_relaxed);
			Console.WriteLn(fmt::format("Widescreen search: {} candidates in {} ({:08X})", s_candidates.size(), s_serial, s_crc));
			if (s_candidates.empty())
			{
				Finish(State::NotFound);
				return;
			}

			s_step = Step::Settle;
			s_wait = SETTLE_VSYNCS;
			s_state.store(State::Waiting, std::memory_order_release);
			StartWatchdog();
		}

		struct Originals
		{
			u32 crc = 0;
			bool loaded = false;
			std::vector<std::pair<u32, u32>> words;
		};
		Originals s_originals;

		void KeepOriginals()
		{
			const u32 crc = VMManager::GetCurrentCRC();
			if (crc == 0 || !eeMem)
				return;
			if (!s_originals.loaded || s_originals.crc != crc)
			{
				s_originals = {crc, true, {}};
				const std::string path = GetPatchPath(VMManager::GetDiscSerial(), crc);
				if (std::optional<std::string> text = FileSystem::ReadFileToString(path.c_str()))
				{
					for (const std::string_view line : StringUtil::SplitString(*text, '\n'))
					{
						constexpr std::string_view key = "// original=";
						if (!line.starts_with(key))
							continue;
						const std::vector<std::string_view> parts = StringUtil::SplitString(line.substr(key.size()), ',');
						if (parts.size() != 2)
							continue;
						const std::optional<u32> addr = StringUtil::FromChars<u32>(parts[0], 16);
						const std::optional<u32> value = StringUtil::FromChars<u32>(parts[1], 16);
						if (addr && value && *addr + 4 <= Ps2MemSize::MainRam)
							s_originals.words.emplace_back(*addr, *value);
					}
				}
			}
			if (s_originals.words.empty() || EmuConfig.EnableWideScreenPatches)
				return;
			for (const auto& [addr, value] : s_originals.words)
			{
				u32 now;
				std::memcpy(&now, eeMem->Main + addr, 4);
				if (now != value)
					memWrite32(addr, value);
			}
		}

		void StartReplay(int replay)
		{
			s_replay = replay;
			s_step = Step::Loading;
			if (replay >= 0)
				Osd(fmt::format("16:9 {}/{}", replay + 1, s_candidates.size()));
			RunJob([replay]() { ReplayJob(replay); });
		}

		void ReturnToStart(int found)
		{
			s_found = found;
			s_step = Step::Returning;
			RunJob([]() { ReplayJob(REPLAY_NOISE); });
		}

		void NextCandidate()
		{
			s_flipped = false;
			const int next = s_replay + 1;
			if (next >= static_cast<int>(s_candidates.size()))
				ReturnToStart(s_fallback ? FOUND_FALLBACK : -1);
			else
				StartReplay(next);
		}

		void Expand(const WidescreenScan::Candidate& c)
		{
			if (s_extra >= MAX_EXTRA || !s_expanded.insert(c.addr).second)
				return;
			const std::vector<u32> sites =
				WidescreenScan::UseSites(eeMem->Main, Ps2MemSize::MainRam, 0x00100000u, Ps2MemSize::MainRam, s_gp, c);
			std::vector<WidescreenScan::Candidate> nearby = WidescreenScan::Nearby(eeMem->Main, Ps2MemSize::MainRam, 0x00100000u,
				Ps2MemSize::MainRam, sites, s_candidates, std::min(MAX_NEARBY, MAX_EXTRA - s_extra));
			std::erase_if(nearby, [](const WidescreenScan::Candidate& n) { return s_skipped.count(n.addr) != 0; });
			if (nearby.empty())
				return;
			s_extra += static_cast<u32>(nearby.size());
			s_candidates.insert(s_candidates.begin() + s_replay + 1, nearby.begin(), nearby.end());
			s_total.store(static_cast<u32>(s_candidates.size()), std::memory_order_relaxed);
			Console.WriteLn(fmt::format("Widescreen search: {} more near {:08X}", nearby.size(), c.addr));
		}

		void Judge(std::vector<u8> picture)
		{
			if (s_replay == REPLAY_BASELINE)
			{
				s_baseline = std::move(picture);
				StartReplay(REPLAY_NOISE);
				return;
			}
			if (s_replay == REPLAY_NOISE)
			{
				const float noise = WidescreenScan::SceneMotion(s_baseline.data(), picture.data(), CAP_W, CAP_H);
				Console.WriteLn(fmt::format("Widescreen search: replay noise {:.2f}", noise));
				s_noise = std::move(picture);
				if (noise > REPLAY_NOISE_LIMIT)
				{
					ReturnToStart(-2);
					return;
				}
				StartReplay(0);
				return;
			}

			const WidescreenScan::Candidate c = s_candidates[static_cast<size_t>(s_replay)];
			const WidescreenScan::GeometryFit fit =
				WidescreenScan::FitGeometry(s_baseline.data(), picture.data(), CAP_W, CAP_H, s_noise.data());
			const WidescreenScan::Verdict verdict = WidescreenScan::Judge(fit);
			Console.WriteLn(fmt::format("Widescreen search: {:08X} {:08X}->{:08X} change {:.2f}->{:.2f} kx {:.2f} ky {:.2f} {}",
				c.addr, c.old_bits, c.new_bits, fit.identity, fit.best, fit.kx, fit.ky,
				(verdict == WidescreenScan::Verdict::Wider)     ? "wider" :
				(verdict == WidescreenScan::Verdict::Narrower)  ? "narrower" :
				(verdict == WidescreenScan::Verdict::Cropped)   ? "cropped" :
				(verdict == WidescreenScan::Verdict::Taller)    ? "taller" :
				(verdict == WidescreenScan::Verdict::Unchanged) ? "same" : "other"));
			const bool one_axis = verdict == WidescreenScan::Verdict::Narrower || verdict == WidescreenScan::Verdict::Cropped ||
			                      verdict == WidescreenScan::Verdict::Taller;
			if (one_axis)
				Expand(c);
			if ((verdict == WidescreenScan::Verdict::Narrower || verdict == WidescreenScan::Verdict::Taller) && !s_flipped)
			{
				WidescreenScan::Candidate& retry = s_candidates[static_cast<size_t>(s_replay)];
				std::swap(retry.new_bits, retry.alt_bits);
				s_flipped = true;
				StartReplay(s_replay);
				return;
			}
			if (verdict == WidescreenScan::Verdict::Cropped && !s_fallback)
				s_fallback = c;
			s_tested.fetch_add(1, std::memory_order_relaxed);
			if (verdict == WidescreenScan::Verdict::Wider)
				ReturnToStart(s_replay);
			else
				NextCandidate();
		}
	}

	std::string GetPatchPath(const std::string& serial, u32 crc)
	{
		std::string path = Patch::GetPnachFilename(serial, crc, false);
		if (path.size() > 6 && path.compare(path.size() - 6, 6, ".pnach") == 0)
			path.insert(path.size() - 6, ".widescreen");
		return path;
	}

	void Start()
	{
		s_start_requested.store(true, std::memory_order_release);
		s_state.store(State::Waiting, std::memory_order_release);
	}

	void Cancel()
	{
		s_cancel_requested.store(true, std::memory_order_release);
	}

	Status GetStatus()
	{
		return {s_state.load(std::memory_order_acquire), s_tested.load(std::memory_order_relaxed),
			s_total.load(std::memory_order_relaxed)};
	}

	void OnVSync()
	{
		if (s_start_requested.exchange(false, std::memory_order_acq_rel))
		{
			StopWatchdog();
			Begin();
		}

		const State state = s_state.load(std::memory_order_relaxed);
		if (state != State::Waiting && state != State::Testing)
		{
			static u32 every = 0;
			if (++every >= 30)
			{
				every = 0;
				KeepOriginals();
			}
			return;
		}

		if (VMManager::GetCurrentCRC() != s_crc)
		{
			ClearTrying();
			StopWatchdog();
			s_candidates.clear();
			s_state.store(State::Idle, std::memory_order_release);
			return;
		}

		s_vsyncs.fetch_add(1, std::memory_order_release);

		if (s_cancel_requested.exchange(false, std::memory_order_acq_rel) && s_step != Step::Returning)
		{
			if (s_step == Step::Settle || s_step == Step::Saving)
				Finish(State::Idle);
			else if (!s_job_running.load(std::memory_order_acquire))
				ReturnToStart(-3);
			return;
		}

		if (s_interrupted.exchange(false, std::memory_order_acq_rel))
		{
			Console.WriteLn(fmt::format("Widescreen search: replay {} stopped; moving on", s_replay));
			s_tested.fetch_add(1, std::memory_order_relaxed);
			NextCandidate();
			return;
		}

		switch (s_step)
		{
			case Step::Settle:
				if (s_wait > 0)
				{
					s_wait--;
					return;
				}
				s_state.store(State::Testing, std::memory_order_release);
				s_step = Step::Saving;
				RunJob([]() {
					VMManager::SaveState(s_start_state.c_str(), false, false, [](const std::string& error) {
						Console.Error(fmt::format("Widescreen search: could not save the starting point: {}", error));
						s_job_failed.store(true, std::memory_order_release);
					});
					s_job_done.store(true, std::memory_order_release);
				});
				return;

			case Step::Saving:
				if (!s_job_done.load(std::memory_order_acquire))
					return;
				if (s_job_failed.load(std::memory_order_acquire) || !FileSystem::FileExists(s_start_state.c_str()))
				{
					Finish(State::Failed);
					return;
				}
				StartReplay(REPLAY_BASELINE);
				return;

			case Step::Loading:
				if (!s_job_done.load(std::memory_order_acquire))
					return;
				if (s_job_failed.load(std::memory_order_acquire))
				{
					Finish(State::Failed);
					return;
				}
				if (s_job_skipped.load(std::memory_order_acquire))
				{
					s_tested.fetch_add(1, std::memory_order_relaxed);
					NextCandidate();
					return;
				}
				s_step = Step::Running;
				s_replay_vsyncs = 0;
				return;

			case Step::Running:
				if (++s_replay_vsyncs < REPLAY_VSYNCS)
					return;
				s_step = Step::Capturing;
				RequestCapture();
				return;

			case Step::Capturing:
			{
				std::vector<u8> picture;
				bool failed;
				if (!TakeCapture(&picture, &failed))
				{
					if (failed)
						ReturnToStart(-4);
					return;
				}
				Judge(std::move(picture));
				return;
			}

			case Step::Returning:
			{
				if (!s_job_done.load(std::memory_order_acquire))
					return;
				if (s_found >= 0 || s_found == FOUND_FALLBACK)
				{
					const bool cropped = s_found == FOUND_FALLBACK;
					const WidescreenScan::Candidate c = cropped ? *s_fallback : s_candidates[static_cast<size_t>(s_found)];
					if (WritePatch(c, cropped))
					{
						s_originals = {};
						Finish(cropped ? State::FoundCropped : State::Found);
						Host::RunOnCPUThread([]() { VMManager::ReloadPatches(true, true, false, true); });
					}
					else
					{
						Finish(State::Failed);
					}
					return;
				}
				Finish((s_found == -1) ? State::NotFound :
						   (s_found == -2) ? State::Moving :
											 (s_found == -3) ? State::Idle : State::Failed);
				return;
			}
		}
	}
}
