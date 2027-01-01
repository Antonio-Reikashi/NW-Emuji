// SPDX-FileCopyrightText: 2026 Antonio Ciccarelli (Nihon-go Wayfinder)
// SPDX-License-Identifier: GPL-3.0-or-later

#include <thread>
#include <unistd.h>

static std::string WarmupKeyDirectory()
{
	NSString* caches = [NSSearchPathForDirectoriesInDomains(NSCachesDirectory, NSUserDomainMask, YES) firstObject];
	const std::string root = caches.length ? std::string([caches UTF8String]) : EmuFolders::Cache;
	return Path::Combine(root, "metal_pipeline_keys");
}

struct HWPipelineCacheMTL
{
	GSMTLDevice device;
	MRCOwned<MTLFunctionConstantValues*> constants;
	MRCOwned<MTLVertexDescriptor*> vertex;
	MRCOwned<id<MTLFunction>> vs[6 << 3];
	std::string identity;
	std::mutex mutex;
	std::unordered_map<GSHWDrawConfig::PSSelector, MRCOwned<id<MTLFunction>>> m_hw_ps;
	std::unordered_map<PipelineSelectorMTL, MRCOwned<id<MTLRenderPipelineState>>> m_hw_pipeline;
	std::unordered_set<PipelineSelectorMTL> warmed;
	dispatch_queue_t queue = dispatch_queue_create("org.armsx2.gs-pipeline-warmup", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
	~HWPipelineCacheMTL() { dispatch_release(queue); }
};

struct HWPipelineSessionMTL
{
	std::atomic<bool> cancelled{false};
	std::atomic<bool> discard_records{false};
	std::shared_ptr<GSCacheFile::Pack> pack;
	std::shared_ptr<GSCacheFile::Pack> common;
	std::vector<PipelineSelectorMTL> keys;
	std::string serial;
	u32 crc = 0;
	u32 wait_count = 0;
	bool common_only = false;
	std::atomic<bool> loaded{false};
	std::atomic<bool> background{false};
	std::atomic<bool> tail{false};
	std::atomic<u32> next{0};
	std::atomic<u32> done{0};
	std::atomic<u32> waited_done{0};
	void Record(const PipelineSelectorMTL& key)
	{
		if (discard_records.load(std::memory_order_relaxed))
			return;
		if (!pack || !pack->Put(1, &key, sizeof(key), nullptr, 0, 0, false))
			return;
		pack->Write();
		if (!common)
			return;
		std::vector<u8> unused;
		u32 games = 0;
		common->Get(1, &key, sizeof(key), &unused, &games);
		if (common->Put(1, &key, sizeof(key), nullptr, 0, games + 1, true))
			common->Write();
	}
};

static MRCOwned<id<MTLRenderPipelineState>> BuildHWPipeline(const PipelineSelectorMTL&, HWPipelineCacheMTL&);

#define NW_SELECTOR_PROBE(type, field) \
	{ \
		type probe; \
		std::memset(static_cast<void*>(&probe), 0, sizeof(probe)); \
		probe.field = static_cast<decltype(probe.field)>(1); \
		layout.append(reinterpret_cast<const char*>(&probe), sizeof(probe)); \
	}

static const std::string& SelectorLayout()
{
	static const std::string text = [] {
		using PS = GSHWDrawConfig::PSSelector;
		using VS = GSHWDrawConfig::VSSelector;
		using Extras = PipelineSelectorExtrasMTL;
		std::string layout;
		NW_SELECTOR_PROBE(PS, fst) NW_SELECTOR_PROBE(PS, iip) NW_SELECTOR_PROBE(PS, aem_fmt) NW_SELECTOR_PROBE(PS, pal_fmt)
		NW_SELECTOR_PROBE(PS, dst_fmt) NW_SELECTOR_PROBE(PS, depth_fmt) NW_SELECTOR_PROBE(PS, aem) NW_SELECTOR_PROBE(PS, fba)
		NW_SELECTOR_PROBE(PS, fog) NW_SELECTOR_PROBE(PS, date) NW_SELECTOR_PROBE(PS, atst) NW_SELECTOR_PROBE(PS, afail)
		NW_SELECTOR_PROBE(PS, ztst) NW_SELECTOR_PROBE(PS, tfx) NW_SELECTOR_PROBE(PS, tcc) NW_SELECTOR_PROBE(PS, wms)
		NW_SELECTOR_PROBE(PS, wmt) NW_SELECTOR_PROBE(PS, adjs) NW_SELECTOR_PROBE(PS, adjt) NW_SELECTOR_PROBE(PS, ltf)
		NW_SELECTOR_PROBE(PS, shuffle) NW_SELECTOR_PROBE(PS, shuffle_same) NW_SELECTOR_PROBE(PS, process_ba)
		NW_SELECTOR_PROBE(PS, process_rg) NW_SELECTOR_PROBE(PS, shuffle_across) NW_SELECTOR_PROBE(PS, real16src)
		NW_SELECTOR_PROBE(PS, write_rg) NW_SELECTOR_PROBE(PS, fbmask) NW_SELECTOR_PROBE(PS, quantize_color)
		NW_SELECTOR_PROBE(PS, substitute_alpha) NW_SELECTOR_PROBE(PS, blend_a) NW_SELECTOR_PROBE(PS, blend_b)
		NW_SELECTOR_PROBE(PS, blend_c) NW_SELECTOR_PROBE(PS, blend_d) NW_SELECTOR_PROBE(PS, blend_hw)
		NW_SELECTOR_PROBE(PS, a_masked) NW_SELECTOR_PROBE(PS, colclip_hw) NW_SELECTOR_PROBE(PS, rta_correction)
		NW_SELECTOR_PROBE(PS, rta_source_correction) NW_SELECTOR_PROBE(PS, replacement_alpha_snap)
		NW_SELECTOR_PROBE(PS, colclip) NW_SELECTOR_PROBE(PS, blend_mix) NW_SELECTOR_PROBE(PS, round_inv)
		NW_SELECTOR_PROBE(PS, fixed_one_a) NW_SELECTOR_PROBE(PS, pabe) NW_SELECTOR_PROBE(PS, no_color)
		NW_SELECTOR_PROBE(PS, no_color1) NW_SELECTOR_PROBE(PS, af_in_src1) NW_SELECTOR_PROBE(PS, channel)
		NW_SELECTOR_PROBE(PS, dither) NW_SELECTOR_PROBE(PS, dither_adjust) NW_SELECTOR_PROBE(PS, zclamp)
		NW_SELECTOR_PROBE(PS, zfloor) NW_SELECTOR_PROBE(PS, tcoffsethack) NW_SELECTOR_PROBE(PS, urban_chaos_hle)
		NW_SELECTOR_PROBE(PS, tales_of_abyss_hle) NW_SELECTOR_PROBE(PS, tex_is_fb) NW_SELECTOR_PROBE(PS, automatic_lod)
		NW_SELECTOR_PROBE(PS, manual_lod) NW_SELECTOR_PROBE(PS, region_rect) NW_SELECTOR_PROBE(PS, native_texel_grid)
		NW_SELECTOR_PROBE(PS, sprite_edge_clamp) NW_SELECTOR_PROBE(PS, scanmsk) NW_SELECTOR_PROBE(PS, aa1)
		NW_SELECTOR_PROBE(PS, abe) NW_SELECTOR_PROBE(PS, sw_aniso) NW_SELECTOR_PROBE(PS, rov_color)
		NW_SELECTOR_PROBE(PS, rov_depth)
		NW_SELECTOR_PROBE(VS, fst) NW_SELECTOR_PROBE(VS, iip) NW_SELECTOR_PROBE(VS, point_size) NW_SELECTOR_PROBE(VS, expand)
		NW_SELECTOR_PROBE(Extras, rt) NW_SELECTOR_PROBE(Extras, writemask) NW_SELECTOR_PROBE(Extras, src_factor)
		NW_SELECTOR_PROBE(Extras, dst_factor) NW_SELECTOR_PROBE(Extras, src_factor_alpha) NW_SELECTOR_PROBE(Extras, dst_factor_alpha)
		NW_SELECTOR_PROBE(Extras, blend_op) NW_SELECTOR_PROBE(Extras, blend_enable) NW_SELECTOR_PROBE(Extras, has_depth)
		NW_SELECTOR_PROBE(Extras, has_stencil) NW_SELECTOR_PROBE(Extras, has_rt1)
		return layout;
	}();
	return text;
}

#undef NW_SELECTOR_PROBE

static std::string ShaderLibraryDigest(GSMTLDevice::MetalVersion version)
{
	const char* name = version >= GSMTLDevice::MetalVersion::Metal23 ? "Metal23" :
		version >= GSMTLDevice::MetalVersion::Metal22 ? "Metal22" :
		version >= GSMTLDevice::MetalVersion::Metal21 ? "Metal21" : "default";
	NSString* path = [[NSBundle mainBundle] pathForResource:[NSString stringWithUTF8String:name] ofType:@"metallib"];
	const std::string file = path ? std::string([path UTF8String]) : Path::Combine(EmuFolders::Resources, std::string(name) + ".metallib");
	const auto bytes = FileSystem::ReadBinaryFile(file.c_str());
	if (!bytes.has_value() || bytes->empty())
		return std::string(name);
	return GSCacheFile::Hash128(bytes->data(), bytes->size()).ToHex();
}

void GSDeviceMTL::InitHWPipelineCache()
{
	if (m_pipeline_cache)
		return;
	auto cache = std::make_shared<HWPipelineCacheMTL>();
	cache->device = m_dev;
	cache->constants = MRCTransfer((MTLFunctionConstantValues*)[m_fn_constants copy]);
	cache->vertex = MRCTransfer((MTLVertexDescriptor*)[m_hw_vertex copy]);
	for (size_t i = 0; i < std::size(m_hw_vs); ++i)
		cache->vs[i] = m_hw_vs[i];
	static GSMTLDevice::MetalVersion library_version = GSMTLDevice::MetalVersion::Metal20;
	static std::string library;
	if (library.empty() || library_version != m_dev.features.shader_version)
	{
		library_version = m_dev.features.shader_version;
		library = ShaderLibraryDigest(library_version);
	}
	const std::string& layout = SelectorLayout();
	std::ostringstream identity;
	identity << library << ' ' << m_features.framebuffer_fetch << m_features.depth_feedback
		<< m_dev.features.rov_requires_r32 << m_dev.features.rov_requires_rt
		<< m_dev.features.broken_shader_depth << ' ' << static_cast<unsigned>(m_dev.features.shader_version) << ' '
		<< GSCacheFile::Hash128(layout.data(), layout.size()).ToHex();
	cache->identity = identity.str();
	m_pipeline_cache = std::move(cache);
}

void GSDeviceMTL::CancelHWPipelineWarmup(bool discard_records)
{
	if (m_pipeline_session)
	{
		m_pipeline_session->cancelled.store(true, std::memory_order_relaxed);
		m_pipeline_session->discard_records.store(discard_records, std::memory_order_relaxed);
	}
	m_pipeline_session.reset();
}

void GSDeviceMTL::PrepareShaderCacheClear()
{
	CancelHWPipelineWarmup(true);
	if (m_pipeline_cache)
	{
		const auto dir = WarmupKeyDirectory();
		dispatch_async(m_pipeline_cache->queue, ^{ FileSystem::RecursiveDeleteDirectory(dir.c_str()); });
	}
}

static void WarmupWork(HWPipelineSessionMTL& session, HWPipelineCacheMTL& cache, bool helper)
{
	const bool was_background = GSShaderCompileIndicator::t_background;
	GSShaderCompileIndicator::t_background = true;
#if defined(NW_DEVICE_WAIT_STATS) && NW_DEVICE_WAIT_STATS
	const u64 start = Common::Timer::GetCurrentValue();
#endif
	const u32 count = static_cast<u32>(session.keys.size());
	for (;;)
	{
		if (session.cancelled.load(std::memory_order_relaxed))
			break;
		if (helper && session.background.load(std::memory_order_relaxed))
			break;
		const u32 index = session.next.fetch_add(1, std::memory_order_relaxed);
		if (index >= count)
			break;
		const PipelineSelectorMTL& key = session.keys[index];
		bool present;
		{
			std::lock_guard lock(cache.mutex);
			present = cache.m_hw_pipeline.find(key) != cache.m_hw_pipeline.end();
		}
		if (!present)
		{
			auto pipeline = BuildHWPipeline(key, cache);
			if (pipeline && !session.cancelled.load(std::memory_order_relaxed))
			{
				std::lock_guard lock(cache.mutex);
				if (cache.m_hw_pipeline.emplace(key, std::move(pipeline)).second)
				{
					cache.warmed.insert(key);
					NWGSPipelineWarmup::Add(NWGSPipelineWarmup::Built, 1);
				}
			}
		}
		if (index < session.wait_count)
			session.waited_done.fetch_add(1, std::memory_order_release);
		session.done.fetch_add(1, std::memory_order_release);
	}
#if defined(NW_DEVICE_WAIT_STATS) && NW_DEVICE_WAIT_STATS
	NWGSPipelineWarmup::Add(NWGSPipelineWarmup::WarmupTicks, Common::Timer::GetCurrentValue() - start);
#endif
	GSShaderCompileIndicator::t_background = was_background;
}

static void StartWarmupTail(const std::shared_ptr<HWPipelineSessionMTL>& session, const std::shared_ptr<HWPipelineCacheMTL>& cache)
{
	if (session->tail.exchange(true) || session->next.load(std::memory_order_relaxed) >= session->keys.size())
		return;
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{ @autoreleasepool {
		WarmupWork(*session, *cache, false);
	}});
}

