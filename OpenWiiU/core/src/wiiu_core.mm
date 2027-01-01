// SPDX-License-Identifier: MPL-2.0
#import <Foundation/Foundation.h>
#include "Common/precompiled.h"
#include "wiiu_core.h"
#include "host.h"
#include "Cafe/CafeSystem.h"
#include "Cafe/TitleList/TitleList.h"
#include "Cafe/TitleList/TitleInfo.h"
#include "Cafe/Account/Account.h"
#include "Cafe/HW/Latte/Core/Latte.h"
#include "Cafe/HW/Latte/Core/LatteShaderCache.h"
#include "Cemu/FileCache/FileCache.h"
#include "Cafe/HW/Latte/Renderer/Renderer.h"
#include "Cafe/HW/Latte/Renderer/Metal/MetalRenderer.h"
#include "Cafe/HW/Espresso/PPCState.h"
#include "Cafe/Filesystem/fsc.h"
#include "config/ActiveSettings.h"
#include "config/CemuConfig.h"
#include "config/LaunchSettings.h"
#include "audio/IAudioAPI.h"
#include "audio/IAudioInputAPI.h"
#include "WindowSystem.h"
#include "input/InputManager.h"
#include "nw_idle.h"
#include "states.h"
#include "state_file.h"
#include <array>
#include <dlfcn.h>
#include <mach/mach.h>
#include <sys/resource.h>
#include <zarchive/zarchivereader.h>

extern bool g_nwSideExits;
extern bool g_nwSuperInstr;
extern bool g_nwFusedRecords;
extern uint32 g_nwFusedTable;
extern bool g_nwMergeClears;
extern bool g_nwDeadStores;
extern bool g_nwDeferClears;
extern bool g_nwAudioAdaptive;
extern bool g_nwSaveStates;
namespace coreinit { extern uint32 g_nwYieldWaitUs; extern bool g_nwYieldRest; extern std::atomic<bool> g_nwCapture; }

void NWHost_ShaderProgress(int& stage, uint32& done, uint32& total);
uint32 NWHost_CompilesInFlight();
void NWHost_SkipShaderPreparation();
namespace nwhost { void AudioShutdown(); }

struct RendererAccess : Renderer
{
	static void ResetScreenshot(Renderer* r) { static_cast<RendererAccess*>(r)->m_screenshot_state = ScreenshotState::None; }
};

namespace
{
	thread_local std::string t_error;

	int Fail(int code, std::string text)
	{
		t_error = std::move(text);
		nwhost::Log(0, t_error);
		return code;
	}

	std::recursive_mutex s_api;
	std::mutex s_screenMutex;
	bool s_screensReady = false;
	std::atomic<int> s_state{WIIUC_STATE_IDLE};
	bool s_initialized = false;
	bool s_titleStarted = false;
	int s_language = -1;
	std::string s_accountName = "Player";
	std::string s_logPath;
	FILE* s_logFile = nullptr;
	std::mutex s_logMutex;

	std::mutex s_pauseMutex;
	std::condition_variable s_pauseCond;
	std::atomic<bool> s_paused{false};
	std::atomic<bool> s_frozen{false};
	std::atomic<bool> s_ending{false};
	bool s_ended = false;

	std::atomic<uint64> s_frames{0};
	std::atomic<wiiuc_frame_fn> s_frameFn{nullptr};
	std::atomic<void*> s_frameCtx{nullptr};
	struct FpsSample
	{
		std::chrono::steady_clock::time_point t;
		uint64 frames;
		double cpu;
	};
	std::mutex s_statsMutex;
	FpsSample s_lastSample{};
	float s_fps = 0, s_cpu = 0;

	std::mutex s_captureMutex;
	std::condition_variable s_captureCond;
	struct Capture
	{
		std::vector<uint8> rgb;
		int width = 0, height = 0;
		uint64 serial = 0;
	} s_capture[2];

	class HostSystem : public CafeSystem::SystemImplementation
	{
	public:
		void CafeRecreateCanvas() override {}
		void CafePPCProcessExit() override
		{
			s_state = WIIUC_STATE_TITLE_ENDED;
			s_frozen = true;
			nwhost::AudioSetPaused(true);
		}
	} s_system;

	double ProcessCpuSeconds()
	{
		rusage u{};
		getrusage(RUSAGE_SELF, &u);
		return u.ru_utime.tv_sec + u.ru_stime.tv_sec + (u.ru_utime.tv_usec + u.ru_stime.tv_usec) / 1e6;
	}

	fs::path EngineFolder()
	{
		Dl_info info{};
		if (dladdr((const void*)&wiiuc_version, &info) && info.dli_fname)
			return fs::path(info.dli_fname).parent_path();
		return fs::current_path();
	}

	bool HasExtension(const fs::path& p, std::initializer_list<const char*> exts)
	{
		std::string e = _pathToUtf8(p.extension());
		for (auto& c : e)
			c = (char)tolower((unsigned char)c);
		for (const char* x : exts)
			if (e == x)
				return true;
		return false;
	}

	bool ReadHead(const fs::path& p, uint8* buf, size_t n)
	{
		std::ifstream f(p, std::ios::binary);
		if (!f)
			return false;
		f.read((char*)buf, n);
		return (size_t)f.gcount() == n;
	}

