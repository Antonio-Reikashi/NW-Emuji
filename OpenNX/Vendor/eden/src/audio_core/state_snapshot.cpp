// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#include <algorithm>
#include <cstring>
#include <format>
#include <mutex>

#include "audio_core/out/audio_out_system.h"
#include "audio_core/renderer/effect/effect_reset.h"
#include "audio_core/renderer/sink/circular_buffer_sink_info.h"
#include "audio_core/renderer/sink/device_sink_info.h"
#include "audio_core/renderer/system.h"
#include "audio_core/state_snapshot.h"
#include "common/state_stream.h"

namespace AudioCore {

namespace {

std::mutex g_sessions_mutex;
std::vector<Renderer::System*> g_renderers;
std::vector<AudioOut::System*> g_outputs;

constexpr u32 NoIndex = 0xFFFFFFFF;

}

void RegisterForSnapshot(Renderer::System* system) {
    std::scoped_lock lk{g_sessions_mutex};
    g_renderers.push_back(system);
}

void UnregisterForSnapshot(Renderer::System* system) {
    std::scoped_lock lk{g_sessions_mutex};
    std::erase(g_renderers, system);
}

void RegisterForSnapshot(AudioOut::System* system) {
    std::scoped_lock lk{g_sessions_mutex};
    g_outputs.push_back(system);
}

void UnregisterForSnapshot(AudioOut::System* system) {
    std::scoped_lock lk{g_sessions_mutex};
    std::erase(g_outputs, system);
}

struct SnapshotAccess {
    Common::StateWriter* w{};
    Common::StateReader* r{};
    bool ok{true};

    bool Saving() const {
        return w != nullptr;
    }

    template <typename T>
    void Raw(T& value) {
        if (Saving()) {
            w->PutRaw(&value, sizeof(T));
        } else {
            ok &= r->GetRaw(&value, sizeof(T));
        }
    }

    template <typename T>
    void Number(std::atomic<T>& value) {
        T plain = value.load();
        Raw(plain);
        if (!Saving()) {
            value = plain;
        }
    }

    template <typename T>
    void RawSpan(std::span<T> values) {
        u64 count = values.size();
        Raw(count);
        if (count != values.size()) {
            ok = false;
            return;
        }
        for (T& v : values) {
            Raw(v);
        }
    }

    template <typename T>
    void Index(T*& pointer, T* base, size_t count) {
        u32 index = NoIndex;
        if (Saving() && pointer >= base && pointer < base + count) {
            index = static_cast<u32>(pointer - base);
        }
        Raw(index);
        if (!Saving()) {
            if (index != NoIndex && index >= count) {
                ok = false;
                return;
            }
            pointer = index == NoIndex ? nullptr : base + index;
        }
    }

    void Address(Renderer::AddressInfo& info, std::span<Renderer::MemoryPoolInfo> pools) {
        Raw(info.cpu_address);
        Raw(info.size);
        Raw(info.dsp_address);
        Index(info.memory_pool, pools.data(), pools.size());
    }

    template <typename T>
    void Samples(std::vector<T>& samples) {
        u64 count = samples.size();
        Raw(count);
        if (!Saving()) {
            if (!ok || count > (1u << 24) || count * sizeof(T) > r->Remaining()) {
                ok = false;
                return;
            }
            samples.resize(count);
        }
        for (T& s : samples) {
            Raw(s);
        }
    }

    template <typename T>
    void Position(T*& pointer, std::vector<T>& samples) {
        s64 offset = pointer != nullptr && !samples.empty() ? pointer - samples.data() : -1;
        Raw(offset);
        if (!Saving()) {
            if (offset > static_cast<s64>(samples.size())) {
                ok = false;
                return;
            }
            pointer = offset < 0 ? nullptr : samples.data() + offset;
        }
    }

    void Line(Renderer::DelayInfo::DelayLine& line) {
        Raw(line.sample_count_max);
        Raw(line.sample_count);
        Samples(line.buffer);
        Raw(line.buffer_pos);
        Raw(line.decay_rate);
        ok &= line.buffer.empty() || line.buffer_pos < line.buffer.size();
    }

    void Line(Renderer::ReverbInfo::ReverbDelayLine& line) {
        Raw(line.sample_count);
        Raw(line.sample_count_max);
        Samples(line.buffer);
        Position(line.buffer_end, line.buffer);
        Position(line.input, line.buffer);
        Position(line.output, line.buffer);
        Raw(line.decay);
    }

