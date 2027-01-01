// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <renderer/frame_host.h>
#include <atomic>
#include <memory>

namespace nwvita {
class MetalFrameHost final : public renderer::FrameHost,
                             public renderer::VulkanSurfaceProvider {
public:
    explicit MetalFrameHost(void *layer);
    ~MetalFrameHost() override;
    MetalFrameHost(const MetalFrameHost &) = delete;
    MetalFrameHost &operator=(const MetalFrameHost &) = delete;

    void set_drawable_size(int width, int height);
    void set_active(bool active);

    renderer::DisplayHandle handle() const override;
    int drawable_width() const override;
    int drawable_height() const override;
    std::vector<std::string> font_dirs() const override;
    const renderer::VulkanSurfaceProvider *vulkan_surface_provider() const override;
    std::vector<const char *> instance_extensions() const override;
    VkSurfaceKHR create_surface(VkInstance instance) const override;
    void destroy_surface(VkInstance instance, VkSurfaceKHR surface) const override;
    VkResult last_surface_result() const;
    void *metal_layer() const;

private:
    struct Platform;
    std::unique_ptr<Platform> platform;
    std::atomic<uint64_t> pixels{0};
    std::atomic<bool> active{false};
    mutable std::atomic<int32_t> last_result{VK_SUCCESS};
};
}
