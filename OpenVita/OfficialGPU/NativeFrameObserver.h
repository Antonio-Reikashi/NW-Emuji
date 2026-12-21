// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
namespace renderer { class FrameHost; }
namespace nwvita {
using DrawableChanged = void (*)(void *context, int pixel_width, int pixel_height);
using FramePresented = void (*)(void *context);
void set_frame_observer(const renderer::FrameHost *, void *context, DrawableChanged, FramePresented);
void clear_frame_observer(const renderer::FrameHost *);
void publish_drawable_changed(const renderer::FrameHost *, int width, int height);
void publish_frame_presented(const renderer::FrameHost *);
}
