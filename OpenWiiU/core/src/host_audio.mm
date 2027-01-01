// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "audio/IAudioAPI.h"
#include "config/CemuConfig.h"
#include "host.h"
#include "nw_idle.h"
#include "wiiu_core.h"
#include <AudioToolbox/AudioToolbox.h>
#include <TargetConditionals.h>

std::shared_mutex g_audioMutex;
AudioAPIPtr g_tvAudio;
AudioAPIPtr g_padAudio;
AudioAPIPtr g_portalAudio;
std::atomic_int32_t g_padVolume = 0;
bool g_nwAudioAdaptive = true;
namespace snd_core { extern std::atomic<uint64> g_nwAxQueued, g_nwAxBusy, g_nwAxSkips; extern std::atomic<uint32> g_nwAxGapMaxUs; }

uint32 IAudioAPI::s_audioDelay = 2;
std::array<bool, IAudioAPI::AudioAPIEnd> IAudioAPI::s_availableApis{};

#ifdef NW_WIIU_MEASURE
#include <mach/mach_time.h>
static std::atomic<uint64_t> s_renderedFrames{0}, s_missingFrames{0}, s_shortCallbacks{0}, s_callbacks{0}, s_dropped{0};
struct TraceEvent
{
	uint64_t t;
	uint32_t kind, frames, queued, got;
};
static constexpr uint32_t kTraceMax = 1u << 20;
static constexpr size_t kPcmMax = 48000ull * 180 * 2;
static TraceEvent* s_trace;
static std::atomic<uint32_t> s_traceCount{0};
static float* s_pcm;
static std::atomic<size_t> s_pcmCount{0};
static void Trace(uint32_t kind, uint32_t frames, size_t queued, size_t got)
{
	if (!s_trace)
		return;
	uint32_t i = s_traceCount.fetch_add(1, std::memory_order_relaxed);
	if (i < kTraceMax)
		s_trace[i] = {mach_absolute_time(), kind, frames, (uint32_t)queued, (uint32_t)got};
}
static void TracePcm(const float* out, uint32_t frames)
{
	if (!s_pcm)
		return;
	size_t at = s_pcmCount.load(std::memory_order_relaxed);
	size_t n = std::min<size_t>(frames * 2, kPcmMax - at);
	memcpy(s_pcm + at, out, n * sizeof(float));
	s_pcmCount.store(at + n, std::memory_order_relaxed);
}
extern "C" __attribute__((visibility("default"))) void wiiuc_dev_audio(uint64_t* rendered, uint64_t* missing)
{
	*rendered = s_renderedFrames.load(std::memory_order_relaxed);
	*missing = s_missingFrames.load(std::memory_order_relaxed);
}
extern "C" __attribute__((visibility("default"))) void wiiuc_dev_audio_ext(uint64_t v[8])
{
	v[0] = s_callbacks.load(std::memory_order_relaxed);
	v[1] = s_shortCallbacks.load(std::memory_order_relaxed);
	v[2] = s_dropped.load(std::memory_order_relaxed);
	v[3] = snd_core::g_nwAxQueued.load(std::memory_order_relaxed);
	v[4] = snd_core::g_nwAxBusy.load(std::memory_order_relaxed);
	v[5] = snd_core::g_nwAxSkips.load(std::memory_order_relaxed);
	v[6] = s_renderedFrames.load(std::memory_order_relaxed);
	v[7] = s_missingFrames.load(std::memory_order_relaxed);
}
extern "C" __attribute__((visibility("default"))) void wiiuc_dev_audio_dump(const char* dir)
{
	if (!s_trace || !dir)
		return;
	std::string base(dir);
	if (FILE* f = fopen((base + "/audio-trace.bin").c_str(), "wb"))
	{
		mach_timebase_info_data_t tb;
		mach_timebase_info(&tb);
		uint32_t n = std::min(s_traceCount.load(), kTraceMax);
		fwrite(&tb, sizeof(tb), 1, f);
		fwrite(s_trace, sizeof(TraceEvent), n, f);
		fclose(f);
	}
	if (FILE* f = fopen((base + "/audio-out.f32").c_str(), "wb"))
	{
		fwrite(s_pcm, sizeof(float), s_pcmCount.load(), f);
		fclose(f);
	}
}
static void TraceInit()
{
	static bool done = false;
	if (done)
		return;
	done = true;
	if (!getenv("WIIUC_AUDIO_TRACE"))
		return;
	s_trace = (TraceEvent*)calloc(kTraceMax, sizeof(TraceEvent));
	s_pcm = (float*)calloc(kPcmMax, sizeof(float));
}
#endif

