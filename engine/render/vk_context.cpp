#include "render/vk_context.h"
#include "render/asset_io.h"
#include "core/log.h"

#include <algorithm>
#include <cstring>

#if defined(__APPLE__)
#include <dlfcn.h>
#endif

#if !defined(__ANDROID__)
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#endif

namespace warlok::render {

bool load_vulkan_loader() {
    if (volkGetInstanceVersion() != 0) return true;
    if (volkInitialize() == VK_SUCCESS) return true;

#if defined(__APPLE__)
    static const char* kMacPaths[] = {
        "/opt/homebrew/lib/libvulkan.1.dylib",
        "/opt/homebrew/lib/libvulkan.dylib",
        "/usr/local/lib/libvulkan.1.dylib",
        "/opt/homebrew/lib/libMoltenVK.dylib",
    };
    for (const char* p : kMacPaths) {
        void* mod = dlopen(p, RTLD_NOW | RTLD_LOCAL);
        if (!mod) continue;
        auto fn = reinterpret_cast<PFN_vkGetInstanceProcAddr>(dlsym(mod, "vkGetInstanceProcAddr"));
        if (fn) {
            volkInitializeCustom(fn);
            WARLOK_LOG_INFO("Loaded Vulkan via %s", p);
            return true;
        }
    }
#endif
    WARLOK_LOG_ERROR("Failed to load Vulkan loader");
    return false;
}

VkContext::~VkContext() {
    shutdown();
}

bool VkContext::init_desktop(SDL_Window* window, bool enable_validation) {
#if defined(__ANDROID__)
    (void)window;
    (void)enable_validation;
    return false;
#else
    if (!load_vulkan_loader()) return false;
    owns_vulkan_ = true;

    uint32_t sdl_ext_count = 0;
    const char* const* sdl_exts = SDL_Vulkan_GetInstanceExtensions(&sdl_ext_count);
    std::vector<const char*> inst_exts;
    if (sdl_exts) {
        for (uint32_t i = 0; i < sdl_ext_count; ++i) inst_exts.push_back(sdl_exts[i]);
    }

    uint32_t avail_ext_count = 0;
    vkEnumerateInstanceExtensionProperties(nullptr, &avail_ext_count, nullptr);
    std::vector<VkExtensionProperties> avail_exts(avail_ext_count);
    vkEnumerateInstanceExtensionProperties(nullptr, &avail_ext_count, avail_exts.data());
    auto has_inst_ext = [&](const char* name) {
        for (const auto& e : avail_exts) {
            if (std::strcmp(e.extensionName, name) == 0) return true;
        }
        return false;
    };

    VkInstanceCreateFlags inst_flags = 0;
#if defined(__APPLE__)
    if (has_inst_ext(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME)) {
        inst_exts.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        inst_flags |= VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR;
    }
    if (has_inst_ext(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME)) {
        inst_exts.push_back(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME);
    }
#endif

    std::vector<const char*> layers;
    if (enable_validation) {
        uint32_t lc = 0;
        vkEnumerateInstanceLayerProperties(&lc, nullptr);
        std::vector<VkLayerProperties> lp(lc);
        vkEnumerateInstanceLayerProperties(&lc, lp.data());
        for (const auto& l : lp) {
            if (std::strcmp(l.layerName, "VK_LAYER_KHRONOS_validation") == 0) {
                layers.push_back("VK_LAYER_KHRONOS_validation");
                break;
            }
        }
    }

    VkApplicationInfo app_info{};
    app_info.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app_info.pApplicationName = "Warlok Chess XR";
    app_info.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    app_info.pEngineName = "WarlokEngine";
    app_info.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    app_info.apiVersion = VK_API_VERSION_1_2;

    VkInstanceCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.flags = inst_flags;
    ici.pApplicationInfo = &app_info;
    ici.enabledExtensionCount = static_cast<uint32_t>(inst_exts.size());
    ici.ppEnabledExtensionNames = inst_exts.data();
    ici.enabledLayerCount = static_cast<uint32_t>(layers.size());
    ici.ppEnabledLayerNames = layers.data();

    VkResult res = vkCreateInstance(&ici, nullptr, &instance_);
    if (res != VK_SUCCESS) {
        WARLOK_LOG_ERROR("vkCreateInstance failed: %d", static_cast<int>(res));
        return false;
    }
    volkLoadInstance(instance_);

    if (!SDL_Vulkan_CreateSurface(window, instance_, nullptr, &surface_)) {
        WARLOK_LOG_ERROR("SDL_Vulkan_CreateSurface failed: %s", SDL_GetError());
        return false;
    }

    uint32_t dev_count = 0;
    vkEnumeratePhysicalDevices(instance_, &dev_count, nullptr);
    if (dev_count == 0) {
        WARLOK_LOG_ERROR("No Vulkan physical devices found");
        return false;
    }
    std::vector<VkPhysicalDevice> devs(dev_count);
    vkEnumeratePhysicalDevices(instance_, &dev_count, devs.data());

    // Pick first device supporting graphics + present to surface
    for (VkPhysicalDevice d : devs) {
        uint32_t qcount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(d, &qcount, nullptr);
        std::vector<VkQueueFamilyProperties> qprops(qcount);
        vkGetPhysicalDeviceQueueFamilyProperties(d, &qcount, qprops.data());
        for (uint32_t qi = 0; qi < qcount; ++qi) {
            VkBool32 present = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(d, qi, surface_, &present);
            if ((qprops[qi].queueFlags & VK_QUEUE_GRAPHICS_BIT) && present) {
                phys_ = d;
                queue_family_ = qi;
                break;
            }
        }
        if (phys_ != VK_NULL_HANDLE) break;
    }
    if (phys_ == VK_NULL_HANDLE) {
        WARLOK_LOG_ERROR("No Vulkan GPU supports graphics + present");
        return false;
    }

    uint32_t dex_count = 0;
    vkEnumerateDeviceExtensionProperties(phys_, nullptr, &dex_count, nullptr);
    std::vector<VkExtensionProperties> dex(dex_count);
    vkEnumerateDeviceExtensionProperties(phys_, nullptr, &dex_count, dex.data());
    auto has_dev_ext = [&](const char* name) {
        for (const auto& e : dex) {
            if (std::strcmp(e.extensionName, name) == 0) return true;
        }
        return false;
    };

    std::vector<const char*> dev_exts = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    if (has_dev_ext("VK_KHR_portability_subset")) {
        dev_exts.push_back("VK_KHR_portability_subset");
    }

    VkPhysicalDeviceMultiviewFeatures mv_feat{};
    mv_feat.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES;
    mv_feat.multiview = VK_TRUE;

    VkPhysicalDeviceFeatures avail_feats{};
    vkGetPhysicalDeviceFeatures(phys_, &avail_feats);
    VkPhysicalDeviceFeatures enabled_feats{};
    enabled_feats.samplerAnisotropy = avail_feats.samplerAnisotropy;
    enabled_feats.textureCompressionASTC_LDR = avail_feats.textureCompressionASTC_LDR;

    float qprio = 1.0f;
    VkDeviceQueueCreateInfo qci{};
    qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qci.queueFamilyIndex = queue_family_;
    qci.queueCount = 1;
    qci.pQueuePriorities = &qprio;

    VkDeviceCreateInfo dci{};
    dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    dci.pNext = &mv_feat;
    dci.queueCreateInfoCount = 1;
    dci.pQueueCreateInfos = &qci;
    dci.enabledExtensionCount = static_cast<uint32_t>(dev_exts.size());
    dci.ppEnabledExtensionNames = dev_exts.data();
    dci.pEnabledFeatures = &enabled_feats;

    res = vkCreateDevice(phys_, &dci, nullptr, &device_);
    if (res != VK_SUCCESS) {
        WARLOK_LOG_ERROR("vkCreateDevice failed: %d", static_cast<int>(res));
        return false;
    }
    volkLoadDevice(device_);
    vkGetDeviceQueue(device_, queue_family_, 0, &queue_);

    if (!init_common_after_device()) return false;

    int w = 1280, h = 720;
    SDL_GetWindowSizeInPixels(window, &w, &h);
    return create_desktop_swapchain(static_cast<uint32_t>(std::max(w, 64)),
                                    static_cast<uint32_t>(std::max(h, 64)));
#endif
}

bool VkContext::init_external(VkInstance instance,
                              VkPhysicalDevice physical_device,
                              VkDevice device,
                              uint32_t graphics_queue_family,
                              VkQueue graphics_queue,
                              bool has_fdm) {
    owns_vulkan_ = false;
    instance_ = instance;
    phys_ = physical_device;
    device_ = device;
    queue_family_ = graphics_queue_family;
    queue_ = graphics_queue;
    supports_fdm_ = has_fdm;
    volkLoadInstance(instance_);
    volkLoadDevice(device_);
    return init_common_after_device();
}

bool VkContext::init_common_after_device() {
    VkPhysicalDeviceProperties props{};
    vkGetPhysicalDeviceProperties(phys_, &props);
    device_name_ = props.deviceName;
    timestamp_period_ns_ = props.limits.timestampPeriod;

    VkPhysicalDeviceFeatures feats{};
    vkGetPhysicalDeviceFeatures(phys_, &feats);
    supports_astc_ = (feats.textureCompressionASTC_LDR == VK_TRUE);

    VkSampleCountFlags counts = props.limits.framebufferColorSampleCounts &
                                props.limits.framebufferDepthSampleCounts;
    if (counts & VK_SAMPLE_COUNT_4_BIT) max_msaa_ = VK_SAMPLE_COUNT_4_BIT;
    else if (counts & VK_SAMPLE_COUNT_2_BIT) max_msaa_ = VK_SAMPLE_COUNT_2_BIT;
    else max_msaa_ = VK_SAMPLE_COUNT_1_BIT;

    WARLOK_LOG_INFO("Vulkan GPU: %s (ASTC=%d, FDM=%d, maxMSAA=%d)",
                    device_name_.c_str(), supports_astc_ ? 1 : 0,
                    supports_fdm_ ? 1 : 0, static_cast<int>(max_msaa_));

    // Create VMA allocator with explicit volk function table
    VmaVulkanFunctions vma_funcs{};
    vma_funcs.vkGetInstanceProcAddr = vkGetInstanceProcAddr;
    vma_funcs.vkGetDeviceProcAddr = vkGetDeviceProcAddr;
    vma_funcs.vkGetPhysicalDeviceProperties = vkGetPhysicalDeviceProperties;
    vma_funcs.vkGetPhysicalDeviceMemoryProperties = vkGetPhysicalDeviceMemoryProperties;
    vma_funcs.vkAllocateMemory = vkAllocateMemory;
    vma_funcs.vkFreeMemory = vkFreeMemory;
    vma_funcs.vkMapMemory = vkMapMemory;
    vma_funcs.vkUnmapMemory = vkUnmapMemory;
    vma_funcs.vkFlushMappedMemoryRanges = vkFlushMappedMemoryRanges;
    vma_funcs.vkInvalidateMappedMemoryRanges = vkInvalidateMappedMemoryRanges;
    vma_funcs.vkBindBufferMemory = vkBindBufferMemory;
    vma_funcs.vkBindImageMemory = vkBindImageMemory;
    vma_funcs.vkGetBufferMemoryRequirements = vkGetBufferMemoryRequirements;
    vma_funcs.vkGetImageMemoryRequirements = vkGetImageMemoryRequirements;
    vma_funcs.vkCreateBuffer = vkCreateBuffer;
    vma_funcs.vkDestroyBuffer = vkDestroyBuffer;
    vma_funcs.vkCreateImage = vkCreateImage;
    vma_funcs.vkDestroyImage = vkDestroyImage;
    vma_funcs.vkCmdCopyBuffer = vkCmdCopyBuffer;
    vma_funcs.vkGetBufferMemoryRequirements2KHR = vkGetBufferMemoryRequirements2;
    vma_funcs.vkGetImageMemoryRequirements2KHR = vkGetImageMemoryRequirements2;
    vma_funcs.vkBindBufferMemory2KHR = vkBindBufferMemory2;
    vma_funcs.vkBindImageMemory2KHR = vkBindImageMemory2;
    vma_funcs.vkGetPhysicalDeviceMemoryProperties2KHR = vkGetPhysicalDeviceMemoryProperties2;

    VmaAllocatorCreateInfo aci{};
    aci.physicalDevice = phys_;
    aci.device = device_;
    aci.instance = instance_;
    aci.vulkanApiVersion = VK_API_VERSION_1_1;
    aci.pVulkanFunctions = &vma_funcs;
    if (vmaCreateAllocator(&aci, &allocator_) != VK_SUCCESS) {
        WARLOK_LOG_ERROR("vmaCreateAllocator failed");
        return false;
    }

    VkCommandPoolCreateInfo cpci{};
    cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cpci.queueFamilyIndex = queue_family_;
    if (vkCreateCommandPool(device_, &cpci, nullptr, &cmd_pool_) != VK_SUCCESS) return false;

    cpci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    if (vkCreateCommandPool(device_, &cpci, nullptr, &upload_pool_) != VK_SUCCESS) return false;

    VkFenceCreateInfo fci{};
    fci.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    if (vkCreateFence(device_, &fci, nullptr, &upload_fence_) != VK_SUCCESS) return false;

    load_pipeline_cache();
    return true;
}

void VkContext::load_pipeline_cache() {
    std::vector<uint8_t> blob;
    const std::string p = warlok::io::cache_dir() + "/vk_pipeline.cache";
    warlok::io::read_file_abs(p, blob);

    VkPipelineCacheCreateInfo pcci{};
    pcci.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    pcci.initialDataSize = blob.size();
    pcci.pInitialData = blob.empty() ? nullptr : blob.data();
    vkCreatePipelineCache(device_, &pcci, nullptr, &pipeline_cache_);
}

void VkContext::save_pipeline_cache() const {
    if (!device_ || !pipeline_cache_) return;
    size_t sz = 0;
    if (vkGetPipelineCacheData(device_, pipeline_cache_, &sz, nullptr) != VK_SUCCESS || sz == 0) return;
    std::vector<uint8_t> blob(sz);
    if (vkGetPipelineCacheData(device_, pipeline_cache_, &sz, blob.data()) == VK_SUCCESS) {
        warlok::io::write_file_atomic(warlok::io::cache_dir() + "/vk_pipeline.cache", blob.data(), blob.size());
    }
}

bool VkContext::create_desktop_swapchain(uint32_t width, uint32_t height) {
    if (!surface_) return false;
    vkDeviceWaitIdle(device_);
    destroy_desktop_swapchain();

    VkSurfaceCapabilitiesKHR caps{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys_, surface_, &caps);

    uint32_t fmt_count = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(phys_, surface_, &fmt_count, nullptr);
    std::vector<VkSurfaceFormatKHR> fmts(fmt_count);
    vkGetPhysicalDeviceSurfaceFormatsKHR(phys_, surface_, &fmt_count, fmts.data());

    VkSurfaceFormatKHR chosen = fmts[0];
    for (const auto& f : fmts) {
        if ((f.format == VK_FORMAT_B8G8R8A8_SRGB || f.format == VK_FORMAT_R8G8B8A8_SRGB) &&
            f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = f;
            break;
        }
    }
    swapchain_format_ = chosen.format;

    if (caps.currentExtent.width != 0xFFFFFFFFu) {
        swapchain_extent_ = caps.currentExtent;
    } else {
        swapchain_extent_.width = std::clamp(width, caps.minImageExtent.width, caps.maxImageExtent.width);
        swapchain_extent_.height = std::clamp(height, caps.minImageExtent.height, caps.maxImageExtent.height);
    }

    uint32_t img_count = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && img_count > caps.maxImageCount) img_count = caps.maxImageCount;