    void Line(Renderer::I3dl2ReverbInfo::I3dl2DelayLine& line) {
        Samples(line.buffer);
        Position(line.buffer_end, line.buffer);
        Raw(line.max_delay);
        Position(line.input, line.buffer);
        Position(line.output, line.buffer);
        Raw(line.delay);
        Raw(line.wet_gain);
    }

    void EffectStateOf(Renderer::DelayInfo::State& s) {
        Raw(s.unk_000);
        for (auto& line : s.delay_lines) {
            Line(line);
        }
        Raw(s.feedback_gain);
        Raw(s.delay_feedback_gain);
        Raw(s.delay_feedback_cross_gain);
        Raw(s.lowpass_gain);
        Raw(s.lowpass_feedback_gain);
        Raw(s.lowpass_z);
    }

    void EffectStateOf(Renderer::ReverbInfo::State& s) {
        Line(s.pre_delay_line);
        Line(s.center_delay_line);
        Raw(s.early_delay_times);
        Raw(s.early_gains);
        Raw(s.pre_delay_time);
        for (auto& line : s.decay_delay_lines) {
            Line(line);
        }
        for (auto& line : s.fdn_delay_lines) {
            Line(line);
        }
        Raw(s.hf_decay_gain);
        Raw(s.hf_decay_prev_gain);
        Raw(s.prev_feedback_output);
    }

    void EffectStateOf(Renderer::I3dl2ReverbInfo::State& s) {
        Raw(s.lowpass_0);
        Raw(s.lowpass_1);
        Raw(s.lowpass_2);
        Line(s.early_delay_line);
        Raw(s.early_tap_steps);
        Raw(s.early_gain);
        Raw(s.late_gain);
        Raw(s.early_to_late_taps);
        for (auto* lines : {&s.fdn_delay_lines, &s.decay_delay_lines0, &s.decay_delay_lines1}) {
            for (auto& line : *lines) {
                Line(line);
            }
        }
        Raw(s.last_reverb_echo);
        Line(s.center_delay_line);
        Raw(s.lowpass_coeff);
        Raw(s.shelf_filter);
        Raw(s.dry_gain);
    }

    void EffectStateOf(Renderer::LightLimiterInfo::State& s) {
        Raw(s.samples_average);
        Raw(s.compression_gain);
        Raw(s.look_ahead_sample_offsets);
        for (auto& samples : s.look_ahead_sample_buffers) {
            Samples(samples);
        }
    }

    void Effect(Renderer::EffectInfoBase& effect, std::span<Renderer::MemoryPoolInfo> pools) {
        using Type = Renderer::EffectInfoBase::Type;
        Type type = effect.type;
        Raw(type);
        if (!Saving()) {
            if (static_cast<u32>(type) > static_cast<u32>(Type::Compressor)) {
                ok = false;
                return;
            }
            Renderer::ResetEffect(&effect, type);
        }
        Raw(effect.enabled);
        Raw(effect.buffer_unmapped);
        Raw(effect.usage_state);
        Raw(effect.mix_id);
        Raw(effect.process_order);
        for (auto& buffer : effect.workbuffers) {
            Address(buffer, pools);
        }
        Raw(effect.send_buffer_info);
        Raw(effect.send_buffer);
        Raw(effect.return_buffer_info);
        Raw(effect.return_buffer);
        Raw(effect.parameter);
        u8* const state = effect.state.data();
        switch (type) {
        case Type::Delay:
            EffectStateOf(*reinterpret_cast<Renderer::DelayInfo::State*>(state));
            break;
        case Type::Reverb:
            EffectStateOf(*reinterpret_cast<Renderer::ReverbInfo::State*>(state));
            break;
        case Type::I3dl2Reverb:
            EffectStateOf(*reinterpret_cast<Renderer::I3dl2ReverbInfo::State*>(state));
            break;
        case Type::LightLimiter:
            EffectStateOf(*reinterpret_cast<Renderer::LightLimiterInfo::State*>(state));
            break;
        default:
            Raw(effect.state);
            break;
        }
    }