namespace
{
	struct AudioStats
	{
		std::atomic<uint64_t> played{0}, missing{0}, produced{0}, gaps{0}, dropped{0};
		std::atomic<uint64_t> levelSum{0}, levelCount{0};
		std::atomic<uint32_t> levelMin{UINT32_MAX}, rate{0}, target{0};
	} s_stats;

	class FrameRing
	{
	public:
		explicit FrameRing(size_t frames) : m_data(frames * 2), m_capacity(frames) {}

		size_t Queued() const { return m_write.load(std::memory_order_acquire) - m_read.load(std::memory_order_acquire); }

		bool Push(const sint16* frames, size_t count)
		{
			size_t w = m_write.load(std::memory_order_relaxed);
			if (m_capacity - (w - m_read.load(std::memory_order_acquire)) < count)
			{
#ifdef NW_WIIU_MEASURE
				s_dropped.fetch_add(1, std::memory_order_relaxed);
#endif
				return false;
			}
			for (size_t i = 0; i < count; i++)
			{
				size_t at = ((w + i) % m_capacity) * 2;
				m_data[at] = frames[i * 2];
				m_data[at + 1] = frames[i * 2 + 1];
			}
			m_write.store(w + count, std::memory_order_release);
			return true;
		}

		size_t MixInto(float* out, size_t count, float gain)
		{
			size_t r = m_read.load(std::memory_order_relaxed);
			size_t n = std::min(count, m_write.load(std::memory_order_acquire) - r);
			for (size_t i = 0; i < n; i++)
			{
				size_t at = ((r + i) % m_capacity) * 2;
				out[i * 2] += m_data[at] * gain;
				out[i * 2 + 1] += m_data[at + 1] * gain;
			}
			m_read.store(r + n, std::memory_order_release);
			return n;
		}

		void Clear() { m_read.store(m_write.load(std::memory_order_acquire), std::memory_order_release); }

	private:
		std::vector<sint16> m_data;
		size_t m_capacity;
		std::atomic<size_t> m_write{0}, m_read{0};
	};

	class Output
	{
	public:
		static Output& Get()
		{
			static Output* s = new Output();
			return *s;
		}

		FrameRing tv{48000 / 2}, pad{48000 / 2};
		std::atomic<bool> muted{false}, paused{false};
		std::atomic<bool> fast{false};
		std::atomic<float> volume{1.0f};
		std::atomic<int> padVolume{0};
		std::atomic<uint32_t> pull{0}, block{576}, safety{0};

		size_t TargetFrames(size_t base) const
		{
			const size_t b = block.load(std::memory_order_relaxed);
			const size_t p = pull.load(std::memory_order_relaxed);
			const size_t floor = (size_t)g_nwAudioFloorMs * 48;
			if (!floor)
				return std::max(base, p + b);
			return std::max({base, floor, p + b}) + safety.load(std::memory_order_relaxed);
		}

		size_t PrimeFrames(size_t frames) const
		{
			const size_t b = block.load(std::memory_order_relaxed);
			const size_t target = TargetFrames(b * 2);
			if (!g_nwAudioFloorMs)
				return target;
			return std::min(target, std::max<size_t>(frames, pull.load(std::memory_order_relaxed)) + b * 2);
		}