    VkSwapchainCreateInfoKHR sci{};
    sci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    sci.surface = surface_;
    sci.minImageCount = img_count;
    sci.imageFormat = chosen.format;
    sci.imageColorSpace = chosen.colorSpace;
    sci.imageExtent = swapchain_extent_;
    sci.imageArrayLayers = 1;
    sci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    sci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    sci.preTransform = caps.currentTransform;
    sci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    sci.presentMode = VK_PRESENT_MODE_FIFO_KHR;
    sci.clipped = VK_TRUE;

    if (vkCreateSwapchainKHR(device_, &sci, nullptr, &swapchain_) != VK_SUCCESS) {
        WARLOK_LOG_ERROR("vkCreateSwapchainKHR failed");
        return false;
    }

    uint32_t sc_count = 0;
    vkGetSwapchainImagesKHR(device_, swapchain_, &sc_count, nullptr);
    swapchain_images_.resize(sc_count);
    vkGetSwapchainImagesKHR(device_, swapchain_, &sc_count, swapchain_images_.data());

    swapchain_views_.resize(sc_count);
    for (uint32_t i = 0; i < sc_count; ++i) {
        VkImageViewCreateInfo ivci{};
        ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        ivci.image = swapchain_images_[i];
        ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
        ivci.format = swapchain_format_;
        ivci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        ivci.subresourceRange.levelCount = 1;
        ivci.subresourceRange.layerCount = 1;
        if (vkCreateImageView(device_, &ivci, nullptr, &swapchain_views_[i]) != VK_SUCCESS) return false;
    }
    return true;
}