    void Sink(Renderer::SinkInfoBase& sink, std::span<Renderer::UpsamplerInfo> upsamplers) {
        using Type = Renderer::SinkInfoBase::Type;
        Type type = sink.type;
        Raw(type);
        if (!Saving()) {
            switch (type) {
            case Type::Invalid:
                std::construct_at<Renderer::SinkInfoBase>(&sink);
                break;
            case Type::DeviceSink:
                std::construct_at<Renderer::DeviceSinkInfo>(
                    reinterpret_cast<Renderer::DeviceSinkInfo*>(&sink));
                break;
            case Type::CircularBufferSink:
                std::construct_at<Renderer::CircularBufferSinkInfo>(
                    reinterpret_cast<Renderer::CircularBufferSinkInfo*>(&sink));
                break;
            default:
                ok = false;
                return;
            }
        }
        Raw(sink.in_use);
        Raw(sink.buffer_unmapped);
        Raw(sink.node_id);
        Raw(sink.parameter);
        if (type == Type::DeviceSink) {
            auto& state = *reinterpret_cast<Renderer::SinkInfoBase::DeviceState*>(sink.state.data());
            Index(state.upsampler_info, upsamplers.data(), upsamplers.size());
            Raw(state.downmix_coeff);
        } else if (type == Type::CircularBufferSink) {
            auto& state =
                *reinterpret_cast<Renderer::SinkInfoBase::CircularBufferState*>(sink.state.data());
            Raw(state.last_pos2);
            Raw(state.current_pos);
            Raw(state.last_pos);
            Address(state.address_info, pools_for_sinks);
        }
    }

    void Voice(Renderer::VoiceInfo& voice, std::span<Renderer::MemoryPoolInfo> pools) {
        if (Saving()) {
            alignas(Renderer::VoiceInfo) std::array<u8, sizeof(Renderer::VoiceInfo)> bytes;
            std::memcpy(bytes.data(), static_cast<const void*>(&voice), bytes.size());
            Raw(bytes);
        } else {
            Raw(voice);
        }
        Address(voice.data_address, pools);
        for (auto& buffer : voice.wavebuffers) {
            Address(buffer.buffer_address, pools);
            Address(buffer.context_address, pools);
        }
    }

    void Mix(Renderer::MixInfo& mix) {
        const std::span<s32> order = mix.effect_order_buffer;
        if (Saving()) {
            std::array<u8, sizeof(Renderer::MixInfo)> bytes;
            std::memcpy(bytes.data(), static_cast<const void*>(&mix), bytes.size());
            Raw(bytes);
        } else {
            std::array<u8, sizeof(Renderer::MixInfo)> bytes{};
            Raw(bytes);
            std::memcpy(static_cast<void*>(&mix), bytes.data(), bytes.size());
            mix.effect_order_buffer = order;
        }
    }

