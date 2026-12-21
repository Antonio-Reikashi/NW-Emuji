// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cassert>
#include <vector>
#include <atomic>
#include <memory>
#include <cstring>

namespace NWFrameCompute {
struct State {
	std::atomic<bool> failed{false};
	std::atomic<uint64_t> completed{0};
};

struct API_AVAILABLE(macos(26.0), ios(26.0)) Slot {
	id<MTL4CommandAllocator> allocator;
	id<MTL4CommandBuffer> commands;
	id<MTL4ArgumentTable> arguments;
	id<MTLResidencySet> residency;
	id<MTLSharedEvent> event;
	id<MTLBuffer> data;
	NSMutableArray *retained;
	std::atomic<bool> busy{false};
	uint64_t sequence = 0;
	static constexpr size_t MaskOffset = 4096;

	bool Init(id<MTLDevice> device) {
		retained = [NSMutableArray arrayWithCapacity:40];
		allocator = [device newCommandAllocator];
		commands = [device newCommandBuffer];
		event = [device newSharedEvent];
		auto layout = [MTL4ArgumentTableDescriptor new];
		layout.maxBufferBindCount = 4;
		layout.maxTextureBindCount = 6;
		layout.initializeBindings = YES;
		arguments = [device newArgumentTableWithDescriptor:layout error:nullptr];
		residency = [device newResidencySetWithDescriptor:[MTLResidencySetDescriptor new] error:nullptr];
		return allocator && commands && arguments && residency && event;
	}

	bool Reserve(id<MTLDevice> device, size_t maskBytes) {
		const size_t length = MaskOffset + std::max<size_t>(16, maskBytes);
		if (data.length < length)
			data = [device newBufferWithLength:length options:MTLResourceStorageModeShared];
		return data != nil;
	}

	void Release() {
		[residency removeAllAllocations];
		[residency commit];
		[allocator reset];
		[retained removeAllObjects];
		busy.store(false, std::memory_order_release);
	}
};

struct API_AVAILABLE(macos(26.0), ios(26.0)) Encoder {
	Slot &slot;
	id<MTL4ComputeCommandEncoder> enc;
	size_t offset = 0;

	void Texture(unsigned index, id<MTLTexture> tex) {
		[slot.arguments setTexture:tex.gpuResourceID atIndex:index];
	}
	void Buffer(unsigned index, id<MTLBuffer> buffer) {
		[slot.arguments setAddress:buffer.gpuAddress atIndex:index];
	}
	template <typename T> void Constant(unsigned index, const T &value) {
		static_assert(sizeof(T) <= 256);
		assert(offset + sizeof(T) <= Slot::MaskOffset);
		std::memcpy(static_cast<uint8_t *>(slot.data.contents) + offset, &value, sizeof(T));
		[slot.arguments setAddress:slot.data.gpuAddress + offset atIndex:index];
		offset += 256;
	}
	void Mask(id<MTLBuffer>, const std::vector<uint8_t> &tiles, bool used) {
		if (used)
			std::memcpy(static_cast<uint8_t *>(slot.data.contents) + Slot::MaskOffset, tiles.data(), tiles.size());
		[slot.arguments setAddress:slot.data.gpuAddress + Slot::MaskOffset atIndex:2];
	}
	void Barrier(MTLBarrierScope) {
		[enc barrierAfterEncoderStages:MTLStageDispatch beforeEncoderStages:MTLStageDispatch
			visibilityOptions:MTL4VisibilityOptionDevice];
	}
	void Threads(id<MTLComputePipelineState> kernel, MTLSize grid, MTLSize group) {
		[enc setComputePipelineState:kernel];
		[enc dispatchThreads:grid threadsPerThreadgroup:group];
	}
	void Groups(id<MTLComputePipelineState> kernel, MTLSize grid, MTLSize group) {
		[enc setComputePipelineState:kernel];
		[enc dispatchThreadgroups:grid threadsPerThreadgroup:group];
	}
};

struct API_AVAILABLE(macos(26.0), ios(26.0)) Pool : State {
	id<MTL4CommandQueue> queue;
	std::array<std::shared_ptr<Slot>, 4> slots{};

	std::shared_ptr<Slot> Take(id<MTLDevice> device, size_t bytes) {
		if (failed.load(std::memory_order_acquire))
			return {};
		if (!queue)
			queue = [device newMTL4CommandQueue];
		if (!queue)
			return {};
		for (auto &slot : slots) {
			if (!slot) {
				auto candidate = std::make_shared<Slot>();
				if (!candidate->Init(device))
					return {};
				slot = std::move(candidate);
			}
			if (slot->busy.exchange(true, std::memory_order_acquire))
				continue;
			if (slot->Reserve(device, bytes))
				return slot;
			slot->busy.store(false, std::memory_order_release);
			return {};
		}
		return {};
	}
};
}