		void Start()
		{
			std::lock_guard l(m_mutex);
			if (m_unit)
				return;
			AudioComponentDescription d{};
			d.componentType = kAudioUnitType_Output;
#if TARGET_OS_IPHONE
			d.componentSubType = kAudioUnitSubType_RemoteIO;
#else
			d.componentSubType = kAudioUnitSubType_DefaultOutput;
#endif
			d.componentManufacturer = kAudioUnitManufacturer_Apple;
			AudioComponent c = AudioComponentFindNext(nullptr, &d);
			if (!c || AudioComponentInstanceNew(c, &m_unit) != noErr)
			{
				nwhost::Log(0, "audio: no output unit");
				m_unit = nullptr;
				return;
			}
			AudioStreamBasicDescription f{};
			f.mSampleRate = 48000;
			f.mFormatID = kAudioFormatLinearPCM;
			f.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
			f.mChannelsPerFrame = 2;
			f.mBitsPerChannel = 32;
			f.mFramesPerPacket = 1;
			f.mBytesPerFrame = 8;
			f.mBytesPerPacket = 8;
			AudioUnitSetProperty(m_unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input, 0, &f, sizeof(f));
			UInt32 maxFrames = 4096;
			AudioUnitSetProperty(m_unit, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &maxFrames, sizeof(maxFrames));
#ifdef NW_WIIU_MEASURE
			TraceInit();
#if !TARGET_OS_IPHONE
			if (const char* io = getenv("WIIUC_AUDIO_FRAMES"))
			{
				UInt32 n = (UInt32)atoi(io);
				OSStatus st = AudioUnitSetProperty(m_unit, kAudioDevicePropertyBufferFrameSize, kAudioUnitScope_Global, 0, &n, sizeof(n));
				nwhost::Log(0, "audio: io frames " + std::to_string(n) + " status " + std::to_string(st));
			}
#endif
#endif
			AURenderCallbackStruct cb{&Output::Render, this};
			AudioUnitSetProperty(m_unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof(cb));
			if (AudioUnitInitialize(m_unit) != noErr || AudioOutputUnitStart(m_unit) != noErr)
			{
				nwhost::Log(0, "audio: output unit did not start");
				AudioComponentInstanceDispose(m_unit);
				m_unit = nullptr;
			}
			else
			{
				AudioStreamBasicDescription hw{};
				UInt32 size = sizeof(hw);
				if (AudioUnitGetProperty(m_unit, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Output, 0, &hw, &size) == noErr)
					s_stats.rate.store((uint32_t)hw.mSampleRate, std::memory_order_relaxed);
				m_started.store(true, std::memory_order_release);
				if (paused)
					AudioOutputUnitStop(m_unit);
			}
		}

		bool Started() const { return m_started.load(std::memory_order_acquire); }

		void Stop()
		{
			std::lock_guard l(m_mutex);
			if (!m_unit)
				return;
			AudioOutputUnitStop(m_unit);
			AudioUnitUninitialize(m_unit);
			AudioComponentInstanceDispose(m_unit);
			m_unit = nullptr;
			m_started.store(false, std::memory_order_release);
			tv.Clear();
			pad.Clear();
			m_priming = true;
		}

		void SetPaused(bool on)
		{
			paused = on;
			std::lock_guard l(m_mutex);
			if (!m_unit)
				return;
			if (on)
				AudioOutputUnitStop(m_unit);
			else if (AudioOutputUnitStart(m_unit) != noErr)
				nwhost::Log(0, "audio: output unit did not start again");
		}

	private:
		static void Ramp(float* out, UInt32 from, UInt32 count, bool up)
		{
			for (UInt32 i = 0; i < count; i++)
			{
				const float level = up ? (float)(i + 1) / (count + 1) : (float)(count - i) / (count + 1);
				out[(from + i) * 2] *= level;
				out[(from + i) * 2 + 1] *= level;
			}
		}