    void RendererSession(Renderer::System& s) {
        const auto pools = s.memory_pool_workbuffer;
        pools_for_sinks = pools;

        Raw(s.behavior);
        Raw(s.state);
        Number(s.active);
        Raw(s.render_time_limit_percent);
        Raw(s.drop_voice);
        Raw(s.drop_voice_param);
        Raw(s.num_voices_dropped);
        Raw(s.adsp_behind);
        Raw(s.num_command_lists_generated);
        Raw(s.num_times_updated);
        Number(s.frames_elapsed);

        RawSpan(pools);
        RawSpan(s.depop_buffer);
        RawSpan(s.samples_workbuffer);

        auto& voices = s.voice_context;
        Raw(voices.active_count);
        for (auto& voice : voices.voices) {
            Voice(voice, pools);
        }
        for (auto& sorted : voices.sorted_voice_info) {
            Index(sorted, voices.voices.data(), voices.voices.size());
        }
        for (auto& resource : voices.channel_resources) {
            Raw(resource.mix_volumes);
            Raw(resource.prev_mix_volumes);
            Raw(resource.in_use);
        }
        RawSpan(voices.cpu_states);
        RawSpan(voices.dsp_states);

        auto& mixes = s.mix_context;
        Raw(mixes.count);
        for (auto& mix : mixes.mix_infos) {
            Mix(mix);
        }
        for (auto& sorted : mixes.sorted_mix_infos) {
            Index(sorted, mixes.mix_infos.data(), mixes.mix_infos.size());
        }
        RawSpan(mixes.effect_process_order_buffer);
        {
            auto& edges = mixes.edge_matrix.edges.buffer;
            u64 count = edges.size();
            Raw(count);
            if (count != edges.size()) {
                ok = false;
                return;
            }
            for (size_t i = 0; i < edges.size(); ++i) {
                u8 bit = edges[i];
                Raw(bit);
                edges[i] = bit != 0;
            }
        }

        auto& splitters = s.splitter_context;
        auto* const destinations = splitters.splitter_destinations;
        const auto destination_count = static_cast<size_t>(splitters.destinations_count);
        for (auto& splitter : splitters.splitter_infos) {
            Raw(splitter.sample_rate);
            Raw(splitter.destination_count);
            Raw(splitter.has_new_connection);
            Raw(splitter.channel_count);
            Index(splitter.destinations, destinations, destination_count);
        }
        for (size_t i = 0; i < destination_count; ++i) {
            auto& d = destinations[i];
            Raw(d.destination_id);
            Raw(d.mix_volumes);
            Raw(d.prev_mix_volumes);
            Raw(d.biquad_filters);
            Raw(d.in_use);
            Raw(d.need_update);
            Index(d.next, destinations, destination_count);
        }

        s64 samples_base = s.upsampler_manager != nullptr
                               ? static_cast<s64>(CpuAddr(s.upsampler_manager->workbuffer.data()))
                               : 0;
        for (auto& upsampler : s.upsampler_infos) {
            Raw(upsampler.states);
            Raw(upsampler.sample_count);
            Raw(upsampler.input_count);
            Raw(upsampler.enabled);
            Raw(upsampler.inputs);
            s64 offset = upsampler.samples_pos != 0
                             ? static_cast<s64>(upsampler.samples_pos) - samples_base
                             : -1;
            Raw(offset);
            if (!Saving()) {
                if (offset >= static_cast<s64>(s.upsampler_manager->workbuffer.size_bytes())) {
                    ok = false;
                    return;
                }
                upsampler.samples_pos = offset < 0 ? 0 : static_cast<CpuAddr>(samples_base + offset);
                upsampler.manager = upsampler.enabled ? s.upsampler_manager : nullptr;
            }
        }

        auto& effects = s.effect_context;
        for (auto& effect : effects.effect_infos) {
            Effect(effect, pools);
        }
        RawSpan(effects.result_states_cpu);
        RawSpan(effects.result_states_dsp);
        for (auto& sink : s.sink_context.sink_infos) {
            Sink(sink, s.upsampler_infos);
        }
    }

    static std::array<u64, 10> Shape(const Renderer::System& s) {
        return {s.workbuffer_size,
                s.memory_pool_workbuffer.size(),
                s.voice_context.voices.size(),
                s.mix_context.mix_infos.size(),
                static_cast<u64>(s.splitter_context.splitter_infos.size()),
                static_cast<u64>(s.splitter_context.destinations_count),
                s.upsampler_infos.size(),
                s.effect_context.effect_infos.size(),
                s.sink_context.sink_infos.size(),
                s.samples_workbuffer.size()};
    }

    void OutputSession(AudioOut::System& s) {
        auto& b = s.buffers;
        std::scoped_lock lk{b.lock};
        u64 played = s.session->GetPlayedSampleCount();
        Raw(played);
        Raw(s.volume);
        Raw(b.buffers);
        std::array<s32, 6> ring{b.released_index,   b.released_count, b.registered_index,
                                b.registered_count, b.appended_index, b.appended_count};
        Raw(ring);
        if (Saving() || !ok) {
            return;
        }
        for (const s32 v : ring) {
            if (v < 0 || v > static_cast<s32>(BufferCount)) {
                ok = false;
                return;
            }
        }
        for (const size_t index : {0, 2, 4}) {
            if (ring[index] >= static_cast<s32>(b.append_limit)) {
                ok = false;
                return;
            }
        }
        b.released_index = ring[0];
        b.released_count = ring[1];
        b.registered_index = (ring[2] - ring[3] + static_cast<s32>(b.append_limit)) %
                             static_cast<s32>(b.append_limit);
        b.registered_count = 0;
        b.appended_index = ring[4];
        b.appended_count = ring[5] + ring[3];
        s.session->SetPlayedSampleBase(played);
        s.session->SetVolume(s.volume);
        s.RegisterBuffers();
    }

