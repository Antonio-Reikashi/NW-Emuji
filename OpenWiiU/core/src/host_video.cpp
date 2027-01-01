// SPDX-License-Identifier: MPL-2.0
#include "Common/precompiled.h"
#include "Cafe/OS/libs/h264_avc/H264DecInternal.h"
#include "NWSysCodec.h"
#include <deque>

namespace H264
{
	class SystemVideoDecoder final : public H264DecoderBackend
	{
	  public:
		SystemVideoDecoder() : m_decoder(nwsyscodec::H264Decoder::create()), m_thread(&SystemVideoDecoder::Run, this) {}

		~SystemVideoDecoder() override
		{
			m_exit = true;
			m_decodeSem.increment();
			m_thread.join();
		}

		void Init(bool isBufferedMode) override { m_delay = isBufferedMode ? 5 : 0; }

	  private:
		struct Waiting
		{
			sint64 id;
			uint32 slot;
		};

		void Deliver(uint32 slot, bool decoded)
		{
			DecodedSlice& slice = m_decodedSliceArray[slot];
			const nwsyscodec::Picture& p = m_picture;
			const uint32 pitch = (p.width + 0xFF) & ~0xFF;
			if (slice.result.imageOutput && !p.data.empty())
			{
				uint8* out = (uint8*)slice.result.imageOutput;
				for (uint32 row = 0; row < p.height; row++)
					memcpy(out + size_t(pitch) * row, p.plane(0) + size_t(p.stride(0)) * row, p.width);
				out += size_t(pitch) * p.height;
				for (uint32 row = 0; row < p.height / 2; row++)
					memcpy(out + size_t(pitch) * row, p.plane(1) + size_t(p.stride(1)) * row, p.width);
			}
			std::unique_lock lock(m_decodeQueueMtx);
			DecodeResult& r = slice.result;
			r.isDecoded = true;
			r.hasFrame = decoded;
			r.frameWidth = p.width;
			r.frameHeight = p.height;
			r.bytesPerRow = pitch;
			r.cropLeft = p.crop_left / 2;
			r.cropTop = p.crop_top / 2;
			r.cropRight = (p.width - p.crop_left - p.display_width) / 2;
			r.cropBottom = (p.height - p.crop_top - p.display_height) / 2;
			r.cropEnable = r.cropLeft || r.cropTop || r.cropRight || r.cropBottom;
			m_displayQueue.push_back(slot);
		}

		void Collect()
		{
			while (m_decoder->receive(m_picture))
			{
				auto it = std::find_if(m_waiting.begin(), m_waiting.end(), [&](const Waiting& w) { return w.id == m_picture.pts; });
				if (it == m_waiting.end())
					continue;
				const uint32 slot = it->slot;
				m_waiting.erase(it);
				Deliver(slot, true);
			}
		}

		void Release(size_t held)
		{
			while (m_waiting.size() > held)
			{
				const uint32 slot = m_waiting.front().slot;
				m_waiting.pop_front();
				Deliver(slot, false);
			}
		}

		void Decode(uint32 slot)
		{
			DataToDecode& in = m_decodedSliceArray[slot].dataToDecode;
			const sint64 id = m_next++;
			m_waiting.push_back({id, slot});
			m_decoder->decode({in.m_data, in.m_length}, id);
			Collect();
			Release(m_delay);
			coreinit::OSSignalEvent(m_displayQueueEvt);
		}

		void Run()
		{
			while (true)
			{
				m_decodeSem.decrementWithWait();
				if (m_exit)
					return;
				uint32 index;
				{
					std::unique_lock lock(m_decodeQueueMtx);
					if (m_decodeQueue.empty())
						continue;
					index = m_decodeQueue.front();
					m_decodeQueue.erase(m_decodeQueue.begin());
				}
				if (index != CMD_FLUSH)
				{
					Decode(index);
					continue;
				}
				m_decoder->drain();
				Collect();
				Release(0);
				coreinit::OSSignalEvent(m_flushEvt);
			}
		}

		std::unique_ptr<nwsyscodec::H264Decoder> m_decoder;
		nwsyscodec::Picture m_picture;
		std::deque<Waiting> m_waiting;
		sint64 m_next{};
		size_t m_delay{};
		std::atomic_bool m_exit{};
		std::thread m_thread;
	};

	H264DecoderBackend* CreateAVCDecoder() { return new SystemVideoDecoder(); }
}