	bool IsEncryptedFormat(const fs::path& p)
	{
		std::error_code ec;
		if (fs::is_directory(p, ec))
		{
			for (const char* n : {"title.tmd", "title.tik", "title.cert"})
				if (fs::exists(p / n, ec))
					return true;
			int apps = 0;
			for (auto& e : fs::directory_iterator(p, ec))
				if (e.is_regular_file(ec) && HasExtension(e.path(), {".app", ".h3"}))
					apps++;
			return apps > 0 && !fs::exists(p / "code", ec);
		}
		if (HasExtension(p, {".wud", ".wux", ".app", ".tmd", ".tik", ".h3"}))
			return true;
		std::string name = _pathToUtf8(p.filename());
		if (boost::iequals(name, "title.tmd") || boost::iequals(name, "title.tik"))
			return true;
		uint8 head[8]{};
		if (ReadHead(p, head, sizeof(head)))
		{
			if (memcmp(head, "WUX0", 4) == 0)
				return true;
			if (memcmp(head, "WUP-", 4) == 0)
				return true;
		}
		return false;
	}

	uint16 BE16(const uint8* p) { return (uint16)((p[0] << 8) | p[1]); }
	uint32 BE32(const uint8* p) { return ((uint32)p[0] << 24) | ((uint32)p[1] << 16) | ((uint32)p[2] << 8) | p[3]; }

	bool IsConsoleExecutable(const fs::path& p)
	{
		std::error_code ec;
		uint64 size = fs::file_size(p, ec);
		uint8 h[52]{};
		if (ec || size < sizeof(h) || !ReadHead(p, h, sizeof(h)))
			return false;
		if (h[0] != 0x7F || h[1] != 'E' || h[2] != 'L' || h[3] != 'F')
			return false;
		if (h[4] != 1 || h[5] != 2 || h[6] != 1)
			return false;
		if (h[7] != 0xCA || h[8] != 0xFE)
			return false;
		if (BE16(h + 16) != 0xFE01 || BE16(h + 18) != 20)
			return false;
		if (BE32(h + 20) != 1 || BE16(h + 40) != 52)
			return false;
		uint32 shoff = BE32(h + 32);
		uint16 shentsize = BE16(h + 46), shnum = BE16(h + 48);
		if (shentsize != 40 || shnum < 2 || shoff < sizeof(h))
			return false;
		return (uint64)shoff + (uint64)shnum * shentsize <= size;
	}

	fs::path TitleRoot(const fs::path& p)
	{
		std::error_code ec;
		fs::path cur = fs::is_directory(p, ec) ? p : p.parent_path();
		for (int i = 0; i < 3 && !cur.empty(); i++)
		{
			if (fs::is_directory(cur / "code", ec) && fs::is_directory(cur / "meta", ec))
				return cur;
			cur = cur.parent_path();
		}
		return {};
	}

	int Classify(const fs::path& path, fs::path& useOut, uint32& formatOut)
	{
		std::error_code ec;
		if (!fs::exists(path, ec))
			return WIIUC_E_NOT_FOUND;
		if (IsEncryptedFormat(path))
		{
			formatOut = WIIUC_FORMAT_ENCRYPTED;
			return WIIUC_E_ENCRYPTED;
		}
		if (fs::path root = TitleRoot(path); !root.empty())
		{
			if (fs::exists(root / "code" / "title.tmd", ec) || fs::exists(root / "code" / "title.tik", ec))
			{
				formatOut = WIIUC_FORMAT_ENCRYPTED;
				return WIIUC_E_ENCRYPTED;
			}
			for (auto& e : fs::directory_iterator(root / "code", ec))
				if (HasExtension(e.path(), {".rpx"}))
				{
					useOut = e.path();
					formatOut = WIIUC_FORMAT_FOLDER;
					return 0;
				}
			return WIIUC_E_FORMAT;
		}
		if (HasExtension(path, {".wua"}))
		{
			useOut = path;
			formatOut = WIIUC_FORMAT_WUA;
			return 0;
		}
		if (HasExtension(path, {".wuhb"}))
		{
			useOut = path;
			formatOut = WIIUC_FORMAT_WUHB;
			return 0;
		}
		if (IsConsoleExecutable(path))
		{
			useOut = path;
			formatOut = WIIUC_FORMAT_RPX;
			return 0;
		}
		return WIIUC_E_FORMAT;
	}

	CafeConsoleLanguage AppLanguage()
	{
		NSString* code = [[NSLocale preferredLanguages] firstObject] ?: @"en";
		std::string c = [code UTF8String];
		if (c.starts_with("ja")) return CafeConsoleLanguage::JA;
		if (c.starts_with("fr")) return CafeConsoleLanguage::FR;
		if (c.starts_with("de")) return CafeConsoleLanguage::DE;
		if (c.starts_with("it")) return CafeConsoleLanguage::IT;
		if (c.starts_with("es")) return CafeConsoleLanguage::ES;
		if (c.starts_with("zh-Hant") || c.starts_with("zh-TW") || c.starts_with("zh-HK")) return CafeConsoleLanguage::TW;
		if (c.starts_with("zh")) return CafeConsoleLanguage::ZH;
		if (c.starts_with("ko")) return CafeConsoleLanguage::KO;
		if (c.starts_with("nl")) return CafeConsoleLanguage::NL;
		if (c.starts_with("pt")) return CafeConsoleLanguage::PT;
		if (c.starts_with("ru")) return CafeConsoleLanguage::RU;
		return CafeConsoleLanguage::EN;
	}