    std::span<Renderer::MemoryPoolInfo> pools_for_sinks;
};

std::vector<u8> SaveAudioState() {
    std::scoped_lock lk{g_sessions_mutex};
    Common::StateWriter w;
    w.Put<u64>(g_renderers.size());
    for (auto* s : g_renderers) {
        w.Put<u32>(s->GetSessionId());
        w.Put(SnapshotAccess::Shape(*s));
        SnapshotAccess access{.w = &w};
        access.RendererSession(*s);
    }
    w.Put<u64>(g_outputs.size());
    for (auto* s : g_outputs) {
        w.Put<u64>(s->GetSessionId());
        w.Put<u8>(s->GetState() == AudioOut::State::Started);
        SnapshotAccess access{.w = &w};
        access.OutputSession(*s);
    }
    return std::move(w.Data());
}

bool RestoreAudioState(std::span<const u8> data, std::string& error) {
    std::scoped_lock lk{g_sessions_mutex};
    Common::StateReader r{data};
    const u64 renderers = r.Get<u64>();
    if (!r.Ok() || renderers != g_renderers.size()) {
        error = std::format("{} audio renderers instead of {}", g_renderers.size(), renderers);
        return false;
    }
    for (u64 i = 0; i < renderers; ++i) {
        const u32 id = r.Get<u32>();
        const auto shape = r.Get<std::array<u64, 10>>();
        const auto it = std::find_if(g_renderers.begin(), g_renderers.end(),
                                     [id](auto* s) { return s->GetSessionId() == id; });
        if (!r.Ok() || it == g_renderers.end() || shape != SnapshotAccess::Shape(**it)) {
            error = std::format("audio renderer {} was opened differently", id);
            return false;
        }
        SnapshotAccess access{.r = &r};
        access.RendererSession(**it);
        if (!access.ok || !r.Ok()) {
            error = std::format("audio renderer {} cannot take its saved state", id);
            return false;
        }
    }
    const u64 outputs = r.Get<u64>();
    if (!r.Ok() || outputs != g_outputs.size()) {
        error = std::format("{} audio outputs instead of {}", g_outputs.size(), outputs);
        return false;
    }
    for (u64 i = 0; i < outputs; ++i) {
        const u64 id = r.Get<u64>();
        const bool started = r.Get<u8>() != 0;
        const auto it = std::find_if(g_outputs.begin(), g_outputs.end(),
                                     [id](auto* s) { return s->GetSessionId() == id; });
        if (!r.Ok() || it == g_outputs.end() ||
            started != ((*it)->GetState() == AudioOut::State::Started)) {
            error = std::format("audio output {} was opened differently", id);
            return false;
        }
        SnapshotAccess access{.r = &r};
        access.OutputSession(**it);
        if (!access.ok || !r.Ok()) {
            error = std::format("audio output {} cannot take its saved state", id);
            return false;
        }
    }
    if (!r.AtEnd()) {
        error = "audio section is damaged";
        return false;
    }
    return true;
}

static_assert(sizeof(Renderer::VoiceInfo) == 560);
static_assert(sizeof(Renderer::VoiceState) == 296);
static_assert(sizeof(Renderer::MixInfo) == 2368);
static_assert(sizeof(Renderer::MemoryPoolInfo) == 32);
static_assert(sizeof(Renderer::BehaviorInfo) == 184);
static_assert(sizeof(Renderer::EffectInfoBase) == 1592);
static_assert(sizeof(Renderer::SinkInfoBase) == 352);
static_assert(sizeof(Renderer::SplitterDestinationData) == 264);
static_assert(sizeof(Renderer::UpsamplerState) == 96);
static_assert(sizeof(Renderer::EffectResultState) == 128);
static_assert(sizeof(AudioBuffer) == 48);

u64 AudioStateLayout() {
    u64 h = 0xCBF29CE484222325ULL;
    for (const u64 size :
         {sizeof(Renderer::VoiceInfo), sizeof(Renderer::VoiceState), sizeof(Renderer::MixInfo),
          sizeof(Renderer::MemoryPoolInfo), sizeof(Renderer::BehaviorInfo),
          sizeof(Renderer::EffectInfoBase), sizeof(Renderer::SinkInfoBase),
          sizeof(Renderer::SplitterDestinationData), sizeof(Renderer::UpsamplerState),
          sizeof(Renderer::EffectResultState), sizeof(AudioBuffer)}) {
        h = (h ^ size) * 0x100000001B3ULL;
    }
    return h;
}

}