		static OSStatus Render(void* ref, AudioUnitRenderActionFlags* flags, const AudioTimeStamp*, UInt32, UInt32 frames, AudioBufferList* io)
		{
			Output* self = (Output*)ref;
			float* out = (float*)io->mBuffers[0].mData;
			memset(out, 0, frames * 8);
			if (self->paused.load(std::memory_order_relaxed))
			{
				*flags |= kAudioUnitRenderAction_OutputIsSilence;
				return noErr;
			}
			float gain = self->muted.load(std::memory_order_relaxed) ? 0.0f : self->volume.load(std::memory_order_relaxed) / 32768.0f;
			const bool fast = self->fast.load(std::memory_order_relaxed);
			const bool adaptive = g_nwAudioAdaptive;
			self->m_windowMax = std::max(self->m_windowMax, frames);
			self->m_windowFrames += frames;
			if (frames > self->pull.load(std::memory_order_relaxed))
				self->pull.store(frames, std::memory_order_relaxed);
			else if (self->m_windowFrames >= kPullWindow)
				self->pull.store(self->m_windowMax, std::memory_order_relaxed);
			if (self->m_windowFrames >= kPullWindow)
			{
				self->m_windowMax = 0;
				self->m_windowFrames = 0;
			}
			const size_t queuedNow = self->tv.Queued();
			s_stats.played.fetch_add(frames, std::memory_order_relaxed);
			if (!fast)
			{
				const uint32_t level = (uint32_t)std::min<size_t>(queuedNow, UINT32_MAX);
				s_stats.levelSum.fetch_add(level, std::memory_order_relaxed);
				s_stats.levelCount.fetch_add(1, std::memory_order_relaxed);
				if (level < s_stats.levelMin.load(std::memory_order_relaxed))
					s_stats.levelMin.store(level, std::memory_order_relaxed);
			}
			if (adaptive && !fast && !self->m_priming)
				self->DecaySafety(frames);
			if (!fast && (adaptive ? self->m_priming : self->m_wasFast))
			{
				const size_t need = adaptive ? self->PrimeFrames(frames) : frames + kRefillFrames;
				if (queuedNow < need)
				{
					if (adaptive && self->padVolume.load(std::memory_order_relaxed) <= 0)
						self->pad.Clear();
					s_stats.missing.fetch_add(frames, std::memory_order_relaxed);
#ifdef NW_WIIU_MEASURE
					TracePcm(out, frames);
#endif
					return noErr;
				}
				if (adaptive)
				{
					self->m_priming = false;
					self->m_fadeIn = !self->m_wasFast;
				}
			}
#ifdef NW_WIIU_MEASURE
			const size_t before = self->tv.Queued();
#endif
			size_t got = self->tv.MixInto(out, frames, gain);
			if (!fast && got < frames)
			{
				s_stats.missing.fetch_add(frames - got, std::memory_order_relaxed);
				s_stats.gaps.fetch_add(1, std::memory_order_relaxed);
				if (adaptive)
				{
					const UInt32 tail = std::min<UInt32>((UInt32)got, 64);
					Ramp(out, (UInt32)got - tail, tail, false);
					self->m_priming = true;
					self->RaiseSafety();
				}
			}
#ifdef NW_WIIU_MEASURE
			s_renderedFrames.fetch_add(frames, std::memory_order_relaxed);
			s_missingFrames.fetch_add(frames - got, std::memory_order_relaxed);
			s_callbacks.fetch_add(1, std::memory_order_relaxed);
			if (got < frames)
				s_shortCallbacks.fetch_add(1, std::memory_order_relaxed);
			Trace(0, frames, before, got);
#endif
			int pv = self->padVolume.load(std::memory_order_relaxed);
			if (pv > 0)
				self->pad.MixInto(out, frames, gain * pv / 100.0f);
			else
				self->pad.Clear();
			if (fast || self->m_wasFast)
			{
				const UInt32 ramp = std::min<UInt32>(frames, 256);
				for (UInt32 i = 0; i < frames; i++)
				{
					const float level = !fast ? (i < ramp ? (float)i / ramp : 1.0f) : self->m_wasFast || i >= ramp ? 0.0f : (float)(ramp - i) / ramp;
					out[i * 2] *= level;
					out[i * 2 + 1] *= level;
				}
				if (fast)
				{
					self->tv.Clear();
					self->pad.Clear();
					self->m_priming = true;
				}
				self->m_wasFast = fast;
			}
			else if (self->m_fadeIn)
			{
				Ramp(out, 0, std::min<UInt32>(frames, 128), true);
				self->m_fadeIn = false;
			}
#ifdef NW_WIIU_MEASURE
			TracePcm(out, frames);
#endif
			return noErr;
		}

		std::mutex m_mutex;
		AudioComponentInstance m_unit = nullptr;
		static constexpr size_t kRefillFrames = 288;
		bool m_wasFast = false;
		bool m_priming = true;
		bool m_fadeIn = false;
		static constexpr UInt32 kPullWindow = 48000 * 30;
		static constexpr UInt32 kSafetyMax = 48 * 160;
		static constexpr UInt32 kSafetyHold = 48000 * 20;
		UInt32 m_windowMax = 0, m_windowFrames = 0, m_calmFrames = 0;
		std::atomic<bool> m_started{false};