void VkContext::destroy_desktop_swapchain() {
    for (VkImageView v : swapchain_views_) {
        if (v) vkDestroyImageView(device_, v, nullptr);
    }
    swapchain_views_.clear();
    swapchain_images_.clear();
    if (swapchain_) {
        vkDestroySwapchainKHR(device_, swapchain_, nullptr);
        swapchain_ = VK_NULL_HANDLE;
    }
}

void VkContext::shutdown() {
    if (device_) {
        vkDeviceWaitIdle(device_);
        save_pipeline_cache();
        destroy_desktop_swapchain();
        if (pipeline_cache_) { vkDestroyPipelineCache(device_, pipeline_cache_, nullptr); pipeline_cache_ = VK_NULL_HANDLE; }
        if (upload_fence_) { vkDestroyFence(device_, upload_fence_, nullptr); upload_fence_ = VK_NULL_HANDLE; }
        if (upload_pool_) { vkDestroyCommandPool(device_, upload_pool_, nullptr); upload_pool_ = VK_NULL_HANDLE; }
        if (cmd_pool_) { vkDestroyCommandPool(device_, cmd_pool_, nullptr); cmd_pool_ = VK_NULL_HANDLE; }
        if (allocator_) { vmaDestroyAllocator(allocator_); allocator_ = VK_NULL_HANDLE; }
        if (owns_vulkan_) {
            vkDestroyDevice(device_, nullptr);
        }
        device_ = VK_NULL_HANDLE;
    }
    if (owns_vulkan_) {
        if (surface_ && instance_) { vkDestroySurfaceKHR(instance_, surface_, nullptr); surface_ = VK_NULL_HANDLE; }
        if (instance_) { vkDestroyInstance(instance_, nullptr); instance_ = VK_NULL_HANDLE; }
    }
    phys_ = VK_NULL_HANDLE;
    queue_ = VK_NULL_HANDLE;
}