	CafeConsoleLanguage ChosenLanguage()
	{
		if (s_language >= 0 && s_language <= 11)
			return (CafeConsoleLanguage)s_language;
		return AppLanguage();
	}

	void PrepareStorage(const fs::path& data)
	{
		std::error_code ec;
		for (const char* d : {"mlc01/sys", "mlc01/usr/title/00050000", "mlc01/usr/title/0005000c", "mlc01/usr/title/0005000e",
				 "mlc01/sys/title/0005001b/1005c000/content", "mlc01/sys/title/0005001b/10056000/content",
				 "mlc01/usr/save/00050010/1004a000/user/common/db"})
			fs::create_directories(data / d, ec);
		fs::path lang = data / "mlc01/sys/title/0005001b/1005c000/content/language.txt";
		if (!fs::exists(lang, ec))
		{
			std::ofstream f(lang);
			for (const char* l : {"ja", "en", "fr", "de", "it", "es", "zh", "ko", "nl", "pt", "ru", "zh"})
				f << "\"" << l << "\"," << std::endl;
		}
		std::array<char, 0x4A00> parts{};
		std::copy_n("FFRA\0\7\0\0", 8, parts.begin());
		for (const char* name : {"FFLResHigh.dat", "FFLResMiddle.dat"})
		{
			fs::path file = data / "mlc01/sys/title/0005001b/10056000/content" / name;
			if (!fs::exists(file, ec))
				std::ofstream(file, std::ios::binary).write(parts.data(), parts.size());
		}
	}

	void ApplyAccountName()
	{
		Account::RefreshAccounts();
		Account account = Account::GetCurrentAccount();
		std::wstring want = boost::nowide::widen(s_accountName.substr(0, 10));
		if (account.GetMiiName() != want)
		{
			account.SetMiiName(want);
			account.Save();
			Account::RefreshAccounts();
		}
	}

	void ApplyScreen(int screen)
	{
		auto* renderer = MetalRenderer::GetInstance();
		if (!renderer)
			return;
		auto& s = nwhost::g_screens[screen];
		bool main = screen == WIIUC_SCREEN_TV;
		void* layer = s.layer.load();
		auto& wi = WindowSystem::GetWindowInfo();
		auto& handle = main ? wi.window_main : wi.window_pad;
		Vector2i size{std::max(1, s.width.load()), std::max(1, s.height.load())};
		if (!layer)
			return;
		if (handle.surface != layer)
		{
			handle.backend = WindowSystem::WindowHandleInfo::Backend::Cocoa;
			handle.surface = layer;
			(main ? wi.canvas_main : wi.canvas_pad) = handle;
			renderer->InitializeLayer(size, main);
		}
		else
			renderer->ResizeLayer(size, main);
		if (main)
		{
			wi.width = wi.phys_width = size.x;
			wi.height = wi.phys_height = size.y;
		}
		else
		{
			wi.pad_width = wi.phys_pad_width = size.x;
			wi.pad_height = wi.phys_pad_height = size.y;
			wi.pad_open = true;
		}
	}
}

namespace nwhost
{
	std::atomic<int> g_logLevel{1};

	void Log(int level, const std::string& text)
	{
		if (level > g_logLevel.load())
			return;
		std::lock_guard l(s_logMutex);
		if (s_logFile)
		{
			fprintf(s_logFile, "%s\n", text.c_str());
			fflush(s_logFile);
		}
	}
}

uint64 NWHost_FrameCount()
{
	return s_frames.load(std::memory_order_relaxed);
}

uint32 NWHost_Speed()
{
	return g_nwSpeed.load(std::memory_order_relaxed);
}

bool NWHost_IsPaused()
{
	return s_paused.load(std::memory_order_relaxed);
}

void NWHost_PauseGate()
{
	if (!s_paused.load(std::memory_order_relaxed) && !s_frozen.load(std::memory_order_relaxed))
		return;
	std::unique_lock l(s_pauseMutex);
	s_pauseCond.wait(l, [] { return (!s_paused.load() && !s_frozen.load()) || s_ending.load() || coreinit::g_nwCapture.load(); });
}

void NWHost_WakePauseGate()
{
	{
		std::lock_guard l(s_pauseMutex);
	}
	s_pauseCond.notify_all();
}

void NWHost_SchedulerEnding()
{
	{
		std::lock_guard l(s_pauseMutex);
		s_ending = true;
	}
	s_pauseCond.notify_all();
}

