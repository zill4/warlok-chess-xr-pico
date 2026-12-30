#pragma once

#ifndef VK_NO_PROTOTYPES
#define VK_NO_PROTOTYPES
#endif
#include "volk/volk.h"
#include "vma/vk_mem_alloc.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

struct SDL_Window;

namespace warlok::render {

struct GpuBuffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    void* mapped = nullptr;
};

struct GpuImage {
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VmaAllocation allocation = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t mip_levels = 1;
    uint32_t layers = 1;
};

class VkContext {
public:
    VkContext() = default;
    ~VkContext();

    VkContext(const VkContext&) = delete;
    VkContext& operator=(const VkContext&) = delete;

    // Initialize in desktop mode using an SDL3 window (macOS MoltenVK / Linux / Windows).
    bool init_desktop(SDL_Window* window, bool enable_validation = false);

    // Initialize from OpenXR-owned Vulkan handles (Android Galaxy XR / PICO).
    bool init_external(VkInstance instance,
                       VkPhysicalDevice physical_device,
                       VkDevice device,
                       uint32_t graphics_queue_family,
                       VkQueue graphics_queue,
                       bool has_fdm);

    void shutdown();

    // Desktop swapchain helpers
    bool create_desktop_swapchain(uint32_t width, uint32_t height);
    void destroy_desktop_swapchain();

    // Allocation helpers
    bool create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VmaMemoryUsage mem_usage,
                       bool host_visible, GpuBuffer& out_buf) const;
    void destroy_buffer(GpuBuffer& buf) const;

    // create_flags: VkImageCreateInfo::flags (0 but for the headset's subsampled eye targets, Renderer::set_fragment_density_map).
    bool create_image(uint32_t width, uint32_t height, uint32_t mip_levels, uint32_t layers,
                      VkSampleCountFlagBits samples, VkFormat format, VkImageUsageFlags usage,
                      VkImageAspectFlags aspect, VkImageViewType view_type, GpuImage& out_img,
                      bool transient = false, VkImageCreateFlags create_flags = 0) const;
    void destroy_image(GpuImage& img) const;

    // Immediate one-shot command submission for staging uploads and layout transitions.
    bool immediate_submit(const std::function<void(VkCommandBuffer)>& fn) const;

    void transition_image_layout(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect,
                                 VkImageLayout old_layout, VkImageLayout new_layout,
                                 uint32_t base_mip = 0, uint32_t mip_count = 1,
                                 uint32_t base_layer = 0, uint32_t layer_count = 1) const;

    void save_pipeline_cache() const;

    VkInstance instance() const { return instance_; }
    VkPhysicalDevice physical_device() const { return phys_; }
    VkDevice device() const { return device_; }
    VkQueue graphics_queue() const { return queue_; }
    uint32_t graphics_queue_family() const { return queue_family_; }
    VmaAllocator allocator() const { return allocator_; }
    VkPipelineCache pipeline_cache() const { return pipeline_cache_; }
    VkCommandPool command_pool() const { return cmd_pool_; }
    float timestamp_period_ns() const { return timestamp_period_ns_; }
    bool supports_astc() const { return supports_astc_; }
    bool supports_multiview() const { return supports_multiview_; }
    bool supports_fdm() const { return supports_fdm_; }
    VkSampleCountFlagBits max_msaa() const { return max_msaa_; }
    const std::string& device_name() const { return device_name_; }

    // Desktop swapchain accessors
    VkSwapchainKHR swapchain() const { return swapchain_; }
    VkFormat swapchain_format() const { return swapchain_format_; }
    VkExtent2D swapchain_extent() const { return swapchain_extent_; }
    const std::vector<VkImage>& swapchain_images() const { return swapchain_images_; }
    const std::vector<VkImageView>& swapchain_views() const { return swapchain_views_; }

private:
    bool init_common_after_device();
    void load_pipeline_cache();

    bool owns_vulkan_ = false;
    VkInstance instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice phys_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    uint32_t queue_family_ = 0;
    VkQueue queue_ = VK_NULL_HANDLE;
    VmaAllocator allocator_ = VK_NULL_HANDLE;
    VkPipelineCache pipeline_cache_ = VK_NULL_HANDLE;
    VkCommandPool cmd_pool_ = VK_NULL_HANDLE;
    VkCommandPool upload_pool_ = VK_NULL_HANDLE;
    VkFence upload_fence_ = VK_NULL_HANDLE;

    float timestamp_period_ns_ = 1.0f;
    bool supports_astc_ = false;
    bool supports_multiview_ = true;
    bool supports_fdm_ = false;
    VkSampleCountFlagBits max_msaa_ = VK_SAMPLE_COUNT_2_BIT;
    std::string device_name_;

    // Desktop swapchain
    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat swapchain_format_ = VK_FORMAT_B8G8R8A8_SRGB;
    VkExtent2D swapchain_extent_{0, 0};
    std::vector<VkImage> swapchain_images_;
    std::vector<VkImageView> swapchain_views_;
};

// Loads Vulkan loader cleanly on macOS (/opt/homebrew/lib fallback) and Android.
bool load_vulkan_loader();

} // namespace warlok::render
