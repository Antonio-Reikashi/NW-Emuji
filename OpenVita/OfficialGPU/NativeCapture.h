// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../OfficialHost/NWOfficialVita.h"
#include <vulkan/vulkan_core.h>
#include <memory>

namespace renderer { class FrameHost; }
namespace nwvita {
bool request_capture(const renderer::FrameHost *, NWOfficialCaptureCallback, void *context);
void cancel_capture(const renderer::FrameHost *);

struct NativeCaptureFrame {
    const renderer::FrameHost *host = nullptr;
    VkPhysicalDevice gpu = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkCommandBuffer command = VK_NULL_HANDLE;
    VkImage image = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0, height = 0;
    bool transferable = false;
};
class CaptureTicket {
public:
    ~CaptureTicket();
    CaptureTicket(const CaptureTicket &) = delete;
    CaptureTicket &operator=(const CaptureTicket &) = delete;
private:
    CaptureTicket();
    struct Impl;
    std::unique_ptr<Impl> impl;
    friend std::unique_ptr<CaptureTicket> begin_capture(const NativeCaptureFrame &);
    friend void finish_capture(CaptureTicket *, VkFence);
};
std::unique_ptr<CaptureTicket> begin_capture(const NativeCaptureFrame &);
void finish_capture(CaptureTicket *, VkFence submitted_fence);
}