bool VkContext::create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, VmaMemoryUsage mem_usage,
                              bool host_visible, GpuBuffer& out_buf) const {
    VkBufferCreateInfo bci{};
    bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bci.size = size;
    bci.usage = usage;
    bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo aci{};
    aci.usage = mem_usage;
    if (host_visible) {
        aci.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT |
                    VMA_ALLOCATION_CREATE_MAPPED_BIT;
    }
    VmaAllocationInfo info{};
    if (vmaCreateBuffer(allocator_, &bci, &aci, &out_buf.buffer, &out_buf.allocation, &info) != VK_SUCCESS) {
        return false;
    }
    out_buf.size = size;
    out_buf.mapped = info.pMappedData;
    return true;
}

void VkContext::destroy_buffer(GpuBuffer& buf) const {
    if (buf.buffer && allocator_) {
        vmaDestroyBuffer(allocator_, buf.buffer, buf.allocation);
    }
    buf = {};
}

bool VkContext::create_image(uint32_t width, uint32_t height, uint32_t mip_levels, uint32_t layers,
                             VkSampleCountFlagBits samples, VkFormat format, VkImageUsageFlags usage,
                             VkImageAspectFlags aspect, VkImageViewType view_type, GpuImage& out_img,
                             bool transient, VkImageCreateFlags create_flags) const {
    VkImageCreateInfo ici{};
    ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ici.flags = create_flags;
    ici.imageType = VK_IMAGE_TYPE_2D;
    ici.format = format;
    ici.extent = { width, height, 1 };
    ici.mipLevels = mip_levels;
    ici.arrayLayers = layers;
    ici.samples = samples;
    ici.tiling = VK_IMAGE_TILING_OPTIMAL;
    ici.usage = usage;
    ici.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    VmaAllocationCreateInfo aci{};
    aci.usage = transient ? VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE : VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
    if (transient) {
        aci.preferredFlags = VK_MEMORY_PROPERTY_LAZILY_ALLOCATED_BIT;
    }
    if (vmaCreateImage(allocator_, &ici, &aci, &out_img.image, &out_img.allocation, nullptr) != VK_SUCCESS) {
        // Fallback without lazily allocated flag if unsupported
        aci.preferredFlags = 0;
        if (vmaCreateImage(allocator_, &ici, &aci, &out_img.image, &out_img.allocation, nullptr) != VK_SUCCESS) {
            return false;
        }
    }

    VkImageViewCreateInfo ivci{};
    ivci.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    ivci.image = out_img.image;
    ivci.viewType = view_type;
    ivci.format = format;
    ivci.subresourceRange.aspectMask = aspect;
    ivci.subresourceRange.baseMipLevel = 0;
    ivci.subresourceRange.levelCount = mip_levels;
    ivci.subresourceRange.baseArrayLayer = 0;
    ivci.subresourceRange.layerCount = layers;

    if (vkCreateImageView(device_, &ivci, nullptr, &out_img.view) != VK_SUCCESS) {
        vmaDestroyImage(allocator_, out_img.image, out_img.allocation);
        out_img = {};
        return false;
    }
    out_img.format = format;
    out_img.width = width;
    out_img.height = height;
    out_img.mip_levels = mip_levels;
    out_img.layers = layers;
    return true;
}

