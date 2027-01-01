/*
 * Xbox 360 engine: picture output.
 * Released under the BSD license - see LICENSE in the root for more details.
 */

#ifndef X360_CORE_VIDEO_OUTPUT_H_
#define X360_CORE_VIDEO_OUTPUT_H_

#include <cstdint>
#include <memory>

#include "x360_core/x360_core.h"
#include "xenia/gpu/graphics_system.h"

namespace x360core {

void SetSurface(void* metal_layer, uint32_t width, uint32_t height,
                float scale);
void SetFrameCallback(x360c_frame_fn fn, void* ctx);

std::unique_ptr<xe::gpu::GraphicsSystem> CreateGraphicsSystem();

void AttachPresentation(xe::gpu::GraphicsSystem* graphics);
void DetachPresentation();
int CaptureFrame(xe::gpu::GraphicsSystem* graphics, uint8_t* pixels,
                 uint32_t capacity, uint32_t* width, uint32_t* height);

}

#endif
