// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "audio/IAudioAPI.h"
#include "config/CemuConfig.h"
#include "host.h"
#include <AudioToolbox/AudioToolbox.h>
#include <TargetConditionals.h>

std::shared_mutex g_audioMutex;
AudioAPIPtr g_tvAudio;
AudioAPIPtr g_padAudio;
AudioAPIPtr g_portalAudio;
std::atomic_int32_t g_padVolume = 0;

uint32 IAudioAPI::s_audioDelay = 2;
std::array<bool, IAudioAPI::AudioAPIEnd> IAudioAPI::s_availableApis{};

#ifdef NW_WIIU_MEASURE
static std::atomic<uint64_t> s_renderedFrames{0}, s_missingFrames{0};
extern "C" __attribute__((visibility("default"))) void wiiuc_dev_audio(uint64_t* rendered, uint64_t* missing)
{
	*rendered = s_renderedFrames.load(std::memory_order_relaxed);
	*missing = s_missingFrames.load(std::memory_order_relaxed);
}
#endif

namespace
{
	class FrameRing
	{
	public:
		explicit FrameRing(size_t frames) : m_data(frames * 2), m_capacity(frames) {}

		size_t Queued() const { return m_write.load(std::memory_order_acquire) - m_read.load(std::memory_order_acquire); }

		bool Push(const sint16* frames, size_t count)
		{
			size_t w = m_write.load(std::memory_order_relaxed);
			if (m_capacity - (w - m_read.load(std::memory_order_acquire)) < count)
				return false;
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
			AURenderCallbackStruct cb{&Output::Render, this};
			AudioUnitSetProperty(m_unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof(cb));
			if (AudioUnitInitialize(m_unit) != noErr || AudioOutputUnitStart(m_unit) != noErr)
			{
				nwhost::Log(0, "audio: output unit did not start");
				AudioComponentInstanceDispose(m_unit);
				m_unit = nullptr;
			}
			else if (paused)
				AudioOutputUnitStop(m_unit);
		}

		void Stop()
		{
			std::lock_guard l(m_mutex);
			if (!m_unit)
				return;
			AudioOutputUnitStop(m_unit);
			AudioUnitUninitialize(m_unit);
			AudioComponentInstanceDispose(m_unit);
			m_unit = nullptr;
			tv.Clear();
			pad.Clear();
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
			if (!fast && self->m_wasFast && self->tv.Queued() < frames + kRefillFrames)
				return noErr;
			size_t got = self->tv.MixInto(out, frames, gain);
#ifdef NW_WIIU_MEASURE
			s_renderedFrames.fetch_add(frames, std::memory_order_relaxed);
			s_missingFrames.fetch_add(frames - got, std::memory_order_relaxed);
#else
			(void)got;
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
				}
				self->m_wasFast = fast;
			}
			return noErr;
		}

		std::mutex m_mutex;
		AudioComponentInstance m_unit = nullptr;
		static constexpr size_t kRefillFrames = 288;
		bool m_wasFast = false;
	};

	class HostAudioDevice : public IAudioAPI
	{
	public:
		HostAudioDevice(AudioType type, uint32 samplerate, uint32 channels, uint32 samplesPerBlock, uint32 bitsPerSample)
			: IAudioAPI(samplerate, channels, samplesPerBlock, bitsPerSample), m_type(type) {}

		AudioAPI GetType() const override { return Cubeb; }

		FrameRing& Ring() const { return m_type == Gamepad ? Output::Get().pad : Output::Get().tv; }

		bool NeedAdditionalBlocks() const override
		{
			return Ring().Queued() < (size_t)m_samplesPerBlock * GetAudioDelay();
		}

		bool FeedBlock(sint16* data) override
		{
			if (Output::Get().fast.load(std::memory_order_relaxed))
				return true;
			if (m_channels == 2)
				return Ring().Push(data, m_samplesPerBlock);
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