static bool PrepareBeforeFirstFrame()
{
	const char* env = getenv("NW_GS_PREWARM");
	return !(env && env[0] == '0');
}

static double PrepareCapMs(const char* name, double fallback)
{
	const char* env = getenv(name);
	const double value = env ? atof(env) : 0.0;
	return value > 0.0 ? value : fallback;
}

static constexpr size_t CommonBootstrapLimit = 512;

static u32 PrepareWorkerCount()
{
	const unsigned cores = std::thread::hardware_concurrency();
	return cores > 2 ? std::min(4u, cores - 2) : 1u;
}

void GSDeviceMTL::SetGameIdentity(const std::string& serial, u32 crc)
{
	if (!serial.empty() && !GSConfig.DisableShaderCache && m_pipeline_cache && m_pipeline_session &&
		m_pipeline_session->serial == serial && m_pipeline_session->crc == crc)
	{
		return;
	}
	CancelHWPipelineWarmup(false);
	if (serial.empty() || GSConfig.DisableShaderCache)
		return;
	InitHWPipelineCache();
	auto cache = m_pipeline_cache;
	auto session = std::make_shared<HWPipelineSessionMTL>();
	session->serial = serial;
	session->crc = crc;
	m_pipeline_session = session;

	GSCacheFile::Stamp stamp;
	stamp.Add("format", 2).Add("key_size", sizeof(PipelineSelectorMTL)).Add("renderer", cache->identity);
	const auto identity_hash = GSCacheFile::Hash128(cache->identity.data(), cache->identity.size());
	const std::string dir = WarmupKeyDirectory();
	const std::string prefix = Path::SanitizeFileName(fmt::format("{}_{:08X}_", serial, crc));
	const std::string stem = prefix + GSCacheFile::ShortName(identity_hash);
	const std::string common_prefix = "_common_";
	const std::string common_stem = common_prefix + GSCacheFile::ShortName(identity_hash);

	static std::string shown_serial;
	const bool same_game = serial == shown_serial;
	shown_serial = serial;
	const bool prepare = PrepareBeforeFirstFrame() &&
		!(same_game && NWGSPipelineWarmup::picture_shown.load(std::memory_order_relaxed));
	const u32 workers = prepare ? PrepareWorkerCount() : 0;
	dispatch_async(cache->queue, ^{ @autoreleasepool {
		if (session->discard_records.load(std::memory_order_relaxed))
		{
			session->loaded.store(true, std::memory_order_release);
			return;
		}
		session->pack = GSCacheFile::OpenPack(dir, prefix, stem,
			static_cast<GSCacheFile::Kind>(0x594B4D31), stamp);
		session->common = GSCacheFile::OpenPack(dir, common_prefix, common_stem,
			static_cast<GSCacheFile::Kind>(0x594B4D31), stamp);
		std::vector<std::pair<PipelineSelectorMTL, u32>> keys;
		const auto read_keys = [&keys](const GSCacheFile::Pack& from) { from.ForEach(1, [&](const u8* bytes, u32 size, const std::vector<u8>& data, u32 games) {
			if (size != sizeof(PipelineSelectorMTL) || !data.empty())
				return;
			PipelineSelectorMTL key;
			std::memcpy(static_cast<void*>(&key), bytes, sizeof(key));
			if (key.vs.expand > GSShader::VSExpand::TriangleAA1 || key.ps.af_in_src1 ||
				key.extras.rt > GSTexture::Format::PrimID || key.extras.blend_op > GSDevice::OP_REV_SUBTRACT ||
				key.pad[0] || key.pad[1] || key.pad[2])
				return;
			keys.emplace_back(key, games);
		}); };
		read_keys(*session->pack);
		const size_t own = keys.size();
		if (!own && session->common)
		{
			read_keys(*session->common);
			keys.erase(std::remove_if(keys.begin(), keys.end(), [](const auto& entry) { return entry.second < 2; }), keys.end());
			std::stable_sort(keys.begin(), keys.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
			if (keys.size() > CommonBootstrapLimit)
				keys.resize(CommonBootstrapLimit);
		}
		for (const auto& [key, games] : keys)
			session->keys.push_back(key);
		session->common_only = own == 0;
		session->wait_count = static_cast<u32>(session->keys.size());
		session->loaded.store(true);
		if (session->keys.empty())
			return;
		if (!session->background.load())
			for (u32 i = 0; i < workers; ++i)
				dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{ @autoreleasepool {
					WarmupWork(*session, *cache, true);
				}});
		if (!workers || session->background.load())
			StartWarmupTail(session, cache);
	}});

	if (!prepare)
		return;
	using namespace NWGSPipelineWarmup;
	prepared.store(0, std::memory_order_relaxed);
	prepare_total.store(0, std::memory_order_relaxed);
	skip.store(false, std::memory_order_relaxed);
	preparing.store(true, std::memory_order_release);
	const u64 start = Common::Timer::GetCurrentValue();
	const double cap_ms = PrepareCapMs("NW_GS_PREWARM_CAP_MS", 20000.0);
	const double common_cap_ms = std::min(cap_ms, PrepareCapMs("NW_GS_PREWARM_COMMON_CAP_MS", 2000.0));
	bool skipped = false, capped = false;
	u32 total = 0;
	for (;;)
	{
		const double elapsed = Common::Timer::ConvertValueToMilliseconds(Common::Timer::GetCurrentValue() - start);
		if (session->loaded.load(std::memory_order_acquire))
		{
			total = session->wait_count;
			prepare_total.store(total, std::memory_order_relaxed);
			const u32 now_done = std::min(session->waited_done.load(std::memory_order_acquire), total);
			prepared.store(now_done, std::memory_order_relaxed);
			if (now_done >= total)
				break;
			if (session->common_only && elapsed >= common_cap_ms) { capped = true; break; }
		}
		if (skip.load(std::memory_order_relaxed)) { skipped = true; break; }
		if (elapsed >= cap_ms) { capped = true; break; }
		usleep(2000);
	}
	session->background.store(true);
	if (session->loaded.load())
		StartWarmupTail(session, cache);
	preparing.store(false, std::memory_order_release);
	const bool loaded = session->loaded.load(std::memory_order_acquire);
	Console.WriteLn("@@NW_GS_PREWARM@@ keys=%u queued=%zu prepared=%u wait_ms=%.1f helpers=%u skipped=%d capped=%d common_only=%d",
		total, loaded ? session->keys.size() : size_t{0}, prepared.load(std::memory_order_relaxed),
		Common::Timer::ConvertValueToMilliseconds(Common::Timer::GetCurrentValue() - start), workers, skipped, capped,
		loaded ? static_cast<int>(session->common_only) : -1);
}