void VkContext::destroy_image(GpuImage& img) const {
    if (img.view && device_) vkDestroyImageView(device_, img.view, nullptr);
    if (img.image && allocator_) vmaDestroyImage(allocator_, img.image, img.allocation);
    img = {};
}

bool VkContext::immediate_submit(const std::function<void(VkCommandBuffer)>& fn) const {
    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = upload_pool_;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = 1;

    VkCommandBuffer cmd = VK_NULL_HANDLE;
    if (vkAllocateCommandBuffers(device_, &ai, &cmd) != VK_SUCCESS) return false;

    VkCommandBufferBeginInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);
    fn(cmd);
    vkEndCommandBuffer(cmd);

    vkResetFences(device_, 1, &upload_fence_);
    VkSubmitInfo si{};
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    vkQueueSubmit(queue_, 1, &si, upload_fence_);
    vkWaitForFences(device_, 1, &upload_fence_, VK_TRUE, UINT64_MAX);
    vkFreeCommandBuffers(device_, upload_pool_, 1, &cmd);
    return true;
}

void VkContext::transition_image_layout(VkCommandBuffer cmd, VkImage image, VkImageAspectFlags aspect,
                                        VkImageLayout old_layout, VkImageLayout new_layout,
                                        uint32_t base_mip, uint32_t mip_count,
                                        uint32_t base_layer, uint32_t layer_count) const {
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.oldLayout = old_layout;
    b.newLayout = new_layout;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange.aspectMask = aspect;
    b.subresourceRange.baseMipLevel = base_mip;
    b.subresourceRange.levelCount = mip_count;
    b.subresourceRange.baseArrayLayer = base_layer;
    b.subresourceRange.layerCount = layer_count;

    VkPipelineStageFlags src_stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
    VkPipelineStageFlags dst_stage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;

    if (old_layout == VK_IMAGE_LAYOUT_UNDEFINED && new_layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        b.srcAccessMask = 0;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        src_stage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
        dst_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    } else if (old_layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL && new_layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        src_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dst_stage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    } else if (old_layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL && new_layout == VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL) {
        b.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        src_stage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
        dst_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    } else if (old_layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL && new_layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
        b.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        src_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
        dst_stage = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    } else if (old_layout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL && new_layout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL) {
        b.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        src_stage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dst_stage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    } else {
        b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
        b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
        src_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
        dst_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    }

    vkCmdPipelineBarrier(cmd, src_stage, dst_stage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

} // namespace warlok::render