namespace
{
	void EndEngine()
	{
		std::lock_guard l(s_api);
		if (!s_titleStarted || s_ended)
			return;
		s_ended = true;
		s_frozen = true;
		{
			auto& ps = g_nwShaderPlayStats;
			std::string line = fmt::format("Graphics in play: {} pipelines built ({} on the spot, {} ms, longest {} ms), {} new shaders, {} draws skipped in {} frames",
				ps.pipelineMisses.load(), ps.pipelineSync.load(), ps.syncMicros.load() / 1000, ps.syncMaxMicros.load() / 1000,
				ps.shaderMisses.load(), ps.skippedDraws.load(), ps.framesWithSkips.load());
			nwhost::Log(1, line);
			cemuLog_log(LogType::Force, "{}", line);
		}
		{
			std::lock_guard screens(s_screenMutex);
			s_screensReady = false;
		}
		nwhost::AudioShutdown();
		s_frameFn = nullptr;
		CafeSystem::Shutdown();
		InputManager::instance().Shutdown();
		CafeTitleList::StopRefreshWorker();
		s_state = WIIUC_STATE_STOPPED;
	}

	void EndEngineAtExit()
	{
		EndEngine();
	}
}

void NWHost_OnSwap()
{
	if (!g_nwPreparationDone.load(std::memory_order_acquire))
		return;
	uint64 n = s_frames.fetch_add(1, std::memory_order_relaxed) + 1;
	if (n == 1)
		std::atexit(EndEngineAtExit);
	if (auto fn = s_frameFn.load(std::memory_order_acquire))
		fn(s_frameCtx.load(std::memory_order_relaxed), n);
}

static void RequestCapture()
{
	RendererAccess::ResetScreenshot(g_renderer.get());
	g_renderer->RequestScreenshot([](const std::vector<uint8>& rgb, int w, int h, bool mainWindow) -> std::optional<std::string> {
		std::lock_guard l(s_captureMutex);
		auto& c = s_capture[mainWindow ? 0 : 1];
		c.rgb = rgb;
		c.width = w;
		c.height = h;
		c.serial++;
		s_captureCond.notify_all();
		return std::nullopt;
	});
}