		void RaiseSafety()
		{
			m_calmFrames = 0;
			if (!g_nwAudioFloorMs)
				return;
			const uint32_t b = block.load(std::memory_order_relaxed);
			safety.store(std::min<uint32_t>(safety.load(std::memory_order_relaxed) + b * 2, kSafetyMax), std::memory_order_relaxed);
		}

		void DecaySafety(UInt32 frames)
		{
			m_calmFrames += frames;
			if (m_calmFrames < kSafetyHold)
				return;
			m_calmFrames = 0;
			const uint32_t b = block.load(std::memory_order_relaxed), cur = safety.load(std::memory_order_relaxed);
			safety.store(cur > b ? cur - b : 0, std::memory_order_relaxed);
		}
	};

	class HostAudioDevice : public IAudioAPI
	{
	public:
		HostAudioDevice(AudioType type, uint32 samplerate, uint32 channels, uint32 samplesPerBlock, uint32 bitsPerSample)
			: IAudioAPI(samplerate, channels, samplesPerBlock, bitsPerSample), m_type(type) {}

		AudioAPI GetType() const override { return Cubeb; }

		FrameRing& Ring() const { return m_type == Gamepad ? Output::Get().pad : Output::Get().tv; }

		bool Ignored() const
		{
			return g_nwAudioAdaptive && m_type == Gamepad && Output::Get().padVolume.load(std::memory_order_relaxed) <= 0;
		}

		size_t Target() const
		{
			const size_t base = (size_t)m_samplesPerBlock * GetAudioDelay();
			return g_nwAudioAdaptive ? Output::Get().TargetFrames(base) : base;
		}

		bool NeedAdditionalBlocks() const override
		{
			return !Ignored() && Ring().Queued() < Target();
		}

		sint32 FillState() const override
		{
			if (Ignored())
				return 2;
			const size_t queued = Ring().Queued(), target = Target();
			if (queued < target)
				return g_nwAudioFloorMs && queued + (size_t)m_samplesPerBlock * 4 < target ? -2 : -1;
			return queued > target + (size_t)m_samplesPerBlock * 3 ? 1 : 0;
		}

		bool FeedBlock(sint16* data) override
		{
			if (Output::Get().fast.load(std::memory_order_relaxed))
				return true;
			const bool ok = m_channels == 2 ? Ring().Push(data, m_samplesPerBlock) : PushMixed(data);
			if (m_type != Gamepad)
			{
				if (ok)
					s_stats.produced.fetch_add(m_samplesPerBlock, std::memory_order_relaxed);
				else
					s_stats.dropped.fetch_add(1, std::memory_order_relaxed);
#ifdef NW_WIIU_MEASURE
				Trace(1, m_samplesPerBlock, Ring().Queued(), ok);
#endif
			}
			return ok;
		}

		bool PushMixed(sint16* data)
		{
			m_mix.resize(m_samplesPerBlock * 2);
			for (uint32 i = 0; i < m_samplesPerBlock; i++)
			{
				m_mix[i * 2] = data[i * m_channels];
				m_mix[i * 2 + 1] = data[i * m_channels + (m_channels > 1 ? 1 : 0)];
			}
			return Ring().Push(m_mix.data(), m_samplesPerBlock);
		}

		bool Play() override
		{
			m_playing = true;
			if (!Output::Get().Started())
				Output::Get().Start();
			return true;
		}

		bool Stop() override
		{
			m_playing = false;
			return true;
		}

	private:
		AudioType m_type;
		std::vector<sint16> m_mix;
	};
}