#pragma GCC visibility push(default)
extern "C" {

const char* wiiuc_version(void)
{
	return "wiiuc 1 (cached interpreter, Metal)";
}

int wiiuc_unencrypted_only(void)
{
	return 1;
}

const char* wiiuc_last_error(void)
{
	return t_error.c_str();
}

int wiiuc_probe(const char* path, wiiuc_title* out, uint8_t* icon, uint32_t icon_capacity)
{
	if (!path || !out)
		return Fail(WIIUC_E_FAILED, "no path");
	memset(out, 0, sizeof(*out));
	fs::path p = _utf8ToPath(path);
	fs::path use;
	uint32 format = 0;
	int r = Classify(p, use, format);
	out->format = format;
	if (r == WIIUC_E_ENCRYPTED)
		return Fail(r, "encrypted console format");
	if (r < 0)
		return Fail(r, r == WIIUC_E_NOT_FOUND ? "not found" : "not a Wii U title");
	if (format == WIIUC_FORMAT_RPX)
	{
		out->flags = WIIUC_TITLE_RUNNABLE | WIIUC_TITLE_HOMEBREW;
		return 0;
	}
	{
		std::lock_guard l(s_api);
		static bool s_fscReady = false;
		if (!s_initialized && !s_fscReady)
			fsc_init();
		s_fscReady = true;
	}
	TitleInfo info(use);
	if (!info.IsValid())
		return Fail(WIIUC_E_FORMAT, "unreadable title");
	out->title_id = info.GetAppTitleId();
	out->version = info.GetAppTitleVersion();
	out->flags = WIIUC_TITLE_RUNNABLE | (format == WIIUC_FORMAT_WUHB ? WIIUC_TITLE_HOMEBREW : 0);
	out->region = (uint32)info.GetMetaRegion();
	std::string name;
	if (auto* meta = info.GetMetaInfo())
	{
		name = meta->GetLongName(ChosenLanguage());
		if (name.empty())
			name = meta->GetLongName(CafeConsoleLanguage::EN);
		if (name.empty())
			name = meta->GetLongName(CafeConsoleLanguage::JA);
	}
	if (name.empty())
		name = info.GetMetaTitleName();
	std::replace(name.begin(), name.end(), '\n', ' ');
	strlcpy(out->name, name.c_str(), sizeof(out->name));
	if (format == WIIUC_FORMAT_WUA)
	{
		if (ZArchiveReader* zar = ZArchiveReader::OpenFromFile(use))
		{
			ZArchiveNodeHandle root = zar->LookUp("", false, true);
			for (uint32 i = 0; i < zar->GetDirEntryCount(root); i++)
			{
				ZArchiveReader::DirEntry e;
				TitleId id;
				uint16 v;
				if (!zar->GetDirEntry(root, i, e) || !e.isDirectory || !TitleInfo::ParseWuaTitleFolderName(e.name, id, v))
					continue;
				auto type = TitleIdParser(id).GetType();
				if (type == TitleIdParser::TITLE_TYPE::BASE_TITLE_UPDATE)
					out->flags |= WIIUC_TITLE_HAS_UPDATE;
				else if (type == TitleIdParser::TITLE_TYPE::AOC)
					out->flags |= WIIUC_TITLE_HAS_DLC;
			}
			delete zar;
		}
	}
	if (icon && icon_capacity > 0)
	{
		std::string mount = TitleInfo::GetUniqueTempMountingPath();
		if (info.Mount(mount, "", FSC_PRIORITY_BASE))
		{
			sint32 status;
			if (auto* f = fsc_open((mount + "/meta/iconTex.tga").c_str(), FSC_ACCESS_FLAG::OPEN_FILE | FSC_ACCESS_FLAG::READ_PERMISSION, &status))
			{
				uint32 size = fsc_getFileSize(f);
				out->icon_size = std::min(size, icon_capacity);
				fsc_readFile(f, icon, out->icon_size);
				fsc_close(f);
			}
			info.Unmount(mount);
		}
	}
	return 0;
}

int wiiuc_create(const wiiuc_options* options)
{
	std::lock_guard l(s_api);
	if (!options || !options->data_dir || !options->cache_dir)
		return Fail(WIIUC_E_FAILED, "data and cache folders are required");
	s_language = options->language;
	s_accountName = options->account_name && *options->account_name ? options->account_name : "Player";
	nwhost::g_logLevel = std::clamp(options->log_level, 0, 3);
	if (s_initialized)
	{
		GetConfig().console_language = ChosenLanguage();
		return 0;
	}
	if (options->log_path)
	{
		std::lock_guard ll(s_logMutex);
		s_logFile = fopen(options->log_path, "w");
	}
	fs::path data = _utf8ToPath(options->data_dir), cache = _utf8ToPath(options->cache_dir);
	char arg0[] = "engine", arg1[] = "--verbose";
	char* argv[] = {arg0, arg1};
	LaunchSettings::HandleCommandline(options->log_level >= 3 ? 2 : 1, argv);
	PrepareStorage(data);
	std::set<fs::path> failed;
	ActiveSettings::SetPaths(true, EngineFolder() / "engine", data, data, cache, EngineFolder(), failed);
	if (!failed.empty())
		return Fail(WIIUC_E_FAILED, "storage folders are not writable");
	PPCTimer_init();
	GetConfigHandle().Load();
	auto& config = GetConfig();
	config.console_language = ChosenLanguage();
	config.play_boot_sound = false;
	config.fullscreen_scaling = kKeepAspectRatio;
	config.async_compile = false;
	config.pad_volume = 0;
	IAudioAPI::InitializeStatic();
	IAudioInputAPI::InitializeStatic();
	CafeSystem::Initialize();
	CafeSystem::SetImplementation(&s_system);
	CafeTitleList::Initialize(data / "title_list_cache.xml");
	CafeTitleList::SetMLCPath(ActiveSettings::GetMlcPath());
	CafeTitleList::Refresh();
	CafeTitleList::StopRefreshWorker();
	s_initialized = true;
	return 0;
}

int wiiuc_set_surface(int screen, void* metal_layer, uint32_t width, uint32_t height, float scale)
{
	if (screen != WIIUC_SCREEN_TV && screen != WIIUC_SCREEN_GAMEPAD)
		return Fail(WIIUC_E_FAILED, "unknown screen");
	std::lock_guard l(s_screenMutex);
	auto& s = nwhost::g_screens[screen];
	if (metal_layer)
		s.layer = metal_layer;
	s.width = (int)width;
	s.height = (int)height;
	s.scale = scale > 0 ? scale : 1.0f;
	s.shown = metal_layer != nullptr;
	if (s_screensReady && metal_layer)
		ApplyScreen(screen);
	return 0;
}

int wiiuc_run(const char* path, wiiuc_progress_fn progress, void* ctx)
{
	std::lock_guard l(s_api);
	if (!s_initialized)
		return Fail(WIIUC_E_STATE, "wiiuc_create first");
	if (s_titleStarted)
		return Fail(WIIUC_E_STATE, "one title per process");
	fs::path p = _utf8ToPath(path ? path : "");
	fs::path use;
	uint32 format = 0;
	int r = Classify(p, use, format);
	if (r == WIIUC_E_ENCRYPTED)
		return Fail(r, "encrypted console format: only unencrypted titles run");
	if (r < 0)
		return Fail(r, "not a Wii U title");
	if (progress)
		progress(ctx, WIIUC_STAGE_LOADING, 0, 1);
	ApplyAccountName();

	g_renderer = std::make_unique<MetalRenderer>();
	{
		MTL::Device* device = MetalRenderer::GetInstance()->GetDevice();
		std::string line = fmt::format("GPU {}: block-compressed textures {}, unified memory {}", device->name()->utf8String(),
			device->supportsBCTextureCompression() ? "native" : "decoded on the CPU", device->hasUnifiedMemory() ? "yes" : "no");
		nwhost::Log(0, line);
		cemuLog_log(LogType::Force, "{}", line);
	}
	s_titleStarted = true;
	{
		std::lock_guard screens(s_screenMutex);
		ApplyScreen(WIIUC_SCREEN_TV);
		ApplyScreen(WIIUC_SCREEN_GAMEPAD);
		s_screensReady = true;
	}

	CafeSystem::PREPARE_STATUS_CODE status;
	if (format == WIIUC_FORMAT_RPX)
		status = CafeSystem::PrepareForegroundTitleFromStandaloneRPX(use);
	else
	{
		TitleInfo title(use);
		if (!title.IsValid())
			return Fail(WIIUC_E_FORMAT, "unreadable title");
		CafeTitleList::AddTitleFromPath(use);
		TitleId baseId;
		if (!CafeTitleList::FindBaseTitleId(title.GetAppTitleId(), baseId))
			return Fail(WIIUC_E_FORMAT, "no base title");
		status = CafeSystem::PrepareForegroundTitle(baseId);
	}
	if (status != CafeSystem::PREPARE_STATUS_CODE::SUCCESS)
		return Fail(WIIUC_E_FAILED, "the title could not be loaded");
	s_state = WIIUC_STATE_PREPARING;
	s_lastSample = {std::chrono::steady_clock::now(), 0, ProcessCpuSeconds()};
	CafeSystem::LaunchForegroundTitle();
	InputManager::instance();
	std::atexit(EndEngineAtExit);
	if (progress)
	{
		auto start = std::chrono::steady_clock::now();
		for (;;)
		{
			int stage;
			uint32 done, total;
			NWHost_ShaderProgress(stage, done, total);
			if (stage != 0)
				progress(ctx, stage == 1 ? WIIUC_STAGE_SHADERS : WIIUC_STAGE_PIPELINES, done, total);
			else if (g_nwPreparationDone.load(std::memory_order_acquire) || s_ending.load() || std::chrono::steady_clock::now() - start > std::chrono::seconds(120))
				break;
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
		}
		progress(ctx, WIIUC_STAGE_RUNNING, 1, 1);
	}
	if (s_state == WIIUC_STATE_PREPARING)
		s_state = WIIUC_STATE_RUNNING;
	return 0;
}

int wiiuc_pause(int paused)
{
	if (!s_titleStarted)
		return Fail(WIIUC_E_STATE, "no title");
	int st = s_state.load();
	if (st == WIIUC_STATE_TITLE_ENDED || st == WIIUC_STATE_STOPPED)
		return 0;
	if (paused && !s_paused.load() && st == WIIUC_STATE_RUNNING && g_renderer)
	{
		uint64 before[2];
		{
			std::lock_guard l(s_captureMutex);
			before[0] = s_capture[0].serial;
			before[1] = s_capture[1].serial;
		}
		RequestCapture();
		std::unique_lock l(s_captureMutex);
		s_captureCond.wait_for(l, std::chrono::milliseconds(80), [&] { return s_capture[0].serial != before[0] || s_capture[1].serial != before[1]; });
	}
	{
		std::lock_guard l(s_pauseMutex);
		s_paused = paused != 0;
	}
	s_pauseCond.notify_all();
	g_nwGpuWork.Notify();
	nwhost::AudioSetPaused(paused != 0);
	s_state = paused ? WIIUC_STATE_PAUSED : WIIUC_STATE_RUNNING;
	if (paused)
		FileCache::WaitForPendingWrites(100);
	return 0;
}

static void ApplySpeed(uint32 times)
{
	nwhost::AudioSetFast(times != 1);
	g_nwSpeed = times;
	g_nwCpuWork.Notify();
	g_nwGpuWork.Notify();
}

int wiiuc_set_speed(int times)
{
	if (times < 1 || times > 10)
		return Fail(WIIUC_E_STATE, "speed: 1 to 10");
	if (!s_titleStarted)
		return Fail(WIIUC_E_STATE, "no title");
	ApplySpeed((uint32)times);
	return 0;
}

void wiiuc_skip_preparation(void)
{
	NWHost_SkipShaderPreparation();
}

int wiiuc_stop(void)
{
	std::lock_guard l(s_api);
	ApplySpeed(1);
	if (!s_titleStarted)
		return 0;
	EndEngine();
	return 0;
}

void wiiuc_destroy(void)
{
	wiiuc_stop();
}

int wiiuc_can_restart(void)
{
	return s_titleStarted ? 0 : 1;
}

void wiiuc_set_buttons(uint32_t mask)
{
	nwhost::g_input.buttons.store(mask & WIIUC_BUTTON_MASK, std::memory_order_relaxed);
}

void wiiuc_set_sticks(float lx, float ly, float rx, float ry)
{
	auto& in = nwhost::g_input;
	in.lx.store(std::clamp(lx, -1.0f, 1.0f), std::memory_order_relaxed);
	in.ly.store(std::clamp(ly, -1.0f, 1.0f), std::memory_order_relaxed);
	in.rx.store(std::clamp(rx, -1.0f, 1.0f), std::memory_order_relaxed);
	in.ry.store(std::clamp(ry, -1.0f, 1.0f), std::memory_order_relaxed);
}

void wiiuc_set_touch(int down, float x, float y)
{
	auto& in = nwhost::g_input;
	in.tx.store(x, std::memory_order_relaxed);
	in.ty.store(y, std::memory_order_relaxed);
	in.touch.store(down != 0, std::memory_order_release);
}

void wiiuc_set_motion(const float* accel, const float* gyro)
{
	auto& in = nwhost::g_input;
	for (int i = 0; i < 3; i++)
	{
		if (accel)
			in.acc[i].store(accel[i], std::memory_order_relaxed);
		if (gyro)
			in.gyro[i].store(gyro[i], std::memory_order_relaxed);
	}
}

float wiiuc_get_vibration(void)
{
	return nwhost::g_input.vibration.load(std::memory_order_relaxed);
}

int wiiuc_get_stats(wiiuc_stats* out)
{
	if (!out)
		return WIIUC_E_FAILED;
	memset(out, 0, sizeof(*out));
	int stage;
	uint32 done, total;
	NWHost_ShaderProgress(stage, done, total);
	int st = s_state.load();
	if (st == WIIUC_STATE_RUNNING && stage != 0)
		st = WIIUC_STATE_PREPARING;
	out->state = st;
	out->shaders_done = done;
	out->shaders_total = total;
	out->shaders_pending = st == WIIUC_STATE_RUNNING ? NWHost_CompilesInFlight() : 0;
	out->frames = s_frames.load();
	std::lock_guard l(s_statsMutex);
	auto now = std::chrono::steady_clock::now();
	double secs = std::chrono::duration<double>(now - s_lastSample.t).count();
	if (s_lastSample.t.time_since_epoch().count() != 0 && secs >= 1.0)
	{
		double cpu = ProcessCpuSeconds();
		s_fps = (float)((out->frames - s_lastSample.frames) / secs);
		s_cpu = (float)((cpu - s_lastSample.cpu) / secs);
		s_lastSample = {now, out->frames, cpu};
	}
	out->fps = st == WIIUC_STATE_RUNNING ? s_fps : 0.0f;
	out->cpu_cores = s_cpu;
	return 0;
}

void wiiuc_set_frame_callback(wiiuc_frame_fn fn, void* ctx)
{
	s_frameCtx = ctx;
	s_frameFn.store(fn, std::memory_order_release);
}

int wiiuc_capture_frame(int screen, uint8_t* pixels, uint32_t capacity, uint32_t* width, uint32_t* height)
{
	if (screen != WIIUC_SCREEN_TV && screen != WIIUC_SCREEN_GAMEPAD)
		return Fail(WIIUC_E_FAILED, "unknown screen");
	if (!g_renderer || !s_titleStarted)
		return Fail(WIIUC_E_STATE, "no picture yet");
	bool held = s_paused.load() || s_frozen.load();
	uint64 before;
	{
		std::lock_guard l(s_captureMutex);
		before = s_capture[screen].serial;
	}
	if (!held || before == 0)
		RequestCapture();
	std::unique_lock l(s_captureMutex);
	if (!held || before == 0)
		s_captureCond.wait_for(l, std::chrono::seconds(held ? 0 : 2), [&] { return s_capture[screen].serial != before; });
	auto& c = s_capture[screen];
	if (c.serial == 0)
		return Fail(WIIUC_E_FAILED, "no picture yet");
	if (width)
		*width = (uint32)c.width;
	if (height)
		*height = (uint32)c.height;
	size_t need = (size_t)c.width * c.height * 4;
	if (!pixels || capacity < need)
		return 1;
	for (size_t i = 0, n = (size_t)c.width * c.height; i < n; i++)
	{
		pixels[i * 4] = c.rgb[i * 3];
		pixels[i * 4 + 1] = c.rgb[i * 3 + 1];
		pixels[i * 4 + 2] = c.rgb[i * 3 + 2];
		pixels[i * 4 + 3] = 255;
	}
	return 0;
}

int wiiuc_save_state(const char* path)
{
	if (!g_nwSaveStates)
		return Fail(WIIUC_E_UNSUPPORTED, "save states are off");
	if (!path)
		return Fail(WIIUC_E_FAILED, "no path");
	std::lock_guard l(s_api);
	int st = s_state.load();
	if (!s_titleStarted || (st != WIIUC_STATE_RUNNING && st != WIIUC_STATE_PAUSED))
		return Fail(WIIUC_E_STATE, "no running title");
	std::string why;
	nwstates::SaveStats stats{};
	int r = nwstates::SaveState(path, stats, why);
	if (r != 0)
		return Fail(r, "state not saved: " + why);
	nwhost::Log(1, fmt::format("state saved: {} ms (frozen {} ms, quiesce {} ms, write {} ms), {} MB raw, {} MB file, memory {} MB of {} MB mapped, {} threads ({} waits, {} timed, {} service, {} completed), {} open files, page query mismatches {}",
		stats.totalUs / 1000, stats.frozenUs / 1000, stats.quiesceUs / 1000, stats.writeUs / 1000, stats.rawBytes >> 20, stats.fileBytes >> 20, stats.memSaved >> 20,
		stats.memMapped >> 20, stats.threads, stats.canon.waits, stats.canon.timed, stats.canon.services, stats.canon.completed, stats.openFiles, stats.memQueryMismatch));
	return 0;
}

int wiiuc_load_state(const char* path)
{
	if (!g_nwSaveStates)
		return Fail(WIIUC_E_UNSUPPORTED, "save states are off");
	if (!path)
		return Fail(WIIUC_E_FAILED, "no path");
	std::lock_guard l(s_api);
	int st = s_state.load();
	if (!s_titleStarted || (st != WIIUC_STATE_RUNNING && st != WIIUC_STATE_PAUSED))
		return Fail(WIIUC_E_STATE, "no running title");
	std::string why;
	nwstates::LoadStats stats{};
	int r = nwstates::LoadState(path, stats, why);
	if (r != 0)
		return Fail(r, "state not loaded: " + why);
	uint64 gpuBytes = MetalRenderer::GetInstance() ? MetalRenderer::GetInstance()->GetDevice()->currentAllocatedSize() : 0;
	nwhost::Log(1, fmt::format("state loaded: {} ms (verify {} ms, quiesce {} ms, restore {} ms), warnings {:x}, files not reopened {}, gpu memory {} MB", stats.totalUs / 1000,
		stats.verifyUs / 1000, stats.quiesceUs / 1000, stats.restoreUs / 1000, stats.warnings, stats.filesNotReopened, gpuBytes >> 20));
	return 0;
}

int wiiuc_state_info(const char* path, wiiuc_state_summary* out)
{
	if (!path || !out)
		return Fail(WIIUC_E_FAILED, "no path");
	memset(out, 0, sizeof(*out));
	nwstates::StateHeader h{};
	auto r = nwstates::ReadHeader(path, h);
	if (r == nwstates::OpenResult::NotFound)
		return Fail(WIIUC_E_NOT_FOUND, "not found");
	if (r == nwstates::OpenResult::Damaged)
		return Fail(WIIUC_E_STATE_FILE, "damaged or not a state file");
	out->title_id = h.titleId;
	out->title_version = h.titleVersion;
	out->format = h.format;
	out->created_unix = h.createdUnix;
	out->file_size = h.fileSize;
	out->loadable = r == nwstates::OpenResult::Ok ? 1 : 0;
	out->reason = r == nwstates::OpenResult::Ok ? 0 : WIIUC_E_STATE_BUILD;
	if (r == nwstates::OpenResult::Ok && s_titleStarted && (h.titleId != CafeSystem::GetForegroundTitleId() || h.titleVersion != CafeSystem::GetForegroundTitleVersion()))
	{
		out->loadable = 0;
		out->reason = WIIUC_E_STATE_TITLE;
	}
	return 0;
}

int wiiuc_set_scaling(int mode)
{
	GetConfig().fullscreen_scaling = mode == 1 ? kStretch : kKeepAspectRatio;
	return 0;
}

int wiiuc_set_filter(int mode)
{
	GetConfig().upscale_filter = mode == 1 ? kNearestNeighborFilter : kBicubicFilter;
	GetConfig().downscale_filter = mode == 1 ? kNearestNeighborFilter : kLinearFilter;
	return 0;
}

int wiiuc_set_async_shaders(int mode)
{
	GetConfig().async_compile = mode != 0;
	return s_titleStarted ? 1 : 0;
}

int wiiuc_set_volume(int volume)
{
	nwhost::AudioSetVolume(volume);
	return 0;
}

void wiiuc_set_muted(int muted)
{
	nwhost::AudioSetMuted(muted != 0);
}

void wiiuc_set_thermal_state(int state)
{
	(void)state;
}

int wiiuc_set_option(const char* name, int32_t value)
{
	if (!name)
		return WIIUC_E_UNSUPPORTED;
	if (s_titleStarted)
		return WIIUC_E_STATE;
	if (strcmp(name, "cpu.side_exits") == 0)
	{
		g_nwSideExits = value != 0;
		return 0;
	}
	if (strcmp(name, "cpu.pair_handlers") == 0)
	{
		g_nwSuperInstr = value != 0;
		return 0;
	}
	if (strcmp(name, "cpu.fused_records") == 0)
	{
		g_nwFusedRecords = value != 0;
		return 0;
	}
	if (strcmp(name, "cpu.fused_table") == 0)
	{
		g_nwFusedTable = value == 1 ? 1 : 2;
		return 0;
	}
	if (strcmp(name, "gpu.merge_clears") == 0)
	{
		g_nwMergeClears = value != 0;
		return 0;
	}
	if (strcmp(name, "gpu.dead_stores") == 0)
	{
		g_nwDeadStores = value != 0;
		return 0;
	}
	if (strcmp(name, "gpu.defer_clears") == 0)
	{
		g_nwDeferClears = value != 0;
		return 0;
	}
	if (strcmp(name, "gpu.async_shaders") == 0)
	{
		GetConfig().async_compile = value != 0;
		return 0;
	}
	if (strcmp(name, "gpu.prepare_cap") == 0)
	{
		g_nwPrepareCapSeconds = std::max<int32_t>(value, 0);
		return 0;
	}
	if (strcmp(name, "audio.adaptive") == 0)
	{
		g_nwAudioAdaptive = value != 0;
		return 0;
	}
	if (strcmp(name, "audio.catch_up") == 0)
	{
		g_nwAudioCatchUp = value != 0;
		return 0;
	}
	if (strcmp(name, "save_states") == 0)
	{
		g_nwSaveStates = value != 0;
		return 0;
	}
	if (strcmp(name, "cpu.yield_rest") == 0)
	{
		coreinit::g_nwYieldRest = value != 0;
		return 0;
	}
	if (strcmp(name, "cpu.yield_wait") == 0)
	{
		coreinit::g_nwYieldWaitUs = value <= 0 ? 0 : value == 1 ? 50 : (uint32)std::min<int32_t>(value, 1000);
		return 0;
	}
	return WIIUC_E_UNSUPPORTED;
}

}
#pragma GCC visibility pop