extern "C" __attribute__((visibility("default"))) int wiiuc_get_audio_stats(wiiuc_audio_stats* out)
{
	if (!out)
		return -1;
	memset(out, 0, sizeof(*out));
	Output& o = Output::Get();
	out->frames_played = s_stats.played.load(std::memory_order_relaxed);
	out->frames_missing = s_stats.missing.load(std::memory_order_relaxed);
	out->frames_produced = s_stats.produced.load(std::memory_order_relaxed);
	out->gaps = s_stats.gaps.load(std::memory_order_relaxed);
	out->blocks_dropped = s_stats.dropped.load(std::memory_order_relaxed);
	out->late_slots = snd_core::g_nwAxBusy.load(std::memory_order_relaxed);
	out->slot_resets = snd_core::g_nwAxSkips.load(std::memory_order_relaxed);
	const uint64_t sum = s_stats.levelSum.exchange(0, std::memory_order_relaxed);
	const uint64_t count = s_stats.levelCount.exchange(0, std::memory_order_relaxed);
	const uint32_t low = s_stats.levelMin.exchange(UINT32_MAX, std::memory_order_relaxed);
	out->level_min_ms = low == UINT32_MAX ? 0.0f : low / 48.0f;
	out->level_avg_ms = count ? (float)((double)sum / count / 48.0) : 0.0f;
	out->target_ms = g_nwAudioAdaptive ? o.TargetFrames((size_t)o.block.load(std::memory_order_relaxed) * 2) / 48.0f : 0.0f;
	out->update_gap_max_ms = snd_core::g_nwAxGapMaxUs.exchange(0, std::memory_order_relaxed) / 1000.0f;
	out->max_pull = o.pull.load(std::memory_order_relaxed);
	out->output_rate = s_stats.rate.load(std::memory_order_relaxed);
	return 0;
}

namespace nwhost
{
	void AudioSetMuted(bool muted) { Output::Get().muted = muted; }
	void AudioSetFast(bool fast) { Output::Get().fast = fast; }
	void AudioSetPaused(bool paused) { Output::Get().SetPaused(paused); }
	void AudioSetVolume(int volume) { Output::Get().volume = std::clamp(volume, 0, 100) / 100.0f; }
	void AudioShutdown() { Output::Get().Stop(); }
}

IAudioAPI::IAudioAPI(uint32 samplerate, uint32 channels, uint32 samples_per_block, uint32 bits_per_sample)
	: m_samplerate(samplerate), m_channels(channels), m_samplesPerBlock(samples_per_block), m_bitsPerSample(bits_per_sample)
{
	m_bytesPerBlock = samples_per_block * channels * (bits_per_sample / 8);
}

void IAudioAPI::PrintLogging() {}
void IAudioAPI::InitWFX(sint32, sint32, sint32) {}

void IAudioAPI::InitializeStatic()
{
	s_audioDelay = std::max<sint32>(GetConfig().audio_delay, 2);
	s_availableApis[Cubeb] = true;
}

bool IAudioAPI::IsAudioAPIAvailable(AudioAPI api)
{
	return (size_t)api < s_availableApis.size() && s_availableApis[api];
}

AudioAPIPtr IAudioAPI::CreateDeviceFromConfig(AudioType type, sint32 rate, sint32 samples_per_block, sint32 bits_per_sample)
{
	return CreateDeviceFromConfig(type, rate, 2, samples_per_block, bits_per_sample);
}

AudioAPIPtr IAudioAPI::CreateDeviceFromConfig(AudioType type, sint32 rate, sint32 channels, sint32 samples_per_block, sint32 bits_per_sample)
{
	if (type == Portal || bits_per_sample != 16 || rate != 48000)
		return {};
	if (type == Gamepad)
		Output::Get().padVolume = GetConfig().pad_volume;
	else
		Output::Get().block = (uint32_t)samples_per_block;
	return std::make_unique<HostAudioDevice>(type, rate, channels, samples_per_block, bits_per_sample);
}

AudioAPIPtr IAudioAPI::CreateDevice(AudioAPI, const DeviceDescriptionPtr&, sint32, sint32, sint32, sint32)
{
	return {};
}

std::vector<IAudioAPI::DeviceDescriptionPtr> IAudioAPI::GetDevices(AudioAPI)
{
	return {};
}

void IAudioAPI::SetAudioDelayOverride(uint32 delay)
{
	m_audioDelayOverride = delay;
}

uint32 IAudioAPI::GetAudioDelay() const
{
	return m_audioDelayOverride > 0 ? m_audioDelayOverride : s_audioDelay;
}

AudioChannels IAudioAPI::AudioTypeToChannels(AudioType) { return kStereo; }
std::wstring IAudioAPI::GetDeviceFromType(AudioType) { return L"default"; }
sint32 IAudioAPI::GetVolumeFromType(AudioType) { return 100; }
